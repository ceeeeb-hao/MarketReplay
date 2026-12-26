#include "explore.hpp"
#include "model.hpp"
#include "../cli/digest.hpp"

#include <algorithm>
#include <chrono>
#include <stdexcept>

namespace marketreplay::race {
namespace {
using std::to_string;
using Clock = std::chrono::steady_clock;
constexpr auto timer_id = "@timeout";
constexpr auto passed = "no_violation_in_scope";

void require(bool valid, const std::string& message) {
    if (!valid) throw std::invalid_argument(message);
}

std::string fingerprint(const Json& obj) {
    cli::Digest digest;
    digest.add(obj.dump());
    return digest.hex();
}

std::string id_of(const Frame& f) {
    return f.event.at("event_id").get<std::string>();
}

struct Graph {
    const Scenario& source;
    const Experiment& exp;
    std::map<std::string, const Frame*> nodes;
    std::map<std::string, std::set<std::string>> predecessors;
    Json config, edges = Json::array(), stages = Json::object();
    std::string identity;

    Graph(const Scenario& s, const Experiment& e) : source(s), exp(e) {
        require(s.target.has_value(),
                "recorded drains are replay-only; supply a separate synthetic model");
        const bool partial = e.mode == "partial";
        require(partial || s.manifest.at("clock") != "logical-step",
                "logical-step inputs cannot acquire physical time");
        require(partial || e.mode == "fixed", "mode must be fixed or partial");
        require(partial ? e.exchange.size() >= 2 : e.exchange.empty(),
                "only partial mode takes --exchange with at least two event IDs");
        require(!partial || !e.timer_ms, "timers require fixed time");
        const auto policy =
            e.consumer.empty() ? s.manifest.at("consumer").get<std::string>() : e.consumer;
        require(supported_consumer(policy), "unsupported consumer");
        config = {{"mode", e.mode}, {"exchange", e.exchange}, {"consumer", policy}};
        if (e.timer_ms) config["timer_ms"] = to_string(*e.timer_ms);

        // The validated baseline is a topological order. Only explicit edges
        // and guaranteed channel order carry over to freely exchangeable rows.
        const auto fifo = s.manifest.value("fifo_sources", std::set<std::string>{});
        std::map<std::string, std::string> tail;
        Json original = Json::array();
        for (const auto& f : s.frames) {
            const auto id = id_of(f);
            const auto src = f.event.at("source").get<std::string>();
            require(!e.timer_ms || (id != timer_id && src != timer_id), "reserved timer identity");
            require(f.input.kind != "timeout" || (!partial && !e.timer_ms),
                    "explicit timeout requires fixed mode without --timer-ms");
            original.push_back({f.event, f.choice});
            nodes.emplace(id, &f);
            auto& deps = predecessors[id];
            auto edge = [&](const std::string& pred, const std::string& basis) {
                if (deps.insert(pred).second)
                    edges.push_back({{"from", pred}, {"to", id}, {"basis", basis}});
            };
            for (const auto& dep : f.event.value("requires", Json::array()))
                edge(dep.at("event_id"), dep.at("basis"));
            if (fifo.contains(src)) {
                if (tail.contains(src)) edge(tail.at(src), "fifo:" + src);
                tail[src] = id;
            }
            // Lifecycle points belong to a single atomic callback. The loader
            // validates each known point before we contract it into this node.
            auto& chain = stages[id] = Json::array();
            for (auto key : {"send_ts", "recv_ts", "ready_ts", "start_ts", "end_ts"})
                if (f.event.contains(key)) chain.push_back(key);
        }
        for (const auto& id : e.exchange) require(nodes.contains(id), "unknown exchange ID: " + id);
        identity = fingerprint(
            Json{{"manifest", s.manifest}, {"frames", original}, {"experiment", config}});
    }

    // A non-exchangeable event is a barrier. Only its adjacent window can
    // permute, so unrelated log positions never imply a trade-before-terminal edge.
    std::set<std::string> window(const std::set<std::string>& done) const {
        std::set<std::string> candidates;
        for (const auto& f : source.frames) {
            auto id = id_of(f);
            if (done.contains(id)) continue;
            if (exp.mode == "partial" && !exp.exchange.contains(id)) {
                if (candidates.empty()) candidates.insert(id);
                break;
            }
            candidates.insert(id);
        }
        return candidates;
    }
};

struct Ready {
    Number at = 0;
    std::vector<std::string> ids;
};

// State is local to this one path. The consumer sees only the chosen input.
// DFS reconstructs this cursor from an empty ledger for every visited prefix.
struct Cursor {
    const Graph& g;
    Consumer consumer;
    std::set<std::string> done;
    Maybe deadline;
    std::string armed_by;
    Json choices = Json::array();
    Scenario run;

    explicit Cursor(const Graph& graph)
        : g(graph), consumer(g.config.at("consumer"), *g.source.target),
          run{g.source.manifest, g.source.target, g.source.filled, g.source.facts, {}} {
        run.manifest["mode"] = "counterfactual";
        run.manifest["consumer"] = g.config.at("consumer");
        if (g.exp.mode == "partial") run.manifest["clock"] = "logical-step";
    }

    Ready ready() const {
        Ready r;
        auto consider = [&](const std::string& id, Number at) {
            if (r.ids.empty() || at < r.at) {
                r.at = at;
                r.ids.clear();
            }
            if (at == r.at) r.ids.push_back(id);
        };
        for (const auto& id : g.window(done)) {
            const auto& deps = g.predecessors.at(id);
            if (std::includes(done.begin(), done.end(), deps.begin(), deps.end()))
                consider(id, g.exp.mode == "fixed" ? g.nodes.at(id)->at : done.size() + 1);
        }
        if (deadline) consider(timer_id, *deadline);
        std::sort(r.ids.begin(), r.ids.end());
        if (r.ids.empty() && done.size() != g.nodes.size())
            throw std::logic_error("no legal continuation");
        return r;
    }

    Frame timeout() const {
        Json event{
            {"kind", "timeout"},
            {"event_id", timer_id},
            {"source", timer_id},
            {"source_seq", "1"},
            {"run_id", run.manifest.at("run_id")},
            {"order_key", run.manifest.at("order_key")},
            {"end_ts", to_string(*deadline)},
            {"requires", Json::array({{{"event_id", armed_by}, {"basis", "pending terminal"}}})}};
        return {event, {}, *deadline, {"timeout", {}, {}}, {}};
    }

    void choose(const Ready& r, const std::string& id) {
        require(std::binary_search(r.ids.begin(), r.ids.end(), id), "event not enabled: " + id);
        const bool timer = id == timer_id && g.exp.timer_ms.has_value();
        Frame f = timer ? timeout() : *g.nodes.at(id);
        if (!timer) done.insert(id);
        Number tie = 0;
        if (!run.frames.empty()) {
            const auto& last = run.frames.back();
            require(r.at >= last.at, "choice reverses virtual time");
            if (r.at == last.at) tie = number(last.choice, "tie") + 1;
        }
        f.at = r.at;
        if (g.exp.mode == "partial") {
            for (auto key : {"send_ts", "recv_ts", "ready_ts", "start_ts", "end_ts"})
                f.event.erase(key);
        }
        f.choice = {{"event_id", id}, {"at", to_string(r.at)}, {"tie", to_string(tie)}};
        Json decision = f.choice;
        decision["enabled"] = r.ids;
        // The scheduler may inspect a wait request, never the checker verdict.
        if (g.exp.timer_ms) {
            consumer.deliver(f.input);
            if (!deadline && consumer.waiting()) {
                armed_by = id;
                deadline = add(r.at, *g.exp.timer_ms);
                decision["armed_until"] = to_string(*deadline);
            } else if (deadline && !consumer.waiting()) {
                decision["timer"] = timer ? "fired" : "cancelled";
                deadline.reset();
            }
        }
        choices.push_back(std::move(decision));
        run.frames.push_back(std::move(f));
    }

    Json trace(const Json& report) const {
        Json prefix = nullptr;
        // Only requested checks determine the failing prefix. Static fact
        // violations are present before the first delivery.
        for (const auto& issue : report.at("violations")) {
            const auto& checks = run.manifest.at("checks");
            if (std::find(checks.begin(), checks.end(), issue.at("check")) == checks.end())
                continue;
            prefix = Json::array();
            if (issue.contains("event_id")) {
                for (const auto& choice : choices) {
                    prefix.push_back(choice.at("event_id"));
                    if (choice.at("event_id") == issue.at("event_id")) break;
                }
            }
            break;
        }
        return {{"schema", "race-trace/1"},
                {"experiment", g.config},
                {"input_sha256", g.identity},
                {"choices", choices},
                {"observation", report.at("observation")},
                {"failure_prefix", prefix},
                {"report_sha256", fingerprint(report)}};
    }
};

// Compare observable business effects, not queue positions or wall time.
Json first_difference(const Json& normal, const Json& failure) {
    const auto& left = normal.at("timeline");
    const auto& right = failure.at("timeline");
    for (std::size_t i = 0; i < std::max(left.size(), right.size()); ++i) {
        auto view = [i](const Json& rows) -> Json {
            if (i >= rows.size()) return nullptr;
            const auto& row = rows.at(i);
            auto actions = row.at("actions");
            for (auto& a : actions) {
                a.erase("publish_ts");
                a.erase("wait");
            }
            return {{"actions", actions}, {"state", row.at("after")}};
        };
        auto a = view(left), b = view(right);
        if (a == b) continue;
        if (i < left.size()) a["choice"] = left[i].at("choice");
        if (i < right.size()) b["choice"] = right[i].at("choice");
        return {{"step", to_string(i + 1)}, {"normal", a}, {"violation", b}};
    }
    return nullptr;
}

struct Search {
    const Graph& graph;
    const Budgets& limits;
    const std::function<void(const Json&)>& save;
    const Run& run;
    Clock::time_point start = Clock::now();
    Number paths = 0, cuts = 0;
    std::map<std::string, Number> counts{{"normal", 0}, {"violation", 0}, {"inconclusive", 0}};
    std::map<std::string, Number> reasons;
    std::vector<std::string> prefix;
    Json first_cut = nullptr;
    std::map<std::string, Json> reports;
    Exploration result;

    Search(const Graph& g, const Budgets& b, const std::function<void(const Json&)>& sink,
           const Run& runner)
        : graph(g), limits(b), save(sink), run(runner) {}

    void cut(const std::string& reason) {
        ++cuts;
        ++reasons[reason];
        if (first_cut.is_null()) first_cut = {{"reason", reason}, {"prefix", prefix}};
    }

    void complete(const Cursor& cursor) {
        auto report = run(cursor.run);
        auto trace = cursor.trace(report);
        save(trace);
        ++paths;
        auto key = report.at("observation").get<std::string>();
        if (key == passed) key = "normal";
        ++counts.at(key);
        if (!reports.contains(key)) {
            reports.emplace(key, std::move(report));
            result.witnesses.emplace(key, std::move(trace));
        }
    }

    void visit() {
        // Count unvisited subtrees at their roots. A cut is not a claim
        // about how many complete schedules lie below the frontier.
        if (paths >= limits.schedules) return cut("max_schedules");
        if (Clock::now() - start >= std::chrono::milliseconds(limits.timeout_ms))
            return cut("timeout_ms");
        Cursor cursor(graph);
        for (const auto& id : prefix) cursor.choose(cursor.ready(), id);
        const auto next = cursor.ready();
        if (next.ids.empty()) return complete(cursor);
        if (prefix.size() >= limits.depth) return cut("max_depth");
        for (const auto& id : next.ids) {
            prefix.push_back(id);
            visit();
            prefix.pop_back();
        }
    }

    Exploration finish() {
        if (graph.nodes.size() > limits.events)
            cut("max_events");
        else
            visit();
        result.baseline = run(graph.source);
        Json totals = Json::object(), stops = Json::object(), examples = Json::object(),
             difference = nullptr;
        for (const auto& [key, n] : counts) totals[key] = to_string(n);
        for (const auto& [key, n] : reasons) stops[key] = to_string(n);
        for (const auto& [key, report] : reports) {
            const auto& trace = result.witnesses.at(key);
            Json ids = Json::array();
            for (const auto& c : trace.at("choices")) ids.push_back(c.at("event_id"));
            examples[key] = {{"order", ids},
                             {"failure_prefix", trace.at("failure_prefix")},
                             {"violations", report.at("violations")},
                             {"final", report.at("final")},
                             {"gaps", report.at("gaps")}};
        }
        if (reports.contains("normal") && reports.contains("violation"))
            difference = first_difference(reports.at("normal"), reports.at("violation"));
        const auto verdict = counts["violation"]              ? "violation"
                             : cuts || counts["inconclusive"] ? "inconclusive"
                                                              : passed;
        const auto& manifest = graph.source.manifest;
        result.summary = {{"schema", "race-exploration/1"},
                          {"execution", "completed"},
                          {"observation", verdict},
                          {"run_id", manifest.at("run_id")},
                          {"order_key", manifest.at("order_key")},
                          {"checks", manifest.at("checks")},
                          {"origin", manifest.at("origin")},
                          {"baseline",
                           {{"mode", manifest.at("mode")},
                            {"consumer", manifest.at("consumer")},
                            {"observation", result.baseline.at("observation")}}},
                          {"experiment", graph.config},
                          {"evidence", "counterfactual"},
                          {"input_sha256", graph.identity},
                          {"dependencies", graph.edges},
                          {"lifecycle", graph.stages},
                          {"limits",
                           {{"max_events", to_string(limits.events)},
                            {"max_depth", to_string(limits.depth)},
                            {"max_schedules", to_string(limits.schedules)},
                            {"timeout_ms", to_string(limits.timeout_ms)}}},
                          {"coverage",
                           {{"complete", cuts == 0},
                            {"schedules", to_string(paths)},
                            {"by_result", totals},
                            {"truncated_prefixes", to_string(cuts)},
                            {"cut_reasons", stops},
                            {"first_cut", first_cut},
                            {"reduction", "none"}}},
                          {"representatives", examples},
                          {"first_business_difference", difference}};
        return std::move(result);
    }
};
} // namespace

Exploration explore(const Scenario& original, const Experiment& experiment, const Budgets& budgets,
                    const std::function<void(const Json&)>& save_path, const Run& run) {
    Graph graph(original, experiment);
    return Search(graph, budgets, save_path, run).finish();
}

Json replay_trace(const std::filesystem::path& directory, const std::string& consumer,
                  const std::filesystem::path& trace_path) {
    Json report;
    materialize(directory, consumer, trace_path, report);
    return report;
}

Scenario materialize(const std::filesystem::path& directory, const std::string& consumer,
                     const std::filesystem::path& trace_path, Json& report) try {
    const auto trace = read_object(trace_path);
    require(trace.at("schema") == "race-trace/1", "unsupported choice trace");
    const auto& config = trace.at("experiment");
    const auto policy = config.at("consumer").get<std::string>();
    require(consumer.empty() || consumer == policy, "trace consumer mismatch");
    auto source = load(directory, {});
    require(source.frames.size() <= 16, "trace exceeds event bound");
    const Experiment exp{config.at("mode").get<std::string>(),
                         config.at("exchange").get<std::set<std::string>>(),
                         optional_number(config, "timer_ms"), policy};
    Graph graph(source, exp);
    require(config == graph.config && trace.at("input_sha256") == graph.identity,
            "trace input or experiment changed");
    Cursor cursor(graph);
    const auto& choices = trace.at("choices");
    require(choices.is_array(), "expected trace choices");
    for (const auto& expected : choices) {
        const auto next = cursor.ready();
        require(expected.at("enabled") == next.ids, "enabled set changed");
        cursor.choose(next, expected.at("event_id").get<std::string>());
        require(cursor.choices.back() == expected, "choice timestamp, tie or timer changed");
    }
    require(cursor.ready().ids.empty(), "incomplete choice trace");
    report = evaluate(cursor.run);
    require(trace == cursor.trace(report), "trace outcome or evidence mismatch");
    report["verified_trace"] = true;
    report["experiment"] = config;
    return std::move(cursor.run);
} catch (const Json::exception& e) {
    throw std::invalid_argument(e.what());
}
} // namespace marketreplay::race

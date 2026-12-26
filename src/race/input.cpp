#include "input.hpp"

#include <charconv>
#include <fstream>
#include <limits>
#include <set>
#include <stdexcept>

namespace marketreplay::race {
namespace {
void require(bool ok, const std::string& message) {
    if (!ok) throw std::invalid_argument(message);
}

std::string text(const Json& obj, const std::string& key) {
    const auto& field = obj.at(key);
    require(field.is_string() && !field.get_ref<const std::string&>().empty(), "invalid " + key);
    return field.get<std::string>();
}

void fields(const Json& obj, const std::set<std::string>& allowed) {
    require(obj.is_object(), "expected an object");
    for (const auto& [key, value] : obj.items())
        require(allowed.contains(key), "unexpected field " + key);
}

Json parse(const std::string& line) {
    // Never let the JSON parser silently select the last of two conflicting keys.
    std::vector<std::set<std::string>> keys;
    return Json::parse(line, [&](int, Json::parse_event_t event, Json& value) {
        if (event == Json::parse_event_t::object_start) keys.emplace_back();
        if (event == Json::parse_event_t::key)
            require(keys.back().insert(value.get<std::string>()).second, "duplicate JSON key");
        if (event == Json::parse_event_t::object_end) keys.pop_back();
        return true;
    });
}

Json read(const std::filesystem::path& path, bool lines) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + path.string());
    in.exceptions(std::ios::badbit);
    if (!lines) return parse(std::string(std::istreambuf_iterator<char>(in), {}));
    Json rows = Json::array();
    std::string line;
    while (std::getline(in, line)) rows.push_back(parse(line));
    require(!rows.empty(), "empty " + path.filename().string());
    return rows;
}

Message message(const Json& row, bool output) {
    const auto kind = text(row, "kind");
    if (kind == "trade") {
        require(!row.contains("cumulative"), "trade cannot declare cumulative");
        const auto qty = number(row, "qty");
        require(qty > 0, "zero trade");
        return {kind, text(row, "trade_id"), qty};
    }
    require(!row.contains("trade_id") && !row.contains("qty"), "unexpected trade fields");
    if (kind == "terminal") {
        require(!output || !row.contains("cumulative"), "use the input terminal declaration");
        return {kind, {}, optional_number(row, "cumulative")};
    }
    require(!output && (kind == "timeout" || kind == "context") && !row.contains("cumulative"),
            "unexpected event kind");
    return {kind, {}, {}};
}

void order_key(const Json& order) {
    fields(order, {"venue", "account", "session", "order_id", "generation"});
    for (auto key : {"venue", "account", "session", "order_id"}) text(order, key);
    number(order, "generation");
}

void manifest(Scenario& s, const std::string& override_name) {
    auto& m = s.manifest;
    fields(m, {"schema", "run_id", "order_key", "origin", "mode", "unit", "clock", "contract",
               "consumer", "checks", "initial", "facts", "fifo_sources"});
    require(text(m, "schema") == "order-events/1" &&
                text(m, "contract") == "ioc-details-before-terminal/1",
            "unsupported schema or contract");
    for (auto key : {"run_id", "origin", "unit"}) text(m, key);
    order_key(m.at("order_key"));
    const auto mode = text(m, "mode");
    const auto name = text(m, "consumer");
    const auto& initial = m.at("initial");
    fields(initial, {"target"});
    if (mode == "recorded") {
        require(name == "recorded/1" && override_name.empty() && initial.empty() &&
                    text(m, "clock") == "frame",
                "recorded frames cannot run a model");
    } else {
        require((mode == "synthetic" || mode == "counterfactual") && supported_consumer(name) &&
                    (text(m, "clock") == "virtual-ms" ||
                     (mode == "counterfactual" && m.at("clock") == "logical-step")),
                "unsupported model or clock");
        s.target = number(initial, "target");
        require(*s.target > 0, "zero target");
        if (!override_name.empty()) {
            require(supported_consumer(override_name), "unsupported consumer");
            m["consumer"] = override_name;
        }
    }
    const auto& checks = m.at("checks");
    require(checks.is_array() && !checks.empty(), "missing required checks");
    std::set<std::string> available{"Q1", "Q2", "Q3", "Q4"};
    for (const auto& q : checks)
        require(q.is_string() && available.erase(q.get<std::string>()),
                "invalid or repeated check");

    if (!m.contains("facts")) return;
    const auto& facts = m.at("facts");
    fields(facts, {"requested", "fills", "active", "canceled", "cumulative"});
    if (auto requested = optional_number(facts, "requested"))
        require(*requested > 0, "zero requested");
    for (auto key : {"active", "canceled", "cumulative"}) optional_number(facts, key);
    if (!facts.contains("fills")) return;
    require(facts.at("fills").is_array(), "invalid fills");
    s.facts.emplace();
    s.filled = 0;
    for (const auto& fill : facts.at("fills")) {
        fields(fill, {"trade_id", "qty"});
        const Number qty = number(fill, "qty");
        require(qty && s.facts->emplace(text(fill, "trade_id"), qty).second, "invalid fact fill");
        s.filled = add(*s.filled, qty);
    }
}
} // namespace

bool supported_consumer(const std::string& name) {
    return name == "eager/1" || name == "guarded/1" || name == "cautious/1";
}

Json read_object(const std::filesystem::path& path) {
    return read(path, false);
}

Number number(const Json& row, const std::string& key) {
    const auto str = text(row, key);
    Number n{};
    const auto end = str.data() + str.size();
    const auto result = std::from_chars(str.data(), end, n);
    require(result.ec == std::errc{} && result.ptr == end && std::to_string(n) == str,
            "expected canonical unsigned decimal " + key);
    return n;
}

Maybe optional_number(const Json& row, const std::string& key) {
    if (!row.contains(key)) return {};
    return number(row, key);
}

Number add(Number left, Number right) {
    require(right <= std::numeric_limits<Number>::max() - left, "quantity overflow");
    return left + right;
}

Scenario load(const std::filesystem::path& dir, const std::string& consumer) try {
    return parse_scenario(read_object(dir / "case.json"), read(dir / "events.jsonl", true),
                          read(dir / "schedule.jsonl", true), consumer);
} catch (const Json::exception& e) {
    throw std::invalid_argument(e.what());
}

Scenario parse_scenario(Json data, const Json& rows, const Json& choices,
                        const std::string& consumer) try {
    require(!rows.empty() && !choices.empty(), "empty scenario");
    Scenario s;
    s.manifest = std::move(data);
    manifest(s, consumer);
    const auto& m = s.manifest;
    const bool recorded = m.at("mode") == "recorded";
    const bool logical = m.at("clock") == "logical-step";
    std::map<std::string, Number> fifo;
    if (m.contains("fifo_sources")) {
        require(m.at("fifo_sources").is_array(), "invalid FIFO sources");
        for (const auto& src : m.at("fifo_sources"))
            require(src.is_string() && src != "" && fifo.emplace(src.get<std::string>(), 0).second,
                    "invalid FIFO source");
    }
    std::map<std::string, std::size_t> events;
    std::set<std::pair<std::string, Number>> sequence;
    for (const auto& e : rows) {
        fields(e, {"event_id", "run_id", "order_key", "source", "source_seq", "work_id", "kind",
                   "role", "requires", "trade_id", "qty", "cumulative", "send_ts", "recv_ts",
                   "ready_ts", "start_ts", "end_ts", "venue_ns", "published"});
        const auto id = text(e, "event_id");
        require(events.emplace(id, events.size()).second, "duplicate event " + id);
        const bool context = e.at("kind") == "context";
        if (context) {
            require(!recorded, "recorded frames cannot be context");
            order_key(e.at("order_key"));
            text(e, "role");
        } else
            require(!e.contains("role"), "role requires a context row");
        require((context || e.at("order_key") == m.at("order_key")) &&
                    e.at("run_id") == m.at("run_id"),
                "wrong order or run for " + id);
        const auto seq = number(e, "source_seq");
        require(seq && sequence.emplace(text(e, "source"), seq).second, "invalid source sequence");
    }
    Number previous = 0, tie = 0, publication = 0;
    std::set<std::string> done;
    for (const auto& choice : choices) {
        fields(choice, {"event_id", "at", "tie"});
        const auto id = text(choice, "event_id");
        require(events.contains(id) && !done.contains(id), "unknown or repeated choice " + id);
        const auto& e = rows.at(events.at(id));
        const auto at = number(choice, "at");
        if (logical)
            require(at == done.size() + 1 && e.at("kind") != "timeout",
                    "logical schedules require consecutive steps without timers");
        tie = !done.empty() && at == previous ? tie + 1 : 0;
        require(at >= previous && number(choice, "tie") == tie, "invalid schedule time or tie");
        previous = at;
        // A complete topological ordering is also a certificate of acyclicity.
        if (e.contains("requires")) {
            require(e.at("requires").is_array(), "invalid requires");
            for (const auto& edge : e.at("requires")) {
                fields(edge, {"event_id", "basis"});
                text(edge, "basis");
                const auto pred = text(edge, "event_id");
                require(events.contains(pred), "missing predecessor " + pred);
                require(done.contains(pred), "cycle or unsatisfied predecessor " + pred);
            }
        }
        if (auto it = fifo.find(text(e, "source")); it != fifo.end()) {
            const auto seq = number(e, "source_seq");
            require(seq > it->second, "FIFO inversion");
            it->second = seq;
        }
        if (e.contains("work_id")) text(e, "work_id");
        optional_number(e, "venue_ns"); // Never compared to local time.
        Number last = 0;
        for (auto key : {"send_ts", "recv_ts", "ready_ts", "start_ts", "end_ts"}) {
            if (auto t = optional_number(e, key)) {
                require(!recorded && !logical && *t >= last && *t <= at,
                        "invalid lifecycle at " + id);
                last = *t;
            }
        }
        require(!e.contains("end_ts") || last == at, "end_ts differs from choice");
        Frame f{e, choice, at, message(e, false), {}};
        f.line = events.at(id) + 1;
        require(recorded || !e.contains("published"), "synthetic outputs are computed");
        if (recorded) {
            require(f.input.kind != "timeout" && at == done.size() + 1 &&
                        number(e, "source_seq") == at,
                    "invalid frame order");
            if (e.contains("published")) {
                require(e.at("published").is_array(), "invalid drain");
                f.published.emplace();
                for (const auto& p : e.at("published")) {
                    fields(p, {"kind", "trade_id", "qty", "seq", "venue_ns"});
                    const Number seq = number(p, "seq");
                    require(seq > publication, "invalid publication order");
                    publication = seq;
                    optional_number(p, "venue_ns");
                    f.published->push_back(message(p, true));
                }
            }
        }
        s.frames.push_back(std::move(f));
        done.insert(id);
    }
    require(done.size() == events.size(), "incomplete schedule");
    return s;
} catch (const Json::exception& e) {
    throw std::invalid_argument(e.what());
}
} // namespace marketreplay::race

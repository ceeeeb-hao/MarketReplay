#include "report.hpp"
#include "reduce.hpp"
#include "viewer.hpp"

#include <algorithm>
#include <fstream>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>

namespace marketreplay::race {
namespace {
namespace fs = std::filesystem;
using std::to_string;

Json amount(Maybe n) {
    return n ? Json(to_string(*n)) : Json(nullptr);
}

std::string show(const Json& value) {
    return value.is_null() ? "?" : value.get<std::string>();
}

std::string id(const Json& event) {
    return event.at("event_id").get<std::string>();
}

bool digits(const std::string& s) {
    return !s.empty() && s.size() <= 20 && s.find_first_not_of("0123456789") == s.npos;
}

// Never forward the input manifest or arbitrary event fields to a shareable file.
// Preserve short fixture IDs. Allocate disjoint, stable aliases for other identifiers.
struct Labels {
    std::map<std::string, std::string> names, work, trades;
    static std::string label(std::map<std::string, std::string>& table, const std::string& raw,
                             const std::string& prefix) {
        return table.try_emplace(raw, prefix + to_string(table.size() + 1)).first->second;
    }
    explicit Labels(const Scenario& s) {
        for (const auto& f : s.frames) {
            auto key = id(f.event);
            bool simple =
                (key[0] >= 'A' && key[0] <= 'Z' && (key.size() == 1 || digits(key.substr(1)))) ||
                (key.starts_with("frame-") && digits(key.substr(6))) ||
                (key.starts_with("details-") && digits(key.substr(8)));
            names[key] = simple ? key : "event-" + to_string(f.line);
            if (f.event.contains("work_id")) label(work, f.event.at("work_id"), "work-");
        }
    }
    Json findings(const Json& items) const {
        Json list = Json::array();
        for (const auto& item : items) {
            Json f{{"check", item.at("check")}, {"reason", item.at("reason")}};
            if (item.contains("event_id")) f["id"] = names.at(id(item));
            for (auto key :
                 {"at", "action", "declared", "published", "limit", "excess", "intended"})
                if (item.contains(key)) f[key] = item.at(key);
            list.push_back(std::move(f));
        }
        return list;
    }
};

// A terminal declaration and trade details describe the same lots. Use only
// checker facts and the consumer state at the actual notification.
Json decision(const Json& r, const Scenario& s, const Labels& labels) {
    Json out{{"observation", r.at("observation")},
             {"checks", r.at("checks")},
             {"issues", labels.findings(r.at("violations"))},
             {"gaps", labels.findings(r.at("gaps"))},
             {"intended", nullptr},
             {"known", nullptr},
             {"notify", nullptr},
             {"wait", nullptr},
             {"excess", nullptr},
             {"event", nullptr}};
    for (const auto& step : r.at("timeline")) {
        if (!step.contains("actions")) continue;
        for (const auto& a : step.at("actions")) {
            if (a.at("kind") == "terminal" && out.at("notify").is_null()) {
                out["notify"] = step.at("choice").at("at");
                out["event"] = labels.names.at(id(step.at("event")));
                if (a.at("before").at("complete") == true)
                    out["known"] = a.at("before").at("known");
                if (s.target && a.contains("wait")) out["wait"] = a.at("wait");
            }
        }
    }
    if (s.target) {
        out["intended"] = r.at("final").at("intended");
        if (s.filled && r.at("checks").at("Q4") == "no_violation_in_scope") out["excess"] = "0";
        for (const auto& issue : out.at("issues"))
            if (issue.at("reason") == "excess_intent") out["excess"] = issue.at("excess");
    }
    return out;
}

Json transitions(const Json& step) {
    Json kinds = Json::array();
    if (step.contains("actions"))
        for (const auto& a : step.at("actions")) kinds.push_back(a.at("kind"));
    return {{"before", step.at("before")},
            {"after", step.at("after")},
            {"actions", step.contains("actions") ? kinds : Json(nullptr)}};
}

Json describe(const Scenario& s, Labels& labels, const Json& positions) {
    const auto raw = evaluate(s);
    Json control, guarded;
    if (s.target) {
        auto other = s;
        other.manifest["consumer"] = "guarded/1";
        control = evaluate(other);
        guarded = decision(control, other, labels);
    }
    Json primary = decision(raw, s, labels);
    Json rows = Json::array(), omitted = Json::array();
    std::set<std::size_t> keep;
    std::set<std::string> seen;
    std::size_t contexts = 0, unlinked = 0, unexpected = 0;
    const auto n = s.frames.size();
    // Evaluate everything first. Keep the neighborhood of the first issue
    // for each check, plus the beginning, settlement and first detail.
    for (std::size_t i = 0; i < n; ++i) {
        const auto& e = s.frames[i].event;
        if (n <= 40 || i < 3 || i + 3 >= n) keep.insert(i);
        if (e.at("kind") == "context") ++contexts;
        if (!e.contains("work_id")) ++unlinked;
        if (e.at("kind") == "trade" && s.facts && !s.facts->contains(e.at("trade_id")))
            ++unexpected;
        if (seen.insert(e.at("kind")).second) keep.insert(i);
    }
    auto retain = [&](const Json& result) {
        std::set<std::string> checks;
        for (const auto& issue : result.at("issues")) {
            if (!issue.contains("id") || !checks.insert(issue.at("check")).second) continue;
            for (std::size_t i = 0; i < n; ++i)
                if (labels.names.at(id(s.frames[i].event)) == issue.at("id").get<std::string>())
                    for (auto j = i > 2 ? i - 2 : 0; j < std::min(n, i + 3); ++j) keep.insert(j);
        }
    };
    retain(primary);
    if (!guarded.is_null()) retain(guarded);
    std::size_t next = 0;
    for (auto i : keep) {
        if (next < i) omitted.push_back({to_string(next + 1), to_string(i)});
        next = i + 1;
        const auto& f = s.frames[i];
        const auto& e = f.event;
        const auto& step = raw.at("timeline").at(i);
        auto key = id(e);
        Json row{{"id", labels.names.at(key)},    {"kind", e.at("kind")},
                 {"tie", f.choice.at("tie")},     {"at", to_string(f.at)},
                 {"position", to_string(i + 1)},  {"line", to_string(f.line)},
                 {"original", positions.at(key)}, {"requires", Json::array()},
                 {"primary", transitions(step)},  {"control", nullptr}};
        if (e.contains("requires"))
            for (const auto& dep : e.at("requires"))
                row["requires"].push_back(labels.names.at(id(dep)));
        if (e.contains("work_id")) row["work"] = labels.work.at(e.at("work_id"));
        if (e.contains("trade_id"))
            row["trade"] = Labels::label(labels.trades, e.at("trade_id"), "fill-");
        for (auto field : {"send_ts", "recv_ts", "ready_ts", "start_ts", "end_ts", "qty",
                           "cumulative", "source_seq"})
            if (e.contains(field)) row[field] = e.at(field);
        if (s.manifest.at("clock") == "virtual-ms" && step.contains("timing"))
            row["timing"] = step.at("timing");
        if (s.target) row["control"] = transitions(control.at("timeline").at(i));
        rows.push_back(std::move(row));
    }
    return {{"primary", std::move(primary)},
            {"control", std::move(guarded)},
            {"rows", std::move(rows)},
            {"omitted", std::move(omitted)},
            {"context", to_string(contexts)},
            {"without_work", to_string(unlinked)},
            {"unexpected", s.facts ? Json(to_string(unexpected)) : Json(nullptr)}};
}

// Precompute both orders at equality. Only the queue changes, never service
// duration, receipt time, facts or dependencies. The parser vetoes illegal ties.
void variants(const Scenario& s, Json& result, Labels& labels, const Json& positions) {
    if (s.manifest.at("mode") != "synthetic" || s.frames.size() != 2) return;
    const auto& f = s.frames[s.frames[0].input.kind == "trade" ? 0 : 1];
    const auto& t = s.frames[s.frames[0].input.kind == "trade" ? 1 : 0];
    if (f.input.kind != "trade" || t.input.kind != "terminal") return;
    auto ready = optional_number(f.event, "ready_ts"), start = optional_number(f.event, "start_ts");
    if (!ready || !start || !f.event.contains("end_ts")) return;
    const Number base = f.at - (*start - *ready);
    if (*start - *ready > 10) return; // Avoid showing a clamped baseline on the slider.
    result["queue_ms"] = to_string(*start - *ready);
    for (Number q = 0; q <= 10 && q <= std::numeric_limits<Number>::max() - base; ++q) {
        const Number at = base + q;
        for (bool first : {true, false}) {
            if ((first && at > t.at) || (!first && at < t.at)) continue;
            Json events = Json::array(), choices = Json::array();
            // Schedule order is independent of the original JSONL line order.
            for (const auto& row : s.frames) events[row.line - 1] = row.event;
            auto& event = events.at(f.line - 1);
            event["start_ts"] = to_string(*ready + q);
            event["end_ts"] = to_string(at);
            for (const auto* row : {first ? &f : &t, first ? &t : &f})
                choices.push_back({{"event_id", id(row->event)},
                                   {"at", to_string(row == &f ? at : t.at)},
                                   {"tie", at == t.at && !choices.empty() ? "1" : "0"}});
            auto m = s.manifest;
            m["mode"] = "counterfactual";
            Scenario other;
            try {
                other = parse_scenario(m, events, choices);
            } catch (const std::invalid_argument&) {
                continue; // Declared FIFO or a hard predecessor excludes this order.
            }
            auto view = describe(other, labels, positions);
            view["queue_ms"] = to_string(q);
            view["order"] = first ? "fill_first" : "terminal_first";
            view["tie"] = at == t.at;
            result["experiments"].push_back(std::move(view));
        }
    }
}

Json capture(const fs::path& path) {
    Json mapping;
    const bool bundle = fs::exists(path / "manifest.json");
    if (bundle) {
        if (verify(path).at("status") != "verified")
            throw std::invalid_argument("unverified bundle");
        mapping = read_object(path / "mapping.json");
    }
    const auto s = load(path, {});
    const auto& m = s.manifest;
    Labels labels(s);
    Json positions = Json::object();
    for (std::size_t i = 0; i < s.frames.size(); ++i) {
        auto key = id(s.frames[i].event);
        positions[key] =
            bundle ? mapping.at(key).at("original").at("position") : Json(to_string(i + 1));
    }
    auto unit = m.at("unit").get<std::string>();
    if (unit != "lot" && unit != "lots" && unit != "share" && unit != "contract" && !digits(unit) &&
        !(unit.starts_with("0.") && digits(unit.substr(2))))
        unit = "unit";
    Json item{{"mode", m.at("mode")},
              {"clock", m.at("clock")},
              {"unit", unit},
              {"consumer", m.at("consumer")},
              {"scope", m.at("checks")},
              {"bundle", bundle},
              {"count", to_string(s.frames.size())},
              {"original_count", to_string(bundle ? mapping.size() : s.frames.size())},
              {"target", amount(s.target)},
              {"filled", amount(s.filled)},
              {"limit", nullptr},
              {"baseline", describe(s, labels, positions)},
              {"experiments", Json::array()}};
    if (s.target && s.filled) item["limit"] = to_string(*s.target - std::min(*s.target, *s.filled));
    // Use display labels only for known examples. Arbitrary run IDs stay private.
    for (auto tag : {"A", "B", "C"})
        if (m.at("run_id") == std::string("hand-") + tag ||
            m.at("run_id") == std::string("fb-") + tag)
            item["example"] = tag;
    if (!bundle) variants(s, item, labels, positions);
    return item;
}

std::string markdown(const Json& data) {
    std::ostringstream md;
    md << "# MarketReplay · Order review / 订单复盘\n\n"
          "One supplied schedule per input. Intent only, no live order. "
          "每个输入仅检查指定顺序，拟补数量不代表实际成交。? = unknown / 未知。\n\n";
    int i = 0;
    for (const auto& c : data.at("cases")) {
        md << "## " << c.value("example", to_string(++i)) << " · " << show(c.at("consumer"))
           << " / " << show(c.at("mode")) << " / " << show(c.at("clock")) << " / "
           << show(c.at("unit")) << "\n\n"
           << "Scope / 范围 " << c.at("scope").dump() << " · " << show(c.at("count")) << " / "
           << show(c.at("original_count")) << " callbacks / 回调\n\n"
           << "Target / 目标 " << show(c.at("target")) << " · Filled / 已成交 "
           << show(c.at("filled")) << " · Allowed / 允许补 " << show(c.at("limit")) << "\n\n";
        const auto& v = c.at("baseline");
        for (auto key : {"primary", "control"}) {
            const auto& r = v.at(key);
            if (r.is_null()) continue;
            md << "### " << key << " · " << show(r.at("observation"))
               << (r.at("observation") == "violation"      ? " / 发现违规"
                   : r.at("observation") == "inconclusive" ? " / 信息不足"
                                                           : " / 范围内未见违规")
               << "\n\n"
               << "Known / 决策时已知 " << show(r.at("known")) << " · Intended / 拟补 "
               << show(r.at("intended")) << " · Excess / 多拟补 " << show(r.at("excess")) << "\n\n";
            for (auto kind : {"issues", "gaps"})
                for (const auto& issue : r.at(kind))
                    md << "- " << show(issue.at("check")) << " " << issue.value("id", "—") << " "
                       << show(issue.at("reason")) << "\n";
            md << "\n";
        }
        md << "| ID | Line / 行 | At / 时点 | Pattern / 路径 | Send → receive / 收发 ms | Queue / "
              "排队 ms |\n"
              "|---|---|---|---|---|---|\n";
        for (const auto& row : v.at("rows")) {
            auto t = row.value("timing", Json::object());
            auto pattern = t.value("pattern", "unknown");
            md << "| " << show(row.at("id")) << " | " << show(row.at("line")) << " | "
               << show(row.at("at")) << " | "
               << (row.at("kind") != "trade"   ? "—"
                   : pattern == "unknown"      ? "Indistinguishable / 无法区分"
                   : pattern == "late_arrival" ? "late_arrival / 明细晚到"
                   : pattern == "ready_queue"  ? "ready_queue / 就绪排队"
                                               : pattern)
               << " | " << t.value("transit_ms", "?") << " | " << t.value("queue_ms", "?")
               << " |\n";
        }
        if (!v.at("omitted").empty())
            md << "\nOmitted positions / 省略区间 " << v.at("omitted").dump() << "\n";
        md << "\n";
        if (c.at("experiments").empty()) continue;
        md << "### Queue experiment / 排队实验\n\n"
              "Only queue duration varies. Equal times use separate orders. "
              "仅改变排队时长，同刻分两种顺序。\n\n"
              "| ms | Order / 顺序 | Intent / 拟补 | Excess / 多拟补 | Result / 结论 "
              "|\n|---|---|---|---|---|\n";
        for (const auto& x : c.at("experiments")) {
            const auto& p = x.at("primary");
            md << "| " << show(x.at("queue_ms")) << " | " << show(x.at("order")) << " | "
               << show(p.at("intended")) << " | " << show(p.at("excess")) << " | "
               << show(p.at("observation")) << " |\n";
        }
        md << "\n";
    }
    md << "Rebuild / 复跑\n\n    " << show(data.at("command")) << "\n";
    return md.str();
}

std::string html(const Json& data, const std::string& md) {
    // The only dynamic text in the template is the inert payload and fallback.
    // Escape even though the projection already excludes free-form fields.
    std::string page(viewer);
    auto insert = [&](std::string marker, const std::string& value, bool json) {
        std::string safe;
        for (char c : value) {
            if (c == '<')
                safe += json ? "\\u003c" : "&lt;";
            else if (c == '>')
                safe += json ? "\\u003e" : "&gt;";
            else if (c == '&')
                safe += json ? "\\u0026" : "&amp;";
            else
                safe += c;
        }
        page.replace(page.find(marker), marker.size(), safe);
    };
    insert("<!--data-->", data.dump(), true);
    insert("<!--summary-->", md, false);
    return page;
}

void write(const fs::path& file, const std::string& text) {
    std::ofstream out;
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.open(file, std::ios::binary);
    out << text;
    out.close();
}
} // namespace

Json report(const fs::path& input, const fs::path& compare, const fs::path& out) {
    if (input.empty() || out.empty() || fs::exists(out))
        throw std::invalid_argument("report needs --case and a new --dir");
    Json data{
        {"schema", "race-review/1"},
        {"tool", MARKETREPLAY_VERSION},
        // Reserved for independently correlated executor evidence. Timing
        // fields from a simulated callback cannot establish a thread cause.
        {"executor_diagnosis", nullptr},
        {"cases", Json::array({capture(input)})},
        {"command", compare.empty()
                        ? "marketreplay race report --case INPUT --dir NEW_DIR"
                        : "marketreplay race report --case INPUT --compare SECOND --dir NEW_DIR"}};
    if (!compare.empty()) data["cases"].push_back(capture(compare));
    auto md = markdown(data);
    auto page = html(data, md);
    if (!fs::create_directories(out)) throw std::invalid_argument("choose a new --dir");
    write(out / "report.json", data.dump(2) + "\n");
    write(out / "report.md", md);
    write(out / "report.html", page);
    return {{"schema", "race-review/1"},
            {"status", "rendered"},
            {"files", {"report.json", "report.md", "report.html"}}};
}
} // namespace marketreplay::race

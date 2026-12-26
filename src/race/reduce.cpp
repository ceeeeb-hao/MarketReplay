#include "reduce.hpp"

#include <algorithm>
#include <chrono>
#include <set>
#include <stdexcept>

namespace marketreplay::race {
namespace {
using std::to_string;
using Clock = std::chrono::steady_clock;

std::string id(const Frame& f) {
    return f.event.at("event_id").get<std::string>();
}

// Full report equality includes every action, amount and before/after state.
// Keep both sides of a disagreement. Later agreement must never mask drift.
Json repeat(const Scenario& s, const Run& run, Json first) {
    const unsigned count = first.at("observation") == "violation" ? 13 : 3;
    for (unsigned i = 1; i < count; ++i) {
        auto next = run(s);
        if (next != first)
            throw Drift{Json{{"consumer", s.manifest.at("consumer")},
                             {"identical_attempts", to_string(i)},
                             {"first", std::move(first)},
                             {"different_attempt", to_string(i + 1)},
                             {"different", std::move(next)}}};
    }
    return first;
}

Scenario guarded(const Scenario& s) {
    auto control = s;
    control.manifest["consumer"] = "guarded/1";
    return control;
}

// The schedule may get shorter. The order, triggering delivery, actual fills,
// decision and direction of error must stay fixed. Only positions and times vary.
Json signature(const Scenario& s, const Json& report) {
    const auto& checks = report.at("checks");
    const auto& final = report.at("final");
    // Peer retries can credit a fill twice even when distinct fills reconcile.
    // Preserve the exact trigger, action, amounts and any secondary issues.
    if (report.contains("peer_sha256") && report.at("observation") == "violation" &&
        checks.at("Q1") == "no_violation_in_scope" && checks.at("Q2") == "violation" &&
        checks.at("Q3") == "no_violation_in_scope" && report.at("gaps").empty() && s.filled &&
        final.at("known") == to_string(*s.filled) && final.at("terminal") == true) {
        auto issues = report.at("violations");
        for (auto& issue : issues) {
            const auto& reason = issue.at("reason");
            if (reason != "duplicate_fill" && reason != "duplicate_intent" &&
                reason != "duplicate_terminal" && reason != "excess_intent")
                return nullptr;
            issue.erase("at");
            issue.erase("tie");
        }
        auto contract = s.manifest;
        contract.erase("mode");
        contract["consumer"] = "external/1";
        return {{"peer_sha256", report.at("peer_sha256")},
                {"contract", contract},
                {"trigger", issues.at(0).at("event_id")},
                {"issues", issues},
                {"settled", final}};
    }
    if (report.at("observation") != "violation" || checks.at("Q1") != "no_violation_in_scope" ||
        checks.at("Q2") != "no_violation_in_scope" || checks.at("Q3") != "violation" || !s.filled ||
        final.at("known") != to_string(*s.filled) || !final.at("terminal").get<bool>())
        return nullptr;
    auto issues = report.at("violations");
    const auto& first = issues.at(0);
    if (first.at("reason") != "unaligned_terminal" ||
        number(first, "published") >= number(first, "declared"))
        return nullptr;
    auto pos = std::find_if(s.frames.begin(), s.frames.end(), [&](const auto& f) {
        return f.event.at("event_id") == first.at("event_id");
    });
    if (pos == s.frames.end() || pos->input.kind != "terminal") return nullptr;
    for (auto& issue : issues) {
        if (issue.at("event_id") != id(*pos) ||
            (issue.at("reason") != "unaligned_terminal" && issue.at("reason") != "excess_intent"))
            return nullptr;
        issue.erase("at");
        issue.erase("tie");
    }
    const auto& m = s.manifest;
    Json key = {{"order_key", m.at("order_key")},
                {"consumer", m.at("consumer")},
                {"checks", m.at("checks")},
                {"contract", m.at("contract")},
                {"initial", m.at("initial")},
                {"unit", m.at("unit")},
                {"facts", m.at("facts")},
                {"trigger", id(*pos)},
                {"kind", "terminal"},
                {"direction", "published_below_declared"},
                {"issues", issues},
                {"settled", final}};
    if (report.contains("peer_sha256")) {
        key["consumer"] = "external/1";
        key["peer_sha256"] = report.at("peer_sha256");
    }
    return key;
}

bool guarded_ok(const Json& r) {
    return r.at("observation") == "no_violation_in_scope" && r.at("violations").empty() &&
           r.at("gaps").empty() && r.at("final").at("terminal") == true;
}

// Revalidate with exactly the same parser as a replay from disk. Only tie
// indexes and logical positions are rebased. Never delete a requires edge.
Scenario rebuild(const Scenario& s, const std::vector<Frame>& frames) {
    Json events = Json::array(), choices = Json::array();
    const bool logical = s.manifest.at("clock") == "logical-step";
    Maybe last;
    Number tie = 0;
    for (const auto& f : frames) {
        const auto at = logical ? choices.size() + 1 : f.at;
        tie = last == at ? tie + 1 : 0;
        events.push_back(f.event);
        choices.push_back({{"event_id", id(f)}, {"at", to_string(at)}, {"tie", to_string(tie)}});
        last = at;
    }
    auto m = s.manifest;
    m["mode"] = "counterfactual";
    return parse_scenario(std::move(m), events, choices);
}

std::string test(const Scenario& base, const std::vector<Frame>& frames, const Json& target,
                 const Run& run, Scenario& accepted) {
    Scenario candidate;
    try {
        candidate = rebuild(base, frames);
    } catch (const std::invalid_argument& e) {
        return std::string("invalid: ") + e.what();
    }
    auto first = run(candidate);
    if (signature(candidate, first) != target) return "signature_or_settlement_changed";
    repeat(candidate, run, std::move(first));
    auto control = guarded(candidate);
    if (!guarded_ok(repeat(control, run, run(control)))) return "control_failed";
    accepted = std::move(candidate);
    return {};
}

Number switches(const std::vector<Frame>& frames) {
    Number n = 0;
    for (std::size_t i = 1; i < frames.size(); ++i)
        if (frames[i - 1].event.at("source") != frames[i].event.at("source")) ++n;
    return n;
}

struct Reducer {
    const Scenario& original;
    const ReductionBudget limits;
    const Run& run;
    const Json target;
    Scenario current;
    Clock::time_point start = Clock::now();
    Json attempts = Json::array();
    std::string stop;
    Number accepted = 0;

    Reducer(const Scenario& s, ReductionBudget b, const Run& runner, Json expected)
        : original(s), limits(b), run(runner), target(std::move(expected)), current(s) {}

    bool exhausted() {
        if (attempts.size() >= limits.attempts)
            stop = "max_attempts";
        else if (Clock::now() - start >= std::chrono::milliseconds(limits.timeout_ms))
            stop = "timeout_ms";
        return !stop.empty();
    }

    bool attempt(const std::vector<Frame>& frames, Json edit) {
        if (exhausted()) return false;
        Scenario candidate;
        const auto reason = test(current, frames, target, run, candidate);
        edit["accepted"] = reason.empty();
        if (!reason.empty()) edit["reason"] = reason;
        attempts.push_back(std::move(edit));
        if (!reason.empty()) return false;
        current = std::move(candidate);
        ++accepted;
        return true;
    }

    bool remove_ids(const std::string& stage, const std::set<std::string>& ids) {
        if (ids.empty() || exhausted()) return false;
        std::vector<Frame> kept;
        for (const auto& f : current.frames)
            if (!ids.contains(id(f))) kept.push_back(f);
        if (kept.size() == current.frames.size()) return false;
        return attempt(kept, {{"stage", stage}, {"remove", ids}});
    }

    void trim_suffix() {
        // The first bad intent is not the end of the observation window.
        // Keep the first credit of every distinct fill through final settlement.
        std::size_t end = 0;
        std::set<std::string> seen;
        for (std::size_t i = 0; i < current.frames.size(); ++i) {
            const auto& f = current.frames[i];
            if (f.event.at("event_id") == target.at("trigger") ||
                (f.input.kind == "trade" && seen.insert(f.input.trade_id).second))
                end = i + 1;
        }
        std::set<std::string> tail;
        for (std::size_t i = end; i < current.frames.size(); ++i)
            tail.insert(id(current.frames[i]));
        remove_ids("suffix", tail);
    }

    void groups(bool orders) {
        std::map<Json, std::set<std::string>> groups;
        for (const auto& f : current.frames) {
            const auto& key = f.event.at("order_key");
            if (orders && key != current.manifest.at("order_key")) groups[key].insert(id(f));
            if (!orders && f.event.contains("work_id"))
                groups[Json::array({key, f.event.at("work_id")})].insert(id(f));
        }
        // Busy captures may contain hundreds of unrelated orders. Try them
        // together before spending the budget on individual order groups.
        if (orders && groups.size() > 1) {
            std::set<std::string> background;
            for (const auto& entry : groups)
                background.insert(entry.second.begin(), entry.second.end());
            if (remove_ids("background", background) || !stop.empty()) return;
        }
        for (const auto& [key, members] : groups) {
            if (!orders && members.size() < 2) continue;
            remove_ids(orders ? "order" : "work", members);
            if (!stop.empty()) break;
        }
    }

    void chunks() {
        for (auto width = (current.frames.size() + 1) / 2; width > 1 && stop.empty();
             width = (width + 1) / 2) {
            for (std::size_t i = 0; i < current.frames.size() && stop.empty();) {
                std::set<std::string> ids;
                for (auto j = i; j < std::min(current.frames.size(), i + width); ++j)
                    ids.insert(id(current.frames[j]));
                if (!remove_ids("chunk", ids)) i += width;
            }
        }
    }

    bool remove_one() {
        for (std::size_t i = 0; i < current.frames.size() && stop.empty(); ++i)
            if (remove_ids("single", {id(current.frames[i])})) return true;
        return false;
    }

    bool coalesce() {
        // An adjacent swap preserves the middle boundary. Prefer removing
        // both outer boundaries (ABAB -> AABB) over a one-switch saving.
        const auto& rows = current.frames;
        auto different = [&](std::size_t i, std::size_t j) {
            return int(rows[i].event.at("source") != rows[j].event.at("source"));
        };
        for (int goal : {2, 1}) {
            for (std::size_t i = 1; i < rows.size() && stop.empty(); ++i) {
                if (rows[i].at != rows[i - 1].at) continue;
                int gain = 0;
                if (i > 1) gain += different(i - 2, i - 1) - different(i - 2, i);
                if (i + 1 < rows.size()) gain += different(i, i + 1) - different(i - 1, i + 1);
                if (gain != goal) continue;
                auto candidate = rows;
                std::swap(candidate[i], candidate[i - 1]);
                if (attempt(candidate,
                            {{"stage", "switch"}, {"swap", {id(rows[i - 1]), id(rows[i])}}}))
                    return true;
            }
        }
        return false;
    }

    // Sweep discrete remaining delays, including the exact preceding callback
    // boundary. Preserve processing duration and all earlier lifecycle points.
    bool shorten() {
        for (std::size_t i = 0; i < current.frames.size() && stop.empty(); ++i) {
            const auto& f = current.frames[i];
            if (f.input.kind != "trade") continue;
            const auto floor = i ? current.frames[i - 1].at : 0;
            for (bool queue : {true, false}) {
                auto begin = optional_number(f.event, queue ? "ready_ts" : "send_ts");
                auto end = optional_number(f.event, queue ? "start_ts" : "recv_ts");
                if (!begin || !end || *begin == *end || f.at == floor) continue;
                const Number delay = *end - *begin;
                const Number minimum = delay - std::min(delay, f.at - floor);
                std::set<Number> grid{0, 1, 2, 3, 4, 5, 8, 10, minimum};
                for (auto value : grid) {
                    if (value >= delay || value < minimum) continue;
                    auto rows = current.frames;
                    auto& row = rows[i];
                    const auto delta = delay - value;
                    row.at -= delta;
                    for (auto field : {"recv_ts", "ready_ts", "start_ts", "end_ts"}) {
                        if (queue && (std::string_view(field) == "recv_ts" ||
                                      std::string_view(field) == "ready_ts"))
                            continue;
                        if (auto time = optional_number(row.event, field))
                            row.event[field] = to_string(*time - delta);
                    }
                    if (attempt(rows, {{"stage", queue ? "queue" : "transit"},
                                       {"event_id", id(f)},
                                       {"from", to_string(delay)},
                                       {"to", to_string(value)}}))
                        return true;
                    if (!stop.empty()) return false;
                }
            }
        }
        return false;
    }

    Reduction finish() {
        trim_suffix();
        if (stop.empty()) groups(true);
        if (stop.empty()) groups(false);
        chunks();
        // Every accepted edit strictly decreases size, switches, or delay.
        // Start the single-deletion proof over after any later change.
        while (stop.empty() && (remove_one() || coalesce() || shorten())) {
        }
        auto final = confirm(current, run);
        if (final.signature != target)
            throw Drift{Json{{"reason", "signature_changed_after_reduction"},
                             {"before", target},
                             {"after", final.signature}}};
        Json mapping = Json::object();
        auto positions = [&](const Scenario& s, const std::string& key) {
            for (std::size_t i = 0; i < s.frames.size(); ++i) {
                const auto& f = s.frames[i];
                auto& row = mapping[id(f)];
                row[key] = {{"position", to_string(i + 1)},
                            {"at", to_string(f.at)},
                            {"tie", f.choice.at("tie")}};
                if (key == "original") row["reduced"] = nullptr;
            }
        };
        positions(original, "original");
        positions(current, "reduced");
        Json log{{"status", stop.empty() ? "one_minimal" : "reduced"},
                 {"stop", stop.empty() ? Json(nullptr) : Json(stop)},
                 {"original_events", to_string(original.frames.size())},
                 {"events", to_string(current.frames.size())},
                 {"original_switches", to_string(switches(original.frames))},
                 {"switches", to_string(switches(current.frames))},
                 {"max_attempts", to_string(limits.attempts)},
                 {"timeout_ms", to_string(limits.timeout_ms)},
                 {"accepted", to_string(accepted)},
                 {"attempts", std::move(attempts)}};
        return {std::move(current), std::move(final), std::move(mapping), std::move(log)};
    }
};
} // namespace

Witness confirm(const Scenario& s, const Run& run) {
    auto failure = repeat(s, run, run(s));
    auto key = signature(s, failure);
    if (key.is_null())
        throw NoWitness{"expected a settled early-terminal violation with consistent IOC facts",
                        std::move(failure)};
    auto safe = guarded(s);
    auto control = repeat(safe, run, run(safe));
    if (!guarded_ok(control))
        throw NoWitness{"guarded control did not settle safely", std::move(failure)};
    return {std::move(key), std::move(failure), std::move(control)};
}

Reduction minimize(const Scenario& s, ReductionBudget limits, const Run& run) {
    if (!s.target) throw std::invalid_argument("recorded drains cannot be reduced as a model");
    auto initial = confirm(s, run);
    return Reducer(s, limits, run, std::move(initial.signature)).finish();
}

bool deletion_minimal(const Scenario& s, const Json& key) {
    for (std::size_t i = 0; i < s.frames.size(); ++i) {
        auto frames = s.frames;
        frames.erase(frames.begin() + static_cast<std::ptrdiff_t>(i));
        Scenario candidate;
        if (test(s, frames, key, evaluate, candidate).empty()) return false;
    }
    return true;
}
} // namespace marketreplay::race

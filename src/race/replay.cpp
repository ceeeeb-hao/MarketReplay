#include "model.hpp"

#include <algorithm>
#include <set>

namespace marketreplay::race {
namespace {
using std::to_string;

struct Checks {
    Json issues = Json::array();
    Json gaps = Json::array();
    std::set<std::string> failed, incomplete;

    void fail(std::string q, std::string reason, const Json& where,
              Json evidence = Json::object()) {
        failed.insert(q);
        evidence.update(where);
        evidence["check"] = q;
        evidence["reason"] = reason;
        issues.push_back(std::move(evidence));
    }

    void gap(std::string q, std::string reason, Json where = Json::object()) {
        incomplete.insert(q);
        where["check"] = q;
        where["reason"] = reason;
        gaps.push_back(std::move(where));
    }

    std::string result(const std::string& q) const {
        if (failed.contains(q)) return "violation";
        if (incomplete.contains(q)) return "inconclusive";
        return "no_violation_in_scope";
    }
};

void conservation(const Scenario& s, Checks& checks) {
    const auto facts = s.manifest.value("facts", Json::object());
    const auto requested = optional_number(facts, "requested");
    const auto canceled = optional_number(facts, "canceled");
    const auto active = optional_number(facts, "active");
    const auto cumulative = optional_number(facts, "cumulative");
    const Json where{{"stage", "facts"}};
    if (!requested || !canceled || !active || !cumulative || !s.filled)
        checks.gap("Q1", "incomplete_ioc_facts");
    if (active && *active != 0) checks.fail("Q1", "active_remainder", where);
    if (s.filled && cumulative && *s.filled != *cumulative)
        checks.fail("Q1", "cumulative_mismatch", where, {{"filled", to_string(*s.filled)}});
    if (requested && canceled && s.filled && add(*s.filled, *canceled) != *requested)
        checks.fail("Q1", "quantity_mismatch", where, {{"filled", to_string(*s.filled)}});
}

// Reconstruct what was visible from the outputs alone, including historical
// drains. A later alignment must never erase an earlier unsafe publication.
struct Observer {
    const Scenario& s;
    Checks checks;
    Ledger delivered, published;
    Number known = 0, intended = 0;
    Maybe terminal_at, cumulative;
    bool notified = false, reconciled = false, missing = false;
    Json where;

    explicit Observer(const Scenario& scenario) : s(scenario) {
        conservation(s, checks);
        if (!s.target)
            checks.gap("Q4", "no_strategy_observation");
        else if (!s.filled)
            checks.gap("Q4", "unknown_fact_fills");
    }

    Json state() const {
        Json view{{"known", to_string(known)}, {"terminal", notified}, {"complete", !missing}};
        if (s.target) {
            view["intended"] = to_string(intended);
            view["reconciling"] = reconciled;
        }
        return view;
    }

    void receive(const Message& msg, Number at) {
        if (msg.kind == "trade") {
            const auto [it, fresh] = delivered.emplace(msg.trade_id, *msg.qty);
            if (!fresh && it->second != *msg.qty)
                checks.fail("Q2", "conflicting_trade", where, {{"trade_id", msg.trade_id}});
            if (s.facts &&
                (!s.facts->contains(msg.trade_id) || s.facts->at(msg.trade_id) != *msg.qty))
                checks.fail("Q1", "trade_disagrees_with_facts", where,
                            {{"trade_id", msg.trade_id}});
        } else if (msg.kind == "terminal") {
            if (!terminal_at) {
                terminal_at = at;
                cumulative = msg.qty;
            } else if (msg.qty != cumulative) {
                if (msg.qty && cumulative)
                    checks.fail("Q2", "conflicting_terminal", where);
                else
                    checks.gap("Q2", "incomplete_terminal_retry", where);
            }
            Maybe declared;
            if (s.manifest.contains("facts"))
                declared = optional_number(s.manifest.at("facts"), "cumulative");
            if (msg.qty && ((s.filled && msg.qty != s.filled) || (declared && msg.qty != declared)))
                checks.fail("Q1", "terminal_disagrees_with_facts", where);
        }
    }

    void lost_drain() {
        missing = true;
        checks.gap("Q2", "missing_drain", where);
        checks.gap("Q3", "missing_drain", where);
    }

    Json apply(const Message& msg, Number at) {
        Json action{{"kind", msg.kind}, {"before", state()}};
        if (msg.kind == "trade") {
            action["trade_id"] = msg.trade_id;
            action["qty"] = to_string(*msg.qty);
            const auto [it, fresh] = published.emplace(msg.trade_id, *msg.qty);
            if (fresh)
                known = add(known, *msg.qty);
            else
                checks.fail("Q2", it->second == *msg.qty ? "duplicate_fill" : "conflicting_fill",
                            where, {{"trade_id", msg.trade_id}});
            if (delivered.contains(msg.trade_id) && delivered.at(msg.trade_id) != *msg.qty)
                checks.fail("Q2", "publication_conflict", where);
        } else if (msg.kind == "terminal") {
            if (notified) checks.fail("Q2", "duplicate_terminal", where);
            notified = true;
            if (terminal_at) action["wait"] = to_string(at - *terminal_at);
            if (!cumulative)
                checks.gap("Q3", "unknown_cumulative", where);
            else if (!missing && *cumulative != known)
                checks.fail(
                    "Q3", "unaligned_terminal", where,
                    {{"declared", to_string(*cumulative)}, {"published", to_string(known)}});
        } else if (msg.kind == "intent") {
            if (intended) checks.fail("Q2", "duplicate_intent", where);
            intended = add(intended, *msg.qty);
            action["qty"] = to_string(*msg.qty);
            if (s.filled) {
                const Number limit = *s.target - std::min(*s.target, *s.filled);
                if (intended > limit)
                    checks.fail("Q4", "excess_intent", where,
                                {{"excess", to_string(intended - limit)},
                                 {"intended", to_string(intended)},
                                 {"limit", to_string(limit)}});
            }
        } else {
            reconciled = true;
            action["reason"] = cumulative ? "unmatched_details" : "unknown_cumulative";
            action["automatic_replacement"] = false;
            if (terminal_at) action["wait"] = to_string(at - *terminal_at);
        }
        action["after"] = state();
        return action;
    }

    Json report(Json timeline) {
        if (!notified && !reconciled)
            checks.gap("Q3", terminal_at ? "pending_terminal" : "no_terminal");
        if (reconciled && !notified) checks.gap("Q3", "timeout_reconciliation");
        Json results = Json::object();
        for (auto q : {"Q1", "Q2", "Q3", "Q4"}) results[q] = checks.result(q);
        bool failed = false, unknown = false;
        for (const auto& q : s.manifest.at("checks")) {
            failed |= checks.failed.contains(q.get<std::string>());
            unknown |= checks.incomplete.contains(q.get<std::string>());
        }
        return {{"schema", "race-report/1"},
                {"case", s.manifest},
                {"execution", "completed"},
                {"coverage", {{"kind", "specified_order"}, {"schedules", "1"}, {"search", false}}},
                {"stability", "not_checked"},
                {"unsupported", Json::array()},
                {"observation", failed    ? "violation"
                                : unknown ? "inconclusive"
                                          : "no_violation_in_scope"},
                {"checks", results},
                {"gaps", checks.gaps},
                {"violations", checks.issues},
                {"first_violation", checks.issues.empty() ? Json(nullptr) : checks.issues.front()},
                {"timeline", std::move(timeline)},
                {"final", state()}};
    }
};

// Descriptive timing only. A frame index or venue timestamp is never a
// substitute for a missing point on the local virtual clock.
Json timing(const Frame& frame, Maybe terminal) {
    Json result{{"pattern", "unknown"}};
    const auto& e = frame.event;
    for (auto key : {"send_ts", "recv_ts", "ready_ts", "start_ts", "end_ts"})
        if (!e.contains(key)) result["missing"].push_back(key);
    const auto send = optional_number(e, "send_ts");
    const auto recv = optional_number(e, "recv_ts");
    const auto ready = optional_number(e, "ready_ts");
    const auto start = optional_number(e, "start_ts");
    const auto end = optional_number(e, "end_ts");
    if (send && recv) result["transit_ms"] = to_string(*recv - *send);
    if (start && ready) result["queue_ms"] = to_string(*start - *ready);
    if (start && end) result["service_ms"] = to_string(*end - *start);
    if (terminal && recv && ready && start && end) {
        if (*end < *terminal)
            result["pattern"] = "on_time";
        else if (*end == *terminal)
            result["pattern"] = "tie";
        else if (*recv > *terminal)
            result["pattern"] = "late_arrival";
        else if (*ready <= *terminal && *start > *terminal)
            result["pattern"] = "ready_queue";
    }
    return result;
}
} // namespace

Json replay(const std::filesystem::path& directory, const std::string& consumer) {
    return evaluate(load(directory, consumer));
}

static Json evaluate_impl(const Scenario& s, const Drains* drains) {
    const bool logical = s.manifest.at("clock") == "logical-step";
    Observer observer(s);
    std::optional<Consumer> model;
    if (!drains && s.target) model.emplace(s.manifest.at("consumer").get<std::string>(), *s.target);
    Json timeline = Json::array();
    Number seq = 0;
    for (const auto& f : s.frames) {
        observer.where = f.choice;
        observer.receive(f.input, f.at);
        Json step{{"choice", f.choice}, {"event", f.event}, {"before", observer.state()}};
        if (drains || model || f.published) {
            auto& actions = step["actions"] = Json::array();
            const auto outputs = drains  ? drains->at(timeline.size())
                                 : model ? model->deliver(f.input)
                                         : *f.published;
            for (const auto& output : outputs) {
                if (!model && !drains) {
                    const auto actual = number(f.event.at("published").at(actions.size()), "seq");
                    if (actual != seq + 1 && !observer.missing) observer.lost_drain();
                    seq = actual;
                }
                observer.where["action"] = to_string(actions.size() + 1);
                auto action = observer.apply(output, f.at);
                if (logical)
                    action.erase("wait");
                else if (model || drains)
                    action["publish_ts"] = to_string(f.at);
                actions.push_back(std::move(action));
            }
        } else {
            observer.lost_drain();
        }
        step["after"] = observer.state();
        timeline.push_back(std::move(step));
    }
    // Only the post-run diagnostic sees the complete schedule.
    for (std::size_t i = 0; i < s.frames.size(); ++i)
        if (!logical && s.frames[i].input.kind == "trade")
            timeline[i]["timing"] = timing(s.frames[i], observer.terminal_at);
    return observer.report(std::move(timeline));
}

Json evaluate(const Scenario& s) {
    return evaluate_impl(s, nullptr);
}

Json observe(const Scenario& s, const Drains& outputs) {
    if (outputs.size() != s.frames.size()) throw std::invalid_argument("incomplete observations");
    return evaluate_impl(s, &outputs);
}
} // namespace marketreplay::race

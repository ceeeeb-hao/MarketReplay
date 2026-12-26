#include "check.hpp"
#include "explore.hpp"
#include "reduce.hpp"
#include "../cli/digest.hpp"

#include <fstream>

namespace marketreplay::race {
namespace {
namespace fs = std::filesystem;
using std::to_string;
constexpr auto clean = "no_violation_in_scope";

void write(const fs::path& path, const Json& data, bool lines = false) {
    std::ofstream out;
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out.open(path, std::ios::binary);
    if (lines) {
        for (const auto& row : data) out << row.dump() << '\n';
    } else {
        out << data.dump(2) << '\n';
    }
    out.close();
}

Json choices(const Scenario& s) {
    Json rows = Json::array();
    for (const auto& f : s.frames) rows.push_back(f.choice);
    return rows;
}

// This private input copy must be rerun with an explicitly selected peer.
// Never embed executable paths or turn the case into a script.
void reproduce(const fs::path& dir, const Scenario& s) {
    if (!fs::create_directory(dir)) throw std::runtime_error("cannot create repro");
    Json events = Json::array();
    for (const auto& f : s.frames) events.push_back(f.event);
    write(dir / "case.json", s.manifest);
    write(dir / "events.jsonl", events, true);
    write(dir / "schedule.jsonl", choices(s), true);
}

std::string fingerprint(const Scenario& s) {
    cli::Digest hash;
    hash.add(s.manifest.dump());
    for (const auto& f : s.frames) {
        hash.add(f.event.dump());
        hash.add(f.choice.dump());
    }
    return hash.hex();
}

Json evidence(const Scenario& s, const Json& r) {
    return {
        {"observation", r.at("observation")}, {"choices", choices(s)}, {"checks", r.at("checks")},
        {"violations", r.at("violations")},   {"gaps", r.at("gaps")},  {"final", r.at("final")}};
}

struct Check {
    const fs::path out;
    const CheckLimits limits;
    Peer& peer;
    Json result = {{"schema", "order-check/1"},     {"tool", MARKETREPLAY_VERSION},
                   {"protocol", "order-peer/1"},    {"mode", "fixed"},
                   {"stability", "not_checked"},    {"steps", Json::array()},
                   {"observation", "inconclusive"}, {"gaps", Json::array()}};

    void begin(const char* phase, const Scenario& s) {
        result["steps"].push_back({{"phase", phase},
                                   {"input_sha256", fingerprint(s)},
                                   {"tool", MARKETREPLAY_VERSION},
                                   {"exit_code", nullptr}});
    }
    void end(int rc) { result["steps"].back()["exit_code"] = rc; }

    Json done(int code, const char* status) {
        if (result["steps"].back()["exit_code"].is_null()) end(code);
        result["status"] = status;
        result["exit_code"] = code;
        result["processes"] = peer.processes;
        result["trials"] = peer.trials;
        result["peer_sha256"] = peer.digest;
        if (code && result.at("stability") != "repeatable") result["observation"] = "inconclusive";
        write(out / "result.json", result);
        return result;
    }

    Json stable(const Scenario& s) {
        auto r = peer.run(s);
        const int count = r.at("observation") == "violation" ? 13 : 3;
        for (int i = 1; i < count; ++i) peer.run(s); // Peer compares all action drains.
        return r;
    }

    Json execute(const Scenario& input) {
        begin("validate", input);
        result["limits"] = {{"max_schedules", limits.schedules},
                            {"max_attempts", limits.attempts},
                            {"step_ms", limits.step_ms},
                            {"timeout_ms", limits.timeout_ms}};
        if (!input.target) throw Gap{"requires_synthetic_or_counterfactual_target"};
        if (input.manifest.at("clock") != "virtual-ms") throw Gap{"requires_virtual_ms"};
        if (input.frames.size() > 16) throw Gap{"event_limit_16"};
        if (input.manifest.at("checks").size() != 4) throw Gap{"requires_Q1_to_Q4"};
        end(0);
        // Fixed time only. The built-in policy is a parser placeholder. No
        // timer is derived from it and only the peer's actions reach observe().
        auto s = input;
        s.manifest["consumer"] = "eager/1";
        begin("replay", s);
        auto fixed = stable(s);
        result["baseline"] = evidence(s, fixed);
        end(fixed.at("observation") == clean ? 0 : 1);

        begin("explore", s);
        std::optional<Scenario> failure;
        if (fixed.at("observation") == "violation") failure = s;
        Json paths = Json::array();
        auto search = explore(
            s, {}, {16, 17, limits.schedules, limits.timeout_ms},
            [&](const Json& path) {
                paths.push_back({{"choices", path.at("choices")},
                                 {"observation", path.at("observation")},
                                 {"failure_prefix", path.at("failure_prefix")}});
            },
            [&](const Scenario& candidate) {
                if (&candidate == &s) return fixed; // Already checked specified order.
                auto r = stable(candidate);
                if (!failure && r.at("observation") == "violation") failure = candidate;
                return r;
            });
        result["coverage"] = search.summary.at("coverage");
        result["paths"] = std::move(paths);
        auto verdict = search.summary.at("observation");
        if (failure)
            verdict = "violation";
        else if (fixed.at("observation") != clean)
            verdict = "inconclusive";
        if (!result["coverage"]["complete"].get<bool>())
            result["gaps"].push_back("truncated_search");
        if (search.summary.at("representatives").contains("inconclusive"))
            result["incomplete_path"] = search.summary["representatives"]["inconclusive"];
        end(verdict == clean ? 0 : 1);

        if (failure) {
            begin("shrink", *failure);
            // Reducer requests guarded/1 explicitly for its independent control.
            // Pinning the candidate above prevents input metadata selecting it.
            Run run = [&](const Scenario& candidate) {
                if (candidate.manifest.at("consumer") == "guarded/1") return evaluate(candidate);
                return peer.run(candidate);
            };
            try {
                auto reduced = minimize(*failure, {limits.attempts, limits.timeout_ms}, run);
                result["reduction"] = reduced.log;
                result["mapping"] = reduced.mapping;
                result["signature"] = reduced.witness.signature;
                *failure = std::move(reduced.scenario);
                end(0);
            } catch (const NoWitness&) {
                result["reduction"] = {{"status", "not_reducible"}};
                end(1);
            }
            begin("regression", *failure);
            auto r = stable(*failure);
            if (r.at("observation") != "violation")
                throw Drift{Json{{"reason", "witness_disappeared"}}};
            result["witness"] = evidence(*failure, r);
            auto safe = *failure;
            safe.manifest["consumer"] = "guarded/1";
            auto control = evaluate(safe);
            result["guarded_control"] = evidence(safe, control);
            end(control.at("observation") == clean ? 0 : 1);
            write(out / "observations.json", r);
        }
        begin("finish", failure ? *failure : s);
        peer.finish();
        end(0);
        begin("report", failure ? *failure : s);
        if (failure) {
            reproduce(out / "repro", *failure);
            result["regression"] = {
                {"case", "repro"}, {"expected_exit", 0}, {"expected_observation", clean}};
        }
        result["stability"] = "repeatable";
        result["observation"] = verdict;
        end(0);
        return done(verdict == clean ? 0 : 1, "completed");
    }

    Json run(const Scenario& s) {
        try {
            return execute(s);
        } catch (const Gap& gap) {
            result["gaps"].push_back(gap.field);
            return done(1, "insufficient_evidence");
        } catch (const Drift& drift) {
            result["stability"] = "unstable";
            result["drift"] = drift.evidence;
            return done(1, "unstable");
        } catch (const cli::TimedOut&) {
            return done(3, "timeout");
        } catch (const std::ios_base::failure&) {
            throw;
        } catch (const std::exception&) {
            // Do not reflect arbitrary peer output, exception text or logs.
            return done(3, "execution_error");
        }
    }
};
} // namespace

Json check(const fs::path& dir, const fs::path& executable, const fs::path& out,
           CheckLimits limits) {
    if (!limits.schedules || !limits.step_ms || !limits.timeout_ms || !executable.is_absolute() ||
        !fs::is_regular_file(executable) || access(executable.c_str(), X_OK) || fs::exists(out))
        throw std::invalid_argument("expected absolute executable, new output and positive limits");
    for (auto file : {"case.json", "events.jsonl", "schedule.jsonl"}) {
        if (!fs::is_regular_file(dir / file) || fs::file_size(dir / file) > 256 * 1024)
            throw std::invalid_argument("check requires regular input files up to 256 KiB");
    }
    Scenario input;
    try {
        input = load(dir, {});
    } catch (const std::invalid_argument&) {
        // Field names and bad JSON fragments may contain arbitrary log text.
        throw std::invalid_argument("invalid order-events/1 scenario");
    }
    if (!fs::create_directories(out)) throw std::invalid_argument("output already exists");
    fs::permissions(out, fs::perms::owner_all);
    Peer peer(executable, limits);
    return Check{out, limits, peer}.run(input);
}
} // namespace marketreplay::race

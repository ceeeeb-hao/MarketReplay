#include "reduce.hpp"
#include "explore.hpp"
#include "../cli/digest.hpp"

#include <fstream>
#include <set>
#include <stdexcept>

namespace marketreplay::race {
namespace {
namespace fs = std::filesystem;
using std::to_string;
constexpr auto schema = "race-repro/1";
constexpr auto reducer = "settled-terminal/1";
constexpr auto instructions =
    "From the parent directory, replace DIR with this directory.\n"
    "marketreplay race verify --dir DIR\n"
    "marketreplay race replay --case DIR\n"
    "marketreplay race replay --case DIR --consumer guarded/1\n"
    "Expected exits: 0 (verified), 1 (violation), 0 (guarded control).\n"
    "A one_minimal result covers single deletions under the stored signature only.\n";

void check(bool ok, const std::string& reason) {
    if (!ok) throw std::invalid_argument(reason);
}

void write(const fs::path& path, const std::string& bytes) {
    std::ofstream out;
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out.open(path, std::ios::binary);
    out << bytes;
    out.close();
}

void save(const fs::path& path, const Json& value) {
    write(path, value.dump(2) + "\n");
}

// The manifest is data, never a source of file paths or commands.
Json hashes(const fs::path& dir) {
    Json digests = Json::object();
    for (const auto name :
         {"case.json", "events.jsonl", "schedule.jsonl", "expected.json", "failure.json",
          "control.json", "mapping.json", "reduction.json", "README.txt"}) {
        check(fs::is_regular_file(fs::symlink_status(dir / name)),
              std::string("missing or invalid ") + name);
        digests[name] = cli::file_digest(dir / name);
    }
    return digests;
}

std::string fingerprint(const Scenario& s) {
    cli::Digest digest;
    digest.add(s.manifest.dump());
    for (const auto& f : s.frames) {
        digest.add(f.event.dump());
        digest.add(f.choice.dump());
    }
    return digest.hex();
}

Json metadata(const Json& signature, const Json& files) {
    return {{"schema", schema},       {"tool", MARKETREPLAY_VERSION},
            {"rules", reducer},       {"consumer", signature.at("consumer")},
            {"control", "guarded/1"}, {"failure_runs", "13"},
            {"control_runs", "3"},    {"sha256", files}};
}

void create(const fs::path& out) {
    check(!out.empty() && fs::create_directories(out), "--dir must name a new directory");
}

void publish(const fs::path& out, const Reduction& result) {
    create(out);
    save(out / "case.json", result.scenario.manifest);
    std::string events, schedule;
    for (const auto& f : result.scenario.frames) {
        events += f.event.dump() + "\n";
        schedule += f.choice.dump() + "\n";
    }
    write(out / "events.jsonl", events);
    write(out / "schedule.jsonl", schedule);
    save(out / "expected.json", result.witness.signature);
    save(out / "failure.json", result.witness.failure);
    save(out / "control.json", result.witness.control);
    save(out / "mapping.json", result.mapping);
    save(out / "reduction.json", result.log);
    write(out / "README.txt", instructions);
    // Publish the completion marker last, only after a round-trip through
    // the same file reader a different developer will use.
    const auto copy = load(out, {});
    if (fingerprint(copy) != fingerprint(result.scenario))
        throw std::runtime_error("exported order-event data changed on reload");
    save(out / "manifest.json", metadata(result.witness.signature, hashes(out)));
}

Json unstable(const Drift& d) {
    return {{"execution", "stopped"},
            {"observation", "inconclusive"},
            {"stability", "unstable"},
            {"status", "unstable"},
            {"evidence", d.evidence}};
}

void validate_mapping(const Scenario& s, const Json& mapping, const Json& log) {
    check(mapping.is_object() && number(log, "original_events") == mapping.size() &&
              number(log, "events") == s.frames.size(),
          "inconsistent event counts");
    std::set<Number> original;
    std::size_t kept = 0;
    for (const auto& [key, row] : mapping.items()) {
        const auto index = number(row.at("original"), "position");
        check(index && index <= mapping.size() && original.insert(index).second,
              "bad original mapping");
        if (!row.at("reduced").is_null()) ++kept;
    }
    check(kept == s.frames.size(), "bad reduced mapping size");
    for (std::size_t i = 0; i < s.frames.size(); ++i) {
        const auto& choice = s.frames[i].choice;
        const auto& where = mapping.at(choice.at("event_id").get<std::string>()).at("reduced");
        check(number(where, "position") == i + 1 && where.at("at") == choice.at("at") &&
                  where.at("tie") == choice.at("tie"),
              "mapping does not describe replay");
    }
}
} // namespace

Json shrink(const fs::path& dir, const fs::path& trace, const std::string& consumer,
            const fs::path& out, ReductionBudget limits, const Run& run) {
    check(!out.empty() && !fs::exists(out), "--dir must name a new directory");
    Json replayed;
    auto source = trace.empty() ? load(dir, consumer) : materialize(dir, consumer, trace, replayed);
    // The alternate consumer could arm a different timer. Do not silently
    // discard this experiment option when exporting a fixed callback list.
    if (!trace.empty() && replayed.at("experiment").contains("timer_ms"))
        return {
            {"status", "not_reducible"},
            {"execution", "completed"},
            {"observation", replayed.at("observation")},
            {"reason", "a generated timer is policy-dependent; supply explicit timeout callbacks"}};
    try {
        auto result = minimize(source, limits, run);
        auto& log = result.log;
        log["source_sha256"] = fingerprint(source);
        if (!trace.empty()) {
            log["trace_sha256"] = cli::file_digest(trace);
            log["experiment"] = replayed.at("experiment");
        }
        publish(out, result);
        return {{"schema", schema},
                {"execution", "completed"},
                {"observation", "violation"},
                {"status", log.at("status")},
                {"stop", log.at("stop")},
                {"stability", "repeatable"},
                {"original_events", log.at("original_events")},
                {"events", log.at("events")},
                {"attempts", to_string(log.at("attempts").size())},
                {"accepted", log.at("accepted")},
                {"signature", result.witness.signature},
                {"control", "no_violation_in_scope"}};
    } catch (const NoWitness& n) {
        return {{"status", "not_reducible"},
                {"reason", n.reason},
                {"execution", "completed"},
                {"observation", n.report.at("observation")},
                {"checks", n.report.at("checks")}};
    } catch (const Drift& d) {
        create(out);
        auto evidence = unstable(d);
        save(out / "unstable.json", evidence);
        return evidence;
    }
}

Json verify(const fs::path& dir) try {
    check(fs::is_regular_file(fs::symlink_status(dir / "manifest.json")),
          "missing regular manifest");
    const auto manifest = read_object(dir / "manifest.json");
    auto files = hashes(dir);
    check(manifest.at("sha256") == files, "reproduction file digest mismatch");
    const auto expected = read_object(dir / "expected.json");
    check(manifest == metadata(expected, files), "incompatible tool, rules or consumer");
    auto s = load(dir, {});
    check(s.target.has_value(), "expected a synthetic or counterfactual consumer");
    const auto log = read_object(dir / "reduction.json");
    validate_mapping(s, read_object(dir / "mapping.json"), log);
    auto observed = confirm(s, evaluate);
    check(observed.signature == expected, "business signature changed");
    check(observed.failure == read_object(dir / "failure.json") &&
              observed.control == read_object(dir / "control.json"),
          "replayed evidence differs");
    if (log.at("status") == "one_minimal") {
        check(log.at("stop").is_null() && deletion_minimal(s, expected),
              "single deletion still possible");
    } else {
        check(log.at("status") == "reduced" &&
                  (log.at("stop") == "max_attempts" || log.at("stop") == "timeout_ms"),
              "bad reduction status");
    }
    return {{"schema", schema},           {"execution", "completed"},      {"status", "verified"},
            {"observation", "violation"}, {"reduction", log.at("status")}, {"failure_runs", "13"},
            {"control_runs", "3"},        {"signature", expected}};
} catch (const NoWitness& n) {
    throw std::invalid_argument(n.reason);
} catch (const Drift& d) {
    return unstable(d);
} catch (const Json::exception& e) {
    throw std::invalid_argument(e.what());
}
} // namespace marketreplay::race

#include "log.hpp"
#include "reader.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <sstream>

namespace marketreplay::cli {
namespace {
using Clock = std::chrono::steady_clock;
using Millis = std::chrono::milliseconds;
using Selection = std::vector<std::size_t>;
using std::to_string;

// Keep original row indexes throughout the search. Only the serialized
// trial gets fresh, consecutive positions. Time, command and order IDs stay put.
struct Source {
    Json header;
    std::vector<Event> rows;
    std::vector<Selection> depends;

    explicit Source(std::istream& input) {
        LogReader reader(input);
        header = reader.header();
        std::unordered_map<CommandId, std::size_t> first;
        std::unordered_map<OrderId, std::size_t> accepted;
        while (auto event = reader.next()) {
            auto i = rows.size();
            auto [request, fresh] = first.emplace(event->id, i);
            auto& dependencies = depends.emplace_back();
            // A retry or conflicting reuse must not turn into a first delivery.
            if (!fresh) dependencies.push_back(request->second);
            auto id = std::visit([](const auto& cmd) { return cmd.id; }, event->command);
            auto prior = accepted.find(id);
            if (prior != accepted.end()) dependencies.push_back(prior->second);
            else if (auto order = std::get_if<Order>(&event->command); fresh && order && order->valid())
                accepted.emplace(id, i);
            rows.push_back(std::move(*event));
        }
    }

    std::string render(const Selection& keep) const {
        std::string text = header.dump() + '\n';
        for (std::size_t i = 0; i < keep.size(); ++i) {
            auto row = rows[keep[i]].row;
            row["seq"] = to_string(i + 1);
            text += row.dump() + '\n';
        }
        return text;
    }

    // During chunk reduction remove orphaned descendants with their parent.
    // In the final single-deletion pass skip illegal deletions instead.
    Selection remove(const Selection& keep, std::size_t begin, std::size_t end, bool cascade) const {
        std::vector<bool> present(rows.size());
        Selection trial;
        for (std::size_t i = 0; i < keep.size(); ++i) {
            if (i >= begin && i < end) continue;
            auto index = keep[i];
            const auto& refs = depends[index];
            if (std::any_of(refs.begin(), refs.end(), [&](auto ref) { return !present[ref]; })) {
                if (!cascade) return {};
                continue;
            }
            present[index] = true;
            trial.push_back(index);
        }
        return trial;
    }

    // Preserve the triggering order's counterparties even when the first
    // differing field is just a price, or a recovery check fails after a fill.
    Json relationship(const Selection& keep, std::size_t pos) const {
        Session session;
        for (std::size_t i = 0; i <= pos; ++i) {
            const auto& r = rows[keep[i]];
            auto receipt = session.process(i + 1, r.id, r.command);
            if (i == pos) {
                return {{"command_id", r.row.at("command_id")}, {"order_id", r.row.at("order_id")},
                        {"operation", r.row.at("type")}, {"outcome", result(r.row, receipt).at("outcome")},
                        {"replayed", receipt.replayed}, {"trades", trade_rows(receipt.result.trades)}};
            }
        }
        throw std::logic_error("missing trigger");
    }
};

struct Observation {
    Json report;
    Json signature;
    std::size_t position;
};

std::size_t locate(const Selection& keep, std::size_t anchor) {
    auto found = std::lower_bound(keep.begin(), keep.end(), anchor);
    return found == keep.end() || *found != anchor ? keep.size() : found - keep.begin();
}

struct Replay {
    const Source& source;
    const Search& settings;
    Engine& candidate;

    Observation run(const Selection& keep, const std::string& text, unsigned timeout) const {
        Json report, signature;
        std::size_t pos = 0;
#ifdef __linux__
        if (settings.at) {
            pos = locate(keep, settings.at - 1);
            if (pos == keep.size()) return {};
            report = recovery_trial(text, pos + 1, settings.stage, timeout, settings.hook);
            if (report.at("status") == "timeout") throw TimedOut{};
            if (report.at("status") == "match") return {};
            if (report.at("status") != "mismatch")
                throw std::runtime_error("verifier failed: " + report.dump());
            signature = {{"kind", "recovery"}, {"stage", settings.stage},
                         {"check", report.at("check")}, {"fault", settings.fault}};
            // Absolute positions change during reduction. Preserve the signed
            // distance to the expected durable prefix for a watermark failure.
            if (report.at("check") == "recovered watermark mismatch")
                signature["offset"] = std::stoll(report.at("actual").get<std::string>()) -
                                      std::stoll(report.at("expected").get<std::string>());
        } else
#endif
        {
            std::istringstream input(text);
            std::ostringstream output;
            auto reference = make_reference();
            if (compare(input, output, *reference, candidate, settings.candidate,
                        settings.mode, Clock::now() + Millis(timeout)) == 0)
                return {};
            report = Json::parse(output.str());
            pos = decimal<std::size_t>(report.at("seq").get<std::string>(), "seq") - 1;
            signature = {{"kind", "comparison"}, {"candidate", settings.candidate},
                         {"mode", settings.mode}, {"difference", report.at("difference")}};
        }
        signature["original_seq"] = keep.at(pos) + 1;
        signature["trigger"] = source.relationship(keep, pos);
        return {std::move(report), std::move(signature), pos};
    }
};

struct Reduction {
    const Replay& replay;
    const Observation& original;
    Selection keep;
    Deadline deadline;
    unsigned attempts = 0;
    unsigned timeouts = 0;
    bool exhausted = false;

    bool accept(Selection trial) {
        const auto& cfg = replay.settings;
        if (trial.empty() || locate(trial, original.position) == trial.size()) return false;
        auto remaining = std::chrono::duration_cast<Millis>(deadline - Clock::now()).count();
        if (attempts >= cfg.max_runs || remaining <= 0) {
            exhausted = true;
            return false;
        }
        ++attempts;
        try {
            auto observed = replay.run(trial, replay.source.render(trial),
                                       std::min<unsigned>(remaining, cfg.timeout_ms));
            if (observed.signature != original.signature) return false;
        } catch (const TimedOut&) {
            ++timeouts;
            return false;
        }
        keep = std::move(trial);
        return true;
    }

    void reduce() {
        if (original.position + 1 < keep.size())
            accept(Selection(keep.begin(), keep.begin() + original.position + 1));

        // Try progressively smaller contiguous blocks. Every accepted
        // deletion restarts partitioning against the new sequence.
        std::size_t partitions = 2;
        while (!exhausted && partitions < keep.size()) {
            auto width = (keep.size() + partitions - 1) / partitions;
            bool changed = false;
            for (std::size_t i = 0; !exhausted && i < keep.size(); i += width) {
                if (accept(replay.source.remove(keep, i, i + width, true))) {
                    changed = true;
                    break;
                }
            }
            partitions = changed ? 2 : partitions * 2;
        }
        // Removing an event may make an earlier event removable. Start
        // again after each success before claiming a local minimum.
        for (std::size_t i = 0; !exhausted && i < keep.size();) {
            if (accept(replay.source.remove(keep, i, i + 1, false))) i = 0;
            else ++i;
        }
        if (Clock::now() >= deadline) exhausted = true;
    }
};

void save(const std::filesystem::path& file, const std::string& text) {
    std::ofstream out;
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.open(file, std::ios::binary);
    out << text;
    out.close();
}
}  // namespace

int shrink(std::istream& input, std::ostream& output, Engine& candidate, const Search& cfg) {
    namespace fs = std::filesystem;
    const fs::path dir(cfg.directory);
    if (fs::exists(dir)) throw std::invalid_argument("reproduction directory already exists");
    Source source(input);
    if (cfg.at > source.rows.size()) throw std::invalid_argument("crash-at outside input");
    Selection all(source.rows.size());
    std::iota(all.begin(), all.end(), 0);
    Replay replay{source, cfg, candidate};
    auto initial = replay.run(all, source.render(all), cfg.timeout_ms);
    if (initial.signature.is_null()) {
        output << "{\"status\":\"no_failure\"}\n";
        return 1;
    }

    Reduction search{replay, initial, std::move(all), Clock::now() + Millis(cfg.budget_ms)};
    search.reduce();
    // Initial detection and this independent confirmation are mandatory
    // even with a zero search budget. Never export an unverified candidate.
    auto text = source.render(search.keep);
    auto verified = replay.run(search.keep, text, cfg.timeout_ms);
    if (verified.signature != initial.signature)
        throw std::runtime_error("failure did not reproduce on final replay");

    std::string binary = cfg.candidate == "indexed" && cfg.fault.empty()
                       ? "marketreplay" : "marketreplay_demo";
    std::string command = binary;
    if (cfg.at) {
        command += " verify-recovery --stage " + cfg.stage + " --crash-at " +
                   to_string(verified.position + 1);
        if (!cfg.fault.empty()) command += " --fault " + cfg.fault;
    } else {
        command += " compare --reference reference --candidate " + cfg.candidate +
                   " --mode " + cfg.mode;
    }
    command += " --input input.jsonl";
    auto mapping = Json::array();
    for (auto index : search.keep) mapping.push_back(index + 1);
    auto classification = search.exhausted || search.timeouts ? "best_found" : "one_minimal";
    Json manifest{{"status", "reproduced"}, {"minimality", classification},
                  {"original_count", source.rows.size()}, {"reduced_count", search.keep.size()},
                  {"original_seq", mapping}, {"trigger_seq", verified.position + 1},
                  {"attempts", search.attempts}, {"timeouts", search.timeouts},
                  {"budget_exhausted", search.exhausted}, {"max_runs", cfg.max_runs},
                  {"budget_ms", cfg.budget_ms}, {"timeout_ms", cfg.timeout_ms},
                  {"signature", verified.signature}, {"replay", command},
                  {"compiler", MR_COMPILER}, {"level_cache", bool(MR_LEVEL_CACHE)},
                  {"reference_version", MARKETREPLAY_VERSION}, {"candidate_version", MARKETREPLAY_VERSION},
                  {"rules", Session::rules_version}, {"cpp", __cplusplus}};
#ifdef __linux__
    manifest["platform"] = "Linux";
#elif defined(_WIN32)
    manifest["platform"] = "Windows";
#else
    manifest["platform"] = "other";
#endif
    if (!fs::create_directory(dir)) throw std::runtime_error("cannot create reproduction directory");
    save(dir / "input.jsonl", text);
    save(dir / "result.json", verified.report.dump(2) + "\n");
    save(dir / "README.md", "# MarketReplay reproduction\n\nUse version " MARKETREPLAY_VERSION
         " with " + binary + " on PATH. From this directory run\n\n```sh\n" + command +
         "\n```\n\nExpected exit 1. Compare the failure with result.json and the signature in manifest.json.\n");
    save(dir / "manifest.json", manifest.dump(2) + "\n");
    output << manifest.dump(2) << '\n';
    return 0;
}
}  // namespace marketreplay::cli

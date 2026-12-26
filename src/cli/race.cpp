#include "race.hpp"
#include "../race/explore.hpp"
#include "../race/reduce.hpp"
#include "../race/report.hpp"
#ifdef __linux__
#include "../race/check.hpp"
#endif

#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace marketreplay::cli {
namespace {
namespace fs = std::filesystem;
using race::Json;

void write(const fs::path& path, const Json& document) {
    std::ofstream out;
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out.open(path, std::ios::binary);
    out << document.dump(2) << '\n';
    out.close();
}

Json dispatch(int argc, char** argv) {
    const std::string command = argc > 2 ? argv[2] : "";
    if ((command != "explore" && command != "replay" && command != "shrink" &&
#ifdef __linux__
         command != "check" &&
#endif
         command != "verify" && command != "report") ||
        argc % 2 != 1)
        throw std::invalid_argument("usage: race replay|explore|shrink|verify|report [options]");
    std::map<std::string, std::string> options;
    for (int i = 3; i < argc; i += 2) {
        if (!std::string_view(argv[i]).starts_with("--") || !*argv[i + 1] ||
            std::string_view(argv[i + 1]).starts_with("--") ||
            !options.emplace(argv[i], argv[i + 1]).second)
            throw std::invalid_argument("missing value or duplicate option: " +
                                        std::string(argv[i]));
    }
    auto take = [&](const std::string& name, std::string fallback = {}) {
        auto opt = options.extract(name);
        return opt.empty() ? fallback : opt.mapped();
    };
    auto finish = [&] {
        if (!options.empty())
            throw std::invalid_argument("unexpected option: " + options.begin()->first);
    };
    if (command == "verify") {
        const auto bundle = take("--dir");
        finish();
        if (bundle.empty()) throw std::invalid_argument("--dir is required");
        return race::verify(bundle);
    }
    const auto dir = take("--case");
    if (command == "report") {
        const auto second = take("--compare");
        const auto out = take("--dir");
        finish();
        return race::report(dir, second, out);
    }
    const auto consumer = take("--consumer");
    if (dir.empty()) throw std::invalid_argument("--case is required");
    if (command == "replay") {
        const auto trace = take("--trace");
        finish();
        return trace.empty() ? race::replay(dir, consumer)
                             : race::replay_trace(dir, consumer, trace);
    }

    auto limit = [&](const std::string& name, race::Number& value, race::Number max) {
        auto raw = take(name);
        if (raw.empty()) return;
        value = race::number(Json{{name, raw}}, name);
        if (value > max) throw std::invalid_argument(name + " exceeds " + std::to_string(max));
    };
#ifdef __linux__
    if (command == "check") {
        race::CheckLimits limits;
        limit("--max-schedules", limits.schedules, 256);
        limit("--max-attempts", limits.attempts, 1000);
        limit("--timeout-ms", limits.timeout_ms, 120000);
        limit("--step-ms", limits.step_ms, 10000);
        const auto peer = take("--peer");
        const auto out = take("--dir");
        finish();
        if (peer.empty() || out.empty() || !consumer.empty())
            throw std::invalid_argument("check requires --peer and --dir, without --consumer");
        return race::check(dir, peer, out, limits);
    }
#endif
    if (command == "shrink") {
        race::ReductionBudget budget;
        limit("--max-attempts", budget.attempts, 100000);
        limit("--timeout-ms", budget.timeout_ms, 3600000);
        const auto trace = take("--trace");
        const auto out = take("--dir");
        finish();
        return race::shrink(dir, trace, consumer, out, budget);
    }
    race::Budgets budgets;
    limit("--max-events", budgets.events, 16);
    limit("--max-depth", budgets.depth, 17);
    limit("--max-schedules", budgets.schedules, 100000);
    limit("--timeout-ms", budgets.timeout_ms, 3600000);
    race::Experiment exp;
    exp.consumer = consumer;
    exp.mode = take("--mode", "fixed");
    if (const auto value = take("--exchange"); !value.empty()) {
        std::istringstream input(value);
        std::string id;
        if (value.back() == ',') throw std::invalid_argument("empty exchange ID");
        while (std::getline(input, id, ','))
            if (id.empty() || !exp.exchange.insert(id).second)
                throw std::invalid_argument("empty or duplicate exchange ID");
    }
    if (const auto delay = take("--timer-ms"); !delay.empty())
        exp.timer_ms = race::number(Json{{"delay", delay}}, "delay");
    const fs::path out = take("--dir");
    finish();
    if (!out.empty() && fs::exists(out))
        throw std::invalid_argument("--dir must name a new directory");

    // Stream completed traces, keeping only the representative paths in memory.
    std::ofstream paths;
    auto open = [&] {
        if (paths.is_open()) return;
        if (!fs::create_directories(out))
            throw std::invalid_argument("--dir must name a new directory");
        paths.exceptions(std::ios::badbit | std::ios::failbit);
        paths.open(out / "paths.jsonl", std::ios::binary);
    };
    auto result = race::explore(race::load(dir, {}), exp, budgets, [&](const Json& trace) {
        if (!out.empty()) {
            open();
            paths << trace.dump() << '\n';
        }
    });
    if (!out.empty()) {
        open();
        paths.close();
        write(out / "baseline.json", result.baseline);
        for (const auto& [name, trace] : result.witnesses) write(out / (name + ".json"), trace);
        write(out / "exploration.json", result.summary);
    }
    return result.summary;
}
} // namespace

int race_command(int argc, char** argv) {
    auto report = dispatch(argc, argv);
    std::cout << report.dump(2) << '\n' << std::flush;
    if (!std::cout) return 3;
    if (report.contains("exit_code")) return report.at("exit_code").get<int>();
    if (report.value("status", "") == "verified" || report.value("status", "") == "rendered")
        return 0;
    if (report.value("status", "") == "not_reducible") return 1;
    return report.at("observation") == "no_violation_in_scope" ? 0 : 1;
}
} // namespace marketreplay::cli

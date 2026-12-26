#pragma once

#include "input.hpp"

#include <functional>
#include <set>

namespace marketreplay::race {
struct Experiment {
    std::string mode = "fixed";
    std::set<std::string> exchange;
    Maybe timer_ms;
    std::string consumer;
};

struct Budgets {
    Number events = 8;
    Number depth = 17;
    Number schedules = 10000;
    Number timeout_ms = 60000;
};

struct Exploration {
    Json summary, baseline;
    std::map<std::string, Json> witnesses;
};

Exploration explore(const Scenario& original, const Experiment& experiment, const Budgets& budgets,
                    const std::function<void(const Json&)>& save_path, const Run& run = evaluate);

Json replay_trace(const std::filesystem::path& directory, const std::string& consumer,
                  const std::filesystem::path& trace);
Scenario materialize(const std::filesystem::path& directory, const std::string& consumer,
                     const std::filesystem::path& trace, Json& report);
} // namespace marketreplay::race

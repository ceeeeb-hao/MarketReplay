#pragma once

#include "input.hpp"

#include <functional>

namespace marketreplay::race {
struct ReductionBudget {
    Number attempts = 1000;
    Number timeout_ms = 30000;
};

// Each call must construct a fresh consumer. Tests can inject a deliberately
// drifting consumer without adding any runtime fault mode to the CLI.
using Run = std::function<Json(const Scenario&)>;

struct Witness {
    Json signature, failure, control;
};
struct Drift {
    Json evidence;
};
struct NoWitness {
    std::string reason;
    Json report;
};
struct Reduction {
    Scenario scenario;
    Witness witness;
    Json mapping, log;
};

Witness confirm(const Scenario& scenario, const Run& run);
Reduction minimize(const Scenario& scenario, ReductionBudget limits, const Run& run);
bool deletion_minimal(const Scenario& scenario, const Json& signature);
Json shrink(const std::filesystem::path& dir, const std::filesystem::path& trace,
            const std::string& consumer, const std::filesystem::path& out, ReductionBudget limits,
            const Run& run = evaluate);
Json verify(const std::filesystem::path& dir);
} // namespace marketreplay::race

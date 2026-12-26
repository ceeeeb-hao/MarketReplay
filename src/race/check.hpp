#pragma once

#include "input.hpp"
#include "../cli/channel.hpp"

#include <memory>

namespace marketreplay::race {
struct CheckLimits {
    Number schedules = 16, attempts = 64, timeout_ms = 30000, step_ms = 1500;
};

Json check(const std::filesystem::path& dir, const std::filesystem::path& executable,
           const std::filesystem::path& out, CheckLimits limits);

struct Gap {
    std::string field;
};

// One channel per reset-capable session, otherwise one process per trial.
class Peer {
    std::string path, cwd;
    unsigned step_ms;
    cli::Deadline deadline;
    std::unique_ptr<cli::Channel> channel;
    Json capabilities;
    std::map<std::string, std::string> seen;

    void start(Number target);

  public:
    const std::string digest;
    Number trials = 0, processes = 0;
    Peer(const std::filesystem::path& executable, CheckLimits limits);
    ~Peer();
    Json run(const Scenario& s);
    void finish();
};
} // namespace marketreplay::race

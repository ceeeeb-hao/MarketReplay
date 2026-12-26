#pragma once

#include "replay.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <vector>

namespace marketreplay::race {
using Json = nlohmann::json;
using Number = std::uint64_t;
using Maybe = std::optional<Number>;
using Ledger = std::map<std::string, Number>;

struct Message {
    std::string kind, trade_id;
    Maybe qty; // Per-trade quantity or the terminal's declared cumulative.
};

struct Frame {
    Json event, choice;
    Number at;
    Message input;
    std::optional<std::vector<Message>> published;
    std::size_t line = 0; // Source JSONL line, independent of callback order.
};

struct Scenario {
    Json manifest;
    Maybe target, filled;
    std::optional<Ledger> facts;
    std::vector<Frame> frames;
};

Number number(const Json& row, const std::string& key);
Maybe optional_number(const Json& row, const std::string& key);
Number add(Number left, Number right);
Json read_object(const std::filesystem::path& path);
bool supported_consumer(const std::string& name);
Scenario load(const std::filesystem::path& directory, const std::string& consumer);
Scenario parse_scenario(Json manifest, const Json& events, const Json& choices,
                        const std::string& consumer = {});
Json evaluate(const Scenario& scenario);
using Run = std::function<Json(const Scenario&)>;
using Drains = std::vector<std::vector<Message>>;
Json observe(const Scenario& scenario, const Drains& outputs);
} // namespace marketreplay::race

#pragma once

#include "marketreplay/engine.hpp"

#include <nlohmann/json.hpp>
#include <stdexcept>

namespace marketreplay::cli {
using Json = nlohmann::json;

struct InputError : std::invalid_argument {
    using std::invalid_argument::invalid_argument;
};

struct Event {
    Json row;
    Sequence seq;
    CommandId id;
    std::uint64_t time;
    Command command;
};

// The same parser drives replay and comparison. Advance only after all
// fields, sequence and logical time of the next command are valid.
class LogReader {
public:
    explicit LogReader(std::istream& input);
    const Json& header() const { return header_; }
    std::optional<Event> next();

private:
    std::istream& input_;
    Json header_;
    Sequence last_ = 0;
    std::uint64_t time_ = 0;
};

Json result(const Json& row, const Receipt& receipt);
Json queue(const std::vector<Order>& orders);
Json trade_rows(std::span<const Trade> trades);

#ifdef __linux__
Json recovery_trial(const std::string& log, Sequence at, std::string_view stage,
                    unsigned timeout_ms, void (*hook)(const std::string&));
#endif
}  // namespace marketreplay::cli

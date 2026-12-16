#pragma once

#include "marketreplay/engine.hpp"

#include <charconv>
#include <cstdint>
#include <iosfwd>
#include <stdexcept>
#include <string>
#include <string_view>

namespace marketreplay::cli {

template<class T>
T decimal(std::string_view text, std::string_view field) {
    T value{};
    auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    // Round-tripping also rejects alternate spellings such as "01" and "-0".
    if (ec != std::errc{} || end != text.data() + text.size() || std::to_string(value) != text)
        throw std::invalid_argument(std::string(field) + ": invalid or out-of-range decimal");
    return value;
}

// Each log starts a fresh session. A speed of zero skips sleeping but still
// validates logical time. Discard partial output if replay throws.
void replay(std::istream& input, std::ostream& out, std::uint64_t speed);
void generate(std::ostream& out, std::string_view scenario, std::uint64_t seed,
              std::uint64_t rounds);

// Return 0 for matching observations or 1 for a divergence. The CLI maps
// input and runtime exceptions to separate exit codes.
int compare(std::istream& input, std::ostream& output, Engine& reference,
            Engine& candidate, std::string_view candidate_name, std::string_view mode);

#ifdef __linux__
void verify_recovery(std::istream& input, std::ostream& output, std::string directory,
                     Sequence crash_at, std::string_view stage);
void inspect_recovery(std::ostream& output, const std::string& directory);
#endif

}  // namespace marketreplay::cli

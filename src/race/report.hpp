#pragma once
#include "replay.hpp"

namespace marketreplay::race {
nlohmann::json report(const std::filesystem::path& input, const std::filesystem::path& compare,
                      const std::filesystem::path& out);
}

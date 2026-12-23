#pragma once

#include <filesystem>
#include <string>
#include <nlohmann/json.hpp>

namespace marketreplay::race {
nlohmann::json replay(const std::filesystem::path& directory, const std::string& consumer);
}

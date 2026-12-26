#pragma once
#include "log.hpp"

namespace marketreplay::cli {
using CandidateFactory = std::unique_ptr<Engine> (*)(const std::string&);
int museum(int argc, char** argv, CandidateFactory candidate, bool teaching);
} // namespace marketreplay::cli

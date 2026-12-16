#include "log.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {
using namespace marketreplay::cli;

constexpr auto usage =
    "marketreplay replay --input FILE [--engine reference] [--speed max|N] [--output FILE]\n"
    "marketreplay generate --scenario fifo|sweep|cancel|retry [--seed N] [--rounds N] [--output FILE]\n";

void run(int argc, char** argv) {
    const std::string_view action = argv[1];
    std::map<std::string, std::string> options;
    for (int i = 2; i < argc; i += 2) {
        if (i + 1 == argc || !std::string_view(argv[i]).starts_with("--") ||
            !*argv[i+1] || std::string_view(argv[i+1]).starts_with("--"))
            throw std::invalid_argument("expected --option value");
        if (!options.emplace(argv[i], argv[i+1]).second)
            throw std::invalid_argument("duplicate option: " + std::string(argv[i]));
    }
    // Consume recognized options so output() can reject leftovers before
    // creating a file, including flags meant for the other subcommand.
    auto take = [&](std::string key, std::string fallback) {
        auto node = options.extract(key);
        return node.empty() ? fallback : node.mapped();
    };
    auto path = take("--output", "");
    std::ofstream file;
    auto output = [&]() -> std::ostream& {
        if (!options.empty()) throw std::invalid_argument("unknown option: " + options.begin()->first);
        if (path.empty()) return std::cout;
        if (std::filesystem::exists(std::filesystem::symlink_status(path)))
            throw std::invalid_argument("output already exists: " + path);
        file.exceptions(std::ios::failbit | std::ios::badbit);
        file.open(path, std::ios::binary);
        return file;
    };

    if (action == "replay") {
        if (take("--engine", "reference") != "reference")
            throw std::invalid_argument("only --engine reference is supported");
        auto speed = take("--speed", "max");
        auto factor = speed == "max" ? 0 : decimal<std::uint64_t>(speed, "speed");
        if (speed != "max" && !factor) throw std::invalid_argument("speed must be positive");
        auto source = take("--input", "");
        if (source.empty()) throw std::invalid_argument("missing --input");
        std::ifstream input(source, std::ios::binary);
        if (!input) throw std::invalid_argument("cannot open input: " + source);
        replay(input, output(), factor);
    } else if (action == "generate") {
        auto scenario = take("--scenario", "");
        if (scenario != "fifo" && scenario != "sweep" && scenario != "cancel" && scenario != "retry")
            throw std::invalid_argument("expected --scenario fifo|sweep|cancel|retry");
        auto seed = decimal<std::uint64_t>(take("--seed", "1"), "seed");
        auto rounds = decimal<std::uint64_t>(take("--rounds", "1"), "rounds");
        if (!rounds || rounds > 1'000'000)
            throw std::invalid_argument("rounds must be in 1..1000000");
        generate(output(), scenario, seed, rounds);
    } else {
        throw std::invalid_argument(usage);
    }
    if (file.is_open()) file.close();
    else std::cout.flush();
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2 || std::string_view(argv[1]) == "--help") {
        std::cout << usage;
        return argc < 2 ? 2 : 0;
    }
#ifdef _WIN32
    // Keep redirected stdout byte-identical to --output for fingerprinting.
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    try {
        std::cout.exceptions(std::ios::failbit | std::ios::badbit);
        run(argc, argv);
    } catch (const std::exception& e) {
        std::cerr << "marketreplay: " << e.what() << '\n';
        return 1;
    }
}

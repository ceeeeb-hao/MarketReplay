#include "log.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#ifdef MARKETREPLAY_TEST_FAULTS
namespace marketreplay {
std::unique_ptr<Engine> make_faulty(std::string_view fault);
}
#endif

namespace {
using namespace marketreplay::cli;

constexpr auto usage =
#ifdef __linux__
    "marketreplay verify-recovery --input FILE --crash-at N --stage NAME [--dir NEW_DIR]\n"
    "marketreplay inspect-recovery --dir DIR\n"
#endif
    "marketreplay compare --input FILE [--reference reference] [--candidate indexed] "
    "[--mode full|trades|aggregate] [--output FILE]\n"
    "marketreplay replay --input FILE [--engine reference] [--speed max|N] [--output FILE]\n"
    "marketreplay generate --scenario fifo|sweep|cancel|retry [--seed N] [--rounds N] [--output FILE]\n";

int run(int argc, char** argv) {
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

    int status = 0;
#ifdef __linux__
    if (action == "verify-recovery") {
        auto source = take("--input", "");
        auto dir = take("--dir", "");
        auto stage = take("--stage", "");
        auto seq = decimal<marketreplay::Sequence>(take("--crash-at", ""), "crash-at");
        std::ifstream input(source, std::ios::binary);
        if (!input) throw std::invalid_argument("cannot open input: " + source);
        verify_recovery(input, output(), dir, seq, stage);
    } else if (action == "inspect-recovery") {
        auto dir = take("--dir", "");
        if (dir.empty()) throw std::invalid_argument("missing --dir");
        inspect_recovery(output(), dir);
    } else
#endif
    if (action == "compare") {
        if (take("--reference", "reference") != "reference")
            throw std::invalid_argument("unknown reference engine");
        auto name = take("--candidate", "indexed");
        auto mode = take("--mode", "full");
        if (mode != "full" && mode != "trades" && mode != "aggregate")
            throw std::invalid_argument("expected --mode full|trades|aggregate");
        auto reference = marketreplay::make_reference();
        std::unique_ptr<marketreplay::Engine> candidate;
        if (name == "indexed") candidate = marketreplay::make_indexed();
#ifdef MARKETREPLAY_TEST_FAULTS
        else if (name == "faulty-fifo" || name == "faulty-price" || name == "faulty-index")
            candidate = marketreplay::make_faulty(std::string_view(name).substr(7));
#endif
        else throw std::invalid_argument("unknown candidate engine: " + name);
        auto source = take("--input", "");
        if (source.empty()) throw std::invalid_argument("missing --input");
        std::ifstream input(source, std::ios::binary);
        if (!input) throw std::runtime_error("cannot open input: " + source);
        status = compare(input, output(), *reference, *candidate, name, mode);
    } else if (action == "replay") {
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
    return status;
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
    const bool comparing = std::string_view(argv[1]) == "compare";
    try {
        std::cout.exceptions(std::ios::failbit | std::ios::badbit);
        return run(argc, argv);
    } catch (const std::invalid_argument& e) {
        std::cerr << "marketreplay: " << e.what() << '\n';
        return comparing ? 2 : 1;
    } catch (const std::exception& e) {
        std::cerr << "marketreplay: " << e.what() << '\n';
        return comparing ? 3 : 1;
    }
}

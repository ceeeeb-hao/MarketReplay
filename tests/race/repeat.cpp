#include "reduce.hpp"

#include <chrono>
#include <stdexcept>

using namespace marketreplay::race;
namespace fs = std::filesystem;

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    const auto input = load(argv[1], {});
    unsigned failure = 0, control = 0;
    confirm(input, [&](const Scenario& s) {
        if (s.manifest.at("consumer") == "guarded/1")
            ++control;
        else
            ++failure;
        return evaluate(s);
    });
    if (failure != 13 || control != 3) throw std::runtime_error("wrong number of repeats");

    // Simulate consumer drift during the initial runs, extra verification,
    // protected control and acceptance of the first suffix edit.
    for (unsigned drift : {2U, 4U, 13U, 15U, 18U}) {
        unsigned calls = 0;
        auto out = fs::path(argv[2]) /
                   ("race-drift-" +
                    std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                    "-" + std::to_string(drift));
        auto result = shrink(argv[1], {}, {}, out, {}, [&](const Scenario& s) {
            if (++calls != drift) return evaluate(s);
            auto other = s;
            other.manifest["consumer"] =
                s.manifest.at("consumer") == "guarded/1" ? "eager/1" : "guarded/1";
            auto changed = evaluate(other);
            changed["case"] = s.manifest;
            return changed;
        });
        if (calls != drift || result.at("status") != "unstable" ||
            fs::exists(out / "manifest.json") || read_object(out / "unstable.json") != result ||
            result.at("evidence").at("first") == result.at("evidence").at("different"))
            throw std::runtime_error("drift was not retained");
        fs::remove(out / "unstable.json");
        fs::remove(out);
    }
}

#include "digest.hpp"
#include "log.hpp"
#include "reader.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace marketreplay::cli {
namespace {
using std::to_string;
constexpr const char* modes[] = {"full", "trades", "aggregate"};

std::vector<std::string> parse_modes(std::string_view list) {
    std::vector<std::string> names;
    for (;;) {
        auto end = list.find(',');
        auto name = list.substr(0, end);
        if (std::find(std::begin(modes), std::end(modes), name) == std::end(modes) ||
            std::find(names.begin(), names.end(), name) != names.end())
            throw std::invalid_argument("expected distinct modes from full,trades,aggregate");
        names.emplace_back(name);
        if (end == list.npos) return names;
        list.remove_prefix(end + 1);
    }
}

Json coverage(const Explain& cfg) {
    if (cfg.format != "json" && cfg.format != "markdown")
        throw std::invalid_argument("expected --format json|markdown");
    if (!cfg.batch || cfg.batch > 64 || !cfg.timeout_ms || cfg.timeout_ms > 60000)
        throw std::invalid_argument("expected batch-size 1..64 and timeout-ms 1..60000");
    Json plan = Json::object();
    for (const auto& mode : parse_modes(cfg.required)) plan[mode] = {{"required", true}};
    if (cfg.optional.empty()) {
        for (auto mode : modes)
            if (!plan.contains(mode)) plan[mode] = {{"required", false}};
    } else if (cfg.optional != "none") {
        for (const auto& mode : parse_modes(cfg.optional)) {
            if (plan.contains(mode)) throw std::invalid_argument("mode is also required: " + mode);
            plan[mode] = {{"required", false}};
        }
    }
    return plan;
}

// Snapshot the log once. An early mismatch must not hide a broken suffix,
// and a changed file must not masquerade as a change in the engine.
std::string snapshot(const std::string& path, Json& input) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("cannot open input: " + path);
    std::string bytes(std::istreambuf_iterator<char>{file}, {});
    Digest hash;
    hash.add(bytes);
    input["sha256"] = hash.hex();
    std::istringstream stream(bytes);
    LogReader reader(stream);
    input.update(reader.header());
    Sequence count = 0;
    while (reader.next()) ++count;
    input["commands"] = to_string(count);
    return bytes;
}

void record_difference(Json& result, const Json& raw, const std::string& mode) {
    result["difference"] = raw.at("difference");
    for (auto side : {"reference", "candidate"}) {
        std::string key = side;
        const auto& view = raw.at(key + "_view");
        if (mode == "full") {
            result[key + "_asks"] = view.at("asks");
            result[key + "_bids"] = view.at("bids");
        }
        if (mode == "trades") {
            const auto& fills = view.at("trades");
            const auto& other =
                raw.at(key == "reference" ? "candidate_view" : "reference_view").at("trades");
            std::size_t i = 0;
            while (i < fills.size() && i < other.size() && fills[i] == other[i]) ++i;
            result[key + "_trade"] = i < fills.size() ? fills[i] : Json(nullptr);
        }
    }
}

void summarize(Json& report) {
    auto& summary = report["summary"];
    const auto& results = report.at("modes");
    Json gaps = Json::array();
    Json first = nullptr, fill = nullptr;
    std::string status = "match";
    constexpr std::string_view priority[] = {"match", "divergence", "unstable", "incomparable",
                                             "invalid"};
    auto rank = [&](std::string_view s) {
        return std::find(std::begin(priority), std::end(priority), s);
    };
    Sequence earliest = 0;
    // This fixed order also resolves ties. Compare numeric sequences, never JSON text.
    for (auto mode : modes) {
        if (!results.contains(mode)) {
            gaps.push_back(std::string(mode) + "_not_requested");
            continue;
        }
        const auto& result = results.at(mode);
        auto s = result.at("status").get<std::string>();
        if (s == "incomparable" || s == "invalid" || s == "unstable") {
            gaps.push_back(std::string(mode) + "_" + s);
            if (s == "incomparable" && !result.at("required").get<bool>()) continue;
        }
        if (rank(s) > rank(status)) status = s;
        if (s != "divergence") continue;
        auto seq = decimal<Sequence>(result.at("through_seq").get<std::string>(), "seq");
        Json pointer = {{"mode", mode}, {"seq", to_string(seq)}};
        if (!earliest || seq < earliest) {
            earliest = seq;
            first = pointer;
        }
        if (std::string_view(mode) == "trades" &&
            result.at("reference_trade") != result.at("candidate_trade")) fill = pointer;
        if (result.at("through_seq") != report.at("input").at("commands"))
            gaps.push_back(std::string(mode) + "_suffix");
    }
    if (status == "divergence")
        gaps.push_back("source_location");
    else {
        first = nullptr;
        fill = nullptr;
    }
    gaps.push_back("repeatability");
    summary = {{"status", status},
               {"provisional", true},
               {"first_difference", first},
               {"first_fill_difference", fill},
               {"unknown", gaps}};
}

void run_mode(const Explain& cfg, Engine* candidate, const std::string& mode,
              const std::string& bytes, Json& report) {
    auto& result = report["modes"][mode];
    auto& completed = report["repetitions"]["completed"][mode];
    completed = "0";
    result["through_seq"] = nullptr;
    auto& capabilities = report["setup"]["capabilities"];
    if (!capabilities.is_null() &&
        std::find(capabilities.begin(), capabilities.end(), mode) == capabilities.end()) {
        result["status"] = "incomparable";
        result["reason"] = "mode unavailable";
        return;
    }
    Json run = {{"mode", mode}, {"attempt", "1"}};
    try {
        std::istringstream stream(bytes);
        auto reference = make_reference();
        ViewSource source;
        if (candidate) source = engine_source(*candidate, mode);
#ifdef __linux__
        AdapterInfo info{capabilities};
        if (!candidate)
            source = external_source(cfg.adapter, cfg.path, mode, cfg.batch, cfg.timeout_ms, &info);
#endif
        Digest trace;
        auto capture = [&](LogReader& reader) {
            auto item = source(reader);
            if (item) {
                trace.add(item->view.dump());
                trace.add("\n");
            }
            return item;
        };
        auto raw =
            compare_report(stream, *reference, capture, cfg.candidate, mode, Deadline::max());
#ifdef __linux__
        if (!candidate) capabilities = info.modes;
#endif
        bool diff = raw.at("status") == "divergence";
        result["status"] = raw.at("status");
        result["through_seq"] = raw.at(diff ? "seq" : "commands");
        if (diff) record_difference(result, raw, mode);
        completed = "1";
        run["exit_code"] = diff ? 1 : 0;
        run["views_sha256"] = trace.hex();
        run["report"] = std::move(raw);
#ifdef __linux__
    } catch (const Incompatible& e) {
        result["status"] = "incomparable";
        result["reason"] = e.what();
        return;
#endif
    } catch (const std::exception& e) {
        result["status"] = "invalid";
        result["reason"] = e.what();
        run["exit_code"] = 3;
        run["error"] = e.what();
    }
    report["evidence"]["runs"].push_back(std::move(run));
}
// Render from the same summary as JSON. No second pass over the input.
void markdown(std::ostream& out, const Json& report) {
    const auto& summary = report.at("summary");
    const auto& results = report.at("modes");
    auto text = [](const Json& j) { return j.is_string() ? j.get<std::string>() : j.dump(); };
    out << "# MarketReplay · " << text(summary.at("status")) << "\n\n";
    if (summary.value("provisional", false))
        out << "Provisional. Repeatability has not been checked.\n\n";
    auto show = [&](const char* label, const Json& pointer) {
        out << "**" << label << "** ";
        if (pointer.is_null()) {
            out << (summary.at("status") == "match" ? "None within coverage." : "Not established.")
                << "\n\n";
            return;
        }
        const auto& key = pointer.at("mode").get_ref<const std::string&>();
        const auto& item = results.at(key);
        const auto& diff = item.at("difference");
        out << "Command " << text(pointer.at("seq")) << " (" << key << ") · `"
            << text(diff.at("field")) << "` expected `" << diff.at("expected").dump() << "`, got `"
            << diff.at("actual").dump() << "`.\n\n";
        if (key == "trades") {
            out << "Reference fill `" << item.at("reference_trade").dump() << "` · candidate fill `"
                << item.at("candidate_trade").dump() << "`\n\n";
        }
    };
    show("First visible difference", summary.at("first_difference"));
    show("First affected fill", summary.at("first_fill_difference"));
    out << "**Unknown or unobserved**";
    if (summary.at("unknown").empty()) out << " No gaps in the requested views.";
    for (const auto& gap : summary.at("unknown")) out << " `" << text(gap) << "`";
    out << "\n\n| Mode | Required | Status | Through | Completed |\n| --- | --- | --- | --- | --- "
           "|\n";
    for (auto mode : modes) {
        if (!results.contains(mode)) continue;
        const auto& item = results.at(mode);
        out << "| " << mode << " | " << (item.at("required").get<bool>() ? "yes" : "no") << " | "
            << text(item.at("status")) << " | " << text(item.at("through_seq")) << " | "
            << text(report.at("repetitions").at("completed").at(mode)) << " |\n";
    }
    out << "\n";
    if (report.contains("error")) out << "    " << report.at("error").dump() << "\n";
    for (const auto& [mode, item] : results.items()) {
        if (item.contains("reason"))
            out << "    " << mode << " " << item.at("reason").dump() << "\n";
    }
    out << "\n## Verification context\n\n";
    for (auto key : {"input", "setup", "repetitions"})
        out << "    " << key << " " << report.at(key).dump() << "\n";
}

} // namespace

int explain(std::ostream& out, Engine* candidate, const Explain& cfg) {
    Json report = {{"schema", "verification-draft-1"},
                   {"kind", "observation"},
                   {"modes", coverage(cfg)},
                   {"input", {{"path", cfg.path}}},
                   {"evidence", {{"runs", Json::array()}}},
                   {"repetitions",
                    {{"initial_per_mode", "1"},
                     {"additional_on_difference", "0"},
                     {"completed", Json::object()}}}};
    auto& setup = report["setup"];
    setup = {{"version", MARKETREPLAY_VERSION},
             {"compiler", MR_COMPILER},
             {"level_cache", bool(MR_LEVEL_CACHE)},
             {"reference", "reference"},
             {"candidate", candidate ? cfg.candidate : cfg.adapter},
             {"batch_size", to_string(cfg.batch)},
             {"reset", true},
             {"durable", false},
             {"capabilities", candidate ? Json(modes) : Json(nullptr)},
             {"binary_sha256", nullptr}};
#ifdef __linux__
    setup["platform"] = "linux";
    if (!candidate) {
        setup["protocol"] = "1";
        setup["timeout_ms"] = to_string(cfg.timeout_ms);
    }
    const std::string executable = "/proc/self/exe";
#else
#ifdef _WIN32
    setup["platform"] = "windows";
#else
    setup["platform"] = "other";
#endif
    auto& executable = cfg.executable;
#endif
    int code = 0;
    try {
        auto bytes = snapshot(cfg.path, report["input"]);
        setup["binary_sha256"] = file_digest(executable);
        if (!candidate) setup["adapter_sha256"] = file_digest(cfg.adapter);
        // Negotiate required views first, so a trades-only adapter need not accept full.
        for (bool required : {true, false})
            for (auto mode : modes) {
                if (!report.at("modes").contains(mode) ||
                    report.at("modes").at(mode).at("required") != required)
                    continue;
                run_mode(cfg, candidate, mode, bytes, report);
            }
        summarize(report);
        const auto& status = report.at("summary").at("status");
        if (status == "invalid")
            code = 3;
        else if (status != "match")
            code = 1;
    } catch (const std::exception& e) {
        code = dynamic_cast<const InputError*>(&e) ? 2 : 3;
        report["modes"] = Json::object();
        report["error"] = {{"stage", "preflight"}, {"exit_code", code}, {"reason", e.what()}};
        report["summary"] = {{"status", "invalid"},
                             {"first_difference", nullptr},
                             {"first_fill_difference", nullptr},
                             {"unknown", Json::array({"all_modes"})}};
    }
    if (cfg.format == "markdown")
        markdown(out, report);
    else
        out << report.dump(2) << '\n';
    return code;
}
} // namespace marketreplay::cli

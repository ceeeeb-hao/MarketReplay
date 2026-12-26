#include "museum.hpp"
#include "digest.hpp"
#include "museum_data.hpp"
#include "../race/input.hpp"
#include "../race/report.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#ifdef __linux__
#include <cerrno>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace marketreplay::cli {
namespace {
namespace fs = std::filesystem;
using race::Json;
using std::string;

void check(bool ok, const string& why) {
    if (!ok) throw std::invalid_argument(why);
}

string digest(std::string_view bytes) {
    Digest d;
    d.add(bytes);
    return d.hex();
}

void save(const fs::path& path, std::string_view contents) {
    std::ofstream stream;
    stream.exceptions(std::ios::badbit | std::ios::failbit);
    stream.open(path, std::ios::binary);
    stream << contents;
    stream.close();
}

string read(const fs::path& file) {
    std::ifstream stream(file, std::ios::binary);
    if (!stream) throw std::runtime_error("cannot read " + file.string());
    stream.exceptions(std::ios::badbit);
    return string(std::istreambuf_iterator<char>(stream), {});
}

// The manifest is descriptive data, never a source of paths, commands or
// expected revisions. An edited fix must fail even on a clean rebuild.
Json catalog(const fs::path& supplied) {
    auto built = Json::parse(assets::catalog);
    const auto& entries = built.at("cases");
    check(built.at("schema") == "trading-bug-museum/1" && entries.size() == 4 &&
              entries.at("H001").at("parent") == "2427613b32f1667abae68a01df6af9ba8270f8e7" &&
              entries.at("H001").at("fixed") == "871176a7f2b4ca8831b608268fc07300947cf0ca" &&
              entries.at("H002").at("parent") == "6b845263548f7383bb081c5b146f9ce09aeeedb7" &&
              entries.at("H002").at("fixed") == "9015d9eb9fc7b2f8b36bc3cb94c5a2fdd05bdb4f",
          "unsupported museum schema or revision pair");
    if (!supplied.empty())
        check(race::read_object(supplied) == built, "catalog differs from the pinned edition");
    return built;
}

void show(const string& id, const Json& entry, bool json) {
    if (json) {
        std::cout << Json{{"id", id}, {"case", entry}}.dump(2) << '\n';
        return;
    }
    std::cout << id << "  " << entry.at("title").get<string>() << "  ["
              << entry.at("kind").get<string>() << "]\n";
    for (auto field : {"component", "contract", "input", "first_difference", "impact", "control",
                       "limit", "evidence", "cost", "guide", "version", "parent", "fixed", "source",
                       "attribution", "license"}) {
        if (!entry.contains(field)) continue;
        string label(field);
        std::replace(label.begin(), label.end(), '_', ' ');
        std::cout << "  " << label << string(19 - label.size(), ' ')
                  << entry.at(field).get<string>() << '\n';
    }
    std::cout << "\n  marketreplay museum verify " << id << " --dir NEW_DIR\n";
}

// Validate the archived native observations independently of the optional
// toolchains. A passing check here never counts as a new upstream execution.
void history(const string& id, const Json& entry, const fs::path& out, Json& result) {
    const bool lb = id == "H001";
    auto capture = lb ? assets::liquibook : assets::nautilus;
    auto hash = digest(capture);
    if (lb) {
        check(hash == "105a48c0a9475d11b0c7404bed60683d9795347a81596ac02da43d37b7d3327c",
              "Liquibook witness changed");
        std::istringstream lines{string(capture)};
        for (auto revision : {"parent", "fixed"}) {
            string header;
            std::getline(lines, header);
            check(header.starts_with(entry.at(revision).get<string>() + "  mask "),
                  "wrong Liquibook revision");
            for (int mask = 0; mask < 8; ++mask) {
                const int filled = (mask & 3) == 3 ? 4 : 0;
                const bool replace = (mask & 5) == 5;
                const int before =
                    replace ? (entry.at(revision) == entry.at("fixed") ? 10 - filled : 10) : 0;
                std::ostringstream expected;
                expected << mask << ' ' << filled << ' ' << replace << ' ' << before << ' '
                         << (replace ? before - 2 : 0);
                string row;
                std::getline(lines, row);
                check(row == expected.str(), "unexpected Liquibook callback");
            }
        }
        save(out / "recorded.txt", capture);
    } else {
        check(hash == "db750f2e47758fd9cfa5603cb846079add2502b6b64993059321a39878cde2ce",
              "NautilusTrader recording changed");
        auto record = Json::parse(capture);
        for (auto revision : {"parent", "fixed"}) {
            check(record.at("versions").at(revision).at("commit") == entry.at(revision),
                  "wrong dispatcher revision");
            const auto& rows = record.at("traces").at(revision);
            check(rows.size() == 5 && digest(rows.dump(2) + "\n") ==
                                          record.at("trace_sha256").at(revision).get<string>(),
                  "dispatcher trace mismatch");
        }
        const auto& old = record.at("traces").at("parent");
        const auto& fixed = record.at("traces").at("fixed");
        check(old.at(0).at("published").at(0).at("kind") == "OrderCanceled" &&
                  fixed.at(0).at("published").empty() &&
                  fixed.at(1).at("published").at(0).at("kind") == "OrderFilled" &&
                  fixed.at(1).at("published").at(1).at("kind") == "OrderCanceled" &&
                  std::equal(old.begin() + 2, old.end(), fixed.begin() + 2),
              "dispatcher order or controls changed");
        save(out / "recorded.json", capture);
    }
    result["archive"] = "passed";
    result["sha256"] = hash;
    result["parent"] = entry.at("parent");
    result["fixed"] = entry.at("fixed");
}

void fifo(const fs::path& out, Json& result, CandidateFactory make, bool teaching,
          const string& exe) {
    auto record = Json::parse(assets::fifo);
    check(digest(assets::fifo) ==
                  "e789a4d37f530a4670d3e1cd0bad926815fa25128c3dc3301e3e088abb1195dc" &&
              record.at("original").at("sha256") == digest(assets::prefix),
          "FIFO evidence changed");
    save(out / "recorded.json", assets::fifo);
    save(out / "prefix.jsonl", assets::prefix);
    result["archive"] = "passed";
    // Only the test executable has the teaching fault. Always exercise the
    // ordinary indexed engine on a fresh copy as the negative control.
    auto run = [&](const string& name) {
        Explain cfg;
        cfg.path = (out / "prefix.jsonl").string();
        cfg.candidate = name;
        cfg.required = "trades";
        cfg.format = "json";
        cfg.executable = exe;
        auto engine = make(name);
        std::ostringstream response;
        check(probe(response, engine.get(), cfg, (out / name).string(), "synthetic") == 0,
              "probe did not complete");
        return Json::parse(response.str());
    };
    const auto normal = run("indexed");
    check(normal.at("status") == "not_distinguished" &&
              normal.at("experiment").at("observed").at("candidate") ==
                  record.at("experiment").at("observed").at("reference") &&
              normal.at("original").at("observed") == record.at("original").at("observed"),
          "one-lot control changed");
    result["indexed"] = "passed";
    result["teaching"] = "not_run";
    if (teaching) {
        const auto actual = run("faulty-fifo");
        check(actual.at("status") == "distinguished" &&
                  actual.at("prediction") == record.at("prediction") &&
                  actual.at("original").at("queue_difference") ==
                      record.at("original").at("queue_difference") &&
                  actual.at("original").at("observed") == record.at("original").at("observed") &&
                  actual.at("experiment").at("observed") == record.at("experiment").at("observed"),
              "one-lot witness changed");
        result["teaching"] = "passed";
    } else
        result["note"] =
            "Use marketreplay_demo museum verify S001 --dir NEW_DIR for the injected fault.";
    result["replay"] = "passed";
}

void waits(const fs::path& out, Json& result) {
    auto write_case = [&](const string& name, std::string_view manifest, std::string_view events,
                          std::string_view schedule) {
        auto dest = out / name;
        fs::create_directory(dest);
        save(dest / "case.json", manifest);
        save(dest / "events.jsonl", events);
        save(dest / "schedule.jsonl", schedule);
    };
    write_case("B", assets::B_case, assets::B_events, assets::B_schedule);
    write_case("C", assets::C_case, assets::C_events, assets::C_schedule);
    race::report(out / "B", out / "C", out / "review");
    const auto review = race::read_object(out / "review" / "report.json");
    const auto& cases = review.at("cases");
    for (unsigned i = 0; i < 2; ++i) {
        const auto& v = cases.at(i).at("baseline");
        const auto& p = v.at("primary");
        const auto& g = v.at("control");
        const auto& rows = v.at("rows");
        const auto& timing = rows.at(1).at("timing");
        check(rows.at(0).at("id") == "T" && rows.at(0).at("at") == "4" &&
                  rows.at(1).at("id") == "F" && rows.at(1).at("at") == "7" &&
                  timing.at("transit_ms") == (i ? "1" : "6") &&
                  timing.at("queue_ms") == (i ? "5" : "0") &&
                  p.at("checks").at("Q3") == "violation" &&
                  p.at("checks").at("Q4") == "violation" && p.at("excess") == "4" &&
                  p.at("intended") == "10" && g.at("notify") == "7" && g.at("intended") == "6" &&
                  g.at("observation") == "no_violation_in_scope",
              "IOC control changed");
        save(out / (i ? "C" : "B") / "guarded.json", g.dump(2) + "\n");
    }
    Json tie = Json::object();
    for (const auto& x : cases.at(1).at("experiments"))
        if (x.at("tie") == true && x.at("queue_ms") == "2")
            tie[x.at("order").get<string>()] = x.at("primary").at("excess");
    check(tie == Json{{"fill_first", "0"}, {"terminal_first", "4"}}, "tie outcomes changed");
    result["excess_at_tie"] = tie;
    result["replay"] = "passed";
    result["review"] = "review/report.html";
}

#ifdef __linux__
// Fixed argv only. Neither manifest values nor shell interpolation can select
// an executable. The caller explicitly trusts the clone and local toolchain.
int execute(const fs::path& log, std::vector<string> args) {
    std::vector<char*> argv;
    for (auto& s : args) argv.push_back(s.data());
    argv.push_back(nullptr);
    pid_t child = fork();
    if (child < 0) throw std::runtime_error("fork failed");
    if (child == 0) {
        int fd = open(log.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600);
        if (fd < 0 || dup2(fd, STDOUT_FILENO) < 0 || dup2(fd, STDERR_FILENO) < 0) _exit(126);
        if (fd > 2) close(fd);
        setenv("GIT_NO_REPLACE_OBJECTS", "1", 1);
        setenv("GIT_NO_LAZY_FETCH", "1", 1);
        setenv("RUSTUP_AUTO_INSTALL", "0", 1);
        execvp(argv[0], argv.data());
        _exit(errno == ENOENT ? 127 : 126);
    }
    int status;
    while (waitpid(child, &status, 0) < 0)
        if (errno != EINTR) throw std::runtime_error("waitpid failed");
    return WIFEXITED(status) ? WEXITSTATUS(status) : 125;
}

bool native(const string& id, const fs::path& repo, const fs::path& out, Json& result) {
    auto skip = [&](string why) {
        result["native"] = "not_run";
        result["reason"] = why;
        return false;
    };
    if (!fs::is_directory(repo) || !fs::exists(repo / ".git"))
        return skip("expected a trusted Git checkout");
    const bool lb = id == "H001";
    std::vector<string> programs{"git", "tar", "python3"};
    if (lb) {
        programs.push_back("bash");
        programs.push_back(getenv("CXX") ? getenv("CXX") : "c++");
    } else
        programs.insert(programs.end(), {"cargo", "rustc", "cc", "c++"});
    int n = 0;
    for (const auto& program : programs)
        if (execute(out / ("tool-" + std::to_string(++n) + ".log"), {program, "--version"}) != 0)
            return skip("missing or unavailable build dependency: " +
                        (n == 5 && lb ? string("C++ compiler") : program));
    auto log = out / "revisions.log";
    if (execute(log, {"git", "-C", repo.string(), "rev-parse", "--verify",
                      result.at("fixed").get<string>() + "^"}) != 0 ||
        read(log) != result.at("parent").get<string>() + "\n")
        return skip("pinned parent and fix are required");

    // Materialize only the runners bundled at build time into the new directory.
    auto runner = out / "runner";
    if (!fs::create_directory(runner)) throw std::runtime_error("runner directory exists");
    std::vector<string> args;
    if (lb) {
        save(runner / "liquibook32.cpp", assets::lb_witness);
        save(runner / "liquibook32.sh", assets::lb_runner);
        args = {"bash", (runner / "liquibook32.sh").string(), repo.string()};
    } else {
        save(runner / "run.py", assets::nt_runner);
        save(runner / "verify.py", assets::nt_verify);
        save(runner / "witness.rs", assets::nt_witness);
        save(runner / "expected.json", assets::nt_expected);
        args = {"python3",
                "-B",
                "-E",
                "-s",
                (runner / "run.py").string(),
                repo.string(),
                (out / "native").string()};
    }
    const auto output = out / "native.log";
    int rc = execute(output, args);
    if (rc != 0) {
        for (auto name : {"parent", "fixed"}) {
            auto file = out / "native" / name / "native.log";
            if (!fs::exists(file)) continue;
            auto text = read(file);
            if (text.find("offline mode") != string::npos ||
                text.find("--offline was specified") != string::npos)
                return skip("missing cached Cargo dependencies");
        }
        result["native"] = "failed";
        result["reason"] = "see native.log";
        return false;
    }
    bool match = true;
    if (lb) {
        // Compiler diagnostics can precede a valid capture. Both exact blocks
        // must be present, in order, as well as the runner's success marker.
        const auto text = read(output);
        auto split = assets::liquibook.find(result.at("fixed").get<string>());
        auto left = text.find(assets::liquibook.substr(0, split));
        match = left != string::npos &&
                text.find(assets::liquibook.substr(split), left + split) != string::npos;
    } else {
        const auto record = Json::parse(assets::nautilus);
        const auto actual = race::read_object(out / "native" / "passed.json");
        for (auto revision : {"parent", "fixed"}) {
            for (auto field :
                 {"commit", "execution_sha256", "lock_sha256", "test_execution_sha256"})
                match &= actual.at("versions").at(revision).at(field) ==
                         record.at("versions").at(revision).at(field);
            for (int i = 1; i <= 3; ++i) {
                auto file = out / "native" / revision / ("run-" + std::to_string(i) + ".json");
                match &= file_digest(file) == record.at("trace_sha256").at(revision).get<string>();
            }
        }
    }
    result["native"] = match ? "passed" : "failed";
    if (!match) result["reason"] = "new witness disagrees with archive";
    return match;
}
#endif

// Keep expected behavior separate from what this invocation actually ran.
string summary(const string& id, const Json& entry, const Json& status) {
    std::ostringstream md;
    md << "# " << id << " · " << entry.at("title").get<string>() << "\n\n"
       << entry.at("component").get<string>() << " · " << entry.at("kind").get<string>()
       << "\n\n## This run / 本次验证\n\n| Check / 检查 | Result / 结果 |\n|---|---|\n";
    for (auto key : {"archive", "native", "replay", "indexed", "teaching"})
        if (status.contains(key) && status.at(key) != "not_applicable")
            md << "| " << key << " | `" << status.at(key).get<string>() << "` |\n";
    if (status.contains("reason")) md << "\n" << status.at("reason").get<string>() << "\n";
    if (id == "H001" || id == "H002") {
        md << "\n[Saved observations / 存档](" << (id == "H001" ? "recorded.txt" : "recorded.json")
           << ")\n\n"
           << "- Parent `" << entry.at("parent").get<string>() << "`\n"
           << "- Fix `" << entry.at("fixed").get<string>() << "`\n";
        if (status.at("native") == "not_run")
            md << "\nNo new upstream run. 本次未执行上游原生测试。\n";
        else
            md << "\n[Native log / 原生运行记录](native.log)\n";
    } else if (id == "S001") {
        md << "\n[Indexed control / 正常对照](indexed/summary.md)\n";
        if (status.at("teaching") == "passed")
            md << "\n[Teaching fault / 教学故障](faulty-fifo/summary.md)\n";
        else
            md << "\n" << status.at("note").get<string>() << "\n";
    } else {
        md << "\n[Open the interactive review / 打开交互复盘](review/report.html) · "
              "[Markdown](review/report.md)\n\n"
              "| Queue / 排队 | First callback / 同刻先执行 | Excess / 多拟补 |\n|---|---|---|\n";
        for (auto key : {"fill_first", "terminal_first"})
            md << "| 2 ms | " << key << " | " << status.at("excess_at_tie").at(key).get<string>()
               << " |\n";
    }
    md << "\n## Case expectations / 案例预期\n\n"
       << entry.at("input").get<string>() << "\n\n"
       << entry.at("first_difference").get<string>() << ' ' << entry.at("impact").get<string>()
       << "\n\n**Control / 对照**　" << entry.at("control").get<string>()
       << "\n\n**Limits / 边界**　" << entry.at("limit").get<string>() << "\n\n[Source / 来源]("
       << entry.at("source").get<string>()
       << ") · "
          "[Case](case.json) · [Result](result.json)\n";
    return md.str();
}

int verify(const string& id, const Json& entry, const fs::path& out, const fs::path& repo,
           CandidateFactory make, bool teaching, const string& exe) {
    bool historical = entry.at("kind") == "historical";
    check(historical || repo.empty(), "--native requires a historical case");
    check(!out.empty() && fs::create_directories(out), "--dir must be new");
    Json status{{"schema", "museum-result/1"},
                {"id", id},
                {"archive", "not_applicable"},
                {"replay", "not_applicable"},
                {"native", historical ? "not_run" : "not_applicable"}};
    bool ok = true;
    if (historical) {
        history(id, entry, out, status);
        if (!repo.empty()) {
#ifdef __linux__
            ok = native(id, fs::absolute(repo), fs::absolute(out), status);
#else
            status["reason"] = "native runners require Linux";
            ok = false;
#endif
        }
    } else if (id == "S001")
        fifo(out, status, make, teaching, exe);
    else
        waits(out, status);
    save(out / "case.json", Json{{"id", id}, {"case", entry}}.dump(2) + "\n");
    save(out / "summary.md", summary(id, entry, status));
    auto bytes = status.dump(2) + "\n";
    save(out / "result.json", bytes);
    std::cout << bytes;
    return ok ? 0 : 1;
}
} // namespace

int museum(int argc, char** argv, CandidateFactory candidate, bool teaching) {
    check(argc >= 3, "expected list, show or verify");
    const string cmd = argv[2];
    check(cmd == "list" || cmd == "show" || cmd == "verify", "unknown command");
    int i = 3;
    string id;
    if (cmd != "list") {
        check(i < argc, "missing case ID");
        id = argv[i++];
    }
    std::map<string, string> opts;
    bool json = false;
    while (i < argc) {
        string key = argv[i++];
        if (key == "--json" && cmd != "verify" && !json) {
            json = true;
            continue;
        }
        check(cmd == "verify" && (key == "--dir" || key == "--catalog" || key == "--native") &&
                  i < argc && *argv[i] && !std::string_view(argv[i]).starts_with("--") &&
                  opts.emplace(key, argv[i]).second,
              "invalid option: " + key);
        ++i;
    }
    auto data = catalog(opts["--catalog"]);
    const auto& cases = data.at("cases");
    if (cmd == "list") {
        if (json)
            std::cout << data.dump(2) << '\n';
        else
            for (const auto& [name, entry] : cases.items())
                std::cout << name << "  " << entry.at("kind").get<string>() << "  "
                          << entry.at("component").get<string>() << "  |  "
                          << entry.at("title").get<string>() << '\n';
    } else {
        check(cases.contains(id), "unknown case ID");
        const auto& entry = cases.at(id);
        if (cmd == "verify")
            return verify(id, entry, opts["--dir"], opts["--native"], candidate, teaching, argv[0]);
        show(id, entry, json);
    }
    return std::cout ? 0 : 3;
}
} // namespace marketreplay::cli

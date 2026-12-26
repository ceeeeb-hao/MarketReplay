#include "check.hpp"
#include "reduce.hpp"
#include "../cli/digest.hpp"

#include <cstdlib>

namespace marketreplay::race {
namespace {
using std::to_string;
using Clock = std::chrono::steady_clock;

void expect(bool ok) {
    if (!ok) throw std::runtime_error("invalid consumer response");
}

std::string hash(const Json& data) {
    cli::Digest h;
    h.add(data.dump());
    return h.hex();
}

// Build the payload from scratch. No scenario object, future deliveries,
// exchange facts, source metadata, schedule, or checker result crosses here.
Json visible(const Message& m) {
    Json event{{"kind", m.kind}};
    if (m.kind == "trade") {
        event["trade_id"] = m.trade_id;
        event["qty"] = to_string(*m.qty);
    }
    if (m.kind == "terminal" && m.qty) event["cumulative"] = to_string(*m.qty);
    return event;
}

Message decode(const Json& a, const std::set<std::string>& delivered, bool terminal) {
    const auto kind = a.at("kind").get<std::string>();
    if (kind == "trade") {
        auto id = a.at("trade_id").get<std::string>();
        expect(a.size() == 3 && delivered.contains(id) && number(a, "qty") > 0);
        return {kind, id, number(a, "qty")};
    }
    if (kind == "intent") {
        expect(a.size() == 2 && number(a, "qty") > 0);
        return {kind, {}, number(a, "qty")};
    }
    expect(a.size() == 1 && (kind == "reconcile" || (kind == "terminal" && terminal)));
    return {kind, {}, {}};
}
} // namespace

Peer::Peer(const std::filesystem::path& executable, CheckLimits limits)
    : path(executable.string()), step_ms(static_cast<unsigned>(limits.step_ms)),
      deadline(Clock::now() + std::chrono::milliseconds(limits.timeout_ms)),
      digest(cli::file_digest(executable)) {
    char pattern[] = "/tmp/marketreplay-peer.XXXXXX";
    if (!mkdtemp(pattern)) throw std::runtime_error("cannot create working directory");
    cwd = pattern;
}

Peer::~Peer() {
    channel.reset();
    std::error_code ec;
    std::filesystem::remove_all(cwd, ec);
}

void Peer::start(Number target) {
    if (!channel) {
        ++processes;
        auto work = cwd + "/" + to_string(processes);
        if (!std::filesystem::create_directory(work))
            throw std::runtime_error("cannot create fresh peer directory");
        channel = std::make_unique<cli::Channel>(path, step_ms, deadline, work);
        Json request{{"op", "hello"},
                     {"protocol", "order-peer/1"},
                     {"mode", "fixed"},
                     {"target", to_string(target)},
                     {"step_ms", to_string(step_ms)},
                     {"events", {"trade", "terminal", "context", "timeout"}},
                     {"fields", {"kind", "trade_id", "qty", "cumulative"}},
                     {"outputs", {"trade", "terminal", "intent", "reconcile"}}};
        auto reply = channel->exchange(request);
        expect(reply.at("reset").is_boolean());
        for (auto key : {"events", "fields", "outputs"}) {
            const auto& offered = reply.at(key);
            expect(offered.is_array());
            for (const auto& name : request.at(key))
                if (std::find(offered.begin(), offered.end(), name) == offered.end())
                    throw Gap{std::string(key) + "." + name.get<std::string>()};
            expect(offered.size() == request.at(key).size());
            request[key] = offered;
        }
        request["reset"] = reply.at("reset");
        expect(request == reply);
        if (!capabilities.is_null() && capabilities != reply)
            throw Drift{Json{{"reason", "capabilities_changed"}}};
        capabilities = reply;
    }
    if (capabilities.at("reset") == true) {
        Json reset{{"op", "reset"}, {"target", to_string(target)}};
        expect(channel->exchange(reset) == reset);
    }
}

void Peer::finish() {
    if (!channel) return;
    const Json end{{"op", "finish"}};
    expect(channel->exchange(end) == end);
    channel->finish();
    channel.reset();
}

Json Peer::run(const Scenario& s) {
    ++trials;
    start(*s.target);
    Json inputs = Json::array(), outputs = Json::array();
    Drains drains;
    std::set<std::string> delivered;
    bool terminal = false;
    for (const auto& f : s.frames) {
        const auto step = to_string(inputs.size() + 1);
        inputs.push_back(visible(f.input));
        if (f.input.kind == "trade") delivered.insert(f.input.trade_id);
        if (f.input.kind == "terminal") terminal = true;
        Json req{{"op", "deliver"}, {"step", step}};
        auto payload = req;
        payload["event"] = inputs.back();
        expect(channel->exchange(payload) == req);
        req["op"] = "observe";
        auto reply = channel->exchange(req);
        const auto& actions = reply.at("actions");
        expect(actions.is_array() && actions.size() <= 16 && reply.at("complete").is_boolean());
        req["actions"] = actions;
        req["complete"] = reply.at("complete");
        expect(reply == req);
        if (reply.at("complete") == false) throw Gap{"incomplete_drain"};
        drains.emplace_back();
        for (const auto& a : actions) drains.back().push_back(decode(a, delivered, terminal));
        outputs.push_back(actions);
    }
    if (capabilities.at("reset") == false) finish();

    // Compare identical visible inputs across phases too, even when two
    // different response streams induce the same final checker verdict.
    const auto input = hash(inputs), output = hash(outputs);
    auto [it, inserted] = seen.emplace(input, output);
    if (!inserted && it->second != output)
        throw Drift{Json{
            {"visible_sha256", input}, {"first_sha256", it->second}, {"different_sha256", output}}};
    Json result = observe(s, drains);
    result["case"]["consumer"] = "external/1";
    result["peer_sha256"] = digest;
    return result;
}
} // namespace marketreplay::race

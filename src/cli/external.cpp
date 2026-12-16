#include "channel.hpp"

#include <algorithm>
#include <deque>
#include <fstream>

namespace marketreplay::cli {
namespace {
using Batch = std::vector<Event>;

class Adapter {
    std::string executable_, path_, mode_;
    unsigned batch_, timeout_;
    std::unique_ptr<Channel> channel_;
    std::deque<Observation> pending_;
    bool restarted_ = false;
    Sequence confirmed_ = 0;
    static constexpr std::uint64_t basis = 14695981039346656037ULL;
    std::uint64_t fingerprint_ = basis;

    void start(const Json& header) {
        channel_ = std::make_unique<Channel>(executable_, timeout_);
        auto ready = channel_->exchange(
            {{"type", "hello"}, {"protocol", "1"}, {"mode", mode_}, {"header", header}});
        const auto& modes = ready.at("modes");
        if (ready.at("type") != "ready" || ready.at("protocol") != "1" ||
            ready.at("format") != header.at("format") || ready.at("rules") != header.at("rules") ||
            ready.at("reset") != true || ready.at("durable") != false || !modes.is_array() ||
            std::find(modes.begin(), modes.end(), mode_) == modes.end())
            throw std::runtime_error("incompatible adapter capabilities");
    }

    Batch read(LogReader& reader, Sequence limit) const {
        Batch batch;
        while (batch.size() < batch_ && batch.size() < limit) {
            auto event = reader.next();
            if (!event) break;
            batch.push_back(std::move(*event));
        }
        return batch;
    }

    Json send(const Batch& batch, std::uint64_t& fingerprint) {
        Json rows = Json::array();
        for (const auto& event : batch) rows.push_back(event.row);
        auto reply = channel_->exchange({{"type", "batch"}, {"events", rows}});
        auto& items = reply.at("items");
        if (reply.at("type") != "applied" || !items.is_array() || items.size() != batch.size())
            throw std::runtime_error("invalid adapter acknowledgement");
        for (std::size_t i = 0; i < batch.size(); ++i) {
            auto& item = items.at(i);
            auto& view = item.at("view");
            if (item.at("seq") != batch[i].row.at("seq") || !view.is_object() ||
                (mode_ == "trades" && !view.at("trades").is_array()) ||
                (mode_ != "trades" &&
                 (!view.at("asks").is_array() || !view.at("bids").is_array())) ||
                (mode_ == "full" &&
                 (!view.at("receipt").is_object() || !view.at("active_ids").is_array())))
                throw std::runtime_error("invalid adapter observation");
        }
        // Keep a bounded accidental-drift check, not a history of every book.
        for (const auto& bytes : {rows.dump(), items.dump()})
            for (unsigned char c : bytes) fingerprint = (fingerprint ^ c) * 1099511628211ULL;
        return std::move(items);
    }

    void reconnect(const Json& header) {
        channel_.reset();
        if (restarted_) throw std::runtime_error("adapter restart budget exhausted");
        restarted_ = true;
        std::ifstream file(path_, std::ios::binary);
        LogReader prefix(file);
        if (prefix.header() != header) throw std::runtime_error("adapter input header changed");
        start(header);
        auto hash = basis;
        // Only fully delivered batches enter this prefix. Rebuild from zero
        // without sending historical receipts or trades to the caller again.
        for (Sequence left = confirmed_; left;) {
            auto batch = read(prefix, left);
            if (batch.empty()) throw std::runtime_error("adapter input shortened");
            send(batch, hash);
            left -= batch.size();
        }
        if (hash != fingerprint_) throw std::runtime_error("adapter prefix changed on restart");
    }

  public:
    Adapter(std::string executable, std::string path, std::string mode, unsigned batch,
            unsigned timeout)
        : executable_(std::move(executable)), path_(std::move(path)), mode_(std::move(mode)),
          batch_(batch), timeout_(timeout) {}

    std::optional<Observation> next(LogReader& reader) {
        if (pending_.empty()) {
            if (!channel_) start(reader.header());
            auto batch = read(reader, batch_);
            if (batch.empty()) {
                channel_->finish();
                return std::nullopt;
            }
            Json items;
            for (;;) {
                try {
                    items = send(batch, fingerprint_);
                    break;
                } catch (const Disconnected&) {
                    reconnect(reader.header());
                }
            }
            confirmed_ = batch.back().seq;
            for (std::size_t i = 0; i < batch.size(); ++i)
                pending_.push_back({std::move(batch[i]), std::move(items[i].at("view"))});
        }
        auto item = std::move(pending_.front());
        pending_.pop_front();
        return item;
    }
};
} // namespace

ViewSource external_source(std::string executable, std::string path, std::string mode,
                           unsigned batch, unsigned timeout_ms) {
    if (!batch || batch > 64) throw std::invalid_argument("batch-size must be in 1..64");
    if (!timeout_ms || timeout_ms > 60000)
        throw std::invalid_argument("timeout-ms must be in 1..60000");
    auto adapter = std::make_shared<Adapter>(std::move(executable), std::move(path),
                                             std::move(mode), batch, timeout_ms);
    return [adapter](LogReader& reader) { return adapter->next(reader); };
}
} // namespace marketreplay::cli

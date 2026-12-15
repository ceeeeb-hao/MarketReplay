#include "marketreplay/session.hpp"

#include <limits>
#include <stdexcept>
#include <utility>

namespace marketreplay {

OrderState OrderStatus::state() const {
    if (cancelled != 0) return OrderState::cancelled;
    if (remaining() == 0) return OrderState::filled;
    return filled == 0 ? OrderState::open : OrderState::partially_filled;
}

std::optional<OrderStatus> Session::status(OrderId id) const {
    const auto it = orders_.find(id);
    if (it == orders_.end()) return std::nullopt;
    return it->second;
}

Receipt Session::process(Sequence seq, CommandId id, Command command) {
    if (watermark_ == std::numeric_limits<Sequence>::max() || seq != watermark_ + 1) {
        throw std::invalid_argument("expected consecutive input sequence");
    }

    // Reserve the command identity before changing the book. A conflict must
    // never overwrite the first result, even when that result was a rejection.
    auto [it, inserted] = history_.try_emplace(id, Record{command, {seq, Outcome::accepted}});
    auto& record = it->second;
    if (!inserted) {
        watermark_ = seq;
        if (record.command != command) return {{seq, Outcome::command_conflict}, false};
        return {record.result, true};
    }

    try {
        record.result = std::visit([&](auto op) { return apply(seq, op); }, command);
    } catch (...) {
        history_.erase(it);
        throw;
    }
    watermark_ = seq;
    // Multi-level sweeps may reserve space for the entire book. Do not
    // retain that spare capacity in the session's long-lived retry cache.
    record.result.trades.shrink_to_fit();
    return {record.result, false};
}

Result Session::apply(Sequence seq, Order order) {
    if (!order.valid()) return {seq, Outcome::invalid_order};
    auto [it, inserted] = orders_.try_emplace(order.id, OrderStatus{order});
    if (!inserted) return {seq, Outcome::duplicate_order};

    Result result{seq, Outcome::accepted};
    try {
        result.trades = book_.submit(order);
    } catch (...) {
        orders_.erase(it);
        throw;
    }
    for (const auto& trade : result.trades) {
        // A fill is bounded by both remaining quantities.
        orders_.at(trade.maker).filled += trade.quantity;
        it->second.filled += trade.quantity;
    }
    result.remaining = it->second.remaining();
    return result;
}

Result Session::apply(Sequence seq, Cancel cancel) {
    auto it = orders_.find(cancel.id);
    if (it == orders_.end()) return {seq, Outcome::unknown_order};
    auto& order = it->second;
    if (order.state() == OrderState::filled) return {seq, Outcome::already_filled};
    if (order.state() == OrderState::cancelled) return {seq, Outcome::already_cancelled};

    order.cancelled = book_.cancel(cancel.id);
    if (order.cancelled == 0) throw std::logic_error("active order absent from book");
    return {seq, Outcome::accepted, {}, 0, order.cancelled};
}

}  // namespace marketreplay

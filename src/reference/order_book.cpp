#include "marketreplay/order_book.hpp"

#include <algorithm>
#include <stdexcept>

namespace marketreplay {
namespace {
bool better(Side side, Price price, Price other) {
    return side == Side::buy ? price > other : price < other;
}

bool crosses(const Order& incoming, Price resting_price) {
    return incoming.side == Side::buy ? incoming.price >= resting_price
                                      : incoming.price <= resting_price;
}
}  // namespace

std::vector<Trade> OrderBook::submit(Order incoming) {
    if (incoming.price <= 0 || incoming.quantity <= 0 ||
        (incoming.side != Side::buy && incoming.side != Side::sell)) {
        throw std::invalid_argument("invalid side, price or quantity");
    }

    std::vector<Trade> trades;
    while (incoming.quantity > 0) {
        auto best = resting_.end();
        for (auto it = resting_.begin(); it != resting_.end(); ++it) {
            if (it->side == incoming.side) {
                continue;
            }
            // Strict improvement preserves the earliest order at equal prices.
            if (best == resting_.end() || better(it->side, it->price, best->price)) {
                best = it;
            }
        }
        if (best == resting_.end() || !crosses(incoming, best->price)) {
            resting_.push_back(incoming);
            break;
        }

        const Quantity fill = std::min(incoming.quantity, best->quantity);
        trades.push_back({best->id, incoming.id, best->price, fill});
        incoming.quantity -= fill;
        best->quantity -= fill;
        if (best->quantity == 0) {
            resting_.erase(best);
        }
    }
    return trades;
}

std::vector<Order> OrderBook::snapshot(Side side) const {
    std::vector<Order> orders;
    for (const auto& order : resting_) {
        if (order.side == side) {
            orders.push_back(order);
        }
    }
    std::stable_sort(orders.begin(), orders.end(), [side](const Order& a, const Order& b) {
        return better(side, a.price, b.price);
    });
    return orders;
}
}  // namespace marketreplay

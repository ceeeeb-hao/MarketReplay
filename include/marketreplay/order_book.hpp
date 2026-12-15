#pragma once

#include <cstdint>
#include <vector>

namespace marketreplay {

using OrderId = std::uint64_t;
using Price = std::int64_t;     // ticks
using Quantity = std::int64_t;  // lots

enum class Side { buy, sell };

struct Order {
    OrderId id;
    Side side;
    Price price;
    Quantity quantity;

    bool operator==(const Order&) const = default;
};

struct Trade {
    OrderId maker;
    OrderId taker;
    Price price;
    Quantity quantity;

    bool operator==(const Trade&) const = default;
};

// Single instrument. The caller supplies a fresh order ID for each submission.
class OrderBook {
public:
    [[nodiscard]] std::vector<Trade> submit(Order incoming);

    // Best price first, then arrival order. Quantities are remaining lots.
    [[nodiscard]] std::vector<Order> snapshot(Side side) const;

private:
    std::vector<Order> resting_;
};

}  // namespace marketreplay

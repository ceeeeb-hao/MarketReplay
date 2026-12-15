#include "marketreplay/order_book.hpp"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using namespace marketreplay;
using enum Side;
using Orders = std::vector<Order>;
using Trades = std::vector<Trade>;

void check(bool passed, const std::string& message) {
    if (!passed) {
        throw std::runtime_error(message);
    }
}

void fifo() {
    OrderBook book;
    // IDs deliberately run backwards: priority follows arrival, not the ID.
    constexpr OrderId A = 40, B = 30, C = 20, D = 10;
    check(book.submit({A, sell, 100, 10}).empty(), "step 1: unexpected trade");
    check(book.snapshot(sell) == Orders{{A, sell, 100, 10}}, "step 1: missing A");
    check(book.submit({B, sell, 100, 8}).empty(), "step 2: unexpected trade");
    check(book.snapshot(sell) == Orders{{A, sell, 100, 10}, {B, sell, 100, 8}},
          "step 2: A must precede B");
    check(book.submit({C, buy, 100, 4}) == Trades{{A, C, 100, 4}}, "step 3: C fills A");
    check(book.snapshot(sell) == Orders{{A, sell, 100, 6}, {B, sell, 100, 8}},
          "step 3: partially filled A must stay ahead of B");
    check(book.submit({D, buy, 100, 6}) == Trades{{A, D, 100, 6}}, "step 4: D fills A");
    check(book.snapshot(sell) == Orders{{B, sell, 100, 8}}, "step 4: only B remains");
    check(book.snapshot(buy).empty(), "step 4: no bids");
}

void non_crossing() {
    OrderBook book;
    check(book.submit({1, sell, 100, 10}).empty(), "initial ask");
    check(book.submit({2, sell, 100, 8}).empty(), "second ask");
    check(book.submit({3, buy, 99, 4}).empty(), "99 must not cross 100");
    check(book.snapshot(sell) == Orders{{1, sell, 100, 10}, {2, sell, 100, 8}},
          "asks unchanged");
    check(book.snapshot(buy) == Orders{{3, buy, 99, 4}}, "bid rests");
}
}  // namespace

int main() {
    try {
        fifo();
        non_crossing();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

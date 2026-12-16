#include "marketreplay/engine.hpp"

#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>

namespace {
using namespace marketreplay;
using enum Side;
using enum Outcome;

void check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

void lifecycle(Engine& engine) {
    engine.reset();
    const auto v = engine.visibility();
    check(v.receipts && v.trades && v.queues && v.levels && v.active_ids, "visibility");
    try {
        engine.apply(2, 1, Cancel{1});
        throw std::runtime_error("gap accepted");
    } catch (const std::invalid_argument&) {}
    check(engine.apply(1, 1, Cancel{1}).result.outcome == unknown_order, "empty cancel");
    check(engine.apply(2, 2, Order{1, buy, 0, 5}).result.outcome == invalid_order, "bad price");
    check(engine.apply(3, 3, Order{1, buy, 1, 5}).result.remaining == 5, "reuse rejected ID");
    check(engine.apply(4, 1, Cancel{1}).replayed, "retry rejected cancel");
    check(engine.apply(5, 3, Cancel{1}).result.outcome == command_conflict, "ID conflict");
    check(engine.apply(6, 3, Order{1, buy, 1, 5}).replayed, "conflict replaced history");
    engine.apply(7, 7, Order{2, buy, 2, 3});
    engine.apply(8, 8, Order{3, buy, 2, 4});
    engine.apply(9, 9, Order{4, buy, 3, 2});
    const Order taker{5, sell, 1, 10};
    const auto fills = engine.apply(10, 10, taker);
    check(fills.result.trades == std::vector<Trade>{
        {4, 5, 3, 2}, {2, 5, 2, 3}, {3, 5, 2, 4}, {1, 5, 1, 1}}, "bid sweep");
    auto retry = engine.apply(11, 10, taker);
    check(retry.replayed && retry.result == fills.result && retry.new_trades().empty(), "retry fill");
    check(engine.apply(12, 12, Cancel{1}).newly_cancelled() == 4, "partial cancel");
    check(engine.apply(13, 13, Cancel{1}).result.outcome == already_cancelled, "closed cancel");
    check(engine.apply(14, 14, Cancel{5}).result.outcome == already_filled, "closed taker");
    check(engine.apply(15, 15, Order{2, buy, 2, 3}).result.outcome == duplicate_order, "closed maker");
    check(engine.active_ids().empty(), "stale key");
}

void limits(Engine& engine) {
    engine.reset();
    constexpr auto max = std::numeric_limits<Quantity>::max();
    constexpr auto id = std::numeric_limits<OrderId>::max();
    engine.apply(1, 0, Order{id, sell, max, max});
    engine.apply(2, id, Order{0, sell, max, 1});
    check(engine.levels(sell) == std::vector<PriceLevel>{{max, std::nullopt}}, "total overflow");
    engine.apply(3, 3, Order{1, buy, max, 1});
    check(engine.levels(sell) == std::vector<PriceLevel>{{max, max}}, "total recovered");
    engine.apply(4, 4, Cancel{0});
    check(engine.active_ids() == std::vector<OrderId>{id}, "cancel tail");
    engine.reset();
    check(engine.levels(sell).empty() && engine.active_ids().empty(), "reset active order");
    check(engine.apply(1, 0, Order{id, buy, 1, 1}).result.remaining == 1, "reset history");
}

void mixed(Engine& reference, Engine& indexed) {
    reference.reset();
    indexed.reset();
    std::mt19937_64 rng{42};
    for (Sequence i = 1; i <= 3000; ++i) {
        Command cmd = Order{i, (rng() & 1) ? buy : sell, 95 + Price(rng() % 11),
                            1 + Quantity(rng() % 20)};
        if (i % 4 == 0) {
            auto live = reference.active_ids();
            cmd = Cancel{live.empty() ? i : live[rng() % live.size()]};
        }
        const auto expected = reference.apply(i, i, cmd);
        const auto actual = indexed.apply(i, i, cmd);
        auto where = " at seq " + std::to_string(i);
        check(expected == actual, "receipt" + where);
        check(reference.active_ids() == indexed.active_ids(), "active IDs" + where);
        for (auto side : {buy, sell}) {
            check(reference.snapshot(side) == indexed.snapshot(side), "orders" + where);
            check(reference.levels(side) == indexed.levels(side), "totals" + where);
        }
    }
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    try {
        auto reference = make_reference();
        auto indexed = make_indexed();
        std::string_view name = argv[1];
        if (name == "mixed") mixed(*reference, *indexed);
        else if (name == "lifecycle") { lifecycle(*reference); lifecycle(*indexed); }
        else if (name == "limits") { limits(*reference); limits(*indexed); }
        else return 2;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

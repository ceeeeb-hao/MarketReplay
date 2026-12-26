#pragma once

#include "input.hpp"

namespace marketreplay::race {
// One instance per order. Only delivered messages and the initial target cross
// this boundary. Neither facts, later callbacks nor expected.json are visible.
class Consumer {
    const std::string policy;
    const Number target;
    Ledger seen;
    Number known = 0;
    Maybe declaration;
    bool pending = false;
    bool closed = false;

  public:
    Consumer(std::string name, Number goal) : policy(std::move(name)), target(goal) {}

    // Only a pending terminal can arm the scheduler's optional reconciliation timer.
    bool waiting() const { return pending; }

    std::vector<Message> deliver(const Message& input) {
        std::vector<Message> out;
        // Context rows occupy a schedule slot without crediting the target order.
        if (input.kind == "context") return out;
        if (input.kind == "trade") {
            if (seen.emplace(input.trade_id, *input.qty).second) {
                known = add(known, *input.qty);
                out.push_back(input);
            }
        } else if (input.kind == "terminal" && !pending && !closed) {
            declaration = input.qty;
            pending = true;
        }
        if (!pending) return out;

        const bool aligned = declaration == known;
        if (policy == "guarded/1" && !aligned && input.kind != "timeout") return out;
        pending = false;
        closed = true;

        // An explicit timeout closes the automatic path, even if a fill arrives later.
        if (input.kind == "timeout") {
            out.push_back({"reconcile", {}, {}});
            return out;
        }
        out.push_back({"terminal", {}, declaration});
        if (policy == "cautious/1" && !aligned)
            out.push_back({"reconcile", {}, {}});
        else if (known < target)
            out.push_back({"intent", {}, target - known});
        return out;
    }
};
} // namespace marketreplay::race

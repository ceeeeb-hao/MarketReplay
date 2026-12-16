# MarketReplay

A C++20 tool for deterministic replay of order submissions, cancellations and
retries. Version 0.3.0 runs a single-instrument reference engine and writes one
receipt per command plus the final queues. Differential testing and recovery are planned.

## Why the order queue matters

A and B offer 10 and 8 lots at the same price. C buys 4. If a matching engine
moves A behind B after the partial fill, the best ask and total size still look
correct. The next buyer, D, trades with the wrong seller. The FIFO test catches
the queue change before D arrives.

## Build and test

Use CMake 3.20+ and a C++20 compiler. The CLI uses an installed nlohmann_json
3.11+ CMake package or downloads the SHA-256-checked 3.11.3 header at configure
time. For offline builds, install the package first or pass
`-DMARKETREPLAY_BUILD_CLI=OFF` to build just the dependency-free core, demos and core tests.
From the repository root with a single-configuration generator, run

```sh
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release --parallel
ctest --test-dir build/release --output-on-failure
./build/release/fifo_demo
./build/release/session_demo
```

For LLVM-MinGW on Windows, put the compiler, CMake and mingw32-make on PATH.
Use a fresh build directory and configure with
`cmake -S . -B build/win -G "MinGW Makefiles" -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Release`.
Build and test with the same directory, then run `./build/win/fifo_demo.exe`.

## Replay a file

Run these commands from the repository root after building Release.

```sh
./build/release/marketreplay replay --engine reference --input examples/fifo.jsonl
./build/release/marketreplay replay --input examples/session.jsonl --speed 10
./build/release/marketreplay generate --scenario sweep --seed 42 --rounds 100 --output sweep.jsonl
./build/release/marketreplay replay --input sweep.jsonl --output results.jsonl
```

In [fifo.jsonl](examples/fifo.jsonl), A through D have IDs 40, 30, 20 and 10.
Both buyers should fill against 40, leaving 8 lots on 30. Compare the
[expected receipts](tests/fifo.expected.jsonl) or try the
[cancellation log](examples/session.jsonl). See the [JSONL guide](docs/jsonl.md)
for the schema, generator scenarios and error handling.

The [C++ example](examples/fifo.cpp) prints the remaining sell queue after each order.

```text
A  asks: A(10)
B  asks: A(10) B(8)
C  filled 4 with A at 100  asks: A(6) B(8)
D  filled 6 with A at 100  asks: B(8)
```

## A cancellation that arrives twice

In the [session example](examples/session.cpp), a seller posts 10 lots and fills
4. The first cancellation removes 6 lots. A retry gets the original receipt,
even though the order has left the book.

```text
Posted: 10
Filled: 4
Cancelled: 6
Retry: original=6, newly cancelled=0
New cancel: already cancelled
Remaining: 0
```

### Session rules (0.2.0)

Use [Session](include/marketreplay/session.hpp) for order identity and lifecycle.
One instance represents one single-threaded, in-memory session. Start a fresh
instance to reuse IDs. The session retains every accepted order and every first
command result, so memory grows with session length.

| Input to `process(seq, command_id, command)` | Behavior |
| --- | --- |
| Sequence other than watermark + 1, starting at 1 | Throws `std::invalid_argument` without consuming the input |
| New order with a fresh ID | Matches immediately, then rests any residual |
| New command reusing an accepted order ID | Rejects with `duplicate_order`, including after fill or cancellation |
| Cancel an active order | Removes the entire remainder without changing other orders' priority |
| Cancel an absent or closed order | Returns `unknown_order`, `already_filled` or `already_cancelled` |
| Same command ID and identical payload at a new sequence | Returns the original result, including rejections, with `replayed=true` |
| Same command ID with a changed payload | Rejects with `command_conflict` and retains the first result |

Every sequenced input advances the watermark, including retries and business
rejections. An invalid new order consumes its command ID but leaves the order ID
available. A rejection does not change any existing order's state.

- Use `status(id)` for the current order and its filled, cancelled and remaining
  lots. Open and partially filled orders can transition to filled or cancelled.
- Use `result` for the historical response. The original execution sequence
  and zero-based trade index identify each trade within this session.
- Use `new_trades()` and `newly_cancelled()` for downstream effects. Retain the
  receipt while reading the trade span. A retry emits no new effects.
- Prices and quantities are positive signed 64-bit integers. If a derived
  tick-lot product or side total would overflow, `Trade::notional()` or
  `OrderBook::total_quantity()` returns `std::nullopt`. Fills remain valid.

## Low-level book contract

- Include [order_book.hpp](include/marketreplay/order_book.hpp) and link the
  `market_replay` target. Use a single caller and a fresh ID per order.
  Direct callers are responsible for uniqueness. Session enforces it.
- `OrderBook::submit` returns fills in execution order. Price and quantity are
  positive integer ticks and lots. Invalid sides or nonpositive values throw
  `std::invalid_argument` before modifying the book.
- The best opposite price wins. Ties follow arrival order. Trades execute at the
  resting price. Unfilled quantity stays on the book.
- `snapshot(side)` returns an independent copy in price-time order.
- The model scans resting orders for each fill. Direct `cancel(id)` returns
  the removed quantity or zero if absent. Persistence is outside this version.

[Book tests](tests/book_tests.cpp) include the example, non-crossing orders, mirrored
sweeps, invalid inputs and per-order conservation across 1,000 seeded submissions.
[Session tests](tests/session_tests.cpp) cover queue position, retries, conflicts,
numeric bounds, deterministic execution and 1,500 mixed commands.
These are synthetic scenarios under simplified rules for offline testing.

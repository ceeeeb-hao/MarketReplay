# MarketReplay

A C++20 tool for testing changes to matching engines. Replay one order log
against two independent implementations and inspect the first observable
difference in their receipts, trades or order books. On Linux, kill a writer
mid-command and verify that acknowledged orders survive recovery. Shrink
a failing log into a small case that another developer can replay.

[中文快速开始](docs/quickstart-zh.md) · [Shrink a failure](docs/shrink.md) · [Recovery](docs/recovery.md) · [Comparison](docs/compare.md) · [Benchmarks](bench/README.md) · [Input format](docs/jsonl.md) · [Contributing](CONTRIBUTING.md) · [MIT](LICENSE)

```mermaid
flowchart LR
    Log[JSONL commands] --> Reader[Validate sequence and logical time]
    Reader --> A[Reference engine · linear scan]
    Reader --> B[Indexed engine · price levels and FIFO]
    A --> View[Compare after each command]
    B --> View
    View --> Report[JSON report · match or first difference]
    Report -->|Mismatch| Reduce[Reduce and replay]
    Reduce --> Bundle[Standalone failure case]
```

## Why the order queue matters

A and B offer 10 and 8 lots at the same price. C buys 4. If a matching engine
moves A behind B after the partial fill, the best ask and total size still look
correct. The next buyer, D, trades with the wrong seller. The FIFO test catches
the queue change before D arrives. Try the four orders in [fifo.jsonl](examples/fifo.jsonl).

| Seq | Order at 100 ticks | Correct asks | Faulty asks |
| --- | --- | --- | --- |
| 1 | Sell 10, ID 40 | 40 × 10 | 40 × 10 |
| 2 | Sell 8, ID 30 | 40 × 10, 30 × 8 | 40 × 10, 30 × 8 |
| 3 | Buy 4, ID 20 | 40 × 6, 30 × 8 | 30 × 8, 40 × 6 |
| 4 | Buy 6, ID 10 | 30 × 8 | 30 × 2, 40 × 6 |

## Build and test

Use CMake 3.20+ and a C++20 compiler. Linux CLI tests also require Python
3.8+ and a linker supporting GNU `--wrap`. The CLI uses an installed nlohmann_json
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

## Linux test profiles

On Ubuntu 24.04, install the build dependencies for all four profiles.

```sh
sudo apt-get install build-essential cmake python3 clang-18 libclang-rt-18-dev libstdc++-14-dev nlohmann-json3-dev
bash scripts/test-linux.sh gcc-debug
bash scripts/test-linux.sh gcc-release
bash scripts/test-linux.sh clang-release
bash scripts/test-linux.sh clang-sanitize
```

Each profile builds and runs CTest in `build/<profile>`. For the commands
below, substitute `build/gcc-release` for `build/release` if using the script.
Set `BUILD_ROOT` to move builds off shared storage, `JOBS` for parallelism
and `CLANGXX` to select another Clang binary. The sanitizer profile enables
ASan and UBSan. If Clang cannot link `-lstdc++`, check the selected GCC
installation with `clang++-18 -v` and install its matching libstdc++ development
package. Multiple GCC versions can coexist.

## Shrink 1,004 commands to three

Version 0.7.0 can extract a failing sequence from a noisy log. From the
repository root, run the test build with a deliberate FIFO bug.

```sh
python3 examples/noisy_fifo.py > build/noisy.jsonl
./build/release/marketreplay_demo shrink --input build/noisy.jsonl --candidate faulty-fifo --mode full --dir build/queue-case
./build/release/marketreplay_demo compare --candidate faulty-fifo --input build/queue-case/input.jsonl
```

The reduced case keeps original commands **201, 402 and 603**. The final
command above deliberately exits 1 with the same queue error. Trades-only
comparison also needs command 804. The bundle includes a log, a sequence
map, the confirmed report and replay instructions.

On Linux, test multiple recovery boundaries in isolated processes.

```sh
./build/release/marketreplay matrix --input examples/fifo.jsonl --at 1,3 --stages mid-frame,after-sync --repeat 3
```

See the [reduction and matrix guide](docs/shrink.md) for limits, failure
identity, timeouts and a recovery example.

## Kill a writer and verify recovery (Linux)

In v0.6.0, try interrupting the first buy after its write-ahead log (WAL)
record has synced but before the client receives a reply.

```sh
./build/release/marketreplay verify-recovery --input examples/fifo.jsonl --crash-at 3 --stage after-sync --dir build/crash-demo
./build/release/marketreplay inspect-recovery --dir build/crash-demo
```

The parent receives two acknowledgements. Recovery finds three complete
commands. Retrying the outstanding buy produces zero duplicate trades.
The retained directory contains the final state after all four commands.
Use a fresh directory on each run or omit `--dir` for temporary storage.
See the [eight crash stages and storage protocol](docs/recovery.md).
This checks process exits on a live Linux host. Power loss and external
message delivery are outside the experiment.

## Find a divergence

MarketReplay compares a linear reference book with a price-indexed book.
Both start empty. Run these commands separately from the repository root.

```sh
./build/release/marketreplay compare --reference reference --candidate indexed --input examples/fifo.jsonl
./build/release/marketreplay_demo compare --candidate faulty-fifo --input examples/fifo.jsonl
```

The first command reports `"status": "match"` for all four commands (exit 0).
The second deliberately moves a partially filled order to the back of its
queue (exit 1). Here are selected fields from its JSON report.

```json
{
  "difference": {
    "actual": "30",
    "expected": "40",
    "field": "asks[0].order_id"
  },
  "line": "4",
  "mode": "full",
  "seq": "3",
  "status": "divergence"
}
```

Append `--mode trades` to the second command to see the wrong maker at
sequence 4. With `--mode aggregate`, both sides show 8 lots at 100 after
the last trade, so the comparison passes. The report states exactly what
was checked. Only the test build (`BUILD_TESTING=ON`, the default) produces
`marketreplay_demo`. Faults are excluded from the regular CLI.

See [comparison modes and exit codes](docs/compare.md) for CI usage,
adapter capabilities and two more failure examples.

## Measure an engine change

Does storing a price-level iterator alongside every live order make cancellation
faster? The [v0.5.0 experiment](bench/README.md) tests that trade-off across
four workloads and includes raw samples. The cache is off by default.

```sh
./build/release/marketreplay generate --scenario sweep --rounds 1000 --seed 42 --output benchmark.jsonl
./build/release/marketreplay compare --input benchmark.jsonl
./build/release/marketreplay_bench benchmark.jsonl
```

The benchmark measures one indexed engine, including command history and
receipt construction. Parsing, encoding and per-command latency sampling
run separately. Run the comparison first to check semantics.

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
  the removed quantity or zero if absent. This low-level API stays in memory.
  The Linux recovery harness journals commands for the indexed engine.

[Book tests](tests/book_tests.cpp) include the example, non-crossing orders, mirrored
sweeps, invalid inputs and per-order conservation across 1,000 seeded submissions.
[Session tests](tests/session_tests.cpp) cover queue position, retries, conflicts,
numeric bounds, deterministic execution and 1,500 mixed commands.
These are synthetic scenarios under simplified rules for offline testing.

## License

MarketReplay is distributed under the [MIT License](LICENSE). The CLI uses
[nlohmann/json](https://github.com/nlohmann/json/blob/v3.11.3/LICENSE.MIT)
under its own MIT license. Include its notice when redistributing CLI binaries.

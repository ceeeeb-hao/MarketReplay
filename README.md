<div align="center">

<p><img src="docs/assets/marketreplay.svg" width="960" alt="MarketReplay · Matching engines and order events" /></p>

[![CI](https://github.com/ceeeeb-hao/MarketReplay/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/ceeeeb-hao/MarketReplay/actions/workflows/ci.yml)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-315c90)](docs/build.md)
[![Platforms](https://img.shields.io/badge/platform-Linux%20%7C%20Windows-435979)](docs/build.md)
[![MIT](https://img.shields.io/badge/license-MIT-087f73)](LICENSE)

**Replay orders, expose callback races and turn the first mismatch into a regression test.**

[Quick start](#quick-start) · [Bug Museum](#trading-bug-museum) · [Test a consumer](#connect-an-order-consumer) · [Connect an engine](#connect-an-engine) · [简体中文](README.zh-CN.md)

</div>

## Same fills. Why replace ten lots instead of six?

A buy order for **10** lots fills **4**. The venue cancels the remaining **6**.
Two callbacks share a timestamp of 4 ms. If the client processes the
cancellation first, it plans to buy **10 more**. Deliver the fill first and
it plans **6**. The guarded client waits until the fill details agree with
the cumulative quantity.

[![Switching the two callbacks at 4 ms changes the eager client's intended quantity from 10 to 6. The guarded client always intends 6.](docs/assets/order-race.gif)](https://github.com/ceeeeb-hao/MarketReplay/raw/refs/heads/main/docs/demo/order-race.zip)

**[Download the interactive replay · ZIP, 15 KB](https://github.com/ceeeeb-hao/MarketReplay/raw/refs/heads/main/docs/demo/order-race.zip)** · [View HTML source](docs/demo/order-race.html) · [Walkthrough](docs/race-report.md)

Unzip and open `order-race.html` in a browser. Select **Case C** and switch
between **Terminal first** and **Fill first**. The file works offline in English
and Chinese. The example uses synthetic events and never submits orders.

## Quick start

Use CMake 3.20+ and a C++20 compiler. The default Linux test build also
needs Python 3.8+ and a linker with GNU `--wrap` support.
See [build instructions](docs/build.md) for Windows, dependencies and offline builds.

```sh
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release --parallel 4
./build/release/marketreplay compare --input examples/fifo.jsonl
```

Expect `"status": "match"` on all [four commands](examples/fifo.jsonl).

To rebuild the interactive example from the built-in fixtures, choose a fresh directory.

```sh
./build/release/marketreplay museum verify S002 --dir build/waits
```

Open `build/waits/review/report.html`. Before trying a tie, compare B and C.
Both publish the terminal at 4 ms and credit the fill at 7 ms. Only the
timestamps before the callbacks explain the difference. In B the detail
arrives late. In C it spends **5 ms** waiting in the ready queue.

<details>
<summary>Inspect the original timeline for C</summary>

![The fill arrives at 1 ms, waits until 6 ms and runs for 1 ms. The guarded consumer waits 3 ms to decide.](docs/assets/callbacks.png)

</details>

### Replay the failing order

```sh
./build/release/marketreplay race explore --case tests/race/fixtures/tie --dir build/tie
./build/release/marketreplay race replay --case tests/race/fixtures/tie --trace build/tie/violation.json
./build/release/marketreplay race replay --case tests/race/fixtures/tie --trace build/tie/normal.json
```

Run each line separately. The expected exits are **1, 1, 0**. The first
command finds both schedules. The next two replay the violation and its
passing counterpart. [Explore schedules](docs/race-explorer.md) ·
[Reduce nine callbacks to two](docs/race-shrink.md) · [Event format](docs/order-events.md)

## Trading Bug Museum

Run `./build/release/marketreplay museum list` to browse the
[four cases](examples/museum/README.md). Historical cases check archived
observations offline. Use `--native` with trusted pinned sources on Linux
to run the actual upstream revisions.

| Case | Question | Evidence |
| --- | --- | --- |
| [H001 · Liquibook #32](docs/liquibook-32.md) | Which quantity should an amendment report after a partial fill? | Replace callbacks before and after the fix |
| [H002 · NautilusTrader #5429](docs/nautilus-5429.md) | Can a cancellation overtake the fill detail? | Lighter dispatcher output after each input frame |
| [S001 · FIFO priority](docs/fifo-walkthrough.md) | Can two identical price levels hide different first sellers? | Synthetic one-lot probe |
| [S002 · Callback order](docs/race-report.md) | How does a tie change the replacement decision? | Synthetic timeline and guarded control |

The ten-lot example is a controlled experiment. The historical Lighter
case measures publication order only.

## Connect an order consumer

Can retries double-count a fill even when the final total looks right?
On Linux, run the [offline order consumer check](examples/agent/README.md)
against a deliberately faulty Python peer. This command should exit **1**.

```sh
./build/release/marketreplay race check --case tests/race/fixtures/noisy \
  --peer "$PWD/examples/agent/retry.py" --dir build/retry
```

The distinct total still reads **4**. Event `D` publishes the same trade
again. Inspect `build/retry/result.json`, then rerun `build/retry/repro`
with `consumer.py` in a fresh output directory. The CLI, Agent and CI
use the same checker.

## Liquibook integration

### A historical bug in three steps

A seller posts **10** lots. A buyer takes **4**. The seller reduces the
remaining quantity by **2**. What should the replace callback report?

| [Liquibook #32](https://github.com/enewhuis/liquibook/issues/32) | Before the amendment | After |
| --- | ---: | ---: |
| Parent revision | 10 | 8 |
| Fixed revision | **6** | **4** |

[Reproduce the upstream fix](docs/liquibook-32.md) with the same native
test against both revisions. Only the complete sequence distinguishes
them. This checks the callback arguments. It makes no claim about extra fills.

Run `./build/release/marketreplay museum verify H001 --dir build/replace`
to check the archive. Only an explicit `--native` with a trusted checkout
rebuilds both revisions on Linux.

The [standalone adapter](adapters/liquibook/README.md) also checks ordered fills
against [six hand-calculated cases](tests/matching/README.md). It exposes trades
only.

[Run both checks on Linux](docs/build.md#optional-liquibook-checks)

## Connect an engine

On Linux, your engine can read requests from stdin and write responses to
stdout. Try the [standalone Python implementation](examples/acceptance/python_engine.py)
with the same four orders. It uses only the standard library.

```sh
./build/release/marketreplay compare --input examples/fifo.jsonl \
  --adapter ./examples/acceptance/python_engine.py --batch-size 4
```

Expect a match. The [integration walkthrough](examples/acceptance/README.md)
also shows how to introduce a queue bug and test recovery using an
[installed CLI](docs/build.md#install-the-cli).

## Architecture

MarketReplay checks two boundaries. At the matching engine, it feeds the
same JSONL commands to two implementations and compares their results.
At the consumer, it varies the order of permitted callbacks and checks
what the client published after each delivery. The [Linux peer](examples/agent/README.md)
sees one input at a time. Only the checker sees the complete order facts.

The diagram follows
the [FIFO demo log](docs/fifo-walkthrough.md), where the partial fill is command 603.

<img src="docs/assets/architecture.svg" width="960" alt="A JSONL log feeds a reference engine and a candidate. The comparator reports the first difference. Shrink reproducible failures from built-in or external engines. Recovery and load tests reuse the log." />

| Task | What to inspect |
| --- | --- |
| [Replay a log](docs/jsonl.md) | Logical time, cancellations and retries under the [matching rules](docs/session.md) |
| [Compare engines](docs/compare.md) | Expected and actual values, trade by trade or order by order |
| [Explain a difference](docs/verification-report.md) | First queue change, first changed fill and stability across fresh runs |
| [Shrink a failure](docs/shrink.md) | Surviving commands and original positions. [Pack and verify](docs/repro.md) an external case |
| [Check a baseline](docs/regress.md) | Did the previous external build already disagree? |
| [Generate cases](docs/fuzz.md) | Seeded order streams, matching properties and a replayable witness |
| [Check crash recovery](docs/recovery-evidence.md) | Distinguish a cached fill in a retry response from a new execution |
| [Connect a process](docs/adapter.md) | Responses from your engine and [market data snapshots and deltas](docs/adapter.md#market-data) |
| [Test under load](bench/load.md#locate-periodic-stalls) | Recurring stalls by command position, sender lag and service time |

**Scope.** The C++20 core runs on Linux and Windows. It models one instrument
per session, integer ticks and lots, and price-time priority. External engines,
reproduction bundles, recovery and scheduled load tests require Linux.
Use trusted executables and synthetic orders offline.

[Load test controls](bench/load.md#controlled-experiments) · [Engine benchmarks](bench/README.md) · [Tagged versions](https://github.com/ceeeeb-hao/MarketReplay/tags)

---

[1.x compatibility](docs/compatibility.md) · [Contributing](CONTRIBUTING.md) · [Changelog](CHANGELOG.md) · [MIT license](LICENSE) · [Third-party notices](THIRD_PARTY_NOTICES.md)

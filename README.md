<div align="center">

<p><img src="docs/assets/marketreplay.svg" width="960" alt="MarketReplay · Matching engine verification" /></p>

[![CI](https://github.com/ceeeeb-hao/MarketReplay/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/ceeeeb-hao/MarketReplay/actions/workflows/ci.yml)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-315c90)](docs/build.md)
[![Platforms](https://img.shields.io/badge/platform-Linux%20%7C%20Windows-435979)](docs/build.md)
[![MIT](https://img.shields.io/badge/license-MIT-087f73)](LICENSE)

**Replay trading events, find the first difference in fills or callbacks, and check a fix.**

[Quick start](#quick-start) · [Trading Bug Museum](examples/museum/README.md) · [Liquibook case](#liquibook-integration) · [Connect an engine](#connect-an-engine) · [简体中文](README.zh-CN.md)

</div>

## Six lots left. Why would the client buy ten?

An order for ten lots fills four. At 4 ms the client sees a cancellation.
The fill detail is credited at 7 ms. Acting on the cancellation alone,
the strategy intends to buy **four lots too many**.

Two synthetic schedules produce those same callbacks. In B the detail
arrives at 6 ms. In C it is ready at 1 ms and spends five milliseconds
in the executor queue. Callback order alone cannot tell them apart.

<img src="docs/assets/callbacks.png" width="960" alt="Case C. After a five millisecond queue wait, the guarded consumer credits the fill and intends six lots instead of ten." />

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

From a checkout containing the museum, choose a new output directory.

```sh
./build/release/marketreplay museum list
./build/release/marketreplay museum verify S002 --dir build/waits
```

Open `build/waits/review/report.html` and switch between B and C. Select
**Try a tie** in C. When both callbacks land at 4 ms, which runs first?
Switch the order and watch the intent change. The bilingual report works
offline and never submits an order.

[Browse all four cases](examples/museum/README.md) · [FIFO terminal demo and one-lot probe](docs/fifo-walkthrough.md)

### Can retries double-count a fill?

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

The same JSONL log drives both engines. After each command, the comparator
checks their outputs and stops at the first difference. The diagram follows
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

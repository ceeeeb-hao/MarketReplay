<div align="center">

<img src="docs/assets/marketreplay.svg" width="960" alt="MarketReplay — matching engine verification. The first queue mismatch appears at command 3." />

**Replay the same orders through two matching engines. Find the first decision that differs.**

[![C++ tests](https://github.com/ceeeeb-hao/MarketReplay/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/ceeeeb-hao/MarketReplay/actions/workflows/ci.yml)
[![Latest tag](https://img.shields.io/github/v/tag/ceeeeb-hao/MarketReplay?sort=semver&label=version&color=087f73)](https://github.com/ceeeeb-hao/MarketReplay/tags)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-315c90)](docs/build.md)
[![License: MIT](https://img.shields.io/badge/license-MIT-62768c)](LICENSE)

[Quick start](#quick-start) · [Connect an engine](docs/adapter.md) · [1.x compatibility](docs/compatibility.md) · [中文快速开始](docs/quickstart-zh.md)

</div>

## Same price. Same volume. Wrong seller.

Two sellers offer **10** and **8** lots at the same price. A buyer takes **4**.
Both engines report **14** lots left. Did the first seller keep their place?

| After command 3 | First in line | Second in line | Who gets the next fill? |
| --- | --- | --- | --- |
| Reference | **`#40`** × 6 | `#30` × 8 | `#40` |
| Faulty engine | **`#30`** × 8 | `#40` × 6 | `#30` |

MarketReplay catches the queue change **one command before the wrong trade**.
It checks every step of a deterministic order log and saves the input context,
expected value and actual value in a JSON report.

## Quick start

Use CMake 3.20+ and a C++20 compiler. Linux tests also
require Python 3.8+. See [build instructions](docs/build.md) for dependencies,
Windows and offline builds.

```sh
git clone --branch v1.0.0 https://github.com/ceeeeb-hao/MarketReplay.git
cd MarketReplay
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release --parallel 4
./build/release/marketreplay compare --input examples/fifo.jsonl
```

The built-in reference and indexed engines agree on all four commands.
Now run the same [four orders](examples/fifo.jsonl) with a deliberate FIFO bug.

```sh
./build/release/marketreplay_demo compare --candidate faulty-fifo --input examples/fifo.jsonl
```

The demo exits with code **1**. Here are the key fields from its report.

```json
{
  "status": "divergence",
  "seq": "3",
  "difference": { "field": "asks[0].order_id", "expected": "40", "actual": "30" }
}
```

Try `--mode trades` to see the wrong maker at command 4. With `--mode aggregate`,
the same faulty engine passes. [See what each mode checks.](docs/compare.md)

## Bring your own engine

On Linux, connect an executable over stdin and stdout. This
[Python engine](examples/acceptance/python_engine.py) implements price-time
priority, cancellation and retries using only the standard library.

```sh
./build/release/marketreplay compare --input examples/fifo.jsonl \
  --adapter ./examples/acceptance/python_engine.py --batch-size 4
```

Expect a match. Try the [standalone exercise](examples/acceptance/README.md)
to reproduce a queue bug and verify crash recovery with an
[installed CLI](docs/build.md#install-the-cli).

## Explore

| I want to… | Start here |
| --- | --- |
| Generate repeatable orders and replay cancellations | [Log format](docs/jsonl.md) · [Matching rules](docs/session.md) |
| Turn 1,004 commands into a three-command regression case | [Shrink a failure](docs/shrink.md) |
| Test a crash between a journal write and its acknowledgement | [Recovery on Linux](docs/recovery.md) |
| Follow price levels through a missing update | [Snapshots and deltas](docs/adapter.md#market-data) |
| Measure queueing, overload and recovery | [Scheduled load and regression checks](bench/load.md) |
| Measure the cost of a data structure change | [Reproducible benchmarks](bench/README.md) |

MarketReplay models one instrument per session with integer ticks, lots and
price-time priority. Use synthetic orders and trusted offline adapters.
The project has no live trading connection.

[Contributing](CONTRIBUTING.md) · [Changelog](CHANGELOG.md) · [MIT license](LICENSE) · [nlohmann/json notice](THIRD_PARTY_NOTICES.md)

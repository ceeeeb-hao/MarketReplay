<div align="center">

<p><img src="docs/assets/marketreplay.svg" width="960" alt="MarketReplay · Matching engine verification" /></p>

[![CI](https://github.com/ceeeeb-hao/MarketReplay/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/ceeeeb-hao/MarketReplay/actions/workflows/ci.yml)
[![Latest tag](https://img.shields.io/github/v/tag/ceeeeb-hao/MarketReplay?sort=semver&label=version&color=087f73)](https://github.com/ceeeeb-hao/MarketReplay/tags)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-315c90)](docs/build.md)
[![Platforms](https://img.shields.io/badge/platform-Linux%20%7C%20Windows-435979)](docs/build.md)
[![MIT](https://img.shields.io/badge/license-MIT-087f73)](LICENSE)

**Replay the same orders through two matching engines. Find the first decision that differs.**

[Quick start](#quick-start) · [Architecture](#architecture) · [Connect an engine](#connect-an-engine) · [简体中文](README.zh-CN.md)

</div>

## Same price. Same volume. Wrong seller.

Sell order **#40** arrives first with 10 lots. **#30** joins at the same price with 8.
A buyer takes 4. Both engines show **14 lots left**, but only one preserves time priority.

| Engine | Sell queue, front first | Next fill |
| --- | --- | --- |
| Reference | **#40** × 6 → #30 × 8 | **#40** |
| Faulty FIFO | **#30** × 8 → #40 × 6 | **#30** |

MarketReplay catches the queue change **before the next trade**. Give it a log
with 1,000 unrelated commands mixed in and it still finds the first difference,
then shrinks **1,004 commands to 3**.

<img src="docs/assets/terminal.gif" width="960" alt="The faulty engine moves #30 ahead of #40 at command 603. Only commands 201, 402 and 603 are needed to reproduce the failure. The indexed engine passes." />

<details>
<summary>Reproduce the terminal demo · Bash, Python 3 and jq</summary>

After the [build below](#quick-start), run this from the repository root.
The animation shows selected fields from a Linux v1.0.0 run with timing edited
for readability. Both `faulty-fifo` comparisons deliberately exit **1**.

```bash
(
  set -eo pipefail
  root=$PWD
  export PATH="$root/build/release:$PATH"
  work=$(mktemp -d)
  cd "$work"
  echo "$work"
  python3 "$root/examples/noisy_fifo.py" > orders.jsonl
  marketreplay compare --input orders.jsonl | jq -M "{status, commands}"
  marketreplay_demo compare --candidate faulty-fifo \
    --input orders.jsonl | jq -M "{status, seq, difference}" || test "$?" -eq 1
  marketreplay_demo shrink --candidate faulty-fifo \
    --input orders.jsonl --dir repro |
    jq -M "{status, original_count, reduced_count}"
  jq -Mc ".original_seq" repro/manifest.json
  marketreplay_demo compare --candidate faulty-fifo \
    --input repro/input.jsonl | jq -M "{seq, difference}" || test "$?" -eq 1
  marketreplay compare --input repro/input.jsonl | jq -M "{status, commands}"
)
```

The printed directory contains [the reduced case](docs/shrink.md) in
`repro/input.jsonl`. The manifest maps its three commands back to **201, 402
and 603**. The regular indexed engine matches the reference on both inputs.

</details>

## Quick start

Use CMake 3.20+ and a C++20 compiler. The default Linux test build also
needs Python 3.8+ and a linker with GNU `--wrap` support.
See [build instructions](docs/build.md) for Windows, dependencies and offline builds.

```sh
git clone --branch v1.0.0 https://github.com/ceeeeb-hao/MarketReplay.git
cd MarketReplay
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release --parallel 4
./build/release/marketreplay compare --input examples/fifo.jsonl
```

Expect `"status": "match"` on all [four commands](examples/fifo.jsonl).
Now try the deliberately broken candidate in the test executable.

```sh
./build/release/marketreplay_demo compare --candidate faulty-fifo --input examples/fifo.jsonl
```

Exit code **1** means the engines diverged. The report includes these fields.

```json
{
  "status": "divergence",
  "seq": "3",
  "difference": { "field": "asks[0].order_id", "expected": "40", "actual": "30" }
}
```

On this short log, `--mode full` (default) catches the queue change at command 3.
`--mode trades` catches the wrong seller at command 4. With `--mode aggregate`,
the totals agree throughout. [Compare the three modes](docs/compare.md).

## Architecture

The same JSONL log drives both engines. After each command, the comparator
checks their outputs and stops at the first difference. The diagram follows
the longer demo log, where the partial fill is command 603.

<img src="docs/assets/architecture.svg" width="960" alt="A JSONL log feeds a reference engine and a candidate. The comparator reports the first difference. Built-in cases can be reduced. Recovery and load tests reuse the log." />

| Task | What to inspect |
| --- | --- |
| [Replay a log](docs/jsonl.md) | Logical time, cancellations and retries under the [matching rules](docs/session.md) |
| [Compare engines](docs/compare.md) | Expected and actual values, trade by trade or order by order |
| [Shrink a failure](docs/shrink.md) | A replayable input and its original sequence numbers for built-in engines |
| [Check crash recovery](docs/recovery.md) | Acknowledgements, snapshots and the write-ahead log |
| [Connect a process](docs/adapter.md) | Responses from your engine and [market data snapshots and deltas](docs/adapter.md#market-data) |
| [Test under load](bench/load.md) | Queue time, service time, tail latency and incomplete work |

The portable core models one instrument per session with integer ticks, lots
and price-time priority. External adapters, crash tests and scheduled load
tests run on Linux. Use synthetic orders and trusted executables offline.
There is no live trading connection.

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

## Can the load test tell two slowdowns apart?

In this v0.9.0 experiment, two injected delays cut throughput by nearly the
same amount. The report distinguished the sender from the engine.

| Controlled change | Median throughput change | Pairs over threshold | Report |
| --- | ---: | ---: | --- |
| Same executable | 0.00% | 0/6 | No alarm |
| Space sends at least 12 µs apart | −58.99% | 6/6 | Sender |
| Add 12 µs to engine service time | −60.48% | 6/6 | Engine |

Each run used 5,000 synthetic retry commands at a target of 200,000/s on a
Linux Xeon D-1548 host. These figures measure sensitivity to injected delays.
They do not establish peak capacity or a general false-positive rate.

[Method](bench/load.md#controlled-experiments) · [Raw results](bench/results/load-090.json) · [Engine benchmarks](bench/README.md)

---

[1.x compatibility](docs/compatibility.md) · [Contributing](CONTRIBUTING.md) · [Changelog](CHANGELOG.md) · [MIT license](LICENSE) · [Third-party notices](THIRD_PARTY_NOTICES.md)

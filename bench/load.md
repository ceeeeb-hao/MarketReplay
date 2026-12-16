# Scheduled load and regression checks

Use this Linux experiment to test how a matching engine handles orders that
keep arriving while earlier work is still queued. The [microbenchmark](README.md)
measures individual engine calls. This harness also measures admission,
waiting and acknowledgement.

## Try a burst

Use a Release [build](../docs/build.md) with the CLI enabled, Python 3.8+ and
fresh output paths. Run from the repository root.

```sh
./build/release/marketreplay generate --scenario retry --seed 42 --rounds 1000 --output build/load.jsonl
python3 -B bench/load.py --build build/release --input build/load.jsonl \
  --profile burst --rate 50000 --service-us 6 --dir build/burst
```

Look at `phases[].pending_at_end` in `build/burst/report.json`. Does the
outstanding work rise during the burst and fall during cooldown? Compare it
with `unsent_at_end`. A pile of unsent commands can also mean the window
filled while the engine was busy. Check service times before blaming the sender.

| Profile | Command split | Planned commands/s |
| --- | --- | --- |
| `fixed` | All commands | R |
| `step` | Four equal groups | R, 2R, 4R, R |
| `burst` | Three equal groups | R, 8R, R |

R is `--rate` (default 100,000). The final group takes the remainder. Each
phase needs at least one command. The log determines order. The schedule
replaces the original pacing, with the first arrival at zero and no drift
after a late send. Rates are integers up to 100 million/s per phase, even
if the machine cannot keep up. The run accepts up to two million commands
and one hour of scheduled time. Start small. Full preflight scans the book
after every command, and the collector keeps the entire trace in memory.

## What is measured

The [Python driver](load.py) first checks the input against the reference
in full and aggregate modes for every build. It fingerprints the input
and binaries, then runs each trial in fresh processes. The [C++ driver](load.cpp)
preloads the validated input and forks a worker. The worker warms up once on
the complete log and starts an empty indexed engine. A bounded prefix of
commands is admitted using shared memory. The parent and worker actively
poll, so use two separate physical cores on an otherwise quiet machine.
Use `--cpus S,E` to pin the sender and engine. Without it the OS schedules
both. Parsing, warmup and the Python report run outside the timing interval.

Both processes read Linux `CLOCK_MONOTONIC`. Times are nanoseconds since a
common start. The worker publishes an applied prefix. The sender timestamps
its observation of that prefix. Several commands may share one ack timestamp.
This path measures a local volatile engine. It excludes serialization, adapter
I/O, networking and journal durability.

| Raw CSV column | Meaning | Derived latency |
| --- | --- | --- |
| planned | Scheduled arrival, unaffected by backlog | |
| entered | Sender admits the command | send_lag = entered − planned |
| start | Worker begins processing | queue = start − entered |
| finish | Receipt and business counters ready | service = finish − start |
| ack | Sender observes completion | ack_lag = ack − finish, end_to_end = ack − planned |

The observation window ends after the scheduled duration plus
`--drain-ms` (default 1,000, range 0–60,000). A fully acknowledged run may
finish earlier. `--capacity` (default 256) bounds admitted but unconfirmed
commands. When full, the sender preserves command IDs and order, recording
lag instead of skipping requests. Each trace uses −1 for unreached milestones.

- `input = completed + unfinished`. Completed means acknowledged and includes
  business rejections. `finished` also includes executed but unconfirmed work.
  Unfinished splits into unsent, queued, in_service and unconfirmed.
- `timed_out` overlaps both groups. It counts acknowledgements later than
  `--timeout-us` (default 1,000 from planned arrival) and pending requests
  already past that deadline at cutoff. Timeouts never cancel commands.
- `commands_s` and `trades_s` use acknowledged commands and their newly
  emitted trades. Retries add no new fills. The denominator is the larger
  of planned duration and last ack, or the full window for incomplete runs.
  At low rates the offered load caps measured throughput.
- Phase percentiles group commands by planned arrival. Backlogs include
  carryover at each boundary, before drain. Each distribution gives its
  sample count, mean and nearest-rank P50/P99 for observed endpoints only.
  A small P99 with many missing acknowledgements is inconclusive.
- `peak_rss_kib` is the worker's Linux high-water mark including warmup.
  `scalar_new` counts linked scalar new calls during the worker loop on the
  supported 64-bit static build. Both can include shutdown work after cutoff.
  An unavailable counter is −1.

## Compare two builds

```sh
python3 -B bench/load.py --build build/release --candidate build/release \
  --input build/load.jsonl --rate 200000 --pairs 6 --service-us 12 --dir build/check
```

This example injects a busy wait into the candidate's service time. Replace
`--service-us 12` with `--sender-us 12` to enforce minimum send spacing.
Remove both for a same-build holdout. For a real comparison pass another
build implementing the same measurement contract. An injection affects
only B during paired runs, or the single trial without `--candidate`.

1. Run N fresh A/A pairs to estimate variation. Then run N independent A/B
   pairs, alternating execution order. N defaults to 5 and accepts 3–100.
   The same input, schedule, clock, warmup and ack semantics apply to each pair.
2. For each metric, take the larger of the 90th percentile absolute A/A
   percentage difference and `--impact-pct` (default 5). Pair changes use
   A as the denominator, floored at one unit.
3. A throughput loss or end-to-end P99 increase must exceed its threshold
   in at least two thirds of pairs to signal a regression. Any unfinished
   run yields `incomplete`. Different trade or rejection counts invalidate
   a complete comparison.
4. Apply the same rule to mean service time and mean extra sender delay.
   Extra delay starts when the plan, prior send and required window slot
   all allow admission. Only one of these two alarms must fire to name a
   suspect. Both or neither gives `insufficient_evidence`.

These are descriptive signals. Inspect timeout changes, scheduling noise
and raw counts independently. A successful exit means a report was written.
Shared CI tests accounting and synthetic examples without latency gates.

Each fresh output directory holds `manifest.json` (CPU, affinity, flags,
hashes and settings), `runs.jsonl` (per-trial summaries), compressed per-command
CSV traces and `report.json`. Review build flags before publishing a manifest.

## Reproduce the calibration

On Linux, install the [test dependencies](../docs/build.md#linux-test-profiles).
Pick two allowed CPUs on different cores with `lscpu -e=CPU,CORE`. For the
recorded machine those CPUs were 2 and 4. Use separate build trees and
leave the machine idle during measurement.

```sh
BUILD_ROOT="$PWD/build/base" CACHE_LEVEL=OFF bash scripts/test-linux.sh gcc-release
BUILD_ROOT="$PWD/build/level" CACHE_LEVEL=ON bash scripts/test-linux.sh gcc-release
python3 -B bench/calibrate.py build/base/gcc-release build/level/gcc-release 2,4 build/calibration
python3 -B bench/calibrate.py build/base/gcc-release build/level/gcc-release 2,4 build/extended --extended
```

### Controlled experiments

The [short-run evidence](results/load-090.json) records a Xeon D-1548,
Linux 6.8.0-149-generic, GCC 13.3 Release and the build flags. Each comparison
used six A/A pairs and six held-out pairs, 5,000 synthetic retry commands,
a target of 200,000 commands/s and a 256-command window. The following
changes are medians of paired throughput changes.

| Candidate | Change | Pairs crossing the throughput threshold | Report |
| --- | ---: | ---: | --- |
| Same executable | 0.00% | 0/6 | No alarm |
| Minimum spacing of 12 µs per send | −58.99% | 6/6 | Sender |
| 12 µs added to service | −60.48% | 6/6 | Engine |

The same-build run was capped by its offered rate. One quiet holdout cannot
establish a general false-positive rate. These injected slowdowns are controls.

- With a 50,000/s base, an 8× burst and 6 µs added to service, pending
  commands went from 0 to 1,066 to 0. All 5,000 completed, but 1,936 exceeded
  the 1 ms deadline.
- With 12 µs added to service at 200,000/s and no drain time, only 1,987
  commands were acknowledged. The 3,013 remaining comprised 2,757 unsent,
  255 queued and one in service. End-to-end P99 covers just 1,987 observations.

### Historical change

[Commit 2f911ee](https://github.com/ceeeeb-hao/MarketReplay/commit/2f911ee)
added an optional level iterator to save a price lookup during cancellation.
We toggled that change on the v0.9.0 codebase, keeping the driver identical.
The [original experiment](README.md) timed the engine alone. This test also
includes the admission window and acknowledgements. Both workloads use
a target of five million commands/s to expose saturation.

The 8,192-command runs had noisy A/A controls. In particular, one sparse
control pair differed by 150.64%. We retained those results and added
[longer runs](results/load-090-extended.json) with eight times as many
commands and ten pairs per group. The reported threshold includes local
variation in that specific group.

| Log | Commands | Median throughput change | Loss threshold | Losses above threshold |
| --- | ---: | ---: | ---: | ---: |
| Same-price cancels | 8,192 | −3.85% | 10.00% | 2/6 |
| Sparse levels | 8,192 | +6.55% | 150.64% | 0/6 |
| Same-price cancels | 65,536 | −10.84% | 23.78% | 1/10 |
| Sparse levels | 65,536 | +4.74% | 32.78% | 0/10 |

The direction agrees with the earlier microbenchmark on both inputs, but
the local variation is too large to establish a repeatable regression or
improvement. None of these four comparisons raised an alarm. Keep the
existing default and retest on an isolated host before drawing a capacity
conclusion. In particular, a loss threshold above 100% cannot detect a
throughput drop in a completed run.

Each evidence file lists per-run values in execution order. The first 2N
rows are calibration pairs, followed by alternating AB/BA pairs. The files
omit the large command traces. Reproduce them with the commands above.

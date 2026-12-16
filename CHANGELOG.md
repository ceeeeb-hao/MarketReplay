# Changelog

## 0.9.0 — 2026-12-16

- Run [scheduled load tests](bench/load.md) on Linux. Fixed, stepped and
  burst arrivals expose sender lag, queueing and post-burst recovery.
- Save per-command timing traces and report rejections, late acknowledgements,
  unfinished work and separate command and trade rates.
- Compare paired runs against local variation. Calibrate with deliberate
  delays or repeat the price-level cache experiment. CI checks accounting
  and reproducibility without enforcing machine-specific latency limits.
- The new tool measures a local indexed engine with volatile acknowledgements.
  Existing commands, log formats and adapter protocol remain unchanged.

## 0.8.0 — 2026-12-16

- Connect a trusted Linux process to compare, replay or feed over a versioned
  stdin/stdout protocol. Includes an indexed example, capability negotiation,
  bounded batches, deadlines and one verified prefix rebuild on disconnect.
- Publish sequenced price-level snapshots and deltas. Simulate a dropped update
  and resume from a verified snapshot, including at the end of a log.
- Reorganize the [project overview](README.md) and split out the [build guide](docs/build.md),
  [session rules](docs/session.md) and [adapter contract](docs/adapter.md).
- The transport is local and volatile. TCP and durable external delivery remain
  out of scope. Command format 1 and matching rules 0.2.0 remain unchanged.

## 0.7.0 — 2026-12-16

- Added Linux crash matrices with isolated runs, repeat counts, seeded ordering, deadlines and failure frequencies.
- Added bounded shrinking of comparison failures and Linux recovery mismatches. Exported cases include original sequence numbers, replay instructions and the verified result.
- Added a 1,004-command FIFO example and test-only recovery faults. Existing log and matching formats are unchanged.
- Minimality is local to valid single-command deletions. Budget-limited or timed-out searches report only the best witness found.

## 0.6.0 — 2026-12-16

- Added Linux `verify-recovery` and read-only `inspect-recovery` commands, with eight controlled writer exit points.
- Added checksummed WAL frames, two snapshot slots and recovery of FIFO queues, closed IDs and original command results.
- Added regression tests for interrupted writes, failed sync, corruption, snapshot fallback, transport retries and duplicate trades.
- Existing JSONL logs, rules and comparison commands remain compatible. The private disk format is experimental. Linux CLI tests now require Python 3.8+ and a GNU-compatible linker. Other platforms retain the existing CLI.

## 0.5.0 — 2026-12-16

- Added an indexed-engine benchmark, four deterministic workloads and paired Linux measurements against the v0.4.1 engine.
- Added an optional price-level iterator cache for cancellations. Set `MARKETREPLAY_CACHE_LEVEL=ON` at configure time to test it. The existing index remains the default.
- Added coverage for index growth, partial fills and price-level recreation. CI checks both index layouts and runs a benchmark smoke test without performance thresholds.
- Existing logs, matching rules and comparison exit codes remain compatible. The benchmark loads the entire input into memory.

## 0.4.1 — 2026-12-16

- Added reproducible Linux GCC and Clang builds, including ASan and UBSan, to CI and a local test script.
- Added the MIT license, contribution guidelines, formatting settings, issue forms and an architecture diagram.
- Matching rules, command logs, comparison modes and exit codes are unchanged. No migration is required.

## 0.4.0 — 2026-12-16

- Added an independent indexed engine with price ladders, FIFO lists, live order lookup and cached level totals.
- Added `compare` with full, trades and aggregate modes, a JSON report for the first observed difference and separate exit codes for CI.
- Added a test-only teaching CLI for queue, execution price and stale index faults, plus adapter and differential tests.
- Kept format 1, matching rules 0.2.0 and existing replay and generate commands. No log migration is needed.
- The C++ adapter is experimental. Comparison is single-instrument and in memory. Aggregate mode stops if a price level exceeds signed 64-bit lots.

## 0.3.0 — 2026-12-16

- Added JSONL replay from an empty session, optional pacing and deterministic receipts and final queues.
- Added seeded FIFO, sweep, cancellation and retry workloads with input fingerprints.
- Added two example logs, expected outputs and five CLI tests covering independent runs and malformed inputs.
- Kept the 0.2.0 matching rules and core library API. Only the CLI requires nlohmann/json.

## 0.2.0 — 2026-12-15

- Added single-instrument sessions with ordered inputs, order status and idempotent command receipts.
- Added full cancellation of resting quantities and distinct rejection reasons for closed and unknown orders.
- Added checked trade notionals and side totals, a cancellation demo and six session tests.
- Retained the 0.1.0 book API. Session state is volatile and lasts for one process only.

## 0.1.0 — 2026-12-15

- Added a single-instrument reference book for limit orders, partial fills and price-time snapshots.
- Added a four-order FIFO demonstration and five CTest cases.
- Order IDs must be unique. Cancellation and idempotent retries are planned for 0.2.0.

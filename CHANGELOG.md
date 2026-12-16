# Changelog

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

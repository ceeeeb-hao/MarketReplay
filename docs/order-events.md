# Did the cancellation overtake the fill?

`marketreplay race replay` checks **one supplied callback order for one IOC order**.
A trade detail and the terminal cumulative describe the same fill. Only details
credit the consumer. This command runs offline and never submits an order.
Its inputs are separate from matching log format 1 and adapter protocol 1.

Use the [offline review](race-report.md) to compare B and C interactively,
inspect missing measurements and replay both orders at a tie.

## Run the hand calculation

From the repository root with a CLI build in `build`, try both commands.
The first intentionally exits 1. The second exits 0.

```sh
build/marketreplay race replay --case tests/race/fixtures/C
build/marketreplay race replay --case tests/race/fixtures/C --consumer guarded/1
```

One IOC requests 10 lots, fills 4 and cancels 6. The client targets 10 with no
other active orders. The detail leaves at 0 ms. The adapter receives the
terminal declaration of 4 at 4 ms. All times below are synthetic.

| Case | Detail received / ready / running / credited (ms) | Eager intent at 4 ms | Guarded notification → intent |
| --- | --- | --- | --- |
| [A](../tests/race/fixtures/A) | 1 / 1 / 1 / 2 | 6 | 4 ms → 6 |
| [B](../tests/race/fixtures/B) | 6 / 6 / 6 / 7 | 10 | 7 ms → 6 |
| [C](../tests/race/fixtures/C) | 1 / 1 / 6 / 7 | 10 | 7 ms → 6 |

For B and C look at `first_violation`. Event T at 4 ms publishes a normal
terminal with 0 credited against 4 declared (Q3). The next action intends 10
when only 6 remain (Q4). Crediting 4 later leaves the same final fill balance
as A. The earlier **excess intent of 4** remains visible. There is no evidence
of execution of that intent.

Only lifecycle observations distinguish B (`late_arrival`) and C
(`ready_queue`). In C the work waited 5 ms after becoming ready. The guarded
policy pays 3 ms of extra wait in both. Reduce C's queue to 2 ms by setting
`start_ts` to `"3"` and `end_ts` to `"4"`, mark mode `counterfactual` and
schedule both events at 4. F then T avoids the failure, T then F still fails.
B already has zero queue time. Try [Race Explorer](race-explorer.md) to
enumerate the two choices and replay either path. The supplied-order command
alone does no search.

## Directory contract · `order-events/1`

Use the [C manifest](../tests/race/fixtures/C/case.json),
[events](../tests/race/fixtures/C/events.jsonl) and
[schedule](../tests/race/fixtures/C/schedule.jsonl) as templates. UTF-8 JSON,
one object per JSONL line, no comments or blank rows. Use canonical **unsigned
64-bit decimal strings** for quantities, sequences and timestamps (`"0"` or a
nonzero leading digit followed by digits). Checked sums must fit. Identifiers
are nonempty strings. Omit unknown optional fields. Unknown keys, explicit
nulls, repeated keys, zero fills and fractional quantities are invalid.
There are no price calculations in this contract.

### 1. Manifest and independent facts

* `case.json` fixes `schema`, `run_id`, `origin` (include source revision),
  `mode`, `clock`, `unit`, `contract` (`ioc-details-before-terminal/1`),
  `consumer`, `initial`, `order_key` and a nonempty `checks` list of distinct
  required Q numbers. This contract is opt-in for venues where a normal
  terminal promises delivery of all declared fills.
* `order_key` contains `venue`, `account`, `session`, `order_id` and numeric
  `generation`. One case covers exactly one such instance. Reusing an order ID
  across sessions requires separate cases. Start with empty ledgers.
* `synthetic` and `counterfactual` use `virtual-ms` with a positive
  `initial.target`. `recorded` uses `frame`, `recorded/1` and `initial: {}`.
  The latter observes drains and has no strategy.
* `facts` is optional checker-only evidence. Optional members are positive
  `requested`, `canceled`, `active`, `cumulative` and `fills`. Providing `fills`
  asserts a **complete** array of unique `{trade_id, qty}` pairs. Use `[]`
  for known zero, omit the field for missing or partial history. Conflicting
  authoritative rows are invalid. Repeated deliveries belong in the event
  file. The engine never reads `expected.json`.

### 2. Deliveries, dependencies and choices

* Each `events.jsonl` row repeats `run_id` and `order_key` and has a unique
  `event_id`, `kind`, `source` and positive `source_seq` unique within that
  source. Optional `work_id` identifies the task. `trade` carries `trade_id`
  and positive `qty`, `terminal` may carry `cumulative`. A model-only `timeout`
  is an explicit timer callback. No timer is synthesized at end of file.
* Synthetic and counterfactual cases can include `kind: context` with
  a nonempty `role` and a valid, possibly different `order_key`. These
  callbacks carry no quantities. They participate in scheduling and
  dependencies without changing the target ledger. See [reduction](race-shrink.md).
  A counterfactual `logical-step` case uses consecutive positions from 1,
  with no physical timestamps or timeouts.
* Each optional `requires` edge is `{"event_id":"T","basis":"timer armed"}`
  naming a hard predecessor and why. Only sources listed in the manifest's
  optional `fifo_sources` must follow increasing sequence. Independent
  channels have no implicit edge. The supplied order must be a complete
  topological ordering. Missing, cyclic, reversed and repeated choices fail.
* `schedule.jsonl` gives exactly one `{event_id, at, tie}` per callback in
  execution order. `at` never decreases. `tie` starts at `"0"` per instant and
  increments by one. Provide F first for the default hand example at equal
  times. Events file order and venue time never break a tie.
* Optional model lifecycle points `send_ts ≤ recv_ts ≤ ready_ts ≤ start_ts ≤
  end_ts` share the virtual clock. Known points cannot exceed `at` and
  `end_ts`, if present, must equal `at`. Model actions publish synchronously
  at that choice (`publish_ts`). Each difference needs its own endpoints.
  Without receipt, readiness, start, end or terminal time the timing pattern
  stays `unknown`. Optional `venue_ns` is an independent exchange clock.
* Recorded inputs use consecutive source sequences and choices 1..N in
  dispatch order. `published` is the ordered drain after that input. Each
  output has increasing positive `seq`, optional `venue_ns` and either
  `kind: trade` with `trade_id, qty` or `kind: terminal` referring to the
  delivered terminal declaration. A drain `[]` means observed silence.
  Omission or a sequence gap makes the observed ledger incomplete. The
  reported known quantity then counts only observed unique fills. Frame
  distance in `wait` is in frames, never elapsed milliseconds.

### 3. Consumer and visible actions

The model receives only the initial target and each delivered message.
`--consumer` overrides the model on the same schedule. Recorded observations
cannot be overridden. All models deduplicate by trade ID within the order
instance and act on the first terminal only.

| Consumer | Action |
| --- | --- |
| `eager/1` | Publish the terminal immediately. Intend the positive remainder of target minus known fills. |
| `guarded/1` | Hold the terminal until credited details equal its known cumulative. An explicit timeout while waiting enters reconciliation and disables replacement, even after later fills. |
| `cautious/1` | Publish immediately but enter reconciliation instead of replacing when the declaration is absent or unaligned. Q3 can fail while Q4 passes. |

### 4. Evidence and results · `race-report/1`

`case` preserves the effective manifest. `timeline` retains each event and
choice, before/after visible state, ordered actions with their own before/after
states, and per-trade timing. Missing drains omit `actions`. `violations`
retains every finding in evaluation order, starting with static fact checks.
`first_violation` is null when none were observed. Action indexes start at 1.

| Check | Evidence |
| --- | --- |
| Q1 | Completed IOC has zero active remainder, unique fills equal cumulative and fills plus canceled equal requested. Check deliveries against available facts. Incomplete facts leave a gap. |
| Q2 | Conflicting retries, duplicate published fills, duplicate terminal notifications or repeated replacement intents violate idempotence. Identical repeated inputs alone are legal. |
| Q3 | At every normal terminal, compare published unique quantity with the input declaration. Missing cumulative, missing drain, pending status or timeout without normal publication leaves a gap. |
| Q4 | At each intent compare cumulative intended quantity with max(0, target − fact fills). Requires a strategy and complete fill facts. |

`checks` reports all four outcomes. `observation` aggregates the **required**
checks only. A violation wins over missing evidence, then `inconclusive` wins
over `no_violation_in_scope`. Inspect `gaps` for limitations. `execution` is
`completed` for a report. `coverage` is one specified order, `search: false`.
`stability` is `not_checked`. `unsupported` is reserved for capability
reporting. This invocation cannot establish stability or exhaustive coverage.

| Exit | Meaning |
| --- | --- |
| 0 | Required checks passed in this order |
| 1 | Required violation or insufficient evidence |
| 2 | Invalid arguments, protocol or schedule |
| 3 | Execution or file I/O failure |

Input and execution errors produce stderr instead of a business verdict.

## Replay the [#5429 witness](nautilus-5429.md)

Use a new output directory. The optional Python 3.8+ converter reads the
[recorded native drains](../tests/history/nautilus5429/recorded.json) without
running Rust. It preserves input order, venue timestamps and publication
sequences. 0.0400 becomes 400 units of 0.0001.

```sh
python3 tests/race/nautilus5429.py build/frames
build/marketreplay race replay --case build/frames/parent/terminal_first
build/marketreplay race replay --case build/frames/fixed/terminal_first
ctest --test-dir build -R race.replay --output-on-failure
```

The parent violates Q3 at frame 1. The fix emits an empty drain there and
publishes trade then terminal on frame 2. Both revisions pass Q3 for
`fill_first` and `zero_fill`. Only Q3 is required. No recorded strategy
actions exist, so Q4 stays inconclusive for all six runs.

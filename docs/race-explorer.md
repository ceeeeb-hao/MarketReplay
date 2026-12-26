# Race Explorer

**Can the same four-lot execution lead to two different replacement decisions?**
Explore a bounded set of callback orders for one IOC and replay a specific
witness. The [order-event contract](order-events.md) defines the evidence,
consumer models, and Q1–Q4. The tool runs offline.

## A two-path experiment

Use a new output directory. In the [tie fixture](../tests/race/fixtures/tie),
the fill detail F starts at 3 ms and credits at 4 ms. The terminal frame T
declares four filled lots at 4 ms. Both callbacks can finish first.

```sh
mr=build/marketreplay
case_dir=tests/race/fixtures/tie
"$mr" race explore --case "$case_dir" --dir build/tie
"$mr" race replay --case "$case_dir" --trace build/tie/violation.json
"$mr" race replay --case "$case_dir" --trace build/tie/normal.json
"$mr" race explore --case "$case_dir" --consumer guarded/1 --dir build/guard
```

Expected exit codes are **1, 1, 0, 0**. The eager consumer acts on the first
terminal. The guard holds it until credited fills equal the declaration.

| Consumer | Order at 4 ms | Known at notification | Intended | Result |
| --- | --- | ---: | ---: | --- |
| eager/1 | F → T | 4 | 6 | normal |
| eager/1 | T → F | 0 | 10 | Q3 and Q4 violations |
| guarded/1 | either | 4 | 6 | both normal |

Look at `first_business_difference` and `representatives.violation`. At
step 1 the normal path publishes a fill. The other publishes a terminal
and intends four excess lots. Its failure prefix is just `["T"]`. Both
paths end with four known lots. This is an intent, with no evidence of an
executed replacement. A prefix is the beginning of the witnessed order,
not a minimized reproducer.

## Choose the question

**Fixed time (default).** Preserve each callback's `at` and the source
lifecycle. The scheduler explores every eligible choice at the earliest
instant, breaking ties by event ID for stable traversal. The baseline `tie`
column records one choice, not a causal edge. Different instants cannot
swap. Each input row is an atomic callback. The loader validates observed
send, receive, ready, start and end points in order within that work item.
The explorer contracts them into one node. It does not infer extra
serialization from a work ID, file position, venue timestamp or Q3.

**Partial order.** Declare exchangeable IDs explicitly. This query allows
an alternative delivery order even for the normally safe A scenario.

```sh
"$mr" race explore --case tests/race/fixtures/A --mode partial --exchange F,T --dir build/orders
"$mr" race replay --case tests/race/fixtures/A --trace build/orders/violation.json
```

Every unlisted callback is a barrier. Within each contiguous exchangeable
window only hard `requires` predecessors and declared `fifo_sources`
constrain choices. The CLI accepts comma-separated IDs without embedded
commas. Both modes keep all business identities and retry deliveries.
The input schedule must already be legal. Cycles, missing hard predecessors
and FIFO inversions fail before search. To require F before T, add
`"requires":[{"event_id":"F","basis":"explicit test fence"}]` to T
in a copy of the tie fixture. Only one path remains.

Partial results use `logical-step` starting at 1. They omit local lifecycle
timestamps, wait durations, publish times and latency diagnostics. Inspect
the original clock in `baseline.json`. Run separate fixed cases for different
delay assumptions. All explored paths are counterfactual. Recorded native
drains are replay-only, since they cannot predict outputs after a reorder.
Use a separately identified synthetic consumer and inputs to test a hypothesis.

## What if the timeout ties with a fill?

```sh
"$mr" race explore --case tests/race/fixtures/C --consumer guarded/1 --timer-ms 3 --dir build/deadline
"$mr" race replay --case tests/race/fixtures/C --trace build/deadline/inconclusive.json
```

When a consumer first waits for missing details, the optional timer arms
relative to that delivery. Repeated terminals do not extend it. In C the
guard starts waiting at 4 ms. At 7 ms F can credit first, cancel the timer
and permit six lots. Or `@timeout` fires first, the consumer reconciles and
never submits an intent, even after F. Q3 then lacks a normal terminal to
check. Both commands above exit 1. The search is complete despite one
inconclusive observation.

A zero delay competes immediately after arming. The timer reserves both
event ID and source `@timeout`. Overflow is invalid. Without `--timer-ms`
there is no generated timer. Explicit timeout rows are ordinary fixed
inputs, so specify their hard predecessors in the case. They cannot be
combined with a generated timer or partial mode.

## Evidence and budgets

The CLI prints `race-exploration/1`. Optional `--dir NEW_DIR` writes the
following data. Use `exploration.json` as the completion marker.

| File | Contents |
| --- | --- |
| `baseline.json` | Original supplied order and consumer, without search overrides |
| `paths.jsonl` | One `race-trace/1` object per complete schedule in depth-first order |
| `normal.json`, `violation.json`, `inconclusive.json` | First trace for each outcome found |
| `exploration.json` | Summary, input constraints, experiment, limits, counts, first cut and representative differences |

Each trace contains the experiment, the sorted enabled set before each
choice, event ID, instant, tie index, timer changes, failure prefix and
fingerprints of the experiment inputs and replay report. Extract any
complete line into a file for `race replay --case DIR --trace FILE`.
Keep the original case. Trace replay rebuilds eligibility before each
choice and checks the final report. Changed inputs, mismatched policies,
incomplete paths and inconsistent choices are errors. A policy change
requires a new exploration. Fingerprints detect drift and do not establish
authorship. A verified replay checks one path only.

| Option | Default | Maximum | What is bounded |
| --- | ---: | ---: | --- |
| `--max-events` | 8 | 16 | Input rows. Larger cases are cut at the root |
| `--max-depth` | 17 | 17 | Deliveries per path, including a fired timer |
| `--max-schedules` | 10000 | 100000 | Completed paths |
| `--timeout-ms` | 60000 | 3600000 | Wall time checked at DFS prefix boundaries |

Use canonical unsigned decimal arguments. Zero cuts the corresponding
nonempty search immediately. Wall time excludes loading, baseline replay
and final reporting. Exact path order is deterministic unless interrupted
by wall time. A limit reached exactly at the last leaf leaves complete
coverage. `truncated_prefixes` counts skipped subtree roots, not the unknown
number of schedules below them. No state merging, symmetry elimination
or partial-order reduction is enabled.

Exit 0 requires complete coverage and all required checks passing.
Exit 1 indicates an observed violation, insufficient evidence or truncated
coverage. A witnessed violation survives truncation. Exit 2 means invalid
arguments, data or trace. Exit 3 means execution or I/O failure.
This is a bounded model of callback delivery for a single order. It cannot
prove thread safety, estimate probabilities or diagnose live scheduling.

Run `ctest --test-dir build -R race --output-on-failure` to check the replay
and explorer. The [independent test](../tests/race/explore.py) filters
permutations and compares both complete orders and enabled sets at each
prefix, including barriers, hard edges and FIFO.

To turn a saved violation into a portable regression case, see
[Reduce a failing callback schedule](race-shrink.md).

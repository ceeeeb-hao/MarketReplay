# Hand-checked matching cases

See the [FIFO report example](fifo.report.md) and its [JSON counterpart](fifo.report.json)
for how to distinguish a queue change from its first effect on a fill.

These six synthetic sessions exercise [price-time priority](../../docs/session.md)
with integer ticks and lots. Each starts with an empty book. All commands are
accepted, with no retries. Equal timestamps are intentional. Sequence order
breaks ties, even when the earlier order has the larger ID.

[expected.json](expected.json) contains hand-calculated answers for every
command, keyed by the input path from the repository root. Each row lists
the sequence, new fills in execution order, newly cancelled lots and both
remaining queues, best price first and FIFO within a level. Values use the
same decimal strings as [format 1](../../docs/jsonl.md). Keep these answers
independent of engine output.

For a trades-only adapter compare only the ordered `trades` arrays, including
empty ones. The follow-up order in the cancellation case makes the effect
visible even when the adapter does not expose the book.

## What each case distinguishes

Fills below use **maker → taker**, followed by **lots @ ticks**. Queue entries
use **order ID × remaining lots**. All prices are 100 unless marked otherwise.

| Input | New fills by sequence | Final queue | Key observation |
| --- | --- | --- | --- |
| [Partial fill](../../examples/fifo.jsonl) | 3: 40 → 20, 4 @ 100 · 4: 40 → 10, 6 @ 100 | asks 30 × 8 | The first 4 lots leave 6 at the front. |
| [Exhaust the head](exhaust-head.jsonl) | 3: 40 → 20, 4 @ 100 · 4: 30 → 10, 1 @ 100 | asks 30 × 7 | Exactly filling 40 promotes 30 immediately. |
| [Price priority](price-priority.jsonl) | 3: 30 → 20, 1 @ 100 | asks 30 × 1 @ 100, 40 × 3 @ 101 | The later, cheaper ask wins. The buyer's limit is 101. |
| [Sweep](sweep.jsonl) | 3: 40 → 20, 2 @ 100 then 30 → 20, 2 @ 101 | asks 30 × 1 @ 101 | One taker receives two ordered fills at the resting prices. |
| [Cancel the remainder](cancel-remainder.jsonl) | 3: 40 → 20, 4 @ 100 · 5: 30 → 10, 1 @ 100 | asks 30 × 7 | Command 4 cancels exactly 6 lots on 40 and emits no fill. |
| [Mirror](mirror.jsonl) | 3: 40 → 20, 4 @ 100 · 4: 40 → 10, 6 @ 100 | bids 30 × 8 | The same order keeps priority when the makers are buyers. |

## Where the FIFO error becomes visible

[fifo-prefix.jsonl](fifo-prefix.jsonl) contains the original header and
commands 1–3 verbatim. Run it in a fresh session. It deliberately shares
the original session label, so identify the two runs by input path.

The [teaching peer](../../examples/acceptance/fifo_bug.py) moves a partially
filled maker behind its peers. The [historical comparison](../history/fifo.diff.json)
records the first queue mismatch. The two continuations below are alternatives
from the same prefix, never consecutive steps.

| Source | Expected FIFO queue or fill | Teaching fault | What an observer can tell |
| --- | --- | --- | --- |
| Original 1–2 | 40 × 10, 30 × 8 | Same | The books agree. |
| Original 3 | 40 × 6, 30 × 8 | 30 × 8, 40 × 6 | Only the ordered queue shows the error. Both report 40 → 20, 4 @ 100 and 14 lots left. |
| Original 4, buy 6 | 40 → 10, 6 @ 100 | 30 → 10, 6 @ 100 | Trades reveal the wrong maker. Both books still show 8 lots in aggregate. |
| Hypothetical 4, buy 1 | 40 → 50, 1 @ 100 | 30 → 50, 1 @ 100 | Predicted from the two queues. Both would show 13 lots. |

The one-lot probe is a prediction for a separate experiment with a fresh
order ID (50) and command ID (105). It is absent from both recorded inputs
and their expected rows. The prefix alone provides no evidence of a wrong
fill to a trades-only observer.

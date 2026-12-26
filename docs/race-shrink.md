# Reduce a failing callback schedule

A terminal callback arrives before the fill detail. The consumer intends
to replace 10 lots when only 6 remain. Which callbacks do we need to show
the same four-lot error again?

From the repository root, pick a **new** output directory. Run each line
separately. A preserved violation intentionally exits 1.

```sh
build/marketreplay race shrink --case tests/race/fixtures/noisy --dir small
build/marketreplay race verify --dir small
build/marketreplay race replay --case small
build/marketreplay race replay --case small --consumer guarded/1
```

Expected exits are 1, 0, 1 and 0. The [fixture](../tests/race/fixtures/noisy)
shrinks from nine callbacks to two. T publishes 0 against a declaration of
4 (Q3) and triggers the excessive intent (Q4). F credits 4 later in the
same virtual millisecond. Its tie index matters. The guarded consumer waits
for F and intends 6. Both end with 4 credited. These are simulated decisions.

For a specific [Race Explorer](race-explorer.md) path, supply the **original**
case and add `--trace path/to/violation.json`. MarketReplay rechecks the
recorded choices before reducing. A partial-order path uses logical steps.
Only fixed callback lists are portable here. An explorer-generated timer
depends on consumer policy and returns `not_reducible`. Use explicit timeout
callbacks for a fixed experiment. Recorded drains cannot be reduced directly.

## Acceptance rule

1. Replay from a fresh consumer three times, with ten additional runs for
   a violation. Compare complete reports. Keep the order instance, facts,
   consumer version, initial state, contract, checks, triggering terminal ID,
   violation details (including direction and amounts) and settled state.
   This rule covers an early terminal with consistent fills. A Q3-only
   witness cannot replace a Q3 + Q4 witness.
2. Require a settled, gap-free `guarded/1` control. Preserve the first
   delivery of each distinct fill when trimming the suffix. Try background
   orders, work groups, chunks and individual callbacks. Reparse every edit
   against the [input rules](order-events.md), including FIFO, timestamps and
   all declared prerequisites. Encode required creation, mapping, provenance
   and wait edges explicitly in `requires`. A role label alone adds no edge.
3. Try adjacent swaps at equal times to lower source switches. Try discrete
   reductions in trade queueing and transit time without crossing the prior
   callback or changing service duration. These experiments cannot estimate
   a real latency threshold. Repeat both checks before accepting a matching
   edit. Restart single deletion after every successful change.
4. Reconfirm the final pair. `one_minimal` means no **single** remaining
   callback can be deleted under these rules. Multiple deletions or other
   schedules might still yield a smaller witness.

`--max-attempts` defaults to 1000 and `--timeout-ms` to 30000. These limit
candidate search between attempts. Initial and final confirmation can take
additional time. On exhaustion, `reduced` keeps the last confirmed case,
possibly unchanged, and `stop` records the limit. No minimality claim applies.
A missing witness or failed control returns `not_reducible`. Diverging
repeats stop reduction and preserve the disagreement in `unstable.json`.
Both outcomes exit 1 without publishing a completed bundle. Invalid inputs
exit 2 and execution errors exit 3.

## Transfer the entire directory

To include a bilingual [offline review](race-report.md), run
`marketreplay race report --case small --dir small/review`. Only the
original bundle files are covered by the manifest. The review is a
separate derived view of the reduced schedule.

| Files | What to inspect |
| --- | --- |
| `case.json`, `events.jsonl`, `schedule.jsonl` | Standalone input and consumer configuration |
| `expected.json`, `failure.json`, `control.json` | Frozen signature and both full replay reports |
| `mapping.json` | Original IDs, one-based positions, times and ties. Deleted rows map to null |
| `reduction.json` | Source fingerprint, optional trace provenance, limits, edits and rejection reasons |
| `manifest.json`, `README.txt` | Format, rules, tool version, SHA-256 digests and manual replay instructions |

`race verify` checks fixed filenames, digests, versions and retained
positions. It reruns both consumers, compares their reports and repeats
the single-deletion test if claimed. Success means the stored failure was
reproduced. It never runs package scripts. Digests detect changes relative
to the manifest. They cannot authenticate the author or prove the history
of discarded events. Review identifiers before sharing a bundle.

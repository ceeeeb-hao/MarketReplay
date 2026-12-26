# Review an order offline

Why would a client try to replace ten lots when only six remain? Open the same
two decisions with and without the timestamps leading up to them.

```sh
build/marketreplay race report --case tests/race/fixtures/B --compare tests/race/fixtures/C --dir review
```

Open `review/report.html` directly. It contains both languages, the evidence
and every available experiment. No server, CDN, installation or network is
needed to read it. Switch languages in the header. Use Tab and Enter for
events, Space for checkboxes and the arrow keys for the queue slider.
The print button uses the browser's print dialog.

## A two-minute investigation

1. Check **Callbacks only**. In B and C the terminal arrives at 4 ms and
   the fill is credited at 7 ms. Both clients intend four lots too many.
   The callback sequence cannot distinguish the two waits.
2. Restore timestamps. In B, six milliseconds pass from send to receipt.
   The fill starts immediately. In C, receipt takes one millisecond, then
   five pass in the ready queue. Transit alone cannot isolate network time.
3. Select **Q3** and **Q4**. A single terminal callback first publishes a
   quantity the details do not yet support, then prompts an excessive
   replacement intent. The guarded consumer waits three milliseconds and
   intends six. Neither intent is sent to a market.
4. In C, select **Try a tie**. At two milliseconds of queueing, both
   callbacks finish at 4 ms. Select **Fill first**, then **Terminal first**.
   Excess intent changes from zero to four. In B it is already four with
   zero queueing. Shortening a queue cannot guarantee a safe decision.

## Inputs and reproducibility

Supply one [order-events/1 directory](order-events.md) and optionally a
second independent case. A [reproduction bundle](race-shrink.md) containing
`manifest.json` is verified before display. A reduced schedule can have
different timings from the original. Use the original case to examine waits.
The file line is one-based in the input `events.jsonl`. Original position is
the corresponding position in the supplied schedule or the bundle's original
mapping. Times belong to the displayed schedule.

The export command exits 0 when it writes a report, including one describing
a violation. Use `race replay` for a CI verdict. Use a new output directory.
The exporter rejects invalid inputs with 2. File I/O failures exit 3.

* `report.json` contains the `race-review/1` projection. Each case records
  its scope, unit, clock, total callbacks, baseline and experiments. The
  primary observation covers only requested checks. Individual check
  diagnostics may also describe missing evidence outside that scope.
* `report.md` provides bilingual findings, event references and a table of
  experiments without JavaScript. The HTML includes this text as a fallback.
* `report.html` reads the same projection. The fragment in **Rebuild locally**
  selects the case, experiment, language and evidence display after rebuilding
  from the same inputs and tool version. Original inputs are never edited.

C++ computes all outcomes. The queue control requires a synthetic two-callback
fill and terminal pair with ready, start and end points and an initial delay
of 0–10 ms. Each integer delay in this range preserves service duration and
the other input timestamps. Every candidate goes through the regular parser.
Hard edges and FIFO can exclude orders. Ties prefer fill first when legal.
The control compares the same schedule under `guarded/1`. Observed drains,
reduced bundles and logical schedules are read-only. A frame or step number
has no duration. Missing evidence stays unknown.

The chart focuses on the selected fill or the first visible one and the
first terminal. For more than 40 callbacks, the tool checks the complete
schedule and shows a window around initial violations plus boundary events.
Omitted position ranges are explicit. Missing work IDs indicate a correlation
gap. This format has no independent executor log to match against.

## Sharing

The exporter omits raw order keys, account and run metadata, paths, source
names and free text. It aliases work and trade IDs and keeps only restricted
fixture-style event IDs. Unrecognized quantity units display as `unit`.
Inspect the projection before sharing. Quantities, timing, sequence numbers
and short identifiers can still identify a case. Share the standalone HTML
when the recipient does not need the source. A report does not authenticate
its inputs or replace the original evidence.

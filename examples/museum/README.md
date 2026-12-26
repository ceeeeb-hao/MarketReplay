# Trading Bug Museum

[中文导览](README.zh-CN.md) · [Catalog](catalog.json) · [Contribute a case](TEMPLATE.md)

What was the first wrong value? Did it affect a trade? Inspect an observation
before reaching for a compiler. Every case has a control and a limit on what
the evidence supports.

| Case | Question | Evidence | Default check |
| --- | --- | --- | --- |
| [H001 · Liquibook #32](../../docs/liquibook-32.md) | Why does a sell with six lots open report ten? | [16 callback rows](liquibook32.txt) | Check both revisions and eight action subsets each |
| [H002 · NautilusTrader #5429](../../docs/nautilus-5429.md) | Can a cancellation reach a consumer before its fill? | [Two dispatcher traces](../../tests/history/nautilus5429/recorded.json) | Check pinned revisions, exact trace digests, publication order and controls |
| [S001 · Queue priority](../next-lot/README.md) | Who receives the next lot? | [Teaching probe](../next-lot/summary.json) | Check the saved failure and run the indexed control |
| [S002 · Callback order](../../docs/race-report.md) | Would an empty queue prevent an excessive intent? | [B](../../tests/race/fixtures/B/) and [C](../../tests/race/fixtures/C/) | Run both consumers and produce an interactive report |

**H** identifies historical behavior reproduced with a MarketReplay witness
against two pinned upstream revisions. Inputs were constructed for testing.
**S** identifies a synthetic experiment. Neither category contains private
exchange traffic. A local archive check cannot prove how a recording was made.

## Browse without a checkout

Once built, `marketreplay` carries the catalog, inputs and recorded evidence.
Use it from any working directory. Neither browsing nor the default checks
need Python, Git, a network or a third-party engine. The commands below
assume the binary is on PATH. Add `--json` to either read-only command.

```sh
marketreplay museum list
marketreplay museum show H002
marketreplay museum verify H001 --dir out/replace
marketreplay museum verify H002 --dir out/dispatch
marketreplay museum verify S001 --dir out/priority
marketreplay museum verify S002 --dir out/waits
```

Use a fresh directory for each verification. Open `summary.md` for the
checks actually performed, `case.json` for expectations and provenance,
and `result.json` for machine-readable status. S002 also writes
`review/report.html`, `review/report.md` and separate `B/guarded.json` and
`C/guarded.json` controls. The HTML works offline.

### H002 · An empty drain is evidence

| Input | Parent publications | Fixed publications |
| --- | --- | --- |
| Cancellation declares 0.0400 filled | OrderCanceled | None |
| Trade detail for 0.0400 | OrderFilled | OrderFilled, then OrderCanceled |

Both revisions emit the same two event types. Sorting by venue time would
lose the first difference. Sending the fill first or reporting zero filled
keeps the control traces identical. No strategy was run. The excess intent
in S002 is a separate experiment.

### S001 · Choose the executable deliberately

`marketreplay` checks the saved fault and runs the live indexed control.
Only the test build contains the deliberate FIFO error. Repeat the original
one-lot [probe](../../docs/probe.md) on a copy with this command.

```sh
marketreplay_demo museum verify S001 --dir out/teaching
```

Open `indexed/summary.md` and `faulty-fifo/summary.md`. Both agree on maker
40 at command 3. The new one-lot buy selects 40 and 30 respectively.

## Native comparisons on Linux

Read the [Liquibook prerequisites](../../docs/liquibook-32.md) or
[dispatcher preparation](../../docs/nautilus-5429.md) first. Supply a trusted
local Git checkout with both commits. H002 needs the pinned Rust toolchain
and cached Cargo dependencies. Allow time and disk for two full test builds.

```sh
marketreplay museum verify H001 --native /trusted/liquibook --dir out/native-32
marketreplay museum verify H002 --native /trusted/nautilus_trader --dir out/native-5429
```

Only explicit `--native` runs the corresponding bundled witness. These
commands compile and run third-party code with the caller's privileges.
Use an isolated development machine. The runners use temporary exports
without modifying the checkout. They fetch no upstream revisions. Cargo
uses locked offline resolution. This is not a network sandbox. Keep native
logs local until reviewed for paths and usernames.

The CLI checks the direct parent, then compares the new outputs against
the archive. H002 requires all three runs on both revisions, including
the empty drain. Inspect `native.log` and the per-revision logs. A missing
checkout, unrecognized pair or unavailable tool reports `native: not_run`.
A failed witness or disagreement reports `native: failed`.

## Read a result

| Field | Meaning of `passed` |
| --- | --- |
| `archive` | The bundled evidence matched the pinned check |
| `native` | This invocation ran both upstream revisions and matched the witness |
| `replay` | Requested synthetic checks completed. Inspect `indexed` and `teaching` separately for S001 |

`not_run` means no result for that check. `not_applicable` is outside
the case. An exit of 0 covers the requested checks only. An explicitly
requested native comparison that cannot complete or disagrees exits 1.
Invalid arguments, mismatched catalogs and rejected evidence exit 2.
Unexpected execution or I/O errors exit 3. A directory left without
`result.json` is incomplete.

Use `--catalog examples/museum/catalog.json` with `verify` to audit an
on-disk catalog against this build. The default uses the embedded edition.
The file is read as data only. IDs, parent and fix revisions, metadata and
field sets must agree. Catalogs cannot select commands or load plugins.

## Attribution

- [Liquibook](https://github.com/enewhuis/liquibook/blob/871176a7f2b4ca8831b608268fc07300947cf0ca/license.txt), Object Computing, Inc.
- [NautilusTrader](https://github.com/nautechsystems/nautilus_trader/blob/9015d9eb9fc7b2f8b36bc3cb94c5a2fdd05bdb4f/LICENSE), NautilusTrader contributors, LGPL-3.0-only.

The museum packages MarketReplay inputs, observations and witness programs.
Obtain the upstream trees separately. No upstream engine sources, libraries
or native binaries are shipped in these cases.

# NautilusTrader #5429 · did the cancellation overtake the fill?

An IOC buy for **0.1000** partially fills **0.0400**. The venue cancels
the residual **0.0600**. The cancellation frame already says 0.0400
traded, but the matching trade frame arrives later. What has the Lighter
adapter actually published when its caller sees the cancellation?

This [upstream issue](https://github.com/nautechsystems/nautilus_trader/issues/5429)
concerns the execution adapter. The witness runs the real Rust dispatch
functions in two revisions with the same constructed, typed inputs. It
needs no exchange account, live feed or MarketReplay build.

To check the saved drains with the CLI, see [order-event replay](order-events.md#replay-the-5429-witness).
The recorded evidence covers publication order only. Replacement intents
are tested separately with synthetic inputs.

## Read the first difference

Each cell is a **fresh drain** of the adapter's execution channel after
one input. `[]` means the dispatcher returned without publishing an event.
Read across a row, then advance to the next input in that case.

| Case | Input | [Parent 6b84526](https://github.com/nautechsystems/nautilus_trader/commit/6b845263548f7383bb081c5b146f9ce09aeeedb7) | [Fix 9015d9e](https://github.com/nautechsystems/nautilus_trader/commit/9015d9eb9fc7b2f8b36bc3cb94c5a2fdd05bdb4f) |
| --- | --- | --- | --- |
| Terminal first | 1 · cancel, cumulative 0.0400 | **OrderCanceled** | **[]** |
| | 2 · trade 0.0400 | OrderFilled | OrderFilled → OrderCanceled |
| Fill first | 1 · trade 0.0400 | OrderFilled | OrderFilled |
| | 2 · cancel, cumulative 0.0400 | OrderCanceled | OrderCanceled |
| Zero fill | 1 · cancel, cumulative 0 | OrderCanceled | OrderCanceled |

Both versions eventually emit one fill and one cancellation in the first
case. Comparing only final totals misses the regression. Summing cumulative
and incremental quantities would count the same trade twice.

The [parent](https://github.com/nautechsystems/nautilus_trader/blob/6b845263548f7383bb081c5b146f9ce09aeeedb7/crates/adapters/lighter/src/execution.rs#L9533-L9568)
sends the cancellation and retires the active identity. The
[retired identity cache](https://github.com/nautechsystems/nautilus_trader/blob/6b845263548f7383bb081c5b146f9ce09aeeedb7/crates/adapters/lighter/src/websocket/dispatch.rs#L1605-L1627)
still permits a late **OrderFilled** in this fixture. The witness also
distinguishes the separate reconciliation channel (`FillReport`).
The [fixed dispatcher](https://github.com/nautechsystems/nautilus_trader/blob/9015d9eb9fc7b2f8b36bc3cb94c5a2fdd05bdb4f/crates/adapters/lighter/src/execution.rs#L9764-L9845)
holds the terminal while the declared cumulative fill exceeds the tracked
amount. In this run it releases the original cancellation after publishing
the fill. The two controls check that an already covered terminal and a
zero-fill terminal can still be sent immediately.

## Reproduce on Linux

Use Git, tar, Python 3.8+, a C/C++ build toolchain and Rust 1.99.1 via
rustup. Allow space for a Rust workspace build and use an executable
local filesystem for temporary files. The two revisions compile separately.
The default MarketReplay build and CI never fetch these dependencies.

### Prepare the source and dependencies with network access

From the MarketReplay root, use a new directory or point `repo` to a
trusted clone containing both commits. The shallow fetch below includes
the direct parent. Keep the same Cargo home for the offline run.

```sh
set -eu
repo="$PWD/build/nautilus-source"
fix=9015d9eb9fc7b2f8b36bc3cb94c5a2fdd05bdb4f
git init -q "$repo"
git -C "$repo" fetch --depth=2 https://github.com/nautechsystems/nautilus_trader.git "$fix"
git -C "$repo" checkout --detach "$fix"
rustup toolchain install 1.99.1 --profile minimal
export CARGO_PROFILE_TEST_DEBUG=0 CARGO_INCREMENTAL=0
cargo test --locked --manifest-path "$repo/Cargo.toml" -p nautilus-lighter --lib terminal_waits_for_all_distinct_fills
```

This warm-up exercises the upstream test group and populates the registry
cache for the selected package. The two pinned workspaces have the same
lockfile. The test runner checks the exact native IOC test separately.

### Run the comparison offline

```sh
case_dir=tests/history/nautilus5429
out=build/nautilus-5429
python3 "$case_dir/run.py" "$repo" "$out"
python3 "$case_dir/verify.py" "$out"
```

Use a new output directory for each run. The [runner](../tests/history/nautilus5429/run.py)
checks the direct parent, exports each commit via `git archive` and
allocates a fresh Cargo target directory per revision. Both crates have
the same package version. Sharing a target between exports risks running a
stale test binary. Test builds use the default features with `--locked`
and `--offline`. Cargo offline mode controls dependency resolution, not OS
network isolation.

Before adding the witness, both trees must pass an existing tracked-trade
test. The fix must also pass the native IOC test. Then the runner inserts
one `include!` inside the existing test module in each temporary copy and
checks that removing that line gives the original source bytes. Production
functions and the supplied clone are unchanged. A successful process with
zero selected tests is a failure.

### Audit the evidence

- [Witness](../tests/history/nautilus5429/witness.rs) · One fresh dispatcher
  per case. The upstream harness registers ETH-PERP with four quantity
  decimals, a tracked limit buy and prior acceptance. The test sets IOC,
  zero expiry and `CanceledNotEnoughLiquidity`. Trade and order share the
  same venue order ID. The trade belongs to the buyer as taker.
- [Expected channel types](../tests/history/nautilus5429/expected.json) ·
  Each inner list belongs to one input. The [verifier](../tests/history/nautilus5429/verify.py)
  checks every frame, local emission sequence, event type, trade ID,
  quantity and venue timestamp across three fresh witness processes per
  revision. It rejects missing or extra drains.
- [Recorded comparison](../tests/history/nautilus5429/recorded.json) ·
  One normalized trace per revision from the repeated experiment. Locally,
  `parent/` and `fixed/` contain the native logs, three `run-N.log` files
  with raw event debug output and three `run-N.json` traces. Event UUIDs
  vary. Keep the raw files to investigate a drift. `passed.json` is written
  only after both revisions match all expectations. The standalone verifier
  checks captured traces only and cannot establish their provenance.
- **Do not sort by venue time.** The synthetic trade timestamp precedes the
  terminal by 1 ms in both input orders. Sorting would hide the old bug.
  `seq` counts publication order within the case. Timing values are fixture
  data, not latency measurements. Read nanosecond integers without rounding.

### Check the archived sample without a toolchain

Run `python3 tests/history/nautilus5429/test_evidence.py` from the
MarketReplay root. This checks the archived observations against the
fixture, then deliberately changes publication order, channel, quantity,
timestamp and the empty drain. It also checks that a zero-test Cargo run
is rejected. These fast checks do not re-execute NautilusTrader.

## Limits

This isolates the path after decoding and before downstream consumers.
The frames are equivalent synthetic inputs, not original wire captures.
It does not place an order, run a strategy, show a duplicate replacement
or identify the production cause of delivery order. Other changes in the
[upstream fix](https://github.com/nautechsystems/nautilus_trader/issues/5429#issuecomment-6437557238),
including retry exhaustion, reconnect, expiry, shutdown and post-only
classification, are outside this witness.

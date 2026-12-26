# 14 lots left. Who gets the next fill?

Two sellers post at 100 ticks. **#40** arrives first with 10 lots, then **#30** with 8.
Both engines fill a four-lot buy from **#40**. Same price, same volume, same trade.
But the demo engine has quietly moved the first seller to the back of the queue.

| After the partial fill | Sell queue, front first | Next lot goes to |
| --- | --- | --- |
| Reference | **#40** × 6 → #30 × 8 | **#40** |
| Injected FIFO bug | **#30** × 8 → #40 × 6 | **#30** |

[Inspect the recorded run](../examples/next-lot/README.md) to see how one extra buy
on a **copy** of the log exposes the wrong seller.

With 1,000 unrelated commands mixed in, MarketReplay shrinks the queue failure
from **1,004 commands to 3**. Keep a fourth to reproduce the wrong fill.

<img src="assets/terminal.gif" width="960" alt="The faulty engine moves #30 ahead of #40 at command 603. Only commands 201, 402 and 603 are needed to reproduce the failure. The indexed engine passes." />

<details>
<summary>Reproduce the terminal demo · Bash, Python 3 and jq</summary>

After the [build instructions](../README.md#quick-start), run this from the repository root.
The animation shows selected fields from a Linux v1.0.0 run with timing edited
for readability. Both `faulty-fifo` comparisons deliberately exit **1**.

```bash
(
  set -eo pipefail
  root=$PWD
  export PATH="$root/build/release:$PATH"
  work=$(mktemp -d)
  cd "$work"
  echo "$work"
  python3 "$root/examples/noisy_fifo.py" > orders.jsonl
  marketreplay compare --input orders.jsonl | jq -M "{status, commands}"
  marketreplay_demo compare --candidate faulty-fifo \
    --input orders.jsonl | jq -M "{status, seq, difference}" || test "$?" -eq 1
  marketreplay_demo shrink --candidate faulty-fifo \
    --input orders.jsonl --dir repro |
    jq -M "{status, original_count, reduced_count}"
  jq -Mc ".original_seq" repro/manifest.json
  marketreplay_demo compare --candidate faulty-fifo \
    --input repro/input.jsonl | jq -M "{seq, difference}" || test "$?" -eq 1
  marketreplay compare --input repro/input.jsonl | jq -M "{status, commands}"
)
```

The printed directory contains [the reduced case](shrink.md) in
`repro/input.jsonl`. The manifest maps its three commands back to **201, 402
and 603**. The regular indexed engine matches the reference on both inputs.

</details>

## Probe and explain the difference

```sh
./build/release/marketreplay_demo probe --source synthetic --candidate faulty-fifo \
  --input tests/matching/fifo-prefix.jsonl --dir build/next-lot
```

Open `build/next-lot/summary.md` or [read the saved report](../examples/next-lot/README.md).
The probe exits **0** when the experiment completes. Here, `distinguished`
means the extra lot revealed a different seller.

### Where did the engines first disagree?

Use `explain` on the original four orders. The final buy is for **six** lots
in this log. Each mode starts with a fresh book.

```sh
./build/release/marketreplay_demo explain --candidate faulty-fifo \
  --input examples/fifo.jsonl --format markdown
```

| [Observation mode](verification-report.md) | First difference | Field |
| --- | --- | --- |
| Full queue | Command 3 | `asks[0].order_id` changed from 40 to 30 |
| Trades | Command 4 | `trades[0].maker` changed from 40 to 30 |
| Aggregate depth | None | Both books still show 8 lots at 100 |

Exit **1** is expected for this fault. Remove `--format markdown` to get JSON.

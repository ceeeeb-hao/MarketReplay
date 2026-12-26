# 还剩 14 手，下一手该和谁成交？

两笔卖单都挂在 100 这个价位。**#40** 先挂 10 手，**#30** 再挂 8 手。
一笔买单吃掉 **#40** 的 4 手。两套引擎的成交记录和剩余总量都相同，教学引擎却把先到的卖单移到了队尾。

| 部分成交后 | 卖单队列（从前到后） | 下一手成交方 |
| --- | --- | --- |
| 参考引擎 | **#40** × 6 → #30 × 8 | **#40** |
| 注入 FIFO 故障的教学引擎 | **#30** × 8 → #40 × 6 | **#30** |

[打开实测报告](../examples/next-lot/README.md)，看 MarketReplay 如何在**日志副本**中追加一手买单，验证队列变化是否影响成交。

即使混入 1,000 条无关指令，MarketReplay 也能把 **1,004 条指令缩减到 3 条**，复现队列错位。再保留第 4 条，就能复现成交方错误。

<img src="assets/terminal.gif" width="960" alt="第 603 条指令执行后，错误引擎让 #30 排到了 #40 前面。保留第 201、402、603 条指令即可复现。内置索引引擎通过比对。" />

<details>
<summary>复现终端演示 · 需要 Bash、Python 3 和 jq</summary>

按[快速开始](../README.zh-CN.md#快速开始)完成构建，再从仓库根目录运行以下命令。
动图取自 Linux 上的 v1.0.0 实际运行记录，用 jq 摘取关键字段，并调整了播放节奏。
两次使用 `faulty-fifo` 的比对都会按预期返回退出码 **1**。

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

终端打印的临时目录下，`repro/input.jsonl` 是[缩减后的输入](shrink.md)。
清单文件记录了三条指令的原序号 **201、402、603**。换回正常的索引引擎，长短两份日志都能通过比对。

</details>

## 追加一手并解释分歧

```sh
./build/release/marketreplay_demo probe --source synthetic --candidate faulty-fifo \
  --input tests/matching/fifo-prefix.jsonl --dir build/next-lot
```

打开 `build/next-lot/summary.md`，也可以直接看[已保存的报告](../examples/next-lot/README.md)。
`probe` 返回 **0** 表示实验完成。这里的 `distinguished` 表示追加的一手买单揭示了成交方差异。

### 两套引擎最早在哪里出现分歧？

用 `explain` 分析原始的四条指令。这份日志中最后一笔买单是 **6 手**。每种比对模式都从空订单簿开始。

```sh
./build/release/marketreplay_demo explain --candidate faulty-fifo \
  --input examples/fifo.jsonl --format markdown
```

| [比对模式](verification-report.md) | 首次分歧 | 核对结果 |
| --- | --- | --- |
| 完整队列 | 第 3 条 | `asks[0].order_id` 预期为 40，实际为 30 |
| 逐笔成交 | 第 4 条 | `trades[0].maker` 预期为 40，实际为 30 |
| 聚合深度 | 无 | 双方在价位 100 都剩下 8 手 |

教学故障会按预期返回 **1**。去掉 `--format markdown` 即可获得 JSON 报告。

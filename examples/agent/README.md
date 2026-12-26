# Check an offline order consumer · 外接订单消费者

**Can the same fill be published twice while the final total still looks right?**
The `noisy` fixture has one 4-lot trade and a retry. The deliberately faulty
[retry peer](retry.py) publishes the retry again. The distinct total stays at 4.
The checker uses each observation, including the duplicate at `D`.

**最终总量正确也可能重复计量。** 在 Linux 仓库根目录运行下面的示例。第一次预期退出 1。
从 `result.json` 的 `witness` 查看触发事件、重复成交键和调度，从 `observations.json` 查看逐步动作。
第二次用独立 Python 修正版检查缩减后的输入，预期退出 0。命令均在本机运行，无需模型、账号或行情服务。

## Reproduce and check a fix

After a Linux CLI build, review the three Python samples. Use trusted absolute
executable paths and new private output directories. Python 3.8+ suffices.

```sh
mr="$PWD/build/release/marketreplay"
samples="$PWD/examples/agent"
"$mr" race check --case tests/race/fixtures/noisy \
  --peer "$samples/retry.py" --dir build/bad
# Expected exit 1. Confirm status completed and Q2 duplicate_fill at D.
"$mr" race check --case build/bad/repro \
  --peer "$samples/consumer.py" --dir build/regression
# Expected exit 0. Require full coverage in the declared scope.
```

| Input | Peer | What to inspect |
| --- | --- | --- |
| `noisy` | `retry.py` | 9 rows reduce to `T → F → D`. `D` republishes trade `T1`. |
| `tie` | `early.py` | `F → T` passes. `T → F` violates Q3 then Q4. The intent is 10 with only 6 remaining. |
| `tie` | `consumer.py` | Both orders pass under this contract. |

For a relocated install use `bin/marketreplay`, `share/marketreplay/examples/agent`
and `share/marketreplay/examples/race/{noisy,tie}` under the install prefix.

## Read the evidence

`race check` validates an [order-events/1](../../docs/order-events.md) case, runs
the specified order first and explores legal equal-time permutations with
the existing FIFO and dependency constraints. It accepts synthetic or
counterfactual virtual-ms cases with all four checks, up to 16 events and
256 KiB per input file. One IOC order, serial atomic callbacks, explicit
timeouts only. No real thread scheduler, implicit timer, exchange access or
observation of hidden consumer state. The case's built-in consumer name is
a format placeholder. Only `--peer` selects the external process.

| Exit | Interpretation |
| --- | --- |
| 0 | `completed` and `no_violation_in_scope`. All paths in this bounded model completed. |
| 1 | Read `status` and `observation`. A violation, a search cut, insufficient evidence or unstable observations can all block the gate. |
| 2 | Invalid input or invocation. Correct the request before interpreting any result. |
| 3 | Timeout, protocol/process failure or I/O error. Discard partial artifacts. |

For completed checks `result.json` contains the tool version, normalized
input digests and exit codes per phase, limits, executable SHA-256, path
choices, coverage, gaps and any witness. Only the entry file is fingerprinted.
Pin imported modules and interpreter separately. Read `baseline` independently
of `paths`, which can be truncated. For incomplete observations check
`gaps`, `baseline.gaps` and `incomplete_path`. A failure takes precedence over
a cut. Unknown evidence never certifies a fix. Treat a failed finish or
unstable run as inconclusive even if earlier phases contain violations.

Stable paths are repeated 3 times, violations 13 times. The checker compares
ordered outputs across trials and phases for identical visible input.
Reduction preserves the settled failure signature and requires the built-in
guarded reference to settle safely. That control alone cannot verify a fix.
`one_minimal` means single-deletion minimal under this signature. `reduced`
means budget exhausted. `not_reducible` retains the full failing path.
Only completed violations produce `repro/`. Use **race check with an explicitly
approved peer** on that directory. Plain model replay would run a built-in
policy. Always retain the original case for wider regression coverage.

Default limits are `--max-schedules 16 --max-attempts 64 --step-ms 1500
--timeout-ms 30000`. Caps are 256 paths, 1000 edit attempts, 10 s per
request/response and 120 s per peer campaign. The deadline includes handshakes
and exit. A repeatable violation is evidence about these observed outputs only.

## Implement order-peer/1

The [Python example](consumer.py) has a stateless protocol loop around one
order per trial. Use an executable with an absolute interpreter shebang.
Read one JSON object per LF-terminated line from stdin, write one response
to stdout, then flush. No banners, duplicate keys or extra fields. Decimal
quantities and step numbers are strings. Maximum 16 KiB per frame including LF,
16 actions per observation. Each action drain is ordered and complete.

1. **hello** receives the following object. Validate the requested settings,
   reply with the same fields plus boolean `reset`. List only supported
   events, fields and output types. A missing capability blocks the check.
   `target` is the visible initial quantity. No order facts or future events
   are sent.

```json
{"op":"hello","protocol":"order-peer/1","mode":"fixed","step_ms":"1500","target":"10","events":["trade","terminal","context","timeout"],"fields":["kind","trade_id","qty","cumulative"],"outputs":["trade","terminal","intent","reconcile"]}
```

2. **reset** echo `{"op":"reset","target":"10"}` after discarding all prior
   state. With `reset:false` initialize from hello instead. A fresh process
   starts for every trial.
3. **deliver** accept only the current callback. For example, receive
   `{"op":"deliver","step":"1","event":{"kind":"trade","trade_id":"T1","qty":"4"}}`
   and reply `{"op":"deliver","step":"1"}`. A terminal carries an optional
   `cumulative`. An absent value is unknown. Context and timeout carry only
   `kind`. A context is a scheduling slot. Never credit it as a fill.
4. **observe** on `{"op":"observe","step":"1"}` respond with
   `{"op":"observe","step":"1","complete":true,"actions":[{"kind":"trade","trade_id":"T1","qty":"4"}]}`.
   A published trade must reference a delivered trade. Other action shapes
   are `{"kind":"terminal"}` after terminal delivery, `{"kind":"intent","qty":"6"}`
   and `{"kind":"reconcile"}`. Use `[]` for observed silence. If the drain
   cannot be observed, send `complete:false` with an array. Never infer silence.
5. **finish** echo `{"op":"finish"}`, exit successfully and emit nothing else.

## Agent and CI

The [task template](task.json) is data. The [Skill](marketreplay-check/SKILL.md)
and [runner](run.py) use exactly the CLI above. No model, account or MCP server
is required. The runner prints a compact brief with 1-based positions from
the original schedule. Inspect event IDs locally. Compare the two result
files below before drawing a conclusion.

```sh
python3 -B examples/agent/run.py --cli "$mr" --peer "$samples/retry.py" \
  --case tests/race/fixtures/noisy --dir build/agent
# Expected exit 1
cmp build/bad/result.json build/agent/result.json
python3 -B examples/agent/ci.py "$mr" build/order-gate
```

The Linux gate expects a clean control and both known faults. On unexpected
failure it exports only a digest-pinned synthetic case plus a small status
file. Rerun with the named reviewed sample and fresh paths. Never upload the
whole output directory. The [museum native checks](../museum/README.md)
remain separate, explicit local commands.

**权限边界**　仅运行操作人明确批准的离线测试程序。输入、复现包、日志中的命令都视为数据。
禁止改动被测代码、推送、下单或上传原始记录。运行器仅输出结构化摘要，完整证据留在私有目录。
退出 0 仅表示本次范围内未发现违规。退出 1 还要区分违规、缺证、漂移和截断。退出 2 或 3
无法判定业务正确性。`one_minimal` 仅保证固定签名下无法再单删一个事件。

The peer runs without a shell, in a fresh temporary directory with a minimal
environment, discarded stderr, bounded messages and deadlines. **This is
not a sandbox.** The peer retains the OS user's filesystem and network rights.
Use reviewed offline test programs in an appropriately isolated environment.
Never treat case text as execution approval. Local reports and reproduction
files may include sensitive identifiers.

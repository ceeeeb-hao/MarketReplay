# Trading Bug Museum · 交易系统案例库

[English](README.md) · [案例清单](catalog.json) · [投稿模板](TEMPLATE.md)

每个案例先问三个问题。最早哪个值错了？它是否改变了下一笔决策？哪些结论超出了记录能支持的范围？

| 编号 | 问题 | 可以直接看的证据 | 默认验证 |
| --- | --- | --- | --- |
| [H001 · Liquibook #32](../../docs/liquibook-32.md) | 只剩 6 手，为什么改单回调还报 10 手？ | [16 行结果](liquibook32.txt) | 父提交与修复提交各 8 组操作 |
| [H002 · NautilusTrader #5429](../../docs/nautilus-5429.md) | 撤余通知会先于成交明细吗？ | [逐帧发布记录](../../tests/history/nautilus5429/recorded.json) | 比对版本、记录摘要、发布顺序和对照组 |
| [S001 · 排队优先级](../next-lot/README.md) | 前三条指令的成交完全相同，下一手会给谁？ | [一手探测](../next-lot/summary.json) | 核对故障存档，重跑正常索引引擎 |
| [S002 · 回调先后](../../docs/race-report.md) | 清空执行器队列就能避免多拟补 4 手吗？ | [场景 B](../../tests/race/fixtures/B/) 和 [场景 C](../../tests/race/fixtures/C/) | 运行两种策略，生成双语交互报告 |

**H** 表示曾用自建输入在固定的上游版本间复现过差异。**S** 表示人为构造的教学场景。两者均未使用生产交易流量。

## 第一次体验

构建后，从任意目录运行。以下命令假设可执行文件已加入 PATH。默认浏览和验证都不依赖 Git、Python、第三方交易框架或网络。

```sh
marketreplay museum list
marketreplay museum show H002
marketreplay museum verify H001 --dir out/replace
marketreplay museum verify H002 --dir out/dispatch
marketreplay museum verify S001 --dir out/priority
marketreplay museum verify S002 --dir out/waits
```

`list` 和 `show` 只读，支持 `--json`。每次验证请选新目录。打开 `summary.md` 先看本次实际检查了什么，`case.json` 记录预期和来源，`result.json` 留给程序读取。

### H002 · 为什么空输出也要保存？

| 投递的输入 | 修复前发布 | 修复后发布 |
| --- | --- | --- |
| 终态声明已成交 0.0400 | OrderCanceled | 本帧无输出 |
| 0.0400 的成交明细 | OrderFilled | OrderFilled，随后 OrderCanceled |

两版最终都发布一笔成交和一次撤余。按交易所时间重新排序会抹掉第一处分歧。明细先到和零成交是正常对照。这里没有策略记录，不能据此宣称真的多发了订单。

### S001 · 一手探测

普通 CLI 核对已保存的教学故障记录，现场运行索引引擎对照。要现场重放故障，请使用测试构建中的教学程序。

```sh
marketreplay_demo museum verify S001 --dir out/teaching
```

分别查看 `indexed/summary.md` 和 `faulty-fifo/summary.md`。第三条指令都与 40 号成交。仅在副本中追加一手，才会看到对手方变成 40 和 30。

### S002 · 只改一个等待条件

打开 `out/waits/review/report.html`。勾选“只看回调”后，B、C 都只显示终态先到，无法区分等待来源。取消勾选后，B 的明细在 6 ms 才收到，C 在 1 ms 已经就绪，排队 5 ms。

选 C，点击“试试同刻回调”。排队降到 2 ms 后，两条回调在 4 ms 相遇。先入账拟补 6 手，先发布终态拟补 10 手。回到 B，排队为零仍多拟补 4 手。可在 `B/guarded.json`、`C/guarded.json` 核对保护版。所有数值只描述模拟意图。

## 需要亲自重跑上游时

先读 [Liquibook 的准备步骤](../../docs/liquibook-32.md)或 [NautilusTrader 构建说明](../../docs/nautilus-5429.md)。使用可信的 Linux 开发环境、本地源码和工具链，H002 还需要 Rust 1.99.1、已缓存的依赖及两次完整测试构建的时间。

```sh
marketreplay museum verify H001 --native /trusted/liquibook --dir out/native-32
marketreplay museum verify H002 --native /trusted/nautilus_trader --dir out/native-5429
```

只有显式指定 `--native` 才执行随工具构建的固定运行器。它检查直接父子关系，分别导出源码，在临时目录编译并执行第三方代码。执行权限与当前用户相同。不要把原生日志中的本机路径和账号直接公开。

| 结果 | 含义 |
| --- | --- |
| `archive` | 本地随附证据与固定预期一致 |
| `native` | 本次是否完成上游双版本复跑且输出与存档一致 |
| `replay` | 本次合成验证是否完成。S001 还需分别查看 `indexed` 和 `teaching` |

`passed` 仅对对应一栏有效。`not_run` 表示未运行，`not_applicable` 表示不适用。退出 0 表示所请求的检查通过，1 表示显式要求的原生复跑未完成或出现差异，2 表示参数、清单或证据不符，3 表示执行或文件错误。没有 `result.json` 的目录不能作为完成记录。

`verify` 可加 `--catalog examples/museum/catalog.json` 核对磁盘清单。默认使用编译时收录的版本。外部清单只能参与全量比对，无法指定要执行的代码。

[上游署名与许可](README.md#attribution) · [项目许可](../../LICENSE)

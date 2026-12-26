<div align="center">

<p><img src="docs/assets/marketreplay.svg" width="960" alt="MarketReplay · 撮合引擎验证" /></p>

[![CI](https://github.com/ceeeeb-hao/MarketReplay/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/ceeeeb-hao/MarketReplay/actions/workflows/ci.yml)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-315c90)](docs/build.md)
[![Platforms](https://img.shields.io/badge/platform-Linux%20%7C%20Windows-435979)](docs/build.md)
[![MIT](https://img.shields.io/badge/license-MIT-087f73)](LICENSE)

**重放交易事件，定位撮合结果或回调顺序的第一处分歧，并验证修复。**

[快速开始](#快速开始) · [Trading Bug Museum 案例库](examples/museum/README.zh-CN.md) · [Liquibook 案例](#liquibook-集成) · [接入自己的引擎](#接入自己的引擎) · [English](README.md)

</div>

## 为什么只剩 6 手，策略却打算再买 10 手？

目标买入 10 手，实际已成交 4 手。第 4 毫秒，策略收到撤余通知。第 7 毫秒，成交明细才入账。
策略按当时已知的成交量计算，拟补 10 手，多了 **4 手**。

这条合成记录有两种解释。B 的明细在第 6 毫秒才收到。C 的明细第 1 毫秒就已就绪，随后在执行器里等了 5 毫秒。
只看回调顺序无法区分两者。

<img src="docs/assets/callbacks-zh.png" width="960" alt="场景 C 的回调时间线。明细排队 5 毫秒。原策略拟补 10 手，保护版等明细入账后拟补 6 手。" />

## 快速开始

准备 CMake 3.20+ 和支持 C++20 的编译器。Linux 默认构建还会编译测试，需要 Python 3.8+ 和支持 GNU `--wrap` 的链接器。
另见[中文入门指南](docs/quickstart-zh.md)和 [Windows、依赖及离线构建说明](docs/build.md)。

```sh
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release --parallel 4
./build/release/marketreplay compare --input examples/fifo.jsonl
```

内置参考引擎和索引引擎对[这 4 条指令](examples/fifo.jsonl)的处理结果一致，输出中会看到 `"status": "match"`。

从包含案例库的代码目录运行下面的命令。选择一个新输出目录。

```sh
./build/release/marketreplay museum list
./build/release/marketreplay museum verify S002 --dir build/waits
```

打开 `build/waits/review/report.html`，切换 B 和 C。选 C 的“试试同刻回调”，让明细和终态在第 4 毫秒相遇。
切换两者的顺序，看拟补数量如何变化。报告支持中英文，离线运行，不发送订单。

[浏览四个案例](examples/museum/README.zh-CN.md) · [FIFO 教学动图与一手探测](docs/fifo-walkthrough.zh-CN.md)

### 最终成交量正确，就能排除重复计量吗？

在 Linux 上用[离线订单消费者检查](examples/agent/README.md)运行一个有意保留错误的 Python 示例。预期退出 **1**。

```sh
./build/release/marketreplay race check --case tests/race/fixtures/noisy \
  --peer "$PWD/examples/agent/retry.py" --dir build/retry
```

去重后的总量仍是 **4 手**，但回调 `D` 再次发布了同一笔成交。打开 `build/retry/result.json` 查看证据。
把 `--case` 换成 `build/retry/repro`，换用 `consumer.py` 和新输出目录复跑。手工、Agent 和 CI 共用同一个判定器。

## Liquibook 集成

### 用三步操作复现一次真实的改单错误

卖方挂出 **10** 手，成交 **4** 手后，再把剩余数量减少 **2** 手。此时，改单回调应该报告哪两个数字？

| [Liquibook #32](https://github.com/enewhuis/liquibook/issues/32) | 改单前 | 改单后 |
| --- | ---: | ---: |
| 修复前的版本 | 10 | 8 |
| 修复后的版本 | **6** | **4** |

[复现上游修复](docs/liquibook-32.md)时，两个版本运行同一个原生测试。只有完整的三步操作能区分它们。
这个实验核对的是回调参数，不能据此推断发生了额外成交。

运行 `./build/release/marketreplay museum verify H001 --dir build/replace` 核对存档。只有显式指定 `--native` 和可信源码目录，才会在 Linux 上重新编译两个版本。

另一个实验通过[独立适配器](adapters/liquibook/README.md)把真实成交回调与[六组手算用例](tests/matching/README.md)逐笔核对。
适配器只能观察成交。

[在 Linux 上运行两组实验](docs/build.md#optional-liquibook-checks)

## 接入自己的引擎

在 Linux 上，引擎通过标准输入读取请求，通过标准输出返回结果。
可以先试试[独立实现的 Python 引擎](examples/acceptance/python_engine.py)，它只依赖标准库。

```sh
./build/release/marketreplay compare --input examples/fifo.jsonl \
  --adapter ./examples/acceptance/python_engine.py --batch-size 4
```

这次比对应该通过。[完整接入示例](examples/acceptance/README.md)还演示了如何用[安装后的命令行工具](docs/build.md#install-the-cli)复现排队错误、验证崩溃恢复。

## 系统架构

两套引擎按相同顺序处理一份 JSONL 日志。每执行一条指令，比对器就检查一次结果，遇到首次分歧即停。
下图沿用 [FIFO 演示](docs/fifo-walkthrough.zh-CN.md)中的长日志，因此部分成交发生在第 603 条。

<img src="docs/assets/architecture-zh.svg" width="960" alt="命令日志驱动参考引擎和候选引擎，逐条比对并定位首次分歧。内置和外部引擎都支持失败用例缩减。崩溃恢复和负载测试也复用这份日志。" />

| 想做什么 | 可以检查什么 |
| --- | --- |
| [确定性回放](docs/jsonl.md) | 逻辑时间、撤单、重复请求和[撮合规则](docs/session.md) |
| [比对两套引擎](docs/compare.md) | 逐笔成交或逐单排队信息中的期望值与实际值 |
| [解释差异](docs/verification-report.md) | 首次队列变化、首次成交变化、多次独立运行的结果是否稳定 |
| [缩减失败用例](docs/shrink.md) | 保留必要指令和原始序号，外部用例还可[打包复验](docs/repro.md) |
| [跨版本核对](docs/regress.md) | 旧版外部引擎是否已经存在差异 |
| [生成测试用例](docs/fuzz.md) | 按种子生成订单、检查撮合性质并保存失败输入 |
| [验证崩溃恢复](docs/recovery-evidence.md) | 重试回报中的历史成交和本次新增成交 |
| [接入外部进程](docs/adapter.md) | 自有引擎的响应，以及[行情快照与增量更新](docs/adapter.md#market-data) |
| [负载与回归测试](bench/load.md#locate-periodic-stalls) | 按指令位置定位周期性慢点，区分发送延迟和服务时间 |

核心模型在每个会话中处理一个品种，价格和数量分别用整数价位和手数表示，遵循价格优先、时间优先。
外部进程接入与缩减、复现包、跨版本检查、崩溃测试和定时负载测试需要 Linux。项目用于离线验证，使用合成订单和可信的本地程序，不连接实盘。

[负载对照实验](bench/load.md#controlled-experiments) · [引擎微基准](bench/README.md) · [历史版本](https://github.com/ceeeeb-hao/MarketReplay/tags)

---

[1.x 兼容性](docs/compatibility.md) · [参与贡献](CONTRIBUTING.md) · [更新记录](CHANGELOG.md) · [MIT 许可证](LICENSE) · [第三方声明](THIRD_PARTY_NOTICES.md)

<div align="center">

<p><img src="docs/assets/marketreplay.svg" width="960" alt="MarketReplay · 撮合引擎验证" /></p>

[![CI](https://github.com/ceeeeb-hao/MarketReplay/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/ceeeeb-hao/MarketReplay/actions/workflows/ci.yml)
[![Latest tag](https://img.shields.io/github/v/tag/ceeeeb-hao/MarketReplay?sort=semver&label=version&color=087f73)](https://github.com/ceeeeb-hao/MarketReplay/tags)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-315c90)](docs/build.md)
[![Platforms](https://img.shields.io/badge/platform-Linux%20%7C%20Windows-435979)](docs/build.md)
[![MIT](https://img.shields.io/badge/license-MIT-087f73)](LICENSE)

**逐单回放，定位两套撮合引擎的首次分歧。**

[快速开始](#快速开始) · [系统架构](#系统架构) · [接入引擎](#接入自己的引擎) · [English](README.md)

</div>

## 价格和总量都对，卖单却排错了

卖单 **#40** 先挂出 10 手，**#30** 随后以相同价格挂出 8 手。
一笔买单吃掉了 4 手。两套引擎都显示**还剩 14 手**，但卖单的排队顺序已经不同。

| 引擎 | 卖单队列（从前到后） | 下一笔 |
| --- | --- | --- |
| 参考 | **#40** × 6 → #30 × 8 | **#40** |
| 错误 | **#30** × 8 → #40 × 6 | **#30** |

MarketReplay 能在**下一笔成交发生前**发现错位。即使在这 4 条指令中穿插 1,000 条无关的挂单和撤单，它也能找到首次分歧，把 **1,004 条指令缩减到 3 条**，单独回放就能复现问题。

<img src="docs/assets/terminal.gif" width="960" alt="第 603 条指令执行后，错误引擎让 #30 排到了 #40 前面。保留第 201、402、603 条指令即可复现。内置索引引擎通过比对。" />

<details>
<summary>复现终端演示 · 需要 Bash、Python 3 和 jq</summary>

按下方[快速开始](#快速开始)完成构建，再从仓库根目录运行以下命令。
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

终端打印的临时目录下，`repro/input.jsonl` 是[缩减后的输入](docs/shrink.md)。
清单文件记录了三条指令的原序号 **201、402、603**。换回正常的索引引擎，长短两份日志都能通过比对。

</details>

## 快速开始

准备 CMake 3.20+ 和支持 C++20 的编译器。Linux 默认构建还会编译测试，需要 Python 3.8+ 和支持 GNU `--wrap` 的链接器。
另见[中文入门指南](docs/quickstart-zh.md)和 [Windows、依赖及离线构建说明](docs/build.md)。

```sh
git clone --branch v1.0.0 https://github.com/ceeeeb-hao/MarketReplay.git
cd MarketReplay
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release --parallel 4
./build/release/marketreplay compare --input examples/fifo.jsonl
```

内置参考引擎和索引引擎对[这 4 条指令](examples/fifo.jsonl)的处理结果一致，输出中会看到 `"status": "match"`。
接着，试试测试程序里带有先入先出（FIFO）缺陷的示例引擎。

```sh
./build/release/marketreplay_demo compare --candidate faulty-fifo --input examples/fifo.jsonl
```

此时退出码 **1** 表示发现分歧。报告中的关键字段如下。

```json
{
  "status": "divergence",
  "seq": "3",
  "difference": { "field": "asks[0].order_id", "expected": "40", "actual": "30" }
}
```

在这份短日志里，默认的 `--mode full` 在第 3 条就发现了队首变化。
改用 `--mode trades`，要等到第 4 条成交时才能发现卖单选错了。
只比较聚合行情的 `--mode aggregate` 则会全程通过。[了解三种比对模式](docs/compare.md)

## 系统架构

两套引擎按相同顺序处理一份 JSONL 日志。每执行一条指令，比对器就检查一次结果，遇到首次分歧即停。
下图沿用动图中的长日志，因此部分成交发生在第 603 条。

<img src="docs/assets/architecture-zh.svg" width="960" alt="命令日志驱动参考引擎和候选引擎，逐条比对并定位首次分歧。内置引擎支持用例缩减。崩溃恢复和负载测试也复用这份日志。" />

| 想做什么 | 可以检查什么 |
| --- | --- |
| [确定性回放](docs/jsonl.md) | 逻辑时间、撤单、重复请求和[撮合规则](docs/session.md) |
| [比对两套引擎](docs/compare.md) | 逐笔成交或逐单排队信息中的期望值与实际值 |
| [缩减失败用例](docs/shrink.md) | 可独立回放的输入及原始序号，适用于内置引擎 |
| [验证崩溃恢复](docs/recovery.md) | 已确认指令、快照和预写日志是否一致 |
| [接入外部进程](docs/adapter.md) | 自有引擎的响应，以及[行情快照与增量更新](docs/adapter.md#market-data) |
| [负载与回归测试](bench/load.md) | 排队时间、服务时间、尾延迟和未完成的指令 |

核心模型在每个会话中处理一个品种，价格和数量分别用整数价位和手数表示，遵循价格优先、时间优先。
外部进程接入、崩溃测试和定时负载测试需要 Linux。项目用于离线验证，使用合成订单和可信的本地程序，不连接实盘。

## 接入自己的引擎

在 Linux 上，引擎通过标准输入读取请求，通过标准输出返回结果。
可以先试试[独立实现的 Python 引擎](examples/acceptance/python_engine.py)，它只依赖标准库。

```sh
./build/release/marketreplay compare --input examples/fifo.jsonl \
  --adapter ./examples/acceptance/python_engine.py --batch-size 4
```

这次比对应该通过。[完整接入示例](examples/acceptance/README.md)还演示了如何用[安装后的命令行工具](docs/build.md#install-the-cli)复现排队错误、验证崩溃恢复。

## 吞吐量都掉了六成，慢在哪里？

在 v0.9.0 的对照实验中，两种人为引入的延迟造成了相近的吞吐量降幅。
测试报告分别定位到了发送端和撮合引擎。

| 实验条件 | 成对吞吐量变化中位数 | 超过阈值的组数 | 报告结果 |
| --- | ---: | ---: | --- |
| 同一程序重复运行 | 0.00% | 0/6 | 未告警 |
| 发送间隔至少 12 µs | −58.99% | 6/6 | 发送端 |
| 引擎每次处理额外耗时 12 µs | −60.48% | 6/6 | 撮合引擎 |

实验使用 Linux 和 Xeon D-1548，每轮发送 5,000 条合成重试指令，目标速率为每秒 20 万条。
这些结果说明工具能在本次实验中区分两种延迟来源，不能据此推算峰值容量或一般场景下的误报率。

[实验方法](bench/load.md#controlled-experiments) · [原始数据](bench/results/load-090.json) · [引擎微基准](bench/README.md)

---

[1.x 兼容性](docs/compatibility.md) · [参与贡献](CONTRIBUTING.md) · [更新记录](CHANGELOG.md) · [MIT 许可证](LICENSE) · [第三方声明](THIRD_PARTY_NOTICES.md)

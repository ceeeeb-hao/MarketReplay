# MarketReplay 中文快速开始

假设你用价格索引重写了一套撮合引擎。新版的最优报价和总挂量都正确，能否保证同价排队的第一笔卖单仍然优先成交？下面用四笔合成委托演示如何验证。

## 编译并测试

在仓库根目录执行以下命令。需要 CMake 3.20 以上版本和支持 C++20 的编译器。初次配置优先使用本机的 nlohmann_json 3.11+，找不到时会下载并校验固定版本的头文件。离线编译请提前安装该依赖。

```sh
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build/release --parallel
ctest --test-dir build/release --output-on-failure
```

Windows 使用 LLVM-MinGW 时，将 clang++、mingw32-make、CMake 加入 PATH，首次配置时在第一行末尾加上 `-G "MinGW Makefiles" -DCMAKE_CXX_COMPILER=clang++`。切换工具链时另选空构建目录。

## 先比较两套正常实现

Linux 也可以使用[与 CI 相同的构建脚本](../README.md#linux-test-profiles)。例如执行
`bash scripts/test-linux.sh gcc-release` 后，将下方命令中的 `build/release`
换成 `build/gcc-release`。Clang 如果报找不到 `-lstdc++`，先用
`clang++-18 -v` 确认它选中的 GCC 版本，再安装对应版本的 libstdc++ 开发包。

```sh
./build/release/marketreplay compare --reference reference --candidate indexed --input examples/fifo.jsonl
```

两端从空状态开始，按相同顺序处理[四条命令](../examples/fifo.jsonl)。参考端每次扫描挂单，候选端通过价格表定位最优价，再按同价队列顺序撮合。预期得到 `"commands": "4"` 和 `"status": "match"`。

## 再观察同一个错误何时暴露

测试程序故意将部分成交的卖单移到同价队尾。请分别执行以下三条命令。前两条返回退出码 1 是预期行为。

```sh
./build/release/marketreplay_demo compare --candidate faulty-fifo --mode full --input examples/fifo.jsonl
./build/release/marketreplay_demo compare --candidate faulty-fifo --mode trades --input examples/fifo.jsonl
./build/release/marketreplay_demo compare --candidate faulty-fifo --mode aggregate --input examples/fifo.jsonl
```

| 模式 | 结果 | 为什么 |
| --- | --- | --- |
| full | 第 3 条，`asks[0].order_id` | ID 40 卖出 4 手后剩 6 手，应继续排第一。错误实现把 ID 30 提到了队首 |
| trades | 第 4 条，`trades[0].maker` | 此时才有买家与错误的卖家成交 |
| aggregate | 四条均一致 | 两端最终都在价格 100 剩下 8 手，聚合数量看不到成交分配 |

报告中的 `seq` 是输入序号。首行是文件头，所以第 3 条委托对应 `line` 4。先看 `difference` 的预期值和实际值，再用 `reference_view`、`candidate_view` 核对两边的状态。最近四条输入保存在 `context`，完整复现仍需保留原始日志。

## 用自己的场景验证

```sh
./build/release/marketreplay generate --scenario retry --seed 42 --rounds 100 --output retry.jsonl
./build/release/marketreplay compare --input retry.jsonl --output comparison.json
```

输出路径须尚不存在。比较器退出码 0 表示所选范围内一致，1 表示观测到分歧，2 表示参数或输入格式错误，3 表示读写或执行失败。业务拒单会参与比较。两端结果一致仍需手算案例验证共同规则。更多示例见[比较指南](compare.md)与[日志格式](jsonl.md)。

## 复测一次优化

对上面的输入运行 `./build/release/marketreplay_bench retry.jsonl`。吞吐量只覆盖索引引擎处理命令的阶段，包含订单管理、去重和回执构造。解析、序列化、逐条延迟分别测量，不能把引擎吞吐当成端到端吞吐。

v0.5.0 对照了撤单时重新查找价格和直接缓存价位迭代器两种策略。默认沿用前者。完整克隆仓库并在 Linux 上安装构建依赖和 Python 3 后，可运行 `bash bench/reproduce.sh 4`，将 4 改为本机允许使用的逻辑 CPU 编号。见[实验报告和原始数据](../bench/README.md)。

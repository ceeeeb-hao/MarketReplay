# MarketReplay

A C++20 reference order book for testing matching behavior. Version 0.1.0 processes
one instrument in memory. File replay, differential testing and recovery are planned.

## Why the order queue matters

A and B offer 10 and 8 lots at the same price. C buys 4. If a matching engine
moves A behind B after the partial fill, the best ask and total size still look
correct. The next buyer, D, trades with the wrong seller. The FIFO test catches
the queue change before D arrives.

## Build and test

Use CMake 3.20+ and a C++20 compiler. No third-party libraries are required.
From the repository root with a single-configuration generator, run

```sh
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release --parallel
ctest --test-dir build/release --output-on-failure
./build/release/fifo_demo
```

For LLVM-MinGW on Windows, put the compiler, CMake and mingw32-make on PATH.
Use a fresh build directory and configure with
`cmake -S . -B build/win -G "MinGW Makefiles" -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Release`.
Build and test with the same directory, then run `./build/win/fifo_demo.exe`.

The [example](examples/fifo.cpp) prints the remaining sell queue after each order.

```text
A  asks: A(10)
B  asks: A(10) B(8)
C  filled 4 with A at 100  asks: A(6) B(8)
D  filled 6 with A at 100  asks: B(8)
```

## Model contract

- Include [order_book.hpp](include/marketreplay/order_book.hpp) and link the
  `market_replay` target. Use a single caller and a fresh ID per order.
  The caller is responsible for uniqueness in this version.
- `OrderBook::submit` returns fills in execution order. Price and quantity are
  positive integer ticks and lots. Invalid sides or nonpositive values throw
  `std::invalid_argument` before modifying the book.
- The best opposite price wins. Ties follow arrival order. Trades execute at the
  resting price. Unfilled quantity stays on the book.
- `snapshot(side)` returns an independent copy in price-time order.
- The model scans resting orders for each fill. It prioritizes readable rules
  over latency. It does not implement cancellation, retry handling or persistence.

[Tests](tests/book_tests.cpp) include the example, non-crossing orders, mirrored
sweeps, invalid inputs and per-order conservation across 1,000 seeded submissions.
These are synthetic scenarios under simplified rules for offline testing.

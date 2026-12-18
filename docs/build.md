# Build and test

The optional [Liquibook trade adapter](../adapters/liquibook/README.md)
has a separate build and test target. The commands below build MarketReplay
without it.

Use CMake 3.20+ and a C++20 compiler. Linux CLI tests also require Python
3.8+ and a linker supporting GNU `--wrap`. The CLI uses an installed nlohmann_json
3.11+ CMake package or downloads the SHA-256-checked 3.11.3 header at configure
time. For offline builds, install the package first or pass
`-DMARKETREPLAY_BUILD_CLI=OFF` to build just the dependency-free core, demos and core tests.
From the repository root with a single-configuration generator, run

```sh
cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release --parallel
ctest --test-dir build/release --output-on-failure
./build/release/fifo_demo
./build/release/session_demo
```

For LLVM-MinGW on Windows, put the compiler, CMake and mingw32-make on PATH.
Use a fresh build directory and configure with
`cmake -S . -B build/win -G "MinGW Makefiles" -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Release`.
Build and test with the same directory, then run `./build/win/fifo_demo.exe`.

## Install the CLI

From the repository root after the Release build above, choose a fresh prefix.
No administrator privileges are needed for this local installation.

```sh
cmake --install build/release --prefix "$PWD/build/install"
build/install/bin/marketreplay --version --json
build/install/bin/marketreplay compare --input build/install/share/marketreplay/examples/fifo.jsonl
```

The CLI installs to `bin`. Notices and synthetic logs live under
`share/marketreplay`. The demo, benchmarks and C++ headers remain in the
source or build tree. The examples above use the default static build.
On Windows use the matching build directory, `--prefix build/install` and
`build/install/bin/marketreplay.exe`. Keep your compiler runtime on PATH.

Linux also installs a [standalone acceptance kit](../examples/acceptance/README.md).
The [external reproduction tool](repro.md) installs alongside it at
`share/marketreplay/scripts/repro.py`.
The following check requires Python 3.8+, executable files and a local
temporary filesystem. Run it even if you configured with `-DBUILD_TESTING=OFF`.

```sh
python3 build/install/share/marketreplay/examples/acceptance/check.py build/install/bin/marketreplay
```

Expect `PASS` after the correct peer matches, the faulty peer produces
the expected differences and the recovery harness verifies zero duplicate
trades. Use [the compatibility guide](compatibility.md) for version discovery,
exit codes and migration.

## Linux test profiles

On Ubuntu 24.04, install the build dependencies for all four profiles.

```sh
sudo apt-get install build-essential cmake python3 clang-18 libclang-rt-18-dev libstdc++-14-dev nlohmann-json3-dev
bash scripts/test-linux.sh gcc-debug
bash scripts/test-linux.sh gcc-release
bash scripts/test-linux.sh clang-release
bash scripts/test-linux.sh clang-sanitize
```

Each profile builds and runs CTest in `build/<profile>`. For the commands
in the guides, substitute `build/gcc-release` for `build/release` if using the script.
Set `BUILD_ROOT` to move builds off shared storage, `JOBS` for parallelism
and `CLANGXX` to select another Clang binary. The sanitizer profile enables
ASan and UBSan. If Clang cannot link `-lstdc++`, check the selected GCC
installation with `clang++-18 -v` and install its matching libstdc++ development
package. Multiple GCC versions can coexist.

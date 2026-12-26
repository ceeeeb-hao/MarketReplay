#!/usr/bin/env bash
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
profile=${1:-gcc-release}
mode=Release
compiler=g++
profile_flags=()
flags="-Wall -Wextra -Wpedantic"
case "$profile" in
    gcc-debug) mode=Debug ;;
    gcc-release) ;;
    clang-release) compiler=${CLANGXX:-clang++-18} ;;
    clang-sanitize)
        compiler=${CLANGXX:-clang++-18}
        mode=Debug
        # Each fresh verifier fingerprints its executable. Keep line numbers
        # and frame pointers without repeatedly hashing full debug type data.
        profile_flags+=("-DCMAKE_CXX_FLAGS_DEBUG=-O1 -gline-tables-only")
        flags+=" -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer"
        export ASAN_OPTIONS=detect_leaks=1:halt_on_error=1
        export UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1
        ;;
    *) echo "Choose gcc-debug, gcc-release, clang-release or clang-sanitize" >&2; exit 2 ;;
esac

# Separate compiler caches and keep large build trees off shared storage when requested.
build="${BUILD_ROOT:-$root/build}/$profile"
"$compiler" --version
cmake -S "$root" -B "$build" -DCMAKE_BUILD_TYPE="$mode" \
    -DCMAKE_CXX_COMPILER="$compiler" -DCMAKE_CXX_FLAGS="$flags" \
    "${profile_flags[@]}" -DBUILD_TESTING=ON -DMARKETREPLAY_BUILD_CLI=ON \
    -DMARKETREPLAY_CACHE_LEVEL="${CACHE_LEVEL:-OFF}"
cmake --build "$build" --parallel "${JOBS:-2}"
ctest --test-dir "$build" --output-on-failure --no-tests=error

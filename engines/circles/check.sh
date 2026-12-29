#!/bin/sh
# Build and run every test, normally and with sanitizers, all in parallel. The
# thread sanitizer runs only the thread and band tests, without address
# randomisation, which it can't handle on recent kernels.
set -e
cd "$(dirname "$0")"
cmake -S . -B build -G Ninja >/dev/null
cmake -S . -B build-san -G Ninja -DPE_SANITIZE=ON -DCMAKE_BUILD_TYPE=Debug >/dev/null
cmake -S . -B build-tsan -G Ninja -DPE_TSAN=ON >/dev/null
cmake --build build & a=$!
cmake --build build-san & b=$!
cmake --build build-tsan --target test_threads test_bands & c=$!
wait $a; wait $b; wait $c
ctest --test-dir build -j4 --output-on-failure & a=$!
ctest --test-dir build-san -j4 --output-on-failure & b=$!
(setarch -R ./build-tsan/test_threads && setarch -R ./build-tsan/test_bands) & c=$!
wait $a; wait $b; wait $c

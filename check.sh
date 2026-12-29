#!/bin/sh
# Build and run every test, normally and with sanitizers, all in parallel.
set -e
cd "$(dirname "$0")"
cmake -S . -B build -G Ninja >/dev/null
cmake -S . -B build-san -G Ninja -DPE_SANITIZE=ON -DCMAKE_BUILD_TYPE=Debug >/dev/null
cmake --build build & a=$!
cmake --build build-san & b=$!
wait $a; wait $b
ctest --test-dir build -j4 --output-on-failure & a=$!
ctest --test-dir build-san -j4 --output-on-failure & b=$!
wait $a; wait $b

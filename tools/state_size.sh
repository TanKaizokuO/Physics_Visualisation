#!/bin/sh
# state_size.sh: print a build's static state size and check that it fits (MEM-3).
#
#   state_size.sh <build> <native|wasm> <memory_mb> <size-tool> <objects...>
#
# Sums the "data" and "bss" columns of `<size-tool> -B` (Berkeley format) over
# the objects. For WebAssembly objects llvm-size reports every memory segment
# (.rodata, .data and .bss) under "data", which is exactly what has to fit in
# linear memory. Native objects are printed for information (pointers are
# larger there, so the native figure is an upper bound).
#
# memory_mb > 0: fail if the state exceeds memory_mb MiB minus the stack
# ($STACK_SIZE bytes) and a margin ($STATE_MARGIN_KB KiB) for the C runtime and
# whatever the demo allocates in demo_init. memory_mb 0: print only.
set -eu

if [ $# -lt 4 ]; then
    echo "usage: state_size.sh <build> <native|wasm> <memory_mb> <size-tool> <objects...>" >&2
    exit 2
fi
build=$1
kind=$2
mem_mb=$3
size_tool=$4
shift 4
stack=${STACK_SIZE:-262144}
margin_kb=${STATE_MARGIN_KB:-1024}

if [ $# -eq 0 ]; then
    echo "state $build ($kind): no objects"
    exit 0
fi
if ! command -v "$size_tool" >/dev/null 2>&1; then
    echo "state $build ($kind): '$size_tool' not found; cannot measure the state size" >&2
    exit 1
fi

total=$("$size_tool" -B "$@" | awk 'NR > 1 && $2 ~ /^[0-9]+$/ { s += $2 + $3 } END { printf "%d", s }')

mib() {
    awk -v b="$1" 'BEGIN { printf "%.2f MiB", b / 1048576 }'
}

if [ "$mem_mb" -gt 0 ]; then
    limit=$((mem_mb * 1048576 - stack - margin_kb * 1024))
    if [ "$total" -gt "$limit" ]; then
        echo "state $build ($kind): $(mib "$total") of static state does not fit." >&2
        echo "  limit $(mib "$limit") = $mem_mb MiB memory - $stack bytes of stack - $margin_kb KiB margin." >&2
        echo "  Raise <demo>_MEMORY_MB in the demo's demo.mk, or shrink the state (MEM-1, MEM-3)." >&2
        exit 1
    fi
    echo "state $build ($kind): $(mib "$total") static, limit $(mib "$limit") of $mem_mb MiB"
else
    echo "state $build ($kind): $(mib "$total") static"
fi

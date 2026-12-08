#!/bin/sh
# Builds and runs a host test/bench of the JIT product code on any CPU (x86-64 through tests/test_jit_x86shim.h, arm64 as is).
# usage: tests/test_jit_host.sh test_jit_chain|bench_jit_dispatch|test_jit_counters [args]
set -e
cd "$(dirname "$0")/.."
T=$1; shift
B=${B:-/tmp/henge-jit-host}
mkdir -p "$B"
CC=${CC:-clang}
OPT=${OPT:--O2}
SHIM=""
case "$(uname -m)" in x86_64) SHIM="-include tests/test_jit_x86shim.h" ;; esac
FLAGS="-std=gnu11 -D_GNU_SOURCE $OPT -g -Wall -Wno-unused-function -Icore -Ihost -Idevices $SHIM"
for f in classify operands translate sysreg machine mmu memop exception; do
    $CC $FLAGS -c core/$f.c -o "$B/$f.o"
done
$CC $FLAGS -c host/jit_region.c -o "$B/jit_region.o"
# dispatch.c is #included by the test itself (its static functions are the subject)
$CC $FLAGS tests/$T.c "$B"/classify.o "$B"/operands.o "$B"/translate.o "$B"/sysreg.o "$B"/machine.o "$B"/mmu.o "$B"/memop.o "$B"/exception.o "$B"/jit_region.o -lpthread -lm -latomic -o "$B/$T"
exec "$B/$T" "$@"

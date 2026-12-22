#!/bin/sh
# Builds and runs the TLBI / TLB-stash host tests against the REAL core objects, on any CPU (x86-64 via the shim in
# tests/test_jit_x86shim.h, as tests/test_jit_host.sh). Scratch in /dev/shm.
# usage: tests/test_tlbi_host.sh test_tlbi_stash [args]          (passing tests: default list)
#        tests/test_tlbi_host.sh known_fail_tlbi_inflight_store [seconds]   (demonstrated defect: NOT in the default list)
#        tests/test_tlbi_host.sh known_fail_excl_aba
#        SAN=address tests/test_tlbi_host.sh ...                 (AddressSanitizer + UBSan build)
set -e
cd "$(dirname "$0")/.."
T=$1; shift
B=${B:-/dev/shm/henge-tlbi-host${SAN:+-$SAN}}
mkdir -p "$B"
CC=${CC:-clang}
SHIM=""
case "$(uname -m)" in x86_64) SHIM="-include tests/test_jit_x86shim.h" ;; esac
SANF=""
[ -n "$SAN" ] && SANF="-fsanitize=$SAN -fno-omit-frame-pointer"
FLAGS="-std=gnu11 -D_GNU_SOURCE -O2 -g -Wall -Wno-unused-function $SANF -Icore -Ihost -Idevices -Itests $SHIM"
for f in classify operands translate sysreg machine mmu memop exception; do
    [ "$B/$f.o" -nt core/$f.c ] || $CC $FLAGS -c core/$f.c -o "$B/$f.o"
done
[ "$B/jit_region.o" -nt host/jit_region.c ] || $CC $FLAGS -c host/jit_region.c -o "$B/jit_region.o"
$CC $FLAGS tests/$T.c "$B"/classify.o "$B"/operands.o "$B"/translate.o "$B"/sysreg.o "$B"/machine.o "$B"/mmu.o "$B"/memop.o "$B"/exception.o "$B"/jit_region.o -lpthread -lm -latomic -o "$B/$T"
exec "$B/$T" "$@"

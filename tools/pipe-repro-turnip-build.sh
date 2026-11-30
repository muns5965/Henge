#!/bin/bash
# Builds libg7pipelinerepro_tu.so: the no-VM pipeline repro tool (examples/pipeline-repro.c of libapplegfx-vulkan) running on Mesa Turnip through libadrenotools instead of the system libvulkan.
# Same structure as the Turnip VM runner (tools/lagfx-clone-build.sh TURNIP=1): every vk* symbol the library and the example import is defined by a generated jump stub, so a function the stubs lack is a
# LINK ERROR, never a silent call into the system driver; the executable links no libvulkan. Link + static check, NOT run.
# Usage: CC=... NM=... READELF=... ADRENO_INC=... ADRENO_LIBDIR=... VULKAN_INC=... LAGFX_DIR=... LAGFX_A=... tools/pipe-repro-turnip-build.sh <out dir>
set -e
cd "$(dirname "$0")/.."
OUT=${1:?out dir}; mkdir -p "$OUT"
: "${CC:?}" "${ADRENO_INC:?}" "${ADRENO_LIBDIR:?}" "${VULKAN_INC:?}" "${LAGFX_DIR:?}" "${LAGFX_A:?}"
NM=${NM:-nm}; READELF=${READELF:-readelf}
[ -f "$ADRENO_LIBDIR/libadrenotools.so" ] || { echo "FAILED  no libadrenotools.so in $ADRENO_LIBDIR"; exit 1; }
$CC -std=gnu11 -O2 -DLAGFX_NO_PROCESS -Dmain=lagfx_repro_main -I"$LAGFX_DIR/include" -I"$LAGFX_DIR/src" -c "$LAGFX_DIR/examples/pipeline-repro.c" -o "$OUT/repro_main.o"
$CC -std=gnu11 -O2 -I"$LAGFX_DIR/include" -I"$LAGFX_DIR/src" -I"$LAGFX_DIR/examples" -c "$LAGFX_DIR/examples/repro-judge.c" -o "$OUT/repro_judge.o"
$NM "$OUT/repro_main.o" "$LAGFX_A" 2>/dev/null | grep -E ' U vk' | awk '{print $2}' | sort -u > "$OUT/vk_used.txt"
python3 tools/gen-vk-stubs.py "$OUT/vk_used.txt" "$OUT/vk_stubs.S" "$OUT/vk_names.c"
$CC -c "$OUT/vk_stubs.S" -o "$OUT/vk_stubs.o"
$CC -std=gnu11 -O2 -Wall -Wextra -Werror -c "$OUT/vk_names.c" -o "$OUT/vk_names.o"
$CC -std=gnu11 -O2 -g -Wall -Wextra -Werror -Ihost -I"$ADRENO_INC" -I"$VULKAN_INC" -c host/vk_turnip.c -o "$OUT/vk_turnip.o"
$CC -std=gnu11 -O2 -g -Wall -Wextra -Werror -Ihost -c host/pipe_repro_turnip.c -o "$OUT/pipe_repro_turnip.o"
echo "ok      Turnip stubs for the repro tool ($(wc -l < "$OUT/vk_used.txt") Vulkan entry points)"
$CC -pie -o "$OUT/pipeline_repro_tu" "$OUT/pipe_repro_turnip.o" "$OUT/repro_main.o" "$OUT/repro_judge.o" "$OUT/vk_turnip.o" "$OUT/vk_stubs.o" "$OUT/vk_names.o" "$LAGFX_A" -L"$ADRENO_LIBDIR" -ladrenotools -llog -lm -Wl,-rpath,'$ORIGIN'
# static checks: no libvulkan, no network / process-start import, allowed libraries only, $ORIGIN runpath
NEEDED=$($READELF -d "$OUT/pipeline_repro_tu" | grep NEEDED | sed 's/.*\[\(.*\)\]/\1/' | tr '\n' ' ')
echo "NEEDED: $NEEDED"
for l in $NEEDED; do case "$l" in libc.so|libm.so|libdl.so|liblog.so|libadrenotools.so|libc++_shared.so) ;; *) echo "FAILED  unexpected NEEDED library $l"; exit 1;; esac; done
echo "$NEEDED" | grep -q "libvulkan.so" && { echo "FAILED  the Turnip repro tool must not link libvulkan"; exit 1; }
bad=$({ $NM -D "$OUT/pipeline_repro_tu"; } 2>/dev/null | grep -E ' U (socket|connect|bind|listen|accept|getaddrinfo|execv|execve|execvp|execl|execlp|fork|vfork|system|popen|posix_spawn)(@.*)?$' || true)
[ -z "$bad" ] || { echo "FAILED  network / process-start import:"; echo "$bad"; exit 1; }
$READELF -d "$OUT/pipeline_repro_tu" | grep -E "RUNPATH|RPATH" | grep -q 'ORIGIN' || { echo "FAILED  no \$ORIGIN runpath"; exit 1; }
echo "ok      libvulkan not linked; no network or process-start import; \$ORIGIN runpath"

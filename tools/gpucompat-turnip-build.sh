#!/bin/bash
# Builds libg7gpucompat_tu.so: tools/gpu-compat/gpucompat.c of libapplegfx-vulkan (draw / framebuffer fetch / fragment subgroup compat probe, NO lagfx code) running on Mesa Turnip through
# libadrenotools instead of the system libvulkan. Same structure as tools/pipe-repro-turnip-build.sh: every vk* symbol the probe imports is defined by a generated jump stub, so a function the stubs
# lack is a LINK ERROR, never a silent call into the system driver; the executable links no libvulkan. Link + static check, NOT run.
# Usage: CC=... NM=... READELF=... ADRENO_INC=... ADRENO_LIBDIR=... VULKAN_INC=... LAGFX_DIR=... tools/gpucompat-turnip-build.sh <out dir>
set -e
cd "$(dirname "$0")/.."
OUT=${1:?out dir}; mkdir -p "$OUT"
: "${CC:?}" "${ADRENO_INC:?}" "${ADRENO_LIBDIR:?}" "${VULKAN_INC:?}" "${LAGFX_DIR:?}"
NM=${NM:-nm}; READELF=${READELF:-readelf}
SRC="$LAGFX_DIR/tools/gpu-compat"
[ -f "$SRC/gpucompat.c" ] && [ -f "$SRC/spv.h" ] || { echo "FAILED  $SRC/gpucompat.c or spv.h missing (library revision too old)"; exit 1; }
[ -f "$ADRENO_LIBDIR/libadrenotools.so" ] || { echo "FAILED  no libadrenotools.so in $ADRENO_LIBDIR"; exit 1; }
$CC -std=gnu11 -O2 -w -Dmain=gc_main -I"$VULKAN_INC" -I"$SRC" -c "$SRC/gpucompat.c" -o "$OUT/gpucompat_main.o"
$CC -std=gnu11 -O2 -g -Wall -Wextra -Werror -Ihost -I"$ADRENO_INC" -I"$VULKAN_INC" -c host/vk_turnip.c -o "$OUT/vk_turnip.o"
# the stubs must cover what the probe AND host/vk_turnip.c (hv_turnip_probe) import
$NM "$OUT/gpucompat_main.o" "$OUT/vk_turnip.o" 2>/dev/null | grep -E ' U vk' | awk '{print $2}' | sort -u > "$OUT/vk_used.txt"
python3 tools/gen-vk-stubs.py "$OUT/vk_used.txt" "$OUT/vk_stubs.S" "$OUT/vk_names.c"
$CC -c "$OUT/vk_stubs.S" -o "$OUT/vk_stubs.o"
$CC -std=gnu11 -O2 -Wall -Wextra -Werror -c "$OUT/vk_names.c" -o "$OUT/vk_names.o"
$CC -std=gnu11 -O2 -g -Wall -Wextra -Werror -Ihost -c host/gpucompat_turnip.c -o "$OUT/gpucompat_turnip.o"
echo "ok      Turnip stubs for the GPU compat probe ($(wc -l < "$OUT/vk_used.txt") Vulkan entry points)"
$CC -pie -o "$OUT/gpucompat_tu" "$OUT/gpucompat_turnip.o" "$OUT/gpucompat_main.o" "$OUT/vk_turnip.o" "$OUT/vk_stubs.o" "$OUT/vk_names.o" -L"$ADRENO_LIBDIR" -ladrenotools -llog -lm -Wl,-rpath,'$ORIGIN'
NEEDED=$($READELF -d "$OUT/gpucompat_tu" | grep NEEDED | sed 's/.*\[\(.*\)\]/\1/' | tr '\n' ' ')
echo "NEEDED: $NEEDED"
for l in $NEEDED; do case "$l" in libc.so|libm.so|libdl.so|liblog.so|libadrenotools.so|libc++_shared.so) ;; *) echo "FAILED  unexpected NEEDED library $l"; exit 1;; esac; done
echo "$NEEDED" | grep -q "libvulkan.so" && { echo "FAILED  the Turnip GPU compat probe must not link libvulkan"; exit 1; }
bad=$({ $NM -D "$OUT/gpucompat_tu"; } 2>/dev/null | grep -E ' U (socket|connect|bind|listen|accept|getaddrinfo|execv|execve|execvp|execl|execlp|fork|vfork|system|popen|posix_spawn)(@.*)?$' || true)
[ -z "$bad" ] || { echo "FAILED  network / process-start import:"; echo "$bad"; exit 1; }
$READELF -d "$OUT/gpucompat_tu" | grep -E "RUNPATH|RPATH" | grep -q 'ORIGIN' || { echo "FAILED  no \$ORIGIN runpath"; exit 1; }
echo "ok      libvulkan not linked; no network or process-start import; \$ORIGIN runpath"

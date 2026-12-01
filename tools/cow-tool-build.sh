#!/bin/bash
# Builds host/cow_tool.c (creates/resets COW clone folders; its own program so the clone-boot runner never creates, renames or removes a file) with host/disk.c (the COW disk layer). No engine, no Vulkan.
# Usage: tools/cow-tool-build.sh OUT_DIR   (CC, EXTRA_LIBS, PF_THREADLIB as for tools/ui-runner-vm-clone-build.sh). Writes OUT_DIR/cow_tool.
set -u
cd "$(dirname "$0")/.."
OUT=${1:?out dir}; CC=${CC:-cc}; mkdir -p "$OUT"
if $CC -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter ${COW_WARN-} -D_GNU_SOURCE -Ihost host/cow_tool.c host/disk.c ${EXTRA_LIBS:-} ${PF_THREADLIB--lpthread} -o "$OUT/cow_tool" 2> "$OUT/cow_tool.log"; then echo "linked  $OUT/cow_tool"
else echo "FAILED  link cow_tool"; head -30 "$OUT/cow_tool.log"; exit 1; fi

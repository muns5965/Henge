#!/bin/bash
# Real out-of-space for the copy-on-write overlay: overlay on a 1 MiB tmpfs, base on an ordinary directory. Needs permission to mount (root or sudo).
# ENOSPC_REQUIRED=1 (CI) turns "cannot mount" into a failure instead of a visible SKIPPED.
set -u
cd "$(dirname "$0")/.."
OUT=${1:?dir}; rm -rf "$OUT"; mkdir -p "$OUT/small" "$OUT/big"
CC=${CC:-gcc}
$CC -std=gnu11 -D_GNU_SOURCE -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-result -Icore -Ihost -Idevices tests/test_disk_cow.c host/disk.c -lpthread -o "$OUT/t" || { echo "FAILED build"; exit 1; }
SUDO=""; [ "$(id -u)" != 0 ] && SUDO=sudo
if ! $SUDO mount -t tmpfs -o size=1m,mode=1777 tmpfs "$OUT/small" 2> "$OUT/mount.log"; then
  if [ "${ENOSPC_REQUIRED:-0}" = 1 ]; then echo "FAILED: cannot mount tmpfs"; cat "$OUT/mount.log"; exit 1; fi
  echo "SKIPPED: cannot mount tmpfs here ($(head -1 "$OUT/mount.log"))"; exit 0
fi
"$OUT/t" enospc "$OUT/small" "$OUT/big" > "$OUT/run.log" 2>&1; rc=$?
$SUDO umount "$OUT/small"
grep -E '^FAIL|^INFO' "$OUT/run.log"; grep -c '^PASS' "$OUT/run.log" | sed 's/^/passes: /'
[ $rc -eq 0 ] && tail -1 "$OUT/run.log" | grep -q "DISK-COW-ENOSPC OK" || { echo "FAILED run"; tail -20 "$OUT/run.log"; exit 1; }
echo "DISK COW ENOSPC TEST OK"

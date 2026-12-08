#!/bin/bash
# Prints one line: "VKVAL: ACTIVE|ABSENT|SILENT|NODEVICE ..." and exits 0 only when ACTIVE. Tests can source/call it and print "validation layer ABSENT" instead of "0 messages".
# Usage: tools/h-regress/vkval-detect.sh [work dir]   (env: VK_DRIVER_FILES defaults to /opt/lavapipe/lvp_icd.json when it exists)
D=$(cd "$(dirname "$0")" && pwd); W=${1:-$(mktemp -d)}; mkdir -p "$W"
[ -z "${VK_DRIVER_FILES:-}" ] && [ -f /opt/lavapipe/lvp_icd.json ] && export VK_DRIVER_FILES=/opt/lavapipe/lvp_icd.json
cc -O0 -o "$W/vkval-detect" "$D/vkval-detect.c" -lvulkan 2>"$W/cc.log" || { echo "VKVAL: NODEVICE (cannot build detector: $(head -1 "$W/cc.log"))"; exit 4; }
out=$("$W/vkval-detect" 2>&1); rc=$?
case $rc in 0) echo "VKVAL: ACTIVE"; echo "$out" | sed 's/^/  /';; 2) echo "VKVAL: ABSENT -- validation layer ABSENT, '0 messages' means NOTHING"; echo "$out" | sed 's/^/  /';;
  3) echo "VKVAL: SILENT -- layer listed but not delivering"; echo "$out" | sed 's/^/  /';; *) echo "VKVAL: NODEVICE"; echo "$out" | sed 's/^/  /';; esac
exit $rc

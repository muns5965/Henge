#!/usr/bin/env bash
# Compare the Vulkan device description two LAGFX logs recorded (g7-vkdev / g7-gpu-feat lines): extension set difference, identity, subgroup and local-read lines.
# Usage: tools/vkdev-diff.sh g7_lagfx_A.txt g7_lagfx_B.txt   (reads the logs only; nothing else is touched)
set -eu
[ $# = 2 ] && [ -r "$1" ] && [ -r "$2" ] || { echo "usage: $0 LOG_A LOG_B" >&2; exit 2; }
ext() { grep -a "g7-vkdev: exts n=" "$1" | sed -E 's/.*part=[0-9]+\/[0-9]+ //' | tr ' ' '\n' | grep '^VK_' | cut -d/ -f1 | sort -u; }
ident() { grep -a "g7-vkdev: id name=" "$1" | head -1 | sed -E 's/.*g7-vkdev: id //; s/ maxColorAttachments.*//'; }
feat() { grep -a -E "g7-gpu-feat: (subgroup|local_read)" "$1" | head -2 | sed -E 's/^LAGFX \[[A-Z]+\] //'; }
echo "A: $(ident "$1")"; echo "B: $(ident "$2")"
echo "--- features A"; feat "$1"; echo "--- features B"; feat "$2"
ext "$1" > "${TMPDIR:-/tmp}/vkdiff.a.$$"; ext "$2" > "${TMPDIR:-/tmp}/vkdiff.b.$$"
echo "--- extensions: A $(wc -l < "${TMPDIR:-/tmp}/vkdiff.a.$$"), B $(wc -l < "${TMPDIR:-/tmp}/vkdiff.b.$$")"
echo "only in A:"; comm -23 "${TMPDIR:-/tmp}/vkdiff.a.$$" "${TMPDIR:-/tmp}/vkdiff.b.$$" | sed 's/^/  /'
echo "only in B:"; comm -13 "${TMPDIR:-/tmp}/vkdiff.a.$$" "${TMPDIR:-/tmp}/vkdiff.b.$$" | sed 's/^/  /'
rm -f "${TMPDIR:-/tmp}"/vkdiff.[ab].$$

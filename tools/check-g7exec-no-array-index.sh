#!/bin/sh
# Guard: the boot-dialog presets must use real CheckBox references, never numeric indexes into the
# option groups (inserting a box shifts the indexes and silently re-targets the presets).
f=$(ls android/app/src/g7exec/java/dev/muns/hengeprobe/G7Exec[A-Z]*ctivity.java 2>/dev/null | head -1)
[ -n "$f" ] || { echo "FAIL: launcher UI source not found"; exit 1; }
if grep -nE '\bgpu\[[0-9]+\]' "$f"; then echo "FAIL: numeric gpu[] index in $f"; exit 1; fi
echo "OK: no numeric gpu[] index"

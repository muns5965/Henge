#!/bin/bash
# G7VariantResult (result classes, 3-file SHA check, manifest, resume context) on a plain JVM. No device.
set -u
cd "$(dirname "$0")/.."
W=$(mktemp -d "${TMPDIR:-/tmp}/g7vr.XXXXXX") || exit 1; trap 'rm -rf "$W"' EXIT
X=android/app/src/g7exec/java/dev/muns/hengeprobe
javac -encoding UTF-8 -d "$W/c" $X/G7VariantResult.java tests/java/G7VariantResultTest.java 2> "$W/j.log" || { echo "FAILED javac"; head -20 "$W/j.log"; exit 1; }
java -Djava.io.tmpdir="$W" -cp "$W/c" dev.muns.hengeprobe.G7VariantResultTest | tee "$W/o.log" | grep -E "FAIL|ALL PASS"
grep -q "ALL PASS" "$W/o.log" || { echo "G7 VARIANT TEST FAILED"; exit 1; }
echo "G7 VARIANT TEST OK"

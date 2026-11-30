#!/bin/bash
# G7GpuIdentity (GPU model / chip id / driver / extensions lines of export-info.txt) on a plain JVM with synthetic logs, plus a compile of the exporter that calls it. No device.
set -u
cd "$(dirname "$0")/.."
W=$(mktemp -d "${TMPDIR:-/tmp}/g7gid.XXXXXX") || exit 1; trap 'rm -rf "$W"' EXIT
X=android/app/src/g7exec/java/dev/muns/hengeprobe
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java:android/app/src/main/java -d "$W/c" $X/G7ExecDumpExport.java $X/G7GpuIdentity.java tests/java/G7GpuIdentityTest.java tests/java/G7ExecDumpExportTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2> "$W/javac.log" || { echo "FAILED javac"; head -30 "$W/javac.log"; exit 1; }
java -Djava.io.tmpdir="$W" -cp "$W/c" dev.muns.hengeprobe.G7GpuIdentityTest || { echo "G7 GPU IDENTITY TEST FAILED"; exit 1; }
java -Djava.io.tmpdir="$W" -cp "$W/c" dev.muns.hengeprobe.G7ExecDumpExportTest | grep -E "FAIL|ALL PASS|passed" | head -3
echo "G7 GPU IDENTITY TEST OK"

#!/usr/bin/env bash
# G7LogExport (log export to a file: whole file, snapshot length of a growing log, streaming, names) on a plain JVM.
set -e
cd "$(dirname "$0")/.."
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
X=android/app/src/g7exec/java/dev/muns/hengeprobe
javac -encoding UTF-8 -proc:none -sourcepath android/app/src/g7exec/java:android/app/src/main/java -d "$W/c" $X/G7LogExport.java tests/java/G7LogExportTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2> "$W/javac.log" || { echo "FAILED javac"; head -30 "$W/javac.log"; exit 1; }
java -Xmx64m -cp "$W/c" dev.muns.hengeprobe.G7LogExportTest

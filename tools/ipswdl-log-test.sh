#!/bin/sh
# Tests of the IPSW downloader's per-run error log (host/ipsw_dl.c "g7-ipsw-*" lines, docs/research/ipsw-download-error-log.md): builds the loopback test flavour of the
# downloader linked with a GNU build id, then runs tests/test_ipsw_dl_log.py (every failure kind leaves a distinct log; no credentials in any log) against local servers,
# and the plain-JVM test of the app side (tests/java/IpswRunLogTest.java, IpswDownloadLogTest.java; skipped with a note when there is no javac). Nothing leaves the machine.
# Usage: [CC=..] tools/ipswdl-log-test.sh [outdir]
set -e
cd "$(dirname "$0")/.."
O=${1:-build-ipswdl-log}; CC=${CC:-cc}
DL_LIB_FLAGS=-DHV_DL_ALLOW_HTTP_TEST DL_TOOL_FLAGS=-DHV_DL_TEST CURLTOOL_LIBS="-lpthread -Wl,--build-id=sha1" CC=$CC tools/ipswdl-build.sh "$O" > /dev/null
python3 tests/test_ipsw_dl_log.py "$O/ipsw_dl" "$O/work"
if command -v javac > /dev/null 2>&1; then
  J=android/app/src/main/java/dev/muns/hengeprobe; S=tests/java/android-stub/android; mkdir -p "$O/java"
  javac -encoding UTF-8 -d "$O/java" $J/IpswRunLog.java $J/IpswDownload.java $S/os/Build.java $S/system/Os.java $S/system/OsConstants.java tests/java/IpswRunLogTest.java tests/java/IpswDownloadLogTest.java tests/java/IpswImportTest.java
  java -cp "$O/java" dev.muns.hengeprobe.IpswRunLogTest
  java -cp "$O/java" dev.muns.hengeprobe.IpswDownloadLogTest
  java -cp "$O/java" dev.muns.hengeprobe.IpswImportTest
else
  echo "note: javac not found; the app-side log tests were not run"
fi

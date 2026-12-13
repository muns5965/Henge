#!/bin/sh
# Tests of the IPSW downloader's per-run error log (host/ipsw_dl.c "g7-ipsw-*" lines, docs/research/ipsw-download-error-log.md): builds the loopback test flavour of the
# downloader linked with a GNU build id, then runs tests/test_ipsw_dl_log.py (every failure kind leaves a distinct log; no credentials in any log) against local servers. Nothing leaves the machine.
# Usage: [CC=..] tools/ipswdl-log-test.sh [outdir]
set -e
cd "$(dirname "$0")/.."
O=${1:-build-ipswdl-log}; CC=${CC:-cc}
DL_LIB_FLAGS=-DHV_DL_ALLOW_HTTP_TEST DL_TOOL_FLAGS=-DHV_DL_TEST CURLTOOL_LIBS="-lpthread -Wl,--build-id=sha1" CC=$CC tools/ipswdl-build.sh "$O" > /dev/null
python3 tests/test_ipsw_dl_log.py "$O/ipsw_dl" "$O/work"

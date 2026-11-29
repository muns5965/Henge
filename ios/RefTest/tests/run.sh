#!/bin/bash
# Host test of the plain-C import/export core of the iPad Reference Test (Core/rt_bundle.c). Needs gcc, zlib headers, a JDK and python3. Usage: ios/RefTest/tests/run.sh <work dir>
set -eu
cd "$(dirname "$0")/../../.."
OUT=${1:?work dir}; rm -rf "$OUT"; mkdir -p "$OUT/fd/g7_aircapture" "$OUT/cls"
X=android/app/src/g7exec/java/dev/muns/hengeprobe; J=android/app/src/main/java/dev/muns/hengeprobe
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java:android/app/src/main/java -d "$OUT/cls" $X/G7AirCaptureExport.java $X/G7ExecDumpExport.java \
  $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java ios/RefTest/tests/MakeFixture.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2> "$OUT/javac.log" \
  || { echo "FAILED javac"; head -20 "$OUT/javac.log"; exit 1; }
ZIP=$(java -cp "$OUT/cls" dev.muns.hengeprobe.MakeFixture "$OUT/fd")
${CC:-gcc} -std=gnu11 -Wall -Wextra -Wno-unused-parameter ${SAN--fsanitize=address,undefined} -g -o "$OUT/test_bundle" ios/RefTest/tests/test_bundle.c ios/RefTest/Core/rt_bundle.c -lz
"$OUT/test_bundle" "$ZIP" "$OUT/out.png" "$OUT/out.zip"
# independent readers of what the C writers produced
python3 -I - "$OUT/out.zip" "$OUT/out.png" <<'PY'
import sys, zipfile, zlib, struct
z = zipfile.ZipFile(sys.argv[1]); assert z.testzip() is None
assert sorted(z.namelist()) == ["b0/frame.rgba", "empty.txt", "summary.json"], z.namelist()
assert z.read("summary.json") == b"{}"
d = open(sys.argv[2], "rb").read(); assert d[:8] == b"\x89PNG\r\n\x1a\n"
pos = 8; idat = b""; w = h = 0
while pos < len(d):
    ln, = struct.unpack(">I", d[pos:pos+4]); t = d[pos+4:pos+8]; body = d[pos+8:pos+8+ln]
    assert zlib.crc32(t + body) == struct.unpack(">I", d[pos+8+ln:pos+12+ln])[0]
    if t == b"IHDR": w, h = struct.unpack(">II", body[:8])
    if t == b"IDAT": idat += body
    pos += 12 + ln
raw = zlib.decompress(idat); assert (w, h) == (4, 4) and len(raw) == 4 * (1 + 16)
assert raw[1:5] == bytes([200, 100, 0, 255]), raw[1:5]   # BGRA (0,100,200,255) -> RGBA (200,100,0,255)
print("PASS python zipfile + PNG decode agree with the C writers")
PY

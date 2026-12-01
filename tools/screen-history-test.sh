#!/bin/bash
# host/screen_history.h: unit test + the written PNG is decoded with Python (signature, every chunk CRC, zlib stream, pixels). Usage: tools/screen-history-test.sh <dir>
set -u
cd "$(dirname "$0")/.."
OUT=${1:?dir}; rm -rf "$OUT"; mkdir -p "$OUT"
CC=${CC:-gcc}
$CC -std=gnu11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -Ihost tests/test_screen_history.c -o "$OUT/t" || { echo "FAIL build"; exit 1; }
"$OUT/t" "$OUT" || { echo "FAIL unit test"; exit 1; }
python3 -I - "$OUT/sh_test.png" <<'P' || { echo "FAIL png decode"; exit 1; }
import sys, zlib, struct
d = open(sys.argv[1], "rb").read()
assert d[:8] == b"\x89PNG\r\n\x1a\n", "signature"
i = 8; idat = b""; w = h = 0; seen = []
while i < len(d):
    n, t = struct.unpack(">I4s", d[i:i+8]); body = d[i+8:i+8+n]; crc = struct.unpack(">I", d[i+8+n:i+12+n])[0]
    assert zlib.crc32(t + body) & 0xffffffff == crc, "crc of " + t.decode()
    seen.append(t)
    if t == b"IHDR": w, h = struct.unpack(">II", body[:8]); assert body[8:10] == b"\x08\x02"
    if t == b"IDAT": idat += body
    i += 12 + n
assert seen == [b"IHDR", b"IDAT", b"IEND"], seen
raw = zlib.decompress(idat)
assert (w, h) == (480, 270) and len(raw) == h * (1 + w * 3), (w, h, len(raw))
for y in (0, 100, 269):
    row = raw[y*(1+w*3):(y+1)*(1+w*3)]; assert row[0] == 0
    for x in (0, 7, 479): assert row[1+3*x:4+3*x] == bytes([x & 255, y & 255, (x ^ y) & 255]), (x, y)
print("PASS png decodes: 480x270, crc ok, pixels ok")
P
echo "SCREEN HISTORY TEST OK"

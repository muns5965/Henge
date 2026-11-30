#!/bin/bash
# Host test for tools/g7-nvram-dump.py on a SYNTHETIC aux fixture (no guest, no device files). Needs python3 only.
# Usage: tools/g7-nvram-dump-test.sh   (temp dir is removed on exit)
set -u
cd "$(dirname "$0")/.."
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
fail=0; ok() { echo "ok   $1"; }; bad() { echo "FAIL $1"; fail=1; }
python3 -I - "$T" <<'PY'
import sys, zlib
T = sys.argv[1]
def add(a, b):
    s = a + b
    return (s & 0xFF) + 1 if s > 0xFF else s
def hdr(sig, name, units, order="little"):
    n = name.encode().ljust(12, b"\0"); c = 0
    for b in n: c = add(c, b)
    c = add(c, sig); c = add(c, units & 0xFF); c = add(c, units >> 8)
    return bytes([sig, c]) + units.to_bytes(2, order) + n
def section(name, sig, units, ents, order="little"):
    body = b"".join(k + b"=" + v + b"\0" for k, v in ents)
    s = hdr(sig, name, units, order) + body
    return s + b"\0" * (units * 16 - len(s))
def part(gen, common, system, order="little", badadler=False):
    cu, su = 0x40, 0x80
    secs = section("common", 0x70, cu, common, order) + section("system", 0x70, su, system, order)
    body = gen.to_bytes(4, "little") + b"\0" * 8 + secs
    ad = zlib.adler32(body) & 0xFFFFFFFF
    if badadler: ad ^= 1
    return hdr(0x5A, "nvram", 2, order) + ad.to_bytes(4, "little") + body
GUEST = 0xA00000; HIDDEN = 16384
img = bytearray(HIDDEN + 0xC00000)          # zero-filled aux with metadata prefix
img[:8] = b"AUXMETA!"
p1 = part(5, [(b"fixture-common-var", b"c1")], [(b"auto-boot", b"true"), (b"fixture-sys-a", b"xyz")])
p2 = part(6, [(b"fixture-common-var", b"c2")], [(b"auto-boot", b"false"), (b"fixture-esc", b"a\xff\x83b"), (b"fixture-sys-a", b"xyz")])
img[HIDDEN + GUEST: HIDDEN + GUEST + len(p1)] = p1
img[HIDDEN + GUEST + 0x10000: HIDDEN + GUEST + 0x10000 + len(p2)] = p2
open(T + "/aux.img", "wb").write(img)
open(T + "/raw.bin", "wb").write(img[HIDDEN + GUEST: HIDDEN + GUEST + 0x20000])
img2 = bytearray(img); q = part(7, [], [(b"x", b"y")], badadler=True)
img2[HIDDEN + GUEST: HIDDEN + GUEST + len(q)] = q; img2[HIDDEN + GUEST + 0x10000: HIDDEN + GUEST + 0x10000 + len(q)] = b"\0" * len(q)
open(T + "/badadler.img", "wb").write(img2)
open(T + "/empty.img", "wb").write(bytes(HIDDEN + 0xC00000))
b = bytearray(HIDDEN + 0xC00000); q = part(3, [], [(b"be-var", b"1")], order="big"); b[HIDDEN + GUEST: HIDDEN + GUEST + len(q)] = q
open(T + "/big.img", "wb").write(b)
PY
D="python3 -I tools/g7-nvram-dump.py"
sha0=$(sha256sum "$T/aux.img" | cut -d' ' -f1); chmod 444 "$T/aux.img"; touch -d '2020-01-01 00:00:00' "$T/aux.img"; mt0=$(stat -c %Y "$T/aux.img")
out=$($D "$T/aux.img" 2>&1); rc=$?
[ $rc -eq 0 ] && ok "valid fixture exit 0" || bad "valid fixture exit $rc"
echo "$out" | grep -q 'generation=6 adler=ok  ACTIVE' && ok "higher generation (6) is ACTIVE" || bad "active partition"
echo "$out" | grep -q 'generation=5 adler=ok$' && ok "generation 5 listed, not active" || bad "gen5 listing"
echo "$out" | grep -q 'header=5a820200' && ok "partition header bytes 5a820200 shown" || bad "header bytes"
echo "$out" | grep -q "auto-boot = \"false\" (5 bytes)" && ok "plain name=value entry of the active partition" || bad "auto-boot entry"
echo "$out" | grep -qF 'fixture-esc = "a\xff\xff\xffb" (5 bytes)' && ok "0xFF escape (0x83 = three 0xFF) unescaped to 3 0xFF bytes" || bad "escape entry"
echo "$out" | grep -q "section 'system' .*size=2048 bytes" && ok "section sizes taken from the headers" || bad "section size"
$D "$T/raw.bin" --raw >/dev/null 2>&1 && ok "--raw region file" || bad "--raw"
$D "$T/aux.img" --json | python3 -I -c 'import json,sys; d=json.load(sys.stdin); a=[p for p in d["partitions"] if p["active"]]; assert len(a)==1 and a[0]["generation"]==6' && ok "--json" || bad "--json"
out=$($D "$T/badadler.img" 2>&1); rc=$?
[ $rc -eq 2 ] && echo "$out" | grep -q 'Adler-32 mismatch' && ok "bad Adler-32 reported, exit 2" || bad "bad adler (rc=$rc)"
out=$($D "$T/empty.img" 2>&1); rc=$?
[ $rc -eq 2 ] && echo "$out" | grep -q 'NO valid' && ok "empty region: no partition, exit 2" || bad "empty (rc=$rc)"
out=$($D "$T/big.img" 2>&1); echo "$out" | grep -q 'byte_order=big' && echo "$out" | grep -q 'NOTE: only the BIG' && ok "big-endian fallback is flagged as unconfirmed" || bad "big-endian"
$D "$T/nonexistent" >/dev/null 2>&1; [ $? -eq 1 ] && ok "missing file exit 1" || bad "missing file"
# never writes: bytes, mode, mtime unchanged; directory has no new files; source has no write-mode open
[ "$(sha256sum "$T/aux.img" | cut -d' ' -f1)" = "$sha0" ] && [ "$(stat -c %Y "$T/aux.img")" = "$mt0" ] && ok "image sha256 and mtime unchanged (read-only 0444 file readable)" || bad "image changed"
[ "$(ls "$T" | wc -l)" = 5 ] && ok "no extra files created" || bad "extra files"
grep -nE "open\([^)]*['\"][wax+]b?['\"]|O_WRONLY|O_RDWR|O_CREAT|mmap|os\.(remove|rename|unlink)|shutil" tools/g7-nvram-dump.py && bad "write-capable call in the tool" || ok "tool source has no write-capable call"
[ $fail -eq 0 ] && echo "ALL PASS" || { echo "SOME FAILED"; exit 1; }

#!/bin/bash
# Equivalence of the pure-Swift port (App/RTCoreSwift.swift) with the C core (Core/rt_s3.c, Core/rt_bundle.c): both dump the same text (sha256, all 65536 half->double values, double->half
# incl. round-half-even midpoints, neighbours, subnormal/normal boundaries, overflow, underflow, +-0, NaN, inf and 20000 random values, comparison/tolerance, every expected-value derivation of the
# 265 stage 3 cases, rasteriser coverage, manifest JSON, ZIP writer) and the texts must be identical. The ZIPs are compared by extracted content (the Swift writer stores, the C writer deflates).
# Needs swiftc, clang, zlib, python3, unzip. There is no swiftc on the Linux development host: this runs in the macOS CI workflow (build-reftest-swiftpm.yml).
# Usage: ios/RefTest/tests/run_equiv.sh <work dir>
set -eu
cd "$(dirname "$0")/../../.."
W=${1:?work dir}; rm -rf "$W"; mkdir -p "$W/sw"
T=ios/RefTest/tests
${CC:-clang} -std=gnu11 -O1 -Wall -Wextra -Wno-unused-parameter -o "$W/dump_c" $T/dump_core.c ios/RefTest/Core/rt_s3.c ios/RefTest/Core/rt_bundle.c -lz -lm
cp $T/dump_core.swift "$W/sw/main.swift"
${SWIFTC:-swiftc} -O -swift-version 5 -D REFTEST_SWIFTPM -o "$W/dump_swift" "$W/sw/main.swift" ios/RefTest/App/RTCoreSwift.swift
"$W/dump_c" "$W/c.zip" > "$W/c.txt"
"$W/dump_swift" "$W/swift.zip" > "$W/swift.txt"
n=$(wc -l < "$W/c.txt")
if cmp -s "$W/c.txt" "$W/swift.txt"; then echo "PASS C and Swift dumps are identical ($n lines)"; else echo "FAIL dumps differ (first differences):"; diff "$W/c.txt" "$W/swift.txt" | head -20 | cut -c1-300; exit 1; fi
unzip -tq "$W/c.zip"; unzip -tq "$W/swift.zip"
python3 -I - "$W" <<'PY'
import sys, zipfile, hashlib, struct, json, re
w = sys.argv[1]; txt = open(w + "/c.txt").read().split("\n")
# independent readers of the dump
n = 0
for l in txt:
    t = l.split()
    if t and t[0] == "sha":
        ln = int(t[1]); assert hashlib.sha256(bytes((i * 7 + 3) & 255 for i in range(ln))).hexdigest() == t[2], ln; n += 1
print("PASS python hashlib agrees on", n, "sha256 lengths")
n = 0
for l in txt:
    t = l.split()
    if t and t[0] == "f16to":
        h = int(t[1], 16); v = struct.unpack("<e", struct.pack("<H", h))[0]
        if v != v: assert t[2] == "nan"
        else: assert struct.unpack("<Q", struct.pack("<d", v))[0] == int(t[2], 16), t
        n += 1
print("PASS python struct 'e' agrees with all", n, "half->double values")
n = 0
for l in txt:
    t = l.split()
    if t and t[0] == "f16from" and t[1] != "nan":
        d = struct.unpack("<d", struct.pack("<Q", int(t[1], 16)))[0]
        if d != d: continue
        try: exp = struct.unpack("<H", struct.pack("<e", d))[0]
        except OverflowError: exp = 0x7c00 if d > 0 else 0xfc00
        # python raises only beyond the half range; inside it the result must match round-half-even exactly
        assert int(t[2], 16) == exp, (t, hex(exp)); n += 1
print("PASS python struct 'e' agrees on", n, "double->half conversions (overflow handled as inf)")
pl = [l.split() for l in txt if l.startswith("plan ")][0]; print("planned stage 3 cases and raw bytes (identical in both dumps):", pl[1], pl[2])
# manifest: parses, counts
a = "\n".join(txt); m = a.split("MANIFEST-BEGIN\n")[1].split("MANIFEST-END")[0]; j = json.loads(m)
assert j["totals"]["cases"] == 11 and j["totals"]["skipped"] == 1 and len(j["cases"]) == 11, j["totals"]
assert j["capability"]["device_name"].startswith('Test "Pad"') and j["capability"]["family_apple9"] is False
json.loads(a.split("CAP-BEGIN\n")[1].split("CAP-END")[0])
print("PASS manifest JSON parses (11 cases, 1 skipped)")
# zips: same members, same content, crc ok, content equals the generator
names = ["stage3/t%d/file-%d.bin" % (i, i) for i in range(5)] + ["ok-name_1.txt"]
sizes = [0, 1, 100, 65536, 100000]
exp = {names[i]: bytes((j * 31 + i * 7 + 5) & 255 for j in range(sizes[i])) for i in range(5)}; exp["ok-name_1.txt"] = bytes(range(1, 11))
got = {}
for k in ("c", "swift"):
    z = zipfile.ZipFile("%s/%s.zip" % (w, k)); assert z.testzip() is None
    assert sorted(z.namelist()) == sorted(names), (k, z.namelist())
    got[k] = {n: z.read(n) for n in z.namelist()}
    assert got[k] == exp, k
    print("PASS %s.zip: %d entries, crc ok, contents equal the inputs, methods %s" % (k, len(z.namelist()), sorted({i.compress_type for i in z.infolist()})))
assert got["c"] == got["swift"]
print("PASS extracted contents of the C zip and the Swift zip are equal")
PY
echo "ALL EQUIVALENCE CHECKS PASSED"

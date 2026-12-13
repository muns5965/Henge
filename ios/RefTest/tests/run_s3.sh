#!/bin/bash
# Host test of Core/rt_s3.c (stage 3 plain-C part: SHA-256, half floats, comparison, expected-value derivations, manifest/hashes/ZIP, size budget). Needs gcc or clang and python3.
# Usage: ios/RefTest/tests/run_s3.sh <work dir>
set -eu
cd "$(dirname "$0")/../../.."
OUT=${1:?work dir}; rm -rf "$OUT"; mkdir -p "$OUT"
${CC:-gcc} -std=gnu11 -Wall -Wextra -Wno-unused-parameter ${SAN--fsanitize=address,undefined} -g -o "$OUT/test_s3" ios/RefTest/tests/test_s3.c ios/RefTest/Core/rt_s3.c ios/RefTest/Core/rt_bundle.c -lz -lm
"$OUT/test_s3" "$OUT"
# independent readers (python hashlib/struct/zipfile/json) of what the C code produced
python3 -I - "$OUT" <<'PY'
import sys, os, zipfile, json, hashlib, struct
d = sys.argv[1]
n = 0
for line in open(os.path.join(d, "sha_cases.txt")):
    ln, h = line.split(); ln = int(ln)
    assert hashlib.sha256(bytes((i * 7 + 3) & 255 for i in range(ln))).hexdigest() == h, ln
    n += 1
print("PASS python hashlib agrees with C sha256 on", n, "lengths")
n = 0
for line in open(os.path.join(d, "f16.txt")):
    a, b = line.split(); v = float.fromhex(a)
    exp = 0x7c00 if abs(v) >= 65520.0 else struct.unpack("<H", struct.pack("<e", v))[0]   # python raises instead of returning inf
    assert exp == int(b), (a, b)
    n += 1
print("PASS python struct 'e' (IEEE half, round-to-nearest-even) agrees with C on", n, "values")
# coverage: independent rectangle rule (left/top inclusive, right/bottom exclusive) for single axis-aligned quads
n = 0
for line in open(os.path.join(d, "cov.txt")):
    t = line.split(); idx = int(t[0]); name = t[1]
    vp = [float.fromhex(x) for x in t[2:6]]; hs = int(t[6]); sc = [int(x) for x in t[7:11]]; nv = int(t[11])
    vs = [float.fromhex(x) for x in t[12:12 + nv * 2]]; bm = bytes.fromhex(t[12 + nv * 2])
    if nv % 6 != 0 or name.startswith("tie-diag"): continue
    want = bytearray(256)
    for q in range(nv // 6):
        xs = [vs[(q * 6 + k) * 2] for k in range(6)]; ys = [vs[(q * 6 + k) * 2 + 1] for k in range(6)]
        nx0, nx1, ny0, ny1 = min(xs), max(xs), min(ys), max(ys)
        sx0 = vp[0] + (nx0 + 1) / 2 * vp[2]; sx1 = vp[0] + (nx1 + 1) / 2 * vp[2]
        sy0 = vp[1] + (1 - ny1) / 2 * vp[3]; sy1 = vp[1] + (1 - ny0) / 2 * vp[3]
        for y in range(16):
            for x in range(16):
                if hs and not (sc[0] <= x < sc[0] + sc[2] and sc[1] <= y < sc[1] + sc[3]): continue
                if sx0 <= x + .5 < sx1 and sy0 <= y + .5 < sy1: want[y * 16 + x] = 255
    assert bytes(want) == bm, (idx, name)
    n += 1
print("PASS independent rectangle rule agrees with the C rasteriser on", n, "quad cases")
v = 1
for i in range(64): v = (v * 3 + i + 1) & 0xffffffff
a, c = open(os.path.join(d, "fbf.txt")).read().split()
assert int(a) == v
v = 1
for i in range(64): v = (v * 3 + i + 1 + 7) & 0xffffffff
assert int(c) == v
print("PASS python recurrence agrees with the fb-fetch expected values")
z = zipfile.ZipFile(os.path.join(d, "sim.zip")); assert z.testzip() is None
man = json.loads(z.read("stage3/manifest.json")); cap = json.loads(z.read("stage3/capability.json")); hs = z.read("stage3/hashes.txt").decode()
assert cap["device_name"] == 'Test "GPU" \\ 1' and cap["supports_apple7"] is True
hl = dict((l.split("  ", 1)[1], l.split("  ", 1)[0]) for l in hs.strip().split("\n"))
seen = set(); nsk = 0
for c in man["cases"]:
    assert c["class"] in ("documented", "observed-hardware", "undefined"); assert c["id"] not in seen; seen.add(c["id"])
    if c["skipped"]: nsk += 1; assert "reason" in c and "\n" in c["reason"]; continue
    data = z.read(c["file"]); assert len(data) == c["bytes"]; assert hashlib.sha256(data).hexdigest() == c["sha256"] == hl[c["file"]]
    if c["class"] == "undefined": assert c["expected_sha256"] is None and c["verdict"] == "not-compared" and c["normative"] is False
    if c["verdict"] != "not-compared": assert c["expected_sha256"] is not None
    assert c["normative"] == (c["class"] == "documented" and c["verdict"] != "not-compared")
t = man["totals"]; assert t["cases"] == len(man["cases"]) and t["skipped"] == nsk
assert t["class_documented"] + t["class_observed"] + t["class_undefined"] == t["cases"]
assert man["harness"]["case_total"] == 999 and man["compiles"][0]["options"].startswith("fastMathEnabled=false")
assert len(hl) == len(man["cases"]) - nsk
print("PASS python json/zipfile/hashlib: manifest consistent with the ZIP (%d cases, %d skipped, %d bytes)" % (len(man["cases"]), nsk, os.path.getsize(os.path.join(d, "sim.zip"))))
PY
echo "ALL HOST CHECKS PASSED (stage 3 plain-C part only; Swift/Metal code is NOT compiled or run here)"

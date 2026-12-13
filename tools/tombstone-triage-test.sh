#!/bin/bash
# tools/tombstone-triage.py against SYNTHETIC tombstones built here by a small protobuf encoder (field numbers from AOSP system/core/debuggerd/proto/tombstone.proto).
# NOT a real tombstone: this shows the decoder and the report logic work on well-formed input of that shape, nothing about what a device writes. Usage: tools/tombstone-triage-test.sh [work dir]
set -u
cd "$(dirname "$0")/.."
W=${1:-$(mktemp -d)}; mkdir -p "$W"
fail=0; ok() { echo "PASS $1"; }; bad() { echo "FAIL $1"; fail=$((fail+1)); }
cat > "$W/mk.py" <<'EOP'
import struct, sys
def vi(n):
    o = bytearray()
    while True:
        b = n & 0x7f; n >>= 7
        if n: o.append(b | 0x80)
        else: o.append(b); return bytes(o)
def tag(f, w): return vi(f << 3 | w)
def u(f, n): return tag(f, 0) + vi(n)
def s(f, x): x = x.encode() if isinstance(x, str) else x; return tag(f, 2) + vi(len(x)) + x
def m(f, b): return tag(f, 2) + vi(len(b)) + b
def reg(n, v): return m(3, s(1, n) + u(2, v))
def frame(rel, pc, fn, off, file, bid): return m(4, u(1, rel) + u(2, pc) + s(4, fn) + u(5, off) + s(6, file) + s(8, bid))
def dump(regname, mapping, begin, mem): return m(5, s(1, regname) + s(2, mapping) + u(3, begin) + s(4, mem))
def mapping(b, e, off, r, w, x, name, bid, bias): return m(17, u(1, b) + u(2, e) + u(3, off) + u(4, r) + u(5, w) + u(6, x) + s(7, name) + s(8, bid) + u(9, bias))
def tomb(sig, pc, word, mp, frames):
    thread = u(1, 7184) + s(2, "g7_runner") + reg("x28", 0x7a00001000) + reg("pc", pc) + reg("sp", 0x7ff0000000) + reg("lr", 0x7a00002000) + frames + dump("pc", mp[6], pc - 32, bytes(32) + struct.pack("<I", word) + bytes(28))
    b = u(1, 1) + s(2, "fp") + u(5, 7184) + u(6, 7184) + s(9, "/data/app/x/lib/arm64/runner-lib.so --dir /secret/dir") + u(20, 106)
    b += m(10, u(1, 4) + s(2, "SIGILL") + u(3, sig) + s(4, "ILL_ILLOPC") + u(8, 1) + u(9, pc))
    b += m(16, u(1, 7184) + m(2, thread))
    b += mapping(*mp[:6], mp[6], mp[7], mp[8])
    b += u(99, 5) + s(98, "unknown fields are skipped")
    return b
which = sys.argv[1]
if which == "jit":      # pc in the JIT memfd, word = CFINV (0xd500401f)
    mp = (0x7b00000000, 0x7b04000000, 0, 1, 0, 1, "/memfd:henge-jit (deleted)", "", 0)
    open(sys.argv[2], "wb").write(tomb(1, 0x7b00123450, 0xd500401f, mp, frame(0, 0x7b00123450, "", 0, "/memfd:henge-jit (deleted)", "")))
elif which == "fjcvtzs":   # pc in the JIT memfd, word = FJCVTZS w0, d0 (0x1e7e0000)
    mp = (0x7b00000000, 0x7b04000000, 0, 1, 0, 1, "/memfd:henge-jit (deleted)", "", 0)
    open(sys.argv[2], "wb").write(tomb(1, 0x7b00123450, 0x1e7e0000, mp, frame(0, 0x7b00123450, "", 0, "/memfd:henge-jit (deleted)", "")))
elif which == "lib":    # pc in the runner library, word = a plain NOP
    mp = (0x7a00000000, 0x7a00800000, 0, 1, 0, 1, "/data/app/x/lib/arm64/runner-lib.so", "0123456789abcdef0123456789abcdef01234567", 0x7a00000000)
    open(sys.argv[2], "wb").write(tomb(1, 0x7a00123450, 0xd503201f, mp, frame(0x123450, 0x7a00123450, "hv_fp_enter", 8, "/data/app/x/lib/arm64/runner-lib.so", "0123456789abcdef0123456789abcdef01234567")))
EOP
python3 -I "$W/mk.py" jit "$W/jit.pb" && python3 -I "$W/mk.py" fjcvtzs "$W/fj.pb" && python3 -I "$W/mk.py" lib "$W/lib.pb" || { echo "FAIL building synthetic tombstones"; exit 1; }
o=$(python3 -I tools/tombstone-triage.py "$W/jit.pb"); rc=$?
[ $rc = 0 ] && ok "jit: exit 0" || bad "jit: exit $rc"
echo "$o" | grep -q "signal: 4 SIGILL   code: 1 ILL_ILLOPC" && ok "jit: signal and code" || bad "jit: signal and code"
echo "$o" | grep -q "fault address: 0x7b00123450" && ok "jit: fault address" || bad "jit: fault address"
echo "$o" | grep -q "pc is in: /memfd:henge-jit (deleted)  r-x" && echo "$o" | grep -q "JIT region" && ok "jit: pc in the JIT region is recognised" || bad "jit: pc in the JIT region"
echo "$o" | grep -q "instruction word at pc: 0xd500401f" && ok "jit: instruction word read from the dump" || bad "jit: instruction word"
if command -v llvm-mc > /dev/null; then
  echo "$o" | grep -q "Armv8.2-A set.*generic system-register form" && echo "$o" | grep -q "Armv8.5-A+ set.*: cfinv" && ok "jit: CFINV only a generic placeholder for v8.2 (flagged), cfinv for the full set (llvm-mc)" || { bad "jit: llvm-mc judgement"; echo "$o"; }
else echo "SKIP llvm-mc not installed"; fi
echo "$o" | grep -q "x28: 0x7a00001000" && ok "jit: x28 (HvCpu pointer) shown" || bad "jit: x28"
echo "$o" | grep -q "secret" && bad "jit: the command line leaked" || ok "jit: only the program name of the command line is printed"
if command -v llvm-mc > /dev/null; then
  o=$(python3 -I tools/tombstone-triage.py "$W/fj.pb")
  echo "$o" | grep -q "Armv8.2-A set.*: <invalid under this set>" && echo "$o" | grep -q "Armv8.5-A+ set.*: fjcvtzs.w0, d0" && ok "fjcvtzs: invalid for v8.2, valid for the full set (llvm-mc)" || { bad "fjcvtzs judgement"; echo "$o"; }
fi
o=$(python3 -I tools/tombstone-triage.py --lib-name runner-lib "$W/lib.pb"); rc=$?
echo "$o" | grep -q "runner library build id: 0123456789abcdef0123456789abcdef01234567" && ok "lib: build id" || bad "lib: build id"
echo "$o" | grep -q "llvm-objdump -d --start-address=0x123430 --stop-address=0x123470" && ok "lib: objdump command with the library-relative address" || bad "lib: objdump command"
echo "$o" | grep -q "hv_fp_enter+8" && ok "lib: backtrace frame with symbol" || bad "lib: backtrace frame"
head -c 40 "$W/jit.pb" > "$W/cut.pb"
o=$(python3 -I tools/tombstone-triage.py "$W/cut.pb"); rc=$?
{ [ $rc = 3 ] || [ $rc = 4 ]; } && ok "truncated file: reported, no traceback (exit $rc)" || bad "truncated file (exit $rc)"
echo "$o" | grep -q Traceback && bad "traceback on truncated input" || ok "no traceback"
head -c 3000 /dev/urandom > "$W/rnd.pb"
python3 -I tools/tombstone-triage.py "$W/rnd.pb" > "$W/rnd.out" 2>&1; rc=$?
grep -q Traceback "$W/rnd.out" && bad "traceback on random input" || ok "random input: no traceback (exit $rc)"
cat > "$W/t.txt" <<'EOT'
*** *** *** *** *** *** *** *** *** *** *** *** *** *** *** ***
Build fingerprint: 'x'
ABI: 'arm64'
pid: 7184, tid: 7184, name: g7_runner  >>> /data/app/x/lib/arm64/runner-lib.so <<<
signal 4 (SIGILL), code 1 (ILL_ILLOPC), fault addr 0x7b00123450
    x28  0000007a00001000  x29  0000000000000000  lr  0000007a00002000
    sp   0000007ff0000000  pc  0000007b00123450  pst 0000000000000000
backtrace:
      #00 pc 0000000000123450  /data/app/x/lib/arm64/runner-lib.so (hv_fp_enter+8) (BuildId: 0123456789abcdef0123456789abcdef01234567)
EOT
o=$(python3 -I tools/tombstone-triage.py "$W/t.txt")
echo "$o" | grep -q "signal: 4 SIGILL" && echo "$o" | grep -q "pc: 0x7b00123450" && echo "$o" | grep -q "hv_fp_enter+8" && ok "text tombstone: signal, pc, frame" || { bad "text tombstone"; echo "$o"; }
echo "triage test done: $fail failure(s) (synthetic input only)"
[ $fail = 0 ]

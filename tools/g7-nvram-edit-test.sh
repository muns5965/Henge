#!/bin/bash
# Host test for tools/g7-nvram-edit.py (and its Java twin G7NvramWrite) on a SYNTHETIC aux fixture: read -> write copy -> read again, other variables kept, source unchanged,
# Python output byte-identical to the Java output for the same edit. Needs python3 and javac/java (the Java part is skipped with a note when javac is missing).
# Usage: tools/g7-nvram-edit-test.sh   (temp dir is removed on exit; no device file, no clone is touched)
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
def hdr(sig, name, units):
    n = name.encode().ljust(12, b"\0"); c = 0
    for b in n: c = add(c, b)
    c = add(c, sig); c = add(c, units & 0xFF); c = add(c, units >> 8)
    return bytes([sig, c]) + units.to_bytes(2, "little") + n
def section(name, units, ents):
    s = hdr(0x70, name, units) + b"".join(k + b"=" + v + b"\0" for k, v in ents)
    return s + b"\0" * (units * 16 - len(s))
def part(gen, common, system):
    body = gen.to_bytes(4, "little") + b"\0" * 8 + section("common", 0x40, common) + section("system", 0x80, system)
    return hdr(0x5A, "nvram", 2) + (zlib.adler32(body) & 0xFFFFFFFF).to_bytes(4, "little") + body
G = 0xA00000; H = 16384
img = bytearray(H + 0xC00000); img[:8] = b"AUXMETA!"
img[H+G+0x400000:H+G+0x400010] = b"NOT-NVRAM-DATA!!"       # data after the region must stay
p5 = part(5, [(b"fixture-common-var", b"c1")], [(b"auto-boot", b"true"), (b"fixture-sys-a", b"xyz")])
p6 = part(6, [(b"fixture-common-var", b"c2")], [(b"auto-boot", b"false"), (b"fixture-esc", b"a\xff\x83b\xff\x02"), (b"fixture-sys-a", b"xyz")])
img[H+G:H+G+len(p5)] = p5; img[H+G+0x10000:H+G+0x10000+len(p6)] = p6
open(T + "/aux2.img", "wb").write(img)
one = bytearray(img); one[H+G:H+G+0x20000] = b"\0" * 0x20000; one[H+G:H+G+len(p6)] = p6
open(T + "/aux1.img", "wb").write(one)
open(T + "/empty.img", "wb").write(bytes(H + 0xC00000))
PY
E="python3 -I tools/g7-nvram-edit.py"; D="python3 -I tools/g7-nvram-dump.py"
sha0=$(sha256sum "$T/aux2.img" | cut -d' ' -f1); chmod 444 "$T/aux2.img"
out=$($E "$T/aux2.img" --out "$T/o1.img" --set 'system:auto-boot=true' 2>&1); rc=$?
[ $rc -eq 0 ] && echo "$out" | grep -q 'generation 7 (bank flip)' && ok "set on existing variable: exit 0, generation 7, bank flip" || bad "set (rc=$rc: $out)"
[ "$(sha256sum "$T/aux2.img" | cut -d' ' -f1)" = "$sha0" ] && ok "source image unchanged" || bad "source changed"
d=$($D "$T/o1.img" 2>&1); rc=$?
[ $rc -eq 0 ] && echo "$d" | grep -q 'generation=7 adler=ok  ACTIVE' && echo "$d" | grep -q 'auto-boot = "true"' && ok "re-read: new generation active, Adler ok, new value" || bad "re-read ($d)"
echo "$d" | grep -q 'generation=6 adler=ok$' && ok "old active partition kept as the other bank" || bad "old bank"
echo "$d" | grep -qF 'fixture-esc = "a\xff\xff\xffb\x00\x00" (7 bytes)' && echo "$d" | grep -q 'fixture-common-var = "c2"' && echo "$d" | grep -q 'fixture-sys-a = "xyz"' && ok "other variables preserved (escape entry too)" || bad "others"
cmp -n 16 <(dd if="$T/aux2.img" bs=1 count=16 2>/dev/null) <(dd if="$T/o1.img" bs=1 count=16 2>/dev/null) && cmp -s <(tail -c +$((16384+0xa00000+0x100000+1)) "$T/aux2.img") <(tail -c +$((16384+0xa00000+0x100000+1)) "$T/o1.img") && ok "bytes outside the NVRAM region identical" || bad "outside bytes"
$E "$T/aux2.img" --out "$T/o1.img" --set 'a=b' >/dev/null 2>&1; [ $? -eq 1 ] && ok "existing --out refused" || bad "overwrite"
$E "$T/aux2.img" --out "$T/o2.img" --set 'newvar=0x01000000ff' >/dev/null 2>&1 && $D "$T/o2.img" | grep -qF 'newvar = "\x01\x00\x00\x00\xff" (5 bytes)' && ok "0x<hex> binary value, appended, escape round trip" || bad "hex value"
$E "$T/aux2.img" --out "$T/o3.img" --delete 'system:fixture-sys-a' >/dev/null 2>&1  && python3 -I -c 'import json,sys; d=json.load(sys.stdin); a=[p for p in d["partitions"] if p["active"]][0]; n=[e["name"] for s in a["sections"] for e in s["entries"]]; assert "fixture-sys-a" not in n and "auto-boot" in n' < <($D "$T/o3.img" --json) && ok "--delete (active partition: only that variable removed)" || bad "delete"
$E "$T/aux2.img" --out "$T/o4.img" --delete 'system:nope' >/dev/null 2>&1; [ $? -eq 2 ] && [ ! -e "$T/o4.img" ] && ok "delete of a missing variable refused, no output file" || bad "delete missing"
$E "$T/aux2.img" --out "$T/o5.img" --set "system:big=$(head -c 3000 /dev/zero | tr '\0' x)" >/dev/null 2>&1; [ $? -eq 2 ] && [ ! -e "$T/o5.img" ] && ok "value that does not fit refused, no output file" || bad "overflow"
$E "$T/empty.img" --out "$T/o6.img" --set 'a=b' >/dev/null 2>&1; [ $? -eq 2 ] && [ ! -e "$T/o6.img" ] && ok "image without a valid partition refused" || bad "empty"
$E "$T/aux1.img" --out "$T/o7.img" --set 'x=1' 2>&1 | grep -q 'in place' && $D "$T/o7.img" | grep -q 'generation=7 adler=ok  ACTIVE' && ok "single partition: written in place, generation 7" || bad "in place"
# write twice (the copy is the input of the next edit): generations 7 then 8, still consistent
$E "$T/o1.img" --out "$T/o8.img" --set 'system:auto-boot=false' >/dev/null 2>&1 && $D "$T/o8.img" | grep -q 'generation=8 adler=ok  ACTIVE' && ok "second edit: generation 8, bank flips back" || bad "second edit"
{ [ "$(grep -c 'os.O_EXCL' tools/g7-nvram-edit.py)" = 1 ] && [ "$(grep -cE '"(wb|ab|r\+b|w|a|r\+)"' tools/g7-nvram-edit.py)" = 1 ] && grep -q 'os.fdopen(fd, "wb")' tools/g7-nvram-edit.py; } && ok "the only write-mode handle is the O_EXCL --out (source inspection)" || bad "edit tool has another write-mode open"
# --plan: read-only report of what would be written (names/lengths, no values), creates nothing, agrees with the real edit
ls "$T" | sort > "$T/.before.lst"; sha1=$(sha256sum "$T/aux2.img" | cut -d' ' -f1)
pl=$($E "$T/aux2.img" --plan --set 'system:auto-boot=zz-secret-value' --set 'system:new-var=abc' --delete 'system:fixture-sys-a' 2>&1); rc=$?
ls "$T" | sort > "$T/.after.lst"
[ $rc -eq 0 ] && cmp -s "$T/.before.lst" "$T/.after.lst" && [ "$(sha256sum "$T/aux2.img" | cut -d' ' -f1)" = "$sha1" ] && ok "--plan: exit 0, no file created, image unchanged" || bad "plan side effects (rc=$rc)"
echo "$pl" | grep -q 'bank flip' && echo "$pl" | grep -q 'generation 6 -> 7' && echo "$pl" | grep -qE 'CHANGE  system/auto-boot  length 5 -> 15' && echo "$pl" | grep -qE 'ADD     system/new-var  new length 3' && echo "$pl" | grep -qE 'DELETE  system/fixture-sys-a  old length 3' && echo "$pl" | grep -qE 'same    common/fixture-common-var' && ok "--plan lists CHANGE / ADD / DELETE / same with lengths and the generation step" || bad "plan content ($pl)"
echo "$pl" | grep -q 'zz-secret-value' && bad "plan printed a value" || ok "--plan prints names and lengths, never values"
$E "$T/aux2.img" --plan --out "$T/pp.img" --set a=b >/dev/null 2>&1; r1=$?; $E "$T/aux2.img" --set a=b >/dev/null 2>&1; r2=$?
[ $r1 -eq 1 ] && [ $r2 -eq 1 ] && [ ! -e "$T/pp.img" ] && ok "--plan with --out, or neither: usage error, nothing created" || bad "plan/out exclusivity ($r1 $r2)"
$E "$T/empty.img" --plan --set a=b >/dev/null 2>&1; [ $? -eq 2 ] && ok "--plan on an image without a valid partition: refused (2)" || bad "plan empty"
$E "$T/aux2.img" --plan --set "system:big=$(head -c 3000 /dev/zero | tr '\0' x)" >/dev/null 2>&1; [ $? -eq 2 ] && ok "--plan reports a value that does not fit as refused (2)" || bad "plan overflow"
# --plan --diff: exact differing byte ranges; no side effects
dfp=$($E "$T/aux2.img" --plan --diff --set 'system:auto-boot=true' 2>&1); rc=$?
echo "$dfp" | grep -q '^byte diff (' && echo "$dfp" | grep -qE '^  \+0x10\.\.\+0x[0-9a-f]+ \[0xa00010\] [0-9]+ byte\(s\) old=' && [ $rc -eq 0 ] && ok "--plan --diff prints exact byte ranges with region and guest-aux offsets" || bad "plan diff ($dfp)"
$E "$T/aux2.img" --diff --out "$T/dd.img" --set a=b >/dev/null 2>&1; [ $? -eq 1 ] && [ ! -e "$T/dd.img" ] && ok "--diff without --plan: usage error" || bad "diff without plan"
# BootModeProvider plans: normal = no-op, recovery/auto = UNSUPPORTED with the missing datum, candidates only as explicit offline experiments
bn=$($E "$T/aux2.img" --plan --boot-mode normal 2>&1); rc=$?; [ $rc -eq 0 ] && echo "$bn" | grep -q 'status=CONFIRMED-NOOP' && ok "boot-mode normal: no-op plan, exit 0" || bad "normal ($bn)"
for m in recovery auto; do
  br=$($E "$T/aux2.img" --out "$T/b_$m.img" --boot-mode $m 2>&1); rc=$?
  [ $rc -eq 2 ] && echo "$br" | grep -q 'status=UNSUPPORTED' && echo "$br" | grep -q 'missing datum:' && [ ! -e "$T/b_$m.img" ] && ok "boot-mode $m: UNSUPPORTED, missing datum named, refused (2), no file" || bad "mode $m (rc=$rc $br)"
done
bc=$($E "$T/aux2.img" --plan --diff --boot-mode recovery --candidate intel-recovery-boot-mode 2>&1); rc=$?
[ $rc -eq 0 ] && echo "$bc" | grep -q 'status=EXPERIMENTAL-UNCONFIRMED' && echo "$bc" | grep -q 'ADD     system/recovery-boot-mode  new length 6' && echo "$bc" | grep -q 'launcher still REFUSES' && ok "recovery candidate: EXPERIMENTAL plan + exact diff, still flagged refused at the launcher" || bad "candidate plan ($bc)"
$E "$T/aux2.img" --plan --boot-mode recovery --candidate boot-volume >/dev/null 2>&1; [ $? -eq 1 ] && ok "boot-volume candidate without --candidate-value: usage error" || bad "boot-volume value"
$E "$T/aux2.img" --plan --boot-mode auto --candidate autoboot-off >/dev/null 2>&1; [ $? -eq 1 ] && ok "auto has no candidates" || bad "auto candidate"
bv=$($E "$T/aux2.img" --out "$T/cand.img" --boot-mode recovery --candidate autoboot-off 2>&1); rc=$?
[ $rc -eq 0 ] && $D "$T/cand.img" | grep -q 'auto-boot = "false"' && [ "$(sha256sum "$T/aux2.img" | cut -d' ' -f1)" = "$sha0" ] && ok "candidate applied to an explicit COPY only; source unchanged" || bad "candidate copy ($bv)"
if command -v javac >/dev/null 2>&1; then
  J=android/app/src/g7exec/java; W="$T/j"; mkdir -p "$W"
  if javac -encoding UTF-8 -sourcepath $J:android/app/src/main/java -d "$W" tests/java/G7NvramCrossCheck.java tests/java/dev/muns/hengeprobe/BuildConfig.java >"$W/javac.log" 2>&1; then
    JV="java -cp $W dev.muns.hengeprobe.G7NvramCrossCheck"
    $JV edit "$T/aux2.img" "$T/j1.img" system auto-boot true >/dev/null 2>&1; cmp -s "$T/o1.img" "$T/j1.img" && ok "Java output byte-identical to Python (replace)" || bad "java vs python (replace)"
    $JV edit "$T/aux2.img" "$T/j2.img" system fixture-sys-a -DELETE >/dev/null 2>&1; cmp -s "$T/o3.img" "$T/j2.img" && ok "Java output byte-identical to Python (delete)" || bad "java vs python (delete)"
    $JV edit "$T/aux1.img" "$T/j3.img" system x 1 >/dev/null 2>&1; cmp -s "$T/o7.img" "$T/j3.img" && ok "Java output byte-identical to Python (in place)" || bad "java vs python (in place)"
    $JV bootplan normal > "$T/jp0.txt"; $E "$T/aux2.img" --plan --boot-mode normal > "$T/pp0.txt" 2>&1; cmp -s "$T/jp0.txt" "$T/pp0.txt" && ok "Java boot-mode plan text identical to Python (normal)" || bad "bootplan normal"
    for m in recovery auto; do $JV bootplan $m > "$T/jp.txt"; $E "$T/aux2.img" --plan --boot-mode $m > "$T/pp.txt" 2>/dev/null; cmp -s "$T/jp.txt" "$T/pp.txt" && ok "Java boot-mode plan text identical to Python ($m, unsupported)" || bad "bootplan $m"; done
    for c in intel-recovery-boot-mode autoboot-off; do $JV bootplan recovery $c > "$T/jp.txt"; $E "$T/aux2.img" --plan --boot-mode recovery --candidate $c | sed -n '1,/^  the launcher still/p' > "$T/pp.txt"; cmp -s "$T/jp.txt" "$T/pp.txt" && ok "Java boot-mode plan text identical to Python (candidate $c)" || bad "bootplan $c"; done
    $JV bootplan recovery boot-volume 'AAA:BBB:CCC' > "$T/jp.txt"; $E "$T/aux2.img" --plan --boot-mode recovery --candidate boot-volume --candidate-value 'AAA:BBB:CCC' | sed -n '1,/^  the launcher still/p' > "$T/pp.txt"; cmp -s "$T/jp.txt" "$T/pp.txt" && ok "Java boot-mode plan text identical to Python (candidate boot-volume with value)" || bad "bootplan boot-volume"
    $JV diff "$T/aux2.img" system auto-boot true > "$T/jd.txt"; $E "$T/aux2.img" --plan --diff --set 'system:auto-boot=true' | sed -n '/^byte diff/,$p' > "$T/pd.txt"; [ -s "$T/jd.txt" ] && cmp -s "$T/jd.txt" "$T/pd.txt" && ok "Java byte diff identical to Python (replace)" || bad "diff replace"
    $JV diff "$T/aux1.img" system fixture-sys-a -DELETE > "$T/jd.txt"; $E "$T/aux1.img" --plan --diff --delete 'system:fixture-sys-a' | sed -n '/^byte diff/,$p' > "$T/pd.txt"; [ -s "$T/jd.txt" ] && cmp -s "$T/jd.txt" "$T/pd.txt" && ok "Java byte diff identical to Python (delete, in place)" || bad "diff delete"
    $JV plandiff "$T/aux2.img" recovery intel-recovery-boot-mode > "$T/jd.txt"; $E "$T/aux2.img" --plan --diff --boot-mode recovery --candidate intel-recovery-boot-mode | sed -n '/^byte diff/,$p' > "$T/pd.txt"; [ -s "$T/jd.txt" ] && cmp -s "$T/jd.txt" "$T/pd.txt" && ok "Java dry-run diff of a boot-mode candidate identical to Python" || bad "plandiff"
    $JV dump "$T/o1.img" | head -1 | grep -q 'gen=7 off=0 adler=true' && ok "Java reads the Python-written copy" || bad "java read"
  else bad "javac of the cross-check helper ($(head -3 "$W/javac.log"))"; fi
else echo "skip Java cross-check: javac not found"; fi
[ $fail = 0 ] && echo "OK  g7-nvram-edit-test" || echo "FAILED g7-nvram-edit-test"
exit $fail

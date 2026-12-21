#!/bin/bash
# Host test of the boot-environment export (host/g7_bootenv.h) and its comparer (tools/g7-bootenv-compare.py) on SYNTHETIC fixtures.
# Usage: [CC=cc] tools/g7-bootenv-test.sh <scratch dir (created if missing, must be empty or new)>
# Steps: 1 generate fixtures (tools/g7-bootenv-fixture.py) -> 2 build tests/test_g7_bootenv.c (ASAN/UBSAN when the compiler has them) -> 3 run it (exports of fixture A and B, read-only check, damaged copies)
#        -> 4 check the exports against the generator's expected.json with the Python parser of the comparer (independent of the C code) -> 5 run the comparer A against B and look for the planted differences.
# Proves: the C parser reads what the generator wrote and agrees with Python-computed hashes/checksums. Does NOT prove: that a real macOS/iBoot image parses (both sides share one reading of the format).
set -u
cd "$(dirname "$0")/.."
OUT=${1:?scratch dir}; CC=${CC:-cc}; mkdir -p "$OUT"
[ -z "$(ls -A "$OUT")" ] || { echo "FAIL scratch dir $OUT is not empty"; exit 1; }
fail=0; bad() { echo "FAIL $*"; fail=1; }
python3 -I tools/g7-bootenv-fixture.py "$OUT/fx" || { echo "FAILED fixture generation"; exit 1; }
mkdir -p "$OUT/o"
SAN=""; echo 'int main(void){return 0;}' > "$OUT/s.c"; $CC -fsanitize=address,undefined "$OUT/s.c" -o "$OUT/s" 2>/dev/null && SAN="-fsanitize=address,undefined -fno-sanitize-recover=undefined"
$CC -std=gnu11 -D_GNU_SOURCE -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-unused-result $SAN -Ihost tests/test_g7_bootenv.c -o "$OUT/test_g7_bootenv" 2> "$OUT/build.log" || { echo "FAILED build"; head -40 "$OUT/build.log"; exit 1; }
[ -s "$OUT/build.log" ] && { echo "build warnings:"; head -20 "$OUT/build.log"; }
echo "sanitizers: ${SAN:-none (compiler has no ASAN/UBSAN)}"
"$OUT/test_g7_bootenv" "$OUT/fx" "$OUT/o" || fail=1
python3 -I - "$OUT" <<'PY' || fail=1
import importlib.util, json, sys
out = sys.argv[1]
spec = importlib.util.spec_from_file_location('cmp', 'tools/g7-bootenv-compare.py'); m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
exp = json.load(open(out + '/fx/expected.json'))
bad = 0
def chk(c, msg):
    global bad
    print(('PASS ' if c else 'FAIL ') + msg)
    if not c: bad += 1
for v in 'AB':
    e = m.parse_exports('%s/o/out%s.txt' % (out, v))[0]; x = exp[v]
    chk(e['run']['rom_sha256'] == exp['rom_sha256'], v + ': ROM sha256 equals hashlib')
    chk(e['run']['ecid_tag_match'] == 'yes', v + ': ecid_tag_match yes')
    chk([(p['type'], p['first_lba'], p['last_lba'], p['name']) for p in e['parts']] == [(('7C3457EF-0000-11AA-AA11-00306543ECAC' if g['name'] != 'Recovery' else '52637672-7900-11AA-AA11-00306543ECAC'), str(g['first_lba']), str(g['last_lba']), g['name']) for g in x['gpt']], v + ': GPT partition type/LBA/name')
    for part, ci in x['containers'].items():
        if ci is None: continue
        key = part if part != 'aux' else 'auxnx@0x200000'
        c = e['containers'].get(key)
        chk(c is not None and c['uuid'] == ci['uuid'] and c['xid'] == str(ci['xid']) and int(c['volumes']) == len(ci['volumes']), '%s: container %s uuid/xid/volume count' % (v, key))
        for i, vi in enumerate(ci['volumes']):
            vv = e['volumes'].get((key, str(i)))
            chk(vv is not None and vv['name'] == vi['name'] and vv['uuid'] == vi['uuid'] and int(vv['role'], 16) == vi['role'] and vv['group_uuid'] == vi['group'], '%s: volume %s/%d name/uuid/role/group' % (v, key, i))
    g = x['group']; nsih = x['preboot_nsih']
    ps = m.paths(e)
    chk(('/%s/boot/%s' % (g, nsih)) in ps, v + ': Preboot lists /<group>/boot/<nsih>')
    bsp = '/%s/boot/%s/usr/standalone/firmware/arm64eBaseSystem.dmg' % (g, nsih)
    chk((bsp in ps) == x['basesystem_present'], v + ': BaseSystem file presence = %s' % x['basesystem_present'])
    if x['basesystem_present']: chk(ps[bsp].get('size') == '6900', v + ': BaseSystem size 6900 (%s)' % ps[bsp].get('size'))
    lp = e['lp']
    chk(len(lp) == 1 and lp[0]['path'].endswith('/' + x['localpolicy']['name']) and lp[0]['sha256'] == x['localpolicy']['sha256'] and lp[0]['size'] == str(x['localpolicy']['size']) and (lp[0]['ecid_bytes_inside'] == 'yes') == x['localpolicy']['ecid_inside'], v + ': LocalPolicy name/size/sha256/ECID flag')
    for nb in x['nvram']['banks']:
        b = e['banks'].get('0x%x' % nb['aux_off'])
        chk(b is not None and int(b['generation']) == nb['generation'] and b['adler'] == 'ok' and b['bank_sha256'] == nb['bank_sha256'], '%s: NVRAM bank 0x%x generation/adler/bank sha256' % (v, nb['aux_off']))
        if b:
            names = [q['name'] for q in e['vars'] if q['bank'] == b['bank'] and q['section'] == 'system']
            chk(names == nb['system_vars'], '%s: bank 0x%x system variable names %s' % (v, nb['aux_off'], names))
            s = e['sects'][(b['bank'], 'system')]
            chk(s['sha256_used'] == nb['system_sha256_used'] and int(s['used']) == nb['system_used'], '%s: bank 0x%x system section used bytes and sha256' % (v, nb['aux_off']))
            if nb['aux_off'] == 0xA00000:
                rb = m.raw_bytes(e, b['bank'])
                import hashlib
                chk(rb is not None and len(rb) == ((nb['system_used'] + 15) // 16) * 16 and hashlib.sha256(rb).hexdigest() == nb['system_sha256_used'], '%s: raw system bytes round-trip (sha256 of the hex dump)' % v)
    ab = m.active_bank(e); sv = m.decode_system(e, e['banks'][ab[1]]['bank'])
    chk(sv is not None and sv.get('boot-volume', b'').decode() == x['boot_volume'] and sv.get('x-escaped', b'x') in (b'x', b'\0\0\0'), v + ': boot-volume decoded from the raw dump equals the generator value (and the escaped value decodes to 3 zero bytes when present)')
    chk('GPT partition %s' % ('2 "Container"' if v == 'A' else '3 "Recovery"') in (m.boot_volume_info(e, sv) or ''), v + ': boot-volume resolves to the expected GPT partition')
    chk(bool(e['end']), v + ': end line present')
    chk(e['end'].get('bad_checksums') == '0', v + ': no bad APFS checksum counted (%s)' % e['end'].get('bad_checksums'))
sys.exit(1 if bad else 0)
PY
# lossless Data-volume text extraction: (1) unit test of the reassembly tool on synthetic log text, (2) the C output of the Data-volume scenario (o/data_out.txt) is reassembled by tools/g7-diag-reassemble.py and compared byte for byte with the fixture files
python3 -I tests/test_g7_diag_reassemble.py > "$OUT/reasm-unit.txt" 2>&1 && echo "PASS reassembly tool unit test ($(grep -E '^Ran ' "$OUT/reasm-unit.txt"))" || { bad "reassembly tool unit test"; tail -20 "$OUT/reasm-unit.txt"; }
python3 -I tools/g7-diag-reassemble.py "$OUT/o/data_out.txt" "$OUT/re" > "$OUT/re.txt" 2>&1; rc=$?
[ $rc = 0 ] && echo "PASS reassembly tool exit 0 on the exporter's Data-volume log ($(tail -1 "$OUT/re.txt"))" || { bad "reassembly tool exit $rc on the exporter's log"; tail -20 "$OUT/re.txt"; }
python3 -I - "$OUT" <<'PY' || fail=1
import hashlib, importlib.util, os, sys
out = sys.argv[1]
spec = importlib.util.spec_from_file_location('reasm', 'tools/g7-diag-reassemble.py'); m = importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
exp = out + '/o/dd_expected'; re_ = out + '/re'
txt = open(out + '/re.txt').read()
recs, st = m.parse_log(open(out + '/o/data_out.txt', 'rb').read())
sums = {m.unquote(r['sum']['file']).decode(): r['sum'] for r in recs if r['sum']}
bad = 0
def chk(c, msg):
    global bad
    print(('PASS ' if c else 'FAIL ') + msg)
    if not c: bad += 1
names = sorted(os.listdir(exp))
chk(len(names) >= 8 and set(names) <= set(sums), 'every fixture file has a textsum line (%d files)' % len(names))
for n in names:
    want = open(exp + '/' + n, 'rb').read(); s = sums.get(n)
    if s is None: continue
    chk(hashlib.sha256(want).hexdigest() == s['sha'] and int(s['size']) == len(want), n + ': hashlib sha256/size of the fixture file equal the C textsum (%s)' % s['complete'])
    if s['complete'] == 'yes':
        got = open(re_ + '/' + n, 'rb').read() if os.path.exists(re_ + '/' + n) else None
        chk(got == want, n + ': reassembled bytes equal the fixture file byte for byte (%d bytes)' % len(want))
        chk(('PASS  ' + n + ' ') in txt, n + ': the tool prints PASS')
    else:
        hd = open(re_ + '/' + n + '.partial-head', 'rb').read() if os.path.exists(re_ + '/' + n + '.partial-head') else None
        chk(hd is not None and want.startswith(hd) and len(hd) > 50000 and not os.path.exists(re_ + '/' + n), n + ': complete=%s -> only .partial-head is written and it is a prefix of the file (%d bytes recovered)' % (s['complete'], len(hd or b'')))
        chk(('INCOMPLETE  ' + n + ' ') in txt and 'NOT verifiable' in txt, n + ': the tool says INCOMPLETE / not verifiable')
sys.exit(1 if bad else 0)
PY
rm -rf "$OUT/re"
python3 -I tools/g7-bootenv-compare.py "$OUT/o/outA.txt" "$OUT/o/outB.txt" --rp0 "rp0=file:///3D3287DE-1111-2222-3333-444444444444/boot/E019807B00AA11/usr/standalone/firmware/arm64eBaseSystem.dmg" > "$OUT/cmp.txt"; rc=$?
[ $rc = 0 ] || bad "comparer exit $rc"
for want in "DIFF \[NSIH\]" "DIFF \[BASESYSTEM\]" "DIFF \[RP0\]" "DIFF \[LOCALPOLICY\]" "DIFF \[NVRAM-VARS\] bank 0xa00000 system variable names" "DIFF \[APFS-CONTAINER\] auxnx@0x200000" "exact path present: True" "exact path present: False" "A has 2, B has 0 BaseSystem" "DIFF \[NVRAM-VALUES\] active bank variable boot-volume" "GPT partition 2 \"Container\"" "GPT partition 3 \"Recovery\""; do
  grep -qE "$want" "$OUT/cmp.txt" && echo "PASS comparer output has: $want" || bad "comparer output lacks: $want"
done
grep -E "DIFF \[(ROM|ECID|GPT|BOOT-VOLUME-UUID|APFS-VOLUME)\]" "$OUT/cmp.txt" | grep -v auxnx | grep -q . && bad "comparer reports a difference the fixtures do not plant (ROM/ECID/GPT/BOOT-VOLUME-UUID/APFS-VOLUME)" || echo "PASS comparer: no unplanted ROM/ECID/GPT/BOOT-VOLUME-UUID/APFS-VOLUME difference"
python3 -I tools/g7-bootenv-compare.py "$OUT/o/outA.txt" "$OUT/o/outA.txt" --fail-on-diff > /dev/null && echo "PASS comparer: A against A has no difference (exit 0)" || bad "comparer: A against A differs"
python3 -I tools/g7-bootenv-compare.py "$OUT/o/outA.txt" "$OUT/o/outB.txt" --fail-on-diff > /dev/null; [ $? = 1 ] && echo "PASS comparer: --fail-on-diff exits 1 for A against B" || bad "comparer: --fail-on-diff did not exit 1"
[ $fail = 0 ] && echo "OK  g7-bootenv host test" || echo "FAILED g7-bootenv host test"
exit $fail

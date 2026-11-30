#!/usr/bin/env python3
"""Compare two boot-environment exports ("g7-bootenv:" lines) of two clones, e.g. clone-003 against clone-004.

Usage:
  python3 -I tools/g7-bootenv-compare.py A.txt B.txt [--index-a N] [--index-b N] [--rp0 STRING_OR_LOGFILE] [--fail-on-diff] [--show-same]
  python3 -I tools/g7-bootenv-compare.py --self A.txt            (parse + summary of one export)

A.txt / B.txt: a run log (g7_cboot_*.txt) or any text file that contains "g7-bootenv:" lines; when a file holds several exports, --index-a/--index-b pick
one (0 = first, default = the LAST). Reads files only; writes nothing except stdout.

--rp0: the kernel argument seen in the boot log ("rp0=file:///<UUID>/boot/<nsih>/usr/standalone/firmware/arm64eBaseSystem.dmg"), either as a string or a path of
a log file in which the first rp0=file:// is searched. The tool then checks, for each export, whether that exact path exists in the Preboot listing.

What it prints: the facts that differ, grouped under tags: ROM, ECID, GPT, APFS-CONTAINER, APFS-VOLUME, BOOT-VOLUME-UUID (Preboot top-level directories against the volume group
UUIDs), NSIH (Preboot /<UUID>/boot/<hash> directories), BASESYSTEM, RP0, LOCALPOLICY, NVRAM-VARS, NVRAM-VALUES (same name, other value hash), NVRAM-RAW. Differences are facts about the
two exports; the closing "reading guide" says which tag would support which hypothesis, it does not decide anything.
Exit code: 0 = compared, 1 = --fail-on-diff and something differs, 2 = input problem.
"""
import re, sys

KV = re.compile(r'([A-Za-z][\w-]*)=("(?:[^"\\]|\\.)*"|\S*)')


def unq(s):
    if len(s) >= 2 and s[0] == '"' and s[-1] == '"':
        s = s[1:-1]
        out, i = bytearray(), 0
        while i < len(s):
            ch = s[i]
            if ch == '\\' and i + 1 < len(s):
                if s[i + 1] == 'x' and i + 3 < len(s) + 0 and re.match(r'[0-9a-fA-F]{2}', s[i + 2:i + 4]):
                    out.append(int(s[i + 2:i + 4], 16)); i += 4; continue
                out.append(ord(s[i + 1])); i += 2; continue
            out += ch.encode('utf-8'); i += 1
        return out.decode('utf-8', 'backslashreplace')
    return s


def parse_exports(path):
    exports, cur = [], None
    with open(path, 'r', errors='replace') as f:
        for ln in f:
            k = ln.find('g7-bootenv: ')
            if k < 0:
                continue
            body = ln[k + 12:].rstrip('\n')
            kind, _, rest = body.partition(' ')
            kv = {m.group(1): unq(m.group(2)) for m in KV.finditer(rest)}
            if kind == 'begin':
                cur = {'run': {}, 'gpt': {}, 'parts': [], 'containers': {}, 'volumes': {}, 'dirs': [], 'lp': [], 'banks': {}, 'vars': [], 'sects': {}, 'raw': {}, 'end': {}, 'trees': {}, 'nlines': 0, 'aux_probe': {}}
                exports.append(cur)
                continue
            if cur is None:
                continue
            cur['nlines'] += 1
            if kind == 'run': cur['run'] = kv
            elif kind == 'gpt': cur['gpt'][kv.get('src', '?')] = kv
            elif kind == 'gpt-part': cur['parts'].append(kv)
            elif kind == 'apfs-container': cur['containers'].setdefault(kv.get('part', '?'), {}).update(kv)
            elif kind == 'apfs-volume': cur['volumes'][(kv.get('part', '?'), kv.get('idx', '?'))] = kv
            elif kind == 'apfs-vol-tree': cur['trees'][(kv.get('part', '?'), kv.get('vol', '?'))] = kv
            elif kind == 'apfs-dir': cur['dirs'].append(kv)
            elif kind == 'localpolicy': cur['lp'].append(kv)
            elif kind == 'nvram-bank': cur['banks'][kv['aux_off']] = kv
            elif kind == 'nvram-var': cur['vars'].append(kv)
            elif kind == 'nvram-sect': cur['sects'][(kv['bank'], kv['section'])] = kv
            elif kind == 'nvram-raw' and 'hex' in kv:
                cur['raw'].setdefault(kv['bank'], {})[int(kv['off'])] = bytes.fromhex(kv['hex'])
            elif kind == 'aux-probe': cur['aux_probe'] = kv
            elif kind == 'end': cur['end'] = kv
    return exports


def pick(exports, idx, path):
    if not exports:
        print('ERROR: no g7-bootenv export in %s' % path, file=sys.stderr); sys.exit(2)
    try:
        return exports[idx if idx is not None else -1]
    except IndexError:
        print('ERROR: %s holds %d export(s), index %s out of range' % (path, len(exports), idx), file=sys.stderr); sys.exit(2)


def paths(e):
    return {d['path']: d for d in e['dirs']}


def preboot_top(e):
    """{part+vol: [top-level names]} for volumes whose role_name is preboot (or that have /<UUID>/boot)"""
    res = {}
    for d in e['dirs']:
        if d.get('depth') == '1' and d.get('kind') == 'd':
            res.setdefault((d['part'], d['vol']), []).append(d['path'].lstrip('/'))
    return res


def nsih_dirs(e):
    out = {}
    for d in e['dirs']:
        m = re.fullmatch(r'/([^/]+)/boot/([^/]+)', d['path'])
        if m and d.get('kind') == 'd':
            out.setdefault((d['part'], d['vol'], m.group(1)), []).append(m.group(2))
    return {k: sorted(v) for k, v in out.items()}


def basesystem(e):
    return sorted((d['path'], d.get('size', '?')) for d in e['dirs'] if d.get('kind') == 'f' and re.search(r'/(arm64e)?BaseSystem\.dmg$', d['path']))


def group_uuids(e):
    return sorted({v.get('group_uuid') for v in e['volumes'].values() if v.get('group_uuid') and v['group_uuid'] != '00000000-0000-0000-0000-000000000000'})


def active_bank(e):
    best = None
    for off, b in e['banks'].items():
        if b.get('adler') == 'ok':
            g = int(b['generation'])
            if best is None or g > best[0]:
                best = (g, off)
    return best


def sysvars(e, bank):
    return {v['name']: v for v in e['vars'] if v['bank'] == bank and v['section'] == 'system'}


def decode_system(e, bank):
    """name -> decoded value bytes, rebuilt from the RAW system-section bytes the export carries (None when the dump is incomplete)"""
    rb = raw_bytes(e, bank)
    if rb is None or len(rb) < 16:
        return None
    out, j = {}, 16
    while j < len(rb):
        z = rb.find(b'\0', j)
        if z < 0 or z == j:
            break
        ent = rb[j:z]
        j = z + 1
        n, eq, v = ent.partition(b'=')
        if not eq or not n:
            break
        dec, i = bytearray(), 0
        while i < len(v):
            if v[i] == 0xFF and i + 1 < len(v):
                dec += bytes([0xFF if v[i + 1] & 0x80 else 0]) * (v[i + 1] & 0x7F); i += 2
            else:
                dec.append(v[i]); i += 1
        out[n.decode('latin-1')] = bytes(dec)
    return out


KEYVARS = ('auto-boot', 'boot-volume', 'boot-command', 'one-time-boot-command', 'boot-args', 'update-volume', 'upgrade-boot-volume', 'recovery-boot-mode', 'base-system-path', 'root-live-fs', 'boot-image')


def boot_volume_info(e, sysv):
    bv = sysv.get('boot-volume') if sysv else None
    if bv is None:
        return None
    txt = bv.decode('latin-1').rstrip('\0')
    f = txt.split(':')
    if len(f) != 3:
        return 'boot-volume=%r (not <type>:<partition guid>:<group uuid>)' % txt
    part = [p for p in e['parts'] if p['guid'].upper() == f[1].upper()]
    groups = group_uuids(e)
    return 'boot-volume=%s -> GPT partition %s; type matches that partition: %s; volume-group UUID present in this export: %s' % (
        txt, ('%s "%s"' % (part[0]['idx'], part[0]['name'])) if part else 'NOT FOUND in this export\'s GPT', bool(part) and part[0]['type'].upper() == f[0].upper(), f[2].upper() in groups)


def bank_id(e, off):
    return e['banks'][off]['bank']


def raw_bytes(e, bank):
    ch = e['raw'].get(bank, {})
    out = bytearray()
    for o in sorted(ch):
        if o != len(out):
            return None
        out += ch[o]
    return bytes(out)


class Rep:
    def __init__(self, show_same):
        self.diffs, self.same, self.show_same = [], [], show_same

    def cmp(self, tag, what, a, b):
        if a != b:
            self.diffs.append((tag, what, a, b))
            print('DIFF [%s] %s\n       A: %s\n       B: %s' % (tag, what, a, b))
        else:
            self.same.append((tag, what))
            if self.show_same:
                print('same [%s] %s: %s' % (tag, what, a))


def summarize(e, name):
    r = e['run']
    print('== %s: clone=%s rom_sha256=%s ecid_tag_match=%s disk=%s aux=%s lines=%d' % (name, r.get('clone'), (r.get('rom_sha256') or '?')[:16], r.get('ecid_tag_match'), r.get('disk_bytes'), r.get('aux_bytes'), e['nlines']))
    print('   gpt partitions: %d; apfs containers: %d; volumes: %d; listed dir lines: %d; localpolicy files: %d; nvram banks: %d (variables %d)' % (len(e['parts']), len(e['containers']), len(e['volumes']), len(e['dirs']), len(e['lp']), len(e['banks']), len(e['vars'])))
    ab = active_bank(e)
    print('   active nvram bank (highest generation with adler=ok): %s' % (('aux_off=%s generation=%d' % (ab[1], ab[0])) if ab else 'none'))
    end = e['end']
    if end:
        print('   end: bad_checksums=%s read_failures=%s io_cap_hit=%s line_cap_hit=%s' % (end.get('bad_checksums'), end.get('read_failures'), end.get('io_cap_hit'), end.get('line_cap_hit')))
    else:
        print('   WARNING: no "end" line: the export is incomplete')


def rp0_path(arg):
    s = arg
    try:
        with open(arg, 'r', errors='replace') as f:
            m = re.search(r'rp0=file://(\S+)', f.read())
            s = m.group(0) if m else ''
    except (OSError, ValueError):
        pass
    m = re.search(r'rp0=file://(/\S+?)(?:["\s]|$)', s) or re.search(r'^(/\S+)$', s)
    return m.group(1) if m else None


def main(argv):
    show_same = '--show-same' in argv
    fail_on_diff = '--fail-on-diff' in argv
    opts, files, i = {}, [], 0
    while i < len(argv):
        a = argv[i]
        if a in ('--index-a', '--index-b', '--rp0') and i + 1 < len(argv):
            opts[a] = argv[i + 1]; i += 2
        elif a.startswith('--'):
            i += 1
        else:
            files.append(a); i += 1
    if '--self' in argv:
        if len(files) != 1:
            print(__doc__); return 2
        e = pick(parse_exports(files[0]), None, files[0]); summarize(e, files[0]); return 0
    if len(files) != 2:
        print(__doc__); return 2
    ea = pick(parse_exports(files[0]), int(opts['--index-a']) if '--index-a' in opts else None, files[0])
    eb = pick(parse_exports(files[1]), int(opts['--index-b']) if '--index-b' in opts else None, files[1])
    summarize(ea, 'A=' + files[0]); summarize(eb, 'B=' + files[1]); print()
    R = Rep(show_same)
    ra, rb = ea['run'], eb['run']
    R.cmp('ROM', 'rom_sha256', ra.get('rom_sha256'), rb.get('rom_sha256'))
    R.cmp('ECID', 'ecid_tag_match', ra.get('ecid_tag_match'), rb.get('ecid_tag_match'))
    R.cmp('ECID', 'ecid_tag (hash prefix of the machine identity, not the ECID)', ra.get('ecid_tag'), rb.get('ecid_tag'))
    # GPT
    pa = {p['idx']: p for p in ea['parts']}; pb = {p['idx']: p for p in eb['parts']}
    for idx in sorted(set(pa) | set(pb), key=int):
        x, y = pa.get(idx), pb.get(idx)
        keyf = lambda p: None if p is None else (p['type'], p['guid'], p['first_lba'], p['last_lba'], p['name'])
        R.cmp('GPT', 'partition %s (type, guid, first_lba, last_lba, name)' % idx, keyf(x), keyf(y))
    # containers and volumes
    for part in sorted(set(ea['containers']) | set(eb['containers'])):
        x, y = ea['containers'].get(part), eb['containers'].get(part)
        f = lambda c: None if c is None else (c.get('uuid'), c.get('volumes'), c.get('block_size'), c.get('status'))
        R.cmp('APFS-CONTAINER', '%s (uuid, volume count, block size, status)' % part, f(x), f(y))
        for key in sorted(set(k for k in list(ea['volumes']) + list(eb['volumes']) if k[0] == part)):
            vx, vy = ea['volumes'].get(key), eb['volumes'].get(key)
            g = lambda v: None if v is None else (v.get('name'), v.get('uuid'), v.get('role_name'), v.get('group_uuid'))
            R.cmp('APFS-VOLUME', '%s volume %s (name, uuid, role, volume-group uuid)' % key, g(vx), g(vy))
    # boot-volume UUID (Preboot top-level directories against volume groups)
    for tag, e in (('A', ea), ('B', eb)):
        pt = preboot_top(e); groups = group_uuids(e)
        for k, names in sorted(pt.items()):
            uu = [n for n in names if re.fullmatch(r'[0-9A-Fa-f-]{36}', n)]
            if uu:
                print('info [BOOT-VOLUME-UUID] %s %s/%s Preboot-style top directories: %s; volume-group UUIDs in the export: %s; every directory is a known group: %s' % (tag, k[0], k[1], ', '.join(uu), ', '.join(groups) or '(none)', all(u.upper() in groups for u in uu)))
    ta = sorted(n for v in preboot_top(ea).values() for n in v); tb = sorted(n for v in preboot_top(eb).values() for n in v)
    R.cmp('BOOT-VOLUME-UUID', 'top-level directories of listed volumes', ta, tb)
    R.cmp('BOOT-VOLUME-UUID', 'volume-group UUIDs', group_uuids(ea), group_uuids(eb))
    # nsih directories
    R.cmp('NSIH', '/<UUID>/boot/<hash> directories (key: partition, volume, UUID directory)', nsih_dirs(ea), nsih_dirs(eb))
    bsa, bsb = basesystem(ea), basesystem(eb)
    R.cmp('BASESYSTEM', '*BaseSystem.dmg files (path, size)', bsa, bsb)
    print('info [BASESYSTEM] A has %d, B has %d BaseSystem.dmg file(s) in the listed volumes' % (len(bsa), len(bsb)))
    if '--rp0' in opts:
        p = rp0_path(opts['--rp0'])
        if not p:
            print('info [RP0] no rp0=file:// path found in %r' % opts['--rp0'])
        else:
            print('info [RP0] path looked up: %s' % p)
            for tag, e in (('A', ea), ('B', eb)):
                have = paths(e)
                m = re.match(r'/([^/]+)/boot/([^/]+)/', p)
                print('info [RP0] %s: exact path present: %s; UUID directory present: %s; boot/<hash> present: %s; other boot/<hash> dirs under that UUID: %s' % (
                    tag, p in have, ('/' + m.group(1)) in have if m else '?', ('/%s/boot/%s' % (m.group(1), m.group(2))) in have if m else '?',
                    sorted(h for k, v in nsih_dirs(e).items() if m and k[2] == m.group(1) for h in v if h != m.group(2))))
            R.cmp('RP0', 'rp0 path present in the listing', p in paths(ea), p in paths(eb))
    # LocalPolicy
    la = {x['path']: (x.get('size'), x.get('sha256'), x.get('ecid_bytes_inside')) for x in ea['lp']}; lb = {x['path']: (x.get('size'), x.get('sha256'), x.get('ecid_bytes_inside')) for x in eb['lp']}
    R.cmp('LOCALPOLICY', 'file names', sorted(la), sorted(lb))
    for pth in sorted(set(la) & set(lb)):
        R.cmp('LOCALPOLICY', '%s (size, sha256, ECID bytes inside)' % pth, la[pth], lb[pth])
    if not la and not lb:
        print('info [LOCALPOLICY] no LocalPolicy directory was found in either export (not reachable by the reader, or elsewhere)')
    else:
        print('info [LOCALPOLICY] ECID bytes inside: A=%s B=%s' % (sorted({v[2] for v in la.values()}), sorted({v[2] for v in lb.values()})))
    # NVRAM
    for off in sorted(set(ea['banks']) | set(eb['banks'])):
        x, y = ea['banks'].get(off), eb['banks'].get(off)
        h = lambda b: None if b is None else (b.get('generation'), b.get('adler'), b.get('sections'))
        R.cmp('NVRAM-VARS', 'bank at aux %s (generation, adler, sections)' % off, h(x), h(y))
        if x and y:
            va, vb = sysvars(ea, x['bank']), sysvars(eb, y['bank'])
            R.cmp('NVRAM-VARS', 'bank %s system variable names' % off, sorted(va), sorted(vb))
            for n in sorted(set(va) & set(vb)):
                R.cmp('NVRAM-VALUES', 'bank %s system var %s (len, raw, fnv)' % (off, n), (va[n]['len'], va[n]['raw'], va[n]['fnv']), (vb[n]['len'], vb[n]['raw'], vb[n]['fnv']))
            ca = sorted(v['name'] for v in ea['vars'] if v['bank'] == x['bank'] and v['section'] == 'common'); cb = sorted(v['name'] for v in eb['vars'] if v['bank'] == y['bank'] and v['section'] == 'common')
            R.cmp('NVRAM-VARS', 'bank %s common variable names' % off, ca, cb)
            ra_, rb_ = raw_bytes(ea, x['bank']), raw_bytes(eb, y['bank'])
            if ra_ is not None and rb_ is not None and ra_ != rb_:
                nd = sum(1 for p, q in zip(ra_, rb_) if p != q) + abs(len(ra_) - len(rb_))
                fd = next((k for k, (p, q) in enumerate(zip(ra_, rb_)) if p != q), min(len(ra_), len(rb_)))
                R.cmp('NVRAM-RAW', 'bank %s system section raw bytes' % off, '%d bytes' % len(ra_), '%d bytes, %d byte(s) differ, first at section offset %d' % (len(rb_), nd, fd))
    aba, abb = active_bank(ea), active_bank(eb)
    R.cmp('NVRAM-VARS', 'active bank (generation, aux offset)', aba, abb)
    sa = decode_system(ea, bank_id(ea, aba[1])) if aba else None; sb = decode_system(eb, bank_id(eb, abb[1])) if abb else None
    for tag, e, sv in (('A', ea, sa), ('B', eb, sb)):
        if sv is None:
            print('info [NVRAM-VALUES] %s: no decodable system section in the active bank' % tag); continue
        print('info [NVRAM-VALUES] %s active-bank selector variables: %s' % (tag, ', '.join('%s=%r' % (k, sv[k][:160].decode('latin-1')) for k in KEYVARS if k in sv) or '(none of the watched names present)'))
        bi = boot_volume_info(e, sv)
        if bi: print('info [BOOT-VOLUME-UUID] %s %s' % (tag, bi))
    if sa is not None and sb is not None:
        for k in KEYVARS:
            R.cmp('NVRAM-VALUES', 'active bank variable %s (decoded value)' % k, sa.get(k, b'').decode('latin-1') if k in sa else None, sb.get(k, b'').decode('latin-1') if k in sb else None)
    print()
    print('%d difference(s), %d equal item(s).' % (len(R.diffs), len(R.same)))
    tags = sorted({d[0] for d in R.diffs})
    print('tags with differences: %s' % (', '.join(tags) or '(none)'))
    print('''
reading guide (hypotheses, NOT results; the export cannot say what iBoot reads):
  NVRAM-VARS/NVRAM-VALUES differ between a Recovery-booting clone and a normal clone -> an NVRAM variable is a selector candidate; the names that exist only on one side are the candidates.
  only NSIH/BASESYSTEM/BOOT-VOLUME-UUID differ (NVRAM variable names and values equal) -> the difference lies in the volumes (what the Preboot/Recovery volumes offer), not in NVRAM.
  LOCALPOLICY differs (names or sha256) and NVRAM does not -> LocalPolicy/boot policy is the candidate. ECID bytes inside = no on one side -> that policy was not made for this machine identity.
  RP0 present on both -> the path alone does not explain why only one clone booted into it; absent on the side that booted normally -> BaseSystem is not offered there.
  nothing differs -> the difference is outside what this export reads (e.g. data in the aux that is not CHRP NVRAM, or runtime state): say so, do not guess.''')
    return 1 if (fail_on_diff and R.diffs) else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

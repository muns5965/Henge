#!/usr/bin/env python3
"""Synthetic disk/aux fixtures for host/g7_bootenv.h (tests/test_g7_bootenv.c) and tools/g7-bootenv-compare.py.

Usage:  python3 -I tools/g7-bootenv-fixture.py OUTDIR

Writes into OUTDIR (must be empty or not exist; nothing outside it is touched):
  diskA.img auxA.img   a GPT disk (512-byte sectors) with three partitions
                         1 "ISC"        APFS container, volume iSCPreboot (role 0) holding /<group>/LocalPolicy/<hash>.img4
                         2 "Container"  APFS container, volumes System(0x1) Data(0x40) Preboot(0x10, two-level fs tree) holding
                                        /<group>/boot/<nsih>/usr/standalone/firmware/arm64eBaseSystem.dmg
                         3 "Recovery"   APFS container, volume Recovery(0x4)
                       and an aux image (16384 hidden bytes + 12 MiB) with two CHRP 'nvram' banks at guest offsets 0xa00000 (generation 0x11) and 0xa80000 (0x10)
  diskB.img auxB.img   the same shape with deliberate differences (no BaseSystem file, other nsih directory, other LocalPolicy name/content without the ECID bytes,
                       other system NVRAM variables, an extra APFS container (volume xART) inside the aux at guest offset 0x200000)
  rom.bin              a 4096-byte file standing in for the ROM
  expected.json        the facts the generator put in, computed here (hashlib / zlib / its own data), for tools/g7-bootenv-test.sh to compare with the parser's output

IMPORTANT (what this does and does not prove): the structures are written from the public Apple File System Reference / UEFI GPT description AS REMEMBERED
by the author of host/g7_bootenv.h. The parser and this generator therefore share one understanding of the format. A pass shows the C code reads what this file writes
(and that Python recomputed hashes/checksums agree with the C ones); it does NOT show that a real macOS image parses. The CHRP NVRAM header checksum rule is checked against
the real header bytes from the device logs (70 38 00 20 'system', 5a 82 02 00 'nvram') at generation time.
"""
import hashlib, json, os, struct, sys, uuid, zlib

BS = 4096
M = 0xFFFFFFFF
ECID = 0x0012345678ABCDEF   # fake machine identity used only by the test
DISK_SIZE = 24 << 20
AUX_HIDDEN = 16384
AUX_GUEST = 12 << 20


def fletcher(block):
    s1 = s2 = 0
    for i in range(8, len(block), 4):
        w = struct.unpack_from('<I', block, i)[0]
        s1 = (s1 + w) % M
        s2 = (s2 + s1) % M
    c1 = M - ((s1 + s2) % M)
    c2 = M - ((s1 + c1) % M)
    return struct.pack('<Q', (c2 << 32) | c1)


def seal(b):
    b = bytearray(b)
    b[0:8] = fletcher(bytes(b))
    return bytes(b)


def objhdr(b, oid, xid, typ, sub=0):
    struct.pack_into('<QQII', b, 8, oid, xid, typ, sub)


def node(oid, xid, flags, level, entries, fixed, root, kfix=16, vfix=16):
    nk = len(entries)
    esz = 4 if fixed else 8
    tsl = nk * esz
    b = bytearray(BS)
    objhdr(b, oid, xid, 2 if root else 3, 0)
    struct.pack_into('<HHI', b, 32, flags, level, nk)
    struct.pack_into('<HH', b, 40, 0, tsl)
    keystart = 56 + tsl
    valend = BS - (40 if root else 0)
    koff = voff = 0
    for i, (k, v) in enumerate(entries):
        b[keystart + koff:keystart + koff + len(k)] = k
        voff += len(v)
        b[valend - voff:valend - voff + len(v)] = v
        if fixed:
            struct.pack_into('<HH', b, 56 + i * 4, koff, voff)
        else:
            struct.pack_into('<HHHH', b, 56 + i * 8, koff, len(k), voff, len(v))
        koff += len(k)
    assert keystart + koff <= valend - voff, 'node overflow'
    if root:
        struct.pack_into('<IIII', b, BS - 40, 0, BS, kfix if fixed else 0, vfix if fixed else 0)
    return seal(b)


class Comp:
    """A file stored like a decmpfs type 8 file: no data stream, the compressed chunks live in the ResourceFork xattr stream (its own object id), logical size in the decmpfs header."""
    def __init__(self, logical, oid):
        self.logical = logical
        self.oid = oid
        n = (logical + 65535) // 65536
        offs = [4 * (n + 1) + 100 * i for i in range(n + 1)]
        self.fork = b''.join(struct.pack('<I', o) for o in offs).ljust(offs[-1], b'\xAB')


def jkey(i, t):
    return struct.pack('<Q', (t << 60) | i)


def inode_val(parent, ident, is_dir, size):
    v = bytearray(92)
    struct.pack_into('<QQ', v, 0, parent, ident)
    struct.pack_into('<H', v, 80, 0o040755 if is_dir else 0o100644)
    if not is_dir:   # xfield blob: 1 field (type 8 = dstream, 40 bytes)
        v += struct.pack('<HH', 1, 4 + 40) + struct.pack('<BBH', 8, 0, 40) + struct.pack('<QQQQQ', size, (size + BS - 1) // BS * BS, 0, size, 0)
    return bytes(v)


def build_records(tree, alloc, put_block):
    """tree: dict name -> dict (directory) or bytes (file). Returns [(sortkey, key, val)] and file/dir counts."""
    recs = []
    counter = [16]
    counts = {'files': 0, 'dirs': 1}
    recs.append(((2, 3, 0), jkey(2, 3), inode_val(1, 2, True, 0)))

    def walk(parent, d):
        for name in d:   # insertion order
            ident = counter[0]
            counter[0] += 1
            nb = name.encode() + b'\0'
            drk = jkey(parent, 9) + struct.pack('<I', (0x123456 << 10) | len(nb)) + nb
            is_dir = isinstance(d[name], dict)
            recs.append(((parent, 9, name), drk, struct.pack('<QQH', ident, 0, 4 if is_dir else 8)))
            if isinstance(d[name], Comp):
                cv = d[name]
                counts['files'] += 1
                iv = bytearray(inode_val(parent, ident, False, 0)[:92])
                struct.pack_into('<Q', iv, 48, 0x40000)
                struct.pack_into('<Q', iv, 84, cv.logical)
                recs.append(((ident, 3, 0), jkey(ident, 3), bytes(iv)))
                dn = b'com.apple.decmpfs\0'
                recs.append(((ident, 4, 'com.apple.decmpfs'), jkey(ident, 4) + struct.pack('<H', len(dn)) + dn, struct.pack('<HH', 2, 16) + b'fpmc' + struct.pack('<IQ', 8, cv.logical)))
                rn = b'com.apple.ResourceFork\0'
                nblk = (len(cv.fork) + BS - 1) // BS
                pa = alloc(nblk)
                for j in range(nblk):
                    put_block(pa + j, cv.fork[j * BS:(j + 1) * BS].ljust(BS, b'\0'))
                counter[0] += 1
                oid = counter[0]
                recs.append(((ident, 4, 'com.apple.ResourceFork'), jkey(ident, 4) + struct.pack('<H', len(rn)) + rn, struct.pack('<HH', 1, 48) + struct.pack('<QQQQQQ', oid, len(cv.fork), nblk * BS, 0, len(cv.fork), 0)))
                recs.append(((oid, 8, 0), jkey(oid, 8) + struct.pack('<Q', 0), struct.pack('<QQQ', nblk * BS, pa, 0)))
                continue
            if is_dir:
                counts['dirs'] += 1
                recs.append(((ident, 3, 0), jkey(ident, 3), inode_val(parent, ident, True, 0)))
                walk(ident, d[name])
            else:
                data = d[name]
                counts['files'] += 1
                recs.append(((ident, 3, 0), jkey(ident, 3), inode_val(parent, ident, False, len(data))))
                if data:
                    nblk = (len(data) + BS - 1) // BS
                    pa = alloc(nblk)
                    for j in range(nblk):
                        put_block(pa + j, data[j * BS:(j + 1) * BS].ljust(BS, b'\0'))
                    recs.append(((ident, 8, 0), jkey(ident, 8) + struct.pack('<Q', 0), struct.pack('<QQQ', nblk * BS, pa, 0)))
    walk(2, tree)
    recs.sort(key=lambda r: (r[0][0], r[0][1], str(r[0][2])))
    return recs, counts


def build_container(cuuid, vols, put):
    """vols: list of dict(name, uuid, group, role, tree). put(block, bytes). Returns (blocks, info)."""
    nxt = [10]

    def alloc(n=1):
        b = nxt[0]
        nxt[0] += n
        return b

    cmap = []
    fsoids = []
    vinfo = []
    for i, v in enumerate(vols):
        fsoid = 1026 + i
        sb_pa, vom_pa, vomt_pa = alloc(), alloc(), alloc()
        recs, counts = build_records(v['tree'], alloc, put)
        vmap = []   # (oid, xid, paddr)
        root_oid = 1024
        if len(recs) > 14:   # two leaves + index root: exercises the non-leaf walk and the volume omap
            half = len(recs) // 2
            l1, l2 = alloc(), alloc()
            rt = alloc()
            put(l1, node(1025, 4, 2, 0, [(k, val) for _, k, val in recs[:half]], False, False))
            put(l2, node(1026, 4, 2, 0, [(k, val) for _, k, val in recs[half:]], False, False))
            put(rt, node(root_oid, 4, 1, 1, [(recs[0][1], struct.pack('<Q', 1025)), (recs[half][1], struct.pack('<Q', 1026))], False, True))
            vmap = [(1025, 4, l1), (1026, 4, l2), (root_oid, 4, rt)]
        else:
            rt = alloc()
            put(rt, node(root_oid, 4, 3, 0, [(k, val) for _, k, val in recs], False, True))
            vmap = [(root_oid, 4, rt)]
        vmap.sort()
        put(vomt_pa, node(vomt_pa, 4, 7, 0, [(struct.pack('<QQ', o, x), struct.pack('<IIQ', 0, BS, p)) for o, x, p in vmap], True, True))
        b = bytearray(BS)
        objhdr(b, vom_pa, 4, 0x0B)
        struct.pack_into('<IIII', b, 32, 0, 0, 0x40000002, 0x40000002)
        struct.pack_into('<Q', b, 48, vomt_pa)
        put(vom_pa, seal(b))
        b = bytearray(BS)
        objhdr(b, fsoid, 4, 0x0D)
        struct.pack_into('<II', b, 32, 0x42535041, i)
        struct.pack_into('<Q', b, 128, vom_pa)
        struct.pack_into('<Q', b, 136, root_oid)
        struct.pack_into('<QQ', b, 184, counts['files'], counts['dirs'])
        b[240:256] = uuid.UUID(v['uuid']).bytes
        struct.pack_into('<Q', b, 264, 1)   # APFS_FS_UNENCRYPTED
        nm = v['name'].encode()
        b[704:704 + len(nm)] = nm
        struct.pack_into('<H', b, 964, v['role'])
        b[1008:1024] = uuid.UUID(v['group']).bytes if v.get('group') else bytes(16)
        put(sb_pa, seal(b))
        cmap.append((fsoid, 4, sb_pa))
        fsoids.append(fsoid)
        vinfo.append({'name': v['name'], 'uuid': v['uuid'].upper(), 'role': v['role'], 'group': (v.get('group') or '00000000-0000-0000-0000-000000000000').upper(), 'files': counts['files'], 'dirs': counts['dirs']})
    om_pa, omt_pa = alloc(), alloc()
    put(omt_pa, node(omt_pa, 5, 7, 0, [(struct.pack('<QQ', o, x), struct.pack('<IIQ', 0, BS, p)) for o, x, p in sorted(cmap)], True, True))
    b = bytearray(BS)
    objhdr(b, om_pa, 5, 0x0B)
    struct.pack_into('<IIII', b, 32, 0, 0, 0x40000002, 0x40000002)
    struct.pack_into('<Q', b, 48, omt_pa)
    put(om_pa, seal(b))
    total = nxt[0] + 4

    def nxsb(xid):
        b = bytearray(BS)
        objhdr(b, 1, xid, 1)
        struct.pack_into('<IIQ', b, 32, 0x4253584E, BS, total)
        b[72:88] = uuid.UUID(cuuid).bytes
        struct.pack_into('<QQ', b, 88, 2000, xid + 1)
        struct.pack_into('<IIqII', b, 104, 4, 4, 1, 0, 0)   # xp_desc_blocks=4, xp_data_blocks=4, xp_desc_base=1
        struct.pack_into('<Q', b, 160, om_pa)
        struct.pack_into('<I', b, 180, 100)
        for i, o in enumerate(fsoids):
            struct.pack_into('<Q', b, 184 + 8 * i, o)
        return seal(b)

    put(0, nxsb(1))
    put(1, nxsb(3))
    put(2, nxsb(5))
    return total, {'uuid': cuuid.upper(), 'volumes': vinfo, 'xid': 5, 'blocks': total}


def chrp_hdr(sig, name, units):
    nb = name.encode().ljust(12, b'\0')
    h = bytearray([sig, 0, units & 255, units >> 8]) + nb
    s = 0
    for x in list(nb) + [sig, h[2], h[3]]:
        s += x
        if s > 0xFF:
            s = (s & 0xFF) + 1
    h[1] = s
    return bytes(h)


assert chrp_hdr(0x70, 'system', 0x2000)[:4] == bytes([0x70, 0x38, 0x00, 0x20]), 'CHRP rule vs the real log header (system)'
assert chrp_hdr(0x5A, 'nvram', 2)[:4] == bytes([0x5A, 0x82, 0x02, 0x00]), 'CHRP rule vs the real log header (nvram)'


def entries(vs):
    out = b''
    for n, v in vs:
        out += n.encode() + b'=' + (v if isinstance(v, bytes) else v.encode()) + b'\0'
    return out


def nvram_bank(gen, common, system):
    cu, su = (0x60000 - 0x20) // 16, 0x2000
    cbody = chrp_hdr(0x70, 'common', cu) + entries(common)
    sbody = chrp_hdr(0x70, 'system', su) + entries(system)
    cbody = cbody.ljust(cu * 16, b'\0')
    sbody = sbody.ljust(su * 16, b'\0')
    body = struct.pack('<I', gen) + b'\0' * 8 + cbody + sbody
    hdr = chrp_hdr(0x5A, 'nvram', 2) + struct.pack('<I', zlib.adler32(body)) + b''
    out = hdr + struct.pack('<I', gen) + b'\0' * 8 + cbody + sbody
    assert len(out) == 0x80000, len(out)
    return out, {'generation': gen, 'adler': zlib.adler32(body), 'system_used': len(chrp_hdr(0x70, 'system', su) + entries(system)),
                 'bank_sha256': hashlib.sha256(out).hexdigest(), 'common_vars': [n for n, _ in common], 'system_vars': [n for n, _ in system],
                 'system_sha256_used': hashlib.sha256((chrp_hdr(0x70, 'system', su) + entries(system)).ljust(((len(chrp_hdr(0x70, 'system', su) + entries(system)) + 15) // 16) * 16, b'\0')).hexdigest()}


def gpt_disk(path, parts, containers):
    """parts: [(name, type_uuid, first_lba, nbytes)], containers: {idx: bytes}"""
    f = open(path, 'wb')
    f.truncate(DISK_SIZE)
    f.seek(510)
    f.write(b'\x55\xaa')
    ents = bytearray(128 * 128)
    for i, (name, t, first, nbytes) in enumerate(parts):
        e = uuid.UUID(t).bytes_le + uuid.UUID(int=0x1000 + i).bytes_le + struct.pack('<QQQ', first, first + nbytes // 512 - 1, 0) + name.encode('utf-16-le').ljust(72, b'\0')
        ents[i * 128:(i + 1) * 128] = e
    h = bytearray(92)
    h[0:8] = b'EFI PART'
    struct.pack_into('<IIII', h, 8, 0x10000, 92, 0, 0)
    struct.pack_into('<QQQQ', h, 24, 1, DISK_SIZE // 512 - 1, 34, DISK_SIZE // 512 - 34)
    h[56:72] = uuid.UUID('11111111-2222-3333-4444-555555555555').bytes_le
    struct.pack_into('<QIII', h, 72, 2, 128, 128, zlib.crc32(bytes(ents)))
    struct.pack_into('<I', h, 16, zlib.crc32(bytes(h)))
    f.seek(512)
    f.write(h)
    f.seek(1024)
    f.write(bytes(ents))
    for idx, data in containers.items():
        f.seek(parts[idx][2] * 512)
        f.write(data)
    f.close()


APFS_T = '7C3457EF-0000-11AA-AA11-00306543ECAC'
RCVR_T = '52637672-7900-11AA-AA11-00306543ECAC'
GROUP = '3D3287DE-1111-2222-3333-444444444444'


def make(variant, outdir):
    B = variant == 'B'
    nsih = '7A11CC00BB22' if B else 'E019807B00AA11'
    bs_file = None if B else (b'BASESYSTEM-DMG-FIXTURE-' * 300)   # ~6.9 KB: two blocks
    boot = {'usr': {'standalone': {'firmware': ({} if B else {'arm64eBaseSystem.dmg': bs_file})}}, 'System': {'Library': {'Caches': {'com.apple.kernelcaches': {'kernelcache': b'KC' * 50}}}}}
    preboot = {GROUP: {'boot': {nsih: boot}, 'restore': {}}}
    ecid_der = bytes([2, 7]) + ECID.to_bytes(7, 'big')
    lp_name = ('FEEDBEEF99.img4' if B else 'AB12CD34EF.img4')
    lp_data = (b'\x30\x82\x01\x00' + b'NO-ECID-HERE' * 20) if B else (b'\x30\x82\x01\x00' + b'IM4P' + ecid_der + b'TAIL' * 10)
    isc = {GROUP: {'LocalPolicy': {lp_name: lp_data}, 'Other': {}}}
    comp_hash = 'C0DEC0DE00AA11'
    comp_img = {'boot': {comp_hash: {'usr': {'standalone': {'firmware': {'arm64eBaseSystem.dmg': Comp(200000, 0)}}}}, 'System': {'Library': {}}}}
    recov = {GROUP: ({'boot': {'System': {'Library': {}}}} if B else comp_img), 'ABCDEF01-0000-0000-0000-000000000002': {'readme.txt': b'recovery volume fixture\n'}, 'Update': {'restore.log': (b'restore: begin\nrestore: step personalization complete\nERROR: fixture failure at step 3 (not a real error)\nrecovery volume: installed ok\nfinal status: success\n' * 3), 'last_update_result.plist': b'<?xml version="1.0"?>\n<plist><dict><key>Result</key><string>FixtureOK</string></dict></plist>\n'}}
    cs = {}

    def mk(cuuid, vols, nblocks_part):
        img = {}
        total, info = build_container(cuuid, vols, lambda b, d: img.__setitem__(b, d))
        data = bytearray(total * BS)
        for b, d in img.items():
            data[b * BS:(b + 1) * BS] = d
        assert len(data) <= nblocks_part
        return bytes(data), info

    c1, i1 = mk('C0000001-0000-0000-0000-000000000001', [dict(name='iSCPreboot', uuid='A0000001-0000-0000-0000-000000000001', group=GROUP, role=0, tree=isc)], 4 << 20)
    c2, i2 = mk('C0000002-0000-0000-0000-000000000002', [
        dict(name='Macintosh HD', uuid='A0000002-0000-0000-0000-000000000001', group=GROUP, role=1, tree={'usr': {}}),
        dict(name='Data', uuid='A0000002-0000-0000-0000-000000000002', group=GROUP, role=0x40, tree={'Users': {}}),
        dict(name='Preboot', uuid='A0000002-0000-0000-0000-000000000003', group=GROUP, role=0x10, tree=preboot)], 12 << 20)
    c3, i3 = mk('C0000003-0000-0000-0000-000000000003', [dict(name='Recovery', uuid='A0000003-0000-0000-0000-000000000001', group='', role=4, tree=recov)], 4 << 20)
    parts = [('ISC', APFS_T, 2048, 4 << 20), ('Container', APFS_T, 2048 + (4 << 20) // 512, 12 << 20), ('Recovery', RCVR_T, 2048 + (16 << 20) // 512, 4 << 20)]
    gpt_disk(os.path.join(outdir, 'disk%s.img' % variant), parts, {0: c1, 1: c2, 2: c3})
    # aux
    aux = bytearray(AUX_HIDDEN + AUX_GUEST)
    bvA = '%s:%s:%s' % (APFS_T, str(uuid.UUID(int=0x1001)).upper(), GROUP)   # boot-volume = <partition type>:<partition GUID>:<volume group UUID> (Asahi docs layout) -> partition 2 "Container"
    bvB = '%s:%s:%s' % (RCVR_T, str(uuid.UUID(int=0x1002)).upper(), GROUP)   # B points at partition 3 "Recovery"
    sysA = [('auto-boot', 'true'), ('boot-args', '-v'), ('x-escaped', b'\xff\x03'), ('prev-lang:kbd', 'ko-KR:51'), ('boot-volume', bvA)]
    sysB = [('fixture-only-var', 'b'), ('auto-boot', 'true'), ('boot-volume', bvB)]
    b0, n0 = nvram_bank(0x11, [('fixture-common', '1')], sysB if B else sysA)
    b1, n1 = nvram_bank(0x10, [('fixture-common', '0')], [('auto-boot', 'true')])
    aux[AUX_HIDDEN + 0xA00000:AUX_HIDDEN + 0xA00000 + 0x80000] = b0
    aux[AUX_HIDDEN + 0xA80000:AUX_HIDDEN + 0xA80000 + 0x80000] = b1
    auxinfo = None
    if B:
        xc, auxinfo = mk('C0000004-0000-0000-0000-000000000004', [dict(name='xART', uuid='A0000004-0000-0000-0000-000000000001', group='', role=0x100, tree={})], 1 << 20)
        aux[AUX_HIDDEN + 0x200000:AUX_HIDDEN + 0x200000 + len(xc)] = xc
    open(os.path.join(outdir, 'aux%s.img' % variant), 'wb').write(aux)
    return {
        'gpt': [{'name': n, 'type': t, 'first_lba': f, 'last_lba': f + nb // 512 - 1, 'bytes': nb} for n, t, f, nb in parts],
        'containers': {'disk1': i1, 'disk2': i2, 'disk3': i3, 'aux': auxinfo},
        'preboot_nsih': nsih, 'basesystem_present': not B,
        'basesystem_sha256': None if B else hashlib.sha256(bs_file).hexdigest(),
        'localpolicy': {'name': lp_name, 'size': len(lp_data), 'sha256': hashlib.sha256(lp_data).hexdigest(), 'ecid_inside': not B},
        'nvram': {'banks': [dict(n0, aux_off=0xA00000), dict(n1, aux_off=0xA80000)]},
        'group': GROUP,
        'boot_volume': bvB if B else bvA,
    }


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    if os.listdir(out):
        sys.exit('refusing: %s is not empty' % out)
    exp = {'A': make('A', out), 'B': make('B', out)}
    rom = bytes((i * 7 + 3) & 255 for i in range(4096))
    open(os.path.join(out, 'rom.bin'), 'wb').write(rom)
    exp['rom_sha256'] = hashlib.sha256(rom).hexdigest()
    exp['ecid_hex'] = '%016x' % ECID
    json.dump(exp, open(os.path.join(out, 'expected.json'), 'w'), indent=1, sort_keys=True)


if __name__ == '__main__':
    main()

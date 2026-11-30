#!/usr/bin/env python3
"""READ-ONLY dump of the guest NVRAM region of a Henge/vmapple AUX image.

What it reads (layout = Apple "v1v2" / CHRP style, as documented by the public apple-nvram crate, src/v1v2.rs; that this guest uses it is [I], from ledger 135 "I analysis":
header bytes `5a820200 'nvram'`, system section header `70380020`):

  partition (at region start, and a second one 0x10000 later in the crate's flash layout)
    +0   16 B  CHRP header: u8 signature(0x5a for 'nvram'), u8 checksum, u16 size (16-byte units), char name[12]
    +16   4 B  Adler-32 (LE) over bytes 20 .. end of the second section
    +20   4 B  generation (LE); the higher generation is the active partition (tie: the later one)
    +24   8 B  zero
    +32        section 1, then section 2: each = CHRP header (name 'common' or 'system', size counts the 16-byte header) + `name=value\\0` entries, zero padded
  CHRP checksum = 8-bit sum of name[12], signature, size_lo, size_hi with end-around carry.
  Value escape in the crate: 0xFF <n>: n&0x80 clear -> (n&0x7f) zero bytes, set -> (n&0x7f) 0xFF bytes.

Offsets: the AUX data starts after 16 KiB of hidden metadata (host/disk.c, G7AuxCompare.DATA_OFFSET). Ledger/log offsets such as aux_off=0xa00000 are GUEST-visible, so the file offset
is 16384 + 0xa00000. Use --hidden 0 for a file that has no metadata prefix, or --raw for a file that already IS the region (e.g. cut with dd on the device).

SAFETY: the image is opened with mode 'rb' only, never memory-mapped, nothing is created next to it. A test (tools/g7-nvram-dump-test.sh) checks that the image bytes are unchanged and
that the source contains no write-mode open. No variable name is assumed: whatever is in the entries is printed.

Usage: g7-nvram-dump.py IMAGE [--hidden N] [--start 0xa00000] [--end 0xb00000] [--raw] [--max-value 200] [--json]
Exit: 0 = at least one valid partition found, 2 = none found (region printed as hex head), 1 = usage / read error.
"""
import argparse
import json
import sys
import zlib

HEAD = 16


def chrp_add(a, b):
    s = a + b
    return (s & 0xFF) + 1 if s > 0xFF else s


def chrp_sum(name12, sig, size):
    c = 0
    for b in name12:
        c = chrp_add(c, b)
    c = chrp_add(c, sig)
    c = chrp_add(c, size & 0xFF)
    return chrp_add(c, (size >> 8) & 0xFF)


def parse_header(b, off, order):
    """CHRP header at b[off:off+16] -> dict or None (checksum must match)."""
    if off < 0 or off + HEAD > len(b):
        return None
    h = b[off:off + HEAD]
    sig, ck = h[0], h[1]
    size = int.from_bytes(h[2:4], order)
    name12 = bytes(h[4:16])
    if chrp_sum(name12, sig, size) != ck:
        return None
    return {"sig": sig, "ck": ck, "size": size, "bytes": size * 16, "name": name12.rstrip(b"\0").decode("latin-1")}


def unescape(v):
    out = bytearray()
    i = 0
    while i < len(v):
        if v[i] == 0xFF and i + 1 < len(v):
            n = v[i + 1]
            out += (b"\xff" if n & 0x80 else b"\x00") * (n & 0x7F)
            i += 2
        else:
            out.append(v[i])
            i += 1
    return bytes(out)


def parse_entries(b):
    """name=value\\0 entries of one section body (after its 16-byte header); stops at the first empty/'='-less candidate (as the crate does)."""
    ents = []
    i = 0
    while i < len(b):
        z = b.find(b"\0", i)
        if z < 0:
            break
        cand = b[i:z]
        eq = cand.find(b"=")
        if eq < 0:
            break
        ents.append((cand[:eq], unescape(cand[eq + 1:]), cand[eq + 1:]))
        i = z + 1
    return ents


def parse_partition(b, base, order):
    """Partition at b[base:]; returns dict (with 'ok' and 'problems') or None when there is no valid 'nvram' header."""
    h = parse_header(b, base, order)
    if not h or h["name"] != "nvram" or h["sig"] != 0x5A:
        return None
    p = {"offset": base, "order": order, "header": h, "problems": [], "sections": []}
    if base + 32 > len(b):
        p["problems"].append("truncated before +32")
        p["ok"] = False
        return p
    p["adler_stored"] = int.from_bytes(b[base + 16:base + 20], "little")
    p["generation"] = int.from_bytes(b[base + 20:base + 24], "little")
    pos = base + 32
    for _ in range(2):
        sh = parse_header(b, pos, order)
        if not sh or sh["name"] not in ("common", "system") or sh["bytes"] < HEAD or pos + sh["bytes"] > len(b):
            p["problems"].append("section header at +0x%x invalid (bad checksum/name/size or past the region)" % (pos - base))
            break
        body = bytes(b[pos + HEAD:pos + sh["bytes"]])
        p["sections"].append({"offset": pos - base, "header": sh, "entries": parse_entries(body)})
        pos += sh["bytes"]
    p["end"] = pos
    if len(p["sections"]) == 2:
        p["adler_calc"] = zlib.adler32(bytes(b[base + 20:pos])) & 0xFFFFFFFF
        p["adler_ok"] = p["adler_calc"] == p["adler_stored"]
        if not p["adler_ok"]:
            p["problems"].append("Adler-32 mismatch (stored %08x, computed %08x)" % (p["adler_stored"], p["adler_calc"]))
    else:
        p["adler_ok"] = False
    p["ok"] = not p["problems"]
    return p


def show(v, cap):
    s = "".join(chr(c) if 0x20 <= c < 0x7F and c != 0x22 else ("\\x%02x" % c) for c in v[:cap])
    return s + ("...(+%d bytes)" % (len(v) - cap) if len(v) > cap else "")


def find_partitions(region):
    found = []
    for order in ("little", "big"):
        for off in range(0, max(0, len(region) - 31), 16):
            if region[off] != 0x5A:
                continue
            p = parse_partition(region, off, order)
            if p:
                found.append(p)
        if any(p["ok"] for p in found):
            break  # little-endian (the crate's order) explained something; big-endian is only a fallback
    return found


def main(argv):
    ap = argparse.ArgumentParser(description="READ-ONLY dump of the AUX NVRAM region")
    ap.add_argument("image")
    ap.add_argument("--hidden", type=lambda x: int(x, 0), default=16384, help="bytes of hidden metadata before the AUX data (default 16384; 0 = none)")
    ap.add_argument("--start", type=lambda x: int(x, 0), default=0xA00000, help="guest-visible region start (default 0xa00000)")
    ap.add_argument("--end", type=lambda x: int(x, 0), default=0xB00000, help="guest-visible region end (default 0xb00000)")
    ap.add_argument("--raw", action="store_true", help="IMAGE is already just the region (start taken as 0 in the file)")
    ap.add_argument("--max-value", type=int, default=200)
    ap.add_argument("--json", action="store_true")
    a = ap.parse_args(argv)
    if a.end <= a.start:
        print("g7-nvram-dump: --end must be above --start", file=sys.stderr)
        return 1
    fo = 0 if a.raw else a.hidden + a.start
    try:
        with open(a.image, "rb") as f:   # the ONLY open: read-only
            f.seek(0, 2)
            fsize = f.tell()
            f.seek(fo)
            region = f.read(a.end - a.start)
    except OSError as e:
        print("g7-nvram-dump: cannot read %s: %s" % (a.image, e), file=sys.stderr)
        return 1
    if not region:
        print("g7-nvram-dump: nothing at file offset 0x%x (file size 0x%x)" % (fo, fsize), file=sys.stderr)
        return 1
    parts = find_partitions(region)
    good = [p for p in parts if p["ok"]]
    act = None
    if good:
        act = max(good, key=lambda p: (p["generation"], p["offset"]))
    if a.json:
        out = {"file_offset": fo, "region_len": len(region), "partitions": []}
        for p in parts:
            out["partitions"].append({"guest_off": a.start + p["offset"], "ok": p["ok"], "generation": p.get("generation"), "active": p is act, "problems": p["problems"], "byte_order": p["order"],
                                      "sections": [{"name": s["header"]["name"], "bytes": s["header"]["bytes"], "entries": [{"name": n.decode("latin-1"), "value": show(v, a.max_value)} for n, v, _ in s["entries"]]} for s in p["sections"]]})
        print(json.dumps(out, indent=1))
        return 0 if good else 2
    print("g7-nvram-dump: %s file_size=0x%x region guest 0x%x..0x%x = file 0x%x (%d bytes read) [READ-ONLY]" % (a.image, fsize, a.start, a.end, fo, len(region)))
    if not parts:
        print("g7-nvram-dump: NO valid 'nvram' partition header (sig 0x5a, CHRP checksum) found at 16-byte steps in the region [N: format of this image not confirmed]")
        print("g7-nvram-dump: head32=%s" % region[:32].hex())
        nz = sum(1 for c in region if c)
        print("g7-nvram-dump: non-zero bytes in region: %d" % nz)
        return 2
    for p in parts:
        h = p["header"]
        print("partition guest_off=0x%x file_off=0x%x header=%s size=%d units name=%s byte_order=%s generation=%s adler=%s%s" % (
            a.start + p["offset"], fo + p["offset"], bytes(region[p["offset"]:p["offset"] + 4]).hex(), h["size"], h["name"], p["order"], p.get("generation"),
            "ok" if p["adler_ok"] else "BAD", "  ACTIVE" if p is act else ""))
        for pr in p["problems"]:
            print("  PROBLEM: " + pr)
        for s in p["sections"]:
            sh = s["header"]
            print("  section '%s' at +0x%x header=%s size=%d bytes (incl. 16-byte header) entries=%d" % (sh["name"], s["offset"], bytes(region[p["offset"] + s["offset"]:p["offset"] + s["offset"] + 4]).hex(), sh["bytes"], len(s["entries"])))
            for n, v, raw in s["entries"]:
                print("    %s = \"%s\" (%d bytes)" % (n.decode("latin-1"), show(v, a.max_value), len(v)))
    if any(p["order"] == "big" for p in parts):
        print("NOTE: only the BIG-endian size reading explained a header; the crate documents little-endian. Treat as [N].")
    return 0 if good else 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

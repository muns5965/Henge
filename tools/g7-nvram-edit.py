#!/usr/bin/env python3
"""NVRAM variable editor for a COPY of a Henge/vmapple AUX image (CHRP 'nvram' format, see tools/g7-nvram-dump.py). It NEVER modifies IMAGE.

  g7-nvram-edit.py IMAGE --out OUT [--raw|--hidden N --start A --end B] (--set [SECTION:]NAME=VALUE | --delete [SECTION:]NAME)...

Writes a new file OUT (O_EXCL: refused if it exists; refused if it is IMAGE or a hard/sym link of it) = byte-for-byte copy of IMAGE with only the NVRAM partition bytes replaced.
What is rewritten (same rules as the read side; that the guest uses this format and bank rule is [I], from the public apple-nvram crate, not confirmed on a real image):
  * the ACTIVE partition (highest generation) is parsed; entries are edited in memory; section sizes and CHRP section headers are kept;
  * unchanged entries keep their original raw bytes (escapes included), so other variables are preserved byte for byte;
  * values are escaped (0x00 run -> 0xFF n, 0xFF run -> 0xFF 0x80|n); an entry list that no longer fits its section is an error (nothing written);
  * generation = active generation + 1; Adler-32 recomputed over bytes 20..end of the 2nd section; the header/size/name of the partition are kept;
  * target = the OTHER valid partition when there is one (bank flip), else the active partition in place.
VALUE accepts plain text, or 0x<hex> for raw bytes. SECTION defaults to 'system' ('common' or 'system'). --set on a name that exists replaces it in place; a new name is appended.
Exit: 0 written, 1 usage/IO error, 2 refused (no valid partition, does not fit, name not found for --delete).
"""
import argparse
import importlib.util
import os
import shutil
import sys
import zlib

sys.dont_write_bytecode = True   # importing the dump tool must not leave a __pycache__ next to it

_here = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location("g7_nvram_dump", os.path.join(_here, "g7-nvram-dump.py"))
dump = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(dump)


def escape(v):
    out = bytearray()
    i = 0
    while i < len(v):
        b = v[i]
        if b in (0x00, 0xFF):
            n = 1
            while i + n < len(v) and v[i + n] == b and n < 0x7F:
                n += 1
            out += bytes([0xFF, (0x80 if b == 0xFF else 0) | n])
            i += n
        else:
            out.append(b)
            i += 1
    return bytes(out)


def raw_entries(region, base, sec):
    """[(name, raw_value_bytes)] of a parsed section, in file order (raw = still escaped)."""
    return [(n, raw) for n, _v, raw in sec["entries"]]


def edit_region(region, ops):
    """region: bytes. ops: [("set"|"delete", section, name(bytes), value(bytes|None))]. Returns (new_region, info) or raises ValueError."""
    parts = dump.find_partitions(region)
    good = [p for p in parts if p["ok"]]
    if not good:
        raise ValueError("no valid 'nvram' partition (checksum/Adler) in the region; nothing written")
    act = max(good, key=lambda p: (p["generation"], p["offset"]))
    others = [p for p in good if p is not act]
    target = max(others, key=lambda p: p["offset"]) if others else act
    if act["order"] != "little":
        raise ValueError("only the little-endian reading explained this partition; not confirmed, refusing to write")
    secs = {s["header"]["name"]: [(n, raw) for n, _v, raw in s["entries"]] for s in act["sections"]}
    for op, sname, name, val in ops:
        if sname not in secs:
            raise ValueError("section '%s' not in the partition" % sname)
        lst = secs[sname]
        idx = next((i for i, (n, _) in enumerate(lst) if n == name), None)
        if op == "delete":
            if idx is None:
                raise ValueError("variable %s/%s not found" % (sname, name.decode("latin-1")))
            del lst[idx]
        else:
            ent = (name, escape(val))
            if idx is None:
                lst.append(ent)
            else:
                lst[idx] = ent
    out = bytearray(region)
    pos = act["offset"] + 32
    new_body = bytearray()
    for s in act["sections"]:
        sh = s["header"]
        body = b"".join(n + b"=" + raw + b"\0" for n, raw in secs[sh["name"]])
        cap = sh["bytes"] - 16
        if len(body) > cap:
            raise ValueError("section '%s' is full: %d bytes needed, %d available; nothing written" % (sh["name"], len(body), cap))
        hdr = bytes(region[act["offset"] + s["offset"]:act["offset"] + s["offset"] + 16])
        new_body += hdr + body + b"\0" * (cap - len(body))
    t = target["offset"]
    out[t:t + 16] = region[act["offset"]:act["offset"] + 16]            # partition header
    gen = (act["generation"] + 1) & 0xFFFFFFFF
    out[t + 20:t + 24] = gen.to_bytes(4, "little")
    out[t + 24:t + 32] = region[act["offset"] + 24:act["offset"] + 32]
    out[t + 32:t + 32 + len(new_body)] = new_body
    end = t + 32 + len(new_body)
    out[t + 16:t + 20] = (zlib.adler32(bytes(out[t + 20:end])) & 0xFFFFFFFF).to_bytes(4, "little")
    return bytes(out), {"from_offset": act["offset"], "to_offset": t, "generation": gen, "in_place": target is act}


def parse_spec(s, need_value):
    sec = "system"
    if ":" in s.split("=", 1)[0]:
        sec, s = s.split(":", 1)
    if need_value:
        if "=" not in s:
            raise ValueError("--set needs NAME=VALUE")
        n, v = s.split("=", 1)
        val = bytes.fromhex(v[2:]) if v.startswith("0x") else v.encode("utf-8")
    else:
        n, val = s, None
    if not n or b"=" in n.encode() or "\0" in n:
        raise ValueError("bad variable name")
    if sec not in ("common", "system"):
        raise ValueError("section must be common or system")
    return sec, n.encode("latin-1"), val


def main(argv):
    ap = argparse.ArgumentParser(description="edit NVRAM variables in a COPY of an AUX image")
    ap.add_argument("image")
    ap.add_argument("--out", required=True)
    ap.add_argument("--hidden", type=lambda x: int(x, 0), default=16384)
    ap.add_argument("--start", type=lambda x: int(x, 0), default=0xA00000)
    ap.add_argument("--end", type=lambda x: int(x, 0), default=0xB00000)
    ap.add_argument("--raw", action="store_true")
    ap.add_argument("--set", action="append", default=[])
    ap.add_argument("--delete", action="append", default=[])
    a = ap.parse_args(argv)
    if not a.set and not a.delete:
        print("g7-nvram-edit: nothing to do (--set / --delete)", file=sys.stderr)
        return 1
    try:
        ops = []
        for s in a.set:
            sec, n, v = parse_spec(s, True)
            ops.append(("set", sec, n, v))
        for s in a.delete:
            sec, n, _ = parse_spec(s, False)
            ops.append(("delete", sec, n, None))
    except ValueError as e:
        print("g7-nvram-edit: %s" % e, file=sys.stderr)
        return 1
    try:
        if os.path.lexists(a.out):
            print("g7-nvram-edit: --out already exists, refusing to overwrite", file=sys.stderr)
            return 1
        fo = 0 if a.raw else a.hidden + a.start
        with open(a.image, "rb") as f:
            f.seek(fo)
            region = f.read(a.end - a.start)
    except OSError as e:
        print("g7-nvram-edit: %s" % e, file=sys.stderr)
        return 1
    try:
        new, info = edit_region(region, ops)
    except ValueError as e:
        print("g7-nvram-edit: REFUSED: %s" % e, file=sys.stderr)
        return 2
    try:
        fd = os.open(a.out, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o644)
        with os.fdopen(fd, "wb") as o, open(a.image, "rb") as src:
            shutil.copyfileobj(src, o, 1 << 20)
            o.seek(fo)
            o.write(new)
    except OSError as e:
        print("g7-nvram-edit: %s" % e, file=sys.stderr)
        return 1
    print("g7-nvram-edit: wrote %s (copy of %s; image unchanged): partition 0x%x -> 0x%x generation %d%s" % (a.out, a.image, info["from_offset"], info["to_offset"], info["generation"], " (in place)" if info["in_place"] else " (bank flip)"))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

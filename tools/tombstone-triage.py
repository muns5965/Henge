#!/usr/bin/env python3
"""Reads an Android native-crash tombstone (the protobuf .pb the app keeps in g7exitinfo/, or a text tombstone) and prints what decides a SIGILL question:
signal, si_code, fault address, pc, the instruction word at pc (when the tombstone dump has it), the mapping that contains pc, the backtrace with build ids, x28 (the
engine's HvCpu pointer inside translated code) and the commands to decode the instruction and to find the code in an unstripped library.

Run it as:  python3 -I tools/tombstone-triage.py [--regs] [--no-llvm] [--lib-name SUBSTRING] <tombstone.pb | tombstone.txt>
--lib-name: part of the file name of the runner library whose build id is reported (default: g7runner).
No third-party package is used: the protobuf wire format is decoded here (varint, 64-bit, length-delimited, 32-bit) for the few fields below, numbered as in the AOSP
system/core/debuggerd/proto/tombstone.proto (Tombstone 1 arch, 5 pid, 6 tid, 9 command_line, 10 signal_info, 14 abort_message, 16 threads (map), 17 memory_mappings, 20 process_uptime;
Signal 1 number, 2 name, 3 code, 4 code_name, 8 has_fault_address, 9 fault_address; Thread 1 id, 2 name, 3 registers, 4 current_backtrace, 5 memory_dump;
BacktraceFrame 1 rel_pc, 2 pc, 3 sp, 4 function_name, 5 function_offset, 6 file_name, 7 file_map_offset, 8 build_id; MemoryDump 1 register_name, 2 mapping_name, 3 begin_address, 4 memory;
MemoryMapping 1 begin, 2 end, 3 offset, 4 read, 5 write, 6 execute, 7 mapping_name, 8 build_id, 9 load_bias; Register 1 name, 2 u64).
It was tested only on a protobuf built by tools/tombstone-triage-test.sh (a synthetic one); it has NOT been tested on a real tombstone. A field it does not know is skipped.
If llvm-mc is on PATH it also says whether the instruction word is valid for an Armv8.2-A core (with FP16, DotProd, LSE, RCpc, RDM, CRC, AES, SHA1/2) and for a full Armv8.5-A+ set;
--no-llvm turns that off. The command-line of the crashed process is NOT printed (only its first word, the program name)."""
import os
import re
import shutil
import struct
import subprocess
import sys

SIGILL_CODES = {1: "ILL_ILLOPC (illegal opcode)", 2: "ILL_ILLOPN (illegal operand)", 3: "ILL_ILLADR", 4: "ILL_ILLTRP", 5: "ILL_PRVOPC", 6: "ILL_PRVREG", 7: "ILL_COPROC", 8: "ILL_BADSTK"}
SIGSEGV_CODES = {1: "SEGV_MAPERR (address not mapped)", 2: "SEGV_ACCERR (permission)", 8: "SEGV_MTESERR"}
ARCH = {0: "ARM32", 1: "ARM64", 2: "X86", 3: "X86_64", 4: "RISCV64", 5: "NONE"}

# the two feature sets used to judge an instruction word (llvm names): what a Cortex-A78 / A55 class core is documented to have at most, and a full recent set
MATTR_V82 = "+v8.2a,+fullfp16,+lse,+rdm,+crc,+aes,+sha2,+dotprod,+rcpc,+ras"
MATTR_FULL = "+v8.5a,+all"


class Wire(Exception):
    pass


def varint(b, i):
    r = 0
    s = 0
    while True:
        if i >= len(b):
            raise Wire("truncated varint")
        c = b[i]
        i += 1
        r |= (c & 0x7F) << s
        if not c & 0x80:
            return r, i
        s += 7
        if s > 70:
            raise Wire("varint too long")


def fields(b):
    """Yields (field number, wire type, value) of one message; a length-delimited value is bytes."""
    i = 0
    n = len(b)
    while i < n:
        key, i = varint(b, i)
        f, w = key >> 3, key & 7
        if w == 0:
            v, i = varint(b, i)
        elif w == 1:
            if i + 8 > n:
                raise Wire("truncated 64-bit")
            v = struct.unpack_from("<Q", b, i)[0]
            i += 8
        elif w == 2:
            ln, i = varint(b, i)
            if i + ln > n:
                raise Wire("truncated length-delimited")
            v = bytes(b[i:i + ln])
            i += ln
        elif w == 5:
            if i + 4 > n:
                raise Wire("truncated 32-bit")
            v = struct.unpack_from("<I", b, i)[0]
            i += 4
        else:
            raise Wire("wire type %d" % w)
        yield f, w, v


def s32(v):
    v &= 0xFFFFFFFF
    return v - (1 << 32) if v & 0x80000000 else v


def txt(v):
    return v.decode("utf-8", "replace") if isinstance(v, bytes) else str(v)


def parse_frame(b):
    d = {"rel_pc": 0, "pc": 0, "sp": 0, "function": "", "function_offset": 0, "file": "", "map_offset": 0, "build_id": ""}
    for f, w, v in fields(b):
        if f == 1: d["rel_pc"] = v
        elif f == 2: d["pc"] = v
        elif f == 3: d["sp"] = v
        elif f == 4: d["function"] = txt(v)
        elif f == 5: d["function_offset"] = v
        elif f == 6: d["file"] = txt(v)
        elif f == 7: d["map_offset"] = v
        elif f == 8: d["build_id"] = txt(v)
    return d


def parse_thread(b):
    t = {"id": 0, "name": "", "regs": [], "frames": [], "dumps": []}
    for f, w, v in fields(b):
        if f == 1: t["id"] = s32(v)
        elif f == 2: t["name"] = txt(v)
        elif f == 3:
            name, val = "", 0
            for rf, rw, rv in fields(v):
                if rf == 1: name = txt(rv)
                elif rf == 2: val = rv
            t["regs"].append((name, val))
        elif f == 4: t["frames"].append(parse_frame(v))
        elif f == 5:
            dm = {"reg": "", "mapping": "", "begin": 0, "mem": b""}
            for mf, mw, mv in fields(v):
                if mf == 1: dm["reg"] = txt(mv)
                elif mf == 2: dm["mapping"] = txt(mv)
                elif mf == 3: dm["begin"] = mv
                elif mf == 4: dm["mem"] = mv
            t["dumps"].append(dm)
    return t


def parse_mapping(b):
    m = {"begin": 0, "end": 0, "offset": 0, "r": 0, "w": 0, "x": 0, "name": "", "build_id": "", "load_bias": 0}
    for f, w, v in fields(b):
        if f == 1: m["begin"] = v
        elif f == 2: m["end"] = v
        elif f == 3: m["offset"] = v
        elif f == 4: m["r"] = v
        elif f == 5: m["w"] = v
        elif f == 6: m["x"] = v
        elif f == 7: m["name"] = txt(v)
        elif f == 8: m["build_id"] = txt(v)
        elif f == 9: m["load_bias"] = v
    return m


def parse_pb(data):
    t = {"arch": None, "pid": 0, "tid": 0, "uptime": None, "cmd0": "", "abort": "", "sig": None, "threads": {}, "maps": [], "unknown_top": 0}
    for f, w, v in fields(data):
        if f == 1 and w == 0: t["arch"] = v
        elif f == 5 and w == 0: t["pid"] = v
        elif f == 6 and w == 0: t["tid"] = v
        elif f == 9 and w == 2 and not t["cmd0"]: t["cmd0"] = os.path.basename(txt(v).split(" ")[0])
        elif f == 14 and w == 2: t["abort"] = txt(v)
        elif f == 20 and w == 0: t["uptime"] = v
        elif f == 10 and w == 2:
            s = {"number": 0, "name": "", "code": 0, "code_name": "", "has_fault": 0, "fault": 0}
            for sf, sw, sv in fields(v):
                if sf == 1: s["number"] = s32(sv)
                elif sf == 2: s["name"] = txt(sv)
                elif sf == 3: s["code"] = s32(sv)
                elif sf == 4: s["code_name"] = txt(sv)
                elif sf == 8: s["has_fault"] = sv
                elif sf == 9: s["fault"] = sv
            t["sig"] = s
        elif f == 16 and w == 2:   # map<uint32, Thread>: an entry message with key = 1, value = 2
            key, val = 0, None
            for ef, ew, ev in fields(v):
                if ef == 1: key = ev
                elif ef == 2: val = parse_thread(ev)
            if val is not None:
                t["threads"][key] = val
        elif f == 17 and w == 2: t["maps"].append(parse_mapping(v))
        else: t["unknown_top"] += 1
    return t


def parse_text(s):
    """A text tombstone: only the lines this tool needs."""
    t = {"arch": 1 if "ABI: 'arm64'" in s else None, "pid": 0, "tid": 0, "uptime": None, "cmd0": "", "abort": "", "sig": None, "threads": {}, "maps": [], "unknown_top": 0}
    m = re.search(r"pid: (\d+), tid: (\d+), name: (\S*)\s+>>> (\S+)", s)
    if m:
        t["pid"], t["tid"], t["cmd0"] = int(m.group(1)), int(m.group(2)), os.path.basename(m.group(4))
    m = re.search(r"signal (\d+) \((\w+)\), code (-?\d+) \(([^)]*)\)(?:, fault addr (0x[0-9a-fA-F]+|--------))?", s)
    if m:
        fa = m.group(5)
        t["sig"] = {"number": int(m.group(1)), "name": m.group(2), "code": int(m.group(3)), "code_name": m.group(4), "has_fault": 1 if fa and fa != "--------" else 0, "fault": int(fa, 16) if fa and fa != "--------" else 0}
    th = {"id": t["tid"], "name": "", "regs": [], "frames": [], "dumps": []}
    for r in re.finditer(r"\b(x\d+|sp|lr|pc|pst)\s+([0-9a-f]{16})\b", s.split("backtrace:")[0]):
        if not any(n == r.group(1) for n, _ in th["regs"]):
            th["regs"].append((r.group(1), int(r.group(2), 16)))
    for r in re.finditer(r"#(\d+) pc ([0-9a-f]+)\s+(\S+)(?: \(([^)]*)\))?(?: \(BuildId: ([0-9a-f]+)\))?", s):
        fn = r.group(4) or ""
        fo = 0
        mm = re.match(r"(.*)\+(\d+)$", fn)
        if mm:
            fn, fo = mm.group(1), int(mm.group(2))
        th["frames"].append({"rel_pc": int(r.group(2), 16), "pc": 0, "sp": 0, "function": fn, "function_offset": fo, "file": r.group(3), "map_offset": 0, "build_id": r.group(5) or ""})
    t["threads"][t["tid"]] = th
    return t


def reg(th, name):
    for n, v in th["regs"]:
        if n == name:
            return v
    return None


def decode_with_llvm(word):
    """(text under the v8.2 set, text under the full set) or None when llvm-mc is not on PATH. The word goes in through stdin."""
    mc = shutil.which("llvm-mc") or shutil.which("llvm-mc-18")
    if not mc:
        return None
    out = []
    for attr in (MATTR_V82, MATTR_FULL):
        try:
            p = subprocess.run([mc, "--disassemble", "--triple=aarch64", "--mattr=" + attr], input=("0x%02x 0x%02x 0x%02x 0x%02x\n" % tuple(struct.pack("<I", word))).encode(), capture_output=True, timeout=20)
            lines = [l.strip() for l in p.stdout.decode("utf-8", "replace").splitlines() if l.strip() and not l.strip().startswith(".text")]
            out.append(lines[0] if lines and p.returncode == 0 and not p.stderr else ("<invalid under this set>" if p.stderr or not lines else lines[0]))
        except (OSError, subprocess.SubprocessError):
            return None
    return out[0], out[1]


def note_generic(text):
    """llvm prints a system instruction it has no name for in the generic form (msr S0_0_C4_C0_0, xzr). That is only a placeholder, NOT a statement that a core without
    the feature runs it: the encoding is unallocated there and raises SIGILL (CFINV, AXFLAG, XAFLAG and SETF8/16 are system or flag instructions of this kind)."""
    if re.match(r"^(msr|mrs|sys|sysl)\s.*\bS\d_\d_C\d+_C\d+_\d", text):
        return "   [generic system-register form: a placeholder, NOT proof that a core without the feature runs it]"
    return ""


def main(argv):
    show_regs = "--regs" in argv
    no_llvm = "--no-llvm" in argv
    hint = "g7runner"
    rest = list(argv[1:])
    if "--lib-name" in rest:
        k = rest.index("--lib-name")
        if k + 1 >= len(rest):
            print("--lib-name needs a value")
            return 64
        hint = rest[k + 1]
        del rest[k:k + 2]
    args = [a for a in rest if not a.startswith("--")]
    if len(args) != 1:
        print("usage: python3 -I tools/tombstone-triage.py [--regs] [--no-llvm] [--lib-name SUBSTRING] <tombstone.pb | tombstone.txt>")
        return 64
    try:
        with open(args[0], "rb") as fh:
            data = fh.read()
    except OSError as e:
        print("cannot read %s: %s" % (args[0], e.strerror))
        return 2
    head = data[:4096]
    is_text = (b"*** *** ***" in head or b"signal " in head and b"pid:" in head) and all(c in b"\t\n\r" or 32 <= c < 127 or c >= 128 for c in head)
    try:
        t = parse_text(data.decode("utf-8", "replace")) if is_text else parse_pb(data)
    except Wire as e:
        print("not a decodable protobuf tombstone (%s); size %d bytes" % (e, len(data)))
        return 3
    print("file: %s (%d bytes, %s)" % (os.path.basename(args[0]), len(data), "text tombstone" if is_text else "protobuf tombstone"))
    print("arch: %s   pid: %d   tid: %d   program: %s%s" % (ARCH.get(t["arch"], "?"), t["pid"], t["tid"], t["cmd0"] or "?", "" if t["uptime"] is None else "   process_uptime_s: %d" % t["uptime"]))
    s = t["sig"]
    if not s:
        print("signal: (none found in this file)")
        return 4
    codes = SIGILL_CODES if s["number"] == 4 else SIGSEGV_CODES if s["number"] == 11 else {}
    print("signal: %d %s   code: %d %s%s" % (s["number"], s["name"], s["code"], s["code_name"], "" if s["code_name"] or s["code"] not in codes else " " + codes[s["code"]]))
    print("fault address: %s" % ("0x%x" % s["fault"] if s["has_fault"] else "none given"))
    if t["abort"]:
        print("abort message: %s" % t["abort"][:300])
    th = t["threads"].get(t["tid"]) or (next(iter(t["threads"].values())) if t["threads"] else None)
    pc = None
    if th:
        pc = reg(th, "pc")
        print("crashing thread: %d %s" % (th["id"], th["name"]))
        print("pc: %s   sp: %s   lr: %s   x28: %s" % tuple("0x%x" % v if v is not None else "?" for v in (pc, reg(th, "sp"), reg(th, "lr"), reg(th, "x28"))))
        if show_regs:
            for n, v in th["regs"]:
                print("  %-4s 0x%016x" % (n, v))
    if s["number"] == 4 and s["has_fault"] and pc is not None and s["fault"] != pc:
        print("note: SIGILL normally reports the faulting pc as the fault address; here they differ (fault 0x%x, pc 0x%x)" % (s["fault"], pc))
    # the mapping that contains pc
    mp = None
    if pc is not None:
        for m in t["maps"]:
            if m["begin"] <= pc < m["end"]:
                mp = m
        if mp:
            perms = ("r" if mp["r"] else "-") + ("w" if mp["w"] else "-") + ("x" if mp["x"] else "-")
            print("pc is in: %s  %s  [0x%x-0x%x) offset 0x%x load_bias 0x%x build_id %s" % (mp["name"] or "(anonymous)", perms, mp["begin"], mp["end"], mp["offset"], mp["load_bias"], mp["build_id"] or "-"))
            if "henge-jit" in mp["name"]:
                print("  -> pc is in the engine's JIT region (translated guest code). Most guest instructions are copied into it unchanged, so the word at pc is very likely a GUEST instruction"
                      " that this host cannot run (docs/research/host-cpu-compat-a78-2026-12-13.md). The library offset below does not apply.")
            elif ".so" in mp["name"] or mp["name"].startswith("/"):
                off = pc - mp["begin"] + mp["offset"]
                print("  -> pc is in a file mapping: file offset 0x%x (rel_pc in the unstripped library = pc - load_bias = 0x%x)" % (off, pc - mp["load_bias"]))
        else:
            print("pc is in: no mapping listed in this file" if t["maps"] else "pc is in: (no memory mappings in this file)")
    # the instruction word
    word = None
    if th and pc is not None:
        for dm in th["dumps"]:
            if dm["begin"] <= pc and pc + 4 <= dm["begin"] + len(dm["mem"]):
                word = struct.unpack_from("<I", dm["mem"], pc - dm["begin"])[0]
                print("instruction word at pc: 0x%08x   (from the memory dump near %s)" % (word, dm["reg"] or "?"))
                break
    if word is None and pc is not None and th:
        print("instruction word at pc: NOT in this file (no memory dump covers pc)" + ("" if not (mp and "henge-jit" in mp["name"]) else "; the translated block is gone with the process"))
    if word is not None and not no_llvm:
        r = decode_with_llvm(word)
        if r is None:
            print("  (llvm-mc is not on PATH; decode by hand:  printf '0x%02x 0x%02x 0x%02x 0x%02x' | llvm-mc --disassemble --triple=aarch64 --mattr=%s)" % (word & 255, word >> 8 & 255, word >> 16 & 255, word >> 24, MATTR_FULL))
        else:
            print("  under an Armv8.2-A set (FP16, DotProd, LSE, RCpc, RDM, CRC, AES, SHA1/2): %s%s" % (r[0], note_generic(r[0])))
            print("  under a full Armv8.5-A+ set                                       : %s%s" % (r[1], note_generic(r[1])))
    # backtrace
    if th and th["frames"]:
        print("backtrace (%d frames):" % len(th["frames"]))
        for i, fr in enumerate(th["frames"][:16]):
            print("  #%02d rel_pc 0x%x pc 0x%x  %s  %s%s  build_id %s" % (i, fr["rel_pc"], fr["pc"], fr["file"] or "?", fr["function"] or "(no symbol)", "+%d" % fr["function_offset"] if fr["function"] else "", fr["build_id"] or "-"))
    # the runner library, wherever it is mapped
    seen = set()
    for m in t["maps"]:
        if hint in m["name"] and m["build_id"] and m["build_id"] not in seen:
            seen.add(m["build_id"])
            print("runner library build id: %s (%s)" % (m["build_id"], m["name"]))
    if th and pc is not None and mp and mp["name"] and "henge-jit" not in mp["name"] and mp["build_id"]:
        rel = pc - mp["load_bias"]
        print("to see the code (unstripped library of THE SAME build id only):  llvm-objdump -d --start-address=0x%x --stop-address=0x%x <unstripped.so>   and   llvm-addr2line -f -e <unstripped.so> 0x%x" % (rel - 32, rel + 32, rel))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

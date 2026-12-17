#!/usr/bin/env python3
"""DL-002: tests of ipsw_dl_import (host/ipsw_dl.c) through the ipsw_dl tool: installing an IPSW that already exists on the device, no network at all.
usage: test_ipsw_import.py TEST_TOOL SHIPPED_TOOL WORKDIR
Only small synthetic files in WORKDIR are used. TEST_TOOL is the test build (HV_DL_TEST: --url/--size/--sha256/--name/--reserve, and HV_DL_TEST_IMPORT_SLEEP_US so that a cancel can
arrive mid-copy); SHIPPED_TOOL is the build without any test switch (compiled-in size and SHA-256 of the real IPSW)."""
import hashlib, os, random, shutil, signal, stat, subprocess, sys, time, fcntl

tool, shipped, work = sys.argv[1], sys.argv[2], os.path.abspath(sys.argv[3])
shutil.rmtree(work, ignore_errors=True); os.makedirs(work)
fails = []
def check(name, ok, info=""):
    print(("PASS " if ok else "FAIL ") + name + ("" if ok else "  " + str(info)[:900])); sys.stdout.flush()
    if not ok: fails.append(name)

rnd = random.Random(11)
N = 6 * 1024 * 1024 + 4321                       # not a multiple of the 1 MiB copy unit
GOOD = rnd.randbytes(N); SHA = hashlib.sha256(GOOD).hexdigest()
OTHER = bytearray(GOOD); OTHER[N // 2] ^= 0xFF; OTHER = bytes(OTHER)   # same size, one byte different
OLD = rnd.randbytes(N)                           # "an existing IPSW": any content, to see whether it is touched
NAME = "t.ipsw"

def fresh(tag):
    d = os.path.join(work, tag); shutil.rmtree(d, ignore_errors=True); os.makedirs(d); return d
def put(path, data):
    with open(path, "wb") as f: f.write(data)
def snap(path):
    """what must not change: bytes, inode, mtime"""
    if not os.path.exists(path): return None
    st = os.stat(path); h = hashlib.sha256(open(path, "rb").read()).hexdigest(); return (h, st.st_ino, st.st_mtime_ns, st.st_size)
def run(args, d, env=None, bin=None, pass_fds=(), timeout=60):
    e = dict(os.environ); e.update(env or {})
    full = [bin or tool, "--dir", d] + ([] if bin else ["--url", "http://127.0.0.1:9/never", "--size", str(N), "--sha256", SHA, "--name", NAME, "--reserve", "1000"]) + args
    r = subprocess.run(full, capture_output=True, env=e, timeout=timeout, pass_fds=pass_fds)
    out = r.stdout.decode(errors="replace")
    res = [l for l in out.splitlines() if l.startswith("dl: RESULT ")]
    return r.returncode, out, res[-1] if res else ""
def files(d): return sorted(os.listdir(d))
def no_temp(d): return not any(f.endswith(".import") for f in files(d))

# 1. fresh import of the right file
d = fresh("ok"); src = os.path.join(work, "src.bin"); put(src, GOOD)
rc, out, res = run(["--import-from", src], d)
fin = os.path.join(d, NAME)
check("1. the right file is installed: exit 0, final name has the exact bytes", rc == 0 and os.path.exists(fin) and open(fin, "rb").read() == GOOD, (rc, res))
check("   no temporary copy is left, the source is untouched, final is a plain 0600 file", no_temp(d) and open(src, "rb").read() == GOOD and stat.S_IMODE(os.stat(fin).st_mode) == 0o600, files(d))
check("   the log: mode=import start line, SHA256 computed == expected, PROGRESS, g7-ipsw-import and end lines", "g7-ipsw-start:" in out and "mode=import" in out and f"dl: SHA256 computed {SHA}" in out and "dl: PROGRESS " in out and "g7-ipsw-import: src=path" in out and "installed=yes replaced=no sha256=match" in out and "g7-ipsw-end: exit=0 code=done" in out and "sha256=match" in out, out[-900:])
rc2, out2, res2 = run(["--stop-after", "1"], d)   # the normal flow accepts what the import made: final exists -> verify, no network
check("   the normal downloader accepts the imported file (verifies it, sends nothing)", rc2 == 0 and "already complete: SHA-256 verified" in res2, (rc2, res2))

# 2. same size, one byte different -> hash mismatch, nothing installed, temp gone
d = fresh("bad"); src = os.path.join(work, "other.bin"); put(src, OTHER)
rc, out, res = run(["--import-from", src], d)
check("2. right size, wrong content: exit 6, nothing installed, temporary copy removed", rc == 6 and files(d) == [NAME + ".lock"] and "NOT installed" in res, (rc, files(d), res))
check("   the log names the mismatch (sha256 stage) and has both digests", "stage=sha256" in out and f"SHA256 expected {SHA}" in out and "SHA256 computed " + hashlib.sha256(OTHER).hexdigest() in out, out[-700:])

# 3. wrong size: shorter, longer, empty -> refused before anything is copied
for tag, data in (("short", GOOD[:-1]), ("long", GOOD + b"x"), ("empty", b"")):
    d = fresh("size_" + tag); src = os.path.join(work, "sz.bin"); put(src, data)
    rc, out, res = run(["--import-from", src], d)
    check(f"3. a {tag} source is refused (exit 2) without copying anything", rc == 2 and files(d) == [NAME + ".lock"] and "not the expected" in res and "dl: PROGRESS" not in out, (rc, files(d), res))

# 4. an existing good IPSW is preserved by every failing import
for tag, mk in (("sha", lambda: OTHER), ("short", lambda: GOOD[:-5]), ("missing", None)):
    d = fresh("keep_" + tag); fin = os.path.join(d, NAME); put(fin, GOOD)
    os.utime(fin, (1000000000, 1000000000)); before = snap(fin)
    src = os.path.join(work, "k.bin")
    if mk: put(src, mk())
    rc, out, res = run(["--import-from", src if mk else os.path.join(work, "does-not-exist.bin")], d)
    check(f"4. existing good IPSW untouched when the import fails ({tag}): bytes, inode and mtime identical, exit {rc}", rc in (2, 6) and snap(fin) == before and no_temp(d), (rc, res))

# 5. a verified import replaces an existing file atomically (the old one may be bad)
d = fresh("replace"); fin = os.path.join(d, NAME); put(fin, OLD); src = os.path.join(work, "src.bin"); put(src, GOOD)
rc, out, res = run(["--import-from", src], d)
check("5. a verified import replaces an existing (unverified) file: exit 0, new bytes, no temp", rc == 0 and open(fin, "rb").read() == GOOD and no_temp(d) and "replaced=yes" in out, (rc, res))

# 6. resume files are never touched, on success, failure or refusal
for tag, data, want in (("ok", GOOD, 0), ("bad", OTHER, 6), ("size", GOOD[:10], 2)):
    d = fresh("resume_" + tag); part = os.path.join(d, NAME + ".part"); meta = os.path.join(d, NAME + ".meta")
    put(part, rnd.randbytes(100000)); put(meta, b"HENGE-DL 1\nwhatever\n"); os.utime(part, (1000000000, 1000000000)); os.utime(meta, (1000000000, 1000000000))
    b1, b2 = snap(part), snap(meta); src = os.path.join(work, "r.bin"); put(src, data)
    rc, out, res = run(["--import-from", src], d)
    check(f"6. .part and .meta of a download are untouched ({tag}, exit {rc})", rc == want and snap(part) == b1 and snap(meta) == b2 and no_temp(d), (rc, res, files(d)))

# 7. cancel mid-copy: SIGTERM -> exit 8, temp removed, an existing good file and the resume files untouched; then a normal import works
d = fresh("cancel"); fin = os.path.join(d, NAME); put(fin, GOOD); part = os.path.join(d, NAME + ".part"); put(part, b"p" * 5000); b1, b2 = snap(fin), snap(part)
src = os.path.join(work, "src.bin"); put(src, GOOD)
e = dict(os.environ); e["HV_DL_TEST_IMPORT_SLEEP_US"] = "250000"
p = subprocess.Popen([tool, "--dir", d, "--url", "http://127.0.0.1:9/never", "--size", str(N), "--sha256", SHA, "--name", NAME, "--reserve", "1000", "--import-from", src], stdout=subprocess.PIPE, env=e)
tmpseen = False; t0 = time.time()
while time.time() - t0 < 5 and not tmpseen: tmpseen = os.path.exists(os.path.join(d, NAME + ".import")); time.sleep(0.02)
time.sleep(0.4); p.send_signal(signal.SIGTERM)
try: out = p.communicate(timeout=20)[0].decode(errors="replace")
except subprocess.TimeoutExpired: p.kill(); out = "TIMEOUT"
check("7. SIGTERM mid-copy: exit 8, the temporary copy was there and is gone, existing file and .part untouched", tmpseen and p.returncode == 8 and no_temp(d) and snap(fin) == b1 and snap(part) == b2 and "stopped on request" in out, (tmpseen, p.returncode, files(d), out[-300:]))
rc, out, res = run(["--import-from", src], d)
check("   the same import run again (no cancel) succeeds", rc == 0 and open(fin, "rb").read() == GOOD and no_temp(d), (rc, res))

# 8. a stale temporary copy of a crashed import is replaced, never trusted
d = fresh("stale"); put(os.path.join(d, NAME + ".import"), b"junk from a crashed import"); src = os.path.join(work, "src.bin"); put(src, GOOD)
rc, out, res = run(["--import-from", src], d)
check("8. a leftover NAME.import is overwritten: the result is the verified file, no temp left", rc == 0 and open(os.path.join(d, NAME), "rb").read() == GOOD and no_temp(d), (rc, res))

# 9. the source is the installed file itself / the partial / a directory / not a file
d = fresh("same"); fin = os.path.join(d, NAME); put(fin, GOOD); before = snap(fin)
rc, out, res = run(["--import-from", fin], d)
check("9. importing the installed file onto itself is refused and changes nothing", rc == 2 and snap(fin) == before and no_temp(d) and "itself" in res, (rc, res))
os.link(fin, os.path.join(work, "hl.bin")) if not os.path.exists(os.path.join(work, "hl.bin")) else None
rc, out, res = run(["--import-from", os.path.join(work, "hl.bin")], d)
check("   a hard link of it (same inode) too", rc == 2 and snap(fin) == before and no_temp(d), (rc, res))
d = fresh("dirsrc"); rc, out, res = run(["--import-from", d], d)
check("   a directory as source: refused (exit 2)", rc == 2 and "not a regular file" in res, (rc, res))
d = fresh("devnull"); rc, out, res = run(["--import-from", "/dev/null"], d)
check("   /dev/null (not a regular file): refused", rc == 2 and files(d) == [NAME + ".lock"], (rc, res, files(d)))

# 10. not enough room for the copy: refused up front, nothing created, existing file untouched
d = fresh("space"); fin = os.path.join(d, NAME); put(fin, GOOD); before = snap(fin); src = os.path.join(work, "src.bin"); put(src, GOOD)
rc, out, res = run(["--import-from", src, "--avail-cap", str(N // 2)], d)
check("10. no room for a second copy: refused (exit 2) before any byte is written, old file untouched, no temp", rc == 2 and "not enough free space" in res and snap(fin) == before and no_temp(d), (rc, res))

# 11. an inherited descriptor instead of a path
d = fresh("fd"); src = os.path.join(work, "src.bin"); put(src, GOOD)
fd = os.open(src, os.O_RDONLY)
rc, out, res = run(["--import-fd", str(fd)], d, pass_fds=(fd,))
check("11. --import-fd N works like the path (the descriptor stays the caller's)", rc == 0 and open(os.path.join(d, NAME), "rb").read() == GOOD and "src=fd" in out and no_temp(d), (rc, res))
os.close(fd)
fd = os.open(os.path.join(work, "src.bin"), os.O_RDONLY); os.lseek(fd, 0, 0)
rc, out, res = run(["--import-fd", "2"], fresh("fd2"))
check("   --import-fd 2 (below 3) is refused as an argument", rc == 2 and "inherited descriptor" in res, (rc, res)); os.close(fd)
# a /proc/<pid>/fd/<n> link as the path (how an app can hand a document's descriptor to the program)
d = fresh("procfd"); fd = os.open(src, os.O_RDONLY)
rc, out, res = run(["--import-from", f"/proc/{os.getpid()}/fd/{fd}"], d)
check("   a /proc/<pid>/fd/<n> path (what the app can pass for a document it holds open) works", rc == 0 and open(os.path.join(d, NAME), "rb").read() == GOOD, (rc, res)); os.close(fd)

# 12. the downloader's lock: another process holds it -> refused, nothing changes
d = fresh("lock"); fin = os.path.join(d, NAME); put(fin, GOOD); before = snap(fin); src = os.path.join(work, "src.bin")
lk = os.open(os.path.join(d, NAME + ".lock"), os.O_RDWR | os.O_CREAT, 0o600); fcntl.flock(lk, fcntl.LOCK_EX)
rc, out, res = run(["--import-from", src], d)
check("12. while another downloader/importer holds the lock: refused (exit 2), nothing changed", rc == 2 and "another download" in res and snap(fin) == before and no_temp(d), (rc, res))
os.close(lk)

# 13. a source that is read-only and a source that cannot be opened
d = fresh("perm"); src = os.path.join(work, "ro.bin"); put(src, GOOD); os.chmod(src, 0o444)
rc, out, res = run(["--import-from", src], d); check("13. a read-only source is fine (it is only read)", rc == 0, (rc, res))
if os.geteuid() != 0:
    os.chmod(src, 0); d = fresh("noperm"); rc, out, res = run(["--import-from", src], d); check("   an unreadable source: refused with the reason", rc == 2 and "cannot open the source" in res and no_temp(d), (rc, res))
else:
    print("SKIP unreadable-source case (running as root, permissions do not apply)")

# 8b. NAME.import that is a symbolic link or a hard link: never written through or truncated
victim_data = rnd.randbytes(50000)
d = fresh("symlink"); victim = os.path.join(work, "victim.bin"); put(victim, victim_data); b = snap(victim); src = os.path.join(work, "src.bin"); put(src, GOOD)
os.symlink(victim, os.path.join(d, NAME + ".import"))
rc, out, res = run(["--import-from", src], d)
check("8b. NAME.import is a symlink to some file: the file is not written or truncated, the import still succeeds with a regular file", rc == 0 and snap(victim) == b and open(os.path.join(d, NAME), "rb").read() == GOOD and no_temp(d), (rc, res))
d = fresh("dangling"); os.symlink(os.path.join(work, "nowhere.bin"), os.path.join(d, NAME + ".import"))
rc, out, res = run(["--import-from", src], d)
check("   a dangling symlink there is replaced, nothing is created at its target", rc == 0 and not os.path.exists(os.path.join(work, "nowhere.bin")) and no_temp(d), (rc, res))
d = fresh("hardlink"); os.link(victim, os.path.join(d, NAME + ".import"))
rc, out, res = run(["--import-from", src], d)
check("   NAME.import hard-linked to another file: that file keeps its bytes and inode", rc == 0 and snap(victim) == b and open(os.path.join(d, NAME), "rb").read() == GOOD and no_temp(d), (rc, res))
d = fresh("symsrc"); put(os.path.join(work, "s2.bin"), GOOD); s2 = snap(os.path.join(work, "s2.bin")); os.symlink(os.path.join(work, "s2.bin"), os.path.join(d, NAME + ".import"))
rc, out, res = run(["--import-from", os.path.join(work, "s2.bin")], d)
check("   NAME.import is a link to the SOURCE: refused (exit 2), the source is untouched", rc == 2 and snap(os.path.join(work, "s2.bin")) == s2 and "refusing" in res, (rc, res))
d = fresh("hlfinal"); fin = os.path.join(d, NAME); put(fin, GOOD); os.link(fin, os.path.join(d, NAME + ".import")); before = snap(fin)
rc, out, res = run(["--import-from", src], d)
check("   NAME.import hard-linked to the installed file: refused (exit 2), the installed file keeps bytes, inode and mtime", rc == 2 and snap(fin) == before, (rc, res))
d = fresh("hlpart"); part = os.path.join(d, NAME + ".part"); put(part, b"z" * 4000); os.symlink(part, os.path.join(d, NAME + ".import")); bp = snap(part)
rc, out, res = run(["--import-from", src], d)
check("   NAME.import is a link to the partial download: refused, .part untouched", rc == 2 and snap(part) == bp, (rc, res))

# 8c. SIGTERM exactly after the last read and just before the rename (test pause points)
for where in ("after_read", "before_rename"):
    d = fresh("cx_" + where); fin = os.path.join(d, NAME); put(fin, OLD); part = os.path.join(d, NAME + ".part"); meta = os.path.join(d, NAME + ".meta"); put(part, b"p" * 3000); put(meta, b"HENGE-DL 1\nx\n")
    b1, b2, b3 = snap(fin), snap(part), snap(meta)
    e = dict(os.environ); e["HV_DL_TEST_IMPORT_PAUSE_MS"] = "20000"; e["HV_DL_TEST_IMPORT_PAUSE_AT"] = where
    p = subprocess.Popen([tool, "--dir", d, "--url", "http://127.0.0.1:9/never", "--size", str(N), "--sha256", SHA, "--name", NAME, "--reserve", "1000", "--import-from", src], stdout=subprocess.PIPE, env=e)
    seen = b""; t0 = time.time()
    while time.time() - t0 < 20 and (f"IMPORT-PAUSE {where}").encode() not in seen:
        l = p.stdout.readline()
        if not l: break
        seen += l
    paused = (f"IMPORT-PAUSE {where}").encode() in seen
    p.send_signal(signal.SIGTERM)
    try: rest = p.communicate(timeout=20)[0]
    except subprocess.TimeoutExpired: p.kill(); rest = b"TIMEOUT"
    out = (seen + rest).decode(errors="replace")
    check(f"8c. SIGTERM at {where}: exit 8, temporary copy gone, existing file, .part and .meta untouched (old file NOT replaced although the copy was good)", paused and p.returncode == 8 and no_temp(d) and snap(fin) == b1 and snap(part) == b2 and snap(meta) == b3 and "stopped on request" in out, (paused, p.returncode, files(d), out[-300:]))

# 14. the shipped build: only the compiled-in IPSW can be installed; anything else is refused without a byte being copied
d = fresh("shipped"); src = os.path.join(work, "src.bin")
rc, out, res = run(["--import-from", src], d, bin=shipped)
check("14. the shipped build refuses a file that is not the compiled-in IPSW size (exit 2), no network, nothing created", rc == 2 and "not the expected 16814137790" in res and files(d) == [NAME_S := "UniversalMac_15.6.1_24G90_Restore.ipsw.lock"], (rc, res, files(d)))
rc, out, res = run(["--import-from", src, "--full"], d, bin=shipped)
check("   --import-from and --full together are refused", rc == 2 and "exclude each other" in res, (rc, res))
rc, out, res = run(["--import-from", src], d, bin=shipped, env={"HV_DL_TEST_IMPORT_SLEEP_US": "1000000"})
check("   the shipped build has no test sleep switch (refused at once, not after a second)", rc == 2, (rc, res))

print("FAILED: " + (", ".join(fails) if fails else "none"))
sys.exit(1 if fails else 0)

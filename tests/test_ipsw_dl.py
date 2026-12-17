#!/usr/bin/env python3
"""Tests of host/ipsw_dl.c through the ipsw_dl tool, against local Range servers. Nothing leaves the machine.
usage: test_ipsw_dl.py TEST_TOOL SHIPPED_TOOL WORKDIR
TEST_TOOL is built with HV_DL_TEST + HV_DL_ALLOW_HTTP_TEST (loopback http, test arguments); SHIPPED_TOOL without them."""
import hashlib, http.server, os, random, re, shutil, signal, socket, socketserver, subprocess, sys, threading, time

tool, shipped, work = sys.argv[1], sys.argv[2], os.path.abspath(sys.argv[3])
shutil.rmtree(work, ignore_errors=True); os.makedirs(work)
fails = []
def check(name, ok, info=""):
    print(("PASS " if ok else "FAIL ") + name + ("" if ok else "  " + str(info)[:700])); sys.stdout.flush()
    if not ok: fails.append(name)

rnd = random.Random(7)
N = 25 * 1024 * 1024 + 12345
DATA = rnd.randbytes(N)
SHA = hashlib.sha256(DATA).hexdigest()
M = {}            # server behaviour, set per test
REQS = []         # (path, range, if_range)
LK = threading.Lock()
ACT = [0, 0]      # connections the client can still see as open, the most at one time since fresh() (see release_act)
SRV = [0]         # handlers still running (decremented after the response, for the max_conc server limit)

class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, *a): pass
    # ACT counts requests the client can still see as open. The slot is given back BEFORE the last bytes of the body are written (release_act): once the
    # client has read the end of one segment it may open the next connection at once, and a decrement after the final write raced with that (max 9 > par 8).
    def release_act(self):
        if not self.act_held: return
        self.act_held = False
        with LK: ACT[0] -= 1
    def do_GET(self):
        self.act_held = True
        with LK: ACT[0] += 1; ACT[1] = max(ACT[1], ACT[0]); SRV[0] += 1; over = M.get("max_conc") and SRV[0] > M["max_conc"]
        try:
            if over:
                REQS.append((self.path, self.headers.get("Range"), self.headers.get("If-Range")))
                self.send_response(M.get("over_status", 429)); self.send_header("Content-Length", "0"); self.send_header("Connection", "close"); self.end_headers(); return
            self.serve()
        finally:
            self.release_act()
            with LK: SRV[0] -= 1
    def serve(self):
        rng, ifr = self.headers.get("Range"), self.headers.get("If-Range")
        REQS.append((self.path, rng, ifr))
        if M.get("status_seq"):
            st = M["status_seq"].pop(0)
            if st:
                self.send_response(st); self.send_header("Content-Length", "0"); self.send_header("Connection", "close"); self.end_headers(); return
        if "status" in M:
            self.send_response(M["status"]); self.send_header("Content-Length", "0"); self.send_header("Connection", "close"); self.end_headers(); return
        big = self.path.startswith("/big")
        total = BIG_TOTAL if big else N
        etag = M.get("etag", '"e1"')
        start, end = 0, total - 1
        mt = re.match(r"bytes=(\d+)-(\d*)$", rng or "")
        if mt: start = int(mt[1]); end = int(mt[2]) if mt[2] else total - 1
        full = (not mt) or M.get("ignore_range") or (ifr is not None and ifr != etag and not M.get("no_ifrange"))
        if full: start, end = 0, total - 1
        body_len = end - start + 1
        self.send_response(200 if full else 206)
        if not full:
            cr_start = start + M.get("cr_start_add", 0)
            cr_total = M.get("cr_total", total)
            cr_end = end + M.get("cr_end_add", 0)
            self.send_header("Content-Range", f"bytes {cr_start}-{cr_end}/{cr_total}")
        if etag: self.send_header("ETag", etag)
        self.send_header("Content-Length", str(body_len)); self.send_header("Connection", "close"); self.end_headers()
        sent = 0; chunk = 256 * 1024
        with LK:
            drop = M.pop("drop_once", None) if "drop_once" in M else None
            if M.get("drop_seq"): drop = M["drop_seq"].pop(0)
            elif M.get("drop_each") is not None: drop = M["drop_each"]
        try:
            while sent < body_len:
                n = min(chunk, body_len - sent)
                if drop is not None and sent + n > drop: n = drop - sent
                if sent + n >= body_len or (drop is not None and sent + n >= drop): self.release_act()
                if big: piece = (b"\0" * n) if start + sent + n <= BIG_PRE else TAIL[start + sent - BIG_PRE: start + sent - BIG_PRE + n]
                else: piece = DATA[start + sent: start + sent + n]
                self.wfile.write(piece); sent += n
                if drop is not None and sent >= drop:
                    self.wfile.flush(); self.connection.shutdown(socket.SHUT_RDWR); break
                if M.get("slow") and sent < body_len: time.sleep(0.1)
        except OSError: pass
        self.close_connection = True

class TS(socketserver.ThreadingMixIn, http.server.HTTPServer): daemon_threads = True
srv = TS(("127.0.0.1", 0), H); threading.Thread(target=srv.serve_forever, daemon=True).start()
URL = f"http://127.0.0.1:{srv.server_address[1]}/f.ipsw"
BIG_PRE = 4 * 1024**3 + 512 * 1024**2        # 4.5 GiB of zeros, then a random tail
TAIL = rnd.randbytes(6 * 1024 * 1024 + 99)
BIG_TOTAL = BIG_PRE + len(TAIL)
BURL = f"http://127.0.0.1:{srv.server_address[1]}/big.ipsw"

def fresh(name):
    d = os.path.join(work, name); shutil.rmtree(d, ignore_errors=True); os.makedirs(d); M.clear(); del REQS[:]; ACT[1] = 0; return d
def args(d, *extra, url=URL, size=N, sha=SHA, stop=None, cap=None, reserve=1 << 20, retries=0, base=20, extra_args=()):
    a = ["--dir", d, "--url", url, "--size", str(size), "--sha256", sha, "--name", "t.ipsw", "--reserve", str(reserve), "--commit-every", str(1 << 20),
         "--retries", str(retries), "--retry-base-ms", str(base)]
    if stop: a += ["--stop-after", str(stop)]
    if cap is not None: a += ["--avail-cap", str(cap)]
    return a + list(extra) + list(extra_args)
def run(a, t=tool, timeout=120):
    t0 = time.time(); r = subprocess.run([t] + a, capture_output=True, timeout=timeout)
    out = r.stdout.decode() + r.stderr.decode(); return out, r.returncode, time.time() - t0
def fsize(p): return os.path.getsize(p) if os.path.exists(p) else None
def P(d, ext=""): return os.path.join(d, "t.ipsw" + ext)
def committed(d):
    out, _, _ = run(["--status", "--dir", d, "--name", "t.ipsw", "--size", str(N), "--url", URL, "--sha256", SHA])
    m = re.search(r"committed=(-?\d+)", out); return int(m[1]) if m else None
def fnv(b):
    h = 1469598103934665603
    for c in b: h ^= c; h = (h * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h
def write_meta(d, url, size, etag, com):
    body = f"HENGE-DL 1\nurl={url}\nsize={size}\netag={etag}\ncommitted={com}\n".encode()
    open(P(d, ".meta"), "wb").write(body + f"check={fnv(body):016x}\n".encode())
def read(p): return open(p, "rb").read()

# ---- 1. a complete download ----
d = fresh("t1"); out, rc, _ = run(args(d))
check("fresh download: exit 0, SHA-256 verified, installed, the .part/.meta files are gone", rc == 0 and read(P(d)) == DATA and fsize(P(d, ".part")) is None and fsize(P(d, ".meta")) is None and "SHA256 computed " + SHA in out, (rc, out[-500:]))
check("  one request, 'bytes=0-', no If-Range on the first request", len(REQS) == 1 and REQS[0][1] == "bytes=0-" and REQS[0][2] is None, REQS)
out, rc, _ = run(args(d)); n = len(REQS)
check("  run again with the file in place: verified from disk, no request", rc == 0 and "already complete" in out and n == 1, (rc, out[-300:], n))

# ---- 2. pause and resume ----
d = fresh("t2"); out, rc, _ = run(args(d, stop=5000001))
check("pause at 5000001 bytes: exit 7, .part is exactly that long, metadata says the same", rc == 7 and fsize(P(d, ".part")) == 5000001 and committed(d) == 5000001 and fsize(P(d)) is None, (rc, out[-300:], fsize(P(d, ".part")), committed(d)))
out, rc, _ = run(args(d, stop=5000001))
check("  paused again at the same point: no request is sent", rc == 7 and len(REQS) == 1, (rc, len(REQS), out[-200:]))
out, rc, _ = run(args(d, stop=9000000))
check("  continue to 9000000: Range from 5000001 with If-Range and the stored strong ETag", rc == 7 and REQS[-1][1] == "bytes=5000001-" and REQS[-1][2] == '"e1"' and fsize(P(d, ".part")) == 9000000 and "REPLY 206 Content-Range bytes 5000001-" in out and "equals the stored one" in out, (rc, REQS, out[-300:]))
out, rc, _ = run(args(d))
check("  continue to the end: exit 0, the file equals the original, resumed at 9000000", rc == 0 and read(P(d)) == DATA and REQS[-1][1] == "bytes=9000000-" and "re-reading 9000000" in out, (rc, REQS[-1], out[-400:]))

# ---- 3. the connection drops ----
d = fresh("t3"); M["drop_once"] = 10 * 1024 * 1024 + 777
out, rc, _ = run(args(d))
ps = fsize(P(d, ".part"))
check("connection dropped mid-body: exit 5, the metadata and .part agree on what was kept", rc == 5 and ps is not None and ps > 9 * 1024 * 1024 and committed(d) == ps, (rc, ps, committed(d), out[-300:]))
out, rc, _ = run(args(d))
check("  run again: resumes from the kept bytes and completes, verified", rc == 0 and read(P(d)) == DATA and REQS[-1][1] == f"bytes={ps}-", (rc, REQS[-1], out[-300:]))

# ---- 4. the file on the server changes ----
d = fresh("t4"); run(args(d, stop=5 << 20)); before = (read(P(d, ".part")), read(P(d, ".meta")))
M["etag"] = '"e2"'
out, rc, _ = run(args(d))
check("ETag changed (server answers 200 to If-Range): exit 4, nothing written, .part and metadata untouched, nothing installed",
      rc == 4 and fsize(P(d)) is None and (read(P(d, ".part")), read(P(d, ".meta"))) == before and "200" in out, (rc, out[-300:]))
M["no_ifrange"] = True
out, rc, _ = run(args(d))
check("ETag changed (server ignores If-Range, answers 206 with the new ETag): exit 4 'ETag changed', files untouched", rc == 4 and "ETag changed" in out and read(P(d, ".part")) == before[0], (rc, out[-300:]))
M.clear()
out, rc, _ = run(args(d))
check("  the original file back on the server: the download continues and verifies", rc == 0 and read(P(d)) == DATA, (rc, out[-300:]))

# ---- 5. replies that must not be trusted ----
for name, setting, want in [("Range ignored (200 on the first request)", {"ignore_range": True}, "200"),
                            ("Content-Range starts one byte late", {"cr_start_add": 1}, "starts at"),
                            ("Content-Range names another total", {"cr_total": N + 1}, "file size"),
                            ("Content-Range ends early", {"cr_end_add": -1}, "ends at"),
                            ("weak ETag", {"etag": 'W/"w"'}, "weak"),
                            ("no ETag at all", {"etag": None}, "no ETag")]:
    d = fresh("t5"); M.update(setting)
    out, rc, _ = run(args(d))
    check(f"{name}: exit 4, nothing written, nothing installed", rc == 4 and want in out and (fsize(P(d, ".part")) or 0) == 0 and fsize(P(d)) is None and len(REQS) == 1, (rc, out[-300:], fsize(P(d, ".part"))))
for st, rcw in [(503, 5), (429, 5), (403, 4), (404, 4), (416, 4)]:
    d = fresh("t5s"); M["status"] = st; out, rc, _ = run(args(d))
    check(f"HTTP {st}: exit {rcw} ({'try again' if rcw == 5 else 'not trusted'})", rc == rcw and (fsize(P(d, ".part")) or 0) == 0, (rc, out[-200:]))

# ---- 6. integrity ----
d = fresh("t6"); out, rc, _ = run(args(d, sha="0" * 64))
check("wrong expected SHA-256: exit 6, the real hash is printed, .part and metadata kept, nothing installed", rc == 6 and SHA in out and fsize(P(d)) is None and fsize(P(d, ".part")) == N and fsize(P(d, ".meta")), (rc, out[-400:]))
n = len(REQS); out, rc, _ = run(args(d))
check("  the right value later: the kept file is verified without a new request and installed", rc == 0 and len(REQS) == n and read(P(d)) == DATA, (rc, len(REQS), n, out[-300:]))
d = fresh("t6b"); run(args(d, stop=5 << 20))
f = open(P(d, ".part"), "r+b"); f.seek(1000); f.write(b"\xff"); f.close()
out, rc, _ = run(args(d))
check("a damaged byte inside the committed prefix (same size): the download completes but the SHA-256 catches it, exit 6", rc == 6 and fsize(P(d)) is None and fsize(P(d, ".part")) == N, (rc, out[-300:]))

# ---- 7. damaged or inconsistent state: no automatic resume ----
d = fresh("t7a"); run(args(d, stop=5 << 20)); f = open(P(d, ".part"), "ab"); f.write(b"J" * 1000); f.close(); n = len(REQS)
out, rc, _ = run(args(d))
check("crash after the data but before the metadata (.part longer): the excess is cut off, the download completes and verifies", rc == 0 and read(P(d)) == DATA and "cutting 1000 uncommitted" in out, (rc, out[-300:]))
d = fresh("t7b"); run(args(d, stop=5 << 20)); os.truncate(P(d, ".part"), (5 << 20) - 10); n = len(REQS)
out, rc, _ = run(args(d))
check(".part shorter than the metadata committed: exit 3, no request", rc == 3 and len(REQS) == n and "shorter" in out, (rc, out[-300:]))
d = fresh("t7c"); run(args(d, stop=5 << 20)); m = bytearray(read(P(d, ".meta"))); m[20] ^= 1; open(P(d, ".meta"), "wb").write(bytes(m)); n = len(REQS)
out, rc, _ = run(args(d))
check("metadata damaged: exit 3, no request", rc == 3 and len(REQS) == n, (rc, out[-300:]))
d = fresh("t7d"); run(args(d, stop=5 << 20)); os.unlink(P(d, ".meta")); n = len(REQS)
out, rc, _ = run(args(d))
check(".part without metadata: exit 3, no request, the data is not touched", rc == 3 and len(REQS) == n and fsize(P(d, ".part")) == 5 << 20, (rc, out[-300:]))
d = fresh("t7e"); run(args(d, stop=5 << 20)); os.unlink(P(d, ".part")); n = len(REQS)
out, rc, _ = run(args(d))
check("metadata without .part: exit 3, no request", rc == 3 and len(REQS) == n, (rc, out[-300:]))
d = fresh("t7f"); run(args(d, stop=5 << 20)); n = len(REQS)
out, rc, _ = run(args(d, url=URL + "?other"))
check("metadata for another URL: exit 3, no request", rc == 3 and len(REQS) == n, (rc, out[-300:]))
d = fresh("t7g"); open(P(d), "wb").write(b"x" * 100); n = len(REQS)
out, rc, _ = run(args(d))
check("a file with the final name but another size: exit 3, left alone", rc == 3 and fsize(P(d)) == 100 and len(REQS) == n, (rc, out[-300:]))
d = fresh("t7h"); open(P(d), "wb").write(b"x" * N)
out, rc, _ = run(args(d))
check("a file with the final name, right size, wrong content: exit 6, no request", rc == 6 and len(REQS) == 0, (rc, out[-300:]))

# ---- 8. free space, URL policy ----
d = fresh("t8"); out, rc, _ = run(args(d, cap=1000))
check("not enough free space: exit 2 before any request, no .part created", rc == 2 and len(REQS) == 0 and fsize(P(d, ".part")) is None and "not enough free space" in out, (rc, out[-300:]))
d = fresh("t8b"); run(args(d, stop=20 << 20, reserve=0)); n = len(REQS)
need = N - (20 << 20) + (1 << 20)
out, rc, _ = run(args(d, cap=need - 5000))
check("resume needs only the REMAINING bytes plus the reserve: a cap a little below that is refused...", rc == 2 and len(REQS) == n, (rc, out[-300:]))
out, rc, _ = run(args(d, cap=need + 5000))
check("  ...and a cap a little above it is enough", rc == 0 and read(P(d)) == DATA, (rc, out[-300:]))
for bad in ["http://example.com/f.ipsw", "ftp://127.0.0.1/f.ipsw", "file:///etc/passwd"]:
    d = fresh("t8c"); out, rc, _ = run(args(d, url=bad))
    check(f"URL {bad}: exit 2, nothing sent", rc == 2 and len(REQS) == 0 and "not https" in out, (rc, out[-200:]))
d = fresh("t8d"); out, rc, _ = run(args(d, sha="12345"))
check("a malformed expected SHA-256: exit 2", rc == 2 and len(REQS) == 0, (rc, out[-200:]))

# ---- 9. one downloader at a time, cancel ----
d = fresh("t9"); M["slow"] = True
p = subprocess.Popen([tool] + args(d), stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
for _ in range(100):
    if REQS and (fsize(P(d, ".part")) or 0) > 0: break
    time.sleep(0.1)
out2, rc2, _ = run(args(d))
check("a second downloader on the same file: exit 2 'another download'", rc2 == 2 and "another download" in out2 and len(REQS) == 1, (rc2, out2[-200:]))
out3, rc3, _ = run(["--delete-partial", "--dir", d, "--name", "t.ipsw", "--size", str(N), "--url", URL, "--sha256", SHA])
check("  deleting the partial files while it runs is refused", rc3 == 2 and fsize(P(d, ".part")) is not None, (rc3, out3))
time.sleep(0.5); p.send_signal(signal.SIGTERM)
try: o, _ = p.communicate(timeout=15)
except subprocess.TimeoutExpired: p.kill(); o = b"TIMEOUT"
ps = fsize(P(d, ".part"))
check("SIGTERM during the transfer: exit 8 (stopped on request, not a network error), the state is flushed and consistent", p.returncode == 8 and ps and committed(d) == ps, (p.returncode, ps, committed(d), o[-200:]))
M.clear(); out, rc, _ = run(args(d))
check("  and the download resumes and verifies", rc == 0 and read(P(d)) == DATA, (rc, out[-300:]))

# ---- 10. delete-partial ----
d = fresh("t10"); run(args(d, stop=5 << 20))
out, rc, _ = run(["--delete-partial", "--dir", d, "--name", "t.ipsw", "--size", str(N), "--url", URL, "--sha256", SHA])
check("delete-partial: .part and .meta are removed", rc == 0 and fsize(P(d, ".part")) is None and fsize(P(d, ".meta")) is None, (rc, out))
run(args(d)); out, rc, _ = run(["--delete-partial", "--dir", d, "--name", "t.ipsw", "--size", str(N), "--url", URL, "--sha256", SHA])
check("  a finished file is never removed by it", rc == 0 and read(P(d)) == DATA, (rc, out))

# ---- 11. offsets beyond 4 GiB ----
d = fresh("t11"); h = hashlib.sha256(); z = b"\0" * (64 << 20)
for _ in range(BIG_PRE // len(z)): h.update(z)
h.update(TAIL); bsha = h.hexdigest()
f = open(P(d, ".part"), "wb"); f.truncate(BIG_PRE); f.close()
write_meta(d, BURL, BIG_TOTAL, '"e1"', BIG_PRE)
t0 = time.time(); out, rc, _ = run(args(d, url=BURL, size=BIG_TOTAL, sha=bsha), timeout=600)
check("a 4.5 GiB prefix already on disk: Range 'bytes=4831838208-', the tail is fetched, the SHA-256 over all %.1f GiB verifies" % (BIG_TOTAL / 2**30),
      rc == 0 and REQS and REQS[-1][1] == f"bytes={BIG_PRE}-" and os.path.getsize(P(d)) == BIG_TOTAL, (rc, REQS, out[-400:]))

# ---- 12. reconnects ----
d = fresh("t12a"); M["drop_seq"] = [3 << 20, 4 << 20, 5 << 20]
out, rc, _ = run(args(d, retries=3))
starts = [int(re.match(r"bytes=(\d+)-", q[1])[1]) for q in REQS]
check("three dropped connections in one run: reconnected each time from the committed byte, completed and verified, the file equals the original",
      rc == 0 and read(P(d)) == DATA and len(REQS) == 4 and starts[0] == 0 and all(starts[i] > starts[i - 1] for i in range(1, 4)) and all(q[2] == '"e1"' for q in REQS[1:]), (rc, REQS, out[-500:]))
check("  a reconnect does not read the file again (one 're-reading' only at most, none on a fresh start)", out.count("re-reading") == 0 and out.count("RECONNECT") == 3, out[-600:])
d = fresh("t12b"); M["drop_each"] = 1 << 20
out, rc, _ = run(args(d, retries=2))
check("a drop after every 1 MiB (25 in a row): progress resets the count, so it completes with 2 retries allowed", rc == 0 and read(P(d)) == DATA and len(REQS) >= 25, (rc, len(REQS), out[-300:]))
d = fresh("t12c"); M["drop_each"] = 0
out, rc, _ = run(args(d, retries=3))
check("a server that never delivers a byte: gives up after 3 reconnects (4 requests), exit 5, nothing installed, the state is kept", rc == 5 and len(REQS) == 4 and "gave up" in out and fsize(P(d)) is None, (rc, len(REQS), out[-300:]))
d = fresh("t12h"); M["drop_each"] = 1
out, rc, _ = run(args(d, retries=3))
check("a server that hands out 1 byte per connection: the count is NOT reset by that, gives up after 3 reconnects (4 requests), exit 5", rc == 5 and len(REQS) == 4 and "gave up" in out and "without progress" in out, (rc, len(REQS), out[-300:]))
d = fresh("t12i"); M["drop_each"] = 300 * 1024
out, rc, _ = run(args(d, retries=3, extra_args=["--max-total", "200"]))   # ~88 requests for 26 MB: more than the default total of 50
check("300 KiB per connection: the bytes add up since the last reset, so 1 MiB resets the count and the run completes", rc == 0 and read(P(d)) == DATA and len(REQS) > 20, (rc, len(REQS), out[-300:]))
d = fresh("t12j"); M["drop_each"] = 1 << 20
out, rc, _ = run(args(d, retries=3, extra_args=["--max-total", "10"]))
check("1 MiB of progress per connection but more than 10 reconnects in one run: stops after 10 reconnects (11 requests), exit 5, state kept", rc == 5 and len(REQS) == 11 and "after 10 reconnects in this run" in out and fsize(P(d)) is None and (committed(d) or 0) > 0, (rc, len(REQS), out[-300:]))
out, rc, _ = run(args(d, retries=3, extra_args=["--max-total", "10"]))
check("  the next run starts its own count and continues from the kept bytes", len(REQS) > 11 and REQS[11][1] != "bytes=0-", (rc, REQS[11:13]))
d = fresh("t12d"); M["status_seq"] = [503, 503, None]
out, rc, _ = run(args(d, retries=3))
check("503, 503, then the file: retried and completed", rc == 0 and read(P(d)) == DATA and len(REQS) == 3, (rc, len(REQS), out[-300:]))
d = fresh("t12e"); M["drop_seq"] = [3 << 20]
def flip_after_first():   # the ETag changes right after the first request
    for _ in range(300):
        if REQS: time.sleep(0.4); M["etag"] = '"e2"'; return
        time.sleep(0.02)
threading.Thread(target=flip_after_first, daemon=True).start()
out, rc, _ = run(args(d, retries=3, base=1500))
check("the file changes on the server between two requests: the reconnect sees a 200, ends with exit 4 and is not retried again, .part kept", rc == 4 and len(REQS) == 2 and fsize(P(d)) is None and fsize(P(d, ".part")) and "200" in out, (rc, len(REQS), out[-400:]))
d = fresh("t12f"); M["drop_seq"] = [3 << 20]
out, rc, _ = run(args(d, retries=3, base=100))
check("(control) a single drop with reconnects allowed completes", rc == 0 and read(P(d)) == DATA, (rc, out[-300:]))
d = fresh("t12g"); M["drop_each"] = 0
p = subprocess.Popen([tool] + args(d, retries=5, base=5000), stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
for _ in range(100):
    if len(REQS) >= 1: break
    time.sleep(0.05)
time.sleep(0.6); t0 = time.time(); p.send_signal(signal.SIGTERM)
try: o, _ = p.communicate(timeout=10)
except subprocess.TimeoutExpired: p.kill(); o = b"TIMEOUT"
check("SIGTERM during a reconnect wait: exit 8 within a second, no further request", p.returncode == 8 and time.time() - t0 < 2 and len(REQS) == 1, (p.returncode, time.time() - t0, len(REQS), o[-200:]))

# ---- 12c. parallel segments ----
CH = 1 << 20
def pargs(d, par, **kw): return args(d, extra_args=["--parallel", str(par), "--chunk-size", str(CH)] + list(kw.pop("more", [])), **kw)
def ranges(reqs): return [(int(m[1]), int(m[2])) for q in reqs for m in [re.match(r"bytes=(\d+)-(\d+)$", q[1] or "")] if m]
for par in (2, 4, 8):
    d = fresh(f"t15_{par}"); M["slow"] = 1
    out, rc, _ = run(pargs(d, par, retries=3, base=20))
    rg = ranges(REQS[1:])
    cover = sorted(rg); ok_cover = cover and cover[0][0] == 0 and cover[-1][1] == N - 1 and all(cover[i][0] == cover[i - 1][1] + 1 for i in range(1, len(cover))) and all(b - a + 1 <= CH for a, b in cover)
    check(f"parallel {par}: exit 0, file equals the original, SHA-256 verified, no .part/.meta left", rc == 0 and read(P(d)) == DATA and fsize(P(d, ".part")) is None and fsize(P(d, ".meta")) is None and "SHA256 computed " + SHA in out, (rc, out[-500:]))
    check(f"  one 1-byte probe first (bytes=0-0), then every segment exactly once with If-Range, covering the file without a gap or overlap", REQS[0][1] == "bytes=0-0" and REQS[0][2] is None and ok_cover and len(REQS) == 1 + len(cover) and all(q[2] == '"e1"' for q in REQS[1:]), (REQS[:3], len(REQS), cover[:3]))
    check(f"  really concurrent (at most {par} at once, more than one at a time), SPEED lines and a TIME line in the log", 1 < ACT[1] <= par and ("dl: SPEED " in out or par > 2) and "TIME wall=" in out and f"parallel={par}" in out, (ACT, out[-300:]))
# a partial file made by the single stream continues in parallel (and the other way round)
d = fresh("t16a"); run(args(d, stop=5000001))
out, rc, _ = run(pargs(d, 4, retries=3, base=20))
rg = ranges(REQS[1:])
check("single-stream .part (stopped at 5000001) continued in parallel: no probe (ETag known), segments start at 5000001, all with If-Range, file equals the original",
      rc == 0 and read(P(d)) == DATA and all(q[2] == '"e1"' for q in REQS[1:]) and "re-reading 5000001" in out and min(a for a, b in ranges(REQS[1:])) == 5000001 and not any(a == b for a, b in ranges(REQS[1:])), (rc, REQS[:3], out[-400:]))
d = fresh("t16b"); out, rc, _ = run(pargs(d, 4, stop=9000001, retries=3, base=20))
ps = fsize(P(d, ".part"))
check("parallel run paused at 9000001: exit 7, committed and .part are exactly 9000001 (segments end at the pause point), nothing installed", rc == 7 and committed(d) == 9000001 and ps == 9000001 and fsize(P(d)) is None, (rc, committed(d), ps, out[-300:]))
out, rc, _ = run(args(d))
check("  that .part continues in the single stream from 9000001 and verifies", rc == 0 and read(P(d)) == DATA and REQS[-1][1] == "bytes=9000001-", (rc, REQS[-1], out[-300:]))
# SIGTERM during a parallel run: consistent state, resumes
d = fresh("t17"); M["slow"] = 1
p = subprocess.Popen([tool] + pargs(d, 4, retries=3, base=20), stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
for _ in range(200):
    if len(REQS) >= 4 and (committed(d) or 0) > 0: break
    time.sleep(0.05)
time.sleep(0.3); p.send_signal(signal.SIGTERM)
try: o, _ = p.communicate(timeout=20)
except subprocess.TimeoutExpired: p.kill(); o = b"TIMEOUT"
ps, cm = fsize(P(d, ".part")), committed(d)
check("SIGTERM during a parallel run: exit 8, the metadata's committed bytes are a prefix that the .part file really holds (state consistent)", p.returncode == 8 and cm is not None and 0 < cm < N and ps >= cm and read(P(d, ".part"))[:cm] == DATA[:cm], (p.returncode, cm, ps, o[-300:]))
M.clear(); out, rc, _ = run(pargs(d, 4, retries=3, base=20))
check("  and a new parallel run resumes from it and verifies; the bytes beyond the committed prefix were cut off first", rc == 0 and read(P(d)) == DATA and f"re-reading {cm}" in out, (rc, cm, out[-400:]))
# a server that limits the number of connections
d = fresh("t18"); M["max_conc"] = 2; M["slow"] = 1
out, rc, _ = run(pargs(d, 8, retries=3, base=20))
check("server answers 429 above 2 connections, 8 asked for: connections are lowered (THROTTLE), the download completes and verifies", rc == 0 and read(P(d)) == DATA and "THROTTLE connections lowered" in out and sum(1 for q in REQS) > 27, (rc, len(REQS), out[-500:]))
d = fresh("t18b"); M["max_conc"] = 1; M["over_status"] = 503; M["slow"] = 1   # slow: the first request is still open when the others arrive, so the 503 is certain
out, rc, _ = run(pargs(d, 4, retries=3, base=20))
check("server allows 1 connection and answers 503 to the others: ends with one connection, completes and verifies", rc == 0 and read(P(d)) == DATA and "THROTTLE connections lowered to 1" in out, (rc, out[-500:]))
d = fresh("t18c"); M["status"] = 503
out, rc, _ = run(pargs(d, 4, retries=2, base=20))
check("503 on every request in parallel mode (even the probe): exit 5 after the retries, nothing written, nothing installed", rc == 5 and fsize(P(d)) is None and (fsize(P(d, ".part")) or 0) == 0, (rc, len(REQS), out[-300:]))
# per-segment retry
d = fresh("t19"); M["drop_seq"] = [999, 300000, 400000, 500000, 600000]; M["slow"] = 1
out, rc, _ = run(pargs(d, 4, retries=3, base=20))
check("connections dropped inside segments: each segment is asked again from its own last byte (not from its start), the file still equals the original", rc == 0 and read(P(d)) == DATA and out.count("RECONNECT") >= 3, (rc, out.count("RECONNECT"), out[-500:]))
st = [int(re.match(r"bytes=(\d+)-", q[1])[1]) for q in REQS[1:]]
check("  the retries start inside a segment (some request starts at an offset that is not a multiple of the segment size)", any(x % CH for x in st), st[:12])
d = fresh("t19b"); M["drop_each"] = 0
out, rc, _ = run(pargs(d, 4, retries=2, base=20))
check("a server that never delivers a byte, parallel: connections go down to 1, then gives up (exit 5), nothing installed", rc == 5 and "gave up" in out and fsize(P(d)) is None, (rc, len(REQS), out[-400:]))
# untrustworthy replies
for name, setting, want in [("Range ignored (200 to the probe)", {"ignore_range": True}, "200"),
                            ("Content-Range ends one byte early", {"cr_end_add": -1}, "Content-Range"),
                            ("weak ETag", {"etag": 'W/"w"'}, "weak"),
                            ("no ETag", {"etag": None}, "no ETag"),
                            ("Content-Range names another total", {"cr_total": N + 1}, "file size")]:
    d = fresh("t20"); M.update(setting)
    out, rc, _ = run(pargs(d, 4, retries=3, base=20))
    check(f"parallel, {name}: exit 4, nothing written, nothing installed, one request only", rc == 4 and want in out and (fsize(P(d, ".part")) or 0) == 0 and fsize(P(d)) is None and len(REQS) == 1, (rc, len(REQS), out[-300:]))
d = fresh("t21"); run(args(d, stop=5 << 20)); before = (read(P(d, ".part")), read(P(d, ".meta"))); M["etag"] = '"e2"'
out, rc, _ = run(pargs(d, 4, retries=3, base=20))
check("parallel resume, the file on the server changed (200 to If-Range): exit 4, .part and metadata untouched, nothing installed", rc == 4 and fsize(P(d)) is None and (read(P(d, ".part")), read(P(d, ".meta"))) == before, (rc, out[-300:]))
d = fresh("t21b"); M["slow"] = 1
def flip_etag():
    for _ in range(400):
        if len(REQS) >= 6: M["etag"] = '"e2"'; return
        time.sleep(0.02)
threading.Thread(target=flip_etag, daemon=True).start()
out, rc, _ = run(pargs(d, 4, retries=3, base=20))
cm = committed(d)
check("the ETag changes while segments are running: exit 4, no retry loop, state consistent (committed bytes are really on disk), nothing installed", rc == 4 and fsize(P(d)) is None and cm is not None and read(P(d, ".part"))[:cm] == DATA[:cm], (rc, cm, out[-400:]))
# integrity
d = fresh("t22"); run(args(d, stop=5 << 20)); f = open(P(d, ".part"), "r+b"); f.seek(1000); f.write(b"\xff"); f.close()
out, rc, _ = run(pargs(d, 4, retries=3, base=20))
check("a damaged byte in the committed prefix, then a parallel resume: the final SHA-256 catches it (exit 6), nothing installed", rc == 6 and fsize(P(d)) is None and fsize(P(d, ".part")) == N, (rc, out[-300:]))
d = fresh("t22b"); out, rc, _ = run(pargs(d, 4, retries=3, base=20, sha="0" * 64))
check("parallel, wrong expected SHA-256: exit 6, the real hash printed, .part kept, nothing installed", rc == 6 and SHA in out and fsize(P(d)) is None and fsize(P(d, ".part")) == N, (rc, out[-300:]))
d = fresh("t22c"); run(args(d, stop=5 << 20)); f = open(P(d, ".part"), "ab"); f.write(b"J" * 1000); f.close()
out, rc, _ = run(pargs(d, 4, retries=3, base=20))
check("a .part longer than its metadata (crash after the data): cut off, then the parallel download completes and verifies", rc == 0 and read(P(d)) == DATA and "cutting 1000 uncommitted" in out, (rc, out[-300:]))
d = fresh("t22d"); run(args(d, stop=5 << 20)); os.truncate(P(d, ".part"), (5 << 20) - 10); n = len(REQS)
out, rc, _ = run(pargs(d, 4))
check("parallel, .part shorter than the metadata: exit 3, no request (same state rules)", rc == 3 and len(REQS) == n, (rc, out[-200:]))
# options
d = fresh("t23"); out, rc, _ = run(args(d, extra_args=["--parallel-any", "17"]))
check("parallel above 16: refused (exit 2), nothing sent", rc == 2 and len(REQS) == 0 and "parallel must be" in out, (rc, out[-200:]))
d = fresh("t23b"); out, rc, _ = run(args(d, extra_args=["--parallel", "3"]))
check("--parallel 3 is not one of 1, 2, 4, 8: refused (exit 2), nothing sent", rc == 2 and len(REQS) == 0, (rc, out[-200:]))
d = fresh("t23c"); out, rc, _ = run(pargs(d, 4, stop=3000, retries=3, base=20))
check("fewer than two segments left (3000 bytes to go, 1 MiB segments): the single stream is used, no probe", rc == 7 and REQS[0][1] == "bytes=0-" and len(REQS) == 1 and committed(d) == 3000, (rc, REQS, out[-200:]))
d = fresh("t23d"); out, rc, _ = run(pargs(d, 1))
check("--parallel 1 is the old single stream", rc == 0 and len(REQS) == 1 and REQS[0][1] == "bytes=0-" and read(P(d)) == DATA, (rc, REQS, out[-200:]))

# ---- 12b. status: lock probe and metadata age ----
def status_line(d):
    out, _, _ = run(["--status", "--dir", d, "--name", "t.ipsw", "--size", str(N), "--url", URL, "--sha256", SHA]); return out
d = fresh("t14a")
s = status_line(d)
check("status of an empty directory: lock=free, no lock file created by the probe, meta_age=-1", "lock=free" in s and "meta_age=-1" in s and not os.path.exists(P(d, ".lock")), s)
run(args(d, stop=3 << 20)); s = status_line(d)
check("  after a paused run: lock=free, meta_age is a small number of seconds", "lock=free" in s and re.search(r"meta_age=(\d+)", s) and int(re.search(r"meta_age=(\d+)", s)[1]) < 30, s)
d = fresh("t14b"); M["slow"] = 1
p = subprocess.Popen([tool] + args(d), stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
for _ in range(100):
    if len(REQS) >= 1: break
    time.sleep(0.05)
time.sleep(0.5); s = status_line(d)
out2, rc2, _ = run(args(d))
check("while a downloader runs: status says lock=held (and the probe does not disturb it); a second start is refused with code 2", "lock=held" in s and rc2 == 2 and "another download" in out2, (s, rc2, out2[-200:]))
p.send_signal(signal.SIGTERM)
try: o, _ = p.communicate(timeout=10)
except subprocess.TimeoutExpired: p.kill(); o = b"TIMEOUT"
check("  the running one still stops cleanly on SIGTERM (exit 8) and afterwards the status says lock=free", p.returncode == 8 and "lock=free" in status_line(d), (p.returncode, o[-200:]))

# ---- 12b. the receive-buffer comparison switch (host loopback; default identical) ----
for rb, want in ((None, "recv_buffer=0"), ("1", "recv_buffer=1"), ("0", "recv_buffer=0")):
    d = fresh("t12b" + str(rb)); M.clear()
    out, rc, _ = run(args(d, "--stop-after", str(N // 2), extra_args=(["--recv-buffer", rb] if rb else [])))
    pb = read(P(d, ".part"))[:1 << 20] if os.path.exists(P(d, ".part")) else b""
    check(f"--recv-buffer {rb}: start line says {want}, planned pause (exit 7), partial bytes equal the source", want in out and rc == 7 and len(pb) == 1 << 20 and pb == DATA[:1 << 20], (rc, out[-300:]))
# ---- 13. the shipped build ----
d = fresh("t13"); n = len(REQS)
out, rc, _ = run(["--dir", d], t=shipped)
check("shipped build without --full or --stop-after: refused, nothing sent", rc == 2 and "nothing to do" in out, (rc, out))
out, rc, _ = run(["--dir", d, "--full", "--stop-after", "1000"], t=shipped)
check("shipped build: --full and --stop-after together are refused", rc == 2 and "exclude each other" in out, (rc, out))
out, rc, _ = run(["--dir", d, "--stop-after", "1000", "--url", URL], t=shipped)
check("shipped build has no --url (or any other test argument)", rc == 2 and "unknown argument" in out, (rc, out))
out, rc, _ = run(["--dir", d, "--parallel", "3"], t=shipped)
check("shipped build: --parallel takes 1, 2, 4 or 8 only", rc == 2 and "must be 1, 2, 4 or 8" in out, (rc, out))
out, rc, _ = run(["--dir", d, "--parallel", "4"], t=shipped)
check("shipped build: --parallel 4 is accepted as an option (then 'nothing to do' without --full)", rc == 2 and "nothing to do" in out, (rc, out))
out, rc, _ = run(["--dir", d, "--parallel", "2", "--recv-buffer", "2"], t=shipped)
check("shipped build: --recv-buffer takes 0 or 1 only", rc == 2 and "--recv-buffer" in out, (rc, out))
out, rc, _ = run(["--dir", d, "--recv-buffer", "1"], t=shipped)
check("shipped build: --recv-buffer 1 is accepted as an option (then 'nothing to do' without --full)", rc == 2 and "nothing to do" in out, (rc, out))
out, rc, _ = run(["--dir", d, "--stop-after", "1000", "--chunk-size", "1000"], t=shipped)
check("shipped build has no --chunk-size (the segment size is fixed)", rc == 2 and "unknown argument" in out, (rc, out))
out, rc, _ = run(["--dir", d, "--stop-after", "1000", "--retries", "9"], t=shipped)
check("shipped build has no --retries / --retry-base-ms either", rc == 2 and "unknown argument" in out, (rc, out))
st = subprocess.run(["strings", shipped], capture_output=True).stdout.decode()
check("shipped binary: compiled-in Apple URL and SHA-256, no loopback allowance", "updates.cdn-apple.com" in st and "3d87686b691ac765" in st and "127.0.0.1" not in st, "")
check("test binary does contain the loopback allowance (so the check above is not vacuous)", "127.0.0.1" in subprocess.run(["strings", tool], capture_output=True).stdout.decode(), "")

print("FAILED:", fails if fails else "none")
sys.exit(1 if fails else 0)

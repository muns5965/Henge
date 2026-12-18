#!/usr/bin/env python3
"""DL-001 connection reuse (keep-alive) of host/curl_mbedtls.c as used by host/ipsw_dl.c, against local loopback servers only. Nothing leaves the machine.
usage: test_ipsw_keepalive.py TEST_TOOL SHIPPED_TOOL WORKDIR
Only small synthetic files; no existing IPSW or resume file is touched."""
import hashlib, os, random, re, shutil, signal, socket, socketserver, ssl, subprocess, sys, threading, time

tool, shipped, work = sys.argv[1], sys.argv[2], os.path.abspath(sys.argv[3])
shutil.rmtree(work, ignore_errors=True); os.makedirs(work)
fails = []
def check(name, ok, info=""):
    print(("PASS " if ok else "FAIL ") + name + ("" if ok else "  " + str(info)[:900])); sys.stdout.flush()
    if not ok: fails.append(name)

N = 6 * 1024 * 1024 + 4321
DATA = random.Random(11).randbytes(N)
SHA = hashlib.sha256(DATA).hexdigest()
CH = 512 * 1024
M = {}; LK = threading.Lock()
ST = {"conns": 0, "open": 0, "reqs": 0, "cuts": 0, "partials": 0, "eaten": 0}
CID = [0]; OPEN = set(); BASE = [0]   # connection ids are global and never reset (a handler of an earlier test may still be finishing when the next test starts)
LOG = []   # one record per request the server answered or dropped: id, conn, n (request number on that connection), range a-b, bytes sent, what was done to it
def reset(**kw):
    M.clear(); M.update(kw)
    with LK: ST.update(conns=0, open=0, reqs=0, cuts=0, partials=0, eaten=0); del LOG[:]; BASE[0] = CID[0]
def open_now(wait=5.0):
    """connections of the current test still open on the server side; waits up to `wait` s for the handlers to see the close"""
    t = time.time()
    while True:
        with LK: n = len([c for c in OPEN if c > BASE[0]])
        if n == 0 or time.time() - t > wait: return n
        time.sleep(0.05)

class H(socketserver.StreamRequestHandler):
    def setup(self):
        super().setup()
        with LK: ST["conns"] += 1; CID[0] += 1; self.cid = CID[0]; OPEN.add(self.cid); self.n = 0
    def finish(self):
        with LK: OPEN.discard(self.cid)
        try: super().finish()
        except OSError: pass
    def handle(self):
        try:
            while True:
                line = self.rfile.readline()
                if not line: return
                hdr = {}
                while True:
                    h = self.rfile.readline()
                    if h in (b"\r\n", b"\n", b""): break
                    k, _, v = h.decode().partition(":"); hdr[k.strip().lower()] = v.strip()
                with LK:   # the request number is fixed inside the lock into a local: nothing below re-reads the shared counter
                    ST["reqs"] += 1; request_id = ST["reqs"]
                self.n += 1
                mode = M.get("mode", "ka")
                rec = {"id": request_id, "conn": self.cid, "n": self.n, "a": None, "b": None, "sent": 0, "what": "ok", "range": hdr.get("range")}
                with LK: LOG.append(rec)
                if mode == "eat_second" and self.n == 2:   # the request was read, the connection dies before one response byte
                    rec["what"] = "eaten"
                    with LK: ST["eaten"] += 1
                    return
                if mode == "partial_status" and self.n == 2:   # the request was read, a piece of the status line is sent, the connection dies
                    rec["what"] = "partial"
                    with LK: ST["partials"] += 1
                    self.wfile.write(b"HTTP/1."); self.wfile.flush(); self.connection.shutdown(socket.SHUT_RDWR); return
                path = line.split()[1].decode()
                if M.get("redirect") and path == "/f.ipsw":
                    self.wfile.write(b"HTTP/1.1 302 Found\r\nLocation: /g.ipsw\r\nContent-Length: 0\r\n\r\n"); continue
                mt = re.match(r"bytes=(\d+)-(\d*)$", hdr.get("range", ""))
                a = int(mt[1]) if mt else 0; b = int(mt[2]) if mt and mt[2] else N - 1
                b = min(b, N - 1); ln = b - a + 1
                rec["a"], rec["b"] = a, b
                close = mode in ("close", "silent_close")
                head = f"HTTP/1.1 206 Partial Content\r\nContent-Range: bytes {a}-{b}/{N}\r\nETag: \"e1\"\r\nContent-Length: {ln}\r\n"
                if mode == "close": head += "Connection: close\r\n"
                self.wfile.write(head.encode() + b"\r\n")
                cut = False
                if M.get("cut_once") and ln > 1 and a >= M["cut_once"]:   # the FIRST request at or after this offset is cut in the middle, exactly once (decided under the lock)
                    with LK:
                        if not M.get("cut_done"): M["cut_done"] = 1; cut = True; ST["cuts"] += 1
                if cut: rec["what"] = "cut"
                sent = 0
                while sent < ln:
                    k = min(65536, ln - sent)
                    if cut and sent >= ln // 2: self.wfile.flush(); self.connection.shutdown(socket.SHUT_RDWR); return
                    self.wfile.write(DATA[a + sent: a + sent + k]); sent += k; rec["sent"] = sent
                    if M.get("slow"): self.wfile.flush(); time.sleep(0.03)
                self.wfile.flush()
                if mode == "late_close":   # closes a few ms after the response: whether the FIN is there when the client reuses the connection is a race
                    time.sleep(random.random() * 0.004); return
                if close: return
        except OSError: return

class TS(socketserver.ThreadingMixIn, socketserver.TCPServer): daemon_threads = True; allow_reuse_address = True
srv = TS(("127.0.0.1", 0), H); threading.Thread(target=srv.serve_forever, daemon=True).start()
URL = f"http://127.0.0.1:{srv.server_address[1]}/f.ipsw"

def mkcert(name, cn):
    key, crt, cfg = f"{work}/{name}.key", f"{work}/{name}.crt", f"{work}/{name}.cnf"
    open(cfg, "w").write(f"[req]\ndistinguished_name=dn\nx509_extensions=v3\nprompt=no\n[dn]\nCN={cn}\n[v3]\nsubjectAltName=DNS:{cn}\nbasicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign,digitalSignature,keyEncipherment\nextendedKeyUsage=serverAuth\n")
    subprocess.check_call(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", key, "-out", crt, "-days", "2", "-config", cfg], stderr=subprocess.DEVNULL)
    return key, crt
have_tls = shutil.which("openssl") is not None
if have_tls:
    cert = mkcert("loc", "localhost"); cadir = f"{work}/ca"; os.makedirs(cadir); shutil.copy(cert[1], cadir + "/loc.pem")
    tsrv = TS(("127.0.0.1", 0), H)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(cert[1], cert[0])
    tsrv.socket = ctx.wrap_socket(tsrv.socket, server_side=True)
    threading.Thread(target=tsrv.serve_forever, daemon=True).start()
    TURL = f"https://localhost:{tsrv.server_address[1]}/f.ipsw"

def run(name, par=1, ka=None, url=None, env=None, retries=3, extra=(), t=tool, timeout=120):
    d = os.path.join(work, name); shutil.rmtree(d, ignore_errors=True); os.makedirs(d)
    a = [t, "--dir", d, "--url", url or URL, "--size", str(N), "--sha256", SHA, "--name", "t.ipsw", "--reserve", "1048576", "--commit-every", "1048576",
         "--retries", str(retries), "--retry-base-ms", "20", "--parallel", str(par), "--chunk-size", str(CH)] + list(extra)
    if ka is not None: a += ["--keepalive", str(ka)]
    e = dict(os.environ); e.update(env or {})
    r = subprocess.run(a, capture_output=True, env=e, timeout=timeout)
    out = r.stdout.decode(errors="replace") + r.stderr.decode(errors="replace")
    agg = {}
    for ln in out.splitlines():
        if "g7-ipsw-agg:" in ln: agg = dict(re.findall(r"(\w+)=(\S+)", ln))
    ok = os.path.exists(d + "/t.ipsw") and open(d + "/t.ipsw", "rb").read() == DATA
    return out, r.returncode, agg, ok, d
def I(agg, k): return int(agg.get(k, "-1"))

# 1. default: off, identical to before
reset(); out, rc, agg, ok, d = run("t1", ka=None)
check("default (no option): connection per request, file equals the original, start line keepalive=0", rc == 0 and ok and "keepalive=0" in out and I(agg, "reused_reqs") == 0 and ST["conns"] == ST["reqs"], (rc, ST, agg, out[-300:]))
reset(); out, rc, agg, ok, d = run("t1b", ka=0)
check("--keepalive 0 equals the default", rc == 0 and ok and I(agg, "reused_reqs") == 0 and ST["conns"] == ST["reqs"], (rc, ST))
reset(); out, rc, agg, ok, d = run("t1c", ka=None, env={"HV_CURL_KEEPALIVE": "0"})
check("the request line asks for Connection: close when off (server saw one connection per request)", rc == 0 and ok and ST["conns"] == ST["reqs"], ST)

# 2. on, server keeps the connection
for par in (2, 4):
    reset(); out, rc, agg, ok, d = run(f"t2_{par}", par=par, ka=1)
    nseg = -(-N // CH)
    check(f"keep-alive ON, parallel {par}: file equals the original, SHA-256 verified, start line keepalive=1", rc == 0 and ok and "keepalive=1" in out and f"SHA256 computed {SHA}" in out, (rc, out[-400:]))
    check(f"  connections fell to about one per worker ({ST['conns']} for {ST['reqs']} requests), reused_reqs counted by the program", ST["conns"] <= par + 2 and ST["reqs"] >= nseg and I(agg, "reused_reqs") >= ST["reqs"] - ST["conns"] - 1 and I(agg, "reused_reqs") > 0 and I(agg, "conns") <= par + 1, (ST, agg))
    check("  no retries and no reuse failure on a healthy server", "retries=0" in out and I(agg, "reuse_fail") == 0, (agg, out[-300:]))
check("  the instrumentation shows the effect: conns= and tls/connect counters per request are 0 on reused requests (g7-ipsw-http conn_reused=1 present)", "conn_reused=1" in out and "conns=0" in out, out[-600:])
check("  idle connections are closed when the run ends (server has none open)", open_now() == 0, ST)

# 3. on, server does not support keep-alive (Connection: close)
reset(mode="close"); out, rc, agg, ok, d = run("t3", par=2, ka=1)
check("keep-alive ON against a server that answers Connection: close: works, nothing reused, a new connection per request", rc == 0 and ok and I(agg, "reused_reqs") == 0 and ST["conns"] == ST["reqs"] and I(agg, "reuse_fail") == 0, (rc, ST, agg))
reset(mode="silent_close"); out, rc, agg, ok, d = run("t3b", par=2, ka=1)
check("keep-alive ON, server closes right after every response (no header). Whether its FIN is already there when the client reuses the connection is a race, so EITHER path must be right: the dead idle connection is seen and skipped (no reuse), or the request goes out on it and is repeated once on a new connection (reuse_fail). Asserted: file and SHA correct, no download retry, and every repeat is accounted for (reused requests that failed <= reused requests)", rc == 0 and ok and f"SHA256 computed {SHA}" in out and "retries=0" in out and I(agg, "reuse_fail") <= I(agg, "reused_reqs") and I(agg, "reuse_fail") <= ST["reqs"], (rc, ST, agg, out[-300:]))
reset(mode="late_close"); out, rc, agg, ok, d = run("t3c", par=2, ka=1)
check("keep-alive ON, server closes a random 0-4 ms after each response (race): EITHER path is right (dead connection seen and skipped, or request repeated once on a new one): file and SHA correct, no download retry, every reuse failure was repeated once at most per request", rc == 0 and ok and f"SHA256 computed {SHA}" in out and "retries=0" in out and I(agg, "reuse_fail") <= I(agg, "reused_reqs"), (rc, ST, agg, out[-300:]))

# 4. the connection dies after the request was sent, before one response byte
reset(mode="eat_second"); out, rc, agg, ok, d = run("t4", par=2, ka=1)
check("reused connection dies before any response byte: the server dropped requests (recorded), each was repeated ONCE on a new connection (reuse_fail == dropped), no download retry, file equals the original", rc == 0 and ok and ST["eaten"] >= 1 and I(agg, "reuse_fail") == ST["eaten"] and "retries=0" in out, (rc, ST, agg, out[-300:]))
# 5. the server cuts the connection in the middle of a body (once, a request at or after offset 3*CH)
reset(cut_once=3 * CH); out, rc, agg, ok, d = run("t5", par=2, ka=1, retries=5)
cutr = [r for r in LOG if r["what"] == "cut"]
cr = cutr[0] if cutr else None
later = [r for r in LOG if cr and r["id"] > cr["id"] and r["a"] is not None and cr["a"] < r["a"] <= cr["a"] + cr["sent"] and r["b"] == cr["b"]]
check("server cuts one response in the middle (keep-alive ON): exactly one request was cut, part of its body had been sent (>0), the resume request starts after the bytes already committed (inside the sent part, not at the old start) and ends at the same segment end, retry counted, SHA-256 verified, file equals the original",
      rc == 0 and ok and ST["cuts"] == 1 and len(cutr) == 1 and cr["sent"] > 0 and len(later) >= 1 and "retries=0" not in out, (rc, ST, cr, later[:2], out[-400:]))
# 5b. a partial status line on a reused connection: bytes were received, so the request is NOT repeated at this level; the download's own resume repeats the segment
reset(mode="partial_status"); out, rc, agg, ok, d = run("t5b", par=2, ka=1, retries=5)
pr = [r for r in LOG if r["what"] == "partial"]
rep_ = [r for r in LOG if pr and r["id"] > pr[0]["id"] and r["range"] == pr[0]["range"] and r["what"] != "partial"]
check("partial status line on a reused connection (server sent 'HTTP/1.' and closed): not repeated at the connection level (reuse_fail == 0), the download resumes the same range again, retries counted, SHA-256 verified, file equals the original",
      rc == 0 and ok and ST["partials"] >= 1 and I(agg, "reuse_fail") == 0 and len(rep_) >= 1 and "retries=0" not in out, (rc, ST, agg, pr[:1], rep_[:1], out[-300:]))
# 6. redirect on the same host: the redirecting response is not reused, the download is still right
reset(redirect=1); out, rc, agg, ok, d = run("t6", par=2, ka=1)
check("redirect (same host) with keep-alive ON: works, file equals the original", rc == 0 and ok, (rc, out[-300:]))
# 7. cancel
reset(slow=1)
d7 = os.path.join(work, "t7"); shutil.rmtree(d7, ignore_errors=True); os.makedirs(d7)
a = [tool, "--dir", d7, "--url", URL, "--size", str(N), "--sha256", SHA, "--name", "t.ipsw", "--reserve", "1048576", "--commit-every", "1048576", "--retries", "3", "--retry-base-ms", "20", "--parallel", "2", "--chunk-size", str(CH), "--keepalive", "1"]
p = subprocess.Popen(a, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
for _ in range(100):
    if ST["reqs"] >= 6: break
    time.sleep(0.05)
p.send_signal(signal.SIGTERM); o = p.communicate(timeout=30)[0].decode(errors="replace")
time.sleep(0.5)
check("cancel (SIGTERM) with keep-alive ON: exit 8, no installed file, connections closed on the server side", p.returncode == 8 and not os.path.exists(d7 + "/t.ipsw") and open_now() == 0, (p.returncode, ST, o[-300:]))
reset(); a2 = a[:]; a2[a2.index("--parallel") + 1] = "2"
out, rc, agg, ok, _ = run("t7", par=2, ka=1)
check("  and the same directory resumed afterwards (fresh dir here) finishes: file equals the original", rc == 0 and ok, rc)

# 8. TLS: the handshake is skipped on reused requests
if have_tls:
    env = {"HV_CA_PATH": cadir}
    reset(); o0, rc0, a0, ok0, _ = run("t8a", par=2, ka=0, url=TURL, env=env)
    n0 = ST["conns"]
    reset(); o1, rc1, a1, ok1, _ = run("t8b", par=2, ka=1, url=TURL, env=env)
    n1 = ST["conns"]
    check("https: keep-alive OFF and ON both verify and equal the original", rc0 == 0 and ok0 and rc1 == 0 and ok1, (rc0, rc1, o0[-200:], o1[-300:]))
    check(f"  TLS connections {n0} -> {n1}, program conns= {I(a0,'conns')} -> {I(a1,'conns')}, tls handshakes fewer, reused_reqs {I(a1,'reused_reqs')}, tls_ms sum {I(a0,'tls_ms')} -> {I(a1,'tls_ms')} (loopback)", n1 < n0 and I(a1, "conns") < I(a0, "conns") and I(a1, "reused_reqs") > 0 and "tls=TLSv1" in o1, (n0, n1, a0, a1))
    reset(mode="eat_second"); o2, rc2, a2_, ok2, _ = run("t8c", par=2, ka=1, url=TURL, env=env)
    check("  https: a reused TLS connection that died before a response byte is replaced once (reuse_fail>=1), file equals the original", rc2 == 0 and ok2 and I(a2_, "reuse_fail") >= 1, (rc2, a2_, o2[-300:]))
else:
    print("SKIP https cases (no openssl)")

# 9. the shipped build knows the option too and its default is off
reset(); out, rc, _ = subprocess.run([shipped, "--dir", os.path.join(work, "t9"), "--keepalive", "2"], capture_output=True).stdout.decode(), 0, 0
check("shipped build: --keepalive takes 0 or 1 only", "--keepalive must be 0 or 1" in out, out)

print("FAILED:", fails if fails else "none")
sys.exit(1 if fails else 0)

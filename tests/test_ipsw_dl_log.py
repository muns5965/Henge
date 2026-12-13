#!/usr/bin/env python3
"""Tests of the per-run error log of host/ipsw_dl.c (the "dl: g7-ipsw-*" lines): every kind of failure must leave a log that tells it apart from the others, and
no log may contain a URL's credentials, query or token. Local servers only; nothing leaves the machine.
usage: test_ipsw_dl_log.py TEST_TOOL WORKDIR
TEST_TOOL: tools/ipswdl-test's loopback/test build (HV_DL_TEST + HV_DL_ALLOW_HTTP_TEST), linked with a GNU build id (tools/ipswdl-log-test.sh does that)."""
import hashlib, http.server, os, random, re, resource, shutil, signal, socket, socketserver, ssl, subprocess, sys, tempfile, threading, time

tool, work = sys.argv[1], os.path.abspath(sys.argv[2])
shutil.rmtree(work, ignore_errors=True); os.makedirs(work)
fails = []
def check(name, ok, info=""):
    print(("PASS " if ok else "FAIL ") + name + ("" if ok else "  " + str(info)[:900])); sys.stdout.flush()
    if not ok: fails.append(name)

rnd = random.Random(11)
N = 6 * 1024 * 1024 + 4321
DATA = rnd.randbytes(N)
SHA = hashlib.sha256(DATA).hexdigest()
M = {}
class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, *a): pass
    def do_GET(self):
        rng, ifr = self.headers.get("Range"), self.headers.get("If-Range")
        if M.get("redirect") and self.path.startswith("/start"):
            self.send_response(302); self.send_header("Location", M["redirect"]); self.send_header("Content-Length", "0"); self.send_header("Connection", "close"); self.end_headers(); return
        if "status" in M:
            self.send_response(M["status"]); self.send_header("Content-Length", "0"); self.send_header("Connection", "close"); self.end_headers(); return
        etag = M.get("etag", '"e1"')
        mt = re.match(r"bytes=(\d+)-(\d*)$", rng or "")
        start, end = (int(mt[1]), int(mt[2]) if mt[2] else N - 1) if mt else (0, N - 1)
        full = (not mt) or M.get("ignore_range") or (M.get("honor_ifrange") and ifr is not None and ifr != etag)
        if full: start, end = 0, N - 1
        n = end - start + 1
        self.send_response(200 if full else 206)
        if not full: self.send_header("Content-Range", f"bytes {start}-{end}/{N}")
        self.send_header("ETag", etag); self.send_header("Content-Length", str(n)); self.send_header("Connection", "close"); self.end_headers()
        drop = M.get("drop_at"); sent = 0
        try:
            while sent < n:
                k = min(256 * 1024, n - sent)
                if drop is not None and sent + k > drop: k = drop - sent
                if k <= 0: break
                self.wfile.write(DATA[start + sent:start + sent + k]); sent += k
                if M.get("slow"): time.sleep(0.25)
                if drop is not None and sent >= drop: break
        except OSError: pass
        self.close_connection = True
class TS(socketserver.ThreadingMixIn, http.server.HTTPServer): daemon_threads = True
srv = TS(("127.0.0.1", 0), H); threading.Thread(target=srv.serve_forever, daemon=True).start()
PORT = srv.server_address[1]
URL = f"http://127.0.0.1:{PORT}/f.ipsw"

def closed_port():
    s = socket.socket(); s.bind(("127.0.0.1", 0)); p = s.getsockname()[1]; s.close(); return p

CTX = "model=TestPad soc=TestSoC sdk=34 henge=abc1234"
def fresh(name):
    d = os.path.join(work, name); shutil.rmtree(d, ignore_errors=True); os.makedirs(d); M.clear(); return d
def run(d, url=URL, sha=SHA, extra=(), retries=0, timeout=90, pre=None, env_extra=None):
    a = [tool, "--dir", d, "--url", url, "--size", str(N), "--sha256", sha, "--name", "t.ipsw", "--reserve", str(1 << 20), "--commit-every", str(1 << 20),
         "--retries", str(retries), "--retry-base-ms", "20", "--full"] + list(extra)
    env = dict(os.environ, HENGE_IPSW_CTX=CTX); env.update(env_extra or {})
    r = subprocess.run(a, capture_output=True, timeout=timeout, env=env, preexec_fn=pre)
    return r.stdout.decode(errors="replace") + r.stderr.decode(errors="replace"), r.returncode
def num(x):
    try: return int(x)
    except (ValueError, TypeError): return -1
class Rec(dict):
    def __missing__(self, k): return ""          # a missing field reads as "" (so a program without the log fails the checks instead of crashing the script)
class Lines(dict):
    def __missing__(self, k): return [Rec()]
def parse(out):
    """the g7-ipsw lines: kind -> list of dicts"""
    res = Lines()
    for ln in out.splitlines():
        m = re.match(r"dl: g7-ipsw-(\w+): (.*)$", ln)
        if not m: continue
        kv = Rec({k: (v or q) for k, q, v in re.findall(r'(\w+)=(?:"([^"]*)"|(\S*))', m[2])})
        res.setdefault(m[1], []).append(kv)
    return res
def last_err(L): return L["error"][-1] if "error" in L else Rec()
def sig(L):
    e, en = last_err(L), L["end"][0]
    return (en["exit"], e.get("stage"), e.get("curl_code"), e.get("http"), e.get("op"), e.get("errno"), e.get("detail") if e.get("stage") == "range_etag" else "")
SIGS = {}
def case(name, out, rc, want_exit, want_stage, **kw):
    L = parse(out); en = L["end"][0]; e = last_err(L)
    ok = rc == want_exit and en.get("exit") == str(want_exit) and e.get("stage") == want_stage and "start" in L
    for k, v in kw.items():
        src = e if k in e or k in ("curl_code", "http", "errno", "op", "detail") else en
        got = src.get(k, "")
        ok = ok and (v(got) if callable(v) else got == str(v))
    check(f"{name}: exit {want_exit}, stage={want_stage}, a start line and an end line", ok, (rc, e, en, out[-600:]))
    if "end" in L: SIGS[name] = sig(L)
    return L

# ---- 0. success: all line kinds, fields, the build id equals the ELF note ----
d = fresh("ok"); out, rc = run(d); L = parse(out)
st, en, ht = L["start"][0], L["end"][0], L["http"][0]
rb = subprocess.run(["readelf", "-n", tool], capture_output=True).stdout.decode(); m = re.search(r"Build ID: ([0-9a-f]+)", rb)
check("success: g7-ipsw-start carries the program's own GNU build id (== readelf -n), abi, TLS library, ctx from the app, URL without query",
      rc == 0 and m and st["build_id"] == m[1] and st["abi"] in ("arm64-v8a", "x86_64", "armeabi-v7a") and st["tls"].startswith("mbedtls-") and st["ctx"] == CTX and st["url"] == f"http://127.0.0.1:{PORT}/f.ipsw", (st, m))
check("  g7-ipsw-storage has required/available/part_bytes", "storage" in L and all(k in L["storage"][0] for k in ("required", "available", "part_bytes", "committed")), L.get("storage"))
check("  g7-ipsw-http has attempt/status/range_start/etag_match/redirects", ht["status"] == "206" and ht["range_start"] == "0" and ht["etag_match"] == "new" and ht["redirects"] == "0" and ht["attempt"] == "1", ht)
check("  g7-ipsw-end: exit 0, bytes, sha256=match, no error line", en["exit"] == "0" and en["downloaded_bytes"] == str(N) and en["committed_bytes"] == str(N) and en["expected_bytes"] == str(N) and en["sha256"] == "match" and en["retries"] == "0" and "error" not in L and num(en["elapsed_ms"]) >= 0, en)
check("  the existing lines are still there (STATE, REQUEST, REPLY, PROGRESS, SHA256, TIME, RESULT)", all(k in out for k in ("dl: STATE ", "dl: REQUEST ", "dl: REPLY 206", "dl: PROGRESS ", "dl: SHA256 computed", "dl: TIME ", "dl: RESULT 0 ")), out[-400:])

# ---- 1. network ----
d = fresh("dns"); out, rc = run(d, url="https://henge-no-such-host.invalid/p/f.ipsw?token=SECRETQ")
L = case("DNS failure", out, rc, 5, "dns", curl_code="6", gai_rc=lambda v: v not in ("", "0"))
d = fresh("refused"); out, rc = run(d, url=f"http://127.0.0.1:{closed_port()}/f.ipsw")
L = case("TCP connect refused", out, rc, 5, "tcp_connect", curl_code="7", conn_errno="111")
# connect timeout: a listener whose accept queue is full drops further SYNs on Linux
ls = socket.socket(); ls.bind(("127.0.0.1", 0)); ls.listen(0); lp = ls.getsockname()[1]; fill = []
for _ in range(8):
    c = socket.socket(); c.setblocking(False)
    try: c.connect(("127.0.0.1", lp))
    except OSError: pass
    fill.append(c)
time.sleep(0.3)
d = fresh("ctimeout"); out, rc = run(d, url=f"http://127.0.0.1:{lp}/f.ipsw", extra=["--connect-timeout", "1"], timeout=30)
L = case("TCP connect timeout", out, rc, 5, "tcp_connect", curl_code="7", conn_errno="-1")
for c in fill: c.close()
ls.close()
# TLS: a self-signed server (certificate check must fail) and a server that does not speak TLS on an https URL
cert_dir = tempfile.mkdtemp(prefix="dlcert", dir=work)
subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", cert_dir + "/k.pem", "-out", cert_dir + "/c.pem", "-days", "2", "-subj", "/CN=127.0.0.1",
                "-addext", "subjectAltName=IP:127.0.0.1"], capture_output=True, check=True)
tls_srv = TS(("127.0.0.1", 0), H); ctxs = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctxs.load_cert_chain(cert_dir + "/c.pem", cert_dir + "/k.pem")
tls_srv.socket = ctxs.wrap_socket(tls_srv.socket, server_side=True)
threading.Thread(target=tls_srv.serve_forever, daemon=True).start()
d = fresh("tlsverify"); out, rc = run(d, url=f"https://127.0.0.1:{tls_srv.server_address[1]}/f.ipsw")
L = case("TLS certificate not trusted", out, rc, 5, "tls_connect", curl_code=lambda v: v in ("60", "77"))
d = fresh("tlsplain"); out, rc = run(d, url=f"https://127.0.0.1:{PORT}/f.ipsw")
L = case("TLS handshake against a plain-HTTP server", out, rc, 5, "tls_connect", curl_code=lambda v: v in ("35", "60", "77", "56"))

# ---- 2. HTTP answers ----
for code in (403, 404, 416, 429, 503):
    d = fresh(f"http{code}"); M["status"] = code; out, rc = run(d)
    L = case(f"HTTP {code}", out, rc, 4 if code in (403, 404, 416) else 5, "http", http=str(code))
    check(f"  HTTP {code}: the g7-ipsw-http line shows status={code} and the file is not created", L["http"][-1]["status"] == str(code) and not os.path.exists(d + "/t.ipsw"), L.get("http"))

# ---- 3. connection cut mid-download: partial kept, resume possible; then a retry that succeeds ----
d = fresh("cut"); M["drop_at"] = 2 * 1024 * 1024 + 777; out, rc = run(d)
L = case("connection cut mid-download (no retries)", out, rc, 5, "transfer", partial_preserved="yes", resume="yes", committed_bytes=lambda v: 0 < num(v) <= N)
check("  the .part file and its metadata are still on disk (nothing deleted)", os.path.exists(d + "/t.ipsw.part") and os.path.exists(d + "/t.ipsw.meta"), os.listdir(d))
M.clear(); out2, rc2 = run(d); L2 = parse(out2)
check("  next run resumes (Range from the committed byte, If-Range sent, etag_match=yes) and ends with exit 0 and sha256=match", rc2 == 0 and L2["http"][0]["etag_match"] == "yes" and L2["http"][0]["if_range"] == "sent" and num(L2["http"][0]["range_start"]) > 0 and L2["end"][0]["sha256"] == "match", (L2.get("http"), L2["end"]))
d = fresh("cutretry"); M["drop_at"] = 1024 * 1024 + 5; out, rc = run(d, retries=3, extra=["--max-total", "2"]); L = parse(out)
check("  with reconnects that never get past the cut the run ends 5, retries counted, every failed request has its own error line (retry=yes)", rc == 5 and num(L["end"][0]["retries"]) >= 1 and len(L["error"]) >= 2 and L["error"][0]["retry"] == "yes", (L["end"], len(L["error"]) if "error" in L else 0))

# ---- 4. disk ----
d = fresh("nospace"); out, rc = run(d, extra=["--avail-cap", str(2 << 20)])
L = case("no free space (before anything is sent)", out, rc, 2, "storage", errno="28", resume="from_start")
check("  g7-ipsw-storage shows required > available", num(L["storage"][0]["required"]) > num(L["storage"][0]["available"]) and "http" not in L, L.get("storage"))
def small_fsize():
    signal.signal(signal.SIGXFSZ, signal.SIG_IGN); resource.setrlimit(resource.RLIMIT_FSIZE, (3 << 20, 3 << 20))
d = fresh("efbig"); out, rc = run(d, pre=small_fsize)
L = case("disk write failure (write returns an error: file size limit)", out, rc, 5, "disk_write", errno="27", op="write_part", partial_preserved="yes")
d = fresh("metafail"); os.mkdir(d + "/t.ipsw.meta.tmp"); out, rc = run(d)
L = case("metadata cannot be written", out, rc, 5, "disk_write", errno="21", op="meta_open")

# ---- 5. server answers that must not be trusted ----
d = fresh("etag"); M["drop_at"] = 2 << 20; run(d); M.clear(); M["etag"] = '"changed"'; M["honor_ifrange"] = 1; out, rc = run(d)
L = case("ETag changed between runs (server honours If-Range and answers 200)", out, rc, 4, "range_etag", http="200")
check("  the .part file and its metadata are kept, resume=no_server_answer_untrusted, the request had If-Range", os.path.exists(d + "/t.ipsw.part") and L["end"][0]["resume"] == "no_server_answer_untrusted" and L["http"][0]["if_range"] == "sent", (os.listdir(d), L["end"], L["http"]))
d = fresh("etag206"); M["drop_at"] = 2 << 20; run(d); M.clear(); M["etag"] = '"changed"'; out, rc = run(d)
L = case("a 206 that carries another strong ETag than the stored one", out, rc, 4, "range_etag", http="206")
check("  its g7-ipsw-http line says etag_match=no", L["http"][0]["etag_match"] == "no", L["http"])
d = fresh("ignorerange"); M["drop_at"] = 2 << 20; run(d); M.clear(); M["ignore_range"] = 1; out, rc = run(d)
L = case("server ignores Range (200)", out, rc, 4, "range_etag", http="200")
# From the client's side this is the same answer as "If-Range failed" above (a 200 to a Range request with If-Range): the log says so in its detail ("Range was ignored or the file changed") and
# the two are not expected to differ, so this one is not part of the distinctness comparison below.
SIGS.pop("server ignores Range (200)", None)
d = fresh("sha"); out, rc = run(d, sha="0" * 64)
L = case("SHA-256 mismatch", out, rc, 6, "sha256", sha256="mismatch", partial_preserved="yes", resume="no_hash_mismatch")
check("  the detail has the computed and the expected value; nothing was installed", SHA in last_err(L)["detail"] and "0" * 64 in last_err(L)["detail"] and not os.path.exists(d + "/t.ipsw"), last_err(L))

# ---- 6. user cancel ----
d = fresh("cancel"); M["slow"] = 1
env = dict(os.environ, HENGE_IPSW_CTX=CTX)
p = subprocess.Popen([tool, "--dir", d, "--url", URL, "--size", str(N), "--sha256", SHA, "--name", "t.ipsw", "--reserve", "1000", "--commit-every", str(1 << 20), "--retries", "0", "--full"],
                     stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
time.sleep(1.5); p.send_signal(signal.SIGTERM)
try: o, _ = p.communicate(timeout=20)
except subprocess.TimeoutExpired: p.kill(); o, _ = p.communicate()
out = o.decode(errors="replace"); L = case("user cancel (SIGTERM)", out, p.returncode, 8, "cancel", partial_preserved="yes", resume="yes")

# ---- 7. other ----
d = fresh("lock"); M["slow"] = 1
p = subprocess.Popen([tool, "--dir", d, "--url", URL, "--size", str(N), "--sha256", SHA, "--name", "t.ipsw", "--reserve", "1000", "--retries", "0", "--full"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
time.sleep(1.0); out, rc = run(d)
L = case("a second downloader of the same file", out, rc, 2, "lock")
p.send_signal(signal.SIGTERM); p.communicate(timeout=20)
d = fresh("state"); open(d + "/t.ipsw.part", "wb").write(b"x" * 1000); out, rc = run(d)
L = case("a .part file without metadata", out, rc, 3, "state")
d = fresh("args"); out, rc = run(d, sha="nothex")
L = case("bad argument (expected SHA-256 not 64 hex digits)", out, rc, 2, "args")

# ---- 8. the cases tell each other apart ----
vals = list(SIGS.values())
check("every failure above leaves a DIFFERENT (exit, stage, curl code, http, op, errno) signature (%d cases, %d distinct)" % (len(vals), len(set(vals))), len(vals) == len(set(vals)) and len(vals) >= 20, [k for k in SIGS if vals.count(SIGS[k]) > 1])

# ---- 9. secrets never reach the log ----
SECRET = "SuperSecretToken123"
leak = []
def scan(tag, out):
    for bad in (SECRET, "hunter2", "user:pw", "X-Api-Key", "Authorization", "Cookie"):
        if bad in out: leak.append((tag, bad))
d = fresh("redir"); M["redirect"] = f"http://usr:hunter2@127.0.0.1:{PORT}/real/f.ipsw?auth={SECRET}#frag"
out, rc = run(d, url=f"http://127.0.0.1:{PORT}/start/f.ipsw?token={SECRET}&sig=abc"); scan("redirect", out); L = parse(out)
check("redirect to a URL with user:password and a query: followed, redirects=1 logged, start line shows scheme+host+path only", L["http"][0]["redirects"] == "1" and "token" not in L["start"][0]["url"] and "?" not in L["start"][0]["url"], (L["http"][0], L["start"][0]["url"], rc, out[-500:]))
d = fresh("leak1"); out, rc = run(d, url=f"https://usr:hunter2@127.0.0.1:{closed_port()}/a/f.ipsw?token={SECRET}#frag"); scan("https userinfo+query, refused", out); L = parse(out)
check("https URL with userinfo and query, connection refused: the log shows only https://127.0.0.1:<port>/a/f.ipsw", L["start"][0]["url"].startswith("https://127.0.0.1:") and L["start"][0]["url"].endswith("/a/f.ipsw"), L["start"][0]["url"])
d = fresh("leak2"); out, rc = run(d, url=f"https://usr:hunter2@henge-no-such-host.invalid/a/f.ipsw?token={SECRET}"); scan("https userinfo+query, dns", out)
d = fresh("leak3"); M["status"] = 403; out, rc = run(d, url=URL + f"?token={SECRET}"); scan("403 with query", out)
check("no log line of any of these runs contains the token, the password or the user name (all lines of stdout scanned, not only g7-ipsw ones)", not leak, leak)

print("FAILED:", fails if fails else "none")
sys.exit(1 if fails else 0)

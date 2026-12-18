#define _GNU_SOURCE 1
#include "ipsw_dl.h"
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>
#include "curl/curl.h"
#include "curl_last.h"
#include "mbedtls/sha256.h"
#include "mbedtls/version.h"

#define PATHCAP 1200
typedef struct {
    const DlCfg *c;
    char part[PATHCAP], meta[PATHCAP], metatmp[PATHCAP], lockp[PATHCAP], fin[PATHCAP];
    int lockfd, fd;
    mbedtls_sha256_context sha;
    uint64_t committed;           /* bytes in .part, hashed and (after commit) durable */
    uint64_t durable;             /* "committed" as stored in the metadata */
    char etag[160];
    uint64_t commit_every, reserve;
    long long last_prog_ns, last_sp_ns;
    uint64_t last_sp_bytes;
    int meta_broken;              /* a metadata write failed */
    /* error log (g7-ipsw-* lines): what failed last, in numbers. Touched by the workers too, under errmu. */
    pthread_mutex_t errmu;
    struct { int set; char stage[24]; int curl_code; char curl_msg[200]; int err_no; char op[24]; int http; char detail[260]; } err;
    const char *io_op; int io_errno;   /* the file operation that failed in commit()/meta_write() and its errno (main thread only) */
    unsigned attempts, retries;        /* requests started, reconnects (atomic) */
    uint64_t wire;                     /* body bytes received this run, all requests (atomic) */
    const char *sha_state;             /* "not_run", "match" or "mismatch" */
    const char *mode_name;             /* g7-ipsw-start mode= when it is not full / stop_after:N ("import") */
    long long t_start;
    /* INSTR-002 measurements. They only count and time; nothing here changes what the program does. */
    struct {   /* D1: every request of the run (atomic: the workers add), summed per request from HvCurlLast; the ms are thread time summed over connections, not wall time */
        unsigned long long req, ok, failed, stopped, conns, redirect_hops, dns_ms, tcp_ms, tls_ms, ttfb_ms, redirect_ms, body_ms, req_ms, body_bytes, recv_calls, poll_calls, bio_calls, rbuf_reqs, reused_reqs, reuse_fail;
        char tls_version[12], tls_cipher[56];   /* of the last request that had a TLS handshake (under errmu) */
    } agg;
    /* D2: the coordinator thread only (hash_range, commit, the wait loop of parallel_run) */
    uint64_t hash_ns, hash_bytes, pread_ns, pread_bytes, commits, fsync_part_ns, meta_ns, idle_ns, max_lag;
    uint64_t pre_hash_ns, pre_hash_bytes;   /* the re-read of the committed prefix before the transfer starts (a resume), kept apart from the counters above */
    /* D3: write()/pwrite() of the body in the callbacks (atomic) */
    uint64_t pwrite_ns, pwrite_n, pwrite_bytes, max_cb_bytes;
    /* D4: CPU of the worker threads, microseconds, added when each worker ends (atomic), by worker id */
    uint64_t wcpu_user_us[DL_MAX_PARALLEL], wcpu_sys_us[DL_MAX_PARALLEL];
} Dl;
#define ADD(p, v) ((void)__atomic_add_fetch(&(p), (uint64_t)(v), __ATOMIC_RELAXED))
static void atomic_max(uint64_t *p, uint64_t v) { uint64_t o = __atomic_load_n(p, __ATOMIC_RELAXED); while (v > o && !__atomic_compare_exchange_n(p, &o, v, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {} }

static long long now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (long long)t.tv_sec * 1000000000LL + t.tv_nsec; }
static void lg(const Dl *d, const char *fmt, ...) {
    if (!d->c->out) return;
    char line[700];   /* one write per line: the parallel workers log too */
    int k = snprintf(line, sizeof line, "dl: ");
    va_list ap; va_start(ap, fmt);
    int m = vsnprintf(line + k, sizeof line - (size_t)k - 2, fmt, ap);
    va_end(ap);
    size_t n = (size_t)k + (m < 0 ? 0 : (size_t)m);
    if (n > sizeof line - 2) n = sizeof line - 2;
    line[n++] = '\n';
    fwrite(line, 1, n, d->c->out); fflush(d->c->out);
}
static void setmsg(char *dst, size_t cap, const char *fmt, ...) {
    if (!cap) return;
    va_list ap; va_start(ap, fmt); vsnprintf(dst, cap, fmt, ap); va_end(ap);
}
#define LLU(x) ((unsigned long long)(x))

/* ---- the per-run error log: "dl: g7-ipsw-<kind>: key=value ..." lines (start, storage, http, error, end), written next to the existing "dl: " lines.
   The app copies them into one log file per run (see IpswRunLog.java). Nothing here changes what the program does. Rules: no URL userinfo, query, fragment, cookie or
   header value ever reaches a line (scheme + host + path only; scrub_urls also cleans text taken from libcurl's error message); values are one line, no quote characters. ---- */

/* Removes userinfo ("user:pw@") and query/fragment ("?x=y", "#z") from every "scheme://..." found in s, in place. */
static void scrub_urls(char *s) {
    char *p = s;
    while ((p = strstr(p, "://")) != NULL) {
        char *a = p + 3, *e = a;
        while (*e && *e != ' ' && *e != '"' && *e != '\'' && *e != ')' && *e != ',' && *e != ';' && *e != '\n' && *e != '\r' && *e != '\t') e++;   /* the URL token */
        char *slash = a; while (slash < e && *slash != '/') slash++;
        char *at = NULL; for (char *q = a; q < slash; q++) if (*q == '@') at = q;     /* userinfo ends at the last '@' of the authority */
        if (at) { memmove(a, at + 1, strlen(at + 1) + 1); e -= (at + 1 - a); }
        char *cut = a; while (cut < e && *cut != '?' && *cut != '#') cut++;
        if (cut < e) { memmove(cut, e, strlen(e) + 1); e = cut; }
        p = e;
    }
}
/* copy of src for use inside "..." in a log line: control characters and quotes become a space / apostrophe, URLs are scrubbed, cut to cap-1 */
static void qs(char *dst, size_t cap, const char *src) {
    if (!cap) return;
    size_t n = 0;
    for (; src && src[n] && n < cap - 1; n++) { unsigned char c = (unsigned char)src[n]; dst[n] = c == '"' ? '\'' : (c < 32 || c == 127) ? ' ' : (char)c; }
    dst[n] = 0;
    scrub_urls(dst);
    /* a bare "user:pw@host" token (libcurl's own messages print the host part of a URL as it was typed): keep what follows the last '@' */
    for (char *t = dst; *t;) {
        char *e = t; while (*e && *e != ' ') e++;
        char *at = NULL; for (char *q = t; q < e; q++) if (*q == '@') at = q;
        if (at) { memmove(t, at + 1, strlen(at + 1) + 1); e -= (at + 1 - t); }
        t = *e ? e + 1 : e;
    }
}

static void ev(const Dl *d, const char *kind, const char *fmt, ...) {
    if (!d->c || !d->c->out) return;
    char line[1600];
    int k = snprintf(line, sizeof line, "dl: g7-ipsw-%s: ", kind);
    va_list ap; va_start(ap, fmt);
    int m = vsnprintf(line + k, sizeof line - (size_t)k - 2, fmt, ap);
    va_end(ap);
    size_t n = (size_t)k + (m < 0 ? 0 : (size_t)m);
    if (n > sizeof line - 2) n = sizeof line - 2;
    line[n++] = '\n';
    fwrite(line, 1, n, d->c->out); fflush(d->c->out);
}

/* GNU build id of this program, from its own ELF note (the first object dl_iterate_phdr reports is the main program). "none" when the link had no build id. */
struct bid_ctx { char *out; size_t cap; };
static int bid_cb(struct dl_phdr_info *info, size_t size, void *ud) {
    (void)size;
    struct bid_ctx *b = ud;
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr) *ph = &info->dlpi_phdr[i];
        if (ph->p_type != PT_NOTE) continue;
        const unsigned char *q = (const unsigned char *)(info->dlpi_addr + ph->p_vaddr), *end = q + ph->p_filesz;
        while (q + sizeof(ElfW(Nhdr)) <= end) {
            const ElfW(Nhdr) *nh = (const ElfW(Nhdr) *)q;
            const unsigned char *name = q + sizeof *nh, *desc = name + ((nh->n_namesz + 3) & ~3u);
            if (desc + nh->n_descsz > end) break;
            if (nh->n_type == NT_GNU_BUILD_ID && nh->n_namesz == 4 && !memcmp(name, "GNU", 4) && nh->n_descsz > 0 && (size_t)nh->n_descsz * 2 + 1 <= b->cap) {
                for (unsigned j = 0; j < nh->n_descsz; j++) snprintf(b->out + 2 * j, 3, "%02x", desc[j]);
                return 1;
            }
            q = desc + ((nh->n_descsz + 3) & ~3u);
        }
    }
    return 1;   /* only the main program */
}
static void own_build_id(char *out, size_t cap) {
    struct bid_ctx b = { out, cap };
    snprintf(out, cap, "none");
    dl_iterate_phdr(bid_cb, &b);
}

static const char *curl_name(int c) {
    switch (c) {
    case 0: return "OK"; case 1: return "UNSUPPORTED_PROTOCOL"; case 3: return "URL_MALFORMAT"; case 5: return "COULDNT_RESOLVE_PROXY"; case 6: return "COULDNT_RESOLVE_HOST";
    case 7: return "COULDNT_CONNECT"; case 18: return "PARTIAL_FILE"; case 23: return "WRITE_ERROR"; case 28: return "OPERATION_TIMEDOUT"; case 35: return "SSL_CONNECT_ERROR";
    case 42: return "ABORTED_BY_CALLBACK"; case 47: return "TOO_MANY_REDIRECTS"; case 51: return "PEER_FAILED_VERIFICATION_OLD"; case 52: return "GOT_NOTHING"; case 53: return "SSL_ENGINE_NOTFOUND";
    case 55: return "SEND_ERROR"; case 56: return "RECV_ERROR"; case 58: return "SSL_CERTPROBLEM"; case 59: return "SSL_CIPHER"; case 60: return "PEER_FAILED_VERIFICATION";
    case 63: return "FILESIZE_EXCEEDED"; case 64: return "USE_SSL_FAILED"; case 66: return "SSL_ENGINE_INITFAILED"; case 77: return "SSL_CACERT_BADFILE"; case 80: return "SSL_SHUTDOWN_FAILED";
    case 82: return "SSL_CRL_BADFILE"; case 83: return "SSL_ISSUER_ERROR"; case 90: return "SSL_PINNEDPUBKEYNOTMATCH"; case 91: return "SSL_INVALIDCERTSTATUS";
    default: return "OTHER";
    }
}
/* Which step of the request a libcurl code belongs to. L = what the client saw on this thread (connected / tls_done). */
static const char *curl_stage(int c, const HvCurlLast *L, int https) {
    switch (c) {
    case 5: case 6: return "dns";
    case 7: return "tcp_connect";
    case 35: case 51: case 53: case 58: case 59: case 60: case 64: case 66: case 77: case 80: case 82: case 83: case 90: case 91: return "tls_connect";
    case 1: case 3: case 47: case 52: return "http";
    default: break;
    }
    if (!L->connected) return "tcp_connect";   /* e.g. a timeout before any connection existed: the connect step (the name lookup itself cannot time out here) */
    if (https && !L->tls_done) return "tls_connect";
    return "transfer";
}

/* Records what failed (the last one wins) and writes the g7-ipsw-error line. retry: the caller will try again (it may still give up later; the end line has the final word). */
static void rec_err(Dl *d, const char *stage, int ccode, const char *cmsg, int en, const char *op, int http, const char *detail, const HvCurlLast *L, int retry) {
    char cm[200], dt[260], eb[80];
    qs(cm, sizeof cm, cmsg ? cmsg : ""); qs(dt, sizeof dt, detail ? detail : ""); qs(eb, sizeof eb, en ? strerror(en) : "");
    pthread_mutex_lock(&d->errmu);
    d->err.set = 1; snprintf(d->err.stage, sizeof d->err.stage, "%s", stage); d->err.curl_code = ccode; snprintf(d->err.curl_msg, sizeof d->err.curl_msg, "%s", cm);
    d->err.err_no = en; snprintf(d->err.op, sizeof d->err.op, "%s", op ? op : "-"); d->err.http = http; snprintf(d->err.detail, sizeof d->err.detail, "%s", dt);
    pthread_mutex_unlock(&d->errmu);
    char net[260] = "";
    if (L) snprintf(net, sizeof net, " gai_rc=%d conn_errno=%d tls_rc=%d verify_flags=0x%x dns_ms=%d tcp_ms=%d tls_ms=%d connected=%d tls_done=%d request_sent=%d",
                    L->gai_rc, L->conn_errno, L->tls_rc, L->verify_flags, L->dns_ms, L->tcp_ms, L->tls_ms, L->connected, L->tls_done, L->request_sent);
    ev(d, "error", "stage=%s curl_code=%d curl_name=%s curl_msg=\"%s\" errno=%d errno_msg=\"%s\" op=%s http=%d retry=%s committed=%llu attempt=%u%s detail=\"%s\"",
       stage, ccode, curl_name(ccode), cm, en, eb, op ? op : "-", http, retry ? "yes" : "no", LLU(d->committed), __atomic_load_n(&d->attempts, __ATOMIC_RELAXED), net, dt);
}
static void fail_at(Dl *d, const char *stage, const char *op, int en, int http, const char *fmt, ...) {
    char t[260]; va_list ap; va_start(ap, fmt); vsnprintf(t, sizeof t, fmt, ap); va_end(ap);
    rec_err(d, stage, 0, "", en, op, http, t, NULL, 0);
}

void dl_cfg_default(DlCfg *c) {
    memset(c, 0, sizeof *c);
    c->reserve = 512ULL << 20; c->commit_every = 16ULL << 20; c->connect_timeout_s = 20; c->max_retries = 6; c->retry_base_ms = 2000; c->max_total = 50;
    c->parallel = 1; c->chunk_bytes = DL_CHUNK_DEFAULT;
}

static int url_ok(const char *u) {
    if (!strncasecmp(u, "https://", 8)) return 1;
#ifdef HV_DL_ALLOW_HTTP_TEST
    if (!strncasecmp(u, "http://127.0.0.1", 16) || !strncasecmp(u, "http://localhost", 16)) return 1;
#endif
    return 0;
}
static int is_hex64(const char *s) {
    if (!s || strlen(s) != 64) return 0;
    for (int i = 0; i < 64; i++) if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f') || (s[i] >= 'A' && s[i] <= 'F'))) return 0;
    return 1;
}
static uint64_t fnv(const char *s, size_t n) { uint64_t h = 1469598103934665603ULL; for (size_t i = 0; i < n; i++) { h ^= (unsigned char)s[i]; h *= 1099511628211ULL; } return h; }

static int fsync_dir(const char *dir) {
    int fd = open(dir, O_RDONLY | O_DIRECTORY);
    if (fd < 0) return -1;
    int r = fsync(fd); close(fd); return r;
}

/* ---- metadata ---- */
static int meta_write(Dl *d) {
    char body[900], all[1000];
    int n = snprintf(body, sizeof body, "HENGE-DL 1\nurl=%s\nsize=%llu\netag=%s\ncommitted=%llu\n", d->c->url, LLU(d->c->expect_size), d->etag, LLU(d->committed));
    if (n <= 0 || (size_t)n >= sizeof body) return -1;
    int m = snprintf(all, sizeof all, "%scheck=%016llx\n", body, LLU(fnv(body, (size_t)n)));
    int fd = open(d->metatmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) { d->io_op = "meta_open"; d->io_errno = errno; return -1; }
    int ok = 1; const char *op = NULL; int en = 0;
    if (write(fd, all, (size_t)m) != m) { ok = 0; op = "meta_write"; en = errno; }
    else if (fsync(fd) != 0) { ok = 0; op = "meta_fsync"; en = errno; }
    if (close(fd) != 0 && ok) { ok = 0; op = "meta_close"; en = errno; }
    if (ok && rename(d->metatmp, d->meta) != 0) { ok = 0; op = "meta_rename"; en = errno; }
    if (!ok) { d->io_op = op; d->io_errno = en; unlink(d->metatmp); return -1; }
    fsync_dir(d->c->dir);
    d->durable = d->committed;
    return 0;
}
/* 0 ok, 1 absent, -1 damaged or for something else (why filled) */
static int meta_read(Dl *d, uint64_t *committed, char *etag, size_t etagcap, char *why, size_t whycap) {
    int fd = open(d->meta, O_RDONLY);
    if (fd < 0) return errno == ENOENT ? 1 : (setmsg(why, whycap, "cannot open the metadata (%s)", strerror(errno)), -1);
    char buf[1100]; ssize_t n = read(fd, buf, sizeof buf - 1); close(fd);
    if (n <= 0) { setmsg(why, whycap, "the metadata file is empty"); return -1; }
    buf[n] = 0;
    char *ck = strstr(buf, "check=");
    if (!ck || ck == buf || ck[-1] != '\n') { setmsg(why, whycap, "the metadata has no checksum line"); return -1; }
    unsigned long long want = 0; char tail = 0;
    if (sscanf(ck, "check=%16llx%c", &want, &tail) != 2 || tail != '\n' || fnv(buf, (size_t)(ck - buf)) != want) { setmsg(why, whycap, "the metadata checksum does not match (file damaged)"); return -1; }
    *ck = 0;
    if (strncmp(buf, "HENGE-DL 1\n", 11)) { setmsg(why, whycap, "the metadata is of another version"); return -1; }
    char *url = NULL, *et = NULL; unsigned long long size = 0, com = 0; int have_size = 0, have_com = 0;
    for (char *l = buf + 11; *l;) {
        char *e = strchr(l, '\n'); if (!e) break; *e = 0;
        if (!strncmp(l, "url=", 4)) url = l + 4;
        else if (!strncmp(l, "etag=", 5)) et = l + 5;
        else if (!strncmp(l, "size=", 5)) { size = strtoull(l + 5, NULL, 10); have_size = 1; }
        else if (!strncmp(l, "committed=", 10)) { com = strtoull(l + 10, NULL, 10); have_com = 1; }
        l = e + 1;
    }
    if (!url || !et || !have_size || !have_com) { setmsg(why, whycap, "the metadata is incomplete"); return -1; }
    if (strcmp(url, d->c->url)) { setmsg(why, whycap, "the metadata is for another URL"); return -1; }
    if (size != d->c->expect_size) { setmsg(why, whycap, "the metadata is for another file size (%llu)", size); return -1; }
    if (com > size) { setmsg(why, whycap, "the metadata says more bytes than the file has"); return -1; }
    if (!et[0] || !strncmp(et, "W/", 2)) { setmsg(why, whycap, "the metadata holds no strong ETag"); return -1; }
    if (strlen(et) >= etagcap) { setmsg(why, whycap, "the metadata ETag is too long"); return -1; }
    snprintf(etag, etagcap, "%s", et); *committed = com;
    return 0;
}

static int commit(Dl *d) {   /* data first, then the metadata (main thread only) */
    long long t0 = now_ns();
    int fr = fsync(d->fd);
    long long t1 = now_ns();
    d->commits++; d->fsync_part_ns += (uint64_t)(t1 - t0);
    if (fr != 0) { d->io_op = "fsync_part"; d->io_errno = errno; d->meta_broken = 1; return -1; }
    int mr = meta_write(d);
    d->meta_ns += (uint64_t)(now_ns() - t1);
    if (mr != 0) { d->meta_broken = 1; return -1; }
    return 0;
}

static int hash_range(Dl *d, int fd, uint64_t from, uint64_t n, int quiet) {   /* hashes bytes [from, n) of fd into d->sha (main thread only: static buffer) */
    static unsigned char buf[1 << 20];
    uint64_t off = from, last = from;
    while (off < n) {
        size_t want = n - off > sizeof buf ? sizeof buf : (size_t)(n - off);
        long long t0 = now_ns();
        ssize_t r = pread(fd, buf, want, (off_t)off);
        long long t1 = now_ns();
        d->pread_ns += (uint64_t)(t1 - t0);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return -1;
        d->pread_bytes += (uint64_t)r;
        mbedtls_sha256_update(&d->sha, buf, (size_t)r);
        d->hash_ns += (uint64_t)(now_ns() - t1); d->hash_bytes += (uint64_t)r;
        off += (uint64_t)r;
        if (!quiet && off - last >= (512ULL << 20)) { lg(d, "re-reading %llu of %llu bytes", LLU(off), LLU(n)); last = off; }
    }
    return 0;
}
static int hash_prefix(Dl *d, int fd, uint64_t n) { return hash_range(d, fd, 0, n, 0); }   /* bytes [0, n) */
static void to_hex(const unsigned char *h, char *o) { static const char x[] = "0123456789abcdef"; for (int i = 0; i < 32; i++) { o[2 * i] = x[h[i] >> 4]; o[2 * i + 1] = x[h[i] & 15]; } o[64] = 0; }

/* ---- one transfer ---- */
typedef struct Chunk Chunk;
struct Chunk {
    uint64_t start, end;           /* [start, end], end inclusive */
    uint64_t got;                  /* absolute offset up to which the segment is on disk (atomic: the coordinator reads it) */
    int state;                     /* CK_*, under the pool mutex */
    unsigned fails;                /* failures in a row without enough progress */
};
enum { CK_PEND, CK_RUN, CK_DONE };
static void chunk_set_got(Chunk *ck, uint64_t v) { __atomic_store_n(&ck->got, v, __ATOMIC_RELEASE); }
static uint64_t chunk_get_got(Chunk *ck) { return __atomic_load_n(&ck->got, __ATOMIC_ACQUIRE); }
/* One line per second: bytes per second since the last line, connections in use. Same line in the single stream (conns=1). */
static void log_speed(Dl *d, long long t, uint64_t bytes, unsigned conns, unsigned allowed) {
    if (d->last_sp_ns && t > d->last_sp_ns) {
        uint64_t db = bytes >= d->last_sp_bytes ? bytes - d->last_sp_bytes : 0;
        /* the first three fields are the old line (the app parses them); the rest (INSTR-002) are CUMULATIVE since the start of the run, "key=value", in the units of their names:
           hash_ns/hash_bytes sha256 update time and bytes (coordinator), pread_ns/pread_bytes reading the file back for it, commits/fsync_part_ns/meta_ns the commit() calls (fsync of .part, metadata write),
           idle_ms the coordinator's sleeping when nothing new was contiguous, max_lag the most bytes that were contiguous on disk but not yet hashed when a drain began,
           pwrite_ns/pwrite_n/pwrite_bytes time and count of the body writes of all threads (summed thread time), max_cb the largest write-callback size */
        lg(d, "SPEED %llu conns=%u allowed=%u hash_ns=%llu hash_bytes=%llu pread_ns=%llu pread_bytes=%llu commits=%llu fsync_part_ns=%llu meta_ns=%llu idle_ms=%llu max_lag=%llu pwrite_ns=%llu pwrite_n=%llu pwrite_bytes=%llu max_cb=%llu",
           LLU(db * 1000000000ULL / (uint64_t)(t - d->last_sp_ns)), conns, allowed,
           LLU(d->hash_ns), LLU(d->hash_bytes), LLU(d->pread_ns), LLU(d->pread_bytes), LLU(d->commits), LLU(d->fsync_part_ns), LLU(d->meta_ns), LLU(d->idle_ns / 1000000), LLU(d->max_lag),
           LLU(__atomic_load_n(&d->pwrite_ns, __ATOMIC_RELAXED)), LLU(__atomic_load_n(&d->pwrite_n, __ATOMIC_RELAXED)), LLU(__atomic_load_n(&d->pwrite_bytes, __ATOMIC_RELAXED)), LLU(__atomic_load_n(&d->max_cb_bytes, __ATOMIC_RELAXED)));
    }
    d->last_sp_ns = t; d->last_sp_bytes = bytes;
}
typedef struct {
    Dl *d;
    uint64_t start, end;           /* the bytes asked for: [start, end], end inclusive; single stream: end = size - 1 */
    Chunk *ck;                     /* a parallel segment: the body goes to its place with pwrite and is not hashed here */
    int probe;                     /* parallel start: one byte, only to learn the ETag; the body is dropped */
    volatile int *stop;            /* another worker ended the run */
    uint64_t *rx;                  /* bytes received by all workers in this run */
    char tag[32];
    int status, headers_done, refused, transient, identity, weak;
    char reason[240];
    uint64_t cr_start, cr_end, cr_total; int have_cr;
    char r_etag[160];
    uint64_t body_got, wire;
    int paused, cancelled, io_error, io_errno;
    const char *stage;             /* g7-ipsw log: the step a refusal belongs to (http, range_etag, disk_write) */
    const char *io_op;             /* g7-ipsw log: the file operation behind io_error */
    int hops;                      /* status lines seen: 1 + the number of redirects followed */
} Rq;

static void refuse(Rq *r, int transient, const char *stage, const char *fmt, ...) {
    if (r->refused) return;
    r->refused = 1; r->transient = transient; r->stage = stage;
    va_list ap; va_start(ap, fmt); vsnprintf(r->reason, sizeof r->reason, fmt, ap); va_end(ap);
}
static void trim(char *s) { size_t n = strlen(s); while (n && (s[n - 1] == '\r' || s[n - 1] == '\n' || s[n - 1] == ' ')) s[--n] = 0; }

static int finish_headers(Rq *r) {
    Dl *d = r->d;
    r->headers_done = 1;
    if (r->status != 206) {
        if (r->status == 200) refuse(r, 0, "range_etag", "server answered 200, not 206: Range was ignored or the file changed (If-Range failed)");
        else if (r->status == 408 || r->status == 429 || r->status >= 500) refuse(r, 1, "http", "server answered %d (try again later)", r->status);
        else refuse(r, 0, "http", "server answered %d", r->status);
        return -1;
    }
    if (!r->identity) { refuse(r, 0, "http", "reply is content-encoded"); return -1; }
    if (!r->have_cr) { refuse(r, 0, "range_etag", "206 without a usable Content-Range"); return -1; }
    if (r->cr_total != d->c->expect_size) { refuse(r, 0, "range_etag", "the server's file size is %llu, expected %llu", LLU(r->cr_total), LLU(d->c->expect_size)); return -1; }
    if (r->cr_start != r->start) { refuse(r, 0, "range_etag", "Content-Range starts at %llu, not at the requested %llu", LLU(r->cr_start), LLU(r->start)); return -1; }
    if (r->cr_end != r->end) {
        if (r->end == d->c->expect_size - 1) refuse(r, 0, "range_etag", "Content-Range ends at %llu, not at the end of the file", LLU(r->cr_end));
        else refuse(r, 0, "range_etag", "Content-Range ends at %llu, not at the requested %llu", LLU(r->cr_end), LLU(r->end));
        return -1;
    }
    if (d->etag[0]) {
        if (strcmp(r->r_etag, d->etag)) { refuse(r, 0, "range_etag", "ETag changed: the file on the server is not the one we started with"); return -1; }
    } else {
        if (r->weak) { refuse(r, 0, "range_etag", "only a weak ETag: refusing (a strong one is required)"); return -1; }
        if (!r->r_etag[0]) { refuse(r, 0, "range_etag", "no ETag: refusing (a strong one is required)"); return -1; }
        snprintf(d->etag, sizeof d->etag, "%s", r->r_etag);
        if (meta_write(d) != 0) { r->io_error = 1; r->io_errno = d->io_errno; r->io_op = d->io_op; refuse(r, 1, "disk_write", "cannot write the metadata"); return -1; }
    }
    lg(d, "REPLY %d Content-Range bytes %llu-%llu/%llu accepted (starts where asked, ends %s, size as expected, %s)", r->status,
       LLU(r->cr_start), LLU(r->cr_end), LLU(r->cr_total), r->end == d->c->expect_size - 1 ? "at the end of the file" : "where asked", r->start ? "strong ETag equals the stored one" : "strong ETag taken and stored");
    return 0;
}
static size_t hdr_cb(char *p, size_t s, size_t n, void *ud) {
    Rq *r = ud; size_t tot = s * n;
    char line[400];
    if (r->refused) return tot;
    size_t m = tot < sizeof line - 1 ? tot : sizeof line - 1;
    memcpy(line, p, m); line[m] = 0; trim(line);
    if (!strncmp(line, "HTTP/", 5)) {
        const char *sp = strchr(line, ' ');
        r->status = sp ? atoi(sp + 1) : 0; r->hops++;
        r->have_cr = 0; r->r_etag[0] = 0; r->weak = 0; r->identity = 1; r->headers_done = 0;
    } else if (!line[0]) {
        if (!r->headers_done && r->status >= 200 && r->status / 100 != 3) finish_headers(r);
    } else if (!strncasecmp(line, "Content-Range:", 14)) {
        unsigned long long a, b, t;
        if (sscanf(line + 14, " bytes %llu-%llu/%llu", &a, &b, &t) == 3 && a <= b && b < t) { r->cr_start = a; r->cr_end = b; r->cr_total = t; r->have_cr = 1; }
    } else if (!strncasecmp(line, "ETag:", 5)) {
        const char *v = line + 5; while (*v == ' ') v++;
        if (!strncmp(v, "W/", 2)) r->weak = 1;
        else if (strlen(v) < sizeof r->r_etag) snprintf(r->r_etag, sizeof r->r_etag, "%s", v);   /* an ETag too long to store counts as none */
    } else if (!strncasecmp(line, "Content-Encoding:", 17)) {
        const char *v = line + 17; while (*v == ' ') v++;
        if (strcasecmp(v, "identity")) r->identity = 0;
    }
    return tot;
}
static size_t chunk_body(Rq *r, char *p, size_t tot) {   /* parallel segment: straight to its place in the file */
    Dl *d = r->d; Chunk *ck = r->ck;
    if (r->probe) { r->body_got += tot; return tot; }   /* one byte, only the headers mattered */
    size_t off = 0;
    long long t0 = now_ns();
    while (off < tot) {
        ssize_t w = pwrite(d->fd, p + off, tot - off, (off_t)(r->start + r->body_got + off));
        if (w < 0) { if (errno == EINTR) continue; r->io_error = 1; r->io_errno = errno; r->io_op = "pwrite_part"; return 0; }
        off += (size_t)w;
    }
    ADD(d->pwrite_ns, now_ns() - t0); ADD(d->pwrite_n, 1); ADD(d->pwrite_bytes, tot);
    r->body_got += tot;
    chunk_set_got(ck, r->start + r->body_got);
    return tot;
}
static size_t body_cb(char *p, size_t s, size_t n, void *ud) {
    Rq *r = ud; Dl *d = r->d; size_t tot = s * n;
    r->wire += tot; __atomic_add_fetch(&d->wire, tot, __ATOMIC_RELAXED);
    atomic_max(&d->max_cb_bytes, tot);
    if (r->rx) __atomic_add_fetch(r->rx, tot, __ATOMIC_RELAXED);
    if (!r->headers_done) finish_headers(r);
    if (r->refused) return 0;      /* nothing of a refused reply is written */
    if (d->c->cancel && *d->c->cancel) { r->cancelled = 1; return 0; }
    if (r->stop && *r->stop) { r->cancelled = 1; return 0; }
    if (r->body_got + tot > r->end + 1 - r->start) { refuse(r, 0, "range_etag", "more body than the Content-Range announced"); return 0; }
    if (r->ck || r->probe) return chunk_body(r, p, tot);
    size_t take = tot;
    if (d->c->stop_after) { uint64_t room = d->c->stop_after > d->committed ? d->c->stop_after - d->committed : 0; if (take > room) take = (size_t)room; }
    size_t off = 0;
    long long t0 = now_ns();
    while (off < take) {
        ssize_t w = write(d->fd, p + off, take - off);
        if (w < 0) { if (errno == EINTR) continue; r->io_error = 1; r->io_errno = errno; r->io_op = "write_part"; return 0; }
        off += (size_t)w;
    }
    long long t1 = now_ns();
    ADD(d->pwrite_ns, t1 - t0); ADD(d->pwrite_n, 1); ADD(d->pwrite_bytes, take);
    mbedtls_sha256_update(&d->sha, (const unsigned char *)p, take);
    d->hash_ns += (uint64_t)(now_ns() - t1); d->hash_bytes += take;   /* the single stream hashes inside the callback, on the transfer thread */
    d->committed += take; r->body_got += take;
    if (d->c->stop_after && d->committed >= d->c->stop_after && d->committed < d->c->expect_size) { r->paused = 1; return 0; }
    if (d->committed - d->durable >= d->commit_every) { if (commit(d) != 0) { r->io_error = 1; r->io_errno = d->io_errno; r->io_op = d->io_op; return 0; } }
    long long t = now_ns();
    if (t - d->last_prog_ns >= 1000000000LL) { d->last_prog_ns = t; lg(d, "PROGRESS %llu %llu", LLU(d->committed), LLU(d->c->expect_size)); log_speed(d, t, d->committed, 1, 1); }
    return tot;
}
static int xfer_cb(void *ud, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t e) {
    (void)a; (void)b; (void)c; (void)e;
    Rq *r = ud;
    if (r->d->c->cancel && *r->d->c->cancel) { r->cancelled = 1; return 1; }
    if (r->stop && *r->stop) { r->cancelled = 1; return 1; }
    return 0;
}

/* Progress that resets the count of failures in a row: an empirical threshold, not from any standard. */
#define DL_MIN_PROGRESS (1ULL << 20)

static int lock_dir(Dl *d, char *msg, size_t cap) {
    d->lockfd = open(d->lockp, O_RDWR | O_CREAT, 0600);
    if (d->lockfd < 0) { setmsg(msg, cap, "cannot open the lock file (%s)", strerror(errno)); return DL_REFUSED; }
    if (flock(d->lockfd, LOCK_EX | LOCK_NB) != 0) { setmsg(msg, cap, "another download of this file is running"); close(d->lockfd); d->lockfd = -1; return DL_REFUSED; }
    return 0;
}
static int init_paths(Dl *d, const DlCfg *c, char *msg, size_t cap) {
    memset(d, 0, sizeof *d);
    d->c = c; d->lockfd = -1; d->fd = -1;
    d->commit_every = c->commit_every ? c->commit_every : (16ULL << 20);
    d->reserve = c->reserve;
    if (!c->url || !c->dir || !c->name || !c->name[0] || strchr(c->name, '/') || !strcmp(c->name, ".") || !strcmp(c->name, "..")) { setmsg(msg, cap, "bad arguments"); return DL_REFUSED; }
    if (strlen(c->url) > 400) { setmsg(msg, cap, "URL too long"); return DL_REFUSED; }
    if (!url_ok(c->url)) { setmsg(msg, cap, "refusing a URL that is not https"); return DL_REFUSED; }
    if (!c->expect_size) { setmsg(msg, cap, "no expected size"); return DL_REFUSED; }
    if (c->parallel > DL_MAX_PARALLEL) { setmsg(msg, cap, "parallel must be 1..%d", DL_MAX_PARALLEL); return DL_REFUSED; }
    if (!is_hex64(c->expect_sha256)) { setmsg(msg, cap, "the expected SHA-256 must be 64 hex digits"); return DL_REFUSED; }
    struct stat st;
    if (stat(c->dir, &st) != 0 || !S_ISDIR(st.st_mode)) { setmsg(msg, cap, "the folder does not exist"); return DL_REFUSED; }
    if (snprintf(d->fin, PATHCAP, "%s/%s", c->dir, c->name) >= PATHCAP || snprintf(d->part, PATHCAP, "%s/%s.part", c->dir, c->name) >= PATHCAP ||
        snprintf(d->meta, PATHCAP, "%s/%s.meta", c->dir, c->name) >= PATHCAP || snprintf(d->metatmp, PATHCAP, "%s/%s.meta.tmp", c->dir, c->name) >= PATHCAP ||
        snprintf(d->lockp, PATHCAP, "%s/%s.lock", c->dir, c->name) >= PATHCAP) { setmsg(msg, cap, "path too long"); return DL_REFUSED; }
    return 0;
}
static void cleanup(Dl *d) {
    if (d->fd >= 0) { close(d->fd); d->fd = -1; }
    if (d->lockfd >= 0) { close(d->lockfd); d->lockfd = -1; }
}

static int finalize(Dl *d, char *msg, size_t cap) {
    unsigned char dg[32]; char hex[65];
    mbedtls_sha256_finish(&d->sha, dg); to_hex(dg, hex);
    lg(d, "SHA256 computed %s", hex);
    lg(d, "SHA256 expected %s", d->c->expect_sha256);
    d->sha_state = strcasecmp(hex, d->c->expect_sha256) ? "mismatch" : "match";
    if (strcasecmp(hex, d->c->expect_sha256)) {
        fail_at(d, "sha256", "-", 0, 0, "the file is complete but its SHA-256 differs: computed %s expected %s", hex, d->c->expect_sha256);
        setmsg(msg, cap, "the file is complete but its SHA-256 differs from the expected value: NOT installed, the .part file is kept (the file may be damaged, or the expected value may be wrong)");
        return DL_HASH_MISMATCH;
    }
    if (fsync(d->fd) != 0) { fail_at(d, "disk_write", "fsync_final", errno, 0, "fsync of the finished file failed"); setmsg(msg, cap, "fsync failed (%s)", strerror(errno)); return DL_INTERRUPTED; }
    close(d->fd); d->fd = -1;
    if (rename(d->part, d->fin) != 0) { fail_at(d, "disk_write", "rename_final", errno, 0, "cannot move the finished file to its final name"); setmsg(msg, cap, "cannot move the file to its final name (%s)", strerror(errno)); return DL_INTERRUPTED; }
    fsync_dir(d->c->dir);
    unlink(d->meta);
    setmsg(msg, cap, "complete: %llu bytes, SHA-256 verified, installed as %s", LLU(d->c->expect_size), d->c->name);
    return DL_DONE;
}

enum { TR_COMPLETE, TR_PAUSED, TR_CANCEL, TR_SERVER, TR_RETRY, TR_FATAL };

/* One HTTP request for [r->start, r->end] (open-ended "bytes=N-" when r->end is the last byte of the file and r->ck is not set: the single stream). Fills r; returns
   0, or -1 when no handle could be made. *crc and errbuf are curl's. Thread-safe: everything it touches is its own or atomic. */
static int perform(Dl *d, Rq *r, CURLcode *crc, char *errbuf) {
    const DlCfg *c = d->c;
    CURL *h = curl_easy_init();
    if (!h) return -1;
    char rng[96], ifr[220];
    if (!r->ck && !r->probe) snprintf(rng, sizeof rng, "Range: bytes=%llu-", LLU(r->start));
    else snprintf(rng, sizeof rng, "Range: bytes=%llu-%llu", LLU(r->start), LLU(r->end));
    struct curl_slist *hd = curl_slist_append(NULL, rng);
    hd = curl_slist_append(hd, "Accept-Encoding: identity");
    if (d->etag[0]) { snprintf(ifr, sizeof ifr, "If-Range: %s", d->etag); hd = curl_slist_append(hd, ifr); }
    lg(d, "REQUEST %s%s%s%s", rng + 7, d->etag[0] ? " (If-Range with the stored strong ETag)" : " (first request, ETag not yet known)", r->tag[0] ? " " : "", r->tag);
    curl_easy_setopt(h, CURLOPT_URL, c->url);
    curl_easy_setopt(h, CURLOPT_HTTPHEADER, hd);
    curl_easy_setopt(h, CURLOPT_HTTPGET, 1L);
    curl_easy_setopt(h, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(h, CURLOPT_HEADERFUNCTION, (curl_write_callback)hdr_cb);
    curl_easy_setopt(h, CURLOPT_HEADERDATA, r);
    curl_easy_setopt(h, CURLOPT_WRITEFUNCTION, (curl_write_callback)body_cb);
    curl_easy_setopt(h, CURLOPT_WRITEDATA, r);
    curl_easy_setopt(h, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(h, CURLOPT_XFERINFOFUNCTION, (curl_xferinfo_callback)xfer_cb);
    curl_easy_setopt(h, CURLOPT_XFERINFODATA, r);
    curl_easy_setopt(h, CURLOPT_ERRORBUFFER, errbuf);
    curl_easy_setopt(h, CURLOPT_CONNECTTIMEOUT, c->connect_timeout_s ? c->connect_timeout_s : 20L);
    curl_easy_setopt(h, CURLOPT_TIMEOUT, 0L);   /* no limit on the whole transfer; the stand-in's idle limit (60 s) applies */
    curl_easy_setopt(h, CURLOPT_USERAGENT, "Henge-ipsw-dl/1");
    unsigned att = __atomic_add_fetch(&d->attempts, 1, __ATOMIC_RELAXED);
    int had_etag = d->etag[0] != 0;
    long long t_req = now_ns();
    *crc = curl_easy_perform(h);
    HvCurlLast L; hv_curl_last(&L);   /* this thread, this request: how far the connection got */
    long long req_ns = now_ns() - t_req;
    curl_slist_free_all(hd); curl_easy_cleanup(h);
    ADD(d->agg.req, 1);   /* D1: every request, the first probe and the redirect hops included */
    if (*crc == CURLE_OK) ADD(d->agg.ok, 1); else ADD(d->agg.failed, 1);
    if (r->cancelled || r->paused || r->refused || r->io_error) ADD(d->agg.stopped, 1);
    ADD(d->agg.conns, L.conns); ADD(d->agg.redirect_hops, L.redirect_hops);
    ADD(d->agg.dns_ms, L.dns_ms_sum); ADD(d->agg.tcp_ms, L.tcp_ms_sum); ADD(d->agg.tls_ms, L.tls_ms_sum); ADD(d->agg.ttfb_ms, L.ttfb_ms_sum);
    ADD(d->agg.redirect_ms, L.redirect_ms); ADD(d->agg.body_ms, L.body_ms); ADD(d->agg.req_ms, req_ns / 1000000);
    ADD(d->agg.body_bytes, r->body_got); ADD(d->agg.recv_calls, L.recv_calls); ADD(d->agg.poll_calls, L.poll_calls); ADD(d->agg.bio_calls, L.bio_calls); ADD(d->agg.rbuf_reqs, L.recv_buffer ? 1 : 0); ADD(d->agg.reused_reqs, L.conn_reused ? 1 : 0); ADD(d->agg.reuse_fail, L.reuse_fail);
    if (L.tls_version[0]) { pthread_mutex_lock(&d->errmu); snprintf(d->agg.tls_version, sizeof d->agg.tls_version, "%s", L.tls_version); snprintf(d->agg.tls_cipher, sizeof d->agg.tls_cipher, "%s", L.tls_cipher); pthread_mutex_unlock(&d->errmu); }
    if (!r->refused && *crc == CURLE_OK && !r->headers_done) finish_headers(r);

    /* g7-ipsw log: one line per request (all of the first few, then only the ones that went wrong), and one error line per failed request */
    int failed = r->refused || r->io_error || (*crc != CURLE_OK && !r->cancelled && !r->paused);
    if (att <= 6 || failed) {
        const char *em = !r->status ? "no_reply" : !had_etag ? (r->r_etag[0] ? "new" : r->weak ? "weak" : "none") : !r->r_etag[0] ? "missing" : strcmp(r->r_etag, d->etag) ? "no" : "yes";
        ev(d, "http", "attempt=%u tag=%s status=%d range_start=%llu range_end=%llu if_range=%s etag_match=%s redirects=%d curl_code=%d body_bytes=%llu ms=%lld dns_ms=%d tcp_ms=%d tls_ms=%d"
           " tls=%s cipher=%s conns=%d ttfb_ms=%d redirect_ms=%d body_ms=%d recv_calls=%d poll_calls=%d bio_calls=%d recv_buffer=%d conn_reused=%d reuse_fail=%d",
           att, r->tag[0] ? r->tag : "-", r->status, LLU(r->start), LLU(r->end), had_etag ? "sent" : "no", em, r->hops > 0 ? r->hops - 1 : 0, (int)*crc, LLU(r->body_got), req_ns / 1000000LL, L.dns_ms, L.tcp_ms, L.tls_ms,
           L.tls_version[0] ? L.tls_version : "-", L.tls_cipher[0] ? L.tls_cipher : "-", L.conns, L.ttfb_ms_sum, L.redirect_ms, L.body_ms, L.recv_calls, L.poll_calls, L.bio_calls, L.recv_buffer, L.conn_reused, L.reuse_fail);
    }
    if (failed) {
        int https = !strncasecmp(c->url, "https://", 8);
        if (r->io_error) rec_err(d, "disk_write", (int)*crc, errbuf, r->io_errno, r->io_op ? r->io_op : "write_part", r->status, "writing the download to disk failed", NULL, 0);
        else if (r->refused) rec_err(d, r->stage ? r->stage : "http", (int)*crc, errbuf, 0, "-", r->status, r->reason, NULL, r->transient);
        else rec_err(d, curl_stage((int)*crc, &L, https), (int)*crc, errbuf[0] ? errbuf : "network error", *crc == CURLE_COULDNT_CONNECT && L.conn_errno > 0 ? L.conn_errno : 0, "-", r->status, "", &L, 1);
    }
    return 0;
}

/* One request from d->committed on. msg = the reason. TR_RETRY: network trouble or a transient server answer; the state on disk is consistent and the next request may
   follow. TR_SERVER: the answer cannot be trusted (never retried). TR_FATAL: disk or internal problem (never retried). The hash keeps running across requests, so a
   reconnect does not read the file again. */
static int attempt(Dl *d, char *msg, size_t cap) {
    const DlCfg *c = d->c;
    uint64_t committed = d->committed;
    if (lseek(d->fd, (off_t)committed, SEEK_SET) < 0) { fail_at(d, "disk_write", "lseek_part", errno, 0, "cannot seek in the .part file"); setmsg(msg, cap, "cannot seek (%s)", strerror(errno)); return TR_FATAL; }
    Rq r; memset(&r, 0, sizeof r);
    r.d = d; r.start = committed; r.end = c->expect_size - 1; r.identity = 1;
    char errbuf[CURL_ERROR_SIZE]; errbuf[0] = 0; CURLcode crc = CURLE_OK;
    if (perform(d, &r, &crc, errbuf) != 0) { fail_at(d, "internal", "curl_init", 0, 0, "curl init failed"); setmsg(msg, cap, "curl init failed"); return TR_FATAL; }
    if (d->etag[0]) commit(d);      /* leave a consistent state behind, whatever happened */
    lg(d, "PROGRESS %llu %llu", LLU(d->committed), LLU(c->expect_size));

    if (r.io_error) { setmsg(msg, cap, "disk write failed (%s): the partial download is kept", strerror(r.io_errno)); return TR_FATAL; }
    if (d->meta_broken) { rec_err(d, "disk_write", 0, "", d->io_errno, d->io_op ? d->io_op : "meta_write", 0, "the state could not be saved to disk", NULL, 0); setmsg(msg, cap, "the state could not be saved to disk: the partial download is kept"); return TR_FATAL; }
    if (r.refused) { setmsg(msg, cap, "%s", r.reason); return r.transient ? TR_RETRY : TR_SERVER; }
    if (r.cancelled) { setmsg(msg, cap, "stopped on request at %llu bytes; run again to continue", LLU(d->committed)); return TR_CANCEL; }
    if (r.paused) { setmsg(msg, cap, "paused at %llu bytes as planned; run again to continue", LLU(d->committed)); return TR_PAUSED; }
    if (crc != CURLE_OK) { setmsg(msg, cap, "transfer interrupted at %llu bytes: %s", LLU(d->committed), errbuf[0] ? errbuf : "network error"); return TR_RETRY; }
    if (d->committed != c->expect_size) { fail_at(d, "transfer", "-", 0, r.status, "the server closed the connection at %llu of %llu bytes", LLU(d->committed), LLU(c->expect_size)); setmsg(msg, cap, "the server closed the connection at %llu of %llu bytes", LLU(d->committed), LLU(c->expect_size)); return TR_RETRY; }
    return TR_COMPLETE;
}
/* sleeps in slices; returns 1 when a cancel arrives */
static int wait_ms(const Dl *d, long ms) {
    while (ms > 0) {
        if (d->c->cancel && *d->c->cancel) return 1;
        long k = ms < 100 ? ms : 100;
        usleep((useconds_t)k * 1000); ms -= k;
    }
    return d->c->cancel && *d->c->cancel;
}

/* ---- parallel segments (see ipsw_dl.h) ---- */
typedef struct {
    Dl *d;
    Chunk *ck; size_t nck;
    pthread_mutex_t mu; pthread_cond_t cv;
    size_t front;                 /* first segment that is not DONE */
    size_t window;                /* segments started at most this far beyond front */
    unsigned allowed, active, running;   /* connections wanted, workers alive and not dropped, requests in flight */
    unsigned reconnects;
    volatile int stop;            /* something ended the run (first reason wins) */
    int tr; char msg[300];        /* ... and what it was */
    uint64_t rx;                  /* bytes received this run, all workers (atomic) */
} Pool;
typedef struct { Pool *p; unsigned id; } WArg;

static void advance_front(Pool *p) { while (p->front < p->nck && p->ck[p->front].state == CK_DONE) p->front++; }
/* under p->mu */
static void pool_end(Pool *p, int tr, const char *fmt, ...) {
    if (!p->stop) {
        va_list ap; va_start(ap, fmt); vsnprintf(p->msg, sizeof p->msg, fmt, ap); va_end(ap);
        p->tr = tr; p->stop = 1;
    }
    pthread_cond_broadcast(&p->cv);
}
/* sleeps in slices; 1 when the run is to end (cancel or another worker's end) */
static int pool_wait(Pool *p, long ms) {
    while (ms > 0) {
        if (p->stop || (p->d->c->cancel && *p->d->c->cancel)) return 1;
        long k = ms < 50 ? ms : 50;
        usleep((useconds_t)k * 1000); ms -= k;
    }
    return p->stop || (p->d->c->cancel && *p->d->c->cancel);
}

/* One request for the rest of one segment. Returns TR_*; *busy = the server said 408/429/5xx; msg = the reason. */
static int chunk_attempt(Pool *p, Chunk *ck, const char *tag, int *busy, char *msg, size_t cap) {
    Dl *d = p->d;
    Rq r; memset(&r, 0, sizeof r);
    r.d = d; r.start = chunk_get_got(ck); r.end = ck->end; r.ck = ck; r.identity = 1; r.stop = &p->stop; r.rx = &p->rx;
    snprintf(r.tag, sizeof r.tag, "%s", tag);
    char errbuf[CURL_ERROR_SIZE]; errbuf[0] = 0; CURLcode crc = CURLE_OK;
    *busy = 0;
    if (perform(d, &r, &crc, errbuf) != 0) { fail_at(d, "internal", "curl_init", 0, 0, "curl init failed"); setmsg(msg, cap, "curl init failed"); return TR_FATAL; }
    if (r.io_error) { setmsg(msg, cap, "disk write failed (%s): the partial download is kept", strerror(r.io_errno)); return TR_FATAL; }
    if (r.refused) { setmsg(msg, cap, "%s", r.reason); *busy = r.transient && r.status != 0; return r.transient ? TR_RETRY : TR_SERVER; }
    if (r.cancelled) { setmsg(msg, cap, "stopped on request"); return TR_CANCEL; }
    if (crc != CURLE_OK) { setmsg(msg, cap, "transfer interrupted: %s", errbuf[0] ? errbuf : "network error"); return TR_RETRY; }
    if (chunk_get_got(ck) != ck->end + 1) { fail_at(d, "transfer", "-", 0, r.status, "the server closed the connection before the end of the segment"); setmsg(msg, cap, "the server closed the connection before the end of the segment"); return TR_RETRY; }
    return TR_COMPLETE;
}

static void *worker(void *arg) {
    WArg *wa = arg; Pool *p = wa->p; Dl *d = p->d; const DlCfg *c = d->c;
    char m[300], tag[32];
    pthread_mutex_lock(&p->mu);
    for (;;) {
        if (p->stop) break;
        if (p->active > p->allowed) { p->active--; break; }   /* the server limit lowered the number of connections: this worker steps down */
        advance_front(p);
        if (p->front >= p->nck) break;
        size_t pick = (size_t)-1, lim = p->front + p->window;
        for (size_t i = p->front; i < p->nck && i < lim; i++) if (p->ck[i].state == CK_PEND) { pick = i; break; }
        if (pick == (size_t)-1) { pthread_cond_wait(&p->cv, &p->mu); continue; }
        Chunk *ck = &p->ck[pick];
        ck->state = CK_RUN; p->running++;
        uint64_t before = chunk_get_got(ck);
        pthread_mutex_unlock(&p->mu);

        int busy = 0, tr = TR_COMPLETE;
        if (before != ck->end + 1) { snprintf(tag, sizeof tag, "[w%u seg %zu]", wa->id, pick); tr = chunk_attempt(p, ck, tag, &busy, m, sizeof m); }

        pthread_mutex_lock(&p->mu);
        p->running--;
        if (tr == TR_COMPLETE) { ck->state = CK_DONE; ck->fails = 0; advance_front(p); pthread_cond_broadcast(&p->cv); continue; }
        ck->state = CK_PEND;
        pthread_cond_broadcast(&p->cv);
        if (tr != TR_RETRY) { pool_end(p, tr, "%s", m); break; }

        /* a failed request: the bytes it delivered stay, the next request (this worker's or another's) starts after them */
        uint64_t gained = chunk_get_got(ck) - before;
        p->reconnects++; __atomic_add_fetch(&d->retries, 1, __ATOMIC_RELAXED);
        if (gained >= DL_MIN_PROGRESS) ck->fails = 0;
        int lowered = 0;
        if ((busy || gained == 0) && p->allowed > 1) {
            p->allowed--; lowered = 1;
            lg(d, "THROTTLE connections lowered to %u (%s)", p->allowed, m);
        } else ck->fails++;
        if (c->max_retries == 0 && !lowered) { pool_end(p, TR_FATAL, "%s", m); break; }
        if (ck->fails > c->max_retries) { pool_end(p, TR_FATAL, "gave up after %u attempts in a row without progress on one segment; the partial download is kept (%s)", ck->fails, m); break; }
        if (p->reconnects > (c->max_total ? c->max_total : 50)) { pool_end(p, TR_FATAL, "gave up after %u reconnects in this run; the partial download is kept, run again to continue (%s)", p->reconnects - 1, m); break; }
        long base = c->retry_base_ms ? (long)c->retry_base_ms : 2000;
        unsigned f = ck->fails > 0 ? ck->fails - 1 : 0; if (f > 5) f = 5;
        long delay = base << f; if (delay > 60000 && base <= 60000) delay = 60000;
        lg(d, "RECONNECT %u (segment %zu, %llu of %llu bytes): %s; next request in %ld ms", p->reconnects, pick, LLU(chunk_get_got(ck) - ck->start), LLU(ck->end + 1 - ck->start), m, delay);
        pthread_mutex_unlock(&p->mu);
        int ended = pool_wait(p, delay);
        pthread_mutex_lock(&p->mu);
        if (ended && !p->stop) pool_end(p, TR_CANCEL, "stopped on request");
    }
    pthread_cond_broadcast(&p->cv);
    pthread_mutex_unlock(&p->mu);
    hv_curl_pool_close();   /* this worker's idle kept-alive connection (keep-alive off: none) */
#ifdef RUSAGE_THREAD
    { struct rusage ru; if (getrusage(RUSAGE_THREAD, &ru) == 0) {   /* D4: this worker's own CPU, user and system, before it ends */
        unsigned k = wa->id % DL_MAX_PARALLEL;
        ADD(d->wcpu_user_us[k], (uint64_t)ru.ru_utime.tv_sec * 1000000 + (uint64_t)ru.ru_utime.tv_usec);
        ADD(d->wcpu_sys_us[k], (uint64_t)ru.ru_stime.tv_sec * 1000000 + (uint64_t)ru.ru_stime.tv_usec);
    } }
#endif
    return NULL;
}

/* the contiguous prefix on disk, in bytes (under p->mu) */
static uint64_t prefix_end(Pool *p, uint64_t target) {
    advance_front(p);
    return p->front >= p->nck ? target : chunk_get_got(&p->ck[p->front]);
}
/* hashes what has become contiguous; commits when enough (or when force) */
static int drain(Pool *p, uint64_t target, int force) {
    Dl *d = p->d;
    pthread_mutex_lock(&p->mu); uint64_t pre = prefix_end(p, target); pthread_mutex_unlock(&p->mu);
    if (pre > d->committed && pre - d->committed > d->max_lag) d->max_lag = pre - d->committed;   /* D2: contiguous on disk, not yet hashed */
    if (pre > d->committed) {
        if (hash_range(d, d->fd, d->committed, pre, 1) != 0) return -1;
        d->committed = pre;
    }
    if (d->committed > d->durable && (force || d->committed - d->durable >= d->commit_every)) { if (commit(d) != 0) return -1; }
    return 0;
}

static void drain_fail(Dl *d) {
    if (d->meta_broken) rec_err(d, "disk_write", 0, "", d->io_errno, d->io_op ? d->io_op : "meta_write", 0, "the state could not be saved to disk", NULL, 0);
    else rec_err(d, "disk_write", 0, "", errno, "read_back", 0, "the .part file cannot be read back", NULL, 0);
}
#define PAR_UNAVAILABLE (-1)
/* The transfer from d->committed to the end (or to stop_after) in segments. TR_*; PAR_UNAVAILABLE: could not start, use the single stream. */
static int parallel_run(Dl *d, char *msg, size_t cap) {
    const DlCfg *c = d->c;
    uint64_t target = c->stop_after && c->stop_after < c->expect_size ? c->stop_after : c->expect_size;
    uint64_t chunk = c->chunk_bytes ? c->chunk_bytes : DL_CHUNK_DEFAULT; if (chunk < DL_CHUNK_MIN) chunk = DL_CHUNK_MIN;
    uint64_t base = d->committed, rem = target - base;
    size_t nck = (size_t)((rem + chunk - 1) / chunk);
    if (nck < 2 || c->parallel < 2) return PAR_UNAVAILABLE;

    if (!d->etag[0]) {   /* one byte to learn the strong ETag: every segment is then checked against it */
        Rq r; memset(&r, 0, sizeof r);
        r.d = d; r.start = base; r.end = base; r.identity = 1; r.probe = 1;
        char errbuf[CURL_ERROR_SIZE]; errbuf[0] = 0; CURLcode crc = CURLE_OK;
        if (perform(d, &r, &crc, errbuf) != 0) { fail_at(d, "internal", "curl_init", 0, 0, "curl init failed"); setmsg(msg, cap, "curl init failed"); return TR_FATAL; }
        if (r.io_error) { setmsg(msg, cap, "cannot write the metadata (%s)", strerror(r.io_errno)); return TR_FATAL; }
        if (r.refused) { setmsg(msg, cap, "%s", r.reason); return r.transient ? TR_RETRY : TR_SERVER; }
        if (r.cancelled || (d->c->cancel && *d->c->cancel)) { setmsg(msg, cap, "stopped on request at %llu bytes; run again to continue", LLU(d->committed)); return TR_CANCEL; }
        if (crc != CURLE_OK || !d->etag[0]) { if (crc == CURLE_OK) fail_at(d, "range_etag", "-", 0, r.status, "the first request gave no strong ETag"); setmsg(msg, cap, "the first request failed: %s", errbuf[0] ? errbuf : "network error"); return TR_RETRY; }
    }

    Pool *p = calloc(1, sizeof *p); Chunk *cks = calloc(nck, sizeof *cks); WArg *was = calloc(c->parallel, sizeof *was); pthread_t *th = calloc(c->parallel, sizeof *th);
    if (!p || !cks || !was || !th) { free(p); free(cks); free(was); free(th); return PAR_UNAVAILABLE; }
    p->d = d; p->ck = cks; p->nck = nck;
    for (size_t i = 0; i < nck; i++) {
        cks[i].start = base + i * chunk; cks[i].end = (i + 1 == nck ? target : base + (i + 1) * chunk) - 1; cks[i].got = cks[i].start; cks[i].state = CK_PEND;
    }
    unsigned nw = c->parallel < nck ? c->parallel : (unsigned)nck;
    p->allowed = p->active = nw; p->window = 2 * (size_t)c->parallel;
    pthread_mutex_init(&p->mu, NULL); pthread_cond_init(&p->cv, NULL);
    unsigned started = 0;
    for (unsigned i = 0; i < nw; i++) {
        was[i].p = p; was[i].id = i;
        if (pthread_create(&th[i], NULL, worker, &was[i]) != 0) break;
        started++;
    }
    int rc;
    if (started == 0) { rc = PAR_UNAVAILABLE; goto done; }
    if (started < nw) { pthread_mutex_lock(&p->mu); p->allowed = p->active = started; pthread_mutex_unlock(&p->mu); lg(d, "THROTTLE only %u of %u worker threads could be started", started, nw); }
    lg(d, "PARALLEL %u connections, %zu segments of %llu bytes, from %llu to %llu", started, nck, LLU(chunk), LLU(base), LLU(target));

    {
        long long last = now_ns(); d->last_sp_ns = 0;
        for (;;) {
            uint64_t before = d->committed;
            if (drain(p, target, 0) != 0) { drain_fail(d); pthread_mutex_lock(&p->mu); pool_end(p, TR_FATAL, "the .part file cannot be read back or the state cannot be saved"); pthread_mutex_unlock(&p->mu); break; }
            pthread_mutex_lock(&p->mu);
            if (!p->stop && d->c->cancel && *d->c->cancel) pool_end(p, TR_CANCEL, "stopped on request");
            int fin = p->stop || d->committed >= target;
            unsigned run = p->running, al = p->allowed;
            pthread_mutex_unlock(&p->mu);
            if (fin) break;
            long long t = now_ns();
            if (t - last >= 1000000000LL) {
                last = t;
                uint64_t got = __atomic_load_n(&p->rx, __ATOMIC_RELAXED);
                lg(d, "PROGRESS %llu %llu", LLU(base + got), LLU(c->expect_size));
                log_speed(d, t, got, run, al);
            }
            if (d->committed == before) { long long ti = now_ns(); usleep(10000); d->idle_ns += (uint64_t)(now_ns() - ti); }
        }
    }
    for (unsigned i = 0; i < started; i++) pthread_join(th[i], NULL);   /* an unfinished workers' requests end at the next callback (stop flag) */
    {
        int ok = drain(p, target, 1) == 0;    /* what is contiguous now is kept, hashed and committed, whatever ended the run */
        if (!ok) { drain_fail(d); pthread_mutex_lock(&p->mu); pool_end(p, TR_FATAL, "the .part file cannot be read back or the state cannot be saved"); pthread_mutex_unlock(&p->mu); }
    }
    lg(d, "PROGRESS %llu %llu", LLU(d->committed), LLU(c->expect_size));
    if (d->meta_broken && !p->stop) { drain_fail(d); pthread_mutex_lock(&p->mu); pool_end(p, TR_FATAL, "the state could not be saved to disk: the partial download is kept"); pthread_mutex_unlock(&p->mu); }
    if (p->stop) { setmsg(msg, cap, "%s", p->msg); rc = p->tr; if (rc == TR_CANCEL) setmsg(msg, cap, "stopped on request at %llu bytes; run again to continue", LLU(d->committed)); }
    else if (d->committed >= target) {
        if (target < c->expect_size) { setmsg(msg, cap, "paused at %llu bytes as planned; run again to continue", LLU(d->committed)); rc = TR_PAUSED; }
        else rc = TR_COMPLETE;
    } else { setmsg(msg, cap, "the download ended at %llu of %llu bytes", LLU(d->committed), LLU(target)); rc = TR_RETRY; }
done:
    if (p) { pthread_mutex_destroy(&p->mu); pthread_cond_destroy(&p->cv); }
    free(p); free(cks); free(was); free(th);
    return rc;
}

static const char *rc_name(int rc) {
    switch (rc) { case DL_DONE: return "done"; case DL_REFUSED: return "refused"; case DL_STATE: return "state"; case DL_SERVER: return "server"; case DL_INTERRUPTED: return "interrupted";
                  case DL_HASH_MISMATCH: return "hash_mismatch"; case DL_PAUSED: return "paused"; case DL_CANCELLED: return "cancelled"; default: return "other"; }
}
static void emit_start(Dl *d) {
    const DlCfg *c = d->c;
    char url[300], bid[80], ctx[420]; struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
    qs(url, sizeof url, c->url ? c->url : ""); own_build_id(bid, sizeof bid); qs(ctx, sizeof ctx, getenv("HENGE_IPSW_CTX") ? getenv("HENGE_IPSW_CTX") : "");
#if defined(__aarch64__)
    const char *abi = "arm64-v8a";
#elif defined(__x86_64__)
    const char *abi = "x86_64";
#elif defined(__arm__)
    const char *abi = "armeabi-v7a";
#else
    const char *abi = "other";
#endif
    char mode[40]; if (d->mode_name) snprintf(mode, sizeof mode, "%s", d->mode_name); else if (c->stop_after) snprintf(mode, sizeof mode, "stop_after:%llu", LLU(c->stop_after)); else snprintf(mode, sizeof mode, "full");
    ev(d, "start", "v=1 ts_ms=%lld pid=%d build_id=%s abi=%s tls=mbedtls-%s url=%s size=%llu mode=%s parallel=%u connect_timeout_s=%ld max_retries=%u max_total=%u recv_buffer=%d keepalive=%d ctx=\"%s\"",
       (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000, (int)getpid(), bid, abi, MBEDTLS_VERSION_STRING, url, LLU(c->expect_size), mode, c->parallel ? c->parallel : 1,
       c->connect_timeout_s, c->max_retries, c->max_total, hv_curl_recv_buffer(), hv_curl_keepalive(), ctx);
}
/* the last line of a run (written whatever the outcome; if the process dies before it, the app notes that it is missing) */
static void emit_end(Dl *d, int rc, const char *msg) {
    if (rc != DL_DONE && rc != DL_PAUSED && rc != DL_CANCELLED && !d->err.set) {
        const char *st = rc == DL_STATE ? "state" : rc == DL_REFUSED ? "refused" : rc == DL_SERVER ? "http" : rc == DL_HASH_MISMATCH ? "sha256" : "transfer";
        fail_at(d, st, "-", 0, 0, "%s", msg ? msg : "");
    }
    if (rc == DL_CANCELLED) fail_at(d, "cancel", "-", 0, 0, "%s", msg ? msg : "stopped on request");
    char fr[300]; qs(fr, sizeof fr, msg ? msg : "");
    struct stat st; long long pb = d->part[0] && stat(d->part, &st) == 0 ? (long long)st.st_size : -1;
    int meta = d->meta[0] && access(d->meta, F_OK) == 0;
    const char *resume = rc == DL_DONE ? "n/a" : (rc == DL_INTERRUPTED || rc == DL_CANCELLED || rc == DL_PAUSED || rc == DL_REFUSED) ? (pb > 0 && meta ? "yes" : "from_start")
                       : rc == DL_SERVER ? "no_server_answer_untrusted" : rc == DL_HASH_MISMATCH ? "no_hash_mismatch" : "no_state_mismatch";
    const char *stage = rc == DL_DONE || rc == DL_PAUSED ? "-" : rc == DL_CANCELLED ? "cancel" : d->err.set ? d->err.stage : "unknown";
    ev(d, "end", "exit=%d code=%s elapsed_ms=%lld downloaded_bytes=%llu committed_bytes=%llu expected_bytes=%llu retries=%u attempts=%u stage=%s final_reason=\"%s\" partial_preserved=%s part_bytes=%lld meta=%s sha256=%s resume=%s",
       rc, rc_name(rc), (now_ns() - d->t_start) / 1000000LL, LLU(__atomic_load_n(&d->wire, __ATOMIC_RELAXED)), LLU(d->committed), LLU(d->c->expect_size),
       __atomic_load_n(&d->retries, __ATOMIC_RELAXED), __atomic_load_n(&d->attempts, __ATOMIC_RELAXED), stage, fr, pb > 0 ? "yes" : "no", pb, meta ? "present" : "absent", d->sha_state ? d->sha_state : "not_run", resume);
}

int ipsw_dl_run(const DlCfg *c, char *msg, size_t cap) {
    Dl dl, *d = &dl; int rc;
    long long t_start = now_ns();
    if (msg && cap) msg[0] = 0;
    rc = init_paths(d, c, msg, cap);
    d->t_start = t_start; d->sha_state = "not_run"; pthread_mutex_init(&d->errmu, NULL);
    if (c->keepalive) hv_curl_set_keepalive(c->keepalive > 0);   /* same: 1 = connection reuse on, -1 = off, 0 = process default */
    if (c->recv_buffer) hv_curl_set_recv_buffer(c->recv_buffer > 0);   /* an explicit choice for this run; 0 leaves the process default */
    emit_start(d);
    if (rc) { fail_at(d, "args", "-", 0, 0, "%s", msg ? msg : ""); emit_end(d, rc, msg); return rc; }
    if ((rc = lock_dir(d, msg, cap))) { fail_at(d, "lock", "flock", errno, 0, "%s", msg ? msg : ""); emit_end(d, rc, msg); return rc; }
    mbedtls_sha256_init(&d->sha);
    char why[256];
    struct stat st;

    /* 1. the final file already exists: verify it, no network */
    if (stat(d->fin, &st) == 0) {
        if ((uint64_t)st.st_size != c->expect_size) { fail_at(d, "state", "stat_final", 0, 0, "a file with the final name exists with another size"); setmsg(msg, cap, "a file with the final name exists but has %llu bytes, not %llu: not touching it", LLU(st.st_size), LLU(c->expect_size)); rc = DL_STATE; goto out; }
        int fd = open(d->fin, O_RDONLY);
        mbedtls_sha256_starts(&d->sha, 0);
        if (fd < 0 || hash_prefix(d, fd, c->expect_size) != 0) { fail_at(d, "state", "read_final", errno, 0, "cannot read the existing final file"); if (fd >= 0) close(fd); setmsg(msg, cap, "cannot read the existing final file"); rc = DL_STATE; goto out; }
        close(fd);
        unsigned char dg[32]; char hex[65]; mbedtls_sha256_finish(&d->sha, dg); to_hex(dg, hex);
        lg(d, "SHA256 computed %s", hex); lg(d, "SHA256 expected %s", c->expect_sha256);
        d->sha_state = strcasecmp(hex, c->expect_sha256) ? "mismatch" : "match";
        if (strcasecmp(hex, c->expect_sha256)) { fail_at(d, "sha256", "-", 0, 0, "the final file exists but its SHA-256 differs: computed %s expected %s", hex, c->expect_sha256); setmsg(msg, cap, "the final file exists but its SHA-256 differs from the expected value"); rc = DL_HASH_MISMATCH; goto out; }
        setmsg(msg, cap, "already complete: SHA-256 verified"); rc = DL_DONE; goto out;
    }

    /* 2. the state on disk */
    uint64_t committed = 0; int have_meta = 0;
    char etag[160] = "";
    int mr = meta_read(d, &committed, etag, sizeof etag, why, sizeof why);
    if (mr < 0) { fail_at(d, "state", "meta_read", 0, 0, "%s", why); setmsg(msg, cap, "%s: not resuming automatically (delete the partial download to start over)", why); rc = DL_STATE; goto out; }
    have_meta = (mr == 0);
    /* free space, before anything is created or sent (the committed bytes are already on disk) */
    {
        uint64_t target = c->stop_after && c->stop_after < c->expect_size ? c->stop_after : c->expect_size;
        uint64_t cm = have_meta ? committed : 0;
        uint64_t need = (target > cm ? target - cm : 0) + (target > cm ? d->reserve : 0);
        struct statvfs sv;
        if (statvfs(c->dir, &sv) != 0) { fail_at(d, "storage", "statvfs", errno, 0, "cannot read the free space"); setmsg(msg, cap, "cannot read the free space (%s)", strerror(errno)); rc = DL_REFUSED; goto out; }
        uint64_t avail = (uint64_t)sv.f_bavail * (uint64_t)sv.f_frsize;
        if (c->avail_cap && c->avail_cap < avail) avail = c->avail_cap;
        { struct stat ps0; long long pb = stat(d->part, &ps0) == 0 ? (long long)ps0.st_size : -1;
          ev(d, "storage", "required=%llu remaining=%llu reserve=%llu available=%llu avail_cap=%llu part_bytes=%lld committed=%llu", LLU(need), LLU(target > cm ? target - cm : 0), LLU(target > cm ? d->reserve : 0), LLU(avail), LLU(c->avail_cap), pb, LLU(cm)); }
        if (need > avail) { fail_at(d, "storage", "-", ENOSPC, 0, "not enough free space: %llu bytes needed, %llu available", LLU(need), LLU(avail)); setmsg(msg, cap, "not enough free space: %llu MiB needed (remaining bytes plus a reserve), %llu MiB free", LLU(need >> 20), LLU(avail >> 20)); rc = DL_REFUSED; goto out; }
    }

    int pfd = open(d->part, O_RDWR);
    int part_exists = pfd >= 0;
    if (!part_exists && errno != ENOENT) { fail_at(d, "state", "open_part", errno, 0, "cannot open the .part file"); setmsg(msg, cap, "cannot open the .part file (%s)", strerror(errno)); rc = DL_STATE; goto out; }
    uint64_t psize = 0;
    if (part_exists) { struct stat ps; if (fstat(pfd, &ps) != 0) { fail_at(d, "state", "fstat_part", errno, 0, "cannot stat the .part file"); close(pfd); setmsg(msg, cap, "cannot stat the .part file"); rc = DL_STATE; goto out; } psize = (uint64_t)ps.st_size; }
    if (part_exists && !have_meta && psize > 0) { fail_at(d, "state", "-", 0, 0, "a .part file without metadata"); close(pfd); setmsg(msg, cap, "a .part file without metadata: not resuming automatically (delete the partial download to start over)"); rc = DL_STATE; goto out; }
    if (!part_exists && have_meta && committed > 0) { fail_at(d, "state", "-", 0, 0, "metadata without its .part file"); setmsg(msg, cap, "metadata without its .part file: not resuming automatically (delete the partial download to start over)"); rc = DL_STATE; goto out; }
    if (part_exists && have_meta && psize < committed) { fail_at(d, "state", "-", 0, 0, "the .part file is shorter than the committed bytes"); close(pfd); setmsg(msg, cap, "the .part file (%llu bytes) is shorter than the %llu bytes the metadata committed: not resuming automatically", LLU(psize), LLU(committed)); rc = DL_STATE; goto out; }
    if (!part_exists) { pfd = open(d->part, O_RDWR | O_CREAT, 0600); if (pfd < 0) { fail_at(d, "disk_write", "create_part", errno, 0, "cannot create the .part file"); setmsg(msg, cap, "cannot create the .part file (%s)", strerror(errno)); rc = DL_STATE; goto out; } }
    d->fd = pfd;
    if (!have_meta) committed = 0;
    if (psize > committed) { lg(d, "cutting %llu uncommitted bytes off the .part file", LLU(psize - committed)); if (ftruncate(d->fd, (off_t)committed) != 0) { fail_at(d, "disk_write", "truncate_part", errno, 0, "cannot cut the uncommitted bytes off the .part file"); setmsg(msg, cap, "cannot truncate (%s)", strerror(errno)); rc = DL_STATE; goto out; } }
    d->committed = committed; d->durable = committed;
    if (have_meta) snprintf(d->etag, sizeof d->etag, "%s", etag);
    lg(d, "STATE committed=%llu size=%llu", LLU(committed), LLU(c->expect_size));

    /* 4. already at the pause point: nothing to send */
    if (c->stop_after && committed >= c->stop_after && committed < c->expect_size) {
        setmsg(msg, cap, "already at the pause point (%llu bytes committed)", LLU(committed)); rc = DL_PAUSED; goto out;
    }

    /* 5. read the committed prefix again so the final SHA-256 covers everything */
    mbedtls_sha256_starts(&d->sha, 0);
    if (committed) { lg(d, "re-reading %llu committed bytes", LLU(committed)); if (hash_prefix(d, d->fd, committed) != 0) { fail_at(d, "state", "read_back", errno, 0, "the .part file cannot be read back"); setmsg(msg, cap, "the .part file cannot be read back: not resuming automatically"); rc = DL_STATE; goto out; } }
    d->pre_hash_ns = d->hash_ns + d->pread_ns; d->pre_hash_bytes = d->hash_bytes;   /* D2: what the re-read above cost; the transfer's own numbers start from zero */
    d->hash_ns = d->hash_bytes = d->pread_ns = d->pread_bytes = 0;
    if (committed == c->expect_size) { rc = finalize(d, msg, cap); goto out; }

    /* 6. the transfer, with bounded reconnects */
    {
        int fails = 0, total = 0;
        const int max_total = c->max_total ? (int)c->max_total : 50;
        uint64_t reset_at = d->committed;   /* committed bytes when the failure count was last reset */
        int use_par = c->parallel > 1;
        for (;;) {
            int tr;
            if (use_par) { tr = parallel_run(d, msg, cap); if (tr == PAR_UNAVAILABLE) { use_par = 0; continue; } }
            else tr = attempt(d, msg, cap);
            if (tr == TR_COMPLETE) { rc = finalize(d, msg, cap); break; }
            if (tr == TR_PAUSED) { rc = DL_PAUSED; break; }
            if (tr == TR_CANCEL) { rc = DL_CANCELLED; break; }
            if (tr == TR_SERVER) { rc = DL_SERVER; break; }
            if (tr == TR_FATAL) { rc = DL_INTERRUPTED; break; }
            /* only DL_MIN_PROGRESS bytes since the last reset (summed over attempts) reset the count; less counts as one more failure in a row */
            if (d->committed - reset_at >= DL_MIN_PROGRESS) { fails = 0; reset_at = d->committed; } else fails++;
            if (c->max_retries == 0) { rc = DL_INTERRUPTED; break; }
            if (total >= max_total) {
                char why3[300]; snprintf(why3, sizeof why3, "%s", msg);
                setmsg(msg, cap, "gave up after %d reconnects in this run; the partial download is kept, run again to continue (%s)", total, why3);
                rc = DL_INTERRUPTED; break;
            }
            if (fails > (int)c->max_retries) {
                char why2[300]; snprintf(why2, sizeof why2, "%s", msg);
                setmsg(msg, cap, "gave up after %d attempts in a row without progress; the partial download is kept (%s)", fails, why2);
                rc = DL_INTERRUPTED; break;
            }
            long base = c->retry_base_ms ? (long)c->retry_base_ms : 2000, delay = base << (fails > 0 ? (fails - 1 > 5 ? 5 : fails - 1) : 0);
            if (delay > 60000 && base <= 60000) delay = 60000;
            __atomic_add_fetch(&d->retries, 1, __ATOMIC_RELAXED);
            lg(d, "RECONNECT %d (%d in a row without progress, %llu of %llu bytes): %s; next request in %ld ms", ++total, fails, LLU(d->committed), LLU(c->expect_size), msg, delay);
            if (wait_ms(d, delay)) { setmsg(msg, cap, "stopped on request at %llu bytes; run again to continue", LLU(d->committed)); rc = DL_CANCELLED; break; }
        }
    }
out:
    {   /* cost of this run: wall time and the CPU this process used (for choosing the number of connections) */
        struct rusage ru; memset(&ru, 0, sizeof ru); getrusage(RUSAGE_SELF, &ru);
        long long ut = (long long)ru.ru_utime.tv_sec * 1000 + ru.ru_utime.tv_usec / 1000, st2 = (long long)ru.ru_stime.tv_sec * 1000 + ru.ru_stime.tv_usec / 1000;
        /* D4 (INSTR-002): appended after the old fields. coord_* = the calling thread (in the parallel path the coordinator: hash, commit, wait loop; in the single stream also the transfer and TLS),
           workers_* = the sum of the worker threads' own CPU (TLS decrypt, copy, pwrite), w_cpu_ms = one entry per worker id (user+sys). *_per_gib use the body bytes received in THIS run
           (wire); "?" under 64 MiB. The whole-process user/sys also hold anything else this process did (the re-read of a resumed prefix, the final file check). */
        long long cu = 0, cs = 0;
#ifdef RUSAGE_THREAD
        { struct rusage tr; if (getrusage(RUSAGE_THREAD, &tr) == 0) { cu = (long long)tr.ru_utime.tv_sec * 1000 + tr.ru_utime.tv_usec / 1000; cs = (long long)tr.ru_stime.tv_sec * 1000 + tr.ru_stime.tv_usec / 1000; } }
#endif
        unsigned long long wu = 0, ws = 0; char wl[200] = ""; size_t wo = 0; unsigned nw = c->parallel > 1 ? c->parallel : 0;
        for (unsigned i = 0; i < DL_MAX_PARALLEL; i++) {
            unsigned long long u = __atomic_load_n(&d->wcpu_user_us[i], __ATOMIC_RELAXED), v = __atomic_load_n(&d->wcpu_sys_us[i], __ATOMIC_RELAXED);
            wu += u; ws += v;
            if ((i < nw || u || v) && wo + 24 < sizeof wl) wo += (size_t)snprintf(wl + wo, sizeof wl - wo, "%s%llu", wo ? "," : "", (u + v) / 1000);
        }
        uint64_t wire = __atomic_load_n(&d->wire, __ATOMIC_RELAXED);
        char pg[96] = "gib=? user_ms_per_gib=? sys_ms_per_gib=? cpu_ms_per_gib=?";
        if (wire >= (64ULL << 20)) { double g = (double)wire / (double)(1ULL << 30); snprintf(pg, sizeof pg, "gib=%.3f user_ms_per_gib=%.0f sys_ms_per_gib=%.0f cpu_ms_per_gib=%.0f", g, (double)ut / g, (double)st2 / g, (double)(ut + st2) / g); }
        lg(d, "TIME wall=%lld user=%lld sys=%lld (ms) parallel=%u coord_user=%lld coord_sys=%lld workers_user=%llu workers_sys=%llu w_cpu_ms=%s %s", (now_ns() - t_start) / 1000000LL,
           ut, st2, c->parallel ? c->parallel : 1, cu, cs, wu / 1000, ws / 1000, wl[0] ? wl : "-", pg);
        hv_curl_pool_close();   /* the main thread's (single stream) idle connection */
        /* D1: one line for the whole run. Counts are exact; the *_ms are summed over requests (thread time, so with N connections they can exceed the wall time). */
        unsigned long long tw = (unsigned long long)__atomic_load_n(&d->pwrite_ns, __ATOMIC_RELAXED);
        ev(d, "agg", "requests=%llu ok=%llu failed=%llu stopped=%llu conns=%llu redirect_hops=%llu dns_ms=%llu tcp_ms=%llu tls_ms=%llu ttfb_ms=%llu redirect_ms=%llu body_ms=%llu req_ms=%llu body_bytes=%llu"
           " recv_calls=%llu poll_calls=%llu bio_calls=%llu recv_buffer_reqs=%llu reused_reqs=%llu reuse_fail=%llu tls=%s cipher=%s hash_ns=%llu hash_bytes=%llu pread_ns=%llu pread_bytes=%llu pre_hash_ns=%llu pre_hash_bytes=%llu commits=%llu fsync_part_ns=%llu"
           " meta_ns=%llu idle_ms=%llu max_lag=%llu pwrite_ns=%llu pwrite_n=%llu pwrite_bytes=%llu max_cb=%llu",
           LLU(d->agg.req), LLU(d->agg.ok), LLU(d->agg.failed), LLU(d->agg.stopped), LLU(d->agg.conns), LLU(d->agg.redirect_hops), LLU(d->agg.dns_ms), LLU(d->agg.tcp_ms), LLU(d->agg.tls_ms), LLU(d->agg.ttfb_ms),
           LLU(d->agg.redirect_ms), LLU(d->agg.body_ms), LLU(d->agg.req_ms), LLU(d->agg.body_bytes), LLU(d->agg.recv_calls), LLU(d->agg.poll_calls), LLU(d->agg.bio_calls), LLU(d->agg.rbuf_reqs), LLU(d->agg.reused_reqs), LLU(d->agg.reuse_fail),
           d->agg.tls_version[0] ? d->agg.tls_version : "-", d->agg.tls_cipher[0] ? d->agg.tls_cipher : "-",
           LLU(d->hash_ns), LLU(d->hash_bytes), LLU(d->pread_ns), LLU(d->pread_bytes), LLU(d->pre_hash_ns), LLU(d->pre_hash_bytes), LLU(d->commits), LLU(d->fsync_part_ns), LLU(d->meta_ns), LLU(d->idle_ns / 1000000), LLU(d->max_lag),
           tw, LLU(__atomic_load_n(&d->pwrite_n, __ATOMIC_RELAXED)), LLU(__atomic_load_n(&d->pwrite_bytes, __ATOMIC_RELAXED)), LLU(__atomic_load_n(&d->max_cb_bytes, __ATOMIC_RELAXED)));
    }
    emit_end(d, rc, msg);
    mbedtls_sha256_free(&d->sha);
    cleanup(d);
    return rc;
}

int ipsw_dl_status(const DlCfg *c, FILE *out) {
    Dl dl, *d = &dl; char msg[200];
    int rc = init_paths(d, c, msg, sizeof msg);
    if (rc) { fprintf(out, "dl: STATUS error: %s\n", msg); return rc; }
    struct stat st; long long fin = stat(d->fin, &st) == 0 ? (long long)st.st_size : -1;
    long long part = stat(d->part, &st) == 0 ? (long long)st.st_size : -1;
    uint64_t com = 0; char et[160], why[200];
    int mr = meta_read(d, &com, et, sizeof et, why, sizeof why);
    /* lock=held: a live downloader holds the flock (the kernel drops it when that process dies). Read-only probe: the lock file is not created, and a shared
       lock attempt fails only while an exclusive one is held. meta_age = seconds since the metadata was last written (it moves every commit_every bytes). */
    const char *lk = "free"; int lf = open(d->lockp, O_RDONLY);
    if (lf >= 0) { if (flock(lf, LOCK_SH | LOCK_NB) != 0 && errno == EWOULDBLOCK) lk = "held"; close(lf); }
    long long age = -1; if (stat(d->meta, &st) == 0) { time_t now = time(NULL); age = now >= st.st_mtime ? (long long)(now - st.st_mtime) : 0; }
    fprintf(out, "dl: STATUS total=%llu final=%lld part=%lld committed=%lld lock=%s meta_age=%lld meta=%s%s%s\n", LLU(c->expect_size), fin, part, mr == 0 ? (long long)com : -1LL,
            lk, age, mr == 0 ? "ok" : mr == 1 ? "none" : "damaged", mr < 0 ? ": " : "", mr < 0 ? why : "");
    return 0;
}

int ipsw_dl_delete_partial(const DlCfg *c, char *msg, size_t cap) {
    Dl dl, *d = &dl; int rc;
    if ((rc = init_paths(d, c, msg, cap))) return rc;
    if ((rc = lock_dir(d, msg, cap))) return rc;
    int a = unlink(d->part), b = unlink(d->meta); unlink(d->metatmp);
    fsync_dir(c->dir);
    cleanup(d);
    setmsg(msg, cap, "partial download removed (part %s, metadata %s); a finished file is never removed here", a == 0 ? "deleted" : "absent", b == 0 ? "deleted" : "absent");
    return 0;
}

/* ---- DL-002: install an IPSW that already exists on this device ----
   The copy goes to NAME.import in the same folder (never to NAME.part, so a resumable download is untouched), the SHA-256 is computed from the very bytes that are written, the size
   is checked before and after, and only a file with the expected size AND SHA-256 is renamed to its final name (atomic: an existing NAME is either still the old file or already the new
   one; the new one is by then verified, so a good file is only ever replaced by an equally good one). Everything else - open failure, wrong size, short or long source, read or write
   error (no space), SHA-256 mismatch, cancel - removes NAME.import and changes nothing else: not the final file, not NAME.part, not NAME.meta. Takes the same lock as the downloader. */
#ifdef HV_DL_ALLOW_HTTP_TEST
/* tests only: HV_DL_TEST_IMPORT_PAUSE_AT=after_read|before_rename with HV_DL_TEST_IMPORT_PAUSE_MS holds the import for that long at one of the two points where a cancel is hardest to place, and says so, so a test can send SIGTERM exactly there */
static void import_pause(Dl *d, const char *where) {
    const char *e = getenv("HV_DL_TEST_IMPORT_PAUSE_MS"), *at = getenv("HV_DL_TEST_IMPORT_PAUSE_AT"); long ms = e ? atol(e) : 0;
    if (ms <= 0 || !at || strcmp(at, where)) return;
    lg(d, "IMPORT-PAUSE %s", where);
    while (ms > 0 && !(d->c->cancel && *d->c->cancel)) { usleep(10000); ms -= 10; }
}
#endif
int ipsw_dl_import(const DlCfg *c, const char *src_path, int src_fd, char *msg, size_t cap) {
    Dl dl, *d = &dl; int rc = DL_INTERRUPTED;
    long long t_start = now_ns();
    if (msg && cap) msg[0] = 0;
    rc = init_paths(d, c, msg, cap);
    d->t_start = t_start; d->sha_state = "not_run"; d->mode_name = "import"; pthread_mutex_init(&d->errmu, NULL);
    emit_start(d);
    if (rc) { fail_at(d, "args", "-", 0, 0, "%s", msg ? msg : ""); emit_end(d, rc, msg); return rc; }
    if (src_fd < 0 && (!src_path || !src_path[0])) { setmsg(msg, cap, "no source file given"); fail_at(d, "args", "-", 0, 0, "no source file given"); rc = DL_REFUSED; emit_end(d, rc, msg); return rc; }
    if ((rc = lock_dir(d, msg, cap))) { fail_at(d, "lock", "flock", errno, 0, "%s", msg ? msg : ""); emit_end(d, rc, msg); return rc; }
    mbedtls_sha256_init(&d->sha);
    char tmp[PATHCAP]; int sfd = -1, own_src = 0, tfd = -1, tmp_made = 0; unsigned char *buf = NULL; uint64_t done = 0; const char *skind = src_fd >= 0 ? "fd" : "path";
    int final_existed = 0;
    struct stat st, sst, fst;
    if (snprintf(tmp, sizeof tmp, "%s/%s.import", c->dir, c->name) >= (int)sizeof tmp) { setmsg(msg, cap, "path too long"); rc = DL_REFUSED; goto out; }

    /* the source: opened here (a path may be a /proc/<pid>/fd/<n> link the app made for a document it was handed) or an open descriptor of the caller's, which stays the caller's */
    if (src_fd >= 0) sfd = src_fd;
    else { sfd = open(src_path, O_RDONLY | O_CLOEXEC); own_src = 1; }
    if (sfd < 0) { fail_at(d, "import_open", "open_source", errno, 0, "cannot open the source file"); setmsg(msg, cap, "cannot open the source file (%s)", strerror(errno)); rc = DL_REFUSED; goto out; }
    if (fstat(sfd, &sst) != 0) { fail_at(d, "import_open", "fstat_source", errno, 0, "cannot stat the source file"); setmsg(msg, cap, "cannot stat the source file (%s)", strerror(errno)); rc = DL_REFUSED; goto out; }
    if (!S_ISREG(sst.st_mode)) { fail_at(d, "import_open", "-", 0, 0, "the source is not a regular file"); setmsg(msg, cap, "the source is not a regular file"); rc = DL_REFUSED; goto out; }
    if ((uint64_t)sst.st_size != c->expect_size) {
        fail_at(d, "import_size", "-", 0, 0, "the source has %llu bytes, expected %llu", LLU(sst.st_size), LLU(c->expect_size));
        setmsg(msg, cap, "the source file has %llu bytes, not the expected %llu: not the right file, nothing was copied", LLU(sst.st_size), LLU(c->expect_size)); rc = DL_REFUSED; goto out;
    }
    final_existed = stat(d->fin, &fst) == 0;
    if (final_existed && fst.st_dev == sst.st_dev && fst.st_ino == sst.st_ino) { fail_at(d, "import_open", "-", 0, 0, "the source is the installed file itself"); setmsg(msg, cap, "the source is the installed file itself: nothing to do"); rc = DL_REFUSED; goto out; }
    if (stat(d->part, &st) == 0 && st.st_dev == sst.st_dev && st.st_ino == sst.st_ino) { fail_at(d, "import_open", "-", 0, 0, "the source is the partial download"); setmsg(msg, cap, "the source is the partial download file: not importing it"); rc = DL_REFUSED; goto out; }
    if (final_existed && !S_ISREG(fst.st_mode)) { fail_at(d, "state", "stat_final", 0, 0, "the final name is not a regular file"); setmsg(msg, cap, "something that is not a file is in the place of the IPSW: not touching it"); rc = DL_STATE; goto out; }
    {   /* room for a whole second copy (the old file stays until the new one is verified); the caller may only lower the figure */
        struct statvfs sv;
        if (statvfs(c->dir, &sv) != 0) { fail_at(d, "storage", "statvfs", errno, 0, "cannot read the free space"); setmsg(msg, cap, "cannot read the free space (%s)", strerror(errno)); rc = DL_REFUSED; goto out; }
        uint64_t avail = (uint64_t)sv.f_bavail * (uint64_t)sv.f_frsize, need = c->expect_size + d->reserve;
        if (c->avail_cap && c->avail_cap < avail) avail = c->avail_cap;
        ev(d, "storage", "required=%llu remaining=%llu reserve=%llu available=%llu avail_cap=%llu part_bytes=-1 committed=0", LLU(need), LLU(c->expect_size), LLU(d->reserve), LLU(avail), LLU(c->avail_cap));
        if (need > avail) {
            fail_at(d, "storage", "-", ENOSPC, 0, "not enough free space: %llu bytes needed, %llu available", LLU(need), LLU(avail));
            setmsg(msg, cap, "not enough free space for a copy: %llu MiB needed (the whole file plus a reserve), %llu MiB free; nothing was changed", LLU(need >> 20), LLU(avail >> 20)); rc = DL_REFUSED; goto out;
        }
    }
    {   /* NAME.import is ours, but it is only a name: whatever sits there (a leftover of a crash, a symbolic link, a hard link of something that matters) is never written through or truncated.
           If it is, or points at, the source, the installed file or the partial download, the import is refused and nothing is touched; otherwise the NAME is removed (unlink never changes
           what a link points at or the other names of a hard-linked file) and a fresh file is created with O_EXCL | O_NOFOLLOW. */
        struct stat ls, ts; int has_l = lstat(tmp, &ls) == 0, has_t = stat(tmp, &ts) == 0;
        struct stat ps; int has_p = stat(d->part, &ps) == 0;
        for (int k = 0; k < 2; k++) {
            const struct stat *x = k == 0 ? (has_l ? &ls : NULL) : (has_t ? &ts : NULL);
            if (!x) continue;
            if ((x->st_dev == sst.st_dev && x->st_ino == sst.st_ino) || (final_existed && x->st_dev == fst.st_dev && x->st_ino == fst.st_ino) || (has_p && x->st_dev == ps.st_dev && x->st_ino == ps.st_ino)) {
                fail_at(d, "import_open", "-", 0, 0, "the temporary name is the source, the installed file or the partial download");
                setmsg(msg, cap, "the temporary file name %s.import is (a link to) the source, the installed file or the partial download: refusing, nothing was touched", c->name); rc = DL_REFUSED; goto out;
            }
        }
        if (has_l && unlink(tmp) != 0) { fail_at(d, "disk_write", "unlink_import", errno, 0, "cannot remove the old temporary name"); setmsg(msg, cap, "cannot remove the old temporary file (%s)", strerror(errno)); rc = DL_INTERRUPTED; goto out; }
    }
    tfd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (tfd < 0) { fail_at(d, "disk_write", "create_import", errno, 0, "cannot create the temporary copy"); setmsg(msg, cap, "cannot create the temporary copy (%s)", strerror(errno)); rc = DL_INTERRUPTED; goto out; }
    tmp_made = 1;
    buf = malloc(1u << 20);
    if (!buf) { setmsg(msg, cap, "out of memory"); rc = DL_INTERRUPTED; goto out; }
    mbedtls_sha256_starts(&d->sha, 0);
    lg(d, "IMPORT %s %llu bytes from the %s source, copying to %s.import while hashing", c->name, LLU(c->expect_size), skind, c->name);
    {
        long long last = now_ns();
#ifdef HV_DL_ALLOW_HTTP_TEST
        const char *slow = getenv("HV_DL_TEST_IMPORT_SLEEP_US"); long slow_us = slow ? atol(slow) : 0;   /* tests only (not in the shipped build): lets a cancel arrive mid-copy */
#endif
        while (done < c->expect_size) {
            if (c->cancel && *c->cancel) { fail_at(d, "cancel", "-", 0, 0, "stopped on request"); setmsg(msg, cap, "stopped on request at %llu of %llu bytes; the temporary copy was removed, nothing else was changed", LLU(done), LLU(c->expect_size)); rc = DL_CANCELLED; goto out; }
            size_t want = c->expect_size - done > (1u << 20) ? (1u << 20) : (size_t)(c->expect_size - done);
            ssize_t r = read(sfd, buf, want);
            if (r < 0) { if (errno == EINTR) continue; fail_at(d, "import_read", "read_source", errno, 0, "reading the source failed at %llu", LLU(done)); setmsg(msg, cap, "reading the source file failed at %llu bytes (%s); nothing was installed", LLU(done), strerror(errno)); rc = DL_INTERRUPTED; goto out; }
            if (r == 0) { fail_at(d, "import_size", "-", 0, 0, "the source ended at %llu of %llu bytes", LLU(done), LLU(c->expect_size)); setmsg(msg, cap, "the source file ended at %llu of %llu bytes (it changed while it was copied?); nothing was installed", LLU(done), LLU(c->expect_size)); rc = DL_REFUSED; goto out; }
            mbedtls_sha256_update(&d->sha, buf, (size_t)r);
            size_t off = 0;
            while (off < (size_t)r) {
                ssize_t w = write(tfd, buf + off, (size_t)r - off);
                if (w < 0) { if (errno == EINTR) continue; fail_at(d, "disk_write", "write_import", errno, 0, "writing the temporary copy failed at %llu", LLU(done)); setmsg(msg, cap, "writing the copy failed at %llu bytes (%s); nothing was installed", LLU(done), strerror(errno)); rc = DL_INTERRUPTED; goto out; }
                off += (size_t)w;
            }
            done += (uint64_t)r;
#ifdef HV_DL_ALLOW_HTTP_TEST
            if (slow_us > 0) usleep((useconds_t)slow_us);
#endif
            long long t = now_ns();
            if (t - last >= 1000000000LL) { last = t; lg(d, "PROGRESS %llu %llu", LLU(done), LLU(c->expect_size)); }
        }
        lg(d, "PROGRESS %llu %llu", LLU(done), LLU(c->expect_size));
    }
    { ssize_t x; do x = read(sfd, buf, 1); while (x < 0 && errno == EINTR);   /* more after the expected end: not the file we want */
      if (x > 0) { fail_at(d, "import_size", "-", 0, 0, "the source is longer than %llu bytes", LLU(c->expect_size)); setmsg(msg, cap, "the source file is longer than the expected %llu bytes (it changed while it was copied?); nothing was installed", LLU(c->expect_size)); rc = DL_REFUSED; goto out; } }
#ifdef HV_DL_ALLOW_HTTP_TEST
    import_pause(d, "after_read");
#endif
    if (c->cancel && *c->cancel) { fail_at(d, "cancel", "-", 0, 0, "stopped on request"); setmsg(msg, cap, "stopped on request after the last byte was read; the temporary copy was removed, nothing else was changed"); rc = DL_CANCELLED; goto out; }
    if (fsync(tfd) != 0) { fail_at(d, "disk_write", "fsync_import", errno, 0, "fsync of the copy failed"); setmsg(msg, cap, "fsync of the copy failed (%s); nothing was installed", strerror(errno)); rc = DL_INTERRUPTED; goto out; }
    {
        unsigned char dg[32]; char hex[65];
        mbedtls_sha256_finish(&d->sha, dg); to_hex(dg, hex);
        lg(d, "SHA256 computed %s", hex); lg(d, "SHA256 expected %s", c->expect_sha256);
        d->sha_state = strcasecmp(hex, c->expect_sha256) ? "mismatch" : "match";
        if (strcasecmp(hex, c->expect_sha256)) {
            fail_at(d, "sha256", "-", 0, 0, "the copy is complete but its SHA-256 differs: computed %s expected %s", hex, c->expect_sha256);
            setmsg(msg, cap, "the file has the right size but its SHA-256 differs from the expected value: NOT installed, the copy was removed%s (this is not the IPSW this app needs, or it is damaged)", final_existed ? ", the existing file was not touched" : "");
            rc = DL_HASH_MISMATCH; goto out;
        }
    }
    if (close(tfd) != 0) { tfd = -1; fail_at(d, "disk_write", "close_import", errno, 0, "close of the copy failed"); setmsg(msg, cap, "closing the copy failed (%s); nothing was installed", strerror(errno)); rc = DL_INTERRUPTED; goto out; }
    tfd = -1;
#ifdef HV_DL_ALLOW_HTTP_TEST
    import_pause(d, "before_rename");
#endif
    if (c->cancel && *c->cancel) { fail_at(d, "cancel", "-", 0, 0, "stopped on request"); setmsg(msg, cap, "stopped on request just before the install; the verified copy was removed, nothing else was changed"); rc = DL_CANCELLED; goto out; }
    { struct stat a2, b2; if (lstat(tmp, &a2) != 0 || !S_ISREG(a2.st_mode) || a2.st_nlink != 1 || stat(tmp, &b2) != 0 || b2.st_size != (off_t)c->expect_size) {
        fail_at(d, "disk_write", "check_import", 0, 0, "the temporary copy changed before the install"); setmsg(msg, cap, "the temporary copy was replaced or linked while it was written; nothing was installed"); rc = DL_INTERRUPTED; goto out; } }
    if (rename(tmp, d->fin) != 0) { fail_at(d, "disk_write", "rename_final", errno, 0, "cannot move the verified copy to its final name"); setmsg(msg, cap, "cannot move the verified copy to its final name (%s); the existing file, if any, was not touched", strerror(errno)); rc = DL_INTERRUPTED; goto out; }
    tmp_made = 0;
    fsync_dir(c->dir);
    setmsg(msg, cap, "imported: %llu bytes copied, SHA-256 verified, installed as %s%s", LLU(c->expect_size), c->name, final_existed ? " (the earlier file was replaced by this verified copy)" : "");
    rc = DL_DONE;
out:
    if (tfd >= 0) close(tfd);
    if (tmp_made) unlink(tmp);   /* every failure, refusal and cancel: the temporary copy goes, nothing else is touched */
    if (own_src && sfd >= 0) close(sfd);
    free(buf);
    ev(d, "import", "src=%s size=%llu copied=%llu installed=%s replaced=%s sha256=%s ms=%lld exit=%d", skind, LLU(c->expect_size), LLU(done), rc == DL_DONE ? "yes" : "no", rc == DL_DONE && final_existed ? "yes" : "no", d->sha_state, (now_ns() - t_start) / 1000000LL, rc);
    emit_end(d, rc, msg);
    mbedtls_sha256_free(&d->sha);
    cleanup(d);
    return rc;
}

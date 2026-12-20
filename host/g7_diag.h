#ifndef HENGEVM_G7_DIAG_H
#define HENGEVM_G7_DIAG_H
/* Read-only host diagnostics for the G7 clone runner, written next to the g7-mem line (header-only so tests/test_g7_diag.c compiles the same code).
   Why it exists: the 900 s boot log could not tell a slow engine from a guest that is waiting. This adds what that log lacked, from procfs only:
     g7-diag: t=<s>s vm pswpin=<n>(+<d>) pswpout=<n>(+<d>) pgmajfault=<n>(+<d>) psi_some_avg10=<x> psi_some_us=<n>(+<d>) psi_full_avg10=<x> psi_full_us=<n>(+<d>) swaps=<dev>:<used>/<size>MiB,...
     g7-diag-thr: t=<s>s <tid>:<name> cpu_ms=<n>(+<d>) maj=<n>(+<d>) min=<n>(+<d>) | ...   (a hv-vcpu* thread's part ends with  run_ns=<n>(+<d>) wait_ns=<n>(+<d>) slices=<n>(+<d>) vcs=<n>(+<d>) ivcs=<n>(+<d>)  from its schedstat / status files; ? = not readable)
     g7-diag-top: t=<s>s delayacct=<0|1|?> top=<k>/<threads> <tid>:<name> maj=<n>(+<d>) ut_ms=<n>(+<d>) st_ms=<n>(+<d>) blkio_ms=<n>(+<d>|n/a(delayacct=0)|n/a(delayacct=?,zero)|?) | ... || vcpu=<m> <same fields for EVERY hv-vcpu* thread>   (INSTR-002 / P4; vCPU part INSTR-001)
   g7-diag-top is the same threads on the same 10 s tick, the six with the most major faults in this window (ties: more block-I/O wait, then more CPU), with user and system CPU apart and
   delayacct_blkio_ticks (field 42 of /proc/<pid>/task/<tid>/stat: the time the thread waited for block I/O, in clock ticks, shown in ms), so the wait of a vCPU thread for a swapped-in or
   file page can be put on the same time axis as its major faults. blkio_ms is "?" when the kernel line has no field 42. A kernel with task delay accounting built in but switched off
   reports 0 for every thread: delayacct=0 (from /proc/sys/kernel/task_delayacct, kernels 5.14 and later; ? when that file does not exist, which does not prove accounting is on) marks that case.
   vm and psi are SYSTEM-WIDE (the whole phone); the per-thread part is this process only, so a vCPU thread's faults and CPU time are separate from the phone's.
   (+d) is the change since the previous line; the first line prints +?. A value that cannot be read (SELinux, an old kernel, a missing key) is printed as "?", never as 0.
   Numbers and short fixed words only: no path (a swap device is its base name, e.g. zram0). It reports; it changes nothing. */
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define HV_G7D_UNKNOWN UINT64_MAX
#define HV_G7D_MAX_THREADS 64   /* threads looked at; g7-diag-thr still prints only the first 24 (its line length), g7-diag-top ranks all of them */
#define HV_G7D_THR_LINE_MAX 24
#define HV_G7D_TOPN 6

/* "<key> <digits>" at the start of a line (/proc/vmstat); HV_G7D_UNKNOWN when absent. */
static inline uint64_t hv_g7d_vmstat_field(const char *text, const char *key) {
    size_t kl = strlen(key);
    const char *p = text ? text : "";
    while (*p) {
        if (strncmp(p, key, kl) == 0 && p[kl] == ' ') {
            const char *q = p + kl + 1;
            if (*q < '0' || *q > '9') return HV_G7D_UNKNOWN;
            uint64_t v = 0;
            while (*q >= '0' && *q <= '9') { if (v > (UINT64_MAX - 9) / 10) return HV_G7D_UNKNOWN; v = v * 10 + (uint64_t)(*q - '0'); q++; }
            return v;
        }
        p = strchr(p, '\n');
        if (!p) break;
        p++;
    }
    return HV_G7D_UNKNOWN;
}

/* /proc/pressure/memory: the line "some avg10=0.12 avg60=... total=123456" or "full ...". avg10 is copied as text (digits and one dot, at most cap-1 chars); *total is in microseconds.
   Returns 0 when the line, avg10 and total are all found; -1 otherwise (avg10 becomes "?", total unknown). */
static inline int hv_g7d_psi(const char *text, const char *kind, char *avg10, size_t cap, uint64_t *total) {
    size_t kl = strlen(kind);
    const char *p = text ? text : "";
    snprintf(avg10, cap, "?"); *total = HV_G7D_UNKNOWN;
    while (*p) {
        if (strncmp(p, kind, kl) == 0 && p[kl] == ' ') {
            const char *eol = strchr(p, '\n'); size_t len = eol ? (size_t)(eol - p) : strlen(p);
            char ln[200]; if (len >= sizeof ln) return -1;
            memcpy(ln, p, len); ln[len] = 0;
            const char *a = strstr(ln, "avg10="), *t = strstr(ln, "total=");
            if (!a || !t) return -1;
            a += 6; size_t i = 0;
            while (i + 1 < cap && ((*a >= '0' && *a <= '9') || *a == '.')) avg10[i++] = *a++;
            avg10[i] = 0;
            if (!i) { snprintf(avg10, cap, "?"); return -1; }
            t += 6; if (*t < '0' || *t > '9') return -1;
            uint64_t v = 0; while (*t >= '0' && *t <= '9') { if (v > (UINT64_MAX - 9) / 10) return -1; v = v * 10 + (uint64_t)(*t - '0'); t++; }
            *total = v; return 0;
        }
        p = strchr(p, '\n');
        if (!p) break;
        p++;
    }
    return -1;
}

/* One /proc/self/task/<tid>/stat: "<tid> (<comm>) <state> <ppid> ... ". comm may contain spaces and ')' so the LAST ')' ends it.
   After it: state(3) ppid(4) pgrp(5) session(6) tty(7) tpgid(8) flags(9) minflt(10) cminflt(11) majflt(12) cmajflt(13) utime(14) stime(15). Times are clock ticks. */
typedef struct { uint64_t tid, minflt, majflt, utime, stime, blkio_ticks; char comm[20]; } HvG7DThr;   /* blkio_ticks = field 42, HV_G7D_UNKNOWN when the line is shorter */
static inline int hv_g7d_parse_thread_stat(const char *text, HvG7DThr *t) {
    memset(t, 0, sizeof *t);
    t->blkio_ticks = HV_G7D_UNKNOWN;
    if (!text) return -1;
    char *e; unsigned long long tid = strtoull(text, &e, 10);
    if (e == text) return -1;
    t->tid = tid;
    const char *lp = strchr(text, '('), *rp = strrchr(text, ')');
    if (!lp || !rp || rp < lp) return -1;
    size_t n = (size_t)(rp - lp - 1); if (n >= sizeof t->comm) n = sizeof t->comm - 1;
    for (size_t i = 0; i < n; i++) { unsigned char c = (unsigned char)lp[1 + i]; t->comm[i] = (c > 32 && c < 127 && c != '|') ? (char)c : '_'; }
    t->comm[n] = 0;
    const char *q = rp + 1; uint64_t f[13]; int idx = 0;           /* tokens 3..15 */
    while (idx < 13) {
        while (*q == ' ') q++;
        if (!*q) return -1;
        const char *tok = q; while (*q && *q != ' ' && *q != '\n') q++;
        if (idx == 0) f[idx] = 0;                                    /* state letter: not a number */
        else { char *ee; unsigned long long v = strtoull(tok, &ee, 10); if (ee == tok) return -1; f[idx] = v; }
        idx++;
    }
    t->minflt = f[7]; t->majflt = f[9]; t->utime = f[11]; t->stime = f[12];
    for (int k = 16; k <= 42; k++) {   /* fields 16..41 are skipped, field 42 is delayacct_blkio_ticks; a shorter line leaves it unknown (the fields above are still good) */
        while (*q == ' ') q++;
        if (!*q || *q == '\n') break;
        const char *tok = q; while (*q && *q != ' ' && *q != '\n') q++;
        if (k == 42) { char *ee; unsigned long long v = strtoull(tok, &ee, 10); if (ee != tok) t->blkio_ticks = v; }
    }
    return 0;
}

/* /proc/swaps: "Filename Type Size Used Priority" in kB. Writes "zram0:1800/4096MiB" for up to two devices joined by ',', "none" with no device, "?" when unreadable (text NULL). */
static inline void hv_g7d_swaps(const char *text, char *out, size_t cap) {
    if (!text) { snprintf(out, cap, "?"); return; }
    out[0] = 0; int nd = 0; const char *p = strchr(text, '\n');   /* skip the header */
    if (p) p++;
    while (p && *p && nd < 2) {
        char name[64], type[16]; unsigned long long size, used;
        char ln[200]; const char *eol = strchr(p, '\n'); size_t len = eol ? (size_t)(eol - p) : strlen(p);
        if (len >= sizeof ln) len = sizeof ln - 1;
        memcpy(ln, p, len); ln[len] = 0;
        if (sscanf(ln, "%63s %15s %llu %llu", name, type, &size, &used) == 4) {
            const char *b = strrchr(name, '/'); b = b ? b + 1 : name;
            char dev[24]; size_t i = 0; for (; b[i] && i < sizeof dev - 1; i++) dev[i] = (isalnum((unsigned char)b[i]) || b[i] == '_' || b[i] == '-') ? b[i] : '_';
            dev[i] = 0;
            size_t used_len = strlen(out);
            snprintf(out + used_len, cap - used_len, "%s%s:%llu/%lluMiB", nd ? "," : "", dev, used >> 10, size >> 10);
            nd++;
        }
        p = eol ? eol + 1 : NULL;
    }
    if (!nd) snprintf(out, cap, "none");
}

static inline int hv_g7d_read(const char *path, char *buf, size_t cap) {
    if (cap == 0) return -1;
    buf[0] = 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    size_t n = 0;
    while (n + 1 < cap) { ssize_t r = read(fd, buf + n, cap - 1 - n); if (r <= 0) break; n += (size_t)r; }
    close(fd);
    buf[n] = 0;
    return (int)n;
}

/* "<n>(+<d>)" or "<n>(+?)" or "?": cur and prev may be unknown; a counter that went down prints +?. */
static inline int hv_g7d_delta(char *out, size_t cap, uint64_t cur, uint64_t prev) {
    if (cur == HV_G7D_UNKNOWN) return snprintf(out, cap, "?");
    if (prev == HV_G7D_UNKNOWN || cur < prev) return snprintf(out, cap, "%llu(+?)", (unsigned long long)cur);
    return snprintf(out, cap, "%llu(+%llu)", (unsigned long long)cur, (unsigned long long)(cur - prev));
}

/* "<run_ns> <wait_ns> <timeslices>" (/proc/self/task/<tid>/schedstat; needs CONFIG_SCHED_INFO). 0 when all three are read, -1 otherwise (all unknown). */
static inline int hv_g7d_parse_schedstat(const char *text, uint64_t *run_ns, uint64_t *wait_ns, uint64_t *slices) {
    unsigned long long a, b, c;
    *run_ns = *wait_ns = *slices = HV_G7D_UNKNOWN;
    if (!text || sscanf(text, "%llu %llu %llu", &a, &b, &c) != 3) return -1;
    *run_ns = a; *wait_ns = b; *slices = c;
    return 0;
}
/* "<key>:<blanks><digits>" at the start of a line (/proc/<pid>/task/<tid>/status, e.g. voluntary_ctxt_switches); HV_G7D_UNKNOWN when absent. */
static inline uint64_t hv_g7d_status_field(const char *text, const char *key) {
    size_t kl = strlen(key);
    const char *p = text ? text : "";
    while (*p) {
        if (strncmp(p, key, kl) == 0 && p[kl] == ':') {
            const char *q = p + kl + 1;
            while (*q == ' ' || *q == '\t') q++;
            if (*q < '0' || *q > '9') return HV_G7D_UNKNOWN;
            uint64_t v = 0;
            while (*q >= '0' && *q <= '9') { if (v > (UINT64_MAX - 9) / 10) return HV_G7D_UNKNOWN; v = v * 10 + (uint64_t)(*q - '0'); q++; }
            return v;
        }
        p = strchr(p, '\n');
        if (!p) break;
        p++;
    }
    return HV_G7D_UNKNOWN;
}
typedef struct { uint64_t tid, cpu_ms, maj, min, ut_ms, st_ms, blkio_ms, run_ns, wait_ns, slices, vcs, ivcs; } HvG7DThrPrev;
typedef struct {
    uint64_t pswpin, pswpout, pgmajfault, some_us, full_us;
    HvG7DThrPrev thr[HV_G7D_MAX_THREADS];
    int nthr;
} HvG7DPrev;

static inline void hv_g7d_prev_init(HvG7DPrev *pv) {
    memset(pv, 0, sizeof *pv);
    pv->pswpin = pv->pswpout = pv->pgmajfault = pv->some_us = pv->full_us = HV_G7D_UNKNOWN;
}

/* One thread of the top list: current values and what the previous sample had (HV_G7D_UNKNOWN = none). */
typedef struct { char comm[20]; uint64_t tid, maj, ut_ms, st_ms, blkio_ms, pmaj, put, pst, pblk; } HvG7DTop;
/* Ranking: more major faults in this window first (the cumulative count when there was no previous sample), then more block-I/O wait, then more user+system CPU. 1 when a ranks before b. */
static inline int hv_g7d_top_before(const HvG7DTop *a, const HvG7DTop *b) {
    uint64_t am = a->pmaj != HV_G7D_UNKNOWN && a->maj >= a->pmaj ? a->maj - a->pmaj : a->maj, bm = b->pmaj != HV_G7D_UNKNOWN && b->maj >= b->pmaj ? b->maj - b->pmaj : b->maj;
    if (am != bm) return am > bm;
    uint64_t ab = a->blkio_ms == HV_G7D_UNKNOWN ? 0 : (a->pblk != HV_G7D_UNKNOWN && a->blkio_ms >= a->pblk ? a->blkio_ms - a->pblk : a->blkio_ms);
    uint64_t bb = b->blkio_ms == HV_G7D_UNKNOWN ? 0 : (b->pblk != HV_G7D_UNKNOWN && b->blkio_ms >= b->pblk ? b->blkio_ms - b->pblk : b->blkio_ms);
    if (ab != bb) return ab > bb;
    uint64_t ac = a->ut_ms + a->st_ms - (a->put != HV_G7D_UNKNOWN && a->pst != HV_G7D_UNKNOWN && a->ut_ms + a->st_ms >= a->put + a->pst ? a->put + a->pst : 0);
    uint64_t bc = b->ut_ms + b->st_ms - (b->put != HV_G7D_UNKNOWN && b->pst != HV_G7D_UNKNOWN && b->ut_ms + b->st_ms >= b->put + b->pst ? b->put + b->pst : 0);
    return ac > bc;
}
/* One thread's block-I/O wait as printed: the value with its delta, or an explicit "n/a(...)" when 0 would be misread as "no wait": task delay accounting switched off (delayacct=0), or
   not provable (delayacct=? and the thread's counter is 0). An unreadable field stays "?". */
static inline void hv_g7d_blk_text(char *o, size_t c, const HvG7DTop *t, const char *delayacct) {
    if (t->blkio_ms == HV_G7D_UNKNOWN) { snprintf(o, c, "?"); return; }
    if (delayacct[0] == '0') { snprintf(o, c, "n/a(delayacct=0)"); return; }
    if (delayacct[0] != '1' && t->blkio_ms == 0) { snprintf(o, c, "n/a(delayacct=?,zero)"); return; }
    hv_g7d_delta(o, c, t->blkio_ms, t->pblk);
}
static inline int hv_g7d_is_vcpu(const HvG7DTop *t) { return !strncmp(t->comm, "hv-vcpu", 7); }
/* The g7-diag-top line from the threads read in one pass (n entries); fills l3 (ends in '\n'). The six non-vCPU threads with the most major faults come first (as before); then, whatever their rank,
   EVERY vCPU thread (name hv-vcpu*) with the same fields after " || vcpu=<count>" (only when the list is not empty). */
static inline void hv_g7d_top_line(const HvG7DTop *th, int n, uint64_t t_s, const char *delayacct, char *l3, size_t c3) {
    int idx[HV_G7D_TOPN], k = 0, nv = 0;
    for (int i = 0; i < n; i++) {   /* insertion into a list of at most HV_G7D_TOPN */
        if (hv_g7d_is_vcpu(&th[i])) { nv++; continue; }
        int at = k;
        while (at > 0 && hv_g7d_top_before(&th[i], &th[idx[at - 1]])) at--;
        if (at >= HV_G7D_TOPN) continue;
        int last = k < HV_G7D_TOPN ? k : HV_G7D_TOPN - 1;
        for (int j = last; j > at; j--) idx[j] = idx[j - 1];
        idx[at] = i; if (k < HV_G7D_TOPN) k++;
    }
    size_t off = (size_t)snprintf(l3, c3, "g7-diag-top: t=%llus delayacct=%s top=%d/%d", (unsigned long long)t_s, delayacct, k, n);
    for (int pass = 0; pass < 2; pass++) {
        int cnt = pass ? nv : k;
        if (pass && !nv) break;
        if (pass && off < c3) off += (size_t)snprintf(l3 + off, c3 - off, " || vcpu=%d", nv);
        for (int j = 0, seen = 0; (pass ? j < n : j < cnt) && off < c3; j++) {
            const HvG7DTop *t = pass ? &th[j] : &th[idx[j]];
            if (pass && !hv_g7d_is_vcpu(t)) continue;
            char a[48], b[48], c[48], d[48];
            hv_g7d_delta(a, sizeof a, t->maj, t->pmaj); hv_g7d_delta(b, sizeof b, t->ut_ms, t->put); hv_g7d_delta(c, sizeof c, t->st_ms, t->pst); hv_g7d_blk_text(d, sizeof d, t, delayacct);
            off += (size_t)snprintf(l3 + off, c3 - off, " %s%llu:%s maj=%s ut_ms=%s st_ms=%s blkio_ms=%s", seen ? "| " : "", (unsigned long long)t->tid, t->comm, a, b, c, d);
            seen++;
        }
    }
    if (off + 2 > c3) { if (c3 >= 2) { l3[c3 - 2] = '\n'; l3[c3 - 1] = 0; } } else { l3[off] = '\n'; l3[off + 1] = 0; }
}

/* Builds the lines (each ends in '\n'; the second is empty when no thread could be read; l3 may be NULL) and remembers this sample as the next one's "previous". The caller writes them. */
static inline void hv_g7d_sample_all(HvG7DPrev *pv, uint64_t t_s, char *l1, size_t c1, char *l2, size_t c2, char *l3, size_t c3) {
    char vm[16384], psi[512], sw[2048];
    int have_vm = hv_g7d_read("/proc/vmstat", vm, sizeof vm) >= 0;
    int have_psi = hv_g7d_read("/proc/pressure/memory", psi, sizeof psi) >= 0;
    int have_sw = hv_g7d_read("/proc/swaps", sw, sizeof sw) >= 0;
    uint64_t pin = have_vm ? hv_g7d_vmstat_field(vm, "pswpin") : HV_G7D_UNKNOWN;
    uint64_t pout = have_vm ? hv_g7d_vmstat_field(vm, "pswpout") : HV_G7D_UNKNOWN;
    uint64_t pmaj = have_vm ? hv_g7d_vmstat_field(vm, "pgmajfault") : HV_G7D_UNKNOWN;
    char sa[16] = "?", fa[16] = "?"; uint64_t su = HV_G7D_UNKNOWN, fu = HV_G7D_UNKNOWN;
    if (have_psi) { hv_g7d_psi(psi, "some", sa, sizeof sa, &su); hv_g7d_psi(psi, "full", fa, sizeof fa, &fu); }
    char swd[80]; hv_g7d_swaps(have_sw ? sw : NULL, swd, sizeof swd);
    char a[48], b[48], c[48], d[48], e[48];
    hv_g7d_delta(a, sizeof a, pin, pv->pswpin); hv_g7d_delta(b, sizeof b, pout, pv->pswpout); hv_g7d_delta(c, sizeof c, pmaj, pv->pgmajfault);
    hv_g7d_delta(d, sizeof d, su, pv->some_us); hv_g7d_delta(e, sizeof e, fu, pv->full_us);
    snprintf(l1, c1, "g7-diag: t=%llus vm pswpin=%s pswpout=%s pgmajfault=%s psi_some_avg10=%s psi_some_us=%s psi_full_avg10=%s psi_full_us=%s swaps=%s\n", (unsigned long long)t_s, a, b, c, sa, d, fa, e, swd);
    pv->pswpin = pin; pv->pswpout = pout; pv->pgmajfault = pmaj; pv->some_us = su; pv->full_us = fu;

    l2[0] = 0; if (l3 && c3) l3[0] = 0;
    DIR *dir = opendir("/proc/self/task");
    if (!dir) { snprintf(l2, c2, "g7-diag-thr: t=%llus ?\n", (unsigned long long)t_s); if (l3 && c3) snprintf(l3, c3, "g7-diag-top: t=%llus ?\n", (unsigned long long)t_s); return; }
    long hz = sysconf(_SC_CLK_TCK); if (hz <= 0) hz = 100;
    size_t off = (size_t)snprintf(l2, c2, "g7-diag-thr: t=%llus", (unsigned long long)t_s);
    HvG7DThrPrev now[HV_G7D_MAX_THREADS]; HvG7DTop top[HV_G7D_MAX_THREADS]; int nn = 0;
    struct dirent *de;
    while ((de = readdir(dir)) && nn < HV_G7D_MAX_THREADS) {
        if (de->d_name[0] < '0' || de->d_name[0] > '9') continue;
        char path[64], tx[1024]; snprintf(path, sizeof path, "/proc/self/task/%.20s/stat", de->d_name);
        HvG7DThr t;
        if (hv_g7d_read(path, tx, sizeof tx) < 0 || hv_g7d_parse_thread_stat(tx, &t) != 0) continue;
        uint64_t ut_ms = t.utime * 1000ull / (uint64_t)hz, st_ms = t.stime * 1000ull / (uint64_t)hz, cpu_ms = (t.utime + t.stime) * 1000ull / (uint64_t)hz;
        uint64_t blk_ms = t.blkio_ticks == HV_G7D_UNKNOWN ? HV_G7D_UNKNOWN : t.blkio_ticks * 1000ull / (uint64_t)hz;
        uint64_t pc = HV_G7D_UNKNOWN, pm = HV_G7D_UNKNOWN, pn = HV_G7D_UNKNOWN, pu = HV_G7D_UNKNOWN, ps = HV_G7D_UNKNOWN, pb = HV_G7D_UNKNOWN;
        uint64_t srun = HV_G7D_UNKNOWN, swait = HV_G7D_UNKNOWN, ssl = HV_G7D_UNKNOWN, vcs = HV_G7D_UNKNOWN, ivcs = HV_G7D_UNKNOWN, prun = HV_G7D_UNKNOWN, pwait = HV_G7D_UNKNOWN, psl = HV_G7D_UNKNOWN, pvcs = HV_G7D_UNKNOWN, pivcs = HV_G7D_UNKNOWN;
        int is_vcpu = !strncmp(t.comm, "hv-vcpu", 7);
        if (is_vcpu) {   /* OBSERVATION ONLY: scheduler view of the vCPU threads (run / wait ns, time slices, voluntary and involuntary context switches); a file that cannot be read stays "?" */
            char sc[160], st[4096];
            snprintf(path, sizeof path, "/proc/self/task/%.20s/schedstat", de->d_name);
            if (hv_g7d_read(path, sc, sizeof sc) >= 0) hv_g7d_parse_schedstat(sc, &srun, &swait, &ssl);
            snprintf(path, sizeof path, "/proc/self/task/%.20s/status", de->d_name);
            if (hv_g7d_read(path, st, sizeof st) >= 0) { vcs = hv_g7d_status_field(st, "voluntary_ctxt_switches"); ivcs = hv_g7d_status_field(st, "nonvoluntary_ctxt_switches"); }
        }
        for (int i = 0; i < pv->nthr; i++) if (pv->thr[i].tid == t.tid) { pc = pv->thr[i].cpu_ms; pm = pv->thr[i].maj; pn = pv->thr[i].min; pu = pv->thr[i].ut_ms; ps = pv->thr[i].st_ms; pb = pv->thr[i].blkio_ms; prun = pv->thr[i].run_ns; pwait = pv->thr[i].wait_ns; psl = pv->thr[i].slices; pvcs = pv->thr[i].vcs; pivcs = pv->thr[i].ivcs; }
        if (nn < HV_G7D_THR_LINE_MAX) {
            char x[48], y[48], z[48];
            hv_g7d_delta(x, sizeof x, cpu_ms, pc); hv_g7d_delta(y, sizeof y, t.majflt, pm); hv_g7d_delta(z, sizeof z, t.minflt, pn);
            if (off < c2) off += (size_t)snprintf(l2 + off, c2 - off, " %s%llu:%s cpu_ms=%s maj=%s min=%s", nn ? "| " : "", (unsigned long long)t.tid, t.comm, x, y, z);
            if (is_vcpu && off < c2) {   /* appended at the END of this thread's part */
                char r1[48], r2[48], r3[48], r4[48], r5[48];
                hv_g7d_delta(r1, sizeof r1, srun, prun); hv_g7d_delta(r2, sizeof r2, swait, pwait); hv_g7d_delta(r3, sizeof r3, ssl, psl); hv_g7d_delta(r4, sizeof r4, vcs, pvcs); hv_g7d_delta(r5, sizeof r5, ivcs, pivcs);
                off += (size_t)snprintf(l2 + off, c2 - off, " run_ns=%s wait_ns=%s slices=%s vcs=%s ivcs=%s", r1, r2, r3, r4, r5);
            }
        }
        now[nn].tid = t.tid; now[nn].cpu_ms = cpu_ms; now[nn].maj = t.majflt; now[nn].min = t.minflt; now[nn].ut_ms = ut_ms; now[nn].st_ms = st_ms; now[nn].blkio_ms = blk_ms;
        now[nn].run_ns = srun; now[nn].wait_ns = swait; now[nn].slices = ssl; now[nn].vcs = vcs; now[nn].ivcs = ivcs;
        snprintf(top[nn].comm, sizeof top[nn].comm, "%s", t.comm);
        top[nn].tid = t.tid; top[nn].maj = t.majflt; top[nn].ut_ms = ut_ms; top[nn].st_ms = st_ms; top[nn].blkio_ms = blk_ms; top[nn].pmaj = pm; top[nn].put = pu; top[nn].pst = ps; top[nn].pblk = pb;
        nn++;
    }
    closedir(dir);
    if (off + 2 > c2) { l2[c2 - 2] = '\n'; l2[c2 - 1] = 0; } else { l2[off] = '\n'; l2[off + 1] = 0; }
    if (l3 && c3) {
        char da[40] = "?"; if (hv_g7d_read("/proc/sys/kernel/task_delayacct", da, sizeof da) >= 0) { da[strcspn(da, "\r\n ")] = 0; if (!da[0] || (da[0] != '0' && da[0] != '1') || da[1]) { da[0] = '?'; da[1] = 0; } } else { da[0] = '?'; da[1] = 0; }
        hv_g7d_top_line(top, nn, t_s, da, l3, c3);
    }
    for (int i = 0; i < nn; i++) pv->thr[i] = now[i];
    pv->nthr = nn;
}
/* The old entry point: the same first two lines. */
static inline void hv_g7d_sample_lines(HvG7DPrev *pv, uint64_t t_s, char *l1, size_t c1, char *l2, size_t c2) { hv_g7d_sample_all(pv, t_s, l1, c1, l2, c2, NULL, 0); }
#endif

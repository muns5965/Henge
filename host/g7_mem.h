#ifndef HENGEVM_G7_MEM_H
#define HENGEVM_G7_MEM_H
/* The G7 runner's memory line (compiled into host/g7_runner_real.c only; header-only so that tests/test_g7_mem.c can include the same code).
   Right after each `g7-alive:` line the watchdog writes ONE more line, built from two read-only procfs files:
     g7-mem: t=<s>s rss=<n>MiB peak=<n>MiB anon=<n>MiB file=<n>MiB swap=<n>MiB available=<n>MiB
   rss/peak/anon/file/swap come from /proc/self/status (VmRSS, VmHWM, RssAnon, RssFile, VmSwap: this process only) and available from /proc/meminfo (MemAvailable, Cached, Dirty, Writeback, SwapFree: the whole phone; Dirty and Writeback in MiB hide anything under 1 MiB).
   A value that the kernel does not give (or a file that cannot be read) is printed as "?", never as 0. Numbers and fixed words only: no path, no identifier. It reports; it changes nothing.
   It exists to tell, after a run that ended without a trace, whether the memory of the runner grew until the system ended it (peak and anon rising, available falling) or stayed flat. */
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define HV_G7M_UNKNOWN UINT64_MAX

typedef struct { uint64_t rss_kb, peak_kb, anon_kb, file_kb, shmem_kb, swap_kb, avail_kb, cached_kb, dirty_kb, writeback_kb, swapfree_kb; } HvG7Mem;

/* The value (in kB) of the line "<key>:   <digits> kB" in `text`; HV_G7M_UNKNOWN when there is no such line or it has no number. A key only matches at the start of a line. */
static inline uint64_t hv_g7m_field(const char *text, const char *key) {
    size_t kl = strlen(key);
    const char *p = text;
    while (p && *p) {
        if (strncmp(p, key, kl) == 0 && p[kl] == ':') {
            const char *q = p + kl + 1;
            while (*q == ' ' || *q == '\t') q++;
            if (*q < '0' || *q > '9') return HV_G7M_UNKNOWN;
            uint64_t v = 0;
            while (*q >= '0' && *q <= '9') { if (v > (UINT64_MAX - 9) / 10) return HV_G7M_UNKNOWN; v = v * 10 + (uint64_t)(*q - '0'); q++; }
            return v;
        }
        p = strchr(p, '\n');
        if (p) p++;
    }
    return HV_G7M_UNKNOWN;
}

/* Fills `m` from the two texts (either may be NULL or empty: its values are then unknown). */
static inline void hv_g7m_parse(HvG7Mem *m, const char *status, const char *meminfo) {
    if (!status) status = "";
    if (!meminfo) meminfo = "";
    m->rss_kb = hv_g7m_field(status, "VmRSS");
    m->peak_kb = hv_g7m_field(status, "VmHWM");
    m->anon_kb = hv_g7m_field(status, "RssAnon");
    m->file_kb = hv_g7m_field(status, "RssFile");
    m->shmem_kb = hv_g7m_field(status, "RssShmem");
    m->swap_kb = hv_g7m_field(status, "VmSwap");
    m->avail_kb = hv_g7m_field(meminfo, "MemAvailable");
    m->cached_kb = hv_g7m_field(meminfo, "Cached");
    m->dirty_kb = hv_g7m_field(meminfo, "Dirty");
    m->writeback_kb = hv_g7m_field(meminfo, "Writeback");
    m->swapfree_kb = hv_g7m_field(meminfo, "SwapFree");
}

/* Reads at most cap-1 bytes of a small procfs file into buf (always NUL-terminated); returns the byte count or -1. procfs files do not block on storage. */
static inline int hv_g7m_read(const char *path, char *buf, size_t cap) {
    if (cap == 0) return -1;
    buf[0] = 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    size_t n = 0;
    while (n + 1 < cap) {
        ssize_t r = read(fd, buf + n, cap - 1 - n);
        if (r <= 0) break;
        n += (size_t)r;
    }
    close(fd);
    buf[n] = 0;
    return (int)n;
}

static inline void hv_g7m_sample(HvG7Mem *m) {
    char st[8192], mi[8192];
    if (hv_g7m_read("/proc/self/status", st, sizeof st) < 0) st[0] = 0;
    if (hv_g7m_read("/proc/meminfo", mi, sizeof mi) < 0) mi[0] = 0;
    hv_g7m_parse(m, st, mi);
}

static inline int hv_g7m_mib(char *out, size_t cap, uint64_t kb) {
    if (kb == HV_G7M_UNKNOWN) return snprintf(out, cap, "?");
    return snprintf(out, cap, "%lluMiB", (unsigned long long)(kb >> 10));
}

/* The largest line hv_g7m_line can write, with every number at its 64-bit maximum (95 fixed bytes + 20 for t + 11 x 20 for the MiB values + NUL = 336): a caller buffer of this size never cuts the line. Real values are far smaller. */
#define HV_G7M_LINE_MAX 352
/* One line (ends in '\n'); written with one write() by the caller. */
static inline void hv_g7m_line(char *line, size_t cap, uint64_t t_s, const HvG7Mem *m) {
    char a[24], b[24], c[24], d[24], e[24], f[24], g[24], h[24], i[24], j[24], k[24];
    hv_g7m_mib(a, sizeof a, m->rss_kb); hv_g7m_mib(b, sizeof b, m->peak_kb); hv_g7m_mib(c, sizeof c, m->anon_kb);
    hv_g7m_mib(d, sizeof d, m->file_kb); hv_g7m_mib(e, sizeof e, m->swap_kb); hv_g7m_mib(f, sizeof f, m->avail_kb);
    hv_g7m_mib(k, sizeof k, m->shmem_kb); hv_g7m_mib(g, sizeof g, m->cached_kb); hv_g7m_mib(h, sizeof h, m->dirty_kb); hv_g7m_mib(i, sizeof i, m->writeback_kb); hv_g7m_mib(j, sizeof j, m->swapfree_kb);
    snprintf(line, cap, "g7-mem: t=%llus rss=%s peak=%s anon=%s file=%s shmem=%s swap=%s available=%s cached=%s dirty=%s writeback=%s swapfree=%s\n", (unsigned long long)t_s, a, b, c, d, k, e, f, g, h, i, j);
}
/* The line for one start-up stage (host/vm.c and core/machine.c call HV_STAGE(name) after each big allocation): the same process numbers, so the difference between two stages is what that stage cost. */
static inline void hv_g7m_stage_line(char *line, size_t cap, const char *name, const HvG7Mem *m) {
    char a[24], c[24], k[24], f[24];
    hv_g7m_mib(a, sizeof a, m->rss_kb); hv_g7m_mib(c, sizeof c, m->anon_kb); hv_g7m_mib(k, sizeof k, m->shmem_kb); hv_g7m_mib(f, sizeof f, m->avail_kb);
    snprintf(line, cap, "g7-mem-stage: %.40s rss=%s anon=%s shmem=%s available=%s\n", name, a, c, k, f);
}

/* /proc/self/smaps_rollup: the Pss line (shared pages divided between their mappings, so the JIT's two views of one memfd are not counted twice). Read rarely (the file is slower than status); ? when not readable. */
static inline uint64_t hv_g7m_pss_kb(void) {
    char b[2048];
    if (hv_g7m_read("/proc/self/smaps_rollup", b, sizeof b) < 0) return HV_G7M_UNKNOWN;
    return hv_g7m_field(b, "Pss");
}
static inline void hv_g7m_pss_line(char *line, size_t cap, uint64_t t_s, uint64_t pss_kb) {
    char a[24]; hv_g7m_mib(a, sizeof a, pss_kb);
    snprintf(line, cap, "g7-mem-pss: t=%llus pss=%s\n", (unsigned long long)t_s, a);
}

/* Per-mapping memory of THIS process (read-only /proc/self/smaps): the largest mappings by resident+swapped size, so guest RAM, the JIT region, shared memory and the GPU can be told apart instead of read as one RSS number.
   One line per mapping: g7-mem-map: t=<s>s #<rank> size=<n>MiB rss=<n>MiB swap=<n>MiB perm=<rwxp> name=<last path part or [anon]>. The name is cut to 24 printable characters after the last '/'; no full path is printed.
   Streaming: feed every smaps line (header lines and "Key: n kB" lines) to hv_g7m_maps_feed(); hv_g7m_maps_render() writes the top HV_G7M_TOPN. */
#define HV_G7M_TOPN 6
typedef struct { uint64_t size_kb, rss_kb, swap_kb; char perm[5]; char name[25]; } HvG7MapEnt;
typedef struct { HvG7MapEnt top[HV_G7M_TOPN]; HvG7MapEnt cur; int have; uint64_t maps, rss_total_kb, swap_total_kb; } HvG7MapTop;

static inline void hv_g7m_maps_init(HvG7MapTop *t) { memset(t, 0, sizeof *t); }

static inline void hv_g7m_maps_close(HvG7MapTop *t) {
    if (!t->have) return;
    t->maps++; t->rss_total_kb += t->cur.rss_kb; t->swap_total_kb += t->cur.swap_kb;
    uint64_t w = t->cur.rss_kb + t->cur.swap_kb;
    int at = -1;
    for (int i = 0; i < HV_G7M_TOPN; i++) { if (w > t->top[i].rss_kb + t->top[i].swap_kb) { at = i; break; } }
    if (at >= 0) { for (int i = HV_G7M_TOPN - 1; i > at; i--) t->top[i] = t->top[i - 1]; t->top[at] = t->cur; }
    t->have = 0;
}

static inline uint64_t hv_g7m_maps_num(const char *q) {
    uint64_t v = 0; while (*q == ' ' || *q == '\t') q++;
    while (*q >= '0' && *q <= '9') { v = v * 10 + (uint64_t)(*q - '0'); q++; }
    return v;
}

/* One line of smaps. A header line starts with hex digits, '-', hex digits and a space; everything else is a "Key: value" line of the current mapping. */
static inline void hv_g7m_maps_feed(HvG7MapTop *t, const char *line) {
    const char *p = line; int hex = 0;
    while ((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f')) { p++; hex++; }
    if (hex > 0 && *p == '-') {
        unsigned long long a = 0, b = 0; char perm[8] = {0};
        if (sscanf(line, "%llx-%llx %7s", &a, &b, perm) == 3 && b >= a) {
            hv_g7m_maps_close(t);
            memset(&t->cur, 0, sizeof t->cur); t->have = 1;
            t->cur.size_kb = (uint64_t)((b - a) >> 10); memcpy(t->cur.perm, perm, 4);
            const char *nm = line; int fields = 0;   /* the path is the 6th field; anonymous mappings have none */
            while (*nm && fields < 5) { while (*nm && *nm != ' ') nm++; while (*nm == ' ') nm++; fields++; }
            while (*nm == ' ') nm++;
            const char *last = nm, *e = nm; while (*e && *e != '\n') { if (*e == '/') last = e + 1; e++; }
            size_t n = 0; if (e == nm) { memcpy(t->cur.name, "[anon]", 7); }
            else { while (last + n < e && n < 24) { char c = last[n]; t->cur.name[n] = (c >= 0x20 && c < 0x7f) ? c : '?'; n++; } t->cur.name[n] = 0; }
            return;
        }
    }
    if (!t->have) return;
    if (strncmp(line, "Rss:", 4) == 0) t->cur.rss_kb = hv_g7m_maps_num(line + 4);
    else if (strncmp(line, "Swap:", 5) == 0) t->cur.swap_kb = hv_g7m_maps_num(line + 5);
}

static inline size_t hv_g7m_maps_render(HvG7MapTop *t, char *out, size_t cap, uint64_t t_s) {
    hv_g7m_maps_close(t);
    size_t n = 0;
    n += (size_t)snprintf(out + n, cap - n, "g7-mem-map: t=%llus mappings=%llu rss_sum=%lluMiB swap_sum=%lluMiB\n", (unsigned long long)t_s, (unsigned long long)t->maps, (unsigned long long)(t->rss_total_kb >> 10), (unsigned long long)(t->swap_total_kb >> 10));
    for (int i = 0; i < HV_G7M_TOPN && n < cap; i++) {
        const HvG7MapEnt *e = &t->top[i]; if (e->size_kb == 0) break;
        n += (size_t)snprintf(out + n, cap - n, "g7-mem-map: t=%llus #%d size=%lluMiB rss=%lluMiB swap=%lluMiB perm=%s name=%s\n", (unsigned long long)t_s, i + 1, (unsigned long long)(e->size_kb >> 10), (unsigned long long)(e->rss_kb >> 10), (unsigned long long)(e->swap_kb >> 10), e->perm, e->name);
    }
    return n < cap ? n : cap - 1;
}

/* Reads /proc/self/smaps line by line. false when the file cannot be opened. */
static inline int hv_g7m_maps_sample(char *out, size_t cap, uint64_t t_s) {
    FILE *f = fopen("/proc/self/smaps", "r"); if (!f) return 0;
    HvG7MapTop *t = (HvG7MapTop *)malloc(sizeof *t); if (!t) { fclose(f); return 0; }
    hv_g7m_maps_init(t); char ln[512];
    while (fgets(ln, sizeof ln, f)) hv_g7m_maps_feed(t, ln);
    fclose(f); hv_g7m_maps_render(t, out, cap, t_s); free(t); return 1;
}
#endif

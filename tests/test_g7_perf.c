/* Host test of host/g7_perf.h (the independent perf CSV + JSON files of the clone runner): the fixed CSV header, empty/null for unavailable fields, interval columns, the derived
   write-back saving (actual vs PREDICTED), whole-file atomic rewrite seen from a concurrent reader, a writer killed with SIGKILL at random moments leaving a valid JSON and whole CSV rows,
   an older file with another header being moved aside (never deleted). Same header the runner includes; no engine needed. */
#define _GNU_SOURCE
#include "../host/g7_perf.h"

#include <dirent.h>
#include <signal.h>
#include <sys/wait.h>
#include <time.h>

static int g_fail;
#define CHECK(c, ...) do { if (c) printf("PASS "); else { printf("FAIL "); g_fail++; } printf(__VA_ARGS__); printf("\n"); } while (0)

/* ---- a small strict JSON validator (objects, arrays, strings, numbers, true/false/null) ---- */
typedef struct { const char *p, *e; int depth; } Js;
static void ws(Js *j) { while (j->p < j->e && (*j->p == ' ' || *j->p == '\n' || *j->p == '\t' || *j->p == '\r')) j->p++; }
static int jval(Js *j);
static int jstr(Js *j) {
    if (j->p >= j->e || *j->p != '"') return 0;
    j->p++;
    while (j->p < j->e && *j->p != '"') { if ((unsigned char)*j->p < 0x20) return 0; if (*j->p == '\\') { j->p++; if (j->p >= j->e || !strchr("\"\\/bfnrtu", *j->p)) return 0; } j->p++; }
    if (j->p >= j->e) return 0;
    j->p++; return 1;
}
static int jnum(Js *j) {
    const char *s = j->p;
    if (j->p < j->e && *j->p == '-') j->p++;
    if (j->p >= j->e || *j->p < '0' || *j->p > '9') return 0;
    while (j->p < j->e && *j->p >= '0' && *j->p <= '9') j->p++;
    return j->p > s;
}
static int jlit(Js *j, const char *w) { size_t n = strlen(w); if ((size_t)(j->e - j->p) < n || memcmp(j->p, w, n)) return 0; j->p += n; return 1; }
static int jval(Js *j) {
    ws(j);
    if (j->p >= j->e || ++j->depth > 20) return 0;
    int ok = 0;
    char c = *j->p;
    if (c == '{') {
        j->p++; ws(j);
        if (j->p < j->e && *j->p == '}') { j->p++; ok = 1; }
        else for (;;) {
            ws(j); if (!jstr(j)) break; ws(j);
            if (j->p >= j->e || *j->p != ':') break;
            j->p++;
            if (!jval(j)) break;
            ws(j);
            if (j->p < j->e && *j->p == ',') { j->p++; continue; }
            if (j->p < j->e && *j->p == '}') { j->p++; ok = 1; }
            break;
        }
    } else if (c == '[') {
        j->p++; ws(j);
        if (j->p < j->e && *j->p == ']') { j->p++; ok = 1; }
        else for (;;) {
            if (!jval(j)) break;
            ws(j);
            if (j->p < j->e && *j->p == ',') { j->p++; continue; }
            if (j->p < j->e && *j->p == ']') { j->p++; ok = 1; }
            break;
        }
    } else if (c == '"') ok = jstr(j);
    else if (c == 't') ok = jlit(j, "true");
    else if (c == 'f') ok = jlit(j, "false");
    else if (c == 'n') ok = jlit(j, "null");
    else ok = jnum(j);
    j->depth--;
    return ok;
}
static int json_valid(const char *s, size_t n) { Js j = {s, s + n, 0}; if (!jval(&j)) return 0; ws(&j); return j.p == j.e; }

static char *slurp(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb"); if (!f) return NULL;
    size_t cap = 1 << 16, len = 0; char *b = malloc(cap + 1);
    for (;;) { size_t r = fread(b + len, 1, cap - len, f); len += r; if (len < cap) break; cap *= 2; b = realloc(b, cap + 1); }
    fclose(f); b[len] = 0; if (n) *n = len; return b;
}
static size_t count_char(const char *s, size_t n, char c) { size_t k = 0; for (size_t i = 0; i < n; i++) k += s[i] == c; return k; }
static uint64_t fnv(const char *s) { uint64_t h = 1469598103934665603ull; for (; *s; s++) { h ^= (unsigned char)*s; h *= 1099511628211ull; } return h; }
static int fid(const char *name) { for (int i = 0; i < G7PF_N; i++) if (!strcmp(g7perf_def[i].name, name)) return i; return -1; }

/* the n-th (0-based) comma separated cell of a line */
static void cell(const char *line, int idx, char *out, size_t cap) {
    const char *p = line;
    for (int i = 0; i < idx; i++) { p = strchr(p, ','); if (!p) { out[0] = 0; return; } p++; }
    size_t k = 0; while (p[k] && p[k] != ',' && p[k] != '\n' && k + 1 < cap) { out[k] = p[k]; k++; }
    out[k] = 0;
}
static int col_of(const char *hdr, const char *name) {
    char c[128];
    for (int i = 0; i < 1000; i++) { cell(hdr, i, c, sizeof c); if (!c[0]) return -1; if (!strcmp(c, name)) return i; }
    return -1;
}

static G7PerfSample mk(uint64_t base) {
    G7PerfSample s; g7perf_clear(&s);
    for (int i = 0; i < G7PF_N; i++) if (i % 3 != 1) g7perf_set(&s, i, base + (uint64_t)i * 7);   /* every third field missing */
    return s;
}

static char g_dir[256];
static void mkd(const char *tag) { snprintf(g_dir, sizeof g_dir, "/tmp/g7perf_%s_%d", tag, (int)getpid()); char c[300]; snprintf(c, sizeof c, "rm -rf %s", g_dir); if (system(c)) {} }
static void path(char *o, size_t cap, const char *leaf) { snprintf(o, cap, "%s/%s", g_dir, leaf); }

int main(void) {
    /* ---- 1. the header is fixed ---- */
    char hdr[G7PERF_BUF / 2];
    size_t hl = g7perf_csv_header(hdr, sizeof hdr);
    int ncum = 0; for (int i = 0; i < G7PF_N; i++) ncum += g7perf_def[i].cum;
    size_t ncols = 5 + (size_t)G7PF_N + (size_t)ncum;
    CHECK(hl > 0 && hdr[hl - 1] == '\n' && count_char(hdr, hl, '\n') == 1, "header is one line");
    CHECK(count_char(hdr, hl, ',') + 1 == ncols, "header has %zu columns (5 lead + %d fields + %d interval columns)", ncols, G7PF_N, ncum);
    CHECK(!strncmp(hdr, "schema,seq,final,elapsed_ms,interval_ms,vcpu_blocks_dispatched,vcpu_blocks_dispatched_d,vcpu_wfi_count,", 100), "header starts with the fixed lead columns and the first fields");
    /* pinned: any change of the column set or order must be a deliberate schema change (bump G7PERF_SCHEMA, update these values) */
    CHECK(G7PERF_SCHEMA == 2 && fnv(hdr) == 0x5f8fe6a4feb0838eull && G7PF_N == 191, "header hash %016llx fields %d is the pinned schema 2", (unsigned long long)fnv(hdr), G7PF_N);
    { /* schema 2 only APPENDED columns: the header up to the last schema-1 column, closed with the newline, is byte for byte the schema-1 header (hash pinned from before) */
      const char *cut = strstr(hdr, "frame_copy_narrow_d,"); char old1[G7PERF_BUF / 2];
      size_t n1 = cut ? (size_t)(cut - hdr) + strlen("frame_copy_narrow_d") : 0;
      memcpy(old1, hdr, n1); old1[n1] = '\n'; old1[n1 + 1] = 0;
      CHECK(cut && fnv(old1) == 0x40dfc451e2f83214ull && fid("frame_copy_narrow") == 136 && fid("gpu_submit_n") == 137, "the first 137 fields and their order are exactly the schema-1 header (old rows stay readable, new columns only at the end)"); }
    /* append-only (P1): the 137 fields of the first 4f2ef72 header keep their positions; the per-vCPU fields (4 x 8) come after them, and the eight fields of a vCPU are consecutive in the fixed order the runner relies on */
    CHECK(fid("frame_copy_narrow") == 136 && fid("vcpu0_run_cpu_ns") == 159 && fid("vcpu3_tlbi_sync_ns") == 190, "per-vCPU fields are appended after the 137 earlier fields");
    { static const char *sfx[8] = {"run_cpu_ns", "blocks", "wfi_count", "wfi_ns", "devlock_waits", "devlock_wait_ns", "tlbi_sync_count", "tlbi_sync_ns"}; int bad = 0;
      for (int c = 0; c < G7PERF_MAXCPU; c++) for (int k = 0; k < 8; k++) { char nm[64]; snprintf(nm, sizeof nm, "vcpu%d_%s", c, sfx[k]); if (fid(nm) != fid("vcpu0_run_cpu_ns") + c * 8 + k) bad++; }
      CHECK(!bad, "vcpuN fields are consecutive in the order the runner fills them"); }
    CHECK(fid("net_tx_bytes") >= 0 && fid("net_rx_bytes") >= 0 && g7perf_def[fid("net_tx_bytes")].cum && g7perf_def[fid("net_rx_bytes")].cum && !strcmp(g7perf_def[fid("net_rx_bytes")].unit, "bytes"), "net bytes are cumulative byte counters (the _d column is the bytes of the interval)");
    CHECK(fid("wb_saving_predicted_ppm") >= 0 && g7perf_def[fid("wb_saving_predicted_ppm")].kind == 'p', "the predicted saving is marked predicted");
    CHECK(g7perf_def[fid("wb_saving_actual_ppm")].kind == 'm' && g7perf_def[fid("disk_root_guest_requests")].kind == 'c' && g7perf_def[fid("mem_rss_kb")].kind == 'm', "kinds: actual saving / counter / measured");
    { int bad = 0; for (int i = 0; i < G7PF_N; i++) { if (!g7perf_def[i].name[0] || !g7perf_def[i].unit[0] || (g7perf_def[i].kind != 'c' && g7perf_def[i].kind != 'm' && g7perf_def[i].kind != 'p')) bad++; for (int j = 0; j < i; j++) if (!strcmp(g7perf_def[i].name, g7perf_def[j].name)) bad++; }
      CHECK(!bad, "every field has a name, a unit, one of three kinds, and a unique name"); }
    CHECK(fid("disk_root_guest_requests") >= 0 && fid("disk_root_guest_segments") >= 0 && fid("disk_root_host_syscalls") >= 0 && fid("disk_root_disk_write_calls") >= 0, "guest requests / guest segments / host syscalls / disk write calls are separate fields");

    /* ---- 2. rows: empty for missing, deltas ---- */
    G7PerfSample a = mk(1000), b = mk(5000);
    b.v[fid("vcpu_wfi_count")] = 3;   /* went backwards (1000 + 7*2 = 1014 -> 3) */
    b.has[fid("vcpu_wfi_ns")] = 0;    /* missing now */
    char row[G7PERF_BUF], col[64];
    size_t rl = g7perf_csv_row(row, sizeof row, 1, 0, 10000, 10000, &b, &a);
    CHECK(rl > 0 && row[rl - 1] == '\n' && count_char(row, rl, ',') + 1 == ncols, "a row has exactly the header's column count");
    int c_blk = col_of(hdr, "vcpu_blocks_dispatched"), c_blkd = col_of(hdr, "vcpu_blocks_dispatched_d"), c_wc = col_of(hdr, "vcpu_wfi_count_d"), c_wn = col_of(hdr, "vcpu_wfi_ns"), c_wnd = col_of(hdr, "vcpu_wfi_ns_d");
    cell(row, c_blk, col, sizeof col); CHECK(!strcmp(col, "5000"), "value column = the reading (%s)", col);
    cell(row, c_blkd, col, sizeof col); CHECK(!strcmp(col, "4000"), "interval column = this - previous (%s)", col);
    cell(row, c_wc, col, sizeof col); CHECK(col[0] == 0, "a counter that went backwards gives an EMPTY interval, not a wrapped number");
    cell(row, c_wn, col, sizeof col); CHECK(col[0] == 0, "a missing value is an empty cell, not 0");
    cell(row, c_wnd, col, sizeof col); CHECK(col[0] == 0, "no interval when the current read is missing");
    cell(row, 1, col, sizeof col); CHECK(!strcmp(col, "1"), "seq");
    rl = g7perf_csv_row(row, sizeof row, 0, 0, 0, 0, &a, NULL);
    cell(row, col_of(hdr, "vcpu_blocks_dispatched_d"), col, sizeof col); CHECK(col[0] == 0, "first row has no interval values");
    { int nonempty = 0; for (int i = 0; i < G7PF_N; i++) if (a.has[i]) nonempty++; int cnt = 0; char cc[64]; for (size_t i = 5; i < ncols; i++) { cell(row, (int)i, cc, sizeof cc); if (cc[0]) cnt++; } CHECK(cnt == nonempty, "first row: exactly the %d available fields are filled (%d cells)", nonempty, cnt); }

    /* ---- 3. derived write-back saving: actual vs PREDICTED ---- */
    G7PerfSample w; g7perf_clear(&w);
    g7perf_set(&w, G7PF_wb_full_equiv_bytes, 1000000); g7perf_set(&w, G7PF_wb_actual_bytes, 250000); g7perf_set(&w, G7PF_wb_dirty_mode, 1); g7perf_derive(&w);
    CHECK(w.has[G7PF_wb_saving_actual_ppm] && w.v[G7PF_wb_saving_actual_ppm] == 750000 && !w.has[G7PF_wb_saving_predicted_ppm], "mode 1: actual saving = 1 - 250000/1000000 = 750000 ppm, nothing predicted");
    g7perf_clear(&w); g7perf_set(&w, G7PF_wb_full_equiv_bytes, 1000000); g7perf_set(&w, G7PF_wb_actual_bytes, 1000000); g7perf_set(&w, G7PF_wb_predicted_bytes, 400000); g7perf_set(&w, G7PF_wb_dirty_mode, 2); g7perf_derive(&w);
    CHECK(w.v[G7PF_wb_saving_actual_ppm] == 0 && w.has[G7PF_wb_saving_actual_ppm] && w.has[G7PF_wb_saving_predicted_ppm] && w.v[G7PF_wb_saving_predicted_ppm] == 600000, "mode 2: the ACTUAL saving is 0 (everything is copied), the PREDICTED one 600000 ppm");
    g7perf_clear(&w); g7perf_set(&w, G7PF_wb_full_equiv_bytes, 1000000); g7perf_set(&w, G7PF_wb_actual_bytes, 1000000); g7perf_set(&w, G7PF_wb_predicted_bytes, 400000); g7perf_set(&w, G7PF_wb_dirty_mode, 0); g7perf_derive(&w);
    CHECK(!w.has[G7PF_wb_saving_predicted_ppm], "a prediction is never reported outside mode 2");
    g7perf_clear(&w); g7perf_set(&w, G7PF_wb_actual_bytes, 5); g7perf_derive(&w);
    CHECK(!w.has[G7PF_wb_saving_actual_ppm], "no full-equivalent bytes: no saving");
    g7perf_clear(&w); g7perf_set(&w, G7PF_wb_full_equiv_bytes, 100); g7perf_set(&w, G7PF_wb_actual_bytes, 200); g7perf_derive(&w);
    CHECK(!w.has[G7PF_wb_saving_actual_ppm], "actual > full is inconsistent: no saving is made up");
    g7perf_clear(&w); g7perf_set(&w, G7PF_wb_full_equiv_bytes, UINT64_MAX); g7perf_set(&w, G7PF_wb_actual_bytes, UINT64_MAX / 2); g7perf_derive(&w);
    CHECK(w.has[G7PF_wb_saving_actual_ppm] && w.v[G7PF_wb_saving_actual_ppm] >= 499999 && w.v[G7PF_wb_saving_actual_ppm] <= 500001, "64-bit byte counts do not overflow the ppm arithmetic");

    /* ---- 3a. interval policy vectors (docs/perf-contract.md "decrease policy") ---- */
    { const int f = fid("vcpu_blocks_dispatched"), fn = fid("vcpu_wfi_count");
      struct { int ph, cur_has, prev_has; uint64_t pv, cv; int want_d; uint64_t d; int want_disc; const char *what; } V[] = {
        {0, 1, 1, 100, 150, 1, 50, 0, "normal increase 100 -> 150: interval 50"},
        {1, 1, 1, 150, 150, 1, 0, 0, "no change 150 -> 150: interval 0 (a real zero)"},
        {2, 1, 1, 150, 20, 0, 0, 1, "decrease 150 -> 20 in one run: empty interval, counted as a discontinuity"},
        {3, 0, 1, 150, 0, 0, 0, 0, "150 -> missing: empty interval, not a discontinuity"},
        {4, 1, 0, 0, 150, 0, 0, 0, "missing -> 150: first valid read is a baseline, empty interval"},
        {5, 1, 1, 0xFFFFFFFFFFFFFFF0ull, 5, 0, 0, 1, "near-max -> small (wrap not supported): empty interval, no huge underflow value"},
        {6, 1, 1, 0, 0, 1, 0, 0, "0 -> 0: interval 0"},
      };
      for (size_t k = 0; k < sizeof V / sizeof V[0]; k++) {
          G7PerfSample a = mk(0), b = mk(0);
          a.has[f] = (uint8_t)V[k].prev_has; a.v[f] = V[k].pv; b.has[f] = (uint8_t)V[k].cur_has; b.v[f] = V[k].cv;
          a.has[fn] = b.has[fn] = 0;
          uint64_t d = 12345; int got = g7perf_delta(&b, &a, f, &d);
          int disc = g7perf_discontinuities(&b, &a);
          CHECK(got == V[k].want_d && (!got || d == V[k].d) && disc == V[k].want_disc, "vector %d: %s", V[k].ph, V[k].what);
      }
      { /* a series across a discontinuity: 100 -> 150 -> 20 -> 35 -> 50 gives 50, empty, 15, 15 (the sample after the drop IS the new baseline, because every interval is against the previous read) */
        const uint64_t ser[] = {100, 150, 20, 35, 50}; const int want_ok[] = {1, 0, 1, 1}; const uint64_t want_d[] = {50, 0, 15, 15}; int okall = 1;
        for (int k = 1; k < 5; k++) { G7PerfSample a = mk(0), b = mk(0); a.has[fn] = b.has[fn] = 0; a.v[f] = ser[k - 1]; b.v[f] = ser[k]; uint64_t d = 0; int got = g7perf_delta(&b, &a, f, &d);
            if (got != want_ok[k - 1] || (got && d != want_d[k - 1])) okall = 0; }
        CHECK(okall, "series 100,150,20,35,50 -> 50, empty, 15, 15 (new baseline applied after the discontinuity)"); }
      G7PerfSample a = mk(0), b = mk(0);
      CHECK(g7perf_discontinuities(&b, NULL) == 0 && g7perf_discontinuities(NULL, &a) == 0, "no previous sample (first row after a VM restart = a new process): no discontinuity, empty intervals");
      /* a restart is a new G7Perf with have_prev == 0: the first row has no interval cells at all (checked in section 3: "first row has no interval values") */
    }
    /* ---- 3b. the GPU library snapshot -> sample (host/g7_perf.h g7perf_set_lagfx) ---- */
    { HvPvgLagfxPerf lp; memset(&lp, 0, sizeof lp);
      G7PerfSample g; g7perf_clear(&g); g7perf_set_lagfx(&g, &lp);
      int any = 0; for (int i = 0; i < G7PF_N; i++) any += g.has[i];
      CHECK(any == 0, "a snapshot with no valid group sets NO field (empty / null, not 0)");
      g7perf_clear(&g); g7perf_set_lagfx(&g, NULL); any = 0; for (int i = 0; i < G7PF_N; i++) any += g.has[i];
      CHECK(any == 0, "no snapshot (no lagfx build / older library): every gpu_* and wb_* field stays unset");
      lp.have_hold = 1; lp.drain_n = 10; lp.drain_ns = 1000; lp.submit_n = 4; lp.submit_ns = 50; lp.fence_wait_ns = 300; lp.finish_ns = 200; lp.f_wb_ns = 120; lp.f_hook_ns = 5; lp.f_free_ns = 9;
      for (int i = 0; i < 8; i++) lp.sub_ns[i] = (uint64_t)(10 + i);   /* sum 108 */
      lp.pipe_create_n = 3; lp.pipe_fail_n = 1;
      g7perf_clear(&g); g7perf_set_lagfx(&g, &lp);
      CHECK(g.has[G7PF_gpu_drain_n] && g.v[G7PF_gpu_drain_n] == 10 && g.v[G7PF_gpu_drain_ns] == 1000 && g.v[G7PF_gpu_submit_n] == 4 && g.v[G7PF_gpu_phase_submit_ns] == 50, "hold group: drain / submit counts and ns");
      CHECK(g.v[G7PF_gpu_fence_wait_ns] == 300 && g.v[G7PF_gpu_phase_wait_ns] == 300 && g.v[G7PF_gpu_phase_finish_ns] == 200 && g.v[G7PF_gpu_phase_wb_ns] == 120 && g.v[G7PF_gpu_phase_free_ns] == 9, "fence wait and finish / wb / free phases");
      CHECK(g.v[G7PF_gpu_sub_decode_ns] == 10 && g.v[G7PF_gpu_sub_exec_end_ns] == 17 && g.has[G7PF_gpu_sub_other_ns] && g.v[G7PF_gpu_sub_other_ns] == 1000 - 108, "sub-phases in order, other = drain - sum");
      CHECK(g.v[G7PF_gpu_pipe_create_n] == 3 && g.v[G7PF_gpu_pipe_fail_n] == 1, "pipeline create / fail counts");
      CHECK(!g.has[G7PF_wb_count] && !g.has[G7PF_wb_dirty_mode] && !g.has[G7PF_gpu_fb_created] && !g.has[G7PF_wb_predicted_bytes], "groups the library did not flag (wb, framebuffer) stay unset");
      lp.sub_ns[0] = 2000; g7perf_clear(&g); g7perf_set_lagfx(&g, &lp);
      CHECK(!g.has[G7PF_gpu_sub_other_ns] && g.has[G7PF_gpu_sub_decode_ns], "sum of sub-phases > drain (a drain was running between the reads): no 'other' is made up");
      lp.sub_ns[0] = 10;
      /* write-back: mode 1 = actual rows and a real saving; mode 2 = predicted only, actual saving 0 */
      lp.have_wb = lp.have_wb_mode = lp.have_wb_rows = 1; lp.wb_count = 7; lp.wb_actual_bytes = 250000; lp.wb_full_equiv_bytes = 1000000; lp.wb_ns = 55; lp.wb_dirty_mode = 1; lp.wb_rows_full_equiv = 700; lp.wb_rows_target = 200;
      g7perf_clear(&g); g7perf_set_lagfx(&g, &lp);
      CHECK(g.v[G7PF_wb_count] == 7 && g.v[G7PF_wb_dirty_mode] == 1 && g.v[G7PF_wb_saving_actual_ppm] == 750000 && g.has[G7PF_wb_rows_target_actual] && g.v[G7PF_wb_rows_target_actual] == 200 && g.v[G7PF_wb_rows_full_equiv] == 700, "mode 1: actual rows and actual saving 750000 ppm");
      CHECK(!g.has[G7PF_wb_rows_target_predicted] && !g.has[G7PF_wb_predicted_bytes] && !g.has[G7PF_wb_saving_predicted_ppm], "mode 1: nothing is predicted");
      lp.wb_dirty_mode = 2; lp.wb_actual_bytes = 1000000; lp.have_wb_predicted = 1; lp.wb_predicted_bytes = 400000;
      g7perf_clear(&g); g7perf_set_lagfx(&g, &lp);
      CHECK(g.v[G7PF_wb_saving_actual_ppm] == 0 && g.has[G7PF_wb_saving_predicted_ppm] && g.v[G7PF_wb_saving_predicted_ppm] == 600000 && g.has[G7PF_wb_rows_target_predicted] && !g.has[G7PF_wb_rows_target_actual], "mode 2: actual saving 0, predicted 600000 ppm, the target rows are PREDICTED rows only");
      CHECK(g7perf_def[G7PF_wb_rows_target_predicted].kind == 'p' && g7perf_def[G7PF_wb_predicted_bytes].kind == 'p' && g7perf_def[G7PF_wb_rows_target_actual].kind == 'c', "kinds: predicted fields are 'predicted', the mode-1 rows a counter");
      lp.have_wb_predicted = 0; g7perf_clear(&g); g7perf_set_lagfx(&g, &lp);
      CHECK(!g.has[G7PF_wb_predicted_bytes] && !g.has[G7PF_wb_rows_target_predicted], "mode 2 without the library's predicted flag: no prediction is reported");
      lp.have_fb = 1; lp.fb_created = 5; lp.fb_reuse_hits = 90; lp.fb_full = 0; g7perf_clear(&g); g7perf_set_lagfx(&g, &lp);
      CHECK(g.v[G7PF_gpu_fb_created] == 5 && g.v[G7PF_gpu_fb_reuse_hits] == 90 && g.has[G7PF_gpu_fb_full] && g.v[G7PF_gpu_fb_full] == 0, "framebuffer cache counters (a real 0 is a value when the group is valid)");
      /* a row: interval = this window, from cumulative counters */
      G7PerfSample g2 = g; g2.v[G7PF_gpu_drain_n] = 25; char r2[G7PERF_BUF], c2[64];
      size_t r2l = g7perf_csv_row(r2, sizeof r2, 2, 0, 20000, 10000, &g2, &g); (void)r2l;
      cell(r2, col_of(hdr, "gpu_drain_n_d"), c2, sizeof c2); CHECK(!strcmp(c2, "15"), "gpu_drain_n_d = counter difference of the window (%s)", c2);
    }

    /* ---- 4. JSON ---- */
    static char js[G7PERF_BUF];
    G7PerfMeta mt = {3, 0, NULL, 30000, 10000, 1700000000000ull, 4242, 0};
    size_t jl = g7perf_json(js, sizeof js, &mt, &b, &a);
    CHECK(jl > 0 && json_valid(js, jl), "summary is valid JSON (%zu bytes)", jl);
    CHECK(strstr(js, "\"final\": false") && strstr(js, "\"stop_kind\": null"), "not final: final=false, stop_kind=null");
    { char *p = strstr(js, "\"vcpu_wfi_ns\""); CHECK(p && strstr(p, "\"value\": null") && strstr(p, "\"value\": null") < strstr(p, "}") && strstr(p, "\"reason\":") && strstr(p, "\"reason\":") < strstr(p, "}"), "an unavailable field is value null with a reason"); }
    { char *p = strstr(js, "\"vcpu_blocks_dispatched\""); CHECK(p && strstr(p, "\"value\": 5000") && strstr(p, "\"interval\": 4000") && strstr(p, "\"kind\": \"counter\""), "counter: value, interval and kind"); }
    { char *p = strstr(js, "\"wb_saving_predicted_ppm\""); CHECK(p && strstr(p, "\"kind\": \"predicted\""), "predicted kind is stated in the JSON"); }
    { G7PerfSample e; g7perf_clear(&e); mt.final = 1; mt.stop_kind = "time-limit \"x\"\\"; jl = g7perf_json(js, sizeof js, &mt, &e, NULL);
      CHECK(jl > 0 && json_valid(js, jl) && strstr(js, "\"final\": true") && strstr(js, "\"stop_kind\": \"time-limit \\\"x\\\"\\\\\""), "an all-null sample with an awkward stop_kind is still valid JSON, escaped");
      int nulls = 0; for (const char *q = js; (q = strstr(q, "\"value\": null")); q++) nulls++; CHECK(nulls == G7PF_N, "all %d fields are null in an empty sample (not 0)", G7PF_N);
      CHECK(!strstr(js, "\"value\": 0"), "an empty sample contains no 0 value"); }

    /* ---- 5. files: open, header once, append, atomic rewrite, no leftovers ---- */
    mkd("a");
    char nested[300]; snprintf(nested, sizeof nested, "%s/deep/er", g_dir);
    G7Perf p; int rc = g7perf_open(&p, nested, 1000, 1700000000000ull);
    CHECK(rc == 0 && p.on, "open creates the nested folder (rc %d errno %d)", rc, rc ? errno : 0);
    for (int i = 0; i < 3; i++) { G7PerfSample s = mk(100 * (uint64_t)(i + 1)); rc = g7perf_tick(&p, 1000 + 10000 * (uint64_t)(i + 1), &s, i == 2, i == 2 ? "requested-quit" : NULL); if (rc) break; }
    CHECK(rc == 0, "three ticks written");
    g7perf_close(&p);
    { char f[400], jf[400], tf[400]; snprintf(f, sizeof f, "%s/g7_perf.csv", nested); snprintf(jf, sizeof jf, "%s/g7_perf_summary.json", nested); snprintf(tf, sizeof tf, "%s/g7_perf_summary.json.tmp", nested);
      size_t n; char *t = slurp(f, &n);
      CHECK(t && count_char(t, n, '\n') == 4 && !strncmp(t, hdr, hl), "CSV: header + 3 rows, header first");
      CHECK(t && !strncmp(strchr(strchr(t, '\n') + 1, '\n') - 0, "\n", 1), "(row boundary)");
      char *l2 = t ? strchr(t, '\n') + 1 : NULL; char *l3 = l2 ? strchr(l2, '\n') + 1 : NULL; char *l4 = l3 ? strchr(l3, '\n') + 1 : NULL;
      CHECK(l2 && !strncmp(l2, "2,0,0,10000,10000,", 18) && l3 && !strncmp(l3, "2,1,0,20000,10000,", 18) && l4 && !strncmp(l4, "2,2,1,30000,10000,", 18) , "rows: seq 0,1,2; final only on the last; elapsed/interval in ms");
      free(t);
      char *j = slurp(jf, &n); CHECK(j && json_valid(j, n) && strstr(j, "\"seq\": 2") && strstr(j, "\"final\": true") && strstr(j, "\"stop_kind\": \"requested-quit\""), "JSON holds the last (final) sample");
      free(j);
      CHECK(access(tf, F_OK) != 0, "no .tmp file is left behind"); }
    /* reopen: same header -> appended, not rewritten */
    rc = g7perf_open(&p, nested, 2000, 1700000100000ull);
    { G7PerfSample s = mk(1); g7perf_tick(&p, 2000, &s, 0, NULL); } g7perf_close(&p);
    { char f[400]; snprintf(f, sizeof f, "%s/g7_perf.csv", nested); size_t n; char *t = slurp(f, &n);
      size_t hdrs = 0; for (const char *q = t; (q = strstr(q, "schema,seq,")); q++) hdrs++;
      CHECK(rc == 0 && count_char(t, n, 10) == 5 && hdrs == 1, "reopen with the same header appends one row and does not repeat the header"); free(t); }
    /* another header: moved aside, never deleted */
    { char f[400]; snprintf(f, sizeof f, "%s/g7_perf.csv", nested); FILE *o = fopen(f, "wb"); fputs("old,columns\n1,2\n", o); fclose(o); }
    rc = g7perf_open(&p, nested, 3000, 1700000200000ull); g7perf_close(&p);
    { char f[400], old[480]; snprintf(f, sizeof f, "%s/g7_perf.csv", nested); snprintf(old, sizeof old, "%s/g7_perf.1700000200.old.csv", nested); size_t n, n2; char *t = slurp(f, &n), *u = slurp(old, &n2);
      CHECK(rc == 0 && t && !strncmp(t, hdr, hl) && u && !strcmp(u, "old,columns\n1,2\n"), "an older file with another header is moved aside intact, a fresh one starts with the current header"); free(t); free(u); }
    { G7Perf q; char bad[700]; snprintf(bad, sizeof bad, "%s/g7_perf.csv/x", nested);
      CHECK(g7perf_open(&q, bad, 0, 0) != 0 && !q.on, "a folder that cannot be made returns an error and stays off"); CHECK(g7perf_tick(&q, 1, &a, 0, NULL) != 0, "a tick on an off object does nothing and says so"); }

    /* ---- 6. the rewrite is atomic for a concurrent reader ---- */
    mkd("b");
    { rc = g7perf_open(&p, g_dir, 0, 1); G7PerfSample s0 = mk(1); g7perf_tick(&p, 1, &s0, 0, NULL);
      pid_t w = fork();
      if (w == 0) { for (int i = 1; i < 3000; i++) { G7PerfSample s = mk((uint64_t)i * 11); if (i % 2) s.has[fid("mem_rss_kb")] = 0; g7perf_tick(&p, 1 + (uint64_t)i * 10, &s, 0, NULL); } _exit(0); }
      char jf[400]; path(jf, sizeof jf, "g7_perf_summary.json");
      int reads = 0, badj = 0, back = 0; long last = -1;
      for (;;) {
          size_t n; char *j = slurp(jf, &n);
          if (j) { reads++; if (!json_valid(j, n)) badj++; char *q = strstr(j, "\"seq\": "); long sq = q ? atol(q + 7) : -2; if (sq < last) back++; last = sq; free(j); }
          int st; if (waitpid(w, &st, WNOHANG) == w) break;
      }
      CHECK(reads > 20 && badj == 0 && back == 0, "a reader racing 3000 rewrites saw %d complete JSON files, %d broken, %d going back in seq", reads, badj, back);
      g7perf_close(&p); }

    /* ---- 7. kill the writer at random moments ---- */
    { int bad_json = 0, bad_csv = 0, trials = 12, ok_trials = 0; srand(12345);
      for (int t = 0; t < trials; t++) {
          mkd("k");
          pid_t w = fork();
          if (w == 0) { G7Perf q; if (g7perf_open(&q, g_dir, 0, 1)) _exit(3); for (int i = 0;; i++) { G7PerfSample s = mk((uint64_t)i); g7perf_tick(&q, (uint64_t)i * 10, &s, 0, NULL); } }
          char jf[400], cf[400]; path(jf, sizeof jf, "g7_perf_summary.json"); path(cf, sizeof cf, "g7_perf.csv");
          for (int k = 0; k < 2000 && access(jf, F_OK) != 0; k++) usleep(500);   /* the first complete JSON exists */
          usleep((useconds_t)(rand() % 20000));
          kill(w, SIGKILL); int st; waitpid(w, &st, 0);
          size_t n; char *j = slurp(jf, &n);
          if (!j || !json_valid(j, n)) bad_json++; else ok_trials++;
          free(j);
          char *c = slurp(cf, &n);
          if (!c || strncmp(c, hdr, hl)) bad_csv++;
          else { /* every complete line has the header's column count; a trailing line without '\n' (cut by the kill) is ignored */
              const char *line = c + hl; while (1) { const char *e = memchr(line, '\n', (size_t)(c + n - line)); if (!e) break; if (count_char(line, (size_t)(e - line), ',') + 1 != ncols) { bad_csv++; break; } line = e + 1; } }
          free(c);
      }
      CHECK(bad_json == 0 && ok_trials == trials, "SIGKILL at random moments (%d runs): the JSON on disk was complete and valid every time (%d bad)", trials, bad_json);
      CHECK(bad_csv == 0, "SIGKILL: the CSV keeps its header and every complete row has the full column count (%d bad)", bad_csv); }

    /* ---- per-thread CPU time from /proc/self/task (g7perf_thread_cpu_ns), against a fake tree ---- */
    { char root[64]; snprintf(root, sizeof root, "/tmp/g7perf_tt_%d", (int)getpid()); char c[1200];
      snprintf(c, sizeof c, "mkdir -p %s/101 %s/102 %s/103 %s/104 && printf '123456789 55 7\\n' > %s/101/schedstat && printf '0 0 0\\n' > %s/102/schedstat && printf 'junk\\n' > %s/103/schedstat && printf '8 (hv (vcpu) 1) S 1 1 1 0 -1 4194560 10 0 0 0 100 100 0 0 20 0 5 0 1 2 3\\n' > %s/103/stat", root, root, root, root, root, root, root, root);
      if (system(c)) {}
      uint64_t ns = 0;
      CHECK(g7perf_thread_cpu_ns(root, 101, &ns) && ns == 123456789ull, "schedstat: first field is the CPU ns (%llu)", (unsigned long long)ns);
      ns = 0; int r2 = g7perf_thread_cpu_ns(root, 102, &ns);   /* schedstat reads 0 0 0: a valid zero is a valid reading (the thread has not run) */
      CHECK(r2 && ns == 0, "a schedstat of 0 is a reading of 0 ns, not a fallback (%llu)", (unsigned long long)ns);
      ns = 0; int r3 = g7perf_thread_cpu_ns(root, 103, &ns); long hz = sysconf(_SC_CLK_TCK);
      CHECK(r3 && ns == (uint64_t)(200ull * 1000000000ull / (uint64_t)hz), "unparsable schedstat falls back to utime+stime of stat in clock ticks (%llu ns)", (unsigned long long)ns);
      ns = 99; CHECK(!g7perf_thread_cpu_ns(root, 104, &ns) && ns == 99, "no file: not available, value untouched");
      CHECK(!g7perf_thread_cpu_ns(root, 0, &ns) && !g7perf_thread_cpu_ns(root, -5, &ns) && !g7perf_thread_cpu_ns(root, 999, &ns), "tid 0 / negative / missing: not available");
      /* (103's comm is "hv (vcpu) 1": a ')' and spaces in it must not shift utime/stime; fields restart after the LAST ')') */
      snprintf(c, sizeof c, "rm -rf %s", root); if (system(c)) {} }
#if defined(__linux__)
    { /* the real kernel: this process's own main thread has run (we are using CPU) */
      uint64_t ns = 0; int ok = g7perf_thread_cpu_ns("/proc/self/task", (int)getpid(), &ns);
      volatile uint64_t x = 0; for (uint64_t i = 0; i < 20000000ull; i++) x += i;
      uint64_t ns2 = 0; int ok2 = g7perf_thread_cpu_ns("/proc/self/task", (int)getpid(), &ns2);
      CHECK(ok && ok2 && ns2 >= ns, "real /proc/self/task/<pid>: CPU time readable and monotonic (%llu -> %llu ns)", (unsigned long long)ns, (unsigned long long)ns2); }
#endif

    { char c[300]; snprintf(c, sizeof c, "rm -rf /tmp/g7perf_*_%d", (int)getpid()); if (system(c)) {} }
    printf(g_fail ? "G7PERF FAILED\n" : "G7PERF OK\n");
    return g_fail ? 1 : 0;
}

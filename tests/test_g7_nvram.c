/* host/g7_nvram.h: the S0 aux-traffic log (recognition of v3 entries, cap, dedup, summary) and the S1 pre-seed (only into a valid "3VVN" store, never otherwise). Linux, temporary files, no guest. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../core/machine.h"
#include "../host/disk.h"
/* integ7b T4 fault injection: the pre-seed's disk operations go through these (the shipped build uses hv_disk_write / hv_disk_flush / statvfs directly) */
static int t_wcount, t_fail_at = -1, t_fail_mode, t_persist, t_flush_fail, t_free_low;   /* mode 0: the write fails, 1: a SHORT write (half the bytes land, then it fails) */
static int t_write(HvDisk *d, uint64_t off, const void *buf, uint64_t len) {
    int n = ++t_wcount;
    if (t_fail_at >= 0 && (n == t_fail_at || (t_persist && n > t_fail_at))) { if (t_fail_mode == 1 && len > 1) (void)hv_disk_write(d, off, buf, len / 2); return -1; }
    return hv_disk_write(d, off, buf, len);
}
static int t_flush(HvDisk *d) { return t_flush_fail ? -1 : hv_disk_flush(d); }
#define G7NV_DISK_WRITE(d, off, buf, len) t_write((d), (off), (buf), (len))
#define G7NV_DISK_FLUSH(d) t_flush((d))
#define G7NV_FREE_BYTES(path) (t_free_low ? 0ull : 1ull << 40)
#include "../host/g7_nvram.h"

int hv_knob[HV_K_COUNT];
static int g_fail;
#define CHECK(c, ...) do { if (c) printf("PASS "); else { printf("FAIL "); g_fail++; } printf(__VA_ARGS__); printf("\n"); } while (0)

/* An independent builder (test side): store header + entries, rest 0xFF. */
static size_t put_entry(uint8_t *p, const char *name, const char *val, const uint8_t *guid, uint8_t state) {
    size_t nl = strlen(name) + 1, vl = strlen(val);
    p[0] = 0xAA; p[1] = 0x55; p[2] = state; p[3] = 0;
    memset(p + 4, 0, 4);
    uint32_t a = (uint32_t)nl, b = (uint32_t)vl;
    memcpy(p + 8, &a, 4); memcpy(p + 12, &b, 4);   /* little-endian host (x86/arm64) */
    memcpy(p + 16, guid, 16);
    uint32_t c = g7nv_crc32((const uint8_t *)val, vl);
    memcpy(p + 32, &c, 4);
    memcpy(p + 36, name, nl); memcpy(p + 36 + nl, val, vl);
    return 36 + nl + vl;
}
static void build_store(uint8_t *part, uint32_t gen, int with_autoboot_false) {
    memset(part, 0xFF, G7NV_PART);
    memcpy(part, "3VVN", 4);
    uint32_t sz = G7NV_PART, sys = 0x4000, com = 0x4000;
    memcpy(part + 4, &sz, 4); memcpy(part + 8, &gen, 4);
    part[12] = 0xFF; part[13] = 0xFF; part[14] = 1; part[15] = 0;
    memcpy(part + 16, &sys, 4); memcpy(part + 20, &com, 4);
    size_t at = 24;
    at += put_entry(part + at, "boot-args", "-v", g7nv_guid_common, 0x7F);
    if (with_autoboot_false) at += put_entry(part + at, "auto-boot", "false", g7nv_guid_system, 0x7F);
}
static int mkfile(char *path, uint64_t size) { int fd = open(path, O_CREAT | O_RDWR | O_TRUNC, 0600); if (fd < 0) return -1; int r = ftruncate(fd, (off_t)size); close(fd); return r; }
static unsigned long fsum(const char *path) { FILE *f = fopen(path, "rb"); unsigned long h = 1469598103u; int c; while ((c = fgetc(f)) != EOF) h = (h ^ (unsigned)c) * 16777619u; fclose(f); return h; }
static char *slurp(FILE *f) { fflush(f); long n = ftell(f); rewind(f); char *b = calloc(1, (size_t)n + 1); if (fread(b, 1, (size_t)n, f) != (size_t)n) b[0] = 0; return b; }
static int count_str(const char *h, const char *n) { int c = 0; for (const char *p = h; (p = strstr(p, n)); p++) c++; return c; }

int main(void) {
    CHECK(g7nv_crc32((const uint8_t *)"123456789", 9) == 0xCBF43926u, "crc32 test vector");

    /* spec parsing */
    G7NvSeed it[G7NV_SEED_MAX]; char err[96] = "";
    CHECK(g7nv_parse_spec(NULL, it, 4, err, sizeof err) == 0 && g7nv_parse_spec("", it, 4, err, sizeof err) == 0 && g7nv_parse_spec("0", it, 4, err, sizeof err) == 0 && g7nv_parse_spec("off", it, 4, err, sizeof err) == 0, "empty/0/off = nothing requested");
    CHECK(g7nv_parse_spec("1", it, 4, err, sizeof err) == 1 && !strcmp(it[0].name, "auto-boot") && it[0].vlen == 4 && !memcmp(it[0].val, "true", 4), "\"1\" = auto-boot=true only");
    CHECK(g7nv_parse_spec("auto-boot=true;boot-volume=AAAA:BBBB:CCCC", it, 4, err, sizeof err) == 2 && !strcmp(it[1].name, "boot-volume") && it[1].vlen == 14, "boot-volume only from an explicit string (value kept verbatim)");
    CHECK(g7nv_parse_spec("auto-boot=true\nboot-args=-v", it, 4, err, sizeof err) == 2, "newline separator");
    CHECK(g7nv_parse_spec("boot-volume", it, 4, err, sizeof err) == -1, "name without a value is refused (no default boot-volume)");
    CHECK(g7nv_parse_spec("a=1;a=2", it, 4, err, sizeof err) == -1 && g7nv_parse_spec("a b=1", it, 4, err, sizeof err) == -1 && g7nv_parse_spec("a=\x01", it, 4, err, sizeof err) == -1, "duplicate, bad name, non-printable value refused");
    char sp[64];
    CHECK(!g7nv_spec_source(NULL, NULL, NULL, sp, sizeof sp), "default: nothing requested");
    CHECK(g7nv_spec_source("0", "1", "1", sp, sizeof sp) && !strcmp(sp, "0"), "an environment value wins, even when it says off");
    CHECK(g7nv_spec_source(NULL, "1", "x", sp, sizeof sp) && !strcmp(sp, "1") && g7nv_spec_source(NULL, NULL, "auto-boot=true", sp, sizeof sp) && !strcmp(sp, "auto-boot=true"), "HENGE_ env, then marker file");

    /* S0: recognition, dedup, summary */
    char dir[] = "/tmp/g7nv-XXXXXX"; if (!mkdtemp(dir)) return 2;
    uint8_t *part = malloc(G7NV_PART); build_store(part, 5, 1);
    FILE *lg = tmpfile(); G7Nv nv; g7nv_init(&nv, lg, 1);
    g7nv_trace(&nv, HV_DISK_TRACE_WRITE, 0x40000, part, G7NV_PART, 0);
    g7nv_trace(&nv, HV_DISK_TRACE_WRITE, 0x40000, part, G7NV_PART, 0);   /* the same bytes again: entries are deduplicated, the op line is not */
    g7nv_trace(&nv, HV_DISK_TRACE_FLUSH, 0, NULL, 0, 0);
    g7nv_trace(&nv, HV_DISK_TRACE_READ, 0x40000, part, 512, 0);
    g7nv_summary(&nv); g7nv_summary(&nv);
    char *txt = slurp(lg);
    CHECK(strstr(txt, "set name=auto-boot guid=system state=0x7f size=5 val32=66616c7365 txt=\"false\""), "write of the store: auto-boot=false with the system GUID recognised");
    CHECK(strstr(txt, "set name=boot-args guid=common") != NULL, "boot-args with the common GUID");
    CHECK(count_str(txt, "set name=auto-boot") == 1, "second identical write: entry line not repeated (dedup)");
    CHECK(strstr(txt, "store-header aux_off=0x40000 size=65536 generation=5") != NULL, "store header seen");
    CHECK(strstr(txt, "F aux flush rc=0") != NULL && strstr(txt, " W aux_off=0x40000 len=65536 rc=0 head32=33") != NULL, "flush and write op lines (head32 starts with '3VVN' = 33 56 56 4e)");
    CHECK(count_str(txt, "g7-nvram: summary") == 1 && strstr(txt, "auto-boot=last:get/state=0x7f/size=5/guid=system") && strstr(txt, "boot-volume=never-seen"), "exactly one summary line; auto-boot tracked, boot-volume never seen");
    CHECK(strstr(txt, "aux_writes=2 (131072 B, failed 0) aux_flushes=1") != NULL, "summary counters");
    free(txt); fclose(lg);

    /* delete state and a cut-off request */
    uint8_t one[256]; size_t el = put_entry(one, "boot-volume", "X:Y", g7nv_guid_system, 0x7C);
    lg = tmpfile(); g7nv_init(&nv, lg, 1);
    g7nv_trace(&nv, HV_DISK_TRACE_WRITE, 0x1000, one, el, 0);
    g7nv_trace(&nv, HV_DISK_TRACE_WRITE, 0x2000, part + 24 + 48, 48, 0);   /* auto-boot entry cut after 2 of its 5 value bytes: shown as cut off (system GUID known) */
    txt = slurp(lg);
    CHECK(strstr(txt, "delete name=boot-volume guid=system state=0x7c"), "state 0x7c = delete");
    CHECK(strstr(txt, "cut off by the request end") != NULL, "cut-off entry with a known GUID is shown as cut off");
    free(txt); fclose(lg);
    one[el - 1] ^= 1;   /* corrupt the value: CRC mismatch */
    lg = tmpfile(); g7nv_init(&nv, lg, 1);
    g7nv_trace(&nv, HV_DISK_TRACE_WRITE, 0x1000, one, el, 0);
    txt = slurp(lg); CHECK(!strstr(txt, "name=boot-volume"), "an entry with a wrong CRC is not reported"); free(txt); fclose(lg);

    /* cap */
    lg = tmpfile(); g7nv_init(&nv, lg, 1);
    for (int i = 0; i < 1000; i++) { uint8_t b[512]; memset(b, i, sizeof b); g7nv_trace(&nv, HV_DISK_TRACE_WRITE, (uint64_t)i * 512, b, sizeof b, 0); }
    txt = slurp(lg);
    CHECK(count_str(txt, "g7-nvram: n=") <= G7NV_LINE_CAP && count_str(txt, "g7-nvram: n=") == G7NV_OP_LINES, "1000 plain writes: capped (%d op lines)", count_str(txt, "g7-nvram: n="));
    g7nv_summary(&nv); free(txt); txt = slurp(lg);
    CHECK(strstr(txt, "aux_writes=1000") && strstr(txt, "suppressed=900"), "summary counts all writes and the suppressed lines"); free(txt); fclose(lg);
    lg = tmpfile(); g7nv_init(&nv, lg, 0); g7nv_trace(&nv, HV_DISK_TRACE_WRITE, 0, part, 512, 0); txt = slurp(lg); CHECK(!*txt, "log off: nothing printed by the observer"); free(txt); fclose(lg);

    /* observer wired through hv_disk (same path as bdif and virtio-blk) */
    char aux[200]; snprintf(aux, sizeof aux, "%s/aux.img", dir);
    uint64_t hidden = 16384, vis = 4u << 20;
    CHECK(mkfile(aux, hidden + vis) == 0, "aux file");
    HvDisk d; CHECK(hv_disk_open(&d, aux, hidden, 0) == 0, "open aux with the hidden offset");
    lg = tmpfile(); g7nv_init(&nv, lg, 1); hv_disk_set_trace(&d, g7nv_trace, &nv);
    CHECK(hv_disk_write(&d, 0x30000, part, G7NV_PART) == 0, "write through hv_disk");
    uint8_t *rb = malloc(G7NV_PART); CHECK(hv_disk_read(&d, 0x30000, rb, G7NV_PART) == 0 && !memcmp(rb, part, G7NV_PART), "read back unchanged (observer is read-only)");
    hv_disk_flush(&d);
    txt = slurp(lg); CHECK(strstr(txt, "W aux_off=0x30000") && strstr(txt, "R store-header aux_off=0x30000") && strstr(txt, "F aux flush"), "observer saw write, read and flush"); free(txt); fclose(lg);
    hv_disk_set_trace(&d, NULL, NULL);

    /* S1: no store -> nothing written */
    hv_disk_close(&d);
    unsigned long before = fsum(aux);
    hv_disk_open(&d, aux, hidden, 0);
    FILE *plg = tmpfile();
    mkfile(aux, hidden + vis);   /* all zeros again */
    before = fsum(aux);
    G7NvSeedResult r = g7nv_preseed(&d, (G7NvSeed[]){{"auto-boot", "true", 4}}, 1, plg);
    txt = slurp(plg);
    CHECK(!r.store_found && r.seeded == 0 && fsum(aux) == before && strstr(txt, "NO valid v3 \"3VVN\" store") && strstr(txt, "NOTHING WRITTEN"), "no store: nothing written, file unchanged, said so"); free(txt); fclose(plg);

    /* a bare "3VVN" without a consistent entry chain is not a store */
    uint8_t junk[512]; memset(junk, 0xAA, sizeof junk); memcpy(junk, "3VVN", 4); junk[14] = 1; uint32_t s64k = G7NV_PART; memcpy(junk + 4, &s64k, 4);
    hv_disk_write(&d, 0x10000, junk, sizeof junk); before = fsum(aux);
    plg = tmpfile(); r = g7nv_preseed(&d, (G7NvSeed[]){{"auto-boot", "true", 4}}, 1, plg); txt = slurp(plg);
    CHECK(!r.store_found && fsum(aux) == before, "a lookalike header with garbage entries is rejected"); free(txt); fclose(plg);

    /* S1: with a store (two banks, the newer one is generation 7) */
    hv_disk_close(&d); mkfile(aux, hidden + vis); hv_disk_open(&d, aux, hidden, 0);
    build_store(part, 6, 1); hv_disk_write(&d, 0x20000, part, G7NV_PART);
    build_store(part, 7, 1); hv_disk_write(&d, 0x30000, part, G7NV_PART);
    plg = tmpfile();
    r = g7nv_preseed(&d, (G7NvSeed[]){{"auto-boot", "true", 4}, {"boot-volume", "AAAA:BBBB", 9}}, 2, plg);
    txt = slurp(plg);
    CHECK(r.store_found && r.store_off == 0x30000 && r.generation == 7 && r.seeded == 2, "newest bank (generation 7) chosen, 2 variables seeded: %s", r.seeded == 2 ? "ok" : txt);
    CHECK(strstr(txt, "auto-boot=true written (guid=system") && strstr(txt, "boot-volume=AAAA:BBBB written (guid=common") && strstr(txt, "1 older copy/copies marked deleted"), "result lines: system GUID for auto-boot, common for boot-volume, old auto-boot copy invalidated");
    free(txt); fclose(plg);
    uint8_t *after = malloc(G7NV_PART); hv_disk_read(&d, 0x30000, after, G7NV_PART);
    uint32_t sz; int ne; size_t end; G7NvPEnt *ents = malloc(sizeof(G7NvPEnt) * 512);
    CHECK(g7nv_walk(after, G7NV_PART, &sz, ents, 512, &ne, &end) && ne == 4, "the store still walks cleanly (CRCs valid), 4 entries now");
    int act_ab = 0, old_ab = 0, bv = 0;
    for (int i = 0; i < ne; i++) { if (!strcmp(ents[i].name, "auto-boot") && ents[i].state == 0x7F && ents[i].dsz == 4 && !memcmp(ents[i].val, "true", 4)) act_ab++; if (!strcmp(ents[i].name, "auto-boot") && ents[i].state == 0x7C) old_ab++; if (!strcmp(ents[i].name, "boot-volume") && ents[i].state == 0x7F) bv++; }
    CHECK(act_ab == 1 && old_ab == 1 && bv == 1, "one active auto-boot=true, the old false copy is state 0x7c, boot-volume added");
    uint8_t *other = malloc(G7NV_PART); hv_disk_read(&d, 0x20000, other, G7NV_PART); build_store(part, 6, 1);
    CHECK(!memcmp(other, part, G7NV_PART), "the older bank is untouched");
    /* idempotent */
    plg = tmpfile(); r = g7nv_preseed(&d, (G7NvSeed[]){{"auto-boot", "true", 4}}, 1, plg); txt = slurp(plg);
    CHECK(r.already == 1 && r.seeded == 0 && strstr(txt, "already has the requested value"), "second run: unchanged"); free(txt); fclose(plg);
    /* bytes after the used area are not erased: refuse */
    uint8_t *full = malloc(G7NV_PART);
    hv_disk_close(&d); mkfile(aux, hidden + vis); hv_disk_open(&d, aux, hidden, 0);
    build_store(full, 9, 1);
    memset(full + 123, 0x00, 36);      /* the chain ends here (used end = 24 + 48 + 51 = 123) ... */
    memset(full + 159, 0x11, 1000);    /* ... but what follows is not erased */
    hv_disk_write(&d, 0x10000, full, G7NV_PART); before = fsum(aux);
    plg = tmpfile(); r = g7nv_preseed(&d, (G7NvSeed[]){{"auto-boot", "true", 4}}, 1, plg); txt = slurp(plg);
    CHECK(r.store_found && r.seeded == 0 && r.failed == 1 && fsum(aux) == before && strstr(txt, "NOT written"), "bytes after the used area not erased: refuses, file unchanged"); free(txt); fclose(plg);
    hv_disk_close(&d);

    /* ---- integ7b T4: the guards (backup first, marker, failures, clone only) with fault injection ---- */
    {
        char cdir[300], bk[400]; snprintf(cdir, sizeof cdir, "%s/clones/clone-001", dir);
        { char c2[400]; snprintf(c2, sizeof c2, "mkdir -p %s", cdir); if (system(c2)) {} }
        G7NvGuard good = {.target_ok = 1, .clone_real = cdir};
        G7NvSeed ab[1] = {{"auto-boot", "true", 4}};
        char *t; FILE *gl; G7NvGuardResult gr; unsigned long b4;
#define FRESH() do { hv_disk_close(&d); mkfile(aux, hidden + vis); hv_disk_open(&d, aux, hidden, 0); build_store(part, 7, 1); hv_disk_write(&d, 0x30000, part, G7NV_PART); t_wcount = 0; t_fail_at = -1; t_fail_mode = 0; t_persist = 0; t_flush_fail = 0; t_free_low = 0; \
    { char c3[500]; snprintf(c3, sizeof c3, "rm -f %s/clones/*.img", dir); if (system(c3)) {} } } while (0)
        /* (d) not the verified clone: refuse, nothing written, no backup */
        FRESH(); b4 = fsum(aux); gl = tmpfile();
        gr = g7nv_preseed_guarded(&d, ab, 1, gl, &(G7NvGuard){.target_ok = 0, .clone_real = cdir}); t = slurp(gl);
        CHECK(gr.refused && !gr.backed_up && fsum(aux) == b4 && strstr(t, "not the verified disposable clone"), "S1 refuses a target that is not the verified clone: nothing written, no backup"); free(t); fclose(gl);
        gl = tmpfile(); gr = g7nv_preseed_guarded(&d, ab, 1, gl, &(G7NvGuard){.target_ok = 1, .clone_real = "/data/vm"}); t = slurp(gl);
        CHECK(gr.refused && fsum(aux) == b4, "S1 refuses a path that is not .../clones/clone-NNN (the installed pair's folder)"); free(t); fclose(gl);
        /* (a) the backup comes first, is a sibling with a clear name, logged with path and size, and equals the image before the write */
        FRESH(); b4 = fsum(aux); gl = tmpfile();
        gr = g7nv_preseed_guarded(&d, ab, 1, gl, &good); t = slurp(gl);
        snprintf(bk, sizeof bk, "%s/clones/clone-001.aux-preseed-backup.img", dir);
        CHECK(gr.backed_up && gr.seed.seeded == 1 && !gr.possibly_modified && strcmp(gr.backup, bk) == 0 && fsum(bk) != 0 && strstr(t, "backup of the aux image written and verified") && strstr(t, bk) && strstr(t, "4194304 bytes"), "backup made (sibling of the clone folder, named, size logged), then the seed written: %s", t);
        { uint64_t sz = 0; struct stat st; if (stat(bk, &st) == 0) sz = (uint64_t)st.st_size; CHECK(sz == vis, "the backup is the whole guest-visible aux (%llu bytes)", (unsigned long long)sz); }
        { HvDisk bd; unsigned long before_hash = b4; (void)before_hash; hv_disk_open(&bd, bk, 0, 1); uint8_t *x = malloc(G7NV_PART), *y = malloc(G7NV_PART); build_store(x, 7, 1); hv_disk_read(&bd, 0x30000, y, G7NV_PART); CHECK(!memcmp(x, y, G7NV_PART), "the backup holds the store as it was BEFORE the seed (no auto-boot=true in it)"); hv_disk_close(&bd); free(x); free(y); }
        free(t); fclose(gl);
        /* second run: the first backup is not overwritten */
        gl = tmpfile(); t_wcount = 0; FRESH(); gr = g7nv_preseed_guarded(&d, ab, 1, gl, &good); t = slurp(gl);
        CHECK(gr.backed_up == 1, "a fresh run after FRESH() (backups removed) works"); free(t); fclose(gl);
        gl = tmpfile(); hv_disk_close(&d); mkfile(aux, hidden + vis); hv_disk_open(&d, aux, hidden, 0); build_store(part, 7, 1); hv_disk_write(&d, 0x30000, part, G7NV_PART);
        gr = g7nv_preseed_guarded(&d, ab, 1, gl, &good); t = slurp(gl);
        { char b2[400]; snprintf(b2, sizeof b2, "%s/clones/clone-001.aux-preseed-backup-2.img", dir); CHECK(gr.backed_up && strcmp(gr.backup, b2) == 0 && access(bk, F_OK) == 0, "an existing backup is never overwritten: the next one is numbered (-2)"); }
        free(t); fclose(gl);
        /* (a) backup fails: free space low / unwritable folder -> nothing written */
        FRESH(); t_free_low = 1; b4 = fsum(aux); gl = tmpfile(); gr = g7nv_preseed_guarded(&d, ab, 1, gl, &good); t = slurp(gl);
        CHECK(gr.refused && !gr.backed_up && fsum(aux) == b4 && strstr(t, "not enough free space") && strstr(t, "NOTHING WRITTEN"), "not enough free space: refused, aux unchanged"); free(t); fclose(gl);
        FRESH(); b4 = fsum(aux); gl = tmpfile();
        gr = g7nv_preseed_guarded(&d, ab, 1, gl, &(G7NvGuard){.target_ok = 1, .clone_real = "/nonexistent-dir-xyz/clones/clone-001"}); t = slurp(gl);
        CHECK(gr.refused && !gr.backed_up && fsum(aux) == b4 && strstr(t, "cannot create the backup"), "backup cannot be created (folder missing): refused, aux unchanged"); free(t); fclose(gl);
        /* (c) a failing write: restored from the backup, verified; aux equals the original store */
        for (int mode = 0; mode <= 1; mode++) {
            FRESH(); b4 = fsum(aux); t_fail_at = 1; t_fail_mode = mode; gl = tmpfile();
            gr = g7nv_preseed_guarded(&d, ab, 1, gl, &good); t = slurp(gl);
            CHECK(gr.seed.io_fail && gr.restored && !gr.possibly_modified && fsum(aux) == b4 && strstr(t, "put back from") && strstr(t, "verified"), "%s write on the first entry: the store region is put back and verified, aux identical to before", mode ? "SHORT" : "failing"); free(t); fclose(gl);
        }
        /* the failure is in marking the old copy deleted (second write): the new entry is rolled back as well */
        FRESH(); b4 = fsum(aux); t_fail_at = 2; gl = tmpfile(); gr = g7nv_preseed_guarded(&d, ab, 1, gl, &good); t = slurp(gl);
        CHECK(gr.seed.io_fail && gr.restored && fsum(aux) == b4, "failure while marking the old copy: whole region restored (no half state)"); free(t); fclose(gl);
        /* flush failure after good writes */
        FRESH(); b4 = fsum(aux); t_flush_fail = 1; gl = tmpfile(); gr = g7nv_preseed_guarded(&d, ab, 1, gl, &good); t = slurp(gl);
        CHECK(gr.seed.io_fail && strstr(t, "flush FAILED") && (gr.restored || gr.possibly_modified), "fsync failure is reported, never silent (restored=%d, possibly_modified=%d)", gr.restored, gr.possibly_modified); free(t); fclose(gl);
        /* the restore fails too (every write from the 1st fails): possibly modified, loud, backup path named */
        FRESH(); t_fail_at = 1; t_persist = 1; t_fail_mode = 1; gl = tmpfile(); gr = g7nv_preseed_guarded(&d, ab, 1, gl, &good); t = slurp(gl);
        CHECK(gr.possibly_modified && !gr.restored && strstr(t, "POSSIBLY MODIFIED") && strstr(t, "Restore from ") && strstr(t, gr.backup) && strstr(t, "will not be started"), "restore fails too: the log says POSSIBLY MODIFIED and names the backup to restore from; the runner refuses to boot"); free(t); fclose(gl);
        /* (b) the marker file */
        { char mp[400], buf[512], why[300]; snprintf(mp, sizeof mp, "%s/nvram_preseed", dir);
          unlink(mp); CHECK(g7nv_read_marker(mp, buf, sizeof buf, why, sizeof why) == 0, "marker absent = off (0)");
          { FILE *f = fopen(mp, "w"); fputs("1\n", f); fclose(f); } CHECK(g7nv_read_marker(mp, buf, sizeof buf, why, sizeof why) == 1 && !strncmp(buf, "1", 1), "good marker read");
          { FILE *f = fopen(mp, "w"); for (int i = 0; i < 600; i++) fputc('a', f); fclose(f); } CHECK(g7nv_read_marker(mp, buf, sizeof buf, why, sizeof why) == -1 && strstr(why, "longer than"), "a marker longer than the buffer is refused, not cut (%s)", why);
          { FILE *f = fopen(mp, "wb"); fwrite("auto-boot=tr\0ue", 1, 15, f); fclose(f); } CHECK(g7nv_read_marker(mp, buf, sizeof buf, why, sizeof why) == -1 && strstr(why, "NUL"), "a NUL in the marker is refused (%s)", why);
          { FILE *f = fopen(mp, "wb"); fwrite("auto-boot=\x01x", 1, 12, f); fclose(f); } CHECK(g7nv_read_marker(mp, buf, sizeof buf, why, sizeof why) == -1, "a control byte is refused");
          unlink(mp); mkdir(mp, 0700); CHECK(g7nv_read_marker(mp, buf, sizeof buf, why, sizeof why) == -1 && strstr(why, "unreadable"), "a marker that is a directory is unreadable: refused (%s)", why); rmdir(mp);
          { char tg[400]; snprintf(tg, sizeof tg, "%s/real", dir); FILE *f = fopen(tg, "w"); fputs("1", f); fclose(f); if (symlink(tg, mp) == 0) CHECK(g7nv_read_marker(mp, buf, sizeof buf, why, sizeof why) == -1, "a marker that is a symlink is refused (no following)"); unlink(mp); }
          char sp[512], er[96] = "", src[64]; (void)src; G7NvSeed it[G7NV_SEED_MAX];
          CHECK(g7nv_parse_spec("auto-boot=tr\x01ue", it, G7NV_SEED_MAX, er, sizeof er) < 0, "bad content in the spec text is rejected by the parser (no write)"); (void)sp;
        }
    }

    /* ---- CHRP capture (default OFF) ---- */
    {
        /* the header bytes of a REAL log write at aux_off=0xa00000 (cboot log, head32): 5a820200 6e7672616d000000 00000000 | adler fdd0358e | generation 0x11 */
        const uint8_t real[32] = {0x5a,0x82,0x02,0x00,0x6e,0x76,0x72,0x61,0x6d,0,0,0,0,0,0,0,0xfd,0xd0,0x35,0x8e,0x11,0,0,0,0,0,0,0,0,0,0,0};
        int sg; unsigned un; char nm[13];
        CHECK(g7nv_chrp_hdr(real, &sg, &un, nm) && sg == 0x5a && un == 2 && !strcmp(nm, "nvram"), "the real log header passes the CHRP checksum (0x82), size 2 units, name nvram");
        uint8_t part[512]; memset(part, 0, sizeof part);
        #define MKHDR(p, sig, units, name) do { memset((p), 0, 16); (p)[0] = (sig); (p)[2] = (uint8_t)(units); (p)[3] = (uint8_t)((units) >> 8); strncpy((char *)(p) + 4, (name), 12); \
            unsigned c_ = 0; for (int q_ = 4; q_ < 16; q_++) { c_ += (p)[q_]; if (c_ > 0xFF) c_ = (c_ & 0xFF) + 1; } c_ += (p)[0]; if (c_ > 0xFF) c_ = (c_ & 0xFF) + 1; c_ += (p)[2]; if (c_ > 0xFF) c_ = (c_ & 0xFF) + 1; \
            c_ += (p)[3]; if (c_ > 0xFF) c_ = (c_ & 0xFF) + 1; (p)[1] = (uint8_t)c_; } while (0)
        MKHDR(part, 0x5a, 2, "nvram");
        part[20] = 0x11;
        MKHDR(part + 32, 0x70, 8, "common");       /* 128 bytes incl. header */
        MKHDR(part + 160, 0x70, 16, "system");     /* 256 bytes incl. header */
        size_t o = 32 + 16;
        const char *cm = "zz-test-var=hello"; memcpy(part + o, cm, strlen(cm)); o += strlen(cm) + 1;
        o = 160 + 16;
        const char *sy[] = {"auto-boot=true", "boot-args=-v", "weird-name=", NULL};
        for (int q = 0; sy[q]; q++) { memcpy(part + o, sy[q], strlen(sy[q])); o += strlen(sy[q]) + 1; }
        memcpy(part + o, "esc=ab", 6); part[o + 6] = 0xFF; part[o + 7] = 0x05; part[o + 8] = 'x'; part[o + 9] = 0; o += 10;   /* 'a' 'b' 5 zero bytes 'x' = 8 decoded bytes */
        uint32_t adl = g7nv_adler32(part + 20, (size_t)(160 + 256 - 20));
        part[16] = (uint8_t)adl; part[17] = (uint8_t)(adl >> 8); part[18] = (uint8_t)(adl >> 16); part[19] = (uint8_t)(adl >> 24);
        G7Nv nv; FILE *lg = tmpfile(); g7nv_init(&nv, lg, 0);
        g7nv_trace(&nv, HV_DISK_TRACE_WRITE, 0xa00000, part, sizeof part, 0);
        char *txt = slurp(lg); CHECK(!*txt && !nv.capture, "capture OFF (default): the CHRP scan prints nothing"); free(txt); fclose(lg);
        lg = tmpfile(); g7nv_init(&nv, lg, 1); nv.capture = 1;
        g7nv_trace(&nv, HV_DISK_TRACE_WRITE, 0xa00000, part, sizeof part, 0);
        g7nv_trace(&nv, HV_DISK_TRACE_WRITE, 0xa00000, part, sizeof part, 0);   /* identical request again */
        g7nv_trace(&nv, HV_DISK_TRACE_READ, 0xa00000, part, sizeof part, 0);
        g7nv_summary(&nv);
        txt = slurp(lg);
        CHECK(strstr(txt, "chrp W partition aux_off=0xa00000 header=5a820200 size_units=2 generation=17 adler=ok(stored=") != NULL, "partition line: header bytes, generation 17, Adler-32 verified");
        CHECK(strstr(txt, "W var section=system name=auto-boot len=4 raw=4") && strstr(txt, "val_text=\"true\""), "auto-boot: name, length 4, value text (key name only)");
        CHECK(strstr(txt, "name=boot-args len=2") != NULL && strstr(txt, "name=zz-test-var len=5") && !strstr(txt, "hello"), "other variables: name+length, the value text is NOT printed");
        CHECK(strstr(txt, "name=weird-name len=0") != NULL, "empty value = length 0");
        CHECK(strstr(txt, "name=esc len=8 raw=5") != NULL, "escaped zero run decoded: 8 bytes from 5 raw");
        CHECK(count_str(txt, "W var section=system name=auto-boot") == 1 && count_str(txt, "chrp W partition") == 1, "identical second write: not repeated (dedup)");
        CHECK(strstr(txt, "R var section=system name=auto-boot") != NULL, "the same bytes read back are logged as R");
        CHECK(strstr(txt, "chrp-summary partitions_seen=3 ") != NULL, "chrp-summary present (3 partition sightings: 2 writes + 1 read)");
        CHECK(strstr(txt, "zz-test-var,auto-boot,boot-args,weird-name,esc") != NULL && count_str(txt, "g7-nvram: chrp-summary") == 1, "summary lists distinct names only, once");
        free(txt); fclose(lg);
        /* a corrupt Adler is reported, a corrupt CHRP header is not a partition at all */
        uint8_t bad[512]; memcpy(bad, part, sizeof bad); bad[200] ^= 1;
        lg = tmpfile(); g7nv_init(&nv, lg, 1); nv.capture = 1; g7nv_trace(&nv, HV_DISK_TRACE_WRITE, 0, bad, sizeof bad, 0); txt = slurp(lg);
        CHECK(strstr(txt, "adler=MISMATCH") != NULL, "a changed body byte: Adler MISMATCH"); free(txt); fclose(lg);
        memcpy(bad, part, sizeof bad); bad[1] ^= 0xFF;
        lg = tmpfile(); g7nv_init(&nv, lg, 1); nv.capture = 1; g7nv_trace(&nv, HV_DISK_TRACE_WRITE, 0, bad, sizeof bad, 0); txt = slurp(lg);
        CHECK(!strstr(txt, "partition aux_off"), "bad partition CHRP checksum: no partition line (the intact section headers are still found as section-only)"); free(txt); fclose(lg);
        /* a request that ends inside the system section: cut off is stated and only complete entries are reported */
        lg = tmpfile(); g7nv_init(&nv, lg, 1); nv.capture = 1; g7nv_trace(&nv, HV_DISK_TRACE_WRITE, 0xa00000, part, 160 + 16 + 20, 0); txt = slurp(lg);
        CHECK(strstr(txt, "(cut_off_by_request_end)") && strstr(txt, "adler=not_checked") && strstr(txt, "name=auto-boot len=4") && !strstr(txt, "name=boot-args"), "slice of the partition: cut off stated, Adler not checked, only whole entries"); free(txt); fclose(lg);
        /* a request that holds ONLY the system section (as the real logs show: 32 KiB write at bank+0x60000 starting 70 38 00 20 'system' 'auto-boot=true\0b') */
        {   uint8_t sec[256]; memset(sec, 0, sizeof sec); const uint8_t rh[16] = {0x70,0x38,0x00,0x20,0x73,0x79,0x73,0x74,0x65,0x6d,0,0,0,0,0,0};
            int sg2; unsigned un2; char nm2[13];
            CHECK(g7nv_chrp_hdr(rh, &sg2, &un2, nm2) && un2 == 0x2000 && !strcmp(nm2, "system"), "the real 'system' header 70380020 passes the CHRP checksum: little-endian size 0x2000 units = 128 KiB");
            memcpy(sec, rh, 16); memcpy(sec + 16, "auto-boot=true\0boot-args=-v\0", 28);
            lg = tmpfile(); g7nv_init(&nv, lg, 1); nv.capture = 1; g7nv_trace(&nv, HV_DISK_TRACE_WRITE, 0xa60000, sec, sizeof sec, 0); txt = slurp(lg);
            CHECK(strstr(txt, "section-only aux_off=0xa60000") && strstr(txt, "W var section=system name=auto-boot len=4") && strstr(txt, "name=boot-args len=2") && strstr(txt, "cut_off_by_request_end"), "system section alone: entries found, cut off stated, section-only line"); free(txt); fclose(lg);
        }
        /* capture without the normal log (G7_NVRAM_LOG=0 style) */
        lg = tmpfile(); g7nv_init(&nv, lg, 0); nv.capture = 1; g7nv_trace(&nv, HV_DISK_TRACE_WRITE, 0xa00000, part, sizeof part, 0); g7nv_summary(&nv); txt = slurp(lg);
        CHECK(strstr(txt, "name=auto-boot len=4") && !strstr(txt, "head32=") && strstr(txt, "chrp-summary"), "capture alone: only chrp lines, no plain aux lines"); free(txt); fclose(lg);
        /* the line cap */
        lg = tmpfile(); g7nv_init(&nv, lg, 1); nv.capture = 1;
        for (int q = 0; q < 400; q++) { uint8_t p2[512]; memcpy(p2, part, sizeof p2); p2[20] = (uint8_t)q; p2[21] = (uint8_t)(q >> 8); g7nv_trace(&nv, HV_DISK_TRACE_WRITE, 0xa00000, p2, sizeof p2, 0); }
        txt = slurp(lg); CHECK(count_str(txt, " chrp ") <= G7NV_CAP_LINES && nv.cap_suppressed > 0, "capture lines are capped at %d (suppressed %u)", G7NV_CAP_LINES, nv.cap_suppressed); free(txt); fclose(lg);
    }
    char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf %s", dir); if (system(cmd)) {}
    printf(g_fail ? "FAILED %d\n" : "ALL PASS\n", g_fail);
    return g_fail ? 1 : 0;
}

/* host/disk_cow.c through the HvDisk API: base protection, partial blocks, zero vs unwritten, persistence across flush, stale base, concurrency, sparse use. Linux, temporary files. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../core/machine.h"
#include "../host/disk.h"
#include "../host/disk_cow.h"

int hv_knob[HV_K_COUNT];
static int g_fail;
#define CHECK(c, ...) do { if (c) printf("PASS "); else { printf("FAIL "); g_fail++; } printf(__VA_ARGS__); printf("\n"); } while (0)

#define BASE_SIZE ((uint64_t)(3 * HV_COW_BLOCK + 12345))   /* last block is short on purpose */
static uint8_t base_byte(uint64_t i) { return (uint8_t)(1 + (i * 131u + (i >> 8)) % 250u); }   /* never 0 */

static uint32_t fnv(const uint8_t *p, size_t n) { uint32_t h = 2166136261u; for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; } return h; }
static uint32_t file_hash(const char *path) {
    FILE *f = fopen(path, "rb"); if (!f) return 0; uint32_t h = 2166136261u; int ch;
    while ((ch = fgetc(f)) != EOF) { h ^= (uint8_t)ch; h *= 16777619u; } fclose(f); return h;
}
static void make_base(const char *path, uint64_t size, uint64_t hidden) {
    FILE *f = fopen(path, "wb");
    for (uint64_t i = 0; i < size + hidden; i++) fputc(i < hidden ? 0xEE : base_byte(i - hidden), f);
    fclose(f);
}

typedef struct { HvDisk *d; int id; uint8_t *model; } Job;
static void *worker(void *a) {
    Job *j = a;
    /* each thread owns every 4th 16-byte lane of the whole disk, so threads share blocks but never bytes */
    unsigned s = 1234u + (unsigned)j->id;
    for (int k = 0; k < 4000; k++) {
        s = s * 1103515245u + 12345u;
        uint64_t lane = ((uint64_t)(s >> 4) % (BASE_SIZE / 16)) / 4 * 4 + (uint64_t)j->id;
        if ((lane + 1) * 16 > BASE_SIZE) continue;
        uint8_t b[16]; memset(b, 0x40 + j->id * 16 + (k & 15), sizeof b);
        if (hv_disk_write(j->d, lane * 16, b, 16) != 0) { g_fail++; return NULL; }
        memcpy(j->model + lane * 16, b, 16);
        if ((k % 500) == 0) hv_disk_flush(j->d);
    }
    return NULL;
}


/* ---- round 2: review items (ledger 180) ---- */
#define PG 4096u
static uint8_t big_byte(uint64_t i) { return (uint8_t)(1 + (i * 17u + (i >> 12)) % 120u); }   /* 1..120, so fills >= 0x80 are told apart */
typedef struct { HvDisk *d; int id, stop; } PgJob;
static int g_stop;
#define STOPPED() __atomic_load_n(&g_stop, __ATOMIC_RELAXED)
static void *pg_writer(void *a) {
    PgJob *j = a; uint8_t b[PG]; unsigned s = 77u + (unsigned)j->id;
    while (!STOPPED()) { s = s * 1103515245u + 12345u; uint64_t pg = ((s >> 8) % 256) * 4 + (uint64_t)j->id; memset(b, 0xA0 + j->id, PG); if (hv_disk_write(j->d, pg * PG, b, PG) != 0) __atomic_add_fetch(&g_fail, 1, __ATOMIC_RELAXED); if ((s & 255) == 0) hv_disk_flush(j->d); }
    return NULL;
}
/* Readers only look at pages no writer touches (page % 4 in {2,3}) but that share 64 KiB blocks with the written ones: they must ALWAYS read the base, while the blocks around them switch from base to overlay.
   (Reading the very page that is being written at that moment can be torn by the host file system itself, as on any plain raw image, so that is not asserted.) */
static void *pg_reader(void *a) {
    PgJob *j = a; uint8_t b[PG]; unsigned s = 991u + (unsigned)j->id; long n = 0;
    while (!STOPPED()) {
        s = s * 1103515245u + 12345u; uint64_t pg = ((s >> 8) % 256) * 4 + 2 + (s & 1);
        if (hv_disk_read(j->d, pg * PG, b, PG) != 0) { __atomic_add_fetch(&g_fail, 1, __ATOMIC_RELAXED); break; }
        for (unsigned i = 0; i < PG; i++) if (b[i] != big_byte(pg * PG + i)) { __atomic_add_fetch(&g_fail, 1, __ATOMIC_RELAXED); printf("changed page %llu\n", (unsigned long long)pg); return NULL; }
        n++;
    }
    j->stop = (int)n; return NULL;
}

static void round2(const char *dir) {
    char base[200], ov[200], tmpn[220]; uint8_t pgb[PG];
    snprintf(base, sizeof base, "%s/r2.img", dir); snprintf(ov, sizeof ov, "%s/r2.cow", dir); snprintf(tmpn, sizeof tmpn, "%s.new", ov);
    { FILE *f = fopen(base, "wb"); for (uint64_t i = 0; i < (4u << 20); i++) fputc(big_byte(i), f); fclose(f); }
    uint32_t bh = file_hash(base);

    /* 1. the overlay path must never be the base: same path, symlink, hard link */
    CHECK(hv_cow_create(base, base, 0, 1) == -1 && errno == EINVAL && file_hash(base) == bh, "create force with overlay == base path: refused, base untouched");
    char sl[220], hl[220]; snprintf(sl, sizeof sl, "%s/r2.link", dir); snprintf(hl, sizeof hl, "%s/r2.hard", dir);
    CHECK(symlink(base, sl) == 0 && hv_cow_create(base, sl, 0, 1) == -1 && errno == EINVAL && file_hash(base) == bh, "create force through a symlink to the base: refused, base untouched");
    CHECK(link(base, hl) == 0 && hv_cow_create(base, hl, 0, 1) == -1 && errno == EINVAL && file_hash(base) == bh, "create force on a hard link of the base: refused, base untouched");
    unlink(sl); unlink(hl);

    /* 2. a reset that fails keeps the old overlay; a reset that works replaces it atomically */
    HvDisk d; memset(pgb, 0xC3, sizeof pgb);
    CHECK(hv_cow_create(base, ov, 0, 0) == 0 && hv_disk_open_cow(&d, base, ov, 0) == 0 && hv_disk_write(&d, 5 * PG, pgb, PG) == 0 && hv_disk_flush(&d) == 0, "overlay with one flushed page");
    hv_disk_close(&d);
    CHECK(mkdir(tmpn, 0700) == 0, "block the temporary name with a directory");
    CHECK(hv_cow_create(base, ov, 0, 1) == -1, "reset fails (cannot build the temporary file)");
    CHECK(hv_disk_open_cow(&d, base, ov, 0) == 0 && hv_disk_read(&d, 5 * PG, pgb, PG) == 0 && pgb[0] == 0xC3 && pgb[PG - 1] == 0xC3, "the old overlay is intact after the failed reset");
    hv_disk_close(&d); rmdir(tmpn);
    { FILE *f = fopen(tmpn, "wb"); fputs("leftover", f); fclose(f); }
    CHECK(hv_cow_create(base, ov, 0, 1) == 0 && access(tmpn, F_OK) != 0, "a leftover .new from an interrupted create is replaced, and none remains");
    CHECK(hv_disk_open_cow(&d, base, ov, 0) == 0 && hv_disk_read(&d, 5 * PG, pgb, PG) == 0 && pgb[0] == big_byte(5 * PG), "after the reset the page reads as the base");
    hv_disk_close(&d);

    /* 3. process-level lock */
    CHECK(hv_disk_open_cow(&d, base, ov, 0) == 0, "open once");
    HvDisk d2; CHECK(hv_disk_open_cow(&d2, base, ov, 0) == -1 && errno == EWOULDBLOCK, "second open of the same overlay is refused (EWOULDBLOCK)");
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) { HvDisk d3; _exit(hv_disk_open_cow(&d3, base, ov, 0) == -1 && errno == EWOULDBLOCK ? 0 : 1); }
    int st = 0; waitpid(pid, &st, 0);
    CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0, "a second PROCESS is refused too");

    /* 4. the base changes while the disk is open: the next flush says so */
    struct stat bst; stat(base, &bst);
    struct timespec ts[2] = { bst.st_atim, { bst.st_mtim.tv_sec + 5, 0 } };
    CHECK(hv_disk_flush(&d) == 0, "flush with the base unchanged");
    utimensat(AT_FDCWD, base, ts, 0);
    CHECK(hv_disk_flush(&d) == -1 && errno == ESTALE, "flush after the base's mtime moved: refused (ESTALE)");
    hv_disk_close(&d);
    ts[1] = bst.st_mtim; utimensat(AT_FDCWD, base, ts, 0);

    /* 5. a replaced base of the same size with the old mtime restored is still caught by the fingerprint */
    { FILE *f = fopen(base, "r+b"); fseek(f, 3, SEEK_SET); fputc(0xFE, f); fclose(f); }
    utimensat(AT_FDCWD, base, (struct timespec[2]){ bst.st_atim, bst.st_mtim }, 0);
    CHECK(hv_disk_open_cow(&d, base, ov, 0) == -1 && errno == ESTALE, "same size, same mtime, different content in the sampled start: refused (fingerprint)");
    { FILE *f = fopen(base, "r+b"); fseek(f, 3, SEEK_SET); fputc(big_byte(3), f); fclose(f); }
    utimensat(AT_FDCWD, base, (struct timespec[2]){ bst.st_atim, bst.st_mtim }, 0);
    CHECK(file_hash(base) == bh && hv_disk_open_cow(&d, base, ov, 0) == 0, "content and mtime restored: opens again");
    hv_disk_close(&d);

    /* 6. out of space / write limit: a block write that fails leaves the block as the base, and a bitmap write that fails keeps the bit pending */
    signal(SIGXFSZ, SIG_IGN);
    struct rlimit old, lim; getrlimit(RLIMIT_FSIZE, &old);
    CHECK(hv_cow_create(base, ov, 0, 1) == 0 && hv_disk_open_cow(&d, base, ov, 0) == 0, "fresh overlay for the limit tests");
    HvCowInfo ci; hv_cow_info(d.cow, &ci);
    lim = old; lim.rlim_cur = 4096u + ci.blocks_total / 8 + 4096u + 2 * HV_COW_BLOCK; setrlimit(RLIMIT_FSIZE, &lim);
    memset(pgb, 0xD4, sizeof pgb);
    CHECK(hv_disk_write(&d, 0, pgb, PG) == 0, "a write within the limit works");
    CHECK(hv_disk_write(&d, 40 * HV_COW_BLOCK / 4, pgb, 100) == -1, "a first partial write beyond the limit fails (ENOSPC-like)");
    HvDiskStats s; hv_disk_stats(&d, &s);
    CHECK(s.write_failed == 1 && s.cow_blocks_written == 1, "counted as failed; the block was NOT marked written");
    CHECK(hv_disk_read(&d, 40 * HV_COW_BLOCK / 4, pgb, 100) == 0 && pgb[0] == big_byte(40 * HV_COW_BLOCK / 4), "and it still reads as the base");
    lim.rlim_cur = 4096; setrlimit(RLIMIT_FSIZE, &lim);   /* now the bitmap (at 4096) cannot be written */
    CHECK(hv_disk_flush(&d) == -1, "flush: data synced, bitmap write fails -> flush reports failure");
    hv_disk_stats(&d, &s); CHECK(s.flush_last == HV_FLUSH_FAILED && s.flush_failed == 1, "reported as FAILED");
    setrlimit(RLIMIT_FSIZE, &old);
    CHECK(hv_disk_flush(&d) == 0, "the bit is still pending: the next flush (space back) succeeds");
    hv_disk_close(&d);
    CHECK(hv_disk_open_cow(&d, base, ov, 0) == 0 && hv_disk_read(&d, 0, pgb, PG) == 0 && pgb[0] == 0xD4, "and it persisted");
    hv_disk_stats(&d, &s);
    CHECK(s.cow == 1 && s.cow_block_size == HV_COW_BLOCK && s.cow_blocks_written == 1 && s.cow_overlay_alloc > 0 && s.cow_overlay_alloc < (1u << 20) && s.file_size == (4u << 20), "stats: cow flag, blocks written, overlay allocation reported apart from the base size");
    hv_disk_close(&d);

    /* 7. a real SIGKILL in the middle of writing */
    CHECK(hv_cow_create(base, ov, 0, 1) == 0, "fresh overlay for the kill test");
    int pp[2]; if (pipe(pp)) return;
    fflush(stdout);
    pid = fork();
    if (pid == 0) {
        HvDisk k; if (hv_disk_open_cow(&k, base, ov, 0) != 0) _exit(2);
        uint8_t b[PG];
        for (int i = 0;; i++) {
            uint64_t pg = ((uint64_t)i * 37u) % 1024; memset(b, 0x80 + (i % 100), PG);
            hv_disk_write(&k, pg * PG, b, PG);
            if (i % 50 == 49 && hv_disk_flush(&k) == 0) { int n = i + 1; if (write(pp[1], &n, sizeof n) != sizeof n) _exit(3); }
        }
    }
    int flushed = 0, n;
    while (flushed < 400 && read(pp[0], &n, sizeof n) == sizeof n) flushed = n;
    usleep(30000); kill(pid, SIGKILL); waitpid(pid, &st, 0);
    { int fl; while (fcntl(pp[0], F_SETFL, O_NONBLOCK) == 0 && read(pp[0], &fl, sizeof fl) == sizeof fl) if (fl > flushed) flushed = fl; }
    close(pp[0]); close(pp[1]);
    CHECK(WIFSIGNALED(st) && flushed >= 50, "writer process killed with SIGKILL after %d flushed writes", flushed);
    CHECK(hv_disk_open_cow(&d, base, ov, 0) == 0, "overlay opens after the kill (the dead process's lock is gone)");
    int bad = 0, last_of[1024]; for (int i = 0; i < 1024; i++) last_of[i] = -1;
    for (int i = 0; i < flushed; i++) last_of[(i * 37) % 1024] = i;
    for (uint64_t pg = 0; pg < 1024; pg++) {
        hv_disk_read(&d, pg * PG, pgb, PG);
        int uni = 1; for (unsigned i = 1; i < PG; i++) if (pgb[i] != pgb[0]) uni = 0;
        int isb = !memcmp(pgb, (uint8_t[]){0}, 0); for (unsigned i = 0; i < PG && isb; i++) if (pgb[i] != big_byte(pg * PG + i)) isb = 0;
        if (last_of[pg] >= 0) { if (!(uni && pgb[0] >= 0x80)) bad++; }          /* flushed pages hold SOME fill written by the child (a later, unflushed rewrite may have replaced the value) */
        else if (!(isb || (uni && pgb[0] >= 0x80))) bad++;                       /* never-flushed pages: base or a whole fill, never a torn mix */
    }
    CHECK(bad == 0, "after SIGKILL: every flushed page is present, no page is torn (%d bad)", bad);
    hv_disk_close(&d);

    /* 8. readers and writers at the same time, page-sized */
    CHECK(hv_cow_create(base, ov, 0, 1) == 0 && hv_disk_open_cow(&d, base, ov, 0) == 0, "fresh overlay for the read/write race");
    pthread_t th[4]; PgJob jb[4]; __atomic_store_n(&g_stop, 0, __ATOMIC_RELAXED);
    for (int i = 0; i < 4; i++) { jb[i] = (PgJob){ &d, i % 2, 0 }; pthread_create(&th[i], NULL, i < 2 ? pg_writer : pg_reader, &jb[i]); }
    usleep(700000); __atomic_store_n(&g_stop, 1, __ATOMIC_RELAXED);
    for (int i = 0; i < 4; i++) pthread_join(th[i], NULL);
    CHECK(__atomic_load_n(&g_fail, __ATOMIC_RELAXED) == 0, "2 writers + 2 readers: untouched pages sharing blocks with written ones always read as the base (%d + %d reads)", jb[2].stop, jb[3].stop);
    { int badp = 0, owned = 0; for (uint64_t pg = 0; pg < 1024; pg++) { hv_disk_read(&d, pg * PG, pgb, PG); int uni = 1, isb = 1; for (unsigned i = 0; i < PG; i++) { if (pgb[i] != pgb[0]) uni = 0; if (pgb[i] != big_byte(pg * PG + i)) isb = 0; }
        if (pg % 4 >= 2) { if (!isb) badp++; } else if (uni && pgb[0] == 0xA0 + (pg % 4)) owned++; else if (!isb) badp++; }
      CHECK(badp == 0 && owned > 100, "after the race: written pages hold their writer's fill (%d of 512 written), the rest are the base (%d bad)", owned, badp); }
    hv_disk_close(&d);
}

/* ---- round 3: lifecycle lock, base lock, flush fingerprint, same-page comparison with the raw path (ledger 181) ---- */
typedef struct { HvDisk *d; int stop; } TornW;
static void *torn_writer(void *a) { TornW *x = a; uint8_t f[PG]; int k = 0; while (!__atomic_load_n(&x->stop, __ATOMIC_RELAXED)) { memset(f, 0xA0 + (k++ & 1), PG); hv_disk_write(x->d, 3 * PG, f, PG); } return NULL; }
static long torn_run(HvDisk *d, int ms, long *reads) {
    static TornW w; w.d = d; w.stop = 0; *reads = 0;
    pthread_t t; long torn = 0; uint8_t b[PG];
    memset(b, 0xA0, PG); hv_disk_write(d, 3 * PG, b, PG);
    pthread_create(&t, NULL, torn_writer, &w);
    struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
    do {
        hv_disk_read(d, 3 * PG, b, PG); (*reads)++;
        for (unsigned i = 1; i < PG; i++) if (b[i] != b[0]) { torn++; break; }
        clock_gettime(CLOCK_MONOTONIC, &t1);
    } while ((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000 < ms);
    __atomic_store_n(&w.stop, 1, __ATOMIC_RELAXED); pthread_join(t, NULL);
    return torn;
}

static void round3(const char *dir) {
    char base[200], ov[200], raw[200]; HvDisk d; uint8_t pgb[PG];
    snprintf(base, sizeof base, "%s/r3.img", dir); snprintf(ov, sizeof ov, "%s/r3.cow", dir); snprintf(raw, sizeof raw, "%s/r3raw.img", dir);
    { FILE *f = fopen(base, "wb"); for (uint64_t i = 0; i < (4u << 20); i++) fputc(big_byte(i), f); fclose(f); }
    CHECK(hv_cow_create(base, ov, 0, 0) == 0 && hv_disk_open_cow(&d, base, ov, 0) == 0, "overlay open");
    struct stat a, b2; stat(ov, &a);
    CHECK(hv_cow_create(base, ov, 0, 1) == -1 && errno == EWOULDBLOCK, "reset of an overlay that is open (running) is refused by the lifecycle lock (EWOULDBLOCK)");
    CHECK(hv_cow_create(base, ov, 0, 0) == -1, "so is a create over it");
    stat(ov, &b2);
    CHECK(a.st_ino == b2.st_ino && hv_disk_write(&d, 0, pgb, 100) == 0 && hv_disk_flush(&d) == 0, "the running overlay is the same file as before and still works");
    HvDisk w;
    CHECK(hv_disk_open(&w, base, 0, 0) == -1 && errno == EWOULDBLOCK, "a plain WRITABLE open of the base is refused while the overlay runs");
    CHECK(hv_disk_open(&w, base, 0, 1) == 0, "a read-only open of the base is allowed"); hv_disk_close(&w);
    hv_disk_close(&d);
    CHECK(hv_disk_open(&w, base, 0, 0) == 0, "after the overlay closes, the writable open works again"); hv_disk_close(&w);
    CHECK(hv_cow_create(base, ov, 0, 1) == 0, "and the reset now succeeds");
    { HvDisk wr; HvCow *cx = NULL;   /* the other order: the base is open for writing FIRST, then a cow disk is asked for */
      CHECK(hv_disk_open(&wr, base, 0, 0) == 0, "base open for writing (raw runs first)");
      CHECK(hv_disk_open_cow(&d, base, ov, 0) == -1 && errno == EWOULDBLOCK, "a cow disk on a base that is open for writing is refused (EWOULDBLOCK)");
      (void)cx; hv_disk_close(&wr);
      CHECK(hv_disk_open_cow(&d, base, ov, 0) == 0, "after the raw writer closes the cow disk opens");
      char ov2[220]; snprintf(ov2, sizeof ov2, "%s.b", ov); HvDisk d2;
      CHECK(hv_cow_create(base, ov2, 0, 0) == 0 && hv_disk_open_cow(&d2, base, ov2, 0) == 0, "a second overlay on the same base runs next to the first (shared lock)");
      hv_disk_close(&d2); hv_disk_close(&d); }

    /* flush re-reads the content samples: a base edited in place that kept size and mtime is caught */
    struct stat bst; stat(base, &bst);
    CHECK(hv_disk_open_cow(&d, base, ov, 0) == 0, "reopen");
    { FILE *f = fopen(base, "r+b"); fseek(f, (4u << 20) / 2, SEEK_SET); fputc(0xFD, f); fclose(f); }
    utimensat(AT_FDCWD, base, (struct timespec[2]){ bst.st_atim, bst.st_mtim }, 0);
    usleep(1200000);
    CHECK(hv_disk_flush(&d) == -1 && errno == ESTALE, "same size, same mtime, middle sample edited while running: the next flush (after the 1 s recheck interval) says ESTALE");
    hv_disk_close(&d);
    { FILE *f = fopen(base, "r+b"); fseek(f, (4u << 20) / 2, SEEK_SET); fputc(big_byte((4u << 20) / 2), f); fclose(f); }
    utimensat(AT_FDCWD, base, (struct timespec[2]){ bst.st_atim, bst.st_mtim }, 0);

    /* format version: a v01 header is refused */
    { int fd = open(ov, O_RDWR); pwrite(fd, "HVCOWv01", 8, 0); close(fd); }
    CHECK(hv_disk_open_cow(&d, base, ov, 0) == -1 && errno == EINVAL, "an overlay with the old v01 magic is refused (EINVAL)");

    /* the same-page read/write behaviour, measured on the plain raw path and on the cow path, one after the other; reported, not asserted */
    { FILE *f = fopen(raw, "wb"); for (uint64_t i = 0; i < (4u << 20); i++) fputc(big_byte(i), f); fclose(f); }
    HvDisk r; long rr = 0, rc2 = 0, tr, tc;
    CHECK(hv_disk_open(&r, raw, 0, 0) == 0, "raw disk open");
    tr = torn_run(&r, 600, &rr); hv_disk_close(&r);
    CHECK(hv_cow_create(base, ov, 0, 1) == 0 && hv_disk_open_cow(&d, base, ov, 0) == 0, "cow disk open");
    tc = torn_run(&d, 600, &rc2); hv_disk_close(&d);
    printf("INFO same-page read while written (4 KiB): torn raw=%ld of %ld reads, torn cow=%ld of %ld reads\n", tr, rr, tc, rc2);
    CHECK(rr > 0 && rc2 > 0, "both measurements ran");
}

/* real out-of-space: the overlay lives on a small tmpfs (mounted by tools/disk-cow-enospc-test.sh), the base on an ordinary directory */
static int enospc_main(const char *small, const char *big) {
    char base[300], ov[300], filler[300]; HvDisk d; uint8_t blk[HV_COW_BLOCK], got[HV_COW_BLOCK];
    snprintf(base, sizeof base, "%s/e.img", big); snprintf(ov, sizeof ov, "%s/e.cow", small); snprintf(filler, sizeof filler, "%s/filler", small);
    { FILE *f = fopen(base, "wb"); for (uint64_t i = 0; i < (8u << 20); i++) fputc(big_byte(i), f); fclose(f); }
    CHECK(hv_cow_create(base, ov, 0, 0) == 0 && hv_disk_open_cow(&d, base, ov, 0) == 0, "overlay on the small file system");
    { int fd = open(filler, O_CREAT | O_WRONLY, 0600); uint8_t z[4096] = {1}; for (int i = 0; i < 64; i++) if (write(fd, z, sizeof z) < 0) break; close(fd); }   /* 256 KiB of other data to give back later */
    int ok = 0, failed_at = -1;
    for (int i = 0; i < 128; i++) { memset(blk, 0x40 + (i % 90), sizeof blk); if (hv_disk_write(&d, (uint64_t)i * HV_COW_BLOCK, blk, sizeof blk) != 0) { failed_at = i; break; } ok++; }
    CHECK(failed_at > 0 && failed_at < 128, "writing whole blocks runs the file system out of space at block %d (ENOSPC)", failed_at);
    HvDiskStats s; hv_disk_stats(&d, &s);
    CHECK(s.write_failed >= 1 && s.cow_blocks_written == (uint64_t)ok, "the failed write is counted; the failed block was NOT marked written (%llu marked, %d ok)", (unsigned long long)s.cow_blocks_written, ok);
    CHECK(hv_disk_read(&d, (uint64_t)failed_at * HV_COW_BLOCK, got, sizeof got) == 0 && got[0] == big_byte((uint64_t)failed_at * HV_COW_BLOCK) && got[1000] == big_byte((uint64_t)failed_at * HV_COW_BLOCK + 1000), "the block that failed still reads as the base");
    int good = 1; for (int i = 0; i < ok; i++) { hv_disk_read(&d, (uint64_t)i * HV_COW_BLOCK, got, sizeof got); if (got[0] != 0x40 + (i % 90) || got[sizeof got - 1] != 0x40 + (i % 90)) good = 0; }
    CHECK(good, "every block written before the failure still reads back");
    int f1 = hv_disk_flush(&d);
    printf("INFO flush while the file system is full: %s\n", f1 == 0 ? "ok (bitmap fit in already allocated space)" : "failed (reported)");
    unlink(filler);
    CHECK(hv_disk_flush(&d) == 0, "after space is given back the flush succeeds (a failed flush kept the bits pending)");
    hv_disk_close(&d);
    CHECK(hv_disk_open_cow(&d, base, ov, 0) == 0, "reopen after the out-of-space episode");
    good = 1; for (int i = 0; i < ok; i++) { hv_disk_read(&d, (uint64_t)i * HV_COW_BLOCK, got, sizeof got); if (got[0] != 0x40 + (i % 90) || got[sizeof got - 1] != 0x40 + (i % 90)) good = 0; }
    CHECK(good, "all %d blocks written before ENOSPC are there after reopen", ok);
    hv_disk_close(&d);
    printf(g_fail ? "DISK-COW-ENOSPC FAILED\n" : "DISK-COW-ENOSPC OK\n");
    return g_fail != 0;
}

int main(int argc, char **argv) {
    if (argc == 4 && !strcmp(argv[1], "enospc")) return enospc_main(argv[2], argv[3]);
    char dir[] = "/tmp/hvcow-XXXXXX";
    if (!mkdtemp(dir)) return 2;
    char base[200], ov[200], out[200];
    snprintf(base, sizeof base, "%s/base.img", dir); snprintf(ov, sizeof ov, "%s/ov.cow", dir); snprintf(out, sizeof out, "%s/ov2.cow", dir);
    make_base(base, BASE_SIZE, 0);
    uint32_t base_h = file_hash(base);
    uint8_t *model = malloc(BASE_SIZE), *got = malloc(BASE_SIZE);
    for (uint64_t i = 0; i < BASE_SIZE; i++) model[i] = base_byte(i);

    CHECK(hv_cow_create(base, ov, 0, 0) == 0, "create an empty overlay");
    CHECK(hv_cow_create(base, ov, 0, 0) == -1 && errno == EEXIST, "create refuses to replace an existing overlay (EEXIST)");
    HvDisk d; CHECK(hv_disk_open_cow(&d, base, ov, 0) == 0 && d.size == BASE_SIZE, "open as an HvDisk, size = base size");
    CHECK(hv_disk_read(&d, 0, got, BASE_SIZE) == 0 && !memcmp(got, model, BASE_SIZE), "fresh overlay reads exactly the base");

    uint8_t w[100]; memset(w, 0x77, sizeof w);
    CHECK(hv_disk_write(&d, 70000, w, sizeof w) == 0, "partial write inside block 1");
    memcpy(model + 70000, w, sizeof w);
    CHECK(hv_disk_read(&d, 0, got, BASE_SIZE) == 0 && !memcmp(got, model, BASE_SIZE), "partial write merged with the base block; neighbours and other blocks unchanged");
    CHECK(file_hash(base) == base_h, "the base file is byte-identical after the write");

    uint8_t *z = calloc(1, HV_COW_BLOCK);
    CHECK(hv_disk_write(&d, 0, z, HV_COW_BLOCK) == 0, "overwrite the whole of block 0 with zeros");
    memset(model, 0, HV_COW_BLOCK);
    CHECK(hv_disk_read(&d, 0, got, HV_COW_BLOCK) == 0 && !memcmp(got, model, HV_COW_BLOCK), "a zeroed block reads zeros (written, not 'unchanged')");
    HvCowInfo ci; hv_cow_info(d.cow, &ci);
    CHECK(ci.blocks_written == 2 && ci.blocks_total == 4, "2 of 4 blocks marked written (block 0 zeroed, block 1 partial)");

    uint8_t x[3000]; memset(x, 0x5A, sizeof x);
    CHECK(hv_disk_write(&d, 2 * HV_COW_BLOCK - 1000, x, sizeof x) == 0, "write straddling blocks 1 and 2");
    memcpy(model + 2 * HV_COW_BLOCK - 1000, x, sizeof x);
    uint8_t y[500]; memset(y, 0x33, sizeof y);
    CHECK(hv_disk_write(&d, BASE_SIZE - sizeof y, y, sizeof y) == 0, "write at the very end (short last block)");
    memcpy(model + BASE_SIZE - sizeof y, y, sizeof y);
    CHECK(hv_disk_read(&d, 0, got, BASE_SIZE) == 0 && !memcmp(got, model, BASE_SIZE), "whole disk matches the model");
    CHECK(hv_disk_write(&d, BASE_SIZE - 10, y, 100) == -1 && hv_disk_read(&d, BASE_SIZE - 10, got, 100) == -1, "access past the end refused (write and read)");
    HvDiskStats s; hv_disk_stats(&d, &s);
    CHECK(s.write_calls == 5 && s.write_refused == 1 && s.write_failed == 0, "write_calls counted through the cow path (5: 4 good + 1 refused)");

    CHECK(hv_disk_flush(&d) == 0, "flush");
    hv_disk_stats(&d, &s); CHECK(s.flush_last == HV_FLUSH_OK, "flush reported ok");
    hv_disk_close(&d);
    CHECK(d.fd == -1 && d.cow == NULL, "close clears the descriptor and the cow pointer");

    CHECK(hv_disk_open_cow(&d, base, ov, 0) == 0, "reopen the overlay");
    CHECK(hv_disk_read(&d, 0, got, BASE_SIZE) == 0 && !memcmp(got, model, BASE_SIZE), "everything flushed is there after reopen");
    hv_disk_close(&d);
    /* crash case: a first write into a block the overlay did not own, then close without flush: the bit never reached the file, so the block reads as the base (never a block without its data) */
    { char cr[200]; snprintf(cr, sizeof cr, "%s/crash.cow", dir); uint8_t c9[64]; memset(c9, 0x99, sizeof c9);
      CHECK(hv_cow_create(base, cr, 0, 0) == 0 && hv_disk_open_cow(&d, base, cr, 0) == 0 && hv_disk_write(&d, 2 * HV_COW_BLOCK + 10, c9, sizeof c9) == 0, "crash case: unflushed first write to block 2");
      hv_disk_close(&d);
      CHECK(hv_disk_open_cow(&d, base, cr, 0) == 0 && hv_disk_read(&d, 2 * HV_COW_BLOCK, got, 100) == 0 && got[20] == base_byte(2 * HV_COW_BLOCK + 20), "after the 'crash' the unflushed block reads as the base");
      hv_disk_write(&d, 2 * HV_COW_BLOCK + 10, c9, sizeof c9); hv_disk_flush(&d); hv_disk_close(&d);
      CHECK(hv_disk_open_cow(&d, base, cr, 0) == 0 && hv_disk_read(&d, 2 * HV_COW_BLOCK + 10, got, 64) == 0 && got[0] == 0x99 && got[63] == 0x99, "the same write, flushed, survives a reopen");
      hv_disk_close(&d); }
    /* flush, then the process is killed (SIGKILL, no close, no destructor): a write that was flushed must be there for the next process; one written after the flush must read as the base. */
    { char kl[200]; snprintf(kl, sizeof kl, "%s/kill.cow", dir); uint8_t a5[64], b6[64]; memset(a5, 0x55, sizeof a5); memset(b6, 0x66, sizeof b6);
      CHECK(hv_cow_create(base, kl, 0, 0) == 0, "kill case: overlay created");
      pid_t kp = fork();
      if (kp == 0) { HvDisk kd; if (hv_disk_open_cow(&kd, base, kl, 0) != 0) _exit(2);
          if (hv_disk_write(&kd, 1 * HV_COW_BLOCK + 7, a5, sizeof a5) != 0 || hv_disk_flush(&kd) != 0) _exit(3);   /* durable */
          if (hv_disk_write(&kd, 2 * HV_COW_BLOCK + 7, b6, sizeof b6) != 0) _exit(4);                                 /* after the flush: not durable */
          raise(SIGKILL); _exit(5); }
      int kst = 0; waitpid(kp, &kst, 0);
      CHECK(WIFSIGNALED(kst) && WTERMSIG(kst) == SIGKILL, "kill case: the writer died by SIGKILL (status %d)", kst);
      CHECK(hv_disk_open_cow(&d, base, kl, 0) == 0 && hv_disk_read(&d, 1 * HV_COW_BLOCK + 7, got, 64) == 0 && got[0] == 0x55 && got[63] == 0x55, "kill case: the flushed write survives the kill");
      CHECK(hv_disk_read(&d, 2 * HV_COW_BLOCK + 7, got, 64) == 0 && got[0] == base_byte(2 * HV_COW_BLOCK + 7), "kill case: the unflushed write reads as the base, never a block without its data");
      hv_disk_close(&d); }
    /* HV_FLUSH=1 ("skip the sync", a debug knob) must never skip the persistence of a COW overlay's bitmap: the bits live only in memory until a flush writes them, so a skipped stop-time flush
       would make every guest write vanish at the next start (the install would be lost although every write returned success). */
    { char kn[200]; snprintf(kn, sizeof kn, "%s/knob.cow", dir); uint8_t k7[64]; memset(k7, 0x77, sizeof k7); HvDiskStats ks;
      CHECK(hv_cow_create(base, kn, 0, 0) == 0 && hv_disk_open_cow(&d, base, kn, 0) == 0 && hv_disk_write(&d, 3 * HV_COW_BLOCK + 5, k7, sizeof k7) == 0, "HV_FLUSH=1 case: a guest write into block 3");
      hv_knob[HV_K_FLUSH] = 1; int frc = hv_disk_flush(&d); hv_knob[HV_K_FLUSH] = 0; hv_disk_stats(&d, &ks);
      CHECK(frc == 0 && ks.flush_last == HV_FLUSH_OK, "HV_FLUSH=1 on a COW disk: the flush still ran (state %d, not 'skipped')", ks.flush_last);
      hv_disk_close(&d);
      CHECK(hv_disk_open_cow(&d, base, kn, 0) == 0 && hv_disk_read(&d, 3 * HV_COW_BLOCK + 5, got, 64) == 0 && got[0] == 0x77 && got[63] == 0x77, "the write survives a reopen although HV_FLUSH=1 was set at the flush");
      hv_disk_close(&d); }

    /* stale base */
    { FILE *f = fopen(base, "r+b"); fseek(f, 5, SEEK_SET); fputc(0xAB, f); fclose(f); }
    CHECK(hv_disk_open_cow(&d, base, ov, 0) == -1 && errno == ESTALE, "a base that was written to since is refused (ESTALE)");
    { FILE *f = fopen(base, "r+b"); fseek(f, 5, SEEK_SET); fputc(base_byte(5), f); fclose(f); }
    CHECK(hv_disk_open_cow(&d, base, ov, 0) == -1 && errno == ESTALE, "restoring the byte does not bring it back: mtime moved, still refused");
    CHECK(hv_cow_create(base, ov, 0, 1) == 0 && hv_disk_open_cow(&d, base, ov, 0) == 0, "reset (create force) gives an empty overlay again");
    CHECK(hv_disk_read(&d, 0, got, BASE_SIZE) == 0 && !memcmp(got, (uint8_t[]){0}, 0) && got[5] == base_byte(5) && got[70000] == base_byte(70000), "after the reset the disk is the base again");
    hv_disk_close(&d);

    /* header damage */
    { int fd = open(ov, O_RDWR); uint8_t b = 0xFF; pwrite(fd, &b, 1, 20); close(fd); }
    CHECK(hv_disk_open_cow(&d, base, ov, 0) == -1 && errno == EINVAL, "a damaged header is refused (EINVAL)");
    CHECK(hv_disk_open_cow(&d, base, "/nonexistent/ov.cow", 0) == -1, "a missing overlay is refused");

    /* concurrency, over a fresh overlay */
    CHECK(hv_cow_create(base, ov, 0, 1) == 0 && hv_disk_open_cow(&d, base, ov, 0) == 0, "fresh overlay for the thread test");
    for (uint64_t i = 0; i < BASE_SIZE; i++) model[i] = base_byte(i);
    pthread_t th[4]; Job jobs[4];
    for (int i = 0; i < 4; i++) { jobs[i] = (Job){ &d, i, model }; pthread_create(&th[i], NULL, worker, &jobs[i]); }
    for (int i = 0; i < 4; i++) pthread_join(th[i], NULL);
    CHECK(hv_disk_read(&d, 0, got, BASE_SIZE) == 0 && !memcmp(got, model, BASE_SIZE), "4 writer threads sharing blocks: no lost update (disjoint lanes all present)");
    CHECK(hv_disk_flush(&d) == 0, "flush after the threads");
    hv_disk_close(&d);
    CHECK(hv_disk_open_cow(&d, base, ov, 0) == 0 && hv_disk_read(&d, 0, got, BASE_SIZE) == 0 && !memcmp(got, model, BASE_SIZE), "after close and reopen the thread results persisted");
    hv_disk_close(&d);

    /* hidden offset, as the AUX image has */
    char aux[200]; snprintf(aux, sizeof aux, "%s/aux.img", dir);
    make_base(aux, 70000, 16384);
    CHECK(hv_cow_create(aux, out, 16384, 0) == 0 && hv_disk_open_cow(&d, aux, out, 16384) == 0 && d.size == 70000, "offset 16384: visible size excludes the hidden part");
    CHECK(hv_disk_read(&d, 0, got, 100) == 0 && got[0] == base_byte(0) && got[99] == base_byte(99), "offset: first guest byte is the byte after the hidden part");
    CHECK(hv_disk_write(&d, 10, w, 5) == 0 && hv_disk_read(&d, 8, got, 9) == 0 && got[0] == base_byte(8) && got[2] == 0x77 && got[6] == 0x77 && got[7] == base_byte(15), "offset: partial write lands at the right place");
    hv_disk_close(&d);
    CHECK(hv_disk_open_cow(&d, aux, out, 0) == -1 && errno == ESTALE, "opening with a different hidden offset is refused");

    /* sparse use on a big disk */
    char big[200], bov[200]; snprintf(big, sizeof big, "%s/big.img", dir); snprintf(bov, sizeof bov, "%s/big.cow", dir);
    { int fd = open(big, O_CREAT | O_RDWR, 0600); ftruncate(fd, (off_t)1 << 30); close(fd); }   /* 1 GiB hole */
    CHECK(hv_cow_create(big, bov, 0, 0) == 0 && hv_disk_open_cow(&d, big, bov, 0) == 0, "1 GiB base, overlay made");
    uint8_t k[4096]; memset(k, 1, sizeof k);
    for (int i = 0; i < 8; i++) hv_disk_write(&d, (uint64_t)i * (100u << 20), k, sizeof k);
    hv_disk_flush(&d); hv_cow_info(d.cow, &ci);
    CHECK(ci.blocks_written == 8 && ci.overlay_bytes_allocated < (8u << 20), "8 small writes spread over 1 GiB: 8 blocks used, overlay %llu bytes allocated (< 8 MiB)", (unsigned long long)ci.overlay_bytes_allocated);
    struct stat bst; stat(big, &bst);
    CHECK(bst.st_blocks == 0, "and the base stayed a hole");
    hv_disk_close(&d);

    round2(dir);
    round3(dir);
    free(model); free(got); free(z);
    char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf %s", dir); if (system(cmd)) {}
    printf(g_fail ? "DISK-COW FAILED\n" : "DISK-COW OK\n");
    (void)fnv;
    return g_fail != 0;
}

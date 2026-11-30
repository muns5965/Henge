/* Host test: the shared picture file is sized per resolution (host/frame_shm.[ch]). 1080p, 1440p, 4K, the hard maximum, every kind of refusal (zero, too wide, too high, over the byte
   limit, 32-bit overflow, short stride), a runtime resize with a reader that stays open, padded source rows, the growing reader, and what the file really costs (st_blocks).
   Build and run: tools/frame-shm-size-test.sh <build dir>. Exit 0 = all passed. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../host/frame_shm.h"

static int g_fail, g_checks;
#define CHECK(cond, ...) do { g_checks++; if (!(cond)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static char g_dir[256];
static char *path(const char *n) { static char b[400]; snprintf(b, sizeof b, "%s/%s", g_dir, n); return b; }
static double mib(uint64_t b) { return (double)b / (1024.0 * 1024.0); }
static uint64_t on_disk(const char *p) { struct stat st; return stat(p, &st) == 0 ? (uint64_t)st.st_blocks * 512u : 0; }

/* a picture whose every pixel depends on (x, y, tag): a wrong row length, offset or size shows at once */
static uint8_t px_at(uint32_t x, uint32_t y, unsigned tag, int c) { return (uint8_t)(x * 7u + y * 13u + tag * 31u + (unsigned)c * 3u); }
static uint8_t *make(uint32_t w, uint32_t h, uint32_t stride, unsigned tag) {
    uint8_t *b = calloc(1, (size_t)stride * h);
    for (uint32_t y = 0; y < h; y++) {
        for (uint32_t x = 0; x < w; x++) for (int c = 0; c < 4; c++) b[(size_t)y * stride + x * 4 + c] = px_at(x, y, tag, c);
        for (uint32_t x = w * 4; x < stride; x++) b[(size_t)y * stride + x] = 0xEE;   /* padding that must never arrive */
    }
    return b;
}
static int same(const uint8_t *tight, uint32_t w, uint32_t h, unsigned tag) {
    for (uint32_t y = 0; y < h; y++) for (uint32_t x = 0; x < w; x++) for (int c = 0; c < 4; c++) if (tight[((size_t)y * w + x) * 4 + c] != px_at(x, y, tag, c)) return 0;
    return 1;
}

static void one_size(const char *name, uint32_t w, uint32_t h, uint32_t pad) {
    HvShm *a = NULL, *b = NULL; char p[64]; snprintf(p, sizeof p, "%s.shm", name);
    CHECK(hv_shm_create(path(p), &a) == 0 && hv_shm_open(path(p), &b) == 0, "%s: create + open", name);
    uint32_t stride = w * 4 + pad;
    uint8_t *src = make(w, h, stride, 1);
    CHECK(hv_shm_publish(a, src, w, h, stride) == 1, "%s: publish %ux%u (stride %u)", name, w, h, stride);
    uint32_t pw = 0, ph = 0;
    CHECK(hv_shm_peek_size(b, &pw, &ph) == 0 && pw == w && ph == h, "%s: the reader sees the size before it copies", name);
    uint8_t *dst = NULL; size_t cap = 0; uint64_t seen = 0; uint32_t rw = 0, rh = 0;
    CHECK(hv_shm_read_frame_grow(b, &seen, &dst, &cap, &rw, &rh) == 1 && rw == w && rh == h && cap == (size_t)w * h * 4 && same(dst, w, h, 1), "%s: read back exactly, buffer sized exactly (cap %zu)", name, cap);
    uint8_t *small = malloc(100); uint64_t s2 = 0;
    CHECK(hv_shm_read_frame(b, &s2, small, 3, &rw, &rh) == -1 && s2 == 0, "%s: a too small destination is refused, seen unchanged", name);
    printf("   %-8s %ux%u: picture %.2f MiB, file on disk after one frame %.2f MiB (file length %.1f MiB, sparse)\n", name, w, h, mib((uint64_t)w * h * 4), mib(on_disk(path(p))), mib((uint64_t)16384 + HV_SHM_MAX_PIXEL_BYTES));
    free(src); free(dst); free(small); hv_shm_close(a); hv_shm_close(b);
}

static void test_sizes(void) {
    printf("-- sizes\n");
    one_size("720p", 1280, 720, 0);
    one_size("1080p", 1920, 1080, 0);
    one_size("1080p-pad", 1920, 1080, 64);
    one_size("1440p", 2560, 1440, 0);
    one_size("4k", 3840, 2160, 0);
    one_size("4k-pad", 3840, 2160, 256);
    one_size("max", 8192, 4320, 0);
    one_size("portrait", 4320, 8192, 0);
    one_size("1x1", 1, 1, 0);
}

static void test_refusals(void) {
    printf("-- refusals\n");
    HvShm *a = NULL, *b = NULL;
    CHECK(hv_shm_create(path("rej.shm"), &a) == 0 && hv_shm_open(path("rej.shm"), &b) == 0, "create");
    uint8_t *src = make(64, 64, 64 * 4, 2);   /* only 16 KiB: a refusal must come before any read of the source */
    uint8_t *ok = make(64, 64, 64 * 4, 3);
    CHECK(hv_shm_publish(a, ok, 64, 64, 256) == 1, "a good picture first");
    struct { const char *why; uint32_t w, h, stride; } bad[] = {
        {"zero width", 0, 64, 256}, {"zero height", 64, 0, 256}, {"stride shorter than a row", 64, 64, 255},
        {"too wide", 8193, 1, 8193 * 4}, {"too high", 1, 8193, 4}, {"over the byte limit (8192x4321)", 8192, 4321, 8192 * 4},
        {"8192x8192", 8192, 8192, 8192 * 4}, {"32-bit overflow w*h", 0xffffffffu, 0xffffffffu, 0xffffffffu},
        {"w*4 overflows 32 bits", 0x40000001u, 1, 0xffffffffu}, {"65536x65536 (w*h*4 = 2^34)", 65536, 65536, 65536 * 4u == 0 ? 0xffffffffu : 0},
    };
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++)
        CHECK(hv_shm_publish(a, src, bad[i].w, bad[i].h, bad[i].stride) == 0, "refused: %s", bad[i].why);
    CHECK(hv_shm_publish(a, NULL, 64, 64, 256) == 0, "refused: no pixels");
    HvShmStats st; CHECK(hv_shm_stats(b, &st) == 0 && st.frames == 1 && st.rejected == 11 && st.width == 64 && st.height == 64, "counted: frames %llu rejected %llu, old picture stays %ux%u", (unsigned long long)st.frames, (unsigned long long)st.rejected, st.width, st.height);
    uint8_t *dst = NULL; size_t cap = 0; uint64_t seen = 0; uint32_t w, h;
    CHECK(hv_shm_read_frame_grow(b, &seen, &dst, &cap, &w, &h) == 1 && w == 64 && same(dst, 64, 64, 3), "the old picture is intact");
    size_t n = 77;
    CHECK(hv_shm_frame_bytes(3840, 2160, &n) == 0 && n == (size_t)3840 * 2160 * 4, "frame_bytes 4K");
    CHECK(hv_shm_frame_bytes(8192, 4320, &n) == 0 && n == HV_SHM_MAX_PIXEL_BYTES, "frame_bytes max");
    n = 77;
    CHECK(hv_shm_frame_bytes(8192, 4321, &n) == -1 && hv_shm_frame_bytes(0, 5, &n) == -1 && hv_shm_frame_bytes(0xffffffffu, 2, &n) == -1 && n == 77, "frame_bytes refusals leave *bytes alone");
    /* a file with a hostile header (the writer process is not trusted by the reader): width/height beyond the limits must not make the reader copy */
    free(src); free(ok); free(dst); hv_shm_close(a); hv_shm_close(b);
    int fd = open(path("rej.shm"), O_RDWR); CHECK(fd >= 0, "reopen raw");
    HvShm *c = NULL; CHECK(hv_shm_open(path("rej.shm"), &c) == 0, "open");
    uint32_t big[2] = {0x7fffffffu, 0x7fffffffu};   /* width, height sit after magic, version, lock, state, runner_pid, app_closed, (pad), heartbeat */
    uint32_t hdr[64]; CHECK(pread(fd, hdr, sizeof hdr, 0) == (ssize_t)sizeof hdr, "read header");
    for (unsigned off = 0; off < 60; off++) if (hdr[off] == 64 && hdr[off + 1] == 64) { pwrite(fd, big, sizeof big, (off_t)off * 4); break; }
    uint8_t tiny[16]; uint64_t sn = 0;
    CHECK(hv_shm_read_frame(c, &sn, tiny, sizeof tiny, &w, &h) == -1 && hv_shm_peek_size(c, &w, &h) == -1, "a header with an absurd size is not trusted (read and peek refuse)");
    close(fd); hv_shm_close(c);
}

static void test_resize(void) {
    printf("-- runtime resize, reader stays open\n");
    HvShm *a = NULL, *b = NULL;
    CHECK(hv_shm_create(path("rs.shm"), &a) == 0 && hv_shm_open(path("rs.shm"), &b) == 0, "create + open");
    static const uint32_t seq[][2] = {{1920, 1080}, {3840, 2160}, {1280, 720}, {2560, 1440}, {3840, 2160}, {1920, 1080}};
    uint8_t *dst = NULL; size_t cap = 0, cap_peak = 0; uint64_t seen = 0;
    uint64_t disk_4k = 0, disk_after = 0;
    for (unsigned i = 0; i < sizeof seq / sizeof *seq; i++) {
        uint32_t w = seq[i][0], h = seq[i][1];
        uint8_t *src = make(w, h, w * 4, 10 + i);
        uint32_t rw = 0, rh = 0;
        CHECK(hv_shm_publish(a, src, w, h, w * 4) == 1, "step %u: publish %ux%u", i, w, h);
        CHECK(hv_shm_read_frame_grow(b, &seen, &dst, &cap, &rw, &rh) == 1 && rw == w && rh == h && same(dst, w, h, 10 + i), "step %u: the reader sees %ux%u and the right pixels", i, w, h);
        CHECK(hv_shm_read_frame_grow(b, &seen, &dst, &cap, &rw, &rh) == 0, "step %u: nothing newer", i);
        if (cap > cap_peak) cap_peak = cap;
        if (i == 1) disk_4k = on_disk(path("rs.shm"));
        if (i == 5) disk_after = on_disk(path("rs.shm"));
        free(src);
    }
    CHECK(cap == cap_peak && cap == (size_t)3840 * 2160 * 4, "the reader buffer grew to the 4K picture and never needed more (%zu)", cap);
    HvShmStats st; CHECK(hv_shm_stats(b, &st) == 0 && st.frames == 6 && st.rejected == 0, "6 frames, none refused");
    printf("   file on disk: after 4K %.2f MiB, after returning to 1080p %.2f MiB (tail given back: %s)\n", mib(disk_4k), mib(disk_after), disk_after < disk_4k / 2 ? "yes" : "no / not supported here");
    CHECK(disk_4k >= (uint64_t)3840 * 2160 * 4 * 9 / 10, "4K really occupies about its picture size (%.2f MiB)", mib(disk_4k));
    CHECK(disk_4k < 40u * 1024 * 1024, "and nowhere near the 135 MiB maximum (%.2f MiB)", mib(disk_4k));
    free(dst); hv_shm_close(a); hv_shm_close(b);
}

static void test_open_checks(void) {
    printf("-- open checks\n");
    HvShm *a = NULL, *c = NULL;
    CHECK(hv_shm_create(path("oc.shm"), &a) == 0, "create");
    struct stat st; CHECK(stat(path("oc.shm"), &st) == 0 && (uint64_t)st.st_size == 16384u + (uint64_t)HV_SHM_MAX_PIXEL_BYTES, "file length = header + max (sparse)");
    CHECK(on_disk(path("oc.shm")) < 1024 * 1024, "and almost nothing is real before the first frame (%.3f MiB)", mib(on_disk(path("oc.shm"))));
    hv_shm_close(a);
    int fd = open(path("old.shm"), O_CREAT | O_RDWR, 0600); CHECK(fd >= 0 && ftruncate(fd, 16384 + (16 << 20)) == 0, "an old-layout (16 MiB) file");
    close(fd);
    CHECK(hv_shm_open(path("old.shm"), &c) != 0 && !c, "is refused by size");
}

int main(void) {
    const char *t = getenv("TMPDIR");
    snprintf(g_dir, sizeof g_dir, "%s/s-shm-size-XXXXXX", t && *t ? t : "/tmp");
    if (!mkdtemp(g_dir)) { perror("mkdtemp"); return 1; }
    test_sizes(); test_refusals(); test_resize(); test_open_checks();
    char cmd[300]; snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_dir);
    if (system(cmd) != 0) printf("(could not remove %s)\n", g_dir);
    printf("frame_shm_size: %d checks, %d failures\n", g_checks, g_fail);
    return g_fail != 0;
}

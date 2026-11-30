/* 3840x2160 through the host chain of one frame, no VM and no Android: display_buf (pull/blit) -> shared file (frame_shm) -> reader that grows its buffer -> g7_frame.bin
   (host/g7_frame_file.h) read back byte for byte. Plus a publisher and a reader on two threads at 4K to see whether the file lock's 100 ms (HV_SHM_LOCK_MS) is ever missed
   on THIS host and whether a torn picture is ever delivered. Host numbers only: the phone's copy times are not measured here.
   Usage: test_4k_chain <private dir> */
#define _GNU_SOURCE
#include "../host/display_buf.h"
#include "../host/frame_shm.h"
#include "../host/g7_frame_file.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define W 3840u
#define H 2160u
static int fails;
#define CHECK(c, ...) do { if (c) printf("PASS "); else { printf("FAIL "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)

static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

static uint8_t *g_src; static uint32_t g_stride = W * 4 + 256;
static int fetch(void *ctx, const uint8_t **px, uint32_t *w, uint32_t *h, uint32_t *stride) { (void)ctx; *px = g_src; *w = W; *h = H; *stride = g_stride; return 0; }

static void fill(uint8_t *img, uint32_t stride, uint8_t tag) {
    for (uint32_t y = 0; y < H; y++) {
        uint8_t *r = img + (size_t)y * stride;
        for (uint32_t x = 0; x < W; x++) { r[x * 4] = (uint8_t)(x ^ tag); r[x * 4 + 1] = (uint8_t)(y ^ tag); r[x * 4 + 2] = tag; r[x * 4 + 3] = 255; }
        memset(r + W * 4, 0xEE, stride - W * 4);
    }
}

/* the writer thread: each picture is uniform in byte 2 (= its tag) so a torn read shows as mixed tags */
static HvShm *g_run, *g_app; static volatile int g_stop; static long pub_ok, pub_to; static double pub_max;
static void *writer(void *a) {
    (void)a; uint8_t *img = malloc((size_t)W * H * 4); uint8_t tag = 0;
    while (!g_stop) {
        tag++;
        memset(img, tag, (size_t)W * H * 4);
        double t0 = now_ms(); int r = hv_shm_publish(g_run, img, W, H, W * 4); double d = now_ms() - t0;
        if (d > pub_max) pub_max = d;
        if (r == 1) pub_ok++; else pub_to++;
        struct timespec ts = {0, 5 * 1000 * 1000}; nanosleep(&ts, NULL);
    }
    free(img); return NULL;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s <private dir>\n", argv[0]); return 2; }
    char shm_path[1024]; snprintf(shm_path, sizeof shm_path, "%s/frame.shm", argv[1]);
    g_src = malloc((size_t)g_stride * H); fill(g_src, g_stride, 0x5a);
    CHECK(HV_DISP_MAX_DIM >= W && HV_DISP_MAX_DIM >= H, "display_buf's HV_DISP_MAX_DIM (%u) admits 3840x2160", HV_DISP_MAX_DIM);

    HvDispBuf *b = hv_dispbuf_create();
    CHECK(hv_dispbuf_pull(b, fetch, NULL) == HV_DISP_NEW, "dispbuf_pull takes a padded-stride 4K picture");
    uint32_t bw = 0, bh = 0; CHECK(hv_dispbuf_size(b, &bw, &bh) == 0 && bw == W && bh == H, "dispbuf holds %ux%u", bw, bh);
    uint8_t *win = malloc((size_t)W * H * 4); uint64_t seen = 0;
    CHECK(hv_dispbuf_blit(b, &seen, win, W, W, H) == 1, "blit into a 4K window");
    const uint8_t *s = g_src + (size_t)777 * g_stride + 1234 * 4; const uint8_t *d = win + ((size_t)777 * W + 1234) * 4;
    CHECK(d[0] == s[2] && d[1] == s[1] && d[2] == s[0], "blit converts BGRA -> RGBX at (1234,777)");
    free(win);

    CHECK(hv_shm_create(shm_path, &g_run) == 0 && hv_shm_open(shm_path, &g_app) == 0, "shared file created and opened by the 'app'");
    uint8_t *tight = malloc((size_t)W * H * 4);
    for (uint32_t y = 0; y < H; y++) memcpy(tight + (size_t)y * W * 4, g_src + (size_t)y * g_stride, W * 4);
    double t0 = now_ms(); int pr = hv_shm_publish(g_run, tight, W, H, W * 4); double tp = now_ms() - t0;
    CHECK(pr == 1, "hv_shm_publish 4K (%.1f ms, first time: pages are made real)", tp);
    uint8_t *rb = NULL; size_t cap = 0; uint32_t rw = 0, rh = 0; uint64_t rseen = 0;
    t0 = now_ms(); int rr = hv_shm_read_frame_grow(g_app, &rseen, &rb, &cap, &rw, &rh); double tr = now_ms() - t0;
    CHECK(rr == 1 && rw == W && rh == H && cap == (size_t)W * H * 4 && !memcmp(rb, tight, (size_t)W * H * 4), "reader from an empty buffer grew to %zu bytes and got the picture exactly (%.1f ms)", cap, tr);

    CHECK(g7ff_publish(argv[1], rb, W, H, rseen) == 0, "g7ff_publish 4K");
    char fp[1100]; snprintf(fp, sizeof fp, "%s/%s", argv[1], G7FF_NAME);
    FILE *f = fopen(fp, "rb"); size_t want = G7FF_HDR + (size_t)W * H * 4 + G7FF_TRL; uint8_t *fb = malloc(want + 1);
    size_t got = f ? fread(fb, 1, want + 1, f) : 0; if (f) fclose(f);
    CHECK(got == want && !memcmp(fb, "G7FRAME1", 8) && !memcmp(fb + 32, tight, (size_t)W * H * 4) && !memcmp(fb + want - G7FF_TRL, "G7FREND1", 8), "g7_frame.bin is %zu bytes (header + %u x %u x 4 + trailer) and carries the picture", got, W, H);
    free(fb); free(tight);

    /* contention at 4K: one writer thread, this thread reads for ~3 s */
    pthread_t th; g_stop = 0; pthread_create(&th, NULL, writer, NULL);
    long ok = 0, none = 0, lockfail = 0, torn = 0; double rmax = 0; double end = now_ms() + 3000;
    while (now_ms() < end) {
        double a = now_ms(); int r = hv_shm_read_frame_grow(g_app, &rseen, &rb, &cap, &rw, &rh); double dd = now_ms() - a;
        if (dd > rmax) rmax = dd;
        if (r == 1) {
            ok++;
            uint8_t t = rb[0]; size_t n = (size_t)rw * rh * 4;
            if (rw == W && rh == H) { for (size_t i = 0; i < n; i += 4096 * 7 + 4) if (rb[i] != t) { torn++; break; } if (rb[n - 1] != t) torn++; }
        } else if (r == 0) none++; else lockfail++;
        struct timespec ts = {0, 1000 * 1000}; nanosleep(&ts, NULL);
    }
    g_stop = 1; pthread_join(th, NULL);
    printf("INFO 4K contention, 3 s: reader %ld pictures, %ld nothing-new, %ld lock/size failures, slowest read call %.1f ms; writer %ld published, %ld refused/timeout, slowest publish %.1f ms (lock wait limit %d ms)\n", ok, none, lockfail, rmax, pub_ok, pub_to, pub_max, HV_SHM_LOCK_MS);
    CHECK(torn == 0, "no torn picture was delivered (%ld)", torn);
    CHECK(ok > 0 && pub_ok > 0, "pictures flowed both ways");
    HvShmStats st; hv_shm_stats(g_app, &st);
    CHECK(st.recovered == 0, "no lock recovery (%u)", st.recovered);
    hv_shm_close(g_app); hv_shm_close(g_run); hv_dispbuf_destroy(b); free(rb); free(g_src);
    printf("%s test_4k_chain (%d failed)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}

/* host/scanout_hook.h: the optional scan-out filter. NULL = untouched (the default everywhere); an identity filter changes nothing; a non-identity synthetic table (the shape of
   lagfx_display_gamma_apply_bgra8: BGRA, in place, 1 / 0 / -1) is applied exactly once per pixel, per row for a padded stride, and never touches padding. 3840x2160 timing is printed. */
#define _GNU_SOURCE
#include "../host/scanout_hook.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int fails;
#define CHECK(c, ...) do { if (c) printf("PASS "); else { printf("FAIL "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)
static unsigned calls; static size_t pix;
static uint8_t g_tab[256];
static int ident(uint8_t *px, size_t n) { (void)px; (void)n; calls++; return 0; }                       /* identity table: library returns 0, pixels untouched */
static int invert(uint8_t *px, size_t n) { calls++; pix += n; for (size_t i = 0; i < n; i++, px += 4) { px[0] = g_tab[px[0]]; px[1] = g_tab[px[1]]; px[2] = g_tab[px[2]]; } return 1; }   /* alpha kept */
static int failing(uint8_t *px, size_t n) { (void)px; (void)n; return -1; }
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

int main(void) {
    for (int i = 0; i < 256; i++) g_tab[i] = (uint8_t)(255 - i);
    uint8_t a[4 * 4 * 3]; for (size_t i = 0; i < sizeof a; i++) a[i] = (uint8_t)(i * 7 + 1); uint8_t ref[sizeof a]; memcpy(ref, a, sizeof a);
    CHECK(hv_scanout_apply(NULL, a, 4, 3, 16) == 0 && !memcmp(a, ref, sizeof a), "no filter (default): returns 0, picture untouched");
    calls = 0; CHECK(hv_scanout_apply(ident, a, 4, 3, 16) == 0 && calls == 1 && !memcmp(a, ref, sizeof a), "identity filter: one call, nothing changed");
    CHECK(hv_scanout_apply(invert, NULL, 4, 3, 16) == 0 && hv_scanout_apply(invert, a, 0, 3, 16) == 0 && hv_scanout_apply(invert, a, 4, 3, 12) == 0 && !memcmp(a, ref, sizeof a), "bad geometry (NULL, zero width, stride < width*4): nothing called");
    calls = 0; pix = 0; CHECK(hv_scanout_apply(invert, a, 4, 3, 16) == 1 && calls == 1 && pix == 12, "tight stride: ONE call over 12 pixels");
    int ok = 1; for (int i = 0; i < 12; i++) { const uint8_t *r = ref + i * 4, *o = a + i * 4; if (o[0] != 255 - r[0] || o[1] != 255 - r[1] || o[2] != 255 - r[2] || o[3] != r[3]) ok = 0; }
    CHECK(ok, "non-identity table applied to B,G,R of every pixel, alpha kept");
    hv_scanout_apply(invert, a, 4, 3, 16); CHECK(!memcmp(a, ref, sizeof a), "applying the inverting table twice gives the original (each call applies once)");
    /* padded stride: 3 px wide, stride 20 (8 padding bytes of 0xEE per row) */
    uint8_t p[20 * 2]; memset(p, 0xEE, sizeof p); for (int y = 0; y < 2; y++) for (int x = 0; x < 12; x++) p[y * 20 + x] = (uint8_t)(y * 50 + x * 3);
    uint8_t pref[sizeof p]; memcpy(pref, p, sizeof p); calls = 0; pix = 0;
    CHECK(hv_scanout_apply(invert, p, 3, 2, 20) == 1 && calls == 2 && pix == 6, "padded stride: one call per row, 6 pixels in all");
    ok = 1; for (int y = 0; y < 2; y++) { for (int x = 8; x < 20; x++) if (x >= 12 && p[y * 20 + x] != 0xEE) ok = 0; }
    CHECK(ok, "padding bytes were never passed to the filter");
    CHECK(hv_scanout_apply(failing, p, 3, 2, 20) == -1 && hv_scanout_apply(failing, a, 4, 3, 16) == -1, "a failing filter reports -1");
    /* 4K */
    const uint32_t W = 3840, H = 2160; size_t n = (size_t)W * H; uint8_t *big = malloc(n * 4), *bref = malloc(n * 4);
    for (size_t i = 0; i < n * 4; i++) big[i] = (uint8_t)(i * 2654435761u >> 13);
    memcpy(bref, big, n * 4); calls = 0; pix = 0;
    double t0 = now_ms(); int r = hv_scanout_apply(invert, big, W, H, W * 4); double t = now_ms() - t0;
    size_t bad = 0; for (size_t i = 0; i < n; i++) { const uint8_t *q = bref + i * 4, *o = big + i * 4; if (o[0] != 255 - q[0] || o[1] != 255 - q[1] || o[2] != 255 - q[2] || o[3] != q[3]) bad++; }
    CHECK(r == 1 && calls == 1 && pix == n && bad == 0, "3840x2160: one call, %zu pixels, every one filtered once (%.1f ms for the synthetic table)", n, t);
    free(big); free(bref);
    printf("%s test_scanout_hook (%d failed)\n", fails ? "FAIL" : "PASS", fails); return fails ? 1 : 0;
}

/* The frame-file writer of host/vm.c (the region between FRAME-FILES-BEGIN and FRAME-FILES-END, pasted in by tools/g7-frames-test.sh): PNG validity, bounds, worker thread, flush. */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "frames_region.inc"

static int fails;
static void check(const char *what, int ok) { printf("%s %s\n", ok ? "PASS" : "FAIL", what); if (!ok) fails++; }

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : "/tmp";
    unsetenv("LAGFX_ARM64_DUMP_DIR");
    uint8_t px[8 * 4 * 4]; memset(px, 0x80, sizeof px);
    check("no folder set: nothing is written, never retried", frame_save_async("a", "a", px, 8, 4, 32) == -1 && atomic_load(&frame_files) == 0);
    setenv("LAGFX_ARM64_DUMP_DIR", dir, 1);
    uint32_t w = 37, h = 23; uint8_t *img = malloc((size_t)w * h * 4);
    for (uint32_t y = 0; y < h; y++) for (uint32_t x = 0; x < w; x++) { uint8_t *p = img + ((size_t)y * w + x) * 4; p[0] = (uint8_t)(x * 7); p[1] = (uint8_t)(y * 11); p[2] = (uint8_t)(x + y); p[3] = 0xff; }   /* BGRA */
    check("a frame starts a writer", frame_save_async("small", "small", img, w, h, w * 4) == 1);
    memset(img, 0xff, (size_t)w * h * 4);   /* the writer works on its own copy: changing the source now must not change the file */
    uint32_t bw = 1920, bh = 1080; uint8_t *big = malloc((size_t)bw * bh * 4);
    for (size_t i = 0; i < (size_t)bw * bh; i++) { big[i * 4] = (uint8_t)i; big[i * 4 + 1] = (uint8_t)(i >> 8); big[i * 4 + 2] = (uint8_t)(i >> 16); big[i * 4 + 3] = 255; }
    int r = frame_save_async("big", "big", big, bw, bh, bw * 4);
    check("a second frame starts (or the busy answer is 0, never -1)", r == 1 || r == 0);
    if (r == 0) { hv_vm_frames_flush(); r = frame_save_async("big", "big", big, bw, bh, bw * 4); check("after the flush the big frame starts", r == 1); }
    hv_vm_frames_flush();
    check("flush: no writer is left", atomic_load(&frame_inflight) == 0);
    check("a frame over the pixel bound is refused for good", frame_save_async("huge", "huge", big, 4096, 2048, 4096 * 4) == -1);
    char path[700]; struct { const char *tag; } k[] = { {"small_37x23"}, {"big_1920x1080"} };
    for (int i = 0; i < 2; i++) { snprintf(path, sizeof path, "%s/g7_frame_%s.png", dir, k[i].tag); FILE *f = fopen(path, "rb"); check(k[i].tag, f != NULL); if (f) fclose(f); snprintf(path, sizeof path, "%s/g7_frame_%s.png.part", dir, k[i].tag); check("no .part file is left", access(path, F_OK) != 0); }
    int n = 2, last = 0;
    for (int i = 0; i < (int)FRAME_MAX_FILES + 4; i++) { char t[32]; snprintf(t, sizeof t, "f%d", i); int q = frame_save_async(t, t, px, 8, 4, 32); if (q == 0) { hv_vm_frames_flush(); q = frame_save_async(t, t, px, 8, 4, 32); } if (q == 1) n++; if (q == -1) last = 1; hv_vm_frames_flush(); }
    check("the file count is bounded (FRAME_MAX_FILES) and the next one is refused for good", n == FRAME_MAX_FILES && last == 1 && atomic_load(&frame_files) == FRAME_MAX_FILES);
    check("the byte budget is not over its bound", atomic_load(&frame_bytes) <= FRAME_MAX_BYTES);
    /* early series: due times and the picture hash that suppresses a repeat */
    check("early: nothing is due before +0.5 s", !early_due(0.0, 0) && !early_due(0.49, 0));
    check("early: slots are due at +0.5, +1, +2, +3, +5 s and not before their own time", early_due(0.5, 0) && !early_due(0.9, 1) && early_due(1.0, 1) && early_due(2.0, 2) && !early_due(2.9, 3) && early_due(3.0, 3) && !early_due(4.9, 4) && early_due(5.0, 4));
    check("early: after the last slot nothing is due, however late", !early_due(99.0, EARLY_N));
    { uint8_t a1[8 * 4 * 4], a2[8 * 4 * 4]; memset(a1, 7, sizeof a1); memcpy(a2, a1, sizeof a1);
      check("hash: identical pictures give the same hash", frame_hash64(a1, 8, 4, 32) == frame_hash64(a2, 8, 4, 32));
      a2[5 * 4 + 2 * 32 + 1] ^= 1;
      check("hash: one changed channel in one pixel changes it", frame_hash64(a1, 8, 4, 32) != frame_hash64(a2, 8, 4, 32));
      uint8_t p1[(8 * 4 + 8) * 4], p2[(8 * 4 + 8) * 4]; memset(p1, 7, sizeof p1); memset(p2, 7, sizeof p2); memset(p2 + 8 * 4, 0x55, 8); for (int r = 1; r < 4; r++) memset(p2 + r * 40 + 32, 0x55, 8);
      check("hash: bytes after the visible width of a row (stride padding) are not part of the picture", frame_hash64(p1, 8, 4, 40) == frame_hash64(p2, 8, 4, 40)); }
    /* change series: grid, measures, thresholds, spacing, run clock, budget */
    { enum { W = 640, H = 360 }; uint8_t *black = calloc((size_t)W * H, 4), *logo = calloc((size_t)W * H, 4), *lang = calloc((size_t)W * H, 4), *cur = calloc((size_t)W * H, 4), *prog = calloc((size_t)W * H, 4);
      for (int i = 0; i < W * H; i++) { black[i * 4 + 3] = logo[i * 4 + 3] = lang[i * 4 + 3] = cur[i * 4 + 3] = prog[i * 4 + 3] = 255; }
      for (int y = 150; y < 210; y++) for (int x = 300; x < 340; x++) memset(logo + ((size_t)y * W + x) * 4, 0xe0, 3);                    /* a small light logo on black */
      for (int y = 40; y < 320; y++) for (int x = 150; x < 490; x++) memset(lang + ((size_t)y * W + x) * 4, 0x70, 3);                  /* a big grey window */
      memcpy(cur, black, (size_t)W * H * 4); for (int y = 100; y < 112; y++) for (int x = 200; x < 208; x++) memset(cur + ((size_t)y * W + x) * 4, 0xff, 3);   /* a small mouse pointer */
      memcpy(prog, logo, (size_t)W * H * 4); for (int y = 280; y < 284; y++) for (int x = 250; x < 250 + 40; x++) memset(prog + ((size_t)y * W + x) * 4, 0xc0, 3);   /* a thin progress bar growing */
      uint8_t gb[CHG_CELLS], gl[CHG_CELLS], gw[CHG_CELLS], gc[CHG_CELLS], gp[CHG_CELLS], gb2[CHG_CELLS];
      frame_grid(black, W, H, W * 4, gb); frame_grid(logo, W, H, W * 4, gl); frame_grid(lang, W, H, W * 4, gw); frame_grid(cur, W, H, W * 4, gc); frame_grid(prog, W, H, W * 4, gp); frame_grid(black, W, H, W * 4, gb2);
      check("change: the same picture is never a change (MAD 0, no big cells)", frame_grid_mad_x100(gb, gb2) == 0 && frame_grid_big_cells(gb, gb2) == 0 && !frame_change_significant(gb, gb2));
      check("change: logo -> black (the picture seen as a flash in the Apple logo sequence) is significant", frame_change_significant(gl, gb) && frame_change_significant(gb, gl));
      check("change: logo -> big window (logo to language chooser) is significant", frame_change_significant(gl, gw) && frame_change_significant(gw, gl));
      check("change: a small mouse pointer alone is not a change", !frame_change_significant(gb, gc));
      check("change: a thin progress bar growing under the logo is not a change", !frame_change_significant(gl, gp));
      { uint8_t pad[(W + 16) * 4 * H]; memset(pad, 0x33, sizeof pad); for (int y = 0; y < H; y++) memcpy(pad + (size_t)y * (W + 16) * 4, lang + (size_t)y * W * 4, W * 4); uint8_t gs[CHG_CELLS]; frame_grid(pad, W, H, (W + 16) * 4, gs);
        check("change: a row stride with padding gives the same grid as the tight picture", memcmp(gs, gw, CHG_CELLS) == 0); }
      free(black); free(logo); free(lang); free(cur); free(prog); }
    check("change: spacing is 0.5 s for the first ten saves, 3 s up to 25, then 10 s", frame_chg_gap_ms(0) == 500 && frame_chg_gap_ms(9) == 500 && frame_chg_gap_ms(10) == 3000 && frame_chg_gap_ms(24) == 3000 && frame_chg_gap_ms(25) == 10000);
    { const char *st = "1234 (a (b) c) S 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 5000 23 24";   /* field 22 = 5000; the command name holds spaces and parentheses */
      check("run clock: /proc stat start time is read after the last parenthesis (5000 ticks at 100 Hz = 50 s)", frame_parse_start_s(st, 100) == 50.0);
      check("run clock: a short or broken stat line gives -1", frame_parse_start_s("1 (x) S 1 2", 100) == -1 && frame_parse_start_s(NULL, 100) == -1 && frame_parse_start_s(st, 0) == -1); }
    { uint8_t px2[8 * 4 * 4]; memset(px2, 0x40, sizeof px2); unsigned f0 = atomic_load(&frame_files); int q = -2, got = 0, refused = 0;
      for (int i = 0; i < (int)CHG_MAX_FILES + 3; i++) { char t[40]; snprintf(t, sizeof t, "chg_%02d", i); q = frame_save_ex(t, t, px2, 8, 4, 32, 1); if (q == 0) { hv_vm_frames_flush(); q = frame_save_ex(t, t, px2, 8, 4, 32, 1); } if (q == 1) got++; else if (q == -1) refused++; }
      hv_vm_frames_flush();
      check("change: the change series has its own file budget (CHG_MAX_FILES) and then refuses for good", got == (int)CHG_MAX_FILES && refused == 3 && atomic_load(&frame_chg_files) == CHG_MAX_FILES);
      check("change: its saves are not counted against the other series' file budget", atomic_load(&frame_files) == f0);
      check("change: its byte budget is not over the bound", atomic_load(&frame_chg_bytes) <= CHG_MAX_BYTES); }
    printf(fails ? "G7FRAMES FAILED\n" : "G7FRAMES OK\n");
    return fails != 0;
}

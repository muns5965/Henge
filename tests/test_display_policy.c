#include "../host/display_select.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL %s\n", m); fails++; } } while (0)
static unsigned long long g_epoch = 1;
static HvDpShow step(HvDisplayPolicy *s, int ok, int black, int hold_on, int hold_have, int lost, unsigned long long gen, unsigned long long ms, int *ch) { HvDpIn in = { ok, black, hold_on, hold_have, lost, gen, ms, g_epoch }; return hv_dp_decide(s, &in, ch); }
/* --- selection with real buffers --- */
static uint8_t bootpx[4 * 4 * 4]; static int boot_have, boot_calls;
static int boot_cb(void *ctx, HvDsPic *o) { (void)ctx; boot_calls++; if (!boot_have) return -1; o->px = bootpx; o->w = 4; o->h = 4; o->stride = 16; return 0; }
static int filt_calls; static int filt(uint8_t *px, size_t n) { filt_calls++; for (size_t i = 0; i < n * 4; i++) px[i] ^= 0x80; return 1; }
int main(void) {
    HvDisplayPolicy s; int ch; hv_dp_reset(&s);
    CHECK(step(&s, 0, 0, 0, 0, 0, 0, 0, &ch) == HV_DP_SHOW_BOOT && s.state == HV_DP_ST_BOOT && ch == 1, "no surface before any picture: boot framebuffer, first frame logged");
    CHECK(step(&s, 0, 0, 0, 0, 0, 0, 100, &ch) == HV_DP_SHOW_BOOT && ch == 0, "same state: no new log line");
    CHECK(step(&s, 1, 1, 0, 0, 0, 1, 200, &ch) == HV_DP_SHOW_BOOT && !s.valid_seen && s.black_before_valid == 1, "a first swap that is black is NOT a valid picture");
    CHECK(step(&s, 1, 1, 1, 0, 0, 1, 300, &ch) == HV_DP_SHOW_BOOT, "hold ON, nothing held, before a valid picture: boot framebuffer");
    CHECK(step(&s, 1, 0, 0, 0, 0, 2, 400, &ch) == HV_DP_SHOW_PVG && s.valid_seen && s.state == HV_DP_ST_PVG_NEW && s.pvg_fresh == 1, "first non-black surface: PVG, valid, fresh");
    CHECK(step(&s, 1, 0, 0, 0, 0, 2, 500, &ch) == HV_DP_SHOW_PVG && s.pvg_fresh == 1 && s.pvg_repeat == 1, "same swap read again: a repeat, not a new frame");
    CHECK(step(&s, 1, 0, 0, 0, 0, 3, 600, &ch) == HV_DP_SHOW_PVG && s.pvg_fresh == 2, "next swap: fresh");
    CHECK(step(&s, 1, 1, 0, 0, 0, 4, 700, &ch) == HV_DP_SHOW_PVG && s.state == HV_DP_ST_PVG_BLACK && ch == 1, "black after a valid picture: shown as black, NOT the boot framebuffer");
    CHECK(step(&s, 1, 1, 0, 1, 0, 4, 800, &ch) == HV_DP_SHOW_PVG && s.state == HV_DP_ST_PVG_BLACK, "hold OFF: a held copy is never used");
    CHECK(step(&s, 1, 1, 0, 0, 1, 4, 900, &ch) == HV_DP_SHOW_PVG && s.state == HV_DP_ST_PVG_BLACK_GPU_LOST && ch == 1, "black with the GPU lost: its own state");
    CHECK(step(&s, 1, 1, 1, 1, 1, 4, 1000, &ch) == HV_DP_SHOW_HELD && s.state == HV_DP_ST_HELD, "hold ON and a picture held: the old picture (HELD, not new)");
    CHECK(step(&s, 1, 0, 1, 1, 0, 5, 1100, &ch) == HV_DP_SHOW_PVG && s.state == HV_DP_ST_PVG_NEW, "a new non-black picture ends the hold");
    CHECK(step(&s, 0, 0, 0, 0, 0, 5, 2000, &ch) == HV_DP_SHOW_KEEP && s.state == HV_DP_ST_READ_FAILED && ch == 1 && s.valid_seen, "read failure after a valid picture: no new frame, NOT the boot framebuffer");
    CHECK(step(&s, 0, 0, 0, 0, 0, 5, 62000, &ch) == HV_DP_SHOW_KEEP && s.valid_seen && s.fail_longest_ms == 60000, "a read failure lasting a minute is still not a reason to go back: keep (longest failure logged)");
    CHECK(step(&s, 1, 0, 0, 0, 0, 6, 63000, &ch) == HV_DP_SHOW_PVG && s.valid_seen, "the surface reads again: PVG");
    CHECK(step(&s, 0, 0, 0, 0, 0, 6, 64000, &ch) == HV_DP_SHOW_KEEP && step(&s, 0, 0, 1, 1, 0, 6, 64100, &ch) == HV_DP_SHOW_HELD, "read failure with hold ON: the old picture");
    g_epoch = 2;
    CHECK(step(&s, 0, 0, 0, 0, 0, 6, 64200, &ch) == HV_DP_SHOW_BOOT && !s.valid_seen && s.gone_resets == 1 && s.state == HV_DP_ST_BOOT, "the guest announced its display again: the old valid picture no longer counts, boot framebuffer allowed");
    CHECK(step(&s, 1, 1, 0, 0, 0, 7, 64300, &ch) == HV_DP_SHOW_BOOT, "after that a black surface is again not a valid picture");
    CHECK(step(&s, 1, 0, 0, 0, 0, 8, 64400, &ch) == HV_DP_SHOW_PVG && s.valid_epoch == 2 && step(&s, 1, 1, 0, 0, 0, 9, 64500, &ch) == HV_DP_SHOW_PVG, "a valid picture in the new epoch: black after it is shown as black again");
    g_epoch = 3;
    CHECK(step(&s, 1, 0, 0, 0, 0, 10, 64600, &ch) == HV_DP_SHOW_PVG && s.gone_resets == 2 && s.valid_seen, "a re-announcement with a readable non-black surface: straight to the new picture");
    g_epoch = 1;
    hv_dp_reset(&s); hv_dp_note_direct(&s, g_epoch);
    CHECK(s.valid_seen && s.direct_frames == 1 && step(&s, 1, 1, 0, 0, 0, 1, 0, &ch) == HV_DP_SHOW_PVG, "a direct GPU frame counts as a valid picture: later black is shown as black");
    hv_dp_reset(&s);
    CHECK(!s.valid_seen && step(&s, 1, 1, 0, 0, 0, 0, 0, &ch) == HV_DP_SHOW_BOOT, "after reset (machine restart) black is not valid");

    /* selection: real pixels */
    HvDisplayPolicy pol; hv_dp_reset(&pol); HvSurfaceHold hold; memset(&hold, 0, sizeof hold);
    uint8_t *surf = calloc(8 * 8, 4); HvDsPic o;
    HvDsIn in = { .pol = &pol, .hold = &hold, .surf = surf, .sw = 8, .sh = 8, .boot = boot_cb };
    memset(bootpx, 0x11, sizeof bootpx); boot_have = 1;
    in.surf_ok = 1; in.gen = 1; in.now_ms = 0;
    CHECK(hv_display_select(&in, &o) == 0 && o.kind == HV_DS_BOOT && o.px == bootpx && o.w == 4, "select: black first swap -> the boot framebuffer's pixels");
    surf[4 * 9 + 1] = 0x40; in.gen = 2;   /* one non-black pixel */
    CHECK(hv_display_select(&in, &o) == 0 && o.kind == HV_DS_PVG && o.px == surf && o.w == 8 && o.stride == 32 && hold.stored == 0, "select: non-black surface -> the surface itself; hold OFF stores nothing");
    in.filter = filt; in.gen = 3;
    CHECK(hv_display_select(&in, &o) == 0 && filt_calls == 1 && surf[4 * 9 + 1] == (0x40 ^ 0x80), "select: the scan-out filter runs exactly once on a shown non-black picture");
    memset(surf, 0, 8 * 8 * 4); in.gen = 4; boot_calls = 0;
    CHECK(hv_display_select(&in, &o) == 0 && o.kind == HV_DS_PVG_BLACK && o.px == surf && boot_calls == 0 && filt_calls == 1, "select: black after valid -> the black surface, boot framebuffer not even asked, no filter");
    in.surf_ok = 0; in.now_ms = 1000;
    CHECK(hv_display_select(&in, &o) == -1 && o.kind == HV_DS_KEEP && boot_calls == 0, "select: read failure after valid -> no new frame, boot framebuffer not asked");
    in.now_ms = 100000;
    CHECK(hv_display_select(&in, &o) == -1 && o.kind == HV_DS_KEEP && boot_calls == 0, "select: still failing much later -> still no boot framebuffer");
    in.epoch = 1;
    CHECK(hv_display_select(&in, &o) == 0 && o.kind == HV_DS_BOOT && boot_calls == 1, "select: display announced again -> boot framebuffer");
    /* hold ON: stored copy is the filtered picture and survives the source changing */
    hv_dp_reset(&pol); in.hold_on = 1; in.surf_ok = 1; in.filter = NULL; in.now_ms = 0; in.gen = 10; surf[0] = 0x7f;
    CHECK(hv_display_select(&in, &o) == 0 && o.kind == HV_DS_PVG && hold.stored == 1, "select: hold ON stores the shown picture");
    memset(surf, 0, 8 * 8 * 4); in.gen = 11;
    CHECK(hv_display_select(&in, &o) == 0 && o.kind == HV_DS_HELD && o.px != surf && o.px[0] == 0x7f && o.w == 8 && hold.held_frames == 1, "select: hold ON + black -> the kept picture's pixels, counted as held");
    /* no boot framebuffer at all, black before valid: the black surface is the only picture */
    hv_dp_reset(&pol); in.hold_on = 0; boot_have = 0; in.gen = 20;
    CHECK(hv_display_select(&in, &o) == 0 && o.kind == HV_DS_PVG_BLACK, "select: no boot framebuffer -> the black surface as the last resort");
    in.surf_ok = 0;
    CHECK(hv_display_select(&in, &o) == -1 && o.kind == HV_DS_NONE, "select: nothing at all -> no picture");
    hv_surface_hold_free(&hold); free(surf);
    printf("%s test_display_policy\n", fails ? "FAIL" : "PASS"); return fails != 0;
}

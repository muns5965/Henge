#include "../host/display_policy.h"
#include <stdio.h>
static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL %s\n", m); fails++; } } while (0)
static HvDpShow step(HvDisplayPolicy *s, int ok, int black, int hold_on, int hold_have, int lost, int *ch) { HvDpIn in = { ok, black, hold_on, hold_have, lost }; return hv_dp_decide(s, &in, ch); }
int main(void) {
    HvDisplayPolicy s; int ch; hv_dp_reset(&s);
    CHECK(step(&s, 0, 0, 0, 0, 0, &ch) == HV_DP_SHOW_BOOT && s.state == HV_DP_ST_BOOT && ch == 1, "no surface before any picture: boot framebuffer, first frame logged");
    CHECK(step(&s, 0, 0, 0, 0, 0, &ch) == HV_DP_SHOW_BOOT && ch == 0, "same state: no new log line");
    CHECK(step(&s, 1, 1, 0, 0, 0, &ch) == HV_DP_SHOW_BOOT && !s.valid_seen && s.black_before_valid == 1, "a first swap that is black is NOT a valid picture: still the boot framebuffer");
    CHECK(step(&s, 1, 1, 1, 0, 0, &ch) == HV_DP_SHOW_BOOT && s.state == HV_DP_ST_BOOT, "hold ON with nothing held, before a valid picture: boot framebuffer");
    CHECK(step(&s, 1, 0, 0, 0, 0, &ch) == HV_DP_SHOW_PVG && s.valid_seen && s.state == HV_DP_ST_PVG_NEW && ch == 1, "first non-black surface: PVG, valid");
    CHECK(step(&s, 1, 1, 0, 0, 0, &ch) == HV_DP_SHOW_PVG && s.state == HV_DP_ST_PVG_BLACK && ch == 1, "black after a valid picture: shown as black, NOT the boot framebuffer");
    CHECK(step(&s, 1, 1, 0, 1, 0, &ch) == HV_DP_SHOW_PVG && s.state == HV_DP_ST_PVG_BLACK, "hold OFF: a held copy is never used");
    CHECK(step(&s, 1, 1, 0, 0, 1, &ch) == HV_DP_SHOW_PVG && s.state == HV_DP_ST_PVG_BLACK_GPU_LOST && ch == 1, "black with the GPU lost: its own state");
    CHECK(step(&s, 1, 1, 1, 1, 1, &ch) == HV_DP_SHOW_HELD && s.state == HV_DP_ST_HELD, "hold ON and a picture held: the old picture, state HELD (not new)");
    CHECK(step(&s, 1, 0, 1, 1, 0, &ch) == HV_DP_SHOW_PVG && s.state == HV_DP_ST_PVG_NEW, "a new non-black picture ends the hold");
    CHECK(step(&s, 0, 0, 0, 0, 0, &ch) == HV_DP_SHOW_BOOT && s.state == HV_DP_ST_READ_FAILED && ch == 1, "read failure after a valid picture: its own state, boot framebuffer (no PVG picture exists)");
    CHECK(step(&s, 0, 0, 1, 1, 0, &ch) == HV_DP_SHOW_HELD && s.state == HV_DP_ST_HELD, "read failure with hold ON: the old picture");
    CHECK(s.n[HV_DP_ST_PVG_NEW] == 2 && s.n[HV_DP_ST_PVG_BLACK] == 2 && s.n[HV_DP_ST_PVG_BLACK_GPU_LOST] == 1 && s.n[HV_DP_ST_HELD] == 2 && s.n[HV_DP_ST_READ_FAILED] == 1 && s.n[HV_DP_ST_BOOT] == 4, "per-state frame counters");
    CHECK(s.transitions == 7, "transition count");
    hv_dp_reset(&s);
    CHECK(!s.valid_seen && s.state == HV_DP_ST_BOOT && step(&s, 1, 1, 0, 0, 0, &ch) == HV_DP_SHOW_BOOT, "after a machine restart (reset) black is again not a valid picture");
    printf("%s test_display_policy\n", fails ? "FAIL" : "PASS"); return fails != 0;
}

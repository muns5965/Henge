/* Bounded open loop and move rate limit of host/touch_input.c: a guest pointer that never gets where we aim must not make the module send moves forever.
   The guest is a model (cursor position, acceleration, ignore / freeze / jitter modes); time is simulated (10 ms ticks). Nothing here says anything about a real guest. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../host/touch_input.h"

static int bad;
#define EXPECT(c, ...) do { int ok_ = !!(c); printf("%s ", ok_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!ok_) bad++; } while (0)
static int gx, gy, nmoves, nclicks, mode, maxev;   /* mode: 0 follows 1:1, 1 ignores moves, 2 follows but the feedback is a jitter between two points, 3 follows with x1.7 acceleration */
static int64_t sumabs;
static void mv(int dx, int dy) {
    nmoves++; sumabs += abs(dx) + abs(dy); if (abs(dx) > maxev) maxev = abs(dx); if (abs(dy) > maxev) maxev = abs(dy);
    if (mode == 1) return;
    double a = mode == 3 ? 1.7 : 1.0;
    gx += (int)lround(dx * a); gy += (int)lround(dy * a);
    gx = gx < 0 ? 0 : gx > 1919 ? 1919 : gx; gy = gy < 0 ? 0 : gy > 1079 ? 1079 : gy;
}
static void bt(int b, int d) { (void)b; if (d) nclicks++; }
static HvInputSink SK = {NULL, mv, bt, NULL, NULL, NULL};
/* run ms of simulated time: feed the guest's pointer, tick */
static void run(HvTouch *t, int64_t *now, int ms, int known) {
    for (int e = *now + ms; *now < e; *now += 10) {
        int fx = gx, fy = gy;
        if (mode == 2) { fx = (*now / 10) % 2 ? 100 : 130; fy = 100; }
        hv_touch_pointer(t, known, fx, fy);
        hv_touch_tick(t, *now);
    }
}
static void fresh(HvTouch *t) { hv_touch_init(t, &SK); hv_touch_set_display(t, 1920, 1080); hv_touch_set_view(t, 0, 0, 1920, 1080); gx = gy = 0; nmoves = nclicks = 0; sumabs = 0; }

int main(void) {
    HvTouch t; int64_t now = 1000; HvTouchDiag d;

    /* 1. a healthy guest (accelerated x1.7, so the closed loop needs several steps) arrives and never leaves the closed loop */
    mode = 3; fresh(&t);
    hv_touch_event(&t, HV_TOUCH_DOWN, 0, 1500, 800, now); run(&t, &now, 3000, 1); hv_touch_diag(&t, &d);
    EXPECT(abs(gx - 1500) <= 2 && abs(gy - 800) <= 2 && !d.open_loop && d.open_count == 0 && d.loop_steps == 0, "healthy guest: arrives (%d,%d), no open-loop episode, budget cleared", gx, gy);
    int m0 = nmoves; run(&t, &now, 5000, 1);
    EXPECT(nmoves == m0, "healthy guest at rest: no further moves (%d)", nmoves - m0);
    hv_touch_event(&t, HV_TOUCH_UP, 0, 1500, 800, now);

    /* 2. the guest ignores the mouse and its pointer feedback is alive but frozen at 0,0: bounded, whatever the finger does */
    mode = 1; fresh(&t); now = 1000;
    hv_touch_event(&t, HV_TOUCH_DOWN, 0, 1500, 800, now); run(&t, &now, 60000, 1);
    EXPECT(nmoves <= 40, "ignored mouse, frozen feedback, finger held 60 s: %d moves (bound 40)", nmoves);

    /* 3. the guest ignores the mouse and gives NO feedback (known = 0): home once, dead-reckon once */
    mode = 1; fresh(&t); now = 1000;
    hv_touch_event(&t, HV_TOUCH_DOWN, 0, 1500, 800, now); run(&t, &now, 60000, 0);
    EXPECT(nmoves <= 30 && sumabs <= 2 * (1920 + 1080) + 1000, "no feedback at all, 60 s: %d moves, %lld units (one overshooting home in 200-unit chunks, then 200-unit steps once)", nmoves, (long long)sumabs);

    /* 4. feedback that jitters between two points (alive, never arrives): the closed loop budget runs out, open-loop episodes back off 4 s, 8 s, 16 s, 32 s */
    mode = 2; fresh(&t); now = 1000;
    hv_touch_event(&t, HV_TOUCH_DOWN, 0, 1500, 800, now); run(&t, &now, 3000, 1); hv_touch_diag(&t, &d);
    int first3 = nmoves;
    EXPECT(first3 <= HV_TOUCH_LOOP_BUDGET + 30 && d.open_count >= 1, "jittering feedback: after 3 s %d moves (budget %d), open-loop episodes %u", first3, HV_TOUCH_LOOP_BUDGET, d.open_count);
    run(&t, &now, 117000, 1); hv_touch_diag(&t, &d);
    EXPECT(nmoves <= 320, "jittering feedback, 2 min: %d moves in total (back-off keeps it small, each episode = one chunked home + one pass; flood would be ~2400)", nmoves);
    EXPECT(d.open_count >= 3 && d.open_count <= 8, "episodes so far %u (back-off doubles the length)", d.open_count);

    /* 5. recovery: the same stuck guest starts to behave; a confirmed arrival clears the back-off */
    mode = 0; gx = 100; gy = 100; run(&t, &now, 40000, 1); hv_touch_diag(&t, &d);
    EXPECT(abs(gx - 1500) <= 2 && abs(gy - 800) <= 2 && !d.open_loop && d.loop_steps == 0, "guest recovers: pointer arrives at the aim (%d,%d), budget and back-off cleared", gx, gy);

    /* 6. the click still goes out while open loop (it waits at most HV_TOUCH_CLICK_WAIT_MS) */
    mode = 1; fresh(&t); now = 1000;
    hv_touch_event(&t, HV_TOUCH_DOWN, 0, 900, 500, now); run(&t, &now, 100, 1); hv_touch_event(&t, HV_TOUCH_UP, 0, 900, 500, now); run(&t, &now, 1000, 1);
    EXPECT(nclicks == 1, "a tap on an ignoring guest still yields exactly one click (%d), bounded moves %d", nclicks, nmoves);

    /* 7. rate limit: 1000 far-apart aims in one instant, dead reckoning: no more than burst + refill come out */
    mode = 0; fresh(&t); now = 1000;
    hv_touch_event(&t, HV_TOUCH_DOWN, 0, 10, 10, now); hv_touch_pointer(&t, 0, 0, 0); hv_touch_tick(&t, now);
    int base = nmoves;
    for (int i = 0; i < 1000; i++) { hv_touch_event(&t, HV_TOUCH_MOVE, 0, i & 1 ? 1900.f : 20.f, i & 1 ? 1000.f : 30.f, now); hv_touch_tick(&t, now); }
    EXPECT(nmoves - base <= HV_TOUCH_RATE_BURST, "1000 aims at the same millisecond: %d moves sent (burst limit %d)", nmoves - base, HV_TOUCH_RATE_BURST);
    hv_touch_diag(&t, &d);
    EXPECT(d.rate_limited > 0, "the refusals are counted (%u)", d.rate_limited);
    int b2 = nmoves; for (int i = 0; i < 100; i++) { now += 10; hv_touch_tick(&t, now); }
    EXPECT(nmoves - b2 <= 1000 / 10 * HV_TOUCH_RATE_HZ / 1000 + 2 + 40, "one more second of ticks: at most refill-rate many moves (%d)", nmoves - b2);
    /* the refused error is not lost: the pointer ends where the last aim was */
    run(&t, &now, 3000, 0);
    EXPECT(abs(gx - 1899) <= 2 && abs(gy - 999) <= 2, "after the burst the dead-reckoned pointer still reaches the last aim (%d,%d)", gx, gy);

    /* ---- dead reckoning: re-homing with overshoot, a learned gain, re-home before long travel (guest: x1.7 acceleration, clamped at the edges) ---- */
    /* 8. home = chunks of at most STEP_MAX, total overshoot >= the display, ends in the corner even from the far corner */
    mode = 0; fresh(&t); now = 1000; gx = 1919; gy = 1079; maxev = 0;
    hv_touch_event(&t, HV_TOUCH_DOWN, 0, 960, 540, now); hv_touch_pointer(&t, 0, 0, 0); hv_touch_tick(&t, now);
    EXPECT(maxev <= HV_TOUCH_STEP_MAX && maxev > 0, "home: no single event larger than %d (largest %d)", HV_TOUCH_STEP_MAX, maxev);
    hv_touch_diag(&t, &d);
    EXPECT(abs(gx - 960) <= 2 && abs(gy - 540) <= 2 && d.pointer_known && !d.pointer_confirmed, "home from the far corner, then dead reckoning: guest at %d,%d, and the module calls it an estimate (confirmed=%d)", gx, gy, d.pointer_confirmed);
    /* 9. a rate limit that cannot take the whole home sends nothing of it (no half home) */
    mode = 0; fresh(&t); now = 1000; gx = 700; gy = 500;
    hv_touch_event(&t, HV_TOUCH_DOWN, 0, 960, 540, now); hv_touch_pointer(&t, 0, 0, 0);
    t.tok_init = 1; t.tokens = 3; t.tok_ms = now; nmoves = 0; hv_touch_tick(&t, now);
    EXPECT(nmoves == 0 && gx == 700, "3 tokens left: the home (needs more) is not sent in part (%d moves)", nmoves);
    run(&t, &now, 2000, 0);
    EXPECT(abs(gx - 960) <= 2 && abs(gy - 540) <= 2, "...and goes out whole a little later (guest at %d,%d)", gx, gy);
    /* 10. gain learning: the closed loop on a x1.7 guest learns ~1.7; then the feedback goes away and a NEW target is dead-reckoned within a few pixels */
    mode = 3; fresh(&t); now = 1000;
    hv_touch_event(&t, HV_TOUCH_DOWN, 0, 1500, 800, now); run(&t, &now, 3000, 1); hv_touch_diag(&t, &d);
    EXPECT(d.gain > 1.45 && d.gain < 1.95 && d.gain_samples >= 1, "gain learned from live feedback on a x1.7 guest: %.2f (%d samples)", d.gain, d.gain_samples);
    hv_touch_event(&t, HV_TOUCH_UP, 0, 1500, 800, now); now += 2000;
    hv_touch_event(&t, HV_TOUCH_DOWN, 0, 400, 300, now); run(&t, &now, 3000, 0); hv_touch_diag(&t, &d);
    EXPECT(abs(gx - 400) <= 3 && abs(gy - 300) <= 3, "feedback gone: dead reckoning with the learned gain lands at %d,%d (wanted 400,300; at gain 1.0 it would be ~%d,%d)", gx, gy, (int)lround(400 * 1.7), (int)lround(300 * 1.7));
    EXPECT(!d.pointer_confirmed && d.pointer_known, "...and it is still only an estimate (pointer_confirmed %d)", d.pointer_confirmed);
    /* 11. the same without any learning: a x1.7 guest dead-reckoned at gain 1.0 misses by a lot (shows what the gain fixes) */
    mode = 3; fresh(&t); now = 1000;
    hv_touch_event(&t, HV_TOUCH_DOWN, 0, 400, 300, now); run(&t, &now, 3000, 0); hv_touch_diag(&t, &d);
    EXPECT(d.gain == 1.0 && abs(gx - 400) > 100, "no gain learned (%.2f): a x1.7 guest ends at %d,%d, far from 400,300 (the error the estimate cannot see)", d.gain, gx, gy);
    /* 12. gain samples ignore edge clamps and wild jumps */
    mode = 0; fresh(&t); now = 1000; t.gain = 1.0;
    hv_touch_pointer(&t, 1, 5, 5); t.acc_dx = 50; t.acc_dy = 50; hv_touch_pointer(&t, 1, 0, 0);
    EXPECT(t.gain_n == 0, "a move that ended clamped at the edge gives no gain sample");
    hv_touch_pointer(&t, 1, 500, 500); t.acc_dx = 100; t.acc_dy = 0; hv_touch_pointer(&t, 1, 1500, 500);
    EXPECT(t.gain_n == 0, "a x10 jump is not a gain (ignored)");
    /* 13. re-home before a long travel: a run of far-apart targets under no feedback never lets the travel since the last home pass the limit, and every one still lands */
    mode = 0; fresh(&t); now = 1000; int worst = 0; unsigned homes0 = 0;
    hv_touch_event(&t, HV_TOUCH_DOWN, 0, 100, 100, now); run(&t, &now, 500, 0);
    for (int i = 1; i <= 12; i++) {
        float fx = i & 1 ? 1800.f : 100.f, fy = i & 1 ? 1000.f : 100.f;
        hv_touch_event(&t, HV_TOUCH_MOVE, 0, fx, fy, now); run(&t, &now, 600, 0);
        if (abs(gx - (int)lround(fx)) > 2 || abs(gy - (int)lround(fy)) > 2) worst++;
        if (t.dr_travel > HV_TOUCH_REHOME_TRAVEL + 3 * 200) worst += 100;
    }
    hv_touch_diag(&t, &d); homes0 = d.rehomes;
    EXPECT(worst == 0 && homes0 >= 1, "12 long moves without feedback: all land (miss count %d), travel since home stays bounded, re-homes %u", worst, homes0);
    /* 14. feedback that comes alive and then dies: the estimate starts from the guest's last known place, not from an old home */
    mode = 0; fresh(&t); now = 1000;
    hv_touch_event(&t, HV_TOUCH_DOWN, 0, 200, 200, now); run(&t, &now, 500, 0);   /* dead reckoned: homed, at 200,200 */
    run(&t, &now, 10, 1); hv_touch_event(&t, HV_TOUCH_MOVE, 0, 1200, 700, now); run(&t, &now, 1500, 1);   /* feedback alive: closed loop moves to 1200,700 */
    int cx = gx, cy = gy; hv_touch_event(&t, HV_TOUCH_MOVE, 0, 1300, 750, now); run(&t, &now, 1500, 0);   /* feedback gone */
    EXPECT(abs(cx - 1200) <= 2 && abs(gx - 1300) <= 3 && abs(gy - 750) <= 3, "feedback alive then gone: the next target is reached from the real place (%d,%d -> %d,%d)", cx, cy, gx, gy);

    printf("%s test_touch_openloop\n", bad ? "FAIL" : "PASS");
    return bad != 0;
}

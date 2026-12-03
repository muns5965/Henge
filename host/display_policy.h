#ifndef HENGEVM_DISPLAY_POLICY_H
#define HENGEVM_DISPLAY_POLICY_H
/* Which picture hv_vm_boot_display() shows on the runners that read the guest's PVG surface (Android; hv_vm_set_pvg_surface_fallback). Pure and testable here.
   Before this file the rule was "the surface is all black -> show the boot_args framebuffer", written when Android had no GPU backend. With a backend that executes the guest's GPU work
   that rule sent a screen that had already shown 1920x1080 PVG content back to the 640x1136 boot framebuffer (bar only) whenever the guest presented a black frame.
   Rule now:
     - no valid (non-black) PVG picture seen yet: black or missing surface -> boot framebuffer (unchanged).
     - a first swap is NOT a valid picture: only a non-black surface sets valid_seen.
     - after valid_seen: a black surface is shown as black (the guest's own output), never replaced by the boot framebuffer.
       With hold ON (explicit opt-in, default OFF) the kept old picture is shown instead and counted as HELD, never as new output.
     - after valid_seen, surface read failure: recorded as its own state; hold ON -> kept picture, else NO new frame is handed out (the screen keeps what it shows), for as
       long as it lasts: an unreadable surface is not evidence that the display is gone (a GPU stall can last tens of seconds).
     - the boot framebuffer is allowed again only on an observed display state change: the guest's display driver announced its display page again (the device's display epoch
       differs from the one the valid picture was seen in: driver restart / guest restart / new mode), or the machine was created anew (hv_dp_reset).
     - a direct GPU frame (hv_pvg_lite_frame) also counts as a valid picture (hv_dp_note_direct).
     - fresh vs repeat: a shown PVG frame is "fresh" only when the surface generation (the device's swap count) differs from the previous shown one; re-reading the same
       swap is counted as a repeat. The generation is sampled just before the copy, so a swap that lands in between is attributed to the next frame (counters only).
     - gpu_lost (when a runner can tell): black is recorded as PVG_BLACK_GPU_LOST, not as an ordinary black frame. What is shown is the same.
   hv_dp_reset() at every machine start. No claim is made here about WHY a frame is black. */
typedef enum { HV_DP_SHOW_BOOT = 0, HV_DP_SHOW_PVG, HV_DP_SHOW_HELD, HV_DP_SHOW_KEEP } HvDpShow;   /* KEEP = hand out no new frame */
typedef enum { HV_DP_ST_BOOT = 0, HV_DP_ST_PVG_NEW, HV_DP_ST_PVG_BLACK, HV_DP_ST_PVG_BLACK_GPU_LOST, HV_DP_ST_HELD, HV_DP_ST_READ_FAILED, HV_DP_ST_N } HvDpState;
typedef struct {
    int valid_seen, state; unsigned long n[HV_DP_ST_N], transitions, black_before_valid;
    unsigned long pvg_fresh, pvg_repeat, gone_resets, direct_frames;   /* shown PVG frames from a new swap / the same swap again; times a lasting read failure dropped valid_seen; direct GPU frames */
    unsigned long long last_gen, valid_epoch, fail_since_ms, fail_longest_ms; int have_gen, failing;   /* fail_*: log only */
} HvDisplayPolicy;
typedef struct { int surf_ok, surf_black, hold_on, hold_have, gpu_lost; unsigned long long gen, now_ms, epoch; } HvDpIn;   /* epoch: the device's display-page announcements so far */
static inline const char *hv_dp_state_name(int s) {
    static const char *const nm[HV_DP_ST_N] = { "boot_framebuffer", "pvg_new", "pvg_black", "pvg_black_gpu_lost", "held_old_picture", "pvg_read_failed" };
    return s >= 0 && s < HV_DP_ST_N ? nm[s] : "?";
}
static inline void hv_dp_reset(HvDisplayPolicy *s) { HvDisplayPolicy z = {0}; *s = z; }
/* A direct GPU frame was shown (not a surface read): it is a valid PVG picture too. */
static inline void hv_dp_note_direct(HvDisplayPolicy *s, unsigned long long epoch) { s->valid_seen = 1; s->valid_epoch = epoch; s->direct_frames++; s->failing = 0; }
/* One displayed frame. *changed = 1 when the state differs from the previous frame's (for a bounded log line). */
static inline HvDpShow hv_dp_decide(HvDisplayPolicy *s, const HvDpIn *in, int *changed) {
    int st; HvDpShow show;
    if (in->surf_ok) s->failing = 0;
    if (s->valid_seen && in->epoch != s->valid_epoch) { s->valid_seen = 0; s->failing = 0; s->have_gen = 0; s->gone_resets++; }   /* the display was announced again: what was valid belongs to the previous display */
    if (in->surf_ok && !in->surf_black) { s->valid_seen = 1; s->valid_epoch = in->epoch; st = HV_DP_ST_PVG_NEW; show = HV_DP_SHOW_PVG; }
    else if (!s->valid_seen) { if (in->surf_ok) s->black_before_valid++; st = HV_DP_ST_BOOT; show = HV_DP_SHOW_BOOT; }
    else if (!in->surf_ok) {
        if (!s->failing) { s->failing = 1; s->fail_since_ms = in->now_ms; }
        if (in->now_ms - s->fail_since_ms > s->fail_longest_ms) s->fail_longest_ms = in->now_ms - s->fail_since_ms;
        if (in->hold_on && in->hold_have) { st = HV_DP_ST_HELD; show = HV_DP_SHOW_HELD; }
        else { st = HV_DP_ST_READ_FAILED; show = HV_DP_SHOW_KEEP; }
    }
    else if (in->hold_on && in->hold_have) { st = HV_DP_ST_HELD; show = HV_DP_SHOW_HELD; }
    else { st = in->gpu_lost ? HV_DP_ST_PVG_BLACK_GPU_LOST : HV_DP_ST_PVG_BLACK; show = HV_DP_SHOW_PVG; }
    if (show == HV_DP_SHOW_PVG) {
        if (s->have_gen && s->last_gen == in->gen) s->pvg_repeat++; else s->pvg_fresh++;
        s->last_gen = in->gen; s->have_gen = 1;
    }
    if (changed) *changed = st != s->state || !(s->transitions + s->n[st]);
    if (st != s->state) s->transitions++;
    s->state = st; s->n[st]++;
    return show;
}
#endif

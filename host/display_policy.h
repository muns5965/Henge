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
     - after valid_seen, surface read failure: recorded as its own state; hold ON -> kept picture, else the boot framebuffer (there is no PVG picture to show).
     - gpu_lost (when a runner can tell): black is recorded as PVG_BLACK_GPU_LOST, not as an ordinary black frame. What is shown is the same.
   hv_dp_reset() at every machine start. No claim is made here about WHY a frame is black. */
typedef enum { HV_DP_SHOW_BOOT = 0, HV_DP_SHOW_PVG, HV_DP_SHOW_HELD } HvDpShow;
typedef enum { HV_DP_ST_BOOT = 0, HV_DP_ST_PVG_NEW, HV_DP_ST_PVG_BLACK, HV_DP_ST_PVG_BLACK_GPU_LOST, HV_DP_ST_HELD, HV_DP_ST_READ_FAILED, HV_DP_ST_N } HvDpState;
typedef struct { int valid_seen, state; unsigned long n[HV_DP_ST_N], transitions, black_before_valid; } HvDisplayPolicy;
typedef struct { int surf_ok, surf_black, hold_on, hold_have, gpu_lost; } HvDpIn;
static inline const char *hv_dp_state_name(int s) {
    static const char *const nm[HV_DP_ST_N] = { "boot_framebuffer", "pvg_new", "pvg_black", "pvg_black_gpu_lost", "held_old_picture", "pvg_read_failed" };
    return s >= 0 && s < HV_DP_ST_N ? nm[s] : "?";
}
static inline void hv_dp_reset(HvDisplayPolicy *s) { HvDisplayPolicy z = {0}; *s = z; }
/* One displayed frame. *changed = 1 when the state differs from the previous frame's (for a bounded log line). */
static inline HvDpShow hv_dp_decide(HvDisplayPolicy *s, const HvDpIn *in, int *changed) {
    int st; HvDpShow show;
    if (in->surf_ok && !in->surf_black) { s->valid_seen = 1; st = HV_DP_ST_PVG_NEW; show = HV_DP_SHOW_PVG; }
    else if (!s->valid_seen) { if (in->surf_ok) s->black_before_valid++; st = HV_DP_ST_BOOT; show = HV_DP_SHOW_BOOT; }
    else if (in->hold_on && in->hold_have) { st = HV_DP_ST_HELD; show = HV_DP_SHOW_HELD; }
    else if (!in->surf_ok) { st = HV_DP_ST_READ_FAILED; show = HV_DP_SHOW_BOOT; }
    else { st = in->gpu_lost ? HV_DP_ST_PVG_BLACK_GPU_LOST : HV_DP_ST_PVG_BLACK; show = HV_DP_SHOW_PVG; }
    if (changed) *changed = st != s->state || !(s->transitions + s->n[st]);
    if (st != s->state) s->transitions++;
    s->state = st; s->n[st]++;
    return show;
}
#endif

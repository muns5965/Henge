#ifndef HENGEVM_INPUT_INJECT_H
#define HENGEVM_INPUT_INJECT_H
/* TEMPORARY guest-input test injector (research/g7-input). Runs inside the VM runner process and produces ONLY ordinary virtual-device events through an HvInputSink
   (hv_vm_key -> virtual USB HID keyboard, hv_vm_mouse_move / hv_vm_mouse_button -> virtual relative mouse). It never touches guest memory and does not look at what the guest
   shows. Every step is reported through the log callback so a run can say where an event got to.

   Commands (one text line each, from the runner's stdin as "inject <line>"):
     key NAME            NAME = enter tab shift+tab space esc up down left right (also backspace delete home end pageup pagedown; any "+"-joined list of those and shift/ctrl/alt/cmd; the last name is the key, the others are held)
                         each key: down, 40 ms, up
     click X Y           move the pointer to guest pixel X,Y (closed loop with the guest's pointer when it reports one, dead reckoning otherwise), then left button down, 60 ms, up
     dclick X Y          the same, then a second down/up 150 ms after the first up
     click / dclick      the same at the pointer where it is now
     move X Y            move the pointer to guest pixel X,Y the same way and stop there (no button)
     display W H         the guest picture size X,Y are in (default 1920x1080)
     down X Y            move to X,Y the same way, then press and HOLD the left button (drag: send "move X Y" while held)
     up                  release the held left button (also "abort", and a guard releases it after HV_INJECT_HELD_MAX_MS without any command)
     abort               forget the running and queued jobs (a held button or key is released)
   EXPERIMENT mode only (default OFF; G7_INJECT_TAP=1 / HV_INJECT_TAP=1 or hv_inject_set_tap(); without it these two are refused and "key" keeps its fixed 40 ms down time):
     keydown NAME        press one key and keep it down (HOLD) until "keyup NAME", "keyup all", "abort", a USB reset / shutdown release, or the stuck-key guard (HV_INJECT_HELD_MAX_MS without any command)
     keyup NAME|all      release it (all = every key held by keydown)
     key NAME in tap mode = TAP: DOWN, then wait until THAT down report has been delivered to the guest (per-report sequence, not guest_consumed), hold at least tap_hold_ms, then UP. tap_detect_ms is only a
                         delivery-failure detector: if the DOWN report is not delivered by then, NO normal UP is sent; the key state is recovered (cancel of the undelivered reports, or a plain release when other keys
                         are held) and counted (tap_undelivered). The two times are TEST VALUES, not tuned or claimed optimal.
   The preset coordinates are in host/input_inject.h's callers only (the Java screen); nothing here knows a screen. */
#include <stddef.h>
#include <stdint.h>
#include "touch_input.h"

#define HV_INJECT_QUEUE 16
#define HV_INJECT_STEPS 8
#define HV_INJECT_ARRIVE_MS 2500   /* a click goes ahead after this long even if the pointer did not get there (and says so) */
#define HV_INJECT_HOLD_MS 60
#define HV_INJECT_KEY_MS 40
#define HV_INJECT_DOUBLE_GAP_MS 150
#define HV_INJECT_ABS_SETTLE_MS 20   /* absolute pointer: wait this long between the position report and the button, so the guest has the position first */
#define HV_INJECT_ABS_TOL_PX 6   /* absolute pointer: trustworthy guest feedback farther than this (guest px) from the target after the settle time -> the position report is sent once more before the button */
#define HV_INJECT_TAP_MIN_HOLD_MS 20   /* EXPERIMENT: minimum time a tapped key stays down after its DOWN report was delivered (initial test value; env G7_INJECT_TAP_HOLD_MS / HV_INJECT_TAP_HOLD_MS, or hv_inject_set_tap_times) */
#define HV_INJECT_TAP_DETECT_MS 100    /* EXPERIMENT: a tapped key's DOWN report not delivered after this long = delivery failure, recovery instead of the normal UP (initial test value; env ..._TAP_DETECT_MS) */
#define HV_INJECT_RELEASE_WAIT_MS 200   /* upper bound of the wait in hv_inject_release_all_wait (runner exit): longer requests are clamped */
#define HV_INJECT_HELD_MAX_MS 20000   /* a left button held by "down" with no command for this long is released (the app died or lost the finger) */

/* Defaults of the queue-policy switches (each can be turned off / changed by env, see hv_inject_init; HV_ first, then G7_ because the clone runner scrubs HV_*). Rationale in docs/research/input-queue-policy.md. */
#define HV_INJECT_ABS_FREEZE_N 5        /* G7_INJECT_ABS_FREEZE (0 = off = the old behaviour): this many consecutive position-report checks in which the trusted guest pointer feedback sat on the SAME wrong coordinate = frozen (about 0.6 s with the 20,40,80,160,320 ms back-off; a live guest that merely lags moves its pointer between checks, which restarts the count) */
#define HV_INJECT_ABS_FROZEN_REPEAT 2   /* once frozen at a coordinate, a later job whose feedback is still exactly that coordinate needs only this many checks (the freeze is remembered until the feedback changes); cut by the same switch */
#define HV_INJECT_QUEUE_MERGE 1         /* G7_INJECT_QUEUE_MERGE (0 = off): a full queue drops the OLDEST waiting move for a new input instead of refusing it (clicks, keys, down/up and their order are never touched) */
#define HV_INJECT_STALE_MS 0            /* G7_INJECT_STALE_MS (0 = off, the default): a CLICK that waited longer than this in the queue is not executed (end=stale, shown as rejected). Default OFF: see the policy document */
#define HV_INJECT_JOBLOG_MAX 600        /* G7_INJECT_JOBLOG_MAX: detailed per-job lines per run; later jobs only count into the JOBSUM summary lines (0 = no per-job lines at all) */
#define HV_INJECT_JOBSUM_EVERY 64       /* a JOBSUM line after this many aggregated (not individually logged) jobs */

/* why a job ended (per-job INJECT line "JOB ... end=<name>") */
enum { HV_JE_EXACT, HV_JE_TIMEOUT, HV_JE_FROZEN, HV_JE_DROPPED, HV_JE_REFUSED, HV_JE_STALE, HV_JE_UNVERIFIED, HV_JE_STRICT, HV_JE_ABORTED, HV_JE_DONE, HV_JE_N };

typedef struct { int kind; int x, y; int count; uint16_t codes[HV_INJECT_STEPS]; int ncodes; char text[40];
    int id, depth; int64_t q_ms, s_ms, d_ms, u_ms; } HvInjectJob;   /* id/depth/q_ms: set when the command is registered (depth = jobs ahead, the running one included); s_ms start, d_ms first button DOWN, u_ms last UP (-1 = never) */

typedef struct HvInject {
    HvInputSink sink;                  /* the real machine's functions (or a recorder in a test) */
    HvTouch touch;                     /* moves the pointer; its own sink is the same */
    void (*log)(void *ctx, const char *line); void *log_ctx;
    HvInjectJob q[HV_INJECT_QUEUE]; int qhead, qtail;
    HvInjectJob cur; int active, phase, clicks_done; int64_t phase_ms, start_ms; int held_btn; int64_t held_ms; int abs_moves, abs_retry, abs_resent, abs_mismatch, abs_wait, abs_job, abs_denied; int arrive_confirmed; int strict; int strict_skipped; int held_key[HV_INJECT_STEPS]; int dw, dh;
    /* counters (what this module itself called, NOT what the guest did) */
    uint64_t jobs_done, keys_down, keys_up, btn_down, btn_up, refused, refused_full;   /* refused = every refusal (syntax too); refused_full = only those because the queue was full */
    /* input paths: set by the runner from the machine it really built (default both 1). A path that is 0 makes key / click / dclick answer -2 (REJECTED) and nothing is queued or counted as sent. */
    int key_ok, mouse_ok; char key_why[96], mouse_why[96]; uint64_t rejected_no_path;
    int gw, gh; int space_note_w, space_note_h, space_note_dw, space_note_dh; uint64_t pos_lines;   /* guest pointer space (0 = unknown); the last pair announced; position report lines written */
    /* OPT-IN (default OFF = the fixed settle as before): HV_INJECT_FAST=1 or hv_inject_set_fast(). When the caller also gave hv_inject_set_abs_pending(), an absolute move/click whose guest pointer feedback is NOT trustworthy
       stops waiting the fixed settle time as soon as the tablet reports no queued report left (the xHCI has copied it into the guest's buffer and posted the transfer event); the fixed time stays the upper bound. A job with trusted feedback, strict mode or a re-send keeps the old timing. Finished key jobs also let the next queued job start in the same tick. */
    int fast; int (*abs_pending)(void *ctx); void *abs_pending_ctx; int in_chain; uint64_t fast_early;
    /* EXPERIMENT (default OFF): tap with delivery wait + explicit key hold. See the command list above. The hooks come from the runner (hv_inject_set_key_delivery); without them tap mode keeps the old fixed timing. */
    int tap, tap_hold_ms, tap_detect_ms; uint64_t (*kseq_queued)(void *ctx); uint64_t (*kseq_delivered)(void *ctx); void (*kcancel)(void *ctx); void *kseq_ctx;
    uint64_t tap_seq; int hold_key[HV_INJECT_STEPS]; int64_t hold_ms;
    uint64_t taps, tap_ok, tap_undelivered, tap_not_queued, tap_recovered_cancel, tap_recovered_up, hold_downs, hold_ups, hold_guard_released, released_on_reset; int tap_nohook_noted;
    /* USB reset linkage: reset_gen(ctx) = hv_xhci_reset_gen. Polled in every tick; a change = the controller was reset (guest sees no key/button) -> hv_inject_device_reset semantics. */
    uint64_t (*reset_gen)(void *ctx); void *reset_ctx; uint64_t reset_seen; int resetting_gen; uint64_t resets_seen, tap_reset_cancelled;
    /* runner exit (hv_inject_release_all_wait): release reports the guest took / that were abandoned (not delivered within the bound, or discarded by a reset, or no hooks to tell) */
    uint64_t exit_released_delivered, exit_released_abandoned, exit_released_unknown; int exit_wait_ms;
    /* per-job log + queue policy (see the HV_INJECT_ABS_FREEZE_N .. HV_INJECT_JOBLOG_MAX comments) */
    int freeze_n, freeze_repeat, queue_merge, joblog_max; int64_t stale_ms;
    int next_id, end_reason, job_resent_last; int64_t tick_now; int fb_known, fb_x, fb_y;   /* last guest pointer feedback seen by the tick */
    int fz_obs, fz_x, fz_y, fz_carry, fz_cx, fz_cy;   /* consecutive same-coordinate mismatch checks of the running job; the remembered frozen coordinate */
    uint64_t jc[8][HV_JE_N]; uint64_t job_lines, job_agg_pending, frozen_jobs, merged_moves, dropped_moves, stale_dropped, jobsum_lines; int joblog_capped_noted;
    unsigned stale_seen;               /* how many times hv_touch decided the guest pointer feedback is frozen (logged once each) */
} HvInject;

void hv_inject_init(HvInject *j, const HvInputSink *sink, void (*log)(void *, const char *), void *log_ctx);
/* Which guest-facing devices exist. why_* is the text for the REJECTED answer when the device is missing. */
void hv_inject_set_paths(HvInject *j, int key_ok, const char *key_why, int mouse_ok, const char *mouse_why);
/* 0 queued / applied; -1 refused (msg says why); -2 REJECTED: the device the command needs does not exist, nothing queued (msg says why). line without the word "inject". */
int hv_inject_command(HvInject *j, const char *line, int64_t now_ms, char *msg, size_t cap);
/* The guest's pointer as hv_vm_pointer says it (known 0/1), then one step of the current job. Call every loop pass (<= 20 ms). */
void hv_inject_tick(HvInject *j, int known, int px, int py, int64_t now_ms);
/* The pixel space of the guest's own pointer (what the feedback x,y is measured in; the display mode the guest was told). When it differs from the picture size the app sent with "display W H",
   targets are scaled into it, so the closed loop compares like with like. 0,0 / out of range = unknown: the app's picture size is used (as before). */
void hv_inject_set_guest_space(HvInject *j, int w, int h);
/* fast = 1: see HvInject.fast. pending(ctx) returns the number of tablet reports still queued on the host (0 = all handed to the guest); NULL = no early release. */
void hv_inject_set_fast(HvInject *j, int on);
void hv_inject_set_abs_pending(HvInject *j, int (*pending)(void *ctx), void *ctx);
int hv_inject_busy(const HvInject *j);
/* queue-policy switches for a test or a caller that does not use the environment: freeze_n 0 = off; merge 0/1; stale_ms 0 = off; joblog_max lines of detail */
void hv_inject_set_policy(HvInject *j, int freeze_n, int merge, int64_t stale_ms, int joblog_max);
/* EXPERIMENT tap/hold. on = 1 enables tap mode and the keydown/keyup commands (also G7_INJECT_TAP / HV_INJECT_TAP at init). Times in ms (<= 0 keeps the current value).
   hooks: queued(ctx) = newest key report number queued (hv_xhci_key_seq_queued), delivered(ctx) = newest report number delivered to the guest (hv_xhci_key_seq_delivered), cancel(ctx) = drop undelivered key
   reports and release everything on the host side (hv_xhci_key_release_all). All three or none; the injector is the only key sender while tap mode is used (a report queued by another thread between
   the two reads would be mistaken for the tap's own). */
void hv_inject_set_tap(HvInject *j, int on);
void hv_inject_set_tap_times(HvInject *j, int hold_ms, int detect_ms);
void hv_inject_set_key_delivery(HvInject *j, uint64_t (*queued)(void *ctx), uint64_t (*delivered)(void *ctx), void (*cancel)(void *ctx), void *ctx);
/* Release every key and the button this injector holds (shutdown / app exit): UP events through the sink. Never waits. */
void hv_inject_release_all(HvInject *j);
/* Same, then waits AT MOST min(max_wait_ms, HV_INJECT_RELEASE_WAIT_MS) ms (wall clock, 1 ms steps) until the key delivery hook says the newest UP report reached the guest, and counts the outcome in
   exit_released_delivered / exit_released_abandoned (timeout or controller reset during the wait) / exit_released_unknown (no hooks: nothing can be known, no wait). Logs one line. The mouse button has no per-report
   number: its UP is sent but not waited for. Returns 1 delivered, 0 abandoned, -1 nothing to wait for / unknown. */
int hv_inject_release_all_wait(HvInject *j, int max_wait_ms);
/* hook for the xHCI reset generation (hv_xhci_reset_gen); NULL = none. The current value is taken as the baseline: only a LATER change counts as a reset. */
void hv_inject_set_reset_gen(HvInject *j, uint64_t (*gen)(void *ctx), void *ctx);
/* The USB device was reset (the guest sees no key and no button any more): forget what this injector holds WITHOUT sending anything, and give up a tap that waits for a report the reset discarded. */
void hv_inject_device_reset(HvInject *j);
/* Android key NAME to Linux code (0 = unknown). Exposed for the test. */
uint16_t hv_inject_key_code(const char *name);
#endif

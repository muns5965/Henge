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
#define HV_INJECT_HELD_MAX_MS 20000   /* a left button held by "down" with no command for this long is released (the app died or lost the finger) */

typedef struct { int kind; int x, y; int count; uint16_t codes[HV_INJECT_STEPS]; int ncodes; char text[40]; } HvInjectJob;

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
/* Android key NAME to Linux code (0 = unknown). Exposed for the test. */
uint16_t hv_inject_key_code(const char *name);
#endif

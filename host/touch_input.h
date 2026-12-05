#ifndef HENGEVM_TOUCH_INPUT_H
#define HENGEVM_TOUCH_INPUT_H
/* C0: touch to the guest's mouse.

   The guest's pointer device is a RELATIVE mouse (virtio-input, host/vm.h hv_vm_mouse_move), and macOS applies pointer acceleration to it, so "move by N" does not land N pixels
   away. A touch screen is absolute. This module turns one into the other with a closed loop: it keeps a target (where the finger is, in guest pixels) and, on every tick, asks the
   guest where its pointer is (hv_vm_pointer, handed in through hv_touch_pointer) and sends a damped fraction of the remaining error. When the guest cannot say where its pointer
   is (hv_vm_pointer returns -1, or the feedback is judged frozen) it homes the pointer to the top-left corner (overshooting; the guest clamps) and then counts its own moves scaled by a gain
   learned while the feedback was alive (dead reckoning; an ESTIMATE, never proof of arrival), homing again when the travel since the last home gets large.

   Gestures (times in milliseconds, distances in view pixels; the constants are below):
     touch down            the pointer goes to the finger and follows it
     tap                   left click at the finger (sent once the pointer has got there, or after a short wait)
     long press            right click (held HV_TOUCH_LONG_MS without moving)
     tap, then touch again within HV_TOUCH_DOUBLE_MS near the first tap and hold: left button down; the finger drags; lifting releases it (drag, text selection)
     two fingers moving    scroll (wheel and horizontal wheel); natural direction: the content follows the fingers
     two-finger tap        right click
   Anything else is ignored. A second finger that arrives while a drag is held is ignored.

   Output goes through an HvInputSink whose members have the signatures of hv_vm_key / hv_vm_mouse_move / hv_vm_mouse_button / hv_vm_mouse_wheel / hv_vm_mouse_hwheel (host/vm.h),
   so the real machine's functions can be passed as they are. Mouse buttons: 0 left, 1 right, 2 middle. Wheel units are notches, positive = away from the user (Linux REL_WHEEL). */
#include <stdint.h>

typedef struct {
    void (*key)(uint16_t linux_code, int down);
    void (*mouse_move)(int dx, int dy);
    void (*mouse_button)(int button, int down);
    void (*mouse_wheel)(int notches);
    void (*mouse_hwheel)(int notches);
    int (*mouse_abs)(int x, int y, int dw, int dh);   /* optional (NULL = relative only): put the pointer at guest pixel x,y of a dw x dh display in ONE step (the USB tablet); returns 1 when the report was handed to a tablet that is really present, 0 when there is none (the injector then uses the closed loop for that job). Not used in strict mode (arrival must be proven by the guest). */
} HvInputSink;

enum { HV_TOUCH_DOWN = 0, HV_TOUCH_UP = 1, HV_TOUCH_MOVE = 2, HV_TOUCH_CANCEL = 3 };

#define HV_TOUCH_TAP_MS 250
#define HV_TOUCH_LONG_MS 500
#define HV_TOUCH_DOUBLE_MS 300
#define HV_TOUCH_SLOP_PX 12.0f        /* a finger that stays inside this circle has not moved */
#define HV_TOUCH_DOUBLE_DIST_PX 48.0f
#define HV_TOUCH_SCROLL_PX 30.0f      /* one wheel notch per this much two-finger travel */
#define HV_TOUCH_CLICK_WAIT_MS 300    /* a click waits at most this long for the pointer to arrive */
#define HV_TOUCH_STEP_MAX 200
#define HV_TOUCH_STALE_STEPS 5        /* this many consecutive steps with no change in the guest's pointer feedback = the feedback is frozen (see fb_ok in touch_input.c) */

/* Bounded open loop (the guest pointer never gets where we aim: feedback absent, frozen, jittering, or the guest ignores the mouse). Closed-loop steps for one stationary aim are
   limited to HV_TOUCH_LOOP_BUDGET without the pointer arriving; then the module goes OPEN LOOP for HV_TOUCH_OPEN_MS (doubling each time it happens again without a confirmed
   arrival, up to HV_TOUCH_OPEN_MAX_MS): it ignores the feedback, homes at most HV_TOUCH_OPEN_MAX_HOMES times per episode and dead-reckons 1:1, so what it can still send is bounded by
   the distance, not by time. All moves go through a token bucket (HV_TOUCH_RATE_HZ steady, HV_TOUCH_RATE_BURST burst) so no mode can flood the guest. After the episode the closed
   loop gets HV_TOUCH_RETRY_STEPS more steps. A confirmed arrival (feedback within 1.5 px) clears all of it. */
#define HV_TOUCH_LOOP_BUDGET 40
#define HV_TOUCH_RETRY_STEPS 8
#define HV_TOUCH_OPEN_MS 4000
#define HV_TOUCH_OPEN_MAX_MS 32000
#define HV_TOUCH_OPEN_MAX_HOMES 1
#define HV_TOUCH_RATE_HZ 100          /* move events per second, steady state */
#define HV_TOUCH_RATE_BURST 64        /* at most this many in one go (dead reckoning sends up to 40 steps in one tick) */

/* Dead reckoning (no usable feedback). HOMING drives the pointer into the top-left corner with HV_TOUCH_STEP_MAX-sized events (never one huge event: a guest may cap or mangle a big
   delta) and HV_TOUCH_HOME_OVERSHOOT_PCT percent of the display size (more when the learned gain is below 1), because the guest clamps at the edge and a surplus costs nothing. The gain
   (guest pixels moved per unit sent: macOS pointer acceleration) is learned from the feedback while it is alive and used to size dead-reckoned steps; 1.0 until a sample exists.
   Error cannot be seen without feedback, so the travel since the last home is bounded: before a move that would take it past HV_TOUCH_REHOME_TRAVEL the pointer is homed again. */
#define HV_TOUCH_HOME_OVERSHOOT_PCT 125
#define HV_TOUCH_REHOME_TRAVEL 6000   /* sent units since the last home (sum of |dx|+|dy|) */
#define HV_TOUCH_GAIN_MIN_SENT 8      /* a gain sample needs at least this much sent on an axis since the feedback last changed */

typedef struct HvTouch {
    HvInputSink sink;
    float vx, vy, vw, vh;          /* the rectangle of the view that shows the display */
    int dw, dh;                    /* guest display size in pixels */
    int known, px, py;             /* the guest's pointer, when it could say */
    int homed;                     /* dead-reckoning state valid */
    double ex, ey;                 /* dead-reckoned pointer */
    double tx, ty;                 /* target, guest pixels */
    int has_target;
    int fb_changed;                /* the pointer feedback differs from the one at the last move we sent */
    int last_fb_x, last_fb_y;
    int64_t last_send_ms;
    int sent_since_fb;
    /* fingers */
    int nptr;
    struct { int id; float x, y; } p[2];
    int64_t down_ms, last_tap_ms;
    float down_x, down_y, last_tap_x, last_tap_y;
    int moved, long_fired, drag, multi, scrolled, ignore_rest;
    float scroll_ax, scroll_ay, scroll_acc_x, scroll_acc_y;
    int64_t multi_down_ms;
    float multi_travel;
    int pending_btn, pending_since_valid;   /* click waiting for the pointer: button + 1, 0 = none */
    int64_t pending_ms;
    int button_held;               /* left button currently down (drag) */
    int last_tap_valid;
    /* what the last event was (read through hv_touch_diag only; nothing here changes how a gesture is handled) */
    int ev_count, ev_last_action;
    float ev_last_x, ev_last_y;
    int64_t ev_last_ms;
    int stale, nofb_sends; unsigned stale_count;   /* feedback judged frozen (ignored, dead reckoning used); steps sent in a row without it changing; how often that was decided */
    double best_dist;              /* closest the guest pointer has been to the current aim since the last progress reset (loop budget)  */
    int loop_steps;                /* closed-loop steps sent since the last confirmed arrival / new touch */
    int open_loop, open_homes; int64_t open_since_ms, open_len_ms; unsigned open_count;   /* open-loop episode state; open_len_ms = the length the next episode gets */
    double tokens; int64_t tok_ms; int tok_init; unsigned rate_limited;   /* token bucket for move events; how many moves it refused */
    int tgt_seq; float tgt_src_x, tgt_src_y;   /* how many times the target was set, and the view point that set it last (diagnostics only) */
    double gain; int gain_n;       /* learned guest pixels per unit sent (1.0 until gain_n > 0) */
    double acc_dx, acc_dy;         /* sent while the feedback was alive since it last changed (for the gain sample) */
    double dr_travel; unsigned rehomes;   /* |dx|+|dy| sent since the last home; re-homes done because of it */
} HvTouch;

void hv_touch_init(HvTouch *t, const HvInputSink *sink);
/* The part of the view that shows the display (x, y, width, height in view pixels) and the guest display's size. Call whenever either changes. */
void hv_touch_set_view(HvTouch *t, float x, float y, float w, float h);
void hv_touch_set_display(HvTouch *t, int w, int h);
/* The size of the picture that was actually shown (the guest display's real size: the pointer feedback of hv_touch_pointer is in these pixels). Same as hv_touch_set_display
   but says whether anything changed (1) or not / refused (0), and re-converts a target that is already set from the view point that set it. Cheap: call it per frame. */
int hv_touch_follow_display(HvTouch *t, int w, int h);
/* The guest pointer, as hv_vm_pointer reported it: known = 1 with x, y, or known = 0 when it returned -1. Call before each tick. */
void hv_touch_pointer(HvTouch *t, int known, int x, int y);
/* One touch event (Android MotionEvent: action, pointer id, position in view pixels, time in ms). */
void hv_touch_event(HvTouch *t, int action, int id, float x, float y, int64_t now_ms);
/* Call regularly (every 10-20 ms) while anything is going on: moves the pointer toward the target, fires long presses and waiting clicks. */
void hv_touch_tick(HvTouch *t, int64_t now_ms);
/* Read-only view of the state, for a test screen and for tests. Changes nothing. */
typedef struct {
    int events;                  /* touch events received so far (every call of hv_touch_event) */
    int last_action;             /* HV_TOUCH_* of the last one, -1 before any */
    float last_x, last_y;        /* where it was, in view pixels */
    int64_t last_ms;
    int fingers;                 /* fingers down now (0..2) */
    int has_target;              /* a target exists (it stays after the finger lifts; a cancel or release_all clears it) */
    double target_x, target_y;   /* guest pixels, as converted from the view */
    int pointer_known;           /* the module's own idea of the guest pointer: the feedback, or dead reckoning */
    int pointer_confirmed;       /* 1 only when the position came from the guest's own pointer feedback (not dead reckoning after a home move) */
    double pointer_x, pointer_y;
    int drag, button_held;
    int feedback_stale; unsigned stale_count;   /* the guest's pointer feedback was judged frozen (unchanged over HV_TOUCH_STALE_STEPS steps) and is ignored: dead reckoning, pointer_confirmed 0 */
    int open_loop; unsigned open_count, rate_limited; int loop_steps;   /* bounded open loop: in an episode now; episodes so far; moves the rate limit refused; closed-loop steps since the last confirmed arrival */
    int tgt_seq;                 /* number of times the target was set (every call that converts a view point, same point or not; UP, two-finger and ignored events do not). A cancel keeps it. */
    float tgt_src_x, tgt_src_y;  /* the view point the current target was converted from; meaningful only while has_target */
    double gain; int gain_samples; unsigned rehomes;   /* learned pointer gain (1.0 = none learned), the samples behind it, re-homes caused by accumulated travel */
} HvTouchDiag;
void hv_touch_diag(const HvTouch *t, HvTouchDiag *d);

/* Releases anything held (the button, nothing else is held): call when the view goes away or the machine stops. */
void hv_touch_release_all(HvTouch *t);
/* drop the pending relative aim (no button change): used when an absolute pointer device takes over a move, so the closed loop cannot add its own movement on top */
void hv_touch_clear_target(HvTouch *t);

#endif

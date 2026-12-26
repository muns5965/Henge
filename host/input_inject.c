#include "input_inject.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

enum { J_KEY = 1, J_CLICK = 2, J_MOVE = 3, J_DOWN = 4, J_UP = 5, J_KDOWN = 6, J_KUP = 7 };
/* Linux input codes (the numbers hv_vm_key takes; the same table host/key_map_table.h maps Android keys to). */
static const struct { const char *name; uint16_t code; } KEYS[] = {
    {"enter", 28}, {"tab", 15}, {"space", 57}, {"esc", 1}, {"up", 103}, {"down", 108}, {"left", 105}, {"right", 106},
    {"shift", 42}, {"ctrl", 29}, {"alt", 56}, {"cmd", 125},
    /* one name per side: the USB keyboard report keeps a modifier bit per side (devices/xhci.c linux_to_hid: 42 E1, 54 E5, 29 E0, 97 E4, 56 E2, 100 E6, 125 E3, 126 E7), so releasing one side leaves the other held.
       The generic names above stay the LEFT keys. */
    {"lshift", 42}, {"rshift", 54}, {"lctrl", 29}, {"rctrl", 97}, {"lalt", 56}, {"ralt", 100}, {"lcmd", 125}, {"rcmd", 126},
    {"backspace", 14}, {"delete", 111}, {"home", 102}, {"end", 107}, {"pageup", 104}, {"pagedown", 109},
    /* letters and digits (Linux input codes, US layout: the guest maps the position, not the character) */
    {"q", 16}, {"w", 17}, {"e", 18}, {"r", 19}, {"t", 20}, {"y", 21}, {"u", 22}, {"i", 23}, {"o", 24}, {"p", 25},
    {"a", 30}, {"s", 31}, {"d", 32}, {"f", 33}, {"g", 34}, {"h", 35}, {"j", 36}, {"k", 37}, {"l", 38},
    {"z", 44}, {"x", 45}, {"c", 46}, {"v", 47}, {"b", 48}, {"n", 49}, {"m", 50},
    {"1", 2}, {"2", 3}, {"3", 4}, {"4", 5}, {"5", 6}, {"6", 7}, {"7", 8}, {"8", 9}, {"9", 10}, {"0", 11},
    {"minus", 12}, {"equal", 13}, {"lbracket", 26}, {"rbracket", 27}, {"semicolon", 39}, {"quote", 40}, {"grave", 41}, {"backslash", 43},
    {"comma", 51}, {"dot", 52}, {"slash", 53},
    {"f1", 59}, {"f2", 60}, {"f3", 61}, {"f4", 62}, {"f5", 63}, {"f6", 64}, {"f7", 65}, {"f8", 66}, {"f9", 67}, {"f10", 68}, {"f11", 87}, {"f12", 88},
    /* caps lock, insert, numpad, F13..F24, volume keys (every code is mapped by devices/xhci.c linux_to_hid; 163..166 media transport are not, so they are absent) */
    {"capslock", 58}, {"insert", 110},
    {"kp0", 82}, {"kp1", 79}, {"kp2", 80}, {"kp3", 81}, {"kp4", 75}, {"kp5", 76}, {"kp6", 77}, {"kp7", 71}, {"kp8", 72}, {"kp9", 73},
    {"kpslash", 98}, {"kpstar", 55}, {"kpminus", 74}, {"kpplus", 78}, {"kpenter", 96}, {"kpdot", 83}, {"kpequal", 117},
    {"f13", 183}, {"f14", 184}, {"f15", 185}, {"f16", 186}, {"f17", 187}, {"f18", 188}, {"f19", 189}, {"f20", 190}, {"f21", 191}, {"f22", 192}, {"f23", 193}, {"f24", 194},
    {"mute", 113}, {"volumedown", 114}, {"volumeup", 115},
};

uint16_t hv_inject_key_code(const char *name) {
    for (size_t i = 0; i < sizeof KEYS / sizeof *KEYS; i++) if (!strcasecmp(name, KEYS[i].name)) return KEYS[i].code;
    return 0;
}

static void say(HvInject *j, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#include <stdarg.h>
static void say(HvInject *j, const char *fmt, ...) {
    if (!j->log) return;
    char b[480]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    j->log(j->log_ctx, b);
}

/* HV_<name> if set and non-empty, else G7_<name> (same rule as HV_INJECT_FAST / G7_INJECT_FAST) */
static const char *env2(const char *name) {
    char b[64]; snprintf(b, sizeof b, "HV_%s", name); const char *e = getenv(b);
    if (!e || !e[0]) { snprintf(b, sizeof b, "G7_%s", name); e = getenv(b); }
    return e;
}


/* ---- per-job record (INSTR: one INJECT line per input job) -------------------------------------------------------------------------------------------------------------------------------
   "JOB id=N kind=move|click|key|down|up|keydown|keyup q_ms=<registered> start_ms=<started> down_ms=<first button DOWN> up_ms=<last UP> wait_ms=<start-q> resends=<position re-sends> end=<why> depth=<jobs ahead when registered>
    fb=<last guest pointer feedback or none> target=X,Y"; times are the caller's clock (the runner: ms), -1 = never. end = exact | timeout | frozen | dropped | refused | stale (the five of the request) plus unverified (no trustworthy
   guest feedback to judge by), strict-skipped, aborted, done (keys and other jobs with nothing to verify). The line goes out through the same log callback as every other INJECT line, so the app's input budgets
   (G7CloneBoot.INPUT_*_EXTRA_BYTES) still keep it after the 2 MiB ordinary cap. Flood control: at most joblog_max detailed lines (a quarter of them for moves); a clean move (exact, no re-send) and a merged move are only
   counted; every HV_INJECT_JOBSUM_EVERY counted jobs one JOBSUM line gives the totals. */
static const char *const JE_NAME[HV_JE_N] = {"exact", "timeout", "frozen", "dropped", "refused", "stale", "unverified", "strict-skipped", "aborted", "done"};
static const char *kind_name(int k) { switch (k) { case J_KEY: return "key"; case J_CLICK: return "click"; case J_MOVE: return "move"; case J_DOWN: return "down"; case J_UP: return "up"; case J_KDOWN: return "keydown"; case J_KUP: return "keyup"; default: return "?"; } }
static void job_summary(HvInject *j) {
    uint64_t t[HV_JE_N]; memset(t, 0, sizeof t);
    for (int k = 0; k < 8; k++) for (int r = 0; r < HV_JE_N; r++) t[r] += j->jc[k][r];
    j->jobsum_lines++; j->job_agg_pending = 0;
    say(j, "JOBSUM exact=%llu timeout=%llu frozen=%llu dropped=%llu refused=%llu stale=%llu unverified=%llu strict-skipped=%llu aborted=%llu done=%llu | merged_moves=%llu dropped_moves=%llu frozen_jobs=%llu stale_dropped=%llu refused_full=%llu | detailed_job_lines=%llu (max %d)",
        (unsigned long long)t[0], (unsigned long long)t[1], (unsigned long long)t[2], (unsigned long long)t[3], (unsigned long long)t[4], (unsigned long long)t[5], (unsigned long long)t[6], (unsigned long long)t[7], (unsigned long long)t[8], (unsigned long long)t[9],
        (unsigned long long)j->merged_moves, (unsigned long long)j->dropped_moves, (unsigned long long)j->frozen_jobs, (unsigned long long)j->stale_dropped, (unsigned long long)j->refused_full, (unsigned long long)j->job_lines, j->joblog_max);
}
static void job_end(HvInject *j, const HvInjectJob *c, int reason, int resends) {
    if (c->kind < 1 || c->kind > 7 || reason < 0 || reason >= HV_JE_N) return;
    j->jc[c->kind][reason]++;
    int quiet_move = c->kind == J_MOVE && (reason == HV_JE_DROPPED || (reason == HV_JE_EXACT && resends == 0));
    int allowed = j->joblog_max > 0 && !quiet_move && (c->kind == J_MOVE ? j->job_lines < (uint64_t)(j->joblog_max / 4) : j->job_lines < (uint64_t)j->joblog_max);
    if (!allowed) {
        if (++j->job_agg_pending >= HV_INJECT_JOBSUM_EVERY) job_summary(j);
        return;
    }
    j->job_lines++;
    if (j->job_lines == (uint64_t)j->joblog_max && !j->joblog_capped_noted) { j->joblog_capped_noted = 1; say(j, "JOB-LOG: %d detailed job lines written: later jobs are only counted in the JOBSUM lines", j->joblog_max); }
    char fb[32]; if (j->fb_known) snprintf(fb, sizeof fb, "%d,%d", j->fb_x, j->fb_y); else snprintf(fb, sizeof fb, "none");
    say(j, "JOB id=%d kind=%s q_ms=%lld start_ms=%lld down_ms=%lld up_ms=%lld wait_ms=%lld resends=%d end=%s depth=%d fb=%s target=%d,%d", c->id, kind_name(c->kind), (long long)c->q_ms, (long long)c->s_ms, (long long)c->d_ms, (long long)c->u_ms,
        c->s_ms >= 0 ? (long long)(c->s_ms - c->q_ms) : -1LL, resends, JE_NAME[reason], c->depth, fb, c->x, c->y);
}

void hv_inject_init(HvInject *j, const HvInputSink *sink, void (*log)(void *, const char *), void *log_ctx) {
    memset(j, 0, sizeof *j);
    if (sink) j->sink = *sink;
    j->log = log; j->log_ctx = log_ctx; j->dw = 1920; j->dh = 1080;
    j->key_ok = j->mouse_ok = 1;
    { const char *e = getenv("HV_INJECT_FAST"); if (!e || !e[0]) e = getenv("G7_INJECT_FAST"); j->fast = e && e[0] && strcmp(e, "0"); }   /* G7_INJECT_FAST: the clone runner scrubs every HV_* variable before this runs */
    /* EXPERIMENT tap/hold: read like G7_INJECT_FAST (HV_ first, then G7_: the clone runner scrubs HV_*); default OFF */
    { const char *e = env2("INJECT_TAP"); j->tap = e && e[0] && strcmp(e, "0"); }
    j->tap_hold_ms = HV_INJECT_TAP_MIN_HOLD_MS; j->tap_detect_ms = HV_INJECT_TAP_DETECT_MS;
    /* queue policy (see host/input_inject.h): switches default to the documented values; an unset / empty / non-numeric value keeps the default, "0" turns the policy off */
    j->freeze_n = HV_INJECT_ABS_FREEZE_N; j->freeze_repeat = HV_INJECT_ABS_FROZEN_REPEAT; j->queue_merge = HV_INJECT_QUEUE_MERGE; j->stale_ms = HV_INJECT_STALE_MS; j->joblog_max = HV_INJECT_JOBLOG_MAX;
    { const char *e = env2("INJECT_ABS_FREEZE"); if (e && e[0] >= '0' && e[0] <= '9') j->freeze_n = atoi(e);
      e = env2("INJECT_QUEUE_MERGE"); if (e && e[0] >= '0' && e[0] <= '9') j->queue_merge = atoi(e) != 0;
      e = env2("INJECT_STALE_MS"); if (e && e[0] >= '0' && e[0] <= '9') j->stale_ms = atoll(e);
      e = env2("INJECT_JOBLOG_MAX"); if (e && e[0] >= '0' && e[0] <= '9') j->joblog_max = atoi(e); }
    if (j->freeze_n < 0 || j->freeze_n > 50) j->freeze_n = HV_INJECT_ABS_FREEZE_N;
    if (j->freeze_n > 0 && j->freeze_repeat > j->freeze_n) j->freeze_repeat = j->freeze_n;
    j->end_reason = HV_JE_DONE;
    { const char *e = env2("INJECT_TAP_HOLD_MS"); if (e && atoi(e) > 0) j->tap_hold_ms = atoi(e); e = env2("INJECT_TAP_DETECT_MS"); if (e && atoi(e) > 0) j->tap_detect_ms = atoi(e); }
    hv_touch_init(&j->touch, sink);
    hv_touch_set_display(&j->touch, j->dw, j->dh);
    hv_touch_set_view(&j->touch, 0, 0, (float)(j->dw - 1), (float)(j->dh - 1));   /* view pixels = guest pixels: x maps to x */
}

void hv_inject_set_paths(HvInject *j, int key_ok, const char *key_why, int mouse_ok, const char *mouse_why) {
    j->key_ok = key_ok ? 1 : 0; j->mouse_ok = mouse_ok ? 1 : 0;
    snprintf(j->key_why, sizeof j->key_why, "%s", key_why ? key_why : "no keyboard device");
    snprintf(j->mouse_why, sizeof j->mouse_why, "%s", mouse_why ? mouse_why : "no mouse device");
}

/* The closed loop's target is in the space the guest's pointer feedback is measured in: the guest's own mode when known, else the app's picture size (the old behaviour). The view stays the app's picture. */
static void apply_space(HvInject *j) {
    int tw = j->gw > 0 ? j->gw : j->dw, th = j->gh > 0 ? j->gh : j->dh;
    hv_touch_set_display(&j->touch, tw, th);
    hv_touch_set_view(&j->touch, 0, 0, (float)(j->dw - 1), (float)(j->dh - 1));
    if (j->gw > 0 && (j->gw != j->dw || j->gh != j->dh) && (j->space_note_w != j->gw || j->space_note_h != j->gh || j->space_note_dw != j->dw || j->space_note_dh != j->dh)) {
        j->space_note_w = j->gw; j->space_note_h = j->gh; j->space_note_dw = j->dw; j->space_note_dh = j->dh;
        say(j, "INPUT-SPACE: the app's picture is %dx%d but the guest's pointer space is %dx%d: targets are SCALED into the guest's space (x*%d/%d)", j->dw, j->dh, j->gw, j->gh, j->gw - 1, j->dw - 1);
    }
}

static void set_display(HvInject *j, int w, int h) {
    if (w < 16 || h < 16 || w > 16384 || h > 16384) return;
    j->dw = w; j->dh = h;
    apply_space(j);
}

void hv_inject_set_guest_space(HvInject *j, int w, int h) {
    if (w < 16 || h < 16 || w > 16384 || h > 16384) return;
    if (j->gw == w && j->gh == h) return;
    j->gw = w; j->gh = h;
    apply_space(j);
}

void hv_inject_set_fast(HvInject *j, int on) { j->fast = on ? 1 : 0; }
void hv_inject_set_policy(HvInject *j, int freeze_n, int merge, int64_t stale_ms, int joblog_max) {
    j->freeze_n = freeze_n < 0 ? 0 : freeze_n; j->queue_merge = merge ? 1 : 0; j->stale_ms = stale_ms < 0 ? 0 : stale_ms; j->joblog_max = joblog_max < 0 ? 0 : joblog_max;
    j->freeze_repeat = HV_INJECT_ABS_FROZEN_REPEAT; if (j->freeze_n > 0 && j->freeze_repeat > j->freeze_n) j->freeze_repeat = j->freeze_n;
}
void hv_inject_set_tap(HvInject *j, int on) { j->tap = on ? 1 : 0; }
void hv_inject_set_tap_times(HvInject *j, int hold_ms, int detect_ms) { if (hold_ms > 0) j->tap_hold_ms = hold_ms; if (detect_ms > 0) j->tap_detect_ms = detect_ms; }
void hv_inject_set_key_delivery(HvInject *j, uint64_t (*queued)(void *), uint64_t (*delivered)(void *), void (*cancel)(void *), void *ctx) {
    if (!queued || !delivered || !cancel) { j->kseq_queued = NULL; j->kseq_delivered = NULL; j->kcancel = NULL; j->kseq_ctx = NULL; return; }
    j->kseq_queued = queued; j->kseq_delivered = delivered; j->kcancel = cancel; j->kseq_ctx = ctx;
}

/* ---- EXPERIMENT hold keys (keydown / keyup) ---- */
static int hold_count(const HvInject *j) { int n = 0; for (int i = 0; i < HV_INJECT_STEPS; i++) if (j->hold_key[i]) n++; return n; }
/* release one held key (code) or all (code 0); returns how many were released */
static int hold_release(HvInject *j, int code) {
    int n = 0;
    for (int i = 0; i < HV_INJECT_STEPS; i++) if (j->hold_key[i] && (!code || j->hold_key[i] == code)) {
        if (j->sink.key) j->sink.key((uint16_t)j->hold_key[i], 0);
        j->keys_up++; j->hold_ups++; n++; j->hold_key[i] = 0;
    }
    return n;
}

/* the running job (aborted) and every queued one (dropped) end here, each counted once; used by abort and release_all */
static void end_all_jobs(HvInject *j) {
    if (j->active) job_end(j, &j->cur, HV_JE_ABORTED, j->abs_retry);
    for (int i = j->qhead; i != j->qtail; i++) job_end(j, &j->q[i % HV_INJECT_QUEUE], HV_JE_DROPPED, 0);
    j->end_reason = HV_JE_DONE;
}
void hv_inject_release_all(HvInject *j) {
    end_all_jobs(j);
    if (j->held_btn && j->sink.mouse_button) { j->sink.mouse_button(0, 0); j->btn_up++; }
    for (int i = 0; i < HV_INJECT_STEPS; i++) if (j->held_key[i]) { if (j->sink.key) j->sink.key((uint16_t)j->held_key[i], 0); j->keys_up++; }
    hold_release(j, 0);
    memset(j->held_key, 0, sizeof j->held_key); j->held_btn = 0; j->active = 0; j->qhead = j->qtail = 0;
    say(j, "release_all: every held key and button released, jobs dropped");
}

void hv_inject_device_reset(HvInject *j) {
    int n = (j->held_btn ? 1 : 0) + hold_count(j);
    int tap = j->active && j->cur.kind == J_KEY;
    if (tap) j->tap_reset_cancelled++;   /* a tap in flight: counted, no UP, no cancel (the reset already cleared the host state); not a delivery failure, so tap_undelivered stays */
    if (!tap) for (int i = 0; i < HV_INJECT_STEPS; i++) if (j->held_key[i]) n++;   /* a tap's own keys are counted by tap_reset_cancelled, not here */
    memset(j->held_key, 0, sizeof j->held_key); memset(j->hold_key, 0, sizeof j->hold_key); j->held_btn = 0;
    if (tap) j->active = 0;   /* a tap waiting for a report the reset discarded */
    j->released_on_reset += (uint64_t)n;
    say(j, "USB device reset%s: %d held key(s)/button forgotten (the guest sees none), %s, nothing sent", j->resetting_gen ? " (controller generation changed)" : "", n, tap ? "the tap in flight is cancelled (tap_reset_cancelled)" : "no tap in flight");
}
void hv_inject_set_reset_gen(HvInject *j, uint64_t (*gen)(void *), void *ctx) { j->reset_gen = gen; j->reset_ctx = ctx; j->reset_seen = gen ? gen(ctx) : 0; }
/* one poll: a changed generation = the controller was reset since the last look; several resets in between are ONE forget (the state is "nothing held" either way) and counted as the generations seen */
static void poll_reset(HvInject *j) {
    if (!j->reset_gen) return;
    uint64_t g = j->reset_gen(j->reset_ctx);
    if (g == j->reset_seen) return;
    j->resets_seen += g - j->reset_seen; j->reset_seen = g;
    j->resetting_gen = 1; hv_inject_device_reset(j); j->resetting_gen = 0;
}

int hv_inject_release_all_wait(HvInject *j, int max_wait_ms) {
    poll_reset(j);   /* a reset since the last tick already emptied the guest's state: nothing of it to release or wait for */
    int hooks = j->kseq_queued && j->kseq_delivered;
    uint64_t q0 = hooks ? j->kseq_queued(j->kseq_ctx) : 0;
    hv_inject_release_all(j);
    if (max_wait_ms > HV_INJECT_RELEASE_WAIT_MS) max_wait_ms = HV_INJECT_RELEASE_WAIT_MS;
    if (max_wait_ms < 0) max_wait_ms = 0;
    j->exit_wait_ms = 0;
    if (!hooks) { j->exit_released_unknown++; say(j, "exit release: no delivery hooks, UP reports sent, delivery unknown (no wait)"); return -1; }
    uint64_t target = j->kseq_queued(j->kseq_ctx);
    if (target == q0) { say(j, "exit release: no key report was needed (nothing pressed on the host side)"); return -1; }
    uint64_t gen0 = j->reset_gen ? j->reset_gen(j->reset_ctx) : 0;
    struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
    int delivered = 0, ms = 0;
    for (;;) {
        if (j->kseq_delivered(j->kseq_ctx) >= target) { delivered = 1; break; }
        if (j->reset_gen && j->reset_gen(j->reset_ctx) != gen0) break;   /* a reset discards the queued reports */
        struct timespec t1; clock_gettime(CLOCK_MONOTONIC, &t1);
        ms = (int)((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000);
        if (ms >= max_wait_ms) break;
        usleep(1000);
    }
    j->exit_wait_ms = ms;
    if (delivered) { j->exit_released_delivered++; say(j, "exit release: UP report #%llu delivered to the guest buffer after %d ms (the guest application is not known to have acted)", (unsigned long long)target, ms); return 1; }
    j->exit_released_abandoned++;
    say(j, "exit release: UP report #%llu NOT delivered within %d ms (bound %d ms) or dropped by a reset: ABANDONED, the machine is stopped anyway", (unsigned long long)target, ms, max_wait_ms);
    return 0;
}
void hv_inject_set_abs_pending(HvInject *j, int (*pending)(void *ctx), void *ctx) { j->abs_pending = pending; j->abs_pending_ctx = ctx; }

/* The settle wait of an absolute report is over early only in the opt-in fast mode, for a first send (no re-send yet), without strict mode, when the guest's feedback cannot be judged anyway (so the old
   code would have gone ahead after the fixed time without checking) and the host has nothing left queued for the guest. Anything else: the old fixed/backed-off time. */
static int abs_settle_early(HvInject *j) {
    if (!j->fast || !j->abs_pending || j->strict || j->abs_retry) return 0;
    HvTouchDiag d; hv_touch_diag(&j->touch, &d);
    if (d.pointer_confirmed && !d.feedback_stale) return 0;
    if (j->abs_pending(j->abs_pending_ctx) != 0) return 0;
    j->fast_early++;
    return 1;
}

/* Queue-full policy (switch queue_merge): the OLDEST waiting move is dropped to make room (the job after it moves up one place, so the order of everything else is unchanged). Only a pure move can go: a click, a key, a
   down or an up is a pair / a state change and is never dropped here, so a button DOWN can never lose its UP. Returns 1 when one was dropped. */
static int drop_oldest_move(HvInject *j) {
    for (int i = j->qhead; i != j->qtail; i++) if (j->q[i % HV_INJECT_QUEUE].kind == J_MOVE) {
        HvInjectJob d = j->q[i % HV_INJECT_QUEUE];
        for (int k2 = i; k2 + 1 != j->qtail; k2++) j->q[k2 % HV_INJECT_QUEUE] = j->q[(k2 + 1) % HV_INJECT_QUEUE];
        j->qtail--; j->dropped_moves++; job_end(j, &d, HV_JE_DROPPED, 0);
        return 1;
    }
    return 0;
}

/* A release that is applied at once because the queue is full: a press of the same key / the button that still waits in the queue WITHOUT its own release behind it is cancelled, so it cannot go down after the
   release was answered. Complete waiting pairs (press, release), other keys, clicks and moves keep their places. press/release: J_KDOWN/J_KUP or J_DOWN/J_UP; code 0 = any key ("keyup all") or the button. */
static int same_press(const HvInjectJob *rel, const HvInjectJob *press) { return rel->kind == J_UP || rel->count || rel->codes[0] == press->codes[0]; }
static int cancel_waiting(HvInject *j, int press, int release, int code) {
    int n = 0; unsigned drop = 0;   /* bit k = the k-th waiting job (HV_INJECT_QUEUE = 16 of them at most) */
    for (int i = j->qhead; i != j->qtail; i++) {
        const HvInjectJob *q = &j->q[i % HV_INJECT_QUEUE];
        if (q->kind != press || (code && q->codes[0] != code)) continue;
        int paired = 0;
        for (int k = i + 1; k != j->qtail && !paired; k++) { const HvInjectJob *r = &j->q[k % HV_INJECT_QUEUE]; paired = r->kind == release && same_press(r, q); }
        if (!paired) drop |= 1u << (i - j->qhead);
    }
    int w = j->qhead, base = j->qhead;
    for (int i = j->qhead; i != j->qtail; i++) { HvInjectJob q = j->q[i % HV_INJECT_QUEUE]; if (drop >> (i - base) & 1u) { job_end(j, &q, HV_JE_DROPPED, 0); n++; continue; } j->q[w++ % HV_INJECT_QUEUE] = q; }
    j->qtail = w; return n;
}
static int waiting_kind(const HvInject *j, int kind) { for (int i = j->qhead; i != j->qtail; i++) if (j->q[i % HV_INJECT_QUEUE].kind == kind) return 1; return 0; }

static int push(HvInject *j, const HvInjectJob *job) {
    if (j->qtail - j->qhead >= HV_INJECT_QUEUE) return -1;
    j->q[j->qtail++ % HV_INJECT_QUEUE] = *job;
    return 0;
}

int hv_inject_command(HvInject *j, const char *line, int64_t now_ms, char *msg, size_t cap) {
    if (j->held_btn) j->held_ms = now_ms;   /* any command while the button is held counts as the sender being alive (stuck-button guard) */
    if (hold_count(j)) j->hold_ms = now_ms;   /* the same for held keys (stuck-key guard) */
#define REFUSE(...) do { if (msg && cap) snprintf(msg, cap, __VA_ARGS__); j->refused++; return -1; } while (0)
    char w[16] = "", a[48] = ""; int x = 0, y = 0;
    int n = sscanf(line, "%15s %47s", w, a);
    if (n < 1) REFUSE("empty command");
    HvInjectJob job; memset(&job, 0, sizeof job);
    if (!strcmp(w, "abort")) {
        if (j->held_btn && j->sink.mouse_button) { j->sink.mouse_button(0, 0); j->btn_up++; }   /* counted, so downs and ups still balance after an abort */
        for (int i = 0; i < HV_INJECT_STEPS; i++) if (j->held_key[i]) { if (j->sink.key) j->sink.key((uint16_t)j->held_key[i], 0); j->keys_up++; }
        hold_release(j, 0);   /* keys held by keydown too */
        end_all_jobs(j);
        memset(j->held_key, 0, sizeof j->held_key); j->held_btn = 0; j->active = 0; j->qhead = j->qtail = 0;
        say(j, "abort: jobs dropped, held button/keys released");
        if (msg && cap) snprintf(msg, cap, "aborted");
        return 0;
    }
    if (!strcmp(w, "strict")) {   /* strict on|off: a click job only clicks when the guest's own pointer feedback shows the target reached; otherwise it is dropped and logged (default off = the old behaviour) */
        if (strcmp(a, "on") && strcmp(a, "off")) REFUSE("strict on|off");
        j->strict = !strcmp(a, "on");
        say(j, "strict click mode %s", j->strict ? "ON (no click without guest-confirmed arrival)" : "OFF");
        if (msg && cap) snprintf(msg, cap, "strict %s", a);
        return 0;
    }
    if (!strcmp(w, "display")) {
        int dw = 0, dh = 0;
        if (sscanf(line, "%*s %d %d", &dw, &dh) != 2 || dw < 16 || dh < 16 || dw > 16384 || dh > 16384) REFUSE("display W H out of range");
        set_display(j, dw, dh);
        if (msg && cap) snprintf(msg, cap, "display %dx%d", dw, dh);
        return 0;
    }
    int is_key_cmd = !strcmp(w, "key") || !strcmp(w, "keydown") || !strcmp(w, "keyup");
    if ((is_key_cmd && !j->key_ok) || ((!strcmp(w, "click") || !strcmp(w, "dclick") || !strcmp(w, "move") || !strcmp(w, "down") || !strcmp(w, "up")) && !j->mouse_ok)) {
        const char *why = is_key_cmd ? j->key_why : j->mouse_why;
        if (msg && cap) snprintf(msg, cap, "%s; input cannot reach the guest", why);
        j->rejected_no_path++;
        return -2;
    }
    if (!strcmp(w, "key")) {
        if (n < 2) REFUSE("key needs a name");
        char t[48]; snprintf(t, sizeof t, "%s", a);
        char *save = NULL;
        for (char *p = strtok_r(t, "+", &save); p; p = strtok_r(NULL, "+", &save)) {
            uint16_t c = hv_inject_key_code(p);
            if (!c) REFUSE("unknown key name '%s'", p);
            if (job.ncodes >= HV_INJECT_STEPS) REFUSE("too many keys");
            job.codes[job.ncodes++] = c;
        }
        if (!job.ncodes) REFUSE("key needs a name");
        job.kind = J_KEY; snprintf(job.text, sizeof job.text, "key %.34s", a);
    } else if (!strcmp(w, "keydown") || !strcmp(w, "keyup")) {   /* EXPERIMENT: explicit hold */
        if (n < 2) REFUSE("%s needs a key name%s", w, w[3] == 'u' ? " or all" : "");
        int up = w[3] == 'u';
        if (up && !strcasecmp(a, "all")) job.count = 1;   /* count 1 = all */
        else { uint16_t c = hv_inject_key_code(a); if (!c) REFUSE("unknown key name '%s'", a); job.codes[0] = c; job.ncodes = 1; }
        job.kind = up ? J_KUP : J_KDOWN; snprintf(job.text, sizeof job.text, "%.7s %.30s", w, a);
        if (up && (j->qtail - j->qhead >= HV_INJECT_QUEUE || (!j->active && j->qhead == j->qtail))) {   /* a release is never refused for a full queue, and an idle injector releases at once */
            int waiting = cancel_waiting(j, J_KDOWN, J_KUP, job.count ? 0 : job.codes[0]), cnt = hold_release(j, job.count ? 0 : job.codes[0]);
            say(j, "%s: %d held key(s) released at once, %d waiting keydown(s) cancelled", job.text, cnt, waiting); if (msg && cap) snprintf(msg, cap, "%s done", job.text); j->jobs_done++;
            return 0;
        }
    } else if (!strcmp(w, "click") || !strcmp(w, "dclick")) {
        job.kind = J_CLICK; job.count = w[0] == 'd' ? 2 : 1;
        if (n >= 2) {
            if (sscanf(line, "%*s %d %d", &x, &y) != 2) REFUSE("%s needs X Y or nothing", w);
            if (x < 0 || y < 0 || x >= j->dw || y >= j->dh) REFUSE("%d,%d is outside the %dx%d picture", x, y, j->dw, j->dh);
            job.x = x; job.y = y;
        } else job.x = job.y = -1;   /* here */
        snprintf(job.text, sizeof job.text, "%s %d,%d", w, job.x, job.y);
    } else if (!strcmp(w, "down")) {   /* press and HOLD the left button at X Y (moves while held are a drag); released by "up", "abort", or the stuck-button guard */
        if (n < 2 || sscanf(line, "%*s %d %d", &x, &y) != 2) REFUSE("down needs X Y");
        if (x < 0 || y < 0 || x >= j->dw || y >= j->dh) REFUSE("%d,%d is outside the %dx%d picture", x, y, j->dw, j->dh);
        job.kind = J_DOWN; job.x = x; job.y = y;
        snprintf(job.text, sizeof job.text, "down %d,%d", x, y);
    } else if (!strcmp(w, "up")) {   /* release the held left button (nothing held: a no-op that is logged) */
        /* a release keeps its place in the order (it must not overtake the drag's own moves), but it is never refused and never waits for a free slot: when the queue is full the oldest queued MOVE is dropped
           for it, and when there is nothing to drop the held button is released at once; an idle injector releases at once too */
        if (j->held_btn && !j->active && j->qhead == j->qtail) { if (j->sink.mouse_button) j->sink.mouse_button(0, 0); j->held_btn = 0; j->btn_up++; j->jobs_done++; say(j, "button left UP (drag end, at once)"); if (msg && cap) snprintf(msg, cap, "up done"); return 0; }
        if (j->qtail - j->qhead >= HV_INJECT_QUEUE) {
            int dropped = 0;
            for (int i = j->qhead; i != j->qtail && !dropped; i++) if (j->q[i % HV_INJECT_QUEUE].kind == J_MOVE) {
                for (int k2 = i; k2 + 1 != j->qtail; k2++) j->q[k2 % HV_INJECT_QUEUE] = j->q[(k2 + 1) % HV_INJECT_QUEUE];
                j->qtail--; dropped = 1; say(j, "queue full: an older move was dropped to make room for the release");
            }
            if (!dropped) {
                if (j->held_btn) { cancel_waiting(j, J_DOWN, J_UP, 0); if (j->sink.mouse_button) j->sink.mouse_button(0, 0); j->held_btn = 0; j->btn_up++; j->jobs_done++; say(j, "queue full: button left UP at once (the queued jobs stay)"); if (msg && cap) snprintf(msg, cap, "up done"); return 0; }
                /* nothing is held yet, but a "down" may still be waiting (queued or being positioned): cancel it, so the release cannot be lost and the button never goes down after it */
                int cancelled = cancel_waiting(j, J_DOWN, J_UP, 0);
                if (j->active && j->cur.kind == J_DOWN && !j->held_btn && !waiting_kind(j, J_UP)) { job_end(j, &j->cur, HV_JE_DROPPED, j->abs_retry); j->active = 0; cancelled++; }
                say(j, "queue full: %d waiting down command(s) cancelled instead of the release", cancelled);
                if (msg && cap) snprintf(msg, cap, "up: %d pending down cancelled", cancelled);
                return 0;
            }
        }
        job.kind = J_UP; snprintf(job.text, sizeof job.text, "up");
    } else if (!strcmp(w, "move")) {   /* pointer only: no button, so hover / menus / "pointer follows my finger" work without clicking */
        if (n < 2 || sscanf(line, "%*s %d %d", &x, &y) != 2) REFUSE("move needs X Y");
        if (x < 0 || y < 0 || x >= j->dw || y >= j->dh) REFUSE("%d,%d is outside the %dx%d picture", x, y, j->dw, j->dh);
        job.kind = J_MOVE; job.x = x; job.y = y;
        snprintf(job.text, sizeof job.text, "move %d,%d", x, y);
    } else REFUSE("unknown command '%s'", w);
    job.id = ++j->next_id; job.q_ms = now_ms; job.s_ms = job.d_ms = job.u_ms = -1; job.depth = (j->qtail - j->qhead) + (j->active ? 1 : 0);
    if (job.kind == J_MOVE) {   /* a newer move replaces an older move that has not finished (a finger or mouse dragging over the preview must not fill the queue with places it has already left) */
        if (j->qhead == j->qtail && j->active && j->cur.kind == J_MOVE) { job_end(j, &j->cur, HV_JE_DROPPED, j->abs_retry); j->merged_moves++; job.s_ms = now_ms; j->cur = job; j->phase = 0; say(j, "retarget: %s", job.text); if (msg && cap) snprintf(msg, cap, "retargeted %s", job.text); return 0; }
        if (j->qhead != j->qtail && j->q[(j->qtail - 1) % HV_INJECT_QUEUE].kind == J_MOVE) { job_end(j, &j->q[(j->qtail - 1) % HV_INJECT_QUEUE], HV_JE_DROPPED, 0); j->merged_moves++; j->q[(j->qtail - 1) % HV_INJECT_QUEUE] = job; if (msg && cap) snprintf(msg, cap, "queued %s (replaced the older move)", job.text); return 0; }
    }
    if (j->queue_merge && j->qtail - j->qhead >= HV_INJECT_QUEUE && drop_oldest_move(j))
        say(j, "queue full: the oldest waiting move was dropped to make room for %s (queue_merge; clicks, keys and button pairs are never dropped; dropped_moves=%llu)", job.text, (unsigned long long)j->dropped_moves);
    if (j->queue_merge && job.kind == J_MOVE && j->qtail - j->qhead >= HV_INJECT_QUEUE) {   /* full of clicks / keys / button jobs only: a move is not worth a refusal, the next click carries its own position */
        j->dropped_moves++; job_end(j, &job, HV_JE_DROPPED, 0);
        if (msg && cap) snprintf(msg, cap, "accepted, then dropped at once: %s (queue full of clicks and keys; nothing was sent)", job.text);
        return 0;
    }
    if (push(j, &job) != 0) { job_end(j, &job, HV_JE_REFUSED, 0); j->refused_full++; say(j, "queue full (%d jobs waiting): %s REFUSED as a whole (nothing of it was sent; refused_full=%llu)", HV_INJECT_QUEUE, job.text, (unsigned long long)j->refused_full); REFUSE("queue full"); }   /* a job is accepted or refused as a whole: a key's down and up are one job, so a refusal can never leave a key or button held */
    say(j, "queued: %s (display %dx%d)", job.text, j->dw, j->dh);
    if (msg && cap) snprintf(msg, cap, "queued %s", job.text);
    return 0;
#undef REFUSE
}

int hv_inject_busy(const HvInject *j) { return j->active || j->qhead != j->qtail; }

static int arrived(HvInject *j, double *ex, double *ey) {
    HvTouchDiag d; hv_touch_diag(&j->touch, &d);
    *ex = d.pointer_x; *ey = d.pointer_y;
    j->arrive_confirmed = d.pointer_confirmed;   /* 1 = the guest's own pointer feedback; 0 = dead reckoning only */
    return d.has_target && d.pointer_known && fabs(d.target_x - d.pointer_x) <= 1.5 && fabs(d.target_y - d.pointer_y) <= 1.5;
}

/* One line that lets a run compare what the app asked for, where the target is in the guest's space, and where the guest's pointer really is (when it can say). tag: at_button_down / after_button_up / move_done. */
static void report_pos(HvInject *j, const char *tag, int64_t now) {
    HvInjectJob *c = &j->cur;
    HvTouchDiag d; hv_touch_diag(&j->touch, &d);
    int tw = j->gw > 0 ? j->gw : j->dw, th = j->gh > 0 ? j->gh : j->dh;
    double tx = j->dw > 1 ? (double)c->x * (tw - 1) / (j->dw - 1) : c->x, ty = j->dh > 1 ? (double)c->y * (th - 1) / (j->dh - 1) : c->y;
    if (c->x < 0) { tx = d.target_x; ty = d.target_y; }
    j->pos_lines++;
    say(j, "INPUT-POS %s: path=%s gain=%.2f requested_in_app_picture=%d,%d app_picture=%dx%d guest_space=%dx%d target_in_guest_space=%.0f,%.0f guest_pointer=%s%d,%d error=%s%.0f,%.0f feedback=%s%s%s after_ms=%lld",
        tag, j->abs_job ? "absolute(USB tablet, one report)" : "relative(closed loop/dead reckoning)", d.gain, c->x, c->y, j->dw, j->dh, j->gw > 0 ? j->gw : 0, j->gw > 0 ? j->gh : 0, tx, ty,
        d.pointer_confirmed ? "" : "ESTIMATE(guest did not say) ", (int)lround(d.pointer_x), (int)lround(d.pointer_y), d.pointer_confirmed ? "" : "ESTIMATE ", d.pointer_x - tx, d.pointer_y - ty,
        d.pointer_confirmed ? "confirmed" : "not-confirmed", d.feedback_stale ? ",FROZEN" : "", d.open_loop ? ",open-loop" : "", (long long)(now - j->start_ms));
}

static void finish(HvInject *j) { job_end(j, &j->cur, j->end_reason, j->abs_retry); j->end_reason = HV_JE_DONE; j->active = 0; j->jobs_done++; }
static void finish_as(HvInject *j, int reason) { j->end_reason = reason; finish(j); }

/* The delivery-failure detector fired (or no report was queued for the DOWN): NO normal UP. The undelivered reports are dropped so the guest never sees a half press and the keyboard state is released; with other
   keys held by keydown only this tap's own keys get an UP (the cancel would release theirs too). Counted in tap_undelivered / tap_recovered_*. */
static void tap_recover(HvInject *j) {
    HvInjectJob *c = &j->cur;
    j->tap_undelivered++;
    int holding = hold_count(j);
    if (holding) { for (int i = c->ncodes - 1; i >= 0; i--) { if (j->sink.key) j->sink.key(c->codes[i], 0); j->keys_up++; } j->tap_recovered_up++; }
    else { j->kcancel(j->kseq_ctx); j->tap_recovered_cancel++; j->keys_up += (uint64_t)c->ncodes; }
    memset(j->held_key, 0, sizeof j->held_key);
    say(j, "tap RECOVERY: DOWN report #%llu not delivered within %d ms (or never queued): no normal UP sent; %s (tap_undelivered=%llu)", (unsigned long long)j->tap_seq, j->tap_detect_ms,
        holding ? "this tap's keys released" : "undelivered key reports cancelled, keyboard state released", (unsigned long long)j->tap_undelivered);
    finish_as(j, HV_JE_TIMEOUT);
}

/* The guest pointer feedback of an absolute job disagrees with the target: is it FROZEN? hv_touch_tick's freeze detection (HV_TOUCH_STALE_STEPS) only runs in the relative closed loop and never during an absolute job, so the
   absolute path has to count for itself: freeze_n consecutive checks (each after a position report and the settle back-off) in which the trusted feedback sat on the very same coordinate. A guest that lags but is alive moves
   its pointer between checks, which restarts the count. Once frozen at a coordinate it is remembered (fz_carry): later jobs whose feedback is still exactly there need only freeze_repeat checks, until the feedback changes.
   freeze_n = 0 (G7_INJECT_ABS_FREEZE=0) = never (the old behaviour: wait up to HV_INJECT_ARRIVE_MS for every job). */
static int abs_frozen_check(HvInject *j) {
    if (j->freeze_n <= 0 || !j->fb_known) return 0;
    if (j->fz_obs > 0 && j->fb_x == j->fz_x && j->fb_y == j->fz_y) j->fz_obs++; else { j->fz_obs = 1; j->fz_x = j->fb_x; j->fz_y = j->fb_y; }
    int need = (j->fz_carry && j->fb_x == j->fz_cx && j->fb_y == j->fz_cy) ? j->freeze_repeat : j->freeze_n;
    if (j->fz_obs < need) return 0;
    j->fz_carry = 1; j->fz_cx = j->fb_x; j->fz_cy = j->fb_y;
    return 1;
}

void hv_inject_tick(HvInject *j, int known, int px, int py, int64_t now) {
    poll_reset(j);
    j->tick_now = now; j->fb_known = known ? 1 : 0; if (known) { j->fb_x = px; j->fb_y = py; }
    if (j->fz_carry && known && (px != j->fz_cx || py != j->fz_cy)) j->fz_carry = 0;   /* the guest's pointer moved again: the remembered freeze is over */
    hv_touch_pointer(&j->touch, known, px, py);
    {   /* an absolute job owns the pointer: the relative closed loop must not move it - neither while it runs nor in the cycle that is about to start it */
        int abs_now = j->active && j->abs_job;
        int abs_next = !j->active && j->qhead != j->qtail && j->sink.mouse_abs && j->dw > 0 && j->dh > 0 && j->q[j->qhead % HV_INJECT_QUEUE].x >= 0 &&
                       (j->q[j->qhead % HV_INJECT_QUEUE].kind == J_MOVE || j->q[j->qhead % HV_INJECT_QUEUE].kind == J_CLICK || j->q[j->qhead % HV_INJECT_QUEUE].kind == J_DOWN);
        if (!abs_now && !abs_next) hv_touch_tick(&j->touch, now);
    }
    { HvTouchDiag sd; hv_touch_diag(&j->touch, &sd);
      if (sd.stale_count != j->stale_seen) { j->stale_seen = sd.stale_count; say(j, "guest pointer feedback FROZEN at %d,%d (unchanged over %d steps although moves were sent): ignored; the pointer is re-homed to the top-left corner (overshoot, the guest clamps) and then dead-reckoned from there with learned gain %.2f (%d samples; 1.00 = none learned) - arrival is an ESTIMATE, not proven", px, py, HV_TOUCH_STALE_STEPS, sd.gain, sd.gain_samples); } }
    if (j->held_btn && !j->active && j->qhead == j->qtail && now - j->held_ms > HV_INJECT_HELD_MAX_MS) {
        if (j->sink.mouse_button) j->sink.mouse_button(0, 0);
        j->held_btn = 0; j->btn_up++; say(j, "stuck-button guard: no command for %d ms while the left button was held: released", HV_INJECT_HELD_MAX_MS);
    }
    if (hold_count(j) && now - j->hold_ms > HV_INJECT_HELD_MAX_MS && !(j->active && j->cur.kind == J_KEY)) {
        int cnt = hold_release(j, 0); j->hold_guard_released += (uint64_t)cnt;
        say(j, "stuck-key guard: no command for %d ms while %d key(s) were held by keydown: released", HV_INJECT_HELD_MAX_MS, cnt);
    }
    if (!j->active) {
        for (;;) {
            if (j->qhead == j->qtail) return;
            j->cur = j->q[j->qhead++ % HV_INJECT_QUEUE];
            if (j->stale_ms > 0 && j->cur.kind == J_CLICK && now - j->cur.q_ms > j->stale_ms) {   /* waited too long: the screen the user tapped on may be gone (default OFF, see host/input_inject.h) */
                j->stale_dropped++; say(j, "STALE: %s waited %lld ms in the queue (limit %lld ms, G7_INJECT_STALE_MS): NOT executed, nothing was sent (stale_dropped=%llu)", j->cur.text, (long long)(now - j->cur.q_ms), (long long)j->stale_ms, (unsigned long long)j->stale_dropped);
                job_end(j, &j->cur, HV_JE_STALE, 0); continue;
            }
            break;
        }
        j->active = 1; j->phase = 0; j->clicks_done = 0; j->start_ms = j->phase_ms = now; j->abs_job = 0; j->abs_denied = 0; j->abs_retry = 0; j->fz_obs = 0; j->end_reason = HV_JE_DONE; j->cur.s_ms = now;
        say(j, "start: %s (guest pointer feedback %s)", j->cur.text, known ? "known" : "NOT available, dead reckoning");
    }
    HvInjectJob *c = &j->cur;
    if (j->sink.mouse_abs && !j->abs_denied && j->dw > 0 && j->dh > 0 && c->x >= 0 && ((c->kind == J_MOVE && j->phase == 0) || ((c->kind == J_CLICK || c->kind == J_DOWN) && j->phase == 0))) {
        /* an absolute pointer device (USB tablet): one position report is the whole move; no closed loop, no arrival wait */
        hv_touch_clear_target(&j->touch);   /* the relative closed loop must not add its own movement on top of the absolute report */
        if (!j->sink.mouse_abs(c->x, c->y, j->dw, j->dh)) { j->abs_denied = 1; say(j, "no USB tablet usable now (absent, or the guest has not configured it yet): this job uses the relative closed loop"); }
        else {
        j->abs_moves++; j->abs_job = 1;
        if (c->kind == J_MOVE) {
            /* the report only queued the position: the guest has not had time to move its pointer, so a feedback line read now (after_ms=0) says nothing about arrival. Log it as "move_sent" and judge the move after the settle time. */
            report_pos(j, "move_sent", now);
            j->phase = 3; j->phase_ms = now;
            return;
        }
        say(j, "absolute pointer at guest %d,%d (one report, no closed loop)", c->x, c->y);
        j->phase = 2; j->phase_ms = now; j->abs_wait = 1;
        return;
        }
    }
    if (j->abs_job && c->kind == J_MOVE && j->phase == 3) {   /* absolute move: judged after the settle time, with the same re-send rule as a click (backoff, checked return, deadline) */
        if (now - j->phase_ms < ((int64_t)HV_INJECT_ABS_SETTLE_MS << (j->abs_retry < 5 ? j->abs_retry : 5)) && !abs_settle_early(j)) return;
        HvTouchDiag md; hv_touch_diag(&j->touch, &md);
        int tw = j->gw > 0 ? j->gw : j->dw, th = j->gh > 0 ? j->gh : j->dh;
        double tx = j->dw > 1 ? (double)c->x * (tw - 1) / (j->dw - 1) : c->x, ty = j->dh > 1 ? (double)c->y * (th - 1) / (j->dh - 1) : c->y;
        int trusted = md.pointer_confirmed && !md.feedback_stale;
        int agree = trusted && fabs(md.pointer_x - tx) <= HV_INJECT_ABS_TOL_PX && fabs(md.pointer_y - ty) <= HV_INJECT_ABS_TOL_PX;
        if (trusted && !agree && abs_frozen_check(j)) {   /* the same wrong coordinate over freeze_n checks: waiting longer proves nothing, the move ends here and says so */
            j->abs_mismatch++; j->frozen_jobs++;
            say(j, "absolute move: guest pointer feedback FROZEN at %d,%d over %d position reports (target %.0f,%.0f): not waiting for it (frozen)", j->fb_x, j->fb_y, j->fz_obs, tx, ty);
            report_pos(j, "move_done_FROZEN", now);
            finish_as(j, HV_JE_FROZEN); return;
        }
        if (trusted && !agree && now - j->start_ms < HV_INJECT_ARRIVE_MS) {
            j->abs_retry++; j->abs_resent++;
            say(j, "absolute move: guest feedback %.0f,%.0f is not at target %.0f,%.0f: position report sent again (#%d)", md.pointer_x, md.pointer_y, tx, ty, j->abs_retry);
            if (!j->sink.mouse_abs(c->x, c->y, j->dw, j->dh)) { say(j, "USB tablet no longer usable: the move is dropped"); finish_as(j, HV_JE_DROPPED); return; }
            j->phase_ms = now; return;
        }
        if (trusted && !agree) j->abs_mismatch++;
        report_pos(j, agree ? "move_done" : (trusted ? "move_done_MISMATCH" : "move_done_unverified"), now);
        finish_as(j, agree ? HV_JE_EXACT : (trusted ? HV_JE_TIMEOUT : HV_JE_UNVERIFIED)); return;
    }
    if (c->kind == J_UP) {
        if (j->held_btn) { if (j->sink.mouse_button) j->sink.mouse_button(0, 0); c->u_ms = now; j->held_btn = 0; j->btn_up++; say(j, "button left UP (drag end)"); }
        else say(j, "up: no button was held");
        finish(j); return;
    }
    if (c->kind == J_KDOWN) {
        int have = 0, slot = -1;
        for (int i = 0; i < HV_INJECT_STEPS; i++) { if (j->hold_key[i] == c->codes[0]) have = 1; if (slot < 0 && !j->hold_key[i]) slot = i; }
        if (have) say(j, "keydown code %u: already held", c->codes[0]);
        else if (slot < 0) say(j, "keydown code %u: too many held keys, not sent", c->codes[0]);
        else { if (j->sink.key) j->sink.key(c->codes[0], 1); j->hold_key[slot] = c->codes[0]; j->keys_down++; j->hold_downs++; j->hold_ms = now; say(j, "keydown code %u: HELD until keyup / abort / reset / guard", c->codes[0]); }
        finish(j); return;
    }
    if (c->kind == J_KUP) {
        int cnt = hold_release(j, c->count ? 0 : c->codes[0]);
        say(j, "%s: %d held key(s) released", c->text, cnt);
        finish(j); return;
    }
    if (c->kind == J_KEY) {
        int tap_on = j->tap && j->kseq_queued && j->kseq_delivered && j->kcancel;
        if (j->tap && !tap_on && !j->tap_nohook_noted) { j->tap_nohook_noted = 1; say(j, "tap mode is ON but the runner gave no key-delivery hooks: keys keep the fixed %d ms down time (nothing is waited for)", HV_INJECT_KEY_MS); }
        if (tap_on && j->phase >= 5) {   /* TAP: 5 = DOWN sent, waiting for THAT report to be delivered; 6 = delivered, holding */
            if (j->phase == 5) {
                if (j->kseq_delivered(j->kseq_ctx) >= j->tap_seq) { j->tap_ok++; say(j, "tap: DOWN report #%llu delivered after %lld ms: holding %d ms", (unsigned long long)j->tap_seq, (long long)(now - j->phase_ms), j->tap_hold_ms); j->phase = 6; j->phase_ms = now; }
                else if (now - j->phase_ms >= j->tap_detect_ms) { tap_recover(j); return; }
            } else if (now - j->phase_ms >= j->tap_hold_ms) {
                for (int i = c->ncodes - 1; i >= 0; i--) { if (j->sink.key) j->sink.key(c->codes[i], 0); j->held_key[i] = 0; j->keys_up++; say(j, "key up code %u (tap held %lld ms after delivery)", c->codes[i], (long long)(now - j->phase_ms)); }
                finish(j);
                if (j->fast && !j->in_chain && j->qhead != j->qtail) { j->in_chain = 1; hv_inject_tick(j, known, px, py, now); j->in_chain = 0; }
            }
            return;
        }
        if (j->phase == 0) {
            uint64_t q0 = tap_on ? j->kseq_queued(j->kseq_ctx) : 0;
            for (int i = 0; i < c->ncodes; i++) { if (j->sink.key) j->sink.key(c->codes[i], 1); j->held_key[i] = c->codes[i]; j->keys_down++; say(j, "key down code %u -> hv_vm_key (virtual USB HID keyboard report queued)", c->codes[i]); }
            if (tap_on) {
                j->taps++; j->tap_seq = j->kseq_queued(j->kseq_ctx);
                j->phase = 5; j->phase_ms = now;
                if (j->tap_seq == q0) { j->tap_not_queued++; tap_recover(j); return; }   /* no report was queued for the DOWN (refused / unmapped): nothing to wait for */
                return;
            }
            j->phase = 1; j->phase_ms = now;
        } else if (now - j->phase_ms >= HV_INJECT_KEY_MS) {
            for (int i = c->ncodes - 1; i >= 0; i--) { if (j->sink.key) j->sink.key(c->codes[i], 0); j->held_key[i] = 0; j->keys_up++; say(j, "key up code %u", c->codes[i]); }
            finish(j);
            if (j->fast && !j->in_chain && j->qhead != j->qtail) { j->in_chain = 1; hv_inject_tick(j, known, px, py, now); j->in_chain = 0; }   /* the next queued job starts now, not one loop pass later */
        }
        return;
    }
    if (c->kind == J_MOVE) {
        double mx = 0, my = 0;
        if (j->phase == 0) {
            hv_touch_event(&j->touch, HV_TOUCH_DOWN, 7, (float)c->x, (float)c->y, now);
            hv_touch_event(&j->touch, HV_TOUCH_UP, 7, (float)c->x, (float)c->y, now + HV_TOUCH_TAP_MS + 1000);   /* too late to be a tap: sets the target, clicks nothing */
            say(j, "target guest %d,%d set (closed loop on the pointer), no button", c->x, c->y);
            j->phase = 1; j->phase_ms = now;
        } else if (arrived(j, &mx, &my)) {
            if (j->arrive_confirmed) say(j, "pointer arrived at %.0f,%.0f (confirmed by the guest's pointer feedback)", mx, my);
            else say(j, "pointer ESTIMATED at %.0f,%.0f (ESTIMATE ONLY: host dead reckoning, not an arrival: the guest has not confirmed it)", mx, my);
            report_pos(j, "move_done", now);
            finish_as(j, j->arrive_confirmed ? HV_JE_EXACT : HV_JE_UNVERIFIED);
        } else if (now - j->phase_ms >= HV_INJECT_ARRIVE_MS) {
            say(j, "pointer did NOT arrive within %d ms (now %.0f,%.0f)", HV_INJECT_ARRIVE_MS, mx, my);
            finish_as(j, HV_JE_TIMEOUT);
        }
        return;
    }
    /* click */
    double ex, ey;
    switch (j->phase) {
    case 0:
        if (c->x >= 0) {   /* a DOWN and an UP that is too late to be a tap: sets the target and clicks nothing (a held finger would turn into a right click after 500 ms) */
            hv_touch_event(&j->touch, HV_TOUCH_DOWN, 7, (float)c->x, (float)c->y, now);
            hv_touch_event(&j->touch, HV_TOUCH_UP, 7, (float)c->x, (float)c->y, now + HV_TOUCH_TAP_MS + 1000);
            say(j, "target guest %d,%d set (closed loop on the pointer)", c->x, c->y);
            j->phase = 1;
        } else j->phase = 2;
        j->phase_ms = now;
        break;
    case 1: {
        int ok = arrived(j, &ex, &ey);
        int good = ok && (!j->strict || j->arrive_confirmed);
        if (good || now - j->phase_ms >= HV_INJECT_ARRIVE_MS) {
            if (!good && j->strict) {
                say(j, "STRICT: guest-confirmed arrival not seen within %d ms (now %.0f,%.0f, %s): NOT clicking", HV_INJECT_ARRIVE_MS, ex, ey, ok ? "estimate only" : "pointer not at target");
                j->strict_skipped++;
                finish_as(j, HV_JE_STRICT);
                break;
            }
            j->end_reason = ok ? (j->arrive_confirmed ? HV_JE_EXACT : HV_JE_UNVERIFIED) : HV_JE_TIMEOUT;
            if (ok && j->arrive_confirmed) say(j, "pointer arrived at %.0f,%.0f (confirmed by the guest's pointer feedback)", ex, ey);
            else if (ok) say(j, "pointer ESTIMATED at %.0f,%.0f (ESTIMATE ONLY: dead reckoning, no usable guest pointer feedback, so guest arrival is NOT proven): clicking on the estimate", ex, ey);
            else say(j, "pointer did NOT arrive within %d ms (now %.0f,%.0f): clicking anyway", HV_INJECT_ARRIVE_MS, ex, ey);
            j->phase = 2;
        }
        break;
    }
    case 2:
        if (j->abs_wait) {
            if (now - j->phase_ms < ((int64_t)HV_INJECT_ABS_SETTLE_MS << (j->abs_retry < 5 ? j->abs_retry : 5)) && !abs_settle_early(j)) break;   /* 20, 40, 80 ... 640 ms: a stalled guest is not flooded with position reports */
            /* the report is ordered before the button (one FIFO), but the guest may not have moved yet (a stalled device lock can take seconds). With trustworthy guest feedback that disagrees,
               the position is re-sent every settle interval until the arrive deadline; the click only goes once the feedback agrees. Without feedback nothing can be checked (unchanged behaviour). */
            HvTouchDiag ad; hv_touch_diag(&j->touch, &ad);
            if (c->x >= 0 && j->dw > 0) {
                int trusted = ad.pointer_confirmed && !ad.feedback_stale;
                int tw = j->gw > 0 ? j->gw : j->dw, th = j->gh > 0 ? j->gh : j->dh;
                double tx = j->dw > 1 ? (double)c->x * (tw - 1) / (j->dw - 1) : c->x, ty = j->dh > 1 ? (double)c->y * (th - 1) / (j->dh - 1) : c->y;
                int agree = trusted && fabs(ad.pointer_x - tx) <= HV_INJECT_ABS_TOL_PX && fabs(ad.pointer_y - ty) <= HV_INJECT_ABS_TOL_PX;
                if (j->strict && !agree) {   /* strict means the same for both devices: no click without guest-confirmed arrival */
                    if (now - j->start_ms < HV_INJECT_ARRIVE_MS) {
                        if (trusted) { j->abs_retry++; j->abs_resent++; if (!j->sink.mouse_abs(c->x, c->y, j->dw, j->dh)) { say(j, "STRICT: USB tablet gone while re-sending the position: NOT clicking"); j->strict_skipped++; finish_as(j, HV_JE_STRICT); break; } }
                        j->phase_ms = now; break;
                    }
                    say(j, "STRICT: guest-confirmed arrival not seen within %d ms (%s): NOT clicking", HV_INJECT_ARRIVE_MS, trusted ? "feedback differs from the target" : "no trustworthy feedback");
                    j->strict_skipped++; finish_as(j, HV_JE_STRICT); break;
                }
                j->end_reason = agree ? HV_JE_EXACT : (trusted ? HV_JE_TIMEOUT : HV_JE_UNVERIFIED);
                if (trusted && !agree && abs_frozen_check(j)) {   /* the same wrong coordinate over freeze_n checks (see abs_frozen_check): stop waiting, send the button and say it was frozen */
                    j->abs_mismatch++; j->frozen_jobs++; j->end_reason = HV_JE_FROZEN;
                    say(j, "absolute pointer: guest pointer feedback FROZEN at %d,%d over %d position reports (target %.0f,%.0f, %d re-sends): not waiting for it, button goes now (frozen)", j->fb_x, j->fb_y, j->fz_obs, tx, ty, j->abs_retry);
                } else if (trusted && !agree) {
                    if (now - j->start_ms < HV_INJECT_ARRIVE_MS) {
                        j->abs_retry++; j->abs_resent++;
                        say(j, "absolute pointer: guest feedback %.0f,%.0f is not at target %.0f,%.0f: position report sent again (#%d)", ad.pointer_x, ad.pointer_y, tx, ty, j->abs_retry);
                        if (!j->sink.mouse_abs(c->x, c->y, j->dw, j->dh)) { j->abs_denied = 1; j->abs_job = 0; j->abs_wait = 0; j->phase = 0; j->phase_ms = now; say(j, "USB tablet no longer usable: this job falls back to the relative closed loop"); break; }
                        j->phase_ms = now; break;
                    }
                    j->abs_mismatch++;
                    say(j, "absolute pointer: guest feedback %.0f,%.0f still differs from target %.0f,%.0f after %d ms and %d re-sends: clicking anyway (non-strict)", ad.pointer_x, ad.pointer_y, tx, ty, HV_INJECT_ARRIVE_MS, j->abs_retry);
                }
            }
            j->abs_wait = 0;
        }
        if (c->kind == J_DOWN && j->held_btn) { say(j, "down: the button is already held"); finish(j); break; }
        if (j->sink.mouse_button) j->sink.mouse_button(0, 1);
        if (c->d_ms < 0) c->d_ms = now;
        report_pos(j, "at_button_down", now);
        j->held_btn = 1; j->btn_down++; say(j, j->abs_job ? "button left DOWN -> hv_vm_mouse_button (USB tablet button report queued)" : "button left DOWN -> hv_vm_mouse_button (pointer-device event queued)");
        if (c->kind == J_DOWN) { j->held_ms = now; finish(j); break; }   /* held until "up" (a release asked for earlier is done by the next tick) */
        j->phase = 3; j->phase_ms = now;
        break;
    case 3:
        if (now - j->phase_ms >= HV_INJECT_HOLD_MS) {
            if (j->sink.mouse_button) j->sink.mouse_button(0, 0);
            c->u_ms = now; j->held_btn = 0; j->btn_up++; j->clicks_done++; say(j, "button left UP (click %d of %d)", j->clicks_done, c->count);
            report_pos(j, "after_button_up", now);
            if (j->clicks_done < c->count) { j->phase = 4; j->phase_ms = now; } else finish(j);
        }
        break;
    case 4:
        if (now - j->phase_ms >= HV_INJECT_DOUBLE_GAP_MS) j->phase = 2;
        break;
    }
}

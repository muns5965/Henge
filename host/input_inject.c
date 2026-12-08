#include "input_inject.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum { J_KEY = 1, J_CLICK = 2, J_MOVE = 3, J_DOWN = 4, J_UP = 5 };
/* Linux input codes (the numbers hv_vm_key takes; the same table host/key_map_table.h maps Android keys to). */
static const struct { const char *name; uint16_t code; } KEYS[] = {
    {"enter", 28}, {"tab", 15}, {"space", 57}, {"esc", 1}, {"up", 103}, {"down", 108}, {"left", 105}, {"right", 106},
    {"shift", 42}, {"ctrl", 29}, {"alt", 56}, {"cmd", 125},
    {"backspace", 14}, {"delete", 111}, {"home", 102}, {"end", 107}, {"pageup", 104}, {"pagedown", 109},
    /* letters and digits (Linux input codes, US layout: the guest maps the position, not the character) */
    {"q", 16}, {"w", 17}, {"e", 18}, {"r", 19}, {"t", 20}, {"y", 21}, {"u", 22}, {"i", 23}, {"o", 24}, {"p", 25},
    {"a", 30}, {"s", 31}, {"d", 32}, {"f", 33}, {"g", 34}, {"h", 35}, {"j", 36}, {"k", 37}, {"l", 38},
    {"z", 44}, {"x", 45}, {"c", 46}, {"v", 47}, {"b", 48}, {"n", 49}, {"m", 50},
    {"1", 2}, {"2", 3}, {"3", 4}, {"4", 5}, {"5", 6}, {"6", 7}, {"7", 8}, {"8", 9}, {"9", 10}, {"0", 11},
    {"minus", 12}, {"equal", 13}, {"lbracket", 26}, {"rbracket", 27}, {"semicolon", 39}, {"quote", 40}, {"grave", 41}, {"backslash", 43},
    {"comma", 51}, {"dot", 52}, {"slash", 53},
    {"f1", 59}, {"f2", 60}, {"f3", 61}, {"f4", 62}, {"f5", 63}, {"f6", 64}, {"f7", 65}, {"f8", 66}, {"f9", 67}, {"f10", 68}, {"f11", 87}, {"f12", 88},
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

void hv_inject_init(HvInject *j, const HvInputSink *sink, void (*log)(void *, const char *), void *log_ctx) {
    memset(j, 0, sizeof *j);
    if (sink) j->sink = *sink;
    j->log = log; j->log_ctx = log_ctx; j->dw = 1920; j->dh = 1080;
    j->key_ok = j->mouse_ok = 1;
    { const char *e = getenv("HV_INJECT_FAST"); if (!e || !e[0]) e = getenv("G7_INJECT_FAST"); j->fast = e && e[0] && strcmp(e, "0"); }   /* G7_INJECT_FAST: the clone runner scrubs every HV_* variable before this runs */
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

static int push(HvInject *j, const HvInjectJob *job) {
    if (j->qtail - j->qhead >= HV_INJECT_QUEUE) return -1;
    j->q[j->qtail++ % HV_INJECT_QUEUE] = *job;
    return 0;
}

int hv_inject_command(HvInject *j, const char *line, int64_t now_ms, char *msg, size_t cap) {
    if (j->held_btn) j->held_ms = now_ms;   /* any command while the button is held counts as the sender being alive (stuck-button guard) */
#define REFUSE(...) do { if (msg && cap) snprintf(msg, cap, __VA_ARGS__); j->refused++; return -1; } while (0)
    char w[16] = "", a[48] = ""; int x = 0, y = 0;
    int n = sscanf(line, "%15s %47s", w, a);
    if (n < 1) REFUSE("empty command");
    HvInjectJob job; memset(&job, 0, sizeof job);
    if (!strcmp(w, "abort")) {
        if (j->held_btn && j->sink.mouse_button) { j->sink.mouse_button(0, 0); j->btn_up++; }   /* counted, so downs and ups still balance after an abort */
        for (int i = 0; i < HV_INJECT_STEPS; i++) if (j->held_key[i]) { if (j->sink.key) j->sink.key((uint16_t)j->held_key[i], 0); j->keys_up++; }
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
    if ((!strcmp(w, "key") && !j->key_ok) || ((!strcmp(w, "click") || !strcmp(w, "dclick") || !strcmp(w, "move") || !strcmp(w, "down") || !strcmp(w, "up")) && !j->mouse_ok)) {
        const char *why = !strcmp(w, "key") ? j->key_why : j->mouse_why;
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
                if (j->held_btn) { if (j->sink.mouse_button) j->sink.mouse_button(0, 0); j->held_btn = 0; j->btn_up++; j->jobs_done++; say(j, "queue full: button left UP at once (the queued jobs stay)"); if (msg && cap) snprintf(msg, cap, "up done"); return 0; }
                /* nothing is held yet, but a "down" may still be waiting (queued or being positioned): cancel it, so the release cannot be lost and the button never goes down after it */
                int cancelled = 0, w2 = j->qhead;
                for (int i = j->qhead; i != j->qtail; i++) { HvInjectJob q = j->q[i % HV_INJECT_QUEUE]; if (q.kind == J_DOWN) { cancelled++; continue; } j->q[w2++ % HV_INJECT_QUEUE] = q; }
                j->qtail = w2;
                if (j->active && j->cur.kind == J_DOWN && !j->held_btn) { j->active = 0; cancelled++; }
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
    if (job.kind == J_MOVE) {   /* a newer move replaces an older move that has not finished (a finger or mouse dragging over the preview must not fill the queue with places it has already left) */
        if (j->qhead == j->qtail && j->active && j->cur.kind == J_MOVE) { j->cur = job; j->phase = 0; say(j, "retarget: %s", job.text); if (msg && cap) snprintf(msg, cap, "retargeted %s", job.text); return 0; }
        if (j->qhead != j->qtail && j->q[(j->qtail - 1) % HV_INJECT_QUEUE].kind == J_MOVE) { j->q[(j->qtail - 1) % HV_INJECT_QUEUE] = job; if (msg && cap) snprintf(msg, cap, "queued %s (replaced the older move)", job.text); return 0; }
    }
    if (push(j, &job) != 0) { j->refused_full++; say(j, "queue full (%d jobs waiting): %s REFUSED as a whole (nothing of it was sent; refused_full=%llu)", HV_INJECT_QUEUE, job.text, (unsigned long long)j->refused_full); REFUSE("queue full"); }   /* a job is accepted or refused as a whole: a key's down and up are one job, so a refusal can never leave a key or button held */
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

static void finish(HvInject *j) { j->active = 0; j->jobs_done++; }

void hv_inject_tick(HvInject *j, int known, int px, int py, int64_t now) {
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
    if (!j->active) {
        if (j->qhead == j->qtail) return;
        j->cur = j->q[j->qhead++ % HV_INJECT_QUEUE]; j->active = 1; j->phase = 0; j->clicks_done = 0; j->start_ms = j->phase_ms = now; j->abs_job = 0; j->abs_denied = 0; j->abs_retry = 0;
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
        if (trusted && !agree && now - j->start_ms < HV_INJECT_ARRIVE_MS) {
            j->abs_retry++; j->abs_resent++;
            say(j, "absolute move: guest feedback %.0f,%.0f is not at target %.0f,%.0f: position report sent again (#%d)", md.pointer_x, md.pointer_y, tx, ty, j->abs_retry);
            if (!j->sink.mouse_abs(c->x, c->y, j->dw, j->dh)) { say(j, "USB tablet no longer usable: the move is dropped"); finish(j); return; }
            j->phase_ms = now; return;
        }
        if (trusted && !agree) j->abs_mismatch++;
        report_pos(j, agree ? "move_done" : (trusted ? "move_done_MISMATCH" : "move_done_unverified"), now);
        finish(j); return;
    }
    if (c->kind == J_UP) {
        if (j->held_btn) { if (j->sink.mouse_button) j->sink.mouse_button(0, 0); j->held_btn = 0; j->btn_up++; say(j, "button left UP (drag end)"); }
        else say(j, "up: no button was held");
        finish(j); return;
    }
    if (c->kind == J_KEY) {
        if (j->phase == 0) {
            for (int i = 0; i < c->ncodes; i++) { if (j->sink.key) j->sink.key(c->codes[i], 1); j->held_key[i] = c->codes[i]; j->keys_down++; say(j, "key down code %u -> hv_vm_key (virtual USB HID keyboard report queued)", c->codes[i]); }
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
            finish(j);
        } else if (now - j->phase_ms >= HV_INJECT_ARRIVE_MS) {
            say(j, "pointer did NOT arrive within %d ms (now %.0f,%.0f)", HV_INJECT_ARRIVE_MS, mx, my);
            finish(j);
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
                finish(j);
                break;
            }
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
                        if (trusted) { j->abs_retry++; j->abs_resent++; if (!j->sink.mouse_abs(c->x, c->y, j->dw, j->dh)) { say(j, "STRICT: USB tablet gone while re-sending the position: NOT clicking"); j->strict_skipped++; finish(j); break; } }
                        j->phase_ms = now; break;
                    }
                    say(j, "STRICT: guest-confirmed arrival not seen within %d ms (%s): NOT clicking", HV_INJECT_ARRIVE_MS, trusted ? "feedback differs from the target" : "no trustworthy feedback");
                    j->strict_skipped++; finish(j); break;
                }
                if (trusted && !agree) {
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
        report_pos(j, "at_button_down", now);
        j->held_btn = 1; j->btn_down++; say(j, j->abs_job ? "button left DOWN -> hv_vm_mouse_button (USB tablet button report queued)" : "button left DOWN -> hv_vm_mouse_button (pointer-device event queued)");
        if (c->kind == J_DOWN) { j->held_ms = now; finish(j); break; }   /* held until "up" (a release asked for earlier is done by the next tick) */
        j->phase = 3; j->phase_ms = now;
        break;
    case 3:
        if (now - j->phase_ms >= HV_INJECT_HOLD_MS) {
            if (j->sink.mouse_button) j->sink.mouse_button(0, 0);
            j->held_btn = 0; j->btn_up++; j->clicks_done++; say(j, "button left UP (click %d of %d)", j->clicks_done, c->count);
            report_pos(j, "after_button_up", now);
            if (j->clicks_done < c->count) { j->phase = 4; j->phase_ms = now; } else finish(j);
        }
        break;
    case 4:
        if (now - j->phase_ms >= HV_INJECT_DOUBLE_GAP_MS) j->phase = 2;
        break;
    }
}

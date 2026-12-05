#include "touch_input.h"

#include <math.h>
#include <string.h>

#define NO_FB_WAIT_MS 50   /* with feedback: do not send another step until the pointer moved or this long passed */

void hv_touch_init(HvTouch *t, const HvInputSink *sink) {
    memset(t, 0, sizeof *t);
    if (sink) t->sink = *sink;
    t->vw = t->vh = 1; t->dw = 1920; t->dh = 1080;
    t->ev_last_action = -1;
    t->best_dist = 1e9; t->open_len_ms = HV_TOUCH_OPEN_MS;
    t->gain = 1.0;
}

void hv_touch_set_view(HvTouch *t, float x, float y, float w, float h) { t->vx = x; t->vy = y; t->vw = w > 1 ? w : 1; t->vh = h > 1 ? h : 1; }
void hv_touch_set_display(HvTouch *t, int w, int h) { if (w > 0 && h > 0) { t->dw = w; t->dh = h; } }

int hv_touch_follow_display(HvTouch *t, int w, int h) {
    if (w <= 0 || h <= 0 || (t->dw == w && t->dh == h)) return 0;
    t->dw = w; t->dh = h;
    if (t->has_target) {   /* the same finger position, in the new pixels (tgt_seq is not a new target: it is not bumped) */
        double fx = (t->tgt_src_x - t->vx) / t->vw, fy = (t->tgt_src_y - t->vy) / t->vh;
        fx = fx < 0 ? 0 : fx > 1 ? 1 : fx; fy = fy < 0 ? 0 : fy > 1 ? 1 : fy;
        t->tx = fx * (t->dw - 1); t->ty = fy * (t->dh - 1);
    }
    return 1;
}

/* A gain sample: what the guest's pointer moved (feedback delta) against what we sent since the feedback last changed. Only axes with enough sent, the same direction, and no edge
   clamp (before or after) count; the sample is the ratio of the summed magnitudes. */
static void gain_sample(HvTouch *t, int nx, int ny) {
    double num = 0, den = 0;
    double ob[2] = {(double)nx - t->last_fb_x, (double)ny - t->last_fb_y}, sd[2] = {t->acc_dx, t->acc_dy};
    int lo[2] = {t->last_fb_x, t->last_fb_y}, hi[2] = {nx, ny}, dim[2] = {t->dw, t->dh};
    for (int a = 0; a < 2; a++) {
        if (fabs(sd[a]) < HV_TOUCH_GAIN_MIN_SENT || ob[a] * sd[a] <= 0) continue;
        if (lo[a] < 2 || hi[a] < 2 || lo[a] > dim[a] - 3 || hi[a] > dim[a] - 3) continue;   /* clamped at an edge: says nothing about gain */
        num += fabs(ob[a]); den += fabs(sd[a]);
    }
    if (den <= 0) return;
    double g = num / den;
    if (g < 0.2 || g > 6.0) return;                    /* not a pointer gain (lag, a jump, a second source) */
    t->gain = t->gain_n ? 0.6 * t->gain + 0.4 * g : g;
    t->gain_n++;
}

void hv_touch_pointer(HvTouch *t, int known, int x, int y) {
    if (known) {
        if (!t->known || x != t->last_fb_x || y != t->last_fb_y) {   /* the feedback moved: it is alive (again) */
            if (t->known && !t->stale && !t->open_loop && (t->acc_dx || t->acc_dy)) gain_sample(t, x, y);
            t->acc_dx = t->acc_dy = 0;
            t->fb_changed = 1; t->stale = 0; t->nofb_sends = 0;
        }
        t->last_fb_x = x; t->last_fb_y = y;
        t->px = x; t->py = y;
        /* While the feedback is trusted it is the best reference there is: keep the dead-reckoned pointer on it, so that when the feedback goes away the estimate starts from where the
           guest really was and not from an old home / an old estimate (moves sent under feedback are not counted in ex, ey). */
        if (!t->stale && !t->open_loop) { t->ex = x; t->ey = y; t->homed = 1; t->dr_travel = 0; }
    }
    t->known = known;
}

static void map_to_target(HvTouch *t, float x, float y) {
    double fx = (x - t->vx) / t->vw, fy = (y - t->vy) / t->vh;
    fx = fx < 0 ? 0 : fx > 1 ? 1 : fx;
    fy = fy < 0 ? 0 : fy > 1 ? 1 : fy;
    double ntx = fx * (t->dw - 1), nty = fy * (t->dh - 1);
    if (!t->has_target || hypot(ntx - t->tx, nty - t->ty) > 8.0) t->best_dist = 1e9;   /* a new aim: progress is measured from scratch (finger jitter inside 8 px is the same aim) */
    t->tx = ntx;
    t->ty = nty;
    t->has_target = 1;
    t->tgt_seq++; t->tgt_src_x = x; t->tgt_src_y = y;
}

static int step_clamp(int v) { return v > HV_TOUCH_STEP_MAX ? HV_TOUCH_STEP_MAX : v < -HV_TOUCH_STEP_MAX ? -HV_TOUCH_STEP_MAX : v; }

/* The guest's feedback is only used while it is alive: a pointer word that never changes although we keep moving the pointer (the display page was never written by the guest, so it
   reads 0,0 = "known, in the corner") would otherwise make the closed loop send a step every NO_FB_WAIT_MS for as long as the finger is down. */
static int fb_ok(const HvTouch *t) { return t->known && !t->stale && !t->open_loop; }
static double est_x(const HvTouch *t) { return fb_ok(t) ? t->px : t->ex; }
static double est_y(const HvTouch *t) { return fb_ok(t) ? t->py : t->ey; }

static int arrived(const HvTouch *t) {
    return t->has_target && fabs(t->tx - est_x(t)) <= 1.5 && fabs(t->ty - est_y(t)) <= 1.5 && (fb_ok(t) || t->homed);
}

/* One token per move event; HV_TOUCH_RATE_HZ refill, HV_TOUCH_RATE_BURST capacity. */
static int take_token(HvTouch *t, int64_t now) {
    if (!t->tok_init) { t->tok_init = 1; t->tokens = HV_TOUCH_RATE_BURST; t->tok_ms = now; }
    if (now > t->tok_ms) { t->tokens += (double)(now - t->tok_ms) * HV_TOUCH_RATE_HZ / 1000.0; t->tok_ms = now; if (t->tokens > HV_TOUCH_RATE_BURST) t->tokens = HV_TOUCH_RATE_BURST; }
    if (t->tokens < 1.0) { t->rate_limited++; return 0; }
    t->tokens -= 1.0;
    return 1;
}

/* Returns 1 when the move was sent, 0 when it was empty or the rate limit refused it (the caller then leaves its error / estimate alone and tries again on a later tick). */
static int send_move(HvTouch *t, int dx, int dy, int64_t now) {
    if (!dx && !dy) return 0;
    if (!take_token(t, now)) return 0;
    if (t->sink.mouse_move) t->sink.mouse_move(dx, dy);
    if (!fb_ok(t)) { t->ex += dx * t->gain; t->ey += dy * t->gain; t->dr_travel += fabs((double)dx) + fabs((double)dy); }
    else { t->acc_dx += dx; t->acc_dy += dy; }
    return 1;
}

/* Homing: drive into the top-left corner with STEP_MAX-sized events and an overshoot (the guest clamps at the edge). All or nothing: when the rate limit cannot take the whole burst
   it sends nothing and tries again on a later tick, so a half-sent home never leaves an unknown position. Returns 1 when it was sent. */
static int home_pointer(HvTouch *t, int64_t now) {
    double g = t->gain < 1.0 ? t->gain : 1.0;
    double rx = ceil((double)t->dw * HV_TOUCH_HOME_OVERSHOOT_PCT / 100.0 / g), ry = ceil((double)t->dh * HV_TOUCH_HOME_OVERSHOOT_PCT / 100.0 / g);
    int n = (int)fmax(ceil(rx / HV_TOUCH_STEP_MAX), ceil(ry / HV_TOUCH_STEP_MAX));
    if (n < 1) n = 1;
    if (n > HV_TOUCH_RATE_BURST) n = HV_TOUCH_RATE_BURST;
    if (!t->tok_init) { t->tok_init = 1; t->tokens = HV_TOUCH_RATE_BURST; t->tok_ms = now; }
    if (now > t->tok_ms) { t->tokens += (double)(now - t->tok_ms) * HV_TOUCH_RATE_HZ / 1000.0; t->tok_ms = now; if (t->tokens > HV_TOUCH_RATE_BURST) t->tokens = HV_TOUCH_RATE_BURST; }
    if (t->tokens < n) { t->rate_limited++; return 0; }
    for (int i = 0; i < n; i++) {
        int dx = (int)fmin(rx, HV_TOUCH_STEP_MAX), dy = (int)fmin(ry, HV_TOUCH_STEP_MAX);
        rx -= dx; ry -= dy;
        t->tokens -= 1.0;
        if ((dx || dy) && t->sink.mouse_move) t->sink.mouse_move(-dx, -dy);
    }
    t->ex = 0; t->ey = 0; t->homed = 1; t->dr_travel = 0;
    return 1;
}

static void click(HvTouch *t, int button) {
    if (t->sink.mouse_button) { t->sink.mouse_button(button, 1); t->sink.mouse_button(button, 0); }
}

static void begin_click(HvTouch *t, int button, int64_t now) {
    if (arrived(t)) { click(t, button); t->pending_btn = 0; }
    else { t->pending_btn = button + 1; t->pending_ms = now; }
}

static void reset_gesture(HvTouch *t) {
    t->moved = t->long_fired = t->multi = t->scrolled = t->ignore_rest = 0;
    t->scroll_acc_x = t->scroll_acc_y = 0; t->multi_travel = 0;
}

static void release_button(HvTouch *t) {
    if (t->button_held) { if (t->sink.mouse_button) t->sink.mouse_button(0, 0); t->button_held = 0; }
}

void hv_touch_release_all(HvTouch *t) {
    release_button(t);
    t->nptr = 0; t->pending_btn = 0; t->drag = 0; t->has_target = 0;
    reset_gesture(t);
}

void hv_touch_clear_target(HvTouch *t) { t->has_target = 0; }

static int find(HvTouch *t, int id) { for (int i = 0; i < t->nptr; i++) if (t->p[i].id == id) return i; return -1; }

static void avg(const HvTouch *t, float *x, float *y) { *x = (t->p[0].x + t->p[1].x) / 2; *y = (t->p[0].y + t->p[1].y) / 2; }

void hv_touch_event(HvTouch *t, int action, int id, float x, float y, int64_t now) {
    t->ev_count++; t->ev_last_action = action; t->ev_last_x = x; t->ev_last_y = y; t->ev_last_ms = now;
    if (action == HV_TOUCH_CANCEL) { hv_touch_release_all(t); return; }
    int i = find(t, id);
    if (action == HV_TOUCH_DOWN) {
        if (i >= 0 || t->nptr >= 2) return;         /* a third finger is ignored */
        t->p[t->nptr].id = id; t->p[t->nptr].x = x; t->p[t->nptr].y = y; t->nptr++;
        if (t->nptr == 1) {
            reset_gesture(t);
            t->down_ms = now; t->down_x = x; t->down_y = y;
            map_to_target(t, x, y);
            int again = t->last_tap_valid && now - t->last_tap_ms <= HV_TOUCH_DOUBLE_MS &&
                        hypotf(x - t->last_tap_x, y - t->last_tap_y) <= HV_TOUCH_DOUBLE_DIST_PX;
            t->last_tap_valid = 0;
            if (again) {                              /* tap, then touch and hold: a drag with the left button down */
                t->drag = 1;
                if (t->sink.mouse_button) { t->sink.mouse_button(0, 1); t->button_held = 1; }
            }
        } else {                                      /* the second finger */
            if (t->drag) { t->nptr = 1; return; }      /* ignored while a drag is held */
            t->multi = 1; t->multi_down_ms = now; t->pending_btn = 0;
            avg(t, &t->scroll_ax, &t->scroll_ay);
        }
        return;
    }
    if (i < 0) return;
    if (action == HV_TOUCH_MOVE) {
        float ox = t->p[i].x, oy = t->p[i].y;
        t->p[i].x = x; t->p[i].y = y;
        if (t->multi && t->nptr == 2) {
            float ax, ay; avg(t, &ax, &ay);
            float dx = ax - t->scroll_ax, dy = ay - t->scroll_ay;
            t->scroll_ax = ax; t->scroll_ay = ay;
            t->multi_travel += fabsf(dx) + fabsf(dy);
            t->scroll_acc_y += dy; t->scroll_acc_x += dx;
            /* natural: fingers down = content down = wheel away from the user (positive) */
            int ny = (int)(t->scroll_acc_y / HV_TOUCH_SCROLL_PX), nx = (int)(t->scroll_acc_x / HV_TOUCH_SCROLL_PX);
            if (ny) { t->scroll_acc_y -= ny * HV_TOUCH_SCROLL_PX; if (t->sink.mouse_wheel) t->sink.mouse_wheel(ny); t->scrolled = 1; }
            if (nx) { t->scroll_acc_x -= nx * HV_TOUCH_SCROLL_PX; if (t->sink.mouse_hwheel) t->sink.mouse_hwheel(-nx); t->scrolled = 1; }
            (void)ox; (void)oy;
            return;
        }
        if (t->nptr == 1 && !t->ignore_rest) {
            if (hypotf(x - t->down_x, y - t->down_y) > HV_TOUCH_SLOP_PX) t->moved = 1;
            map_to_target(t, x, y);
        }
        return;
    }
    if (action == HV_TOUCH_UP) {
        if (t->multi && t->nptr == 2) {
            /* the first of two fingers lifting: a short, still pair is a right click; the rest of the gesture is ignored */
            if (!t->scrolled && t->multi_travel < HV_TOUCH_SLOP_PX && now - t->multi_down_ms <= HV_TOUCH_TAP_MS && t->has_target) begin_click(t, 1, now);
            t->ignore_rest = 1;
        } else if (t->nptr == 1) {
            if (t->drag) { release_button(t); t->drag = 0; }
            else if (!t->multi && !t->ignore_rest && !t->moved && !t->long_fired && now - t->down_ms <= HV_TOUCH_TAP_MS) {
                begin_click(t, 0, now);
                t->last_tap_valid = 1; t->last_tap_ms = now; t->last_tap_x = x; t->last_tap_y = y;
            }
        }
        for (int k = i; k + 1 < t->nptr; k++) t->p[k] = t->p[k + 1];
        t->nptr--;
        if (t->nptr == 0) { t->multi = 0; t->ignore_rest = 0; }
        return;
    }
}

void hv_touch_tick(HvTouch *t, int64_t now) {
    /* long press: still, single finger, long enough */
    if (t->nptr == 1 && !t->moved && !t->multi && !t->drag && !t->long_fired && !t->ignore_rest && now - t->down_ms >= HV_TOUCH_LONG_MS) {
        t->long_fired = 1;
        begin_click(t, 1, now);
    }
    if (t->open_loop && now - t->open_since_ms >= t->open_len_ms) {   /* the episode is over: the closed loop gets a few more steps, the next episode will be twice as long */
        t->open_loop = 0; t->loop_steps = HV_TOUCH_LOOP_BUDGET - HV_TOUCH_RETRY_STEPS;   /* best_dist is kept: only real progress earns a fresh budget */
        t->stale = 0; t->nofb_sends = 0; t->sent_since_fb = 0;
        t->open_len_ms = t->open_len_ms * 2 > HV_TOUCH_OPEN_MAX_MS ? HV_TOUCH_OPEN_MAX_MS : t->open_len_ms * 2;
    }
    if (t->has_target) {
        if (!fb_ok(t) && !t->homed) {                 /* no feedback: home the pointer to the top-left corner once (in an open-loop episode: at most HV_TOUCH_OPEN_MAX_HOMES times) */
            if (t->open_loop && t->open_homes >= HV_TOUCH_OPEN_MAX_HOMES) { t->homed = 1; t->dr_travel = 0; }   /* no more homing: keep the estimate we have */
            else if (home_pointer(t, now)) { if (t->open_loop) t->open_homes++; }
        }
        if (fb_ok(t)) {
            /* one damped step; wait until the guest has shown the effect of the last one (or a short time) */
            double ex = t->tx - t->px, ey = t->ty - t->py;
            int moving = fabs(ex) > 1.5 || fabs(ey) > 1.5;
            if (!moving) { t->loop_steps = 0; t->open_len_ms = HV_TOUCH_OPEN_MS; t->best_dist = 1e9; }   /* a confirmed arrival clears the budget and the back-off */
            else { double dist = hypot(ex, ey); if (dist < t->best_dist - 2.0) { t->best_dist = dist; t->loop_steps = 0; } }   /* real progress toward this aim */
            int ready = !t->sent_since_fb || t->fb_changed || now - t->last_send_ms >= NO_FB_WAIT_MS;
            if (moving && ready && t->sent_since_fb && !t->fb_changed && ++t->nofb_sends >= HV_TOUCH_STALE_STEPS) {
                /* HV_TOUCH_STALE_STEPS steps in a row changed nothing in the feedback: it is frozen. Ignore it and dead-reckon (home, then count our own moves). */
                t->stale = 1; t->stale_count++; t->homed = 0; t->sent_since_fb = 0; t->nofb_sends = 0;
                moving = 0;
            }
            if (moving && ready && t->loop_steps >= HV_TOUCH_LOOP_BUDGET) {
                /* the pointer is not getting there (jitter, clamp, or an ignored mouse): stop chasing the feedback, go open loop for a bounded time */
                t->open_loop = 1; t->open_since_ms = now; t->open_homes = 0; t->open_count++; t->homed = 0; t->sent_since_fb = 0; t->nofb_sends = 0;
                moving = 0;
            }
            if (moving && ready) {
                int dx = (int)lround(ex * 0.6), dy = (int)lround(ey * 0.6);
                if (!dx && fabs(ex) > 1.5) dx = ex > 0 ? 1 : -1;
                if (!dy && fabs(ey) > 1.5) dy = ey > 0 ? 1 : -1;
                dx = step_clamp(dx); dy = step_clamp(dy);
                if (send_move(t, dx, dy, now)) { t->fb_changed = 0; t->sent_since_fb = 1; t->last_send_ms = now; t->loop_steps++; }
            }
        } else if (t->homed) {                         /* dead reckoning: all of it at once, in steps */
            double rx = t->tx - t->ex, ry = t->ty - t->ey;
            if (t->dr_travel > 0 && t->dr_travel + (fabs(rx) + fabs(ry)) / t->gain > HV_TOUCH_REHOME_TRAVEL && (fabs(rx) >= 1.0 || fabs(ry) >= 1.0)) {
                t->rehomes++; t->homed = 0;            /* too much travel since the last known place: the next tick homes again (unless an open-loop episode has used its home) */
            } else for (int n = 0; n < 40; n++) {
                double ex = t->tx - t->ex, ey = t->ty - t->ey;
                double half = t->gain * 0.5 > 1.0 ? t->gain * 0.5 : 1.0;   /* one move of dx units lands gain*dx away: no point in chasing less than half of that (it would flip-flop) */
                if (fabs(ex) < half && fabs(ey) < half) break;
                int dx = (int)lround(ex / t->gain), dy = (int)lround(ey / t->gain);
                dx = step_clamp(dx); dy = step_clamp(dy);
                if (!send_move(t, dx, dy, now)) break;          /* rate limit: the rest stays as error and goes out on a later tick */
            }
        }
    }
    /* a click that waited for the pointer */
    if (t->pending_btn) {
        if (arrived(t) || now - t->pending_ms >= HV_TOUCH_CLICK_WAIT_MS) { click(t, t->pending_btn - 1); t->pending_btn = 0; }
    }
}

void hv_touch_diag(const HvTouch *t, HvTouchDiag *d) {
    memset(d, 0, sizeof *d);
    d->events = t->ev_count; d->last_action = t->ev_last_action;
    d->last_x = t->ev_last_x; d->last_y = t->ev_last_y; d->last_ms = t->ev_last_ms;
    d->fingers = t->nptr;
    d->has_target = t->has_target; d->target_x = t->tx; d->target_y = t->ty;
    d->pointer_known = fb_ok(t) || t->homed;
    d->pointer_confirmed = fb_ok(t); d->feedback_stale = t->stale; d->stale_count = t->stale_count;
    d->pointer_x = est_x(t); d->pointer_y = est_y(t);
    d->drag = t->drag; d->button_held = t->button_held;
    d->open_loop = t->open_loop; d->open_count = t->open_count; d->rate_limited = t->rate_limited; d->loop_steps = t->loop_steps;
    d->tgt_seq = t->tgt_seq; d->tgt_src_x = t->tgt_src_x; d->tgt_src_y = t->tgt_src_y;
    d->gain = t->gain; d->gain_samples = t->gain_n; d->rehomes = t->rehomes;
}

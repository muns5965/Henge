#ifndef HENGEVM_BLACK_WATCH_H
#define HENGEVM_BLACK_WATCH_H
/* Black-screen auto record (pure policy: no I/O, no clock, no pixels; the caller passes what it measured). Tells apart, from the picture the app already receives (the shared CPU frame buffer, the same
   one FRAME-STAMP hashes):
     BLACK  = the picture is (almost) all black for >= HV_BW_BLACK_MS  -> a real black SURFACE (the guest's surface content is black; the cursor or a few pixels may be on it)
     STALL  = the picture is NOT black but its hash did not change for >= HV_BW_STALL_MS -> frame UPDATES stopped (the surface is still showing the last picture)
   A short black (an install-screen transition: seconds) ends with an "end" event carrying its length, so a transient and a lasting black are told apart in the log. Everything is bounded: at most
   HV_BW_MAX_EVENTS event lines per run (then only the counters and the final summary, which the caller prints at the end so it survives a spent log budget the same way the VERDICT line does).
   This records evidence. It does not decide why the screen is black (no VBL / mapping / GPU claim is made here) and it changes nothing in the guest. */
#include <stdint.h>

#define HV_BW_BLACK_MS 4000u          /* black for this long = BLACK begins (a transition is shorter than this on the runs seen so far; a measurement, not a law) */
#define HV_BW_STALL_MS 15000u         /* unchanged non-black picture for this long = STALL begins */
#define HV_BW_BLACK_PPM 500u          /* sampled non-black pixels per million at or below this = "black" (the cursor, a few pixels, 76 px of 2 M in the S26 transition) */
#define HV_BW_MAX_EVENTS 24u

enum { HV_BW_OK = 0, HV_BW_BLACK = 1, HV_BW_STALL = 2 };
enum { HV_BW_EV_NONE = 0, HV_BW_EV_BLACK_BEGIN, HV_BW_EV_BLACK_END, HV_BW_EV_STALL_BEGIN, HV_BW_EV_STALL_END };

typedef struct {
    int state;                         /* HV_BW_* now */
    int have, in_black;
    uint64_t black_start, same_since;  /* t_ms the current black run / unchanged-picture run began */
    uint64_t last_hash;
    uint64_t looks, black_looks, events, black_runs, stall_runs;
    uint64_t longest_black_ms, longest_stall_ms, total_black_ms;
    uint64_t ev_start, ev_len;         /* of the run the LAST event refers to: its own start and (END events) its length */
} HvBlackWatch;

static inline void hv_bw_init(HvBlackWatch *b) { for (unsigned i = 0; i < sizeof *b; i++) ((uint8_t *)b)[i] = 0; }

/* One look: t_ms (monotonic), hash of the whole picture, nonblack_ppm of the sampled pixels. Returns an HV_BW_EV_* when something began or ended (the caller prints it only while hv_bw_may_log). */
static inline int hv_bw_look(HvBlackWatch *b, uint64_t t_ms, uint64_t hash, uint32_t nonblack_ppm) {
    int black = nonblack_ppm <= HV_BW_BLACK_PPM, changed, ev = HV_BW_EV_NONE;
    b->looks++; if (black) b->black_looks++;
    if (!b->have) { b->have = 1; b->last_hash = hash; b->same_since = t_ms; b->in_black = black; b->black_start = t_ms; return HV_BW_EV_NONE; }
    changed = hash != b->last_hash; uint64_t prev_same = b->same_since;
    if (changed) { b->last_hash = hash; b->same_since = t_ms; }
    if (black && !b->in_black) { b->in_black = 1; b->black_start = t_ms; }
    if (b->state == HV_BW_BLACK && !black) {
        b->ev_start = b->black_start; b->ev_len = t_ms - b->black_start; b->state = HV_BW_OK; ev = HV_BW_EV_BLACK_END;
        if (b->ev_len > b->longest_black_ms) b->longest_black_ms = b->ev_len;
        b->total_black_ms += b->ev_len;
    } else if (b->state == HV_BW_STALL && (changed || black)) {
        b->ev_start = prev_same; b->ev_len = t_ms - prev_same; b->state = HV_BW_OK; ev = HV_BW_EV_STALL_END;
        if (b->ev_len > b->longest_stall_ms) b->longest_stall_ms = b->ev_len;
    } else if (b->state == HV_BW_OK) {
        if (b->in_black && black && t_ms - b->black_start >= HV_BW_BLACK_MS) { b->state = HV_BW_BLACK; b->black_runs++; b->ev_start = b->black_start; b->ev_len = 0; ev = HV_BW_EV_BLACK_BEGIN; }
        else if (!black && !changed && t_ms - b->same_since >= HV_BW_STALL_MS) { b->state = HV_BW_STALL; b->stall_runs++; b->ev_start = b->same_since; b->ev_len = 0; ev = HV_BW_EV_STALL_BEGIN; }
    }
    if (!black) b->in_black = 0;
    if (ev != HV_BW_EV_NONE) b->events++;
    return ev;
}

/* An event line may be written (bounded); the counters keep counting past the cap. */
static inline int hv_bw_may_log(const HvBlackWatch *b) { return b->events <= HV_BW_MAX_EVENTS; }

/* Closes a run still open at the end of the run (the VM stopped while black / stalled): the length so far goes into the longest/total counters. */
static inline void hv_bw_finish(HvBlackWatch *b, uint64_t t_ms) {
    if (b->state == HV_BW_BLACK) { uint64_t l = t_ms - b->black_start; if (l > b->longest_black_ms) b->longest_black_ms = l; b->total_black_ms += l; }
    else if (b->state == HV_BW_STALL) { uint64_t l = t_ms - b->same_since; if (l > b->longest_stall_ms) b->longest_stall_ms = l; }
}
#endif

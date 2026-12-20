/* host/input_inject.c with a recorder where the machine would be and a simulated guest pointer (1:1, clamped). Nothing here starts a VM. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include "../host/input_inject.h"
#include "../devices/xhci.h"

static int bad;
#define EXPECT(c, ...) do { int ok_ = !!(c); printf("%s ", ok_ ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!ok_) bad++; } while (0)

static int gw = 1920, gh = 1080, gx, gy; static int64_t T;
static char ev[32768]; static int nev;
static char lg[262144];
static void rec(const char *s) { nev += snprintf(ev + nev, sizeof ev - (size_t)nev, "%s;", s); }
static void k(uint16_t c, int d) { char b[32]; snprintf(b, sizeof b, "K%u%c@%lld", c, d ? 'v' : '^', (long long)T); rec(b); }
static int nmv;
static int abs_present = 1;
static int ab_fail_after = -1;   /* >=0: the tablet refuses once this many reports were taken */
static int ab_lag;   /* >0: the simulated guest ignores that many position reports (it has not moved yet) */
static int ab(int x, int y, int dw, int dh) { char b[64]; snprintf(b, sizeof b, "A(%d,%d,%dx%d)@%lld", x, y, dw, dh, (long long)T); if (!abs_present) return 0; if (ab_fail_after == 0) return 0; if (ab_fail_after > 0) ab_fail_after--; rec(b); if (ab_lag > 0) { ab_lag--; return 1; } gx = x; gy = y; return 1; }
static void mv(int dx, int dy) { nmv++; gx += dx; gy += dy; if (gx < 0) gx = 0; if (gy < 0) gy = 0; if (gx > gw - 1) gx = gw - 1; if (gy > gh - 1) gy = gh - 1; }
static void bt(int b, int d) { char s[48]; snprintf(s, sizeof s, "B%d%c(%d,%d)@%lld", b, d ? 'v' : '^', gx, gy, (long long)T); rec(s); }
static void lgf(void *c, const char *l) { (void)c; if (strlen(lg) + strlen(l) + 2 >= sizeof lg) return; strcat(lg, l); strcat(lg, "\n"); }
static void run(HvInject *j, int feedback, int ms) { for (int i = 0; i < ms / 5; i++) { hv_inject_tick(j, feedback, gx, gy, T); T += 5; } }
static void fresh(HvInject *j) { HvInputSink s = {k, mv, bt, NULL, NULL, NULL}; hv_inject_init(j, &s, lgf, NULL); nev = 0; ev[0] = 0; lg[0] = 0; gx = gy = 10; T = 1000; }
static int fpend(void *c) { return *(int *)c; }
static int count(const char *needle) { int n = 0; for (const char *p = ev; (p = strstr(p, needle)); p++) n++; return n; }

/* ---- helpers for the saturation tests: parse the recorder string ev (events "K<code>v@t;" / "K<code>^@t;" / "B<btn>v(x,y)@t;" / "A(x,y,WxH)@t;") ---- */
/* keys: an up only for a key that is down, a down only for a key that is not down, nothing down at the end (a split pair or a stuck key makes this 0) */
static int keys_balanced(const char *e) { int dn[256] = {0}; for (const char *p = e; *p; p++) { if (*p == 'K' && (p == e || p[-1] == ';')) { int c = atoi(p + 1); const char *q = p + 1; while (*q >= '0' && *q <= '9') q++; if (c < 0 || c > 255) return 0; if (*q == 'v') { if (dn[c]) return 0; dn[c] = 1; } else if (*q == '^') { if (!dn[c]) return 0; dn[c] = 0; } } } for (int i = 0; i < 256; i++) if (dn[i]) return 0; return 1; }
/* each chord "mod+key": the modifier goes down before the key and comes up after it, in every repetition */
static int chord_ok(const char *e, int mod, int key) { int state = 0; for (const char *p = e; *p; p++) { if (!(*p == 'K' && (p == e || p[-1] == ';'))) continue; int c = atoi(p + 1); const char *q = p + 1; while (*q >= '0' && *q <= '9') q++; int d = *q == 'v';
    if (state == 0 && d && c == mod) state = 1; else if (state == 1 && d && c == key) state = 2; else if (state == 2 && !d && c == key) state = 3; else if (state == 3 && !d && c == mod) state = 0; else return 0; } return state == 0; }
static int btn_alt_ok(const char *e) { int down = 0; for (const char *p = e; *p; p++) if (*p == 'B' && (p == e || p[-1] == ';')) { if (p[2] == 'v') { if (down) return 0; down = 1; } else if (p[2] == '^') { if (!down) return 0; down = 0; } } return !down; }
/* every button down is preceded (since the previous button event) by a position report, and downs and ups alternate */
static int pos_btn_order_ok(const char *e) { int seen_a = 0, down = 0; for (const char *p = e; *p; p++) { if (p == e || p[-1] == ';') { if (*p == 'A') seen_a = 1; else if (*p == 'B' && p[2] == 'v') { if (!seen_a || down) return 0; down = 1; seen_a = 0; } else if (*p == 'B' && p[2] == '^') { if (!down) return 0; down = 0; } } } return !down; }


/* ---- EXPERIMENT tap / hold: a simulated key queue (kq = newest queued report number, kd = newest delivered) with a configurable delivery lag ---- */
static uint64_t kq, kd; static int64_t qt[4096]; static int klag; static int ncancel, kt_refuse;
static void kt(uint16_t c, int d) { k(c, d); if (!kt_refuse) { kq++; qt[kq] = T; } }
static uint64_t hq(void *c) { (void)c; return kq; }
static uint64_t hd(void *c) { (void)c; return kd; }
static void hc(void *c) { (void)c; ncancel++; char b[32]; snprintf(b, sizeof b, "C@%lld", (long long)T); rec(b); }
static void kdeliver(void) { while (klag >= 0 && kd < kq && T - qt[kd + 1] >= klag) kd++; }
static void trun(HvInject *j, int ms) { for (int i = 0; i < ms / 5; i++) { kdeliver(); hv_inject_tick(j, 1, gx, gy, T); T += 5; } }
static void tapfresh(HvInject *j, int lag, int hooks) { HvInputSink s = {kt, mv, bt, NULL, NULL, NULL}; hv_inject_init(j, &s, lgf, NULL); nev = 0; ev[0] = 0; lg[0] = 0; gx = gy = 10; T = 1000; kq = kd = 0; klag = lag; ncancel = 0; kt_refuse = 0;
    hv_inject_set_tap(j, 1); if (hooks) hv_inject_set_key_delivery(j, hq, hd, hc, NULL); }
static long long evt(const char *tag) { const char *p = strstr(ev, tag); long long t = -1; if (p && strchr(p, '@')) sscanf(strchr(p, '@'), "@%lld", &t); return t; }

/* ---- USB reset generation + runner exit: simulated xHCI generation counter and a delivered counter that follows a script ---- */
static uint64_t rg; static int hdcalls, hd_deliver_at, hd_bump_at;   /* hd2: delivered = queued after hd_deliver_at calls (0 = never); hd_bump_at: the "controller" resets at that call (0 = never) */
static uint64_t rgh(void *c) { (void)c; return rg; }
static uint64_t hd2(void *c) { (void)c; hdcalls++; if (hd_bump_at && hdcalls == hd_bump_at) rg++; if (hd_deliver_at && hdcalls >= hd_deliver_at) kd = kq; return kd; }
static int64_t wall_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000; }
static void rgfresh(HvInject *j, int lag, int hooks) { tapfresh(j, lag, hooks); rg = 5; hdcalls = hd_deliver_at = hd_bump_at = 0; hv_inject_set_reset_gen(j, rgh, NULL); }   /* baseline: generation 5 */

int main(void) {
    HvInject j; char m[100];
    fresh(&j);
    EXPECT(hv_inject_command(&j, "key enter", T, m, sizeof m) == 0, "key enter accepted");
    run(&j, 1, 200);
    EXPECT(!strncmp(ev, "K28v@", 5) && strstr(ev, ";K28^@") && count("K") == 2, "enter = code 28 down then up: %s", ev);
    fresh(&j); hv_inject_command(&j, "key shift+tab", T, m, sizeof m); run(&j, 1, 300);
    EXPECT(strstr(ev, "K42v") && strstr(ev, "K15v") && strstr(ev, "K15^") && strstr(ev, "K42^") && strstr(ev, "K42v") < strstr(ev, "K15v") && strstr(ev, "K15^") < strstr(ev, "K42^"), "shift+tab: shift down, tab down, tab up, shift up: %s", ev);
    const char *names[] = {"enter", "tab", "space", "esc", "up", "down", "left", "right"}; unsigned want[] = {28, 15, 57, 1, 103, 108, 105, 106};
    for (int i = 0; i < 8; i++) { char c[32]; fresh(&j); snprintf(c, sizeof c, "key %s", names[i]); hv_inject_command(&j, c, T, m, sizeof m); run(&j, 1, 120); char w[24]; snprintf(w, sizeof w, "K%uv", want[i]); EXPECT(strstr(ev, w) != NULL && count("K") == 2, "%s -> code %u down+up", names[i], want[i]); }
    /* letters, digits, punctuation, function keys: one press each, with the right Linux code; chords with modifiers */
    { struct { const char *n; unsigned c; } kk[] = {{"a", 30}, {"z", 44}, {"q", 16}, {"m", 50}, {"1", 2}, {"0", 11}, {"minus", 12}, {"slash", 53}, {"f1", 59}, {"f12", 88}, {"comma", 51}, {"dot", 52}};
      int allok = 1; for (unsigned i = 0; i < sizeof kk / sizeof *kk; i++) { char c[32]; fresh(&j); snprintf(c, sizeof c, "key %s", kk[i].n); int r = hv_inject_command(&j, c, T, m, sizeof m); run(&j, 1, 120); char dn[24], up[24]; snprintf(dn, sizeof dn, "K%uv", kk[i].c); snprintf(up, sizeof up, "K%u^", kk[i].c); if (r != 0 || count(dn) != 1 || count(up) != 1) { allok = 0; printf("  key %s: r=%d ev=%s\n", kk[i].n, r, ev); } }
      EXPECT(allok, "letters, digits, punctuation and F-keys: each key press gives its Linux code down then up"); }
    fresh(&j); hv_inject_command(&j, "key ctrl+shift+a", T, m, sizeof m); run(&j, 1, 400);
    EXPECT(strstr(ev, "K29v") && strstr(ev, "K42v") && strstr(ev, "K30v") && strstr(ev, "K30^") && strstr(ev, "K30^") < strstr(ev, "K42^") && strstr(ev, "K42^") < strstr(ev, "K29^"), "ctrl+shift+a: modifiers down first, key, then released in reverse: %s", ev);
    { const char *all = "abcdefghijklmnopqrstuvwxyz0123456789"; int ok2 = 1; for (const char *q = all; *q; q++) { char c[16]; snprintf(c, sizeof c, "key %c", *q); fresh(&j); if (hv_inject_command(&j, c, T, m, sizeof m) != 0) ok2 = 0; run(&j, 1, 120); if (count("K") != 2) ok2 = 0; }
      EXPECT(ok2, "every letter a-z and digit 0-9 is accepted and gives exactly one down and one up"); }
    fresh(&j);
    EXPECT(hv_inject_command(&j, "key bogus", T, m, sizeof m) == -1 && hv_inject_command(&j, "click 1920 5", T, m, sizeof m) == -1 && hv_inject_command(&j, "click 5", T, m, sizeof m) == -1 && hv_inject_command(&j, "nope", T, m, sizeof m) == -1, "bad names / out of picture / half coordinates / unknown command are refused (%s)", m);
    /* click at the Macintosh HD icon with a pointer that reports its place */
    fresh(&j); hv_inject_command(&j, "click 960 397", T, m, sizeof m); run(&j, 1, 3000);
    EXPECT(count("B0v") == 1 && count("B0^") == 1, "click: exactly one left down and one up: %s", ev);
    { int x = -1, y = -1; const char *p = strstr(ev, "B0v("); if (p) sscanf(p, "B0v(%d,%d)", &x, &y); EXPECT(abs(x - 960) <= 2 && abs(y - 397) <= 2, "the button went down with the pointer at %d,%d (wanted 960,397)", x, y); }
    EXPECT(strstr(lg, "arrived") && strstr(lg, "button left DOWN") && strstr(lg, "button left UP") && !strstr(lg, "consumed"), "log has the steps and claims no consumption");
    /* Restart preset, double click, with no pointer feedback (dead reckoning) */
    fresh(&j); hv_inject_command(&j, "dclick 1190 550", T, m, sizeof m); run(&j, 0, 3000);
    { int x = -1, y = -1; const char *p = strstr(ev, "B0v("); if (p) sscanf(p, "B0v(%d,%d)", &x, &y); EXPECT(count("B0v") == 2 && count("B0^") == 2 && abs(x - 1190) <= 2 && abs(y - 550) <= 2, "dclick without feedback: two down/up pairs at %d,%d: %s", x, y, ev); }
    EXPECT(strstr(lg, "NOT available, dead reckoning") != NULL, "the log says the pointer feedback was missing");
    EXPECT(strstr(lg, "ESTIMATE ONLY") != NULL && strstr(lg, "NOT proven") != NULL, "without guest feedback the arrival line says ESTIMATE ONLY (guest arrival not proven)");
    /* a pointer that never moves: the click goes ahead after the timeout and the log says it did not arrive */
    fresh(&j); hv_inject_command(&j, "click 960 397", T, m, sizeof m);
    for (int i = 0; i < 3000 / 5; i++) { hv_inject_tick(&j, 1, 10, 10, T); T += 5; }
    EXPECT(count("B0v") == 1 && strstr(lg, "FROZEN") != NULL && strstr(lg, "ESTIMATE ONLY") != NULL, "a stuck pointer feedback: judged FROZEN, dead reckoning takes over, click logged as estimate only (not proven)");
    /* the S26 run: the display page was never written, so the feedback reads 0,0 forever. The old closed loop sent one step per 50 ms for as long as the job ran (about 11k events from a few commands). */
    fresh(&j); hv_inject_command(&j, "move 1500 800", T, m, sizeof m);
    nmv = 0; for (int i = 0; i < 20000 / 5; i++) { hv_inject_tick(&j, 1, 0, 0, T); T += 5; }
    EXPECT(nmv > 0 && nmv <= 40 && strstr(lg, "FROZEN") != NULL && j.touch.stale == 1, "feedback frozen at 0,0 for 20 s: %d move calls (bounded; the old loop made ~400), feedback judged frozen", nmv);
    EXPECT(strstr(lg, "ESTIMATED at 1500,800") != NULL && strstr(lg, "ESTIMATE ONLY") != NULL && !strstr(lg, "arrived at"), "the job still finishes, by dead reckoning, says ESTIMATE ONLY and never says arrived");
    /* a feedback that does change is never judged frozen */
    fresh(&j); hv_inject_command(&j, "move 960 540", T, m, sizeof m); run(&j, 1, 3000);
    EXPECT(j.touch.stale == 0 && j.touch.stale_count == 0 && strstr(lg, "FROZEN") == NULL && strstr(lg, "confirmed by the guest") != NULL, "a live feedback (moves with our steps): closed loop kept, never judged frozen");
    /* strict mode: no click without guest-confirmed arrival (estimate-only and a stuck pointer both end without a click); default behaviour untouched */
    fresh(&j); EXPECT(hv_inject_command(&j, "strict on", T, m, sizeof m) == 0 && hv_inject_command(&j, "strict maybe", T, m, sizeof m) == -1, "strict on|off parsed, junk refused");
    hv_inject_command(&j, "click 960 397", T, m, sizeof m); run(&j, 0, 3000);
    EXPECT(count("B0v") == 0 && strstr(lg, "STRICT:") != NULL && strstr(lg, "NOT clicking") != NULL && !hv_inject_busy(&j) && j.strict_skipped == 1, "strict + no guest feedback (estimate only): no click, logged, job finished");
    fresh(&j); hv_inject_command(&j, "strict on", T, m, sizeof m); hv_inject_command(&j, "click 960 397", T, m, sizeof m);
    for (int i = 0; i < 3000 / 5; i++) { hv_inject_tick(&j, 1, 10, 10, T); T += 5; }
    EXPECT(count("B0v") == 0 && strstr(lg, "NOT clicking") != NULL, "strict + a stuck pointer with feedback: no click");
    fresh(&j); hv_inject_command(&j, "strict on", T, m, sizeof m); hv_inject_command(&j, "click 960 397", T, m, sizeof m); run(&j, 1, 3000);
    EXPECT(count("B0v") == 1 && count("B0^") == 1 && strstr(lg, "confirmed by the guest") != NULL, "strict + guest feedback reaching the target: exactly one click");
    fresh(&j); hv_inject_command(&j, "strict off", T, m, sizeof m); hv_inject_command(&j, "click 960 397", T, m, sizeof m); run(&j, 0, 3000);
    EXPECT(count("B0v") == 1, "strict off: the old behaviour (click on estimate)");
    /* click here: no move */
    fresh(&j); gx = 300; gy = 200; hv_inject_command(&j, "click", T, m, sizeof m); run(&j, 1, 300);
    EXPECT(count("B0v(300,200)") == 1 && gx == 300 && gy == 200, "click at the current pointer moves nothing");
    /* two jobs in order, then abort releases a held button */
    fresh(&j); hv_inject_command(&j, "key tab", T, m, sizeof m); hv_inject_command(&j, "key enter", T, m, sizeof m); run(&j, 1, 400);
    EXPECT(strstr(ev, "K15v") < strstr(ev, "K28v") && strstr(ev, "K15^") < strstr(ev, "K28v"), "jobs run one after the other");
    fresh(&j); hv_inject_command(&j, "click", T, m, sizeof m); run(&j, 1, 20); EXPECT(count("B0v") == 1, "button held"); hv_inject_command(&j, "abort", T, m, sizeof m); EXPECT(count("B0^") == 1 && !hv_inject_busy(&j), "abort released the button and emptied the queue");
    /* display size change */
    fresh(&j); gw = 1280; gh = 720; EXPECT(hv_inject_command(&j, "display 1280 720", T, m, sizeof m) == 0 && hv_inject_command(&j, "click 1279 719", T, m, sizeof m) == 0, "display 1280x720 then a click at its corner"); run(&j, 1, 3000);
    EXPECT(count("B0v(1278,719)") + count("B0v(1279,719)") == 1, "corner click lands within 1 px of the corner (%s)", ev);
    /* no input device: key / click / dclick are REJECTED (-2), nothing is queued, nothing reaches the sink; with the device present the same commands are accepted as before */
    fresh(&j); hv_inject_set_paths(&j, 0, "no virtual xhci HID keyboard device", 0, "no virtual mouse device");
    { int r1 = hv_inject_command(&j, "key enter", T, m, sizeof m); int bad_msg = !strstr(m, "no virtual xhci HID keyboard device") || !strstr(m, "input cannot reach the guest");
      int r2 = hv_inject_command(&j, "click 100 100", T, m, sizeof m); int r3 = hv_inject_command(&j, "dclick", T, m, sizeof m);
      run(&j, 1, 500);
      EXPECT(r1 == -2 && r2 == -2 && r3 == -2 && !bad_msg, "no device: key/click/dclick answer REJECTED (-2) with the reason (%s)", m);
      EXPECT(nev == 0 && ev[0] == 0 && !hv_inject_busy(&j) && j.keys_down == 0 && j.btn_down == 0 && j.jobs_done == 0 && j.rejected_no_path == 3 && lg[0] == 0, "no device: no event reached the sink, nothing queued, delivered-type counters unchanged (rejected_no_path=3): %s", ev);
      EXPECT(hv_inject_command(&j, "display 1280 720", T, m, sizeof m) == 0 && hv_inject_command(&j, "abort", T, m, sizeof m) == 0, "display/abort are not input and still work"); }
    fresh(&j); hv_inject_set_paths(&j, 1, "x", 0, "no virtual mouse device");
    EXPECT(hv_inject_command(&j, "key enter", T, m, sizeof m) == 0 && hv_inject_command(&j, "click", T, m, sizeof m) == -2, "keyboard present / mouse missing: key accepted, click REJECTED");
    run(&j, 1, 200); EXPECT(count("K28v") == 1 && count("B0") == 0, "only the key reached the sink");
    fresh(&j); hv_inject_set_paths(&j, 1, NULL, 1, NULL);
    EXPECT(hv_inject_command(&j, "key enter", T, m, sizeof m) == 0 && hv_inject_command(&j, "click 960 397", T, m, sizeof m) == 0 && j.rejected_no_path == 0, "devices present: accepted as before");
    run(&j, 1, 3000); EXPECT(count("K28v") == 1 && count("B0v") == 1, "devices present: both reached the sink");
    /* move X Y: pointer only, never a button; arrives (closed loop) and finishes */
    fresh(&j); EXPECT(hv_inject_command(&j, "move 700 300", T, m, sizeof m) == 0, "move accepted"); run(&j, 1, 3000);
    EXPECT(abs(gx - 700) <= 2 && abs(gy - 300) <= 2 && count("B") == 0 && count("K") == 0 && !hv_inject_busy(&j) && strstr(lg, "no button") && strstr(lg, "arrived"), "move: pointer at %d,%d, no button, no key, job finished", gx, gy);
    fresh(&j); hv_inject_command(&j, "move 700 300", T, m, sizeof m); run(&j, 0, 3000);
    EXPECT(abs(gx - 700) <= 2 && abs(gy - 300) <= 2 && count("B") == 0 && strstr(lg, "ESTIMATE ONLY"), "move without guest feedback: dead reckoning gets there (%d,%d) and says estimate only", gx, gy);
    fresh(&j); EXPECT(hv_inject_command(&j, "move 5", T, m, sizeof m) == -1 && hv_inject_command(&j, "move 1920 5", T, m, sizeof m) == -1 && hv_inject_command(&j, "move -1 5", T, m, sizeof m) == -1, "move: half / out-of-picture coordinates refused");
    fresh(&j); hv_inject_set_paths(&j, 1, NULL, 0, "no virtual mouse device"); EXPECT(hv_inject_command(&j, "move 10 10", T, m, sizeof m) == -2, "move with no mouse device is REJECTED like a click");
    fresh(&j); for (int i = 0; i < 40; i++) { char c[40]; snprintf(c, sizeof c, "move %d %d", 100 + i * 10, 200); if (hv_inject_command(&j, c, T, m, sizeof m) != 0) break; run(&j, 1, 10); }
    run(&j, 1, 3000); EXPECT(j.refused == 0 && abs(gx - 490) <= 2 && abs(gy - 200) <= 2 && !hv_inject_busy(&j), "40 quick moves: none refused (a newer move replaces an older one), the pointer ends at the last (%d,%d)", gx, gy);
    fresh(&j); hv_inject_command(&j, "key tab", T, m, sizeof m); for (int i = 0; i < 6; i++) { char c[40]; snprintf(c, sizeof c, "move %d 100", 100 + i); hv_inject_command(&j, c, T, m, sizeof m); } hv_inject_command(&j, "key enter", T, m, sizeof m); run(&j, 1, 3000);
    EXPECT(strstr(ev, "K15v") && strstr(ev, "K28v") && count("B") == 0 && abs(gx - 105) <= 2, "moves between keys: both keys still sent in order, moves collapsed (%d,%d)", gx, gy);
    /* the new key names */
    { const char *nm[] = {"backspace", "delete", "home", "end", "pageup", "pagedown"}; unsigned wc[] = {14, 111, 102, 107, 104, 109};
      for (int i = 0; i < 6; i++) { char c[32], w[24]; fresh(&j); snprintf(c, sizeof c, "key %s", nm[i]); hv_inject_command(&j, c, T, m, sizeof m); run(&j, 1, 120); snprintf(w, sizeof w, "K%uv", wc[i]); EXPECT(strstr(ev, w) && count("K") == 2, "%s -> code %u down+up", nm[i], wc[i]); } }
    /* drag: down X Y holds the button at the target, moves while held, up releases; abort and the stuck-button guard release too */
    fresh(&j); hv_inject_command(&j, "down 300 200", T, m, sizeof m); hv_inject_command(&j, "move 600 400", T, m, sizeof m); hv_inject_command(&j, "up", T, m, sizeof m); run(&j, 1, 4000);
    { int dx = -1, dy = -1, ux = -1, uy = -1; const char *pd = strstr(ev, "B0v("), *pu = strstr(ev, "B0^("); if (pd) sscanf(pd, "B0v(%d,%d)", &dx, &dy); if (pu) sscanf(pu, "B0^(%d,%d)", &ux, &uy);
      EXPECT(count("B0v") == 1 && count("B0^") == 1 && pd < pu && abs(dx - 300) <= 3 && abs(dy - 200) <= 3 && abs(ux - 600) <= 3 && abs(uy - 400) <= 3 && !hv_inject_busy(&j), "drag: one down at 300,200, a move while held, one up at 600,400: %s", ev); }
    fresh(&j); hv_inject_command(&j, "down 300 200", T, m, sizeof m); run(&j, 1, 1500); hv_inject_command(&j, "abort", T, m, sizeof m);
    EXPECT(count("B0v") == 1 && count("B0^") == 1 && !j.held_btn, "abort releases a held button");
    fresh(&j); hv_inject_command(&j, "down 300 200", T, m, sizeof m); run(&j, 1, 1500 + HV_INJECT_HELD_MAX_MS + 200);
    EXPECT(count("B0v") == 1 && count("B0^") == 1 && strstr(lg, "stuck-button guard") != NULL, "no command for a long time while held: the guard releases the button");
    fresh(&j); hv_inject_command(&j, "down 300 200", T, m, sizeof m); run(&j, 1, 1500);
    for (int i = 0; i < 6; i++) { char c[40]; snprintf(c, sizeof c, "move %d 250", 310 + 20 * i); hv_inject_command(&j, c, T, m, sizeof m); run(&j, 1, 3000 > 0 ? 400 : 0); }
    hv_inject_command(&j, "up", T, m, sizeof m); run(&j, 1, 800);
    EXPECT(count("B0v") == 1 && count("B0^") == 1 && strstr(lg, "stuck-button guard") == NULL, "commands while held keep the guard quiet (drag over several moves)");
    fresh(&j); hv_inject_command(&j, "up", T, m, sizeof m); run(&j, 1, 100);
    EXPECT(count("B0") == 0 && strstr(lg, "no button was held") != NULL, "up without a held button: nothing is sent");
    { HvInputSink s0 = {k, mv, bt, NULL, NULL, NULL}; fresh(&j); hv_inject_set_paths(&j, 1, NULL, 0, "no mouse"); (void)s0; EXPECT(hv_inject_command(&j, "down 5 5", T, m, sizeof m) == -2 && hv_inject_command(&j, "up", T, m, sizeof m) == -2, "no mouse device: down and up are REJECTED"); }
    /* absolute pointer (USB tablet): one position report per move, no closed loop, no relative moves; click = position, short settle, down, up */
    { HvInputSink sa = {k, mv, bt, NULL, NULL, ab}; fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nev = 0; ev[0] = 0; lg[0] = 0; T = 1000; nmv = 0;
      hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); hv_inject_command(&j, "move 960 540", T, m, sizeof m); run(&j, 0, 60);
      EXPECT(count("A(960,540,1920x1080)") == 1 && nmv == 0 && !hv_inject_busy(&j), "abs move: one absolute report, no relative moves, done at once: %s", ev);
      nev = 0; ev[0] = 0; hv_inject_command(&j, "click 300 200", T, m, sizeof m); run(&j, 0, 200);
      { const char *pa = strstr(ev, "A(300,200"), *pb = strstr(ev, "B0v"), *pu = strstr(ev, "B0^"); int ta = pa ? atoi(strchr(pa, '@') + 1) : 0, tb = pb ? atoi(strchr(pb, '@') + 1) : 0;
        EXPECT(pa && pb && pu && pa < pb && pb < pu && tb - ta >= HV_INJECT_ABS_SETTLE_MS && nmv == 0 && !strstr(lg, "did NOT arrive") && !strstr(lg, "ESTIMATE ONLY"), "abs click: position, then (>= settle) down, up; no arrival wait, no relative moves: %s", ev); }
      nev = 0; ev[0] = 0; hv_inject_command(&j, "down 100 100", T, m, sizeof m); hv_inject_command(&j, "move 500 300", T, m, sizeof m); hv_inject_command(&j, "up", T, m, sizeof m); run(&j, 0, 300);
      { const char *p1 = strstr(ev, "A(100,100"), *p2 = strstr(ev, "B0v"), *p3 = strstr(ev, "A(500,300"), *p4 = strstr(ev, "B0^");
        EXPECT(p1 && p2 && p3 && p4 && p1 < p2 && p2 < p3 && p3 < p4, "abs drag: position, down, absolute move, up: %s", ev); }
      nev = 0; ev[0] = 0; hv_inject_command(&j, "dclick 700 700", T, m, sizeof m); run(&j, 0, 600);
      EXPECT(count("B0v") == 2 && count("B0^") == 2 && count("A(700,700") == 1, "abs dclick: one position, two clicks: %s", ev); }
    /* the abs path is only taken when it is real: strict mode and a missing tablet both use the closed loop; the log names the right device; a release is never lost to a full queue */
    { HvInputSink sa = {k, mv, bt, NULL, NULL, ab}; char big[64];
      fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); hv_inject_command(&j, "strict on", T, m, sizeof m);
      hv_inject_command(&j, "click 400 300", T, m, sizeof m); run(&j, 0, 3000);
      EXPECT(count("B0v") == 0 && strstr(lg, "STRICT:") && j.strict_skipped == 1, "strict on + tablet + no guest feedback: nothing proves arrival, no click: %s", ev);
      fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); hv_inject_command(&j, "strict on", T, m, sizeof m);
      hv_inject_command(&j, "click 400 300", T, m, sizeof m); run(&j, 1, 3000);
      EXPECT(count("A(400,300") == 1 && count("B0v") == 1 && j.strict_skipped == 0, "strict on + tablet + feedback agreeing: the absolute path clicks once: %s", ev);
      /* slow guest: feedback agrees only after 3 reports were swallowed -> re-sent until it does, ONE click, none before agreement */
      fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); hv_inject_command(&j, "click 400 300", T, m, sizeof m); gx = gy = 10; ab_lag = 3; run(&j, 1, 3000); ab_lag = 0;
      EXPECT(j.abs_resent == 3 && count("A(400,300") == 4 && count("B0v") == 1 && strstr(lg, "(#3)") && j.abs_mismatch == 0, "slow guest: 3 re-sends, one click after agreement (resent=%d): %s", j.abs_resent, ev);
      /* the guest never agrees: non-strict clicks once after the deadline and says so; strict does not click */
      fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); hv_inject_command(&j, "click 400 300", T, m, sizeof m); gx = gy = 10; ab_lag = 100000; hv_inject_set_policy(&j, 0, 1, 0, 600); run(&j, 1, 4000); ab_lag = 0;   /* freeze detection OFF: the 2.5 s deadline of the old behaviour */
      EXPECT(count("B0v") == 1 && j.abs_mismatch == 1 && j.abs_resent >= 2 && strstr(lg, "clicking anyway (non-strict)"), "never agrees, non-strict: re-sends, then exactly one logged click (resent=%d): %s", j.abs_resent, ev);
      fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); hv_inject_command(&j, "strict on", T, m, sizeof m); hv_inject_command(&j, "click 400 300", T, m, sizeof m); gx = gy = 10; ab_lag = 100000; run(&j, 1, 4000); ab_lag = 0;
      EXPECT(count("B0v") == 0 && j.strict_skipped == 1 && strstr(lg, "differs from the target"), "never agrees, strict: no click: %s", ev);
      /* a stalled guest is not flooded: over the 2.5 s deadline the re-sends back off (20,40,80,... ms) */
      fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); hv_inject_command(&j, "click 400 300", T, m, sizeof m); gx = gy = 10; ab_lag = 100000; run(&j, 1, 4000); ab_lag = 0;
      EXPECT(j.abs_resent >= 3 && j.abs_resent <= 9 && count("B0v") == 1, "re-sends back off: %d position reports over the deadline (not ~125)", j.abs_resent);
      /* an absolute move is not "done" in the cycle that queued it (after_ms=0 proves nothing): logged as move_sent, judged after the settle time */
      fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); hv_inject_command(&j, "move 400 300", T, m, sizeof m); gx = gy = 10;
      hv_inject_tick(&j, 1, gx, gy, T); 
      EXPECT(hv_inject_busy(&j) && strstr(lg, "INPUT-POS move_sent") && !strstr(lg, "INPUT-POS move_done") && count("A(400,300") == 1, "abs move: busy and only move_sent right after the report: %s", lg);
      T += 5; run(&j, 1, 400);
      EXPECT(!hv_inject_busy(&j) && strstr(lg, "INPUT-POS move_done:") && count("B0v") == 0, "abs move: move_done after the settle time, no click: %s", lg);
      fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); hv_inject_command(&j, "move 400 300", T, m, sizeof m); gx = gy = 10; ab_lag = 100000; hv_inject_set_policy(&j, 0, 1, 0, 600); run(&j, 1, 4000); ab_lag = 0;
      EXPECT(!hv_inject_busy(&j) && strstr(lg, "move_done_MISMATCH") && j.abs_resent >= 2 && j.abs_mismatch == 1, "abs move, guest never agrees: re-sends then a MISMATCH line, not a false done: %s", lg);
      fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); hv_inject_command(&j, "move 400 300", T, m, sizeof m); run(&j, 0, 400);
      EXPECT(strstr(lg, "move_done_unverified"), "abs move without guest feedback: unverified, said so: %s", lg);
      /* the re-send itself is refused: no click through the dead tablet; the job continues on the relative loop */
      fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); hv_inject_command(&j, "click 400 300", T, m, sizeof m); gx = gy = 10; ab_lag = 1; ab_fail_after = 1; run(&j, 1, 4000); ab_lag = 0; ab_fail_after = -1;
      EXPECT(strstr(lg, "no longer usable") && nmv > 0 && count("B0v") == 1 && count("A(400,300") == 1, "re-send refused: relative fallback (%d moves), one click: %s", nmv, ev);
      /* an absolute job: the relative loop must not move the pointer meanwhile (stale aim from an earlier relative job) */
      fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); hv_inject_command(&j, "click 400 300", T, m, sizeof m); gx = gy = 10; ab_lag = 2; run(&j, 1, 2000); ab_lag = 0;
      EXPECT(nmv == 0, "absolute job: no relative move during it (%d): %s", nmv, ev);
      abs_present = 1;
      /* strict on, no tablet: the relative loop still refuses an unconfirmed click */
      fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 0; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); hv_inject_command(&j, "strict on", T, m, sizeof m);
      hv_inject_command(&j, "click 400 300", T, m, sizeof m); run(&j, 0, 3000);
      EXPECT(count("B0v") == 0 && strstr(lg, "NOT clicking"), "strict on, no tablet: relative loop, no unconfirmed click: %s", ev);
      abs_present = 1;
      fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 0; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m);
      hv_inject_command(&j, "click 400 300", T, m, sizeof m); run(&j, 1, 3000);
      EXPECT(count("A(") == 0 && count("B0v") == 1 && nmv > 0 && strstr(lg, "no USB tablet usable now") && !strstr(lg, "USB tablet button report"), "no tablet present: the relative closed loop is used (%d moves), the log says so: %s", nmv, ev);
      /* absolute path + trustworthy guest feedback that disagrees: the position report is sent once more, then the click goes ahead; agreeing feedback -> no resend; no feedback -> no resend */
      abs_present = 1; fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); hv_inject_command(&j, "click 400 300", T, m, sizeof m); gx = gy = 10; ab_lag = 1; run(&j, 1, 400); ab_lag = 0;
      EXPECT(j.abs_resent == 1 && count("A(400,300") == 2 && count("B0v") == 1 && strstr(lg, "position report sent again"), "abs + disagreeing feedback: one resend, one click (resent=%d): %s", j.abs_resent, ev);
      abs_present = 1; fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); hv_inject_command(&j, "click 400 300", T, m, sizeof m); gx = 400; gy = 300; ab_lag = 1; run(&j, 1, 400); ab_lag = 0;
      EXPECT(j.abs_resent == 0 && count("A(400,300") == 1 && count("B0v") == 1, "abs + agreeing feedback: no resend: %s", ev);
      abs_present = 1; fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); hv_inject_command(&j, "click 400 300", T, m, sizeof m); run(&j, 0, 400);
      EXPECT(j.abs_resent == 0 && count("A(400,300") == 1 && count("B0v") == 1, "abs + no feedback: no resend, one click: %s", ev);
      abs_present = 1; fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); hv_inject_command(&j, "click 400 300", T, m, sizeof m); run(&j, 0, 300);
      EXPECT(strstr(lg, "USB tablet button report queued") && !strstr(lg, "virtio-input"), "abs click: the log names the USB tablet, not virtio-input");
      fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); hv_inject_command(&j, "down 10 10", T, m, sizeof m); run(&j, 0, 100);
      for (int i = 0; i < HV_INJECT_QUEUE + 4; i++) { snprintf(big, sizeof big, "click %d %d", 100 + i, 100 + i); hv_inject_command(&j, big, T, m, sizeof m); }
      EXPECT(hv_inject_command(&j, "up", T, m, sizeof m) == 0, "up is accepted even when the queue is full");
      nev = 0; ev[0] = 0; run(&j, 0, 6000);
      EXPECT(count("B0^") >= 1 && !j.held_btn, "the held button was released although the queue was full (held=%d): %s", j.held_btn, ev); }
    /* a full queue made only of clicks plus a pending "down": the release cancels the down instead of being refused */
    { HvInputSink sa = {k, mv, bt, NULL, NULL, NULL}; char big[64]; (void)sa;
      fresh(&j); hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); hv_inject_command(&j, "click 50 50", T, m, sizeof m);
      for (int i = 0; i < HV_INJECT_QUEUE - 2; i++) { snprintf(big, sizeof big, "click %d %d", 100 + i, 100 + i); hv_inject_command(&j, big, T, m, sizeof m); }
      hv_inject_command(&j, "down 20 20", T, m, sizeof m);
      for (int i = 0; i < 8; i++) { snprintf(big, sizeof big, "click %d %d", 300 + i, 300 + i); hv_inject_command(&j, big, T, m, sizeof m); }
      EXPECT(hv_inject_command(&j, "up", T, m, sizeof m) == 0, "up with a full queue and a pending down is accepted");
      nev = 0; ev[0] = 0; run(&j, 1, 60000);
      EXPECT(!j.held_btn && count("B0v") == count("B0^"), "no button is left held (downs %d, ups %d)", count("B0v"), count("B0^")); }
    /* ---- position diagnostics and the guest pointer space (a picture size that is not the guest's pointer space is scaled, not trusted) */
    fresh(&j); hv_inject_command(&j, "click 960 397", T, m, sizeof m); run(&j, 1, 3000);
    EXPECT(strstr(lg, "INPUT-POS at_button_down:") && strstr(lg, "INPUT-POS after_button_up:") && strstr(lg, "requested_in_app_picture=960,397") && strstr(lg, "path=relative") && strstr(lg, "feedback=confirmed") && !strstr(lg, "INPUT-SPACE"), "same space: a position line at button down and after button up, no scaling note");
    { const char *p0 = strstr(lg, "INPUT-POS at_button_down:"); const char *e0 = p0 ? strstr(p0, "error=") : NULL; int ex = 99, ey = 99; if (e0) sscanf(e0, "error=%d,%d", &ex, &ey);
      EXPECT(e0 && abs(ex) <= 2 && abs(ey) <= 2, "same space: the logged error at the click is within 2 px (%d,%d)", ex, ey); }
    /* the app shows a 960x540 picture, the guest's pointer is in 1920x1080: a tap at the picture centre must end at the guest centre */
    fresh(&j); hv_inject_set_guest_space(&j, 1920, 1080); hv_inject_command(&j, "display 960 540", T, m, sizeof m); hv_inject_command(&j, "click 480 270", T, m, sizeof m); run(&j, 1, 4000);
    EXPECT(strstr(lg, "INPUT-SPACE") && strstr(lg, "SCALED"), "different space: the scaling is announced");
    EXPECT(abs(gx - 960) <= 2 && abs(gy - 540) <= 2 && count("B0v(") == 1, "different space: the click lands at the guest centre, not at 480,270 (pointer %d,%d)", gx, gy);
    { const char *p0 = strstr(lg, "INPUT-POS at_button_down:"); EXPECT(p0 && strstr(p0, "guest_space=1920x1080") && strstr(p0, "target_in_guest_space=961,541"), "different space: the line names both spaces and the scaled target"); }
    fresh(&j); hv_inject_set_guest_space(&j, 1920, 1080); hv_inject_set_guest_space(&j, 1920, 1080); hv_inject_command(&j, "display 960 540", T, m, sizeof m); hv_inject_command(&j, "display 960 540", T, m, sizeof m); run(&j, 1, 10);
    { int n = 0; for (const char *q = lg; (q = strstr(q, "INPUT-SPACE")); q++) n++; EXPECT(n == 1, "the scaling note is written once, not on every command (%d)", n); }
    fresh(&j); hv_inject_set_guest_space(&j, 5, 5); EXPECT(j.gw == 0, "an out-of-range guest space is ignored");
    /* the absolute pointer path logs its position line too */
    fresh(&j); abs_present = 1; { HvInputSink sa = {k, mv, bt, NULL, NULL, ab}; hv_inject_init(&j, &sa, lgf, NULL); lg[0] = 0; nev = 0; ev[0] = 0; gx = gy = 10; }
    hv_inject_command(&j, "click 960 540", T, m, sizeof m); run(&j, 1, 600);
    EXPECT(strstr(lg, "INPUT-POS at_button_down:") && strstr(lg, "path=absolute"), "absolute path: the position line names the path");
    /* opt-in fast mode (HV_INJECT_FAST / hv_inject_set_fast): early release of the fixed 20 ms settle only without trusted guest feedback and with no tablet report left queued; default unchanged */
    { static int pend;
      HvInputSink sa = {k, mv, bt, NULL, NULL, ab}; long long ta, tb; const char *p;
#define SETTLE_RUN(fastv, pendv, fb, setcb) do { abs_present = 1; fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); j.fast = (fastv); if (setcb) hv_inject_set_abs_pending(&j, fpend, &pend); pend = (pendv); hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); hv_inject_command(&j, "click 400 300", T, m, sizeof m); gx = gy = 10; run(&j, (fb), 300); \
        ta = tb = -1; if ((p = strstr(ev, "A("))) sscanf(strchr(p, '@'), "@%lld", &ta); if ((p = strstr(ev, "B0v("))) sscanf(strchr(p, '@'), "@%lld", &tb); } while (0)
      SETTLE_RUN(0, 0, 0, 1); EXPECT(ta > 0 && tb - ta >= HV_INJECT_ABS_SETTLE_MS, "default: button waits the fixed settle after the position report (%lld ms)", tb - ta);
      SETTLE_RUN(1, 0, 0, 1); EXPECT(ta > 0 && tb >= ta && tb - ta < HV_INJECT_ABS_SETTLE_MS && count("B0v") == 1 && j.fast_early >= 1, "fast, no feedback, nothing pending: button goes before the fixed settle (%lld ms), once", tb - ta);
      { const char *a = strstr(ev, "A("), *b = strstr(ev, "B0v("); EXPECT(a && b && a < b, "fast: position report still precedes the button"); }
      SETTLE_RUN(1, 1, 0, 1); EXPECT(tb - ta >= HV_INJECT_ABS_SETTLE_MS, "fast but a report is still queued: full settle kept (%lld ms)", tb - ta);
      SETTLE_RUN(1, 0, 0, 0); EXPECT(tb - ta >= HV_INJECT_ABS_SETTLE_MS, "fast without a pending callback: full settle kept (%lld ms)", tb - ta);
      SETTLE_RUN(1, 0, 1, 1); EXPECT(tb - ta >= HV_INJECT_ABS_SETTLE_MS, "fast but the guest feedback is trusted: old timing and feedback check kept (%lld ms)", tb - ta);
      abs_present = 1; fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); hv_inject_set_abs_pending(&j, fpend, &pend); pend = 0; j.fast = 1; hv_inject_command(&j, "strict on", T, m, sizeof m); hv_inject_command(&j, "click 400 300", T, m, sizeof m); gx = gy = 10; run(&j, 0, 300);
      EXPECT(j.fast_early == 0, "fast + strict: no early release");
      setenv("HV_INJECT_FAST", "1", 1); fresh(&j); EXPECT(j.fast == 1, "HV_INJECT_FAST=1 turns fast on"); setenv("HV_INJECT_FAST", "0", 1); fresh(&j); EXPECT(j.fast == 0, "HV_INJECT_FAST=0 leaves it off"); unsetenv("HV_INJECT_FAST"); fresh(&j); EXPECT(j.fast == 0, "default is off");
      /* key jobs back to back */
      fresh(&j); hv_inject_command(&j, "key left", T, m, sizeof m); hv_inject_command(&j, "key right", T, m, sizeof m); run(&j, 1, 400);
      { long long u1 = -1, d2 = -1; if ((p = strstr(ev, "K105^"))) sscanf(strchr(p, '@'), "@%lld", &u1); if ((p = strstr(ev, "K106v"))) sscanf(strchr(p, '@'), "@%lld", &d2); EXPECT(u1 > 0 && d2 > u1, "default: next key starts after the previous key up (up@%lld down@%lld)", u1, d2); }
      fresh(&j); j.fast = 1; hv_inject_command(&j, "key left", T, m, sizeof m); hv_inject_command(&j, "key right", T, m, sizeof m); run(&j, 1, 400);
      { long long u1 = -1, d2 = -1; if ((p = strstr(ev, "K105^"))) sscanf(strchr(p, '@'), "@%lld", &u1); if ((p = strstr(ev, "K106v"))) sscanf(strchr(p, '@'), "@%lld", &d2); EXPECT(u1 > 0 && d2 == u1 && count("K") == 4 && strstr(ev, "K105^") < strstr(ev, "K106v"), "fast: next key starts in the same tick as the previous key up, order kept (up@%lld down@%lld)", u1, d2); }
    }
    /* ======== Round 2 (Agent D): queue saturation, early-click safety with fast injection, coordinate normalisation ======== */
    /* ---- 1) saturation. A job is accepted or refused AS A WHOLE (a key's down+up is ONE job), so a refusal can never leave a key or button held. ---- */
    { char big[48];
      /* 40 arrow keys before the first tick: exactly HV_INJECT_QUEUE accepted, the rest refused and counted; every accepted key is a down+up pair */
      fresh(&j); int acc = 0, rej = 0; for (int i = 0; i < 40; i++) { if (hv_inject_command(&j, "key down", T, m, sizeof m) == 0) acc++; else rej++; }
      EXPECT(acc == HV_INJECT_QUEUE && rej == 40 - HV_INJECT_QUEUE && j.refused == (uint64_t)rej && j.refused_full == (uint64_t)rej && strstr(m, "queue full"), "same key x40 before any tick: %d accepted (= queue), %d refused as queue full (counter %llu)", acc, rej, (unsigned long long)j.refused_full);
      run(&j, 1, 3000);
      EXPECT(count("K108v") == HV_INJECT_QUEUE && count("K108^") == HV_INJECT_QUEUE && keys_balanced(ev) && j.keys_down == j.keys_up && !hv_inject_busy(&j), "the accepted jobs ran as full down/up pairs, strictly alternating, nothing held (down=%llu up=%llu)", (unsigned long long)j.keys_down, (unsigned long long)j.keys_up);
      EXPECT(strstr(lg, "REFUSED as a whole") != NULL, "a queue-full refusal is logged");
      /* 100 key presses per second (command every 10 ms, tick every 5 ms) for 3 s, default and fast: some refused, never a split pair */
      for (int fastv = 0; fastv < 2; fastv++) {
          fresh(&j); j.fast = fastv; int a2 = 0, r2 = 0;
          for (int i = 0; i < 300; i++) { if (hv_inject_command(&j, i & 1 ? "key left" : "key right", T, m, sizeof m) == 0) a2++; else r2++; run(&j, 1, 10); }
          run(&j, 1, 2000);
          EXPECT(r2 > 0 && a2 + r2 == 300 && (uint64_t)r2 == j.refused_full && count("K105v") + count("K106v") == a2 && count("K105^") + count("K106^") == a2 && keys_balanced(ev) && !hv_inject_busy(&j),
                 "%s: 300 alternating left/right at 100/s: %d accepted, %d refused whole; every accepted press has its up; strict down/up alternation; nothing held", fastv ? "fast" : "default", a2, r2);
      }
      /* modifiers held: shift+left x 30: refused jobs send neither the modifier nor the key; accepted ones release in reverse order */
      fresh(&j); acc = 0; for (int i = 0; i < 30; i++) if (hv_inject_command(&j, "key shift+left", T, m, sizeof m) == 0) acc++;
      EXPECT(acc == HV_INJECT_QUEUE && count("K") == 0, "shift+left x30: %d accepted, a refused job has sent nothing (no half-chord)", acc);
      run(&j, 1, 4000);
      EXPECT(count("K42v") == acc && count("K42^") == acc && count("K105v") == acc && count("K105^") == acc && keys_balanced(ev) && chord_ok(ev, 42, 105), "every accepted shift+left: shift down, left down, left up, shift up; shift never left held");
      /* different keys + ctrl+shift chords + moves interleaved (key, move, key, move ...: moves cannot coalesce across keys) */
      fresh(&j); hv_inject_set_policy(&j, HV_INJECT_ABS_FREEZE_N, 0, 0, 600); int ak = 0, am = 0, rk = 0, rm = 0;   /* queue_merge OFF = the old refuse-whole rule (the merge policy has its own tests below) */
      for (int i = 0; i < 40; i++) {
          if (hv_inject_command(&j, i % 3 == 0 ? "key ctrl+shift+a" : i % 3 == 1 ? "key tab" : "key up", T, m, sizeof m) == 0) ak++; else rk++;
          snprintf(big, sizeof big, "move %d %d", 100 + i, 200 + i);
          if (hv_inject_command(&j, big, T, m, sizeof m) == 0) am++; else rm++;
      }
      EXPECT(ak == HV_INJECT_QUEUE / 2 && rk == 40 - ak && rm == 0 && j.qtail - j.qhead == HV_INJECT_QUEUE && j.refused_full == (uint64_t)rk, "keys and moves alternating: 8 keys + 8 moves fill the 16 slots; later keys are refused whole (%d), later moves replace the queue-tail move instead of being refused (%d accepted)", rk, am);
      run(&j, 1, 8000);
      EXPECT(keys_balanced(ev) && j.keys_down == j.keys_up && count("B") == 0 && !hv_inject_busy(&j), "mixed burst drained: no key held, no button ever sent");
      /* a refused DOWN (queue full) followed by UP: the release is accepted, nothing was pressed, nothing is held; order of the accepted ones is the order they were given */
      fresh(&j); for (int i = 0; i < HV_INJECT_QUEUE; i++) hv_inject_command(&j, "key enter", T, m, sizeof m);
      EXPECT(hv_inject_command(&j, "down 100 100", T, m, sizeof m) == -1 && hv_inject_command(&j, "click 5 5", T, m, sizeof m) == -1, "queue full: down and click are refused whole");
      EXPECT(hv_inject_command(&j, "up", T, m, sizeof m) == 0, "queue full: the release is still accepted");
      run(&j, 1, 4000);
      EXPECT(count("B") == 0 && !j.held_btn && keys_balanced(ev), "the refused down never pressed anything (no B event), the release was a harmless no-op");
      /* DOWN already pressed, then a key flood (some refused), then UP: exactly one down and one up, down before up, nothing stuck */
      fresh(&j); hv_inject_command(&j, "down 300 200", T, m, sizeof m); run(&j, 1, 1500); for (int i = 0; i < 30; i++) hv_inject_command(&j, "key tab", T, m, sizeof m);
      hv_inject_command(&j, "up", T, m, sizeof m); run(&j, 1, 8000);
      EXPECT(count("B0v") == 1 && count("B0^") == 1 && strstr(ev, "B0v") < strstr(ev, "B0^") && !j.held_btn && keys_balanced(ev) && j.btn_down == j.btn_up, "held down, flood of keys (queue full), up: one down then one up, no button held, keys balanced");
      /* DOWN still queued behind a full queue, then UP: the release cancels the waiting down (by design): no button event at all, nothing held, keys intact */
      fresh(&j); hv_inject_command(&j, "down 300 200", T, m, sizeof m); for (int i = 0; i < 30; i++) hv_inject_command(&j, "key tab", T, m, sizeof m);
      hv_inject_command(&j, "up", T, m, sizeof m); run(&j, 1, 3000);
      EXPECT(count("B") == 0 && !j.held_btn && keys_balanced(ev) && count("K15v") == HV_INJECT_QUEUE - 1, "queued down + full queue + up: the pending down is cancelled, no button was ever pressed, %d keys ran in pairs", count("K15v"));
      /* abort mid-burst: a key that is down is released, the queue is emptied, counters balance */
      fresh(&j); for (int i = 0; i < 10; i++) hv_inject_command(&j, "key ctrl+shift+a", T, m, sizeof m); run(&j, 1, 20);
      EXPECT(count("K29v") == 1 && count("K30v") == 1 && count("K30^") == 0, "mid-chord: modifiers and key are down");
      hv_inject_command(&j, "abort", T, m, sizeof m); run(&j, 1, 400);
      EXPECT(count("K29^") == 1 && count("K42^") == 1 && count("K30^") == 1 && keys_balanced(ev) && j.keys_down == j.keys_up && !hv_inject_busy(&j) && count("K29v") == 1, "abort mid-chord releases every held key once, drops the rest (counters balance: down=%llu up=%llu)", (unsigned long long)j.keys_down, (unsigned long long)j.keys_up);
      fresh(&j); hv_inject_command(&j, "down 300 200", T, m, sizeof m); run(&j, 1, 1500); hv_inject_command(&j, "abort", T, m, sizeof m);
      EXPECT(j.btn_down == 1 && j.btn_up == 1, "abort of a held button is counted as an up (btn_down=%llu btn_up=%llu)", (unsigned long long)j.btn_down, (unsigned long long)j.btn_up);
      /* identical consecutive moves coalesce (they never fill the queue); identical keys must NOT coalesce (repeat presses are meant) */
      fresh(&j); for (int i = 0; i < 50; i++) hv_inject_command(&j, "move 500 400", T, m, sizeof m);
      EXPECT(j.refused == 0 && j.qtail - j.qhead == 1, "50 identical moves: one queued job, none refused");
      fresh(&j); for (int i = 0; i < 5; i++) hv_inject_command(&j, "key down", T, m, sizeof m); EXPECT(j.qtail - j.qhead == 5, "5 identical key presses stay 5 jobs"); }

    /* ---- 2) early-click safety (fast injection). pend = what hv_vm_tablet_pending would say. ---- */
    { static int pend; HvInputSink sa = {k, mv, bt, NULL, NULL, ab}; long long ta, tb; const char *p;
#define FASTJ(fastv, strictv, withcb) do { abs_present = 1; ab_lag = 0; fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nev = 0; ev[0] = 0; lg[0] = 0; T = 1000; nmv = 0; gx = gy = 10; j.fast = (fastv); if (withcb) hv_inject_set_abs_pending(&j, fpend, &pend); \
        hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); if (strictv) hv_inject_command(&j, "strict on", T, m, sizeof m); } while (0)
#define TIMES() do { ta = tb = -1; if ((p = strstr(ev, "A("))) sscanf(strchr(p, '@'), "@%lld", &ta); if ((p = strstr(ev, "B0v("))) sscanf(strchr(p, '@'), "@%lld", &tb); } while (0)
      /* pending > 0 for ever (guest never takes the report): the click still goes after the fixed settle, once, report before button (never blocked, never early) */
      pend = 5; FASTJ(1, 0, 1); hv_inject_command(&j, "click 400 300", T, m, sizeof m); run(&j, 0, 400); TIMES();
      EXPECT(ta > 0 && tb - ta >= HV_INJECT_ABS_SETTLE_MS && count("B0v") == 1 && count("B0^") == 1 && j.fast_early == 0 && strstr(ev, "A(") < strstr(ev, "B0v"), "fast, tablet pending>0 for ever: no early release, one click after the fixed settle (%lld ms), position before button", tb - ta);
      /* pending drops to 0 only after 10 ms: the button waits until then (not before), still before the fixed settle */
      FASTJ(1, 0, 1); pend = 1; hv_inject_command(&j, "click 400 300", T, m, sizeof m);
      for (int i = 0; i < 400 / 5; i++) { if (T >= 1010) pend = 0; hv_inject_tick(&j, 0, gx, gy, T); T += 5; } TIMES();
      EXPECT(tb - ta >= 10 && tb - ta < HV_INJECT_ABS_SETTLE_MS && count("B0v") == 1 && j.fast_early >= 1, "fast: pending reaches 0 after 10 ms -> button goes then (%lld ms), not before", tb - ta);
      /* strict: pending 0 is not proof; no click without confirmed arrival, early release never used */
      pend = 0; FASTJ(1, 1, 1); hv_inject_command(&j, "click 400 300", T, m, sizeof m); run(&j, 0, 3000);
      EXPECT(count("B0v") == 0 && j.fast_early == 0 && j.strict_skipped == 1, "fast + strict + pending 0 + no feedback: no click, no early release");
      /* trusted feedback agrees: normal timing, one click; feedback disagrees (guest has not moved): re-sent, click only after agreement */
      pend = 0; FASTJ(1, 0, 1); hv_inject_command(&j, "click 400 300", T, m, sizeof m); gx = 400; gy = 300; run(&j, 1, 400); TIMES();
      EXPECT(tb - ta >= HV_INJECT_ABS_SETTLE_MS && j.fast_early == 0 && count("B0v") == 1, "fast + trusted agreeing feedback: fixed settle kept (%lld ms)", tb - ta);
      pend = 0; FASTJ(1, 0, 1); hv_inject_command(&j, "click 400 300", T, m, sizeof m); ab_lag = 2; run(&j, 1, 1500); ab_lag = 0;
      { const char *a3 = strstr(ev, "A(400,300"); EXPECT(j.fast_early == 0 && j.abs_resent == 2 && count("B0v") == 1 && a3 && strstr(ev, "B0v") > strrchr(ev, 'A') - 0 && gx == 400, "fast + trusted but disagreeing feedback: %d re-sends, the click only after the guest agreed: %s", j.abs_resent, ev); }
      /* stale (frozen) feedback = not trusted: early release allowed, but strict still refuses */
      pend = 0; FASTJ(1, 0, 1); hv_inject_command(&j, "click 400 300", T, m, sizeof m); ab_lag = 100000; hv_inject_tick(&j, 1, gx, gy, T); T += 5; j.touch.stale = 1; run(&j, 1, 300); TIMES();
      EXPECT(tb >= ta && tb - ta < HV_INJECT_ABS_SETTLE_MS && count("B0v") == 1 && j.fast_early >= 1, "fast + frozen feedback (untrusted) + pending 0: early release, one click (%lld ms)", tb - ta); ab_lag = 0;
      pend = 0; FASTJ(1, 1, 1); hv_inject_command(&j, "click 400 300", T, m, sizeof m); ab_lag = 100000; hv_inject_tick(&j, 1, gx, gy, T); T += 5; j.touch.stale = 1; run(&j, 1, 3000);
      EXPECT(count("B0v") == 0 && j.fast_early == 0, "fast + strict + frozen feedback: no click"); ab_lag = 0;
      /* tablet unplugged / not ready: the relative closed loop is used, fast never releases early, and a click still happens once the pointer is there */
      pend = 0; FASTJ(1, 0, 1); abs_present = 0; hv_inject_command(&j, "click 400 300", T, m, sizeof m); run(&j, 1, 3000);
      EXPECT(count("A(") == 0 && nmv > 0 && j.fast_early == 0 && count("B0v") == 1 && abs(gx - 400) <= 2 && abs(gy - 300) <= 2 && strstr(lg, "no USB tablet usable now"), "fast + no tablet: relative path, no early release, one click at %d,%d", gx, gy);
      abs_present = 1;
      /* tablet lost during the settle (the re-send is refused): relative fallback, one click, no early release afterwards */
      pend = 0; FASTJ(1, 0, 1); hv_inject_command(&j, "click 400 300", T, m, sizeof m); ab_lag = 1; ab_fail_after = 1; run(&j, 1, 4000); ab_lag = 0; ab_fail_after = -1;
      EXPECT(strstr(lg, "no longer usable") && count("B0v") == 1 && count("B0^") == 1 && abs(gx - 400) <= 2, "fast + tablet lost mid-job: falls back, exactly one click");
      /* queue full with fast: later clicks refused whole; every accepted click is position -> down -> up, in that order, never two downs in a row */
      pend = 0; FASTJ(1, 0, 1); int ac = 0; for (int i = 0; i < 30; i++) { char c[40]; snprintf(c, sizeof c, "click %d %d", 100 + 10 * i, 100 + 5 * i); if (hv_inject_command(&j, c, T, m, sizeof m) == 0) ac++; }
      run(&j, 0, 6000);
      EXPECT(ac == HV_INJECT_QUEUE && count("B0v") == ac && count("B0^") == ac && pos_btn_order_ok(ev) && !j.held_btn, "fast + full queue: %d accepted, 14 refused; each click = A, down, up in order, none lost or doubled", ac);
      /* drag with fast on: down, moves, up -> A B0v A ... B0^, up after the last move */
      pend = 0; FASTJ(1, 0, 1); hv_inject_command(&j, "down 100 100", T, m, sizeof m); hv_inject_command(&j, "move 200 150", T, m, sizeof m); hv_inject_command(&j, "move 500 300", T, m, sizeof m); hv_inject_command(&j, "up", T, m, sizeof m); run(&j, 0, 600);
      { const char *p1 = strstr(ev, "A(100,100"), *p2 = strstr(ev, "B0v"), *p3 = strstr(ev, "A(500,300"), *p4 = strstr(ev, "B0^");
        EXPECT(p1 && p2 && p3 && p4 && p1 < p2 && p2 < p3 && p3 < p4 && count("B0v") == 1 && count("B0^") == 1 && !j.held_btn, "fast drag: position, down, absolute moves, up (moves coalesced to the last): %s", ev); }
      /* dclick with fast: second click waits the double gap */
      pend = 0; FASTJ(1, 0, 1); hv_inject_command(&j, "dclick 700 700", T, m, sizeof m); run(&j, 0, 800);
      EXPECT(count("B0v") == 2 && count("B0^") == 2 && count("A(700,700") == 1 && btn_alt_ok(ev), "fast dclick: one position, two down/up pairs alternating");
      /* a key chain in fast mode cannot split a pair either (up and the next down in one tick, different reports) */
      FASTJ(1, 0, 1); for (int i = 0; i < 6; i++) hv_inject_command(&j, "key left", T, m, sizeof m); run(&j, 0, 1000);
      EXPECT(count("K105v") == 6 && count("K105^") == 6 && keys_balanced(ev), "fast key chain, same key x6: 6 strict down/up pairs");
    }

    /* ---- 3) coordinate normalisation: app pixel -> tablet units (hv_xhci_tablet_scale = what hv_vm_mouse_abs sends) -> guest pixel the guest decodes ---- */
    { const int W[] = {800, 1280, 1920, 2560, 3840}, H[] = {600, 800, 1080, 1600, 2160}; int all_better = 1, all_range = 1, all_corner = 1, centre_ok = 1;
      for (int s = 0; s < 5; s++) for (int axis = 0; axis < 2; axis++) {
          int size = axis ? H[s] : W[s], span = size - 1; double e_tr = 0, e_rd = 0; long mis_tr_f = 0, mis_rd_f = 0, mis_tr_r = 0, mis_rd_r = 0, mis_ce_f = 0;
          for (int px = 0; px < size; px++) {
              long vt = (long long)px * 0x7fff / span, vr = hv_xhci_tablet_scale(px, size), vc = ((long long)px * 0x7fff + span - 1) / span;
              if (vr < 0 || vr > 0x7fff) all_range = 0;
              double rt = (double)vt * span / 0x7fff - px, rr = (double)vr * span / 0x7fff - px; if (fabs(rt) > e_tr) e_tr = fabs(rt); if (fabs(rr) > e_rd) e_rd = fabs(rr);
              if ((vt * span) / 0x7fff != px) mis_tr_f++;                 /* guest floors v*(size-1)/0x7fff */
              if ((vr * span) / 0x7fff != px) mis_rd_f++;
              if ((vt * span * 2 + 0x7fff) / (2 * 0x7fff) != px) mis_tr_r++;   /* guest rounds it */
              if ((vr * span * 2 + 0x7fff) / (2 * 0x7fff) != px) mis_rd_r++;
              if ((vc * span) / 0x7fff != px) mis_ce_f++;
          }
          if (!(e_rd < e_tr) || mis_rd_r != 0 || mis_rd_f > mis_tr_f || mis_tr_r != 0) all_better = 0;
          if (hv_xhci_tablet_scale(0, size) != 0 || hv_xhci_tablet_scale(span, size) != 0x7fff || hv_xhci_tablet_scale(-5, size) != 0 || hv_xhci_tablet_scale(size + 50, size) != 0x7fff) all_corner = 0;
          printf("INFO %s %4d: max |decode-pixel| (real number) truncation %.4f px, rounding %.4f px; pixels wrong if the guest FLOORS: trunc %ld, round %ld, ceil %ld of %d; if the guest ROUNDS: trunc %ld, round %ld\n", axis ? "height" : "width ", size, e_tr, e_rd, mis_tr_f, mis_rd_f, mis_ce_f, size, mis_tr_r, mis_rd_r);
      }
      EXPECT(all_better, "5 resolutions x 2 axes: rounding has half the worst-case error of truncation, exact if the guest rounds, and never more floor-misses than truncation");
      EXPECT(all_range, "every pixel of every size maps into 0..0x7fff (no negative, no overflow)");
      EXPECT(all_corner, "corners exact: pixel 0 -> 0, last pixel -> 0x7fff; out-of-range pixels clamp");
      for (int s = 0; s < 5; s++) { int v = hv_xhci_tablet_scale(W[s] / 2, W[s]); double dec = (double)v * (W[s] - 1) / 0x7fff; if (fabs(dec - W[s] / 2) > 0.1) centre_ok = 0; }
      EXPECT(centre_ok && hv_xhci_tablet_scale(5, 1) == 0 && hv_xhci_tablet_scale(5, 0) == 0, "centre decodes within 0.1 px at every size; size < 2 is 0 (the caller refuses it)");
      /* the injector end to end: guest pixel decoded by the guest vs the pixel the app asked for, with the app picture != guest space (960x540 app, 1920x1080 guest): the report is a fraction of the picture, so the guest lands on the scaled pixel */
      { int sx[] = {0, 1, 479, 480, 959}; int ok = 1; for (int i = 0; i < 5; i++) { int v = hv_xhci_tablet_scale(sx[i], 960); double gpx = (double)v * (1920 - 1) / 0x7fff, want = (double)sx[i] * (1920 - 1) / (960 - 1); if (fabs(gpx - want) > 0.1) ok = 0; printf("INFO app 960 -> guest 1920: app px %3d -> v=%5d -> guest px %.3f (ideal %.3f)\n", sx[i], v, gpx, want); }
        EXPECT(ok, "app 960x540 picture on a 1920x1080 guest: tablet fraction decodes within 0.1 guest px of x*(1919)/(959)"); }
      /* the injector hands the sink the app pixel and the app picture size unchanged (the scaling is the tablet's fraction); the guest-space scaling only changes the arrival comparison */
      { HvInputSink sa = {k, mv, bt, NULL, NULL, ab}; fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); hv_inject_set_guest_space(&j, 1920, 1080); hv_inject_command(&j, "display 960 540", T, m, sizeof m); hv_inject_command(&j, "move 959 539", T, m, sizeof m); run(&j, 0, 100);
        EXPECT(count("A(959,539,960x540)") == 1, "injector -> sink: app pixel 959,539 and the app picture size 960x540 (corner stays the corner): %s", ev); } }

    /* ======== EXPERIMENT tap / hold (default OFF) ======== */
    { unsetenv("HV_INJECT_TAP"); unsetenv("G7_INJECT_TAP"); fresh(&j);
      EXPECT(j.tap == 0 && j.tap_hold_ms == HV_INJECT_TAP_MIN_HOLD_MS && j.tap_detect_ms == HV_INJECT_TAP_DETECT_MS, "tap: default OFF, constants %d / %d ms (test values, not tuned)", HV_INJECT_TAP_MIN_HOLD_MS, HV_INJECT_TAP_DETECT_MS);
      /* keydown / keyup no longer need tap mode: the hardware keyboard sends real down / up */
      EXPECT(hv_inject_command(&j, "keydown a", T, m, sizeof m) == 0, "tap off: keydown is accepted (%s)", m);
      run(&j, 1, 100); EXPECT(evt("K30v") > 0 && evt("K30^") < 0 && j.hold_key[0] == 30, "tap off: the key stays DOWN after keydown (no automatic up)");
      hv_inject_command(&j, "keydown shift", T, m, sizeof m); run(&j, 1, 100); EXPECT(j.hold_key[1] == 42, "tap off: a modifier alone can be held");
      hv_inject_command(&j, "keyup a", T, m, sizeof m); run(&j, 1, 100); EXPECT(evt("K30^") > 0 && j.hold_key[0] == 0 && j.hold_key[1] == 42, "tap off: keyup releases only that key");
      hv_inject_command(&j, "keyup all", T, m, sizeof m); run(&j, 1, 100); EXPECT(evt("K42^") > 0 && j.hold_key[1] == 0, "tap off: keyup all releases the rest");
      fresh(&j);
      { static const struct { const char *n; int c; } want[] = { {"capslock",58},{"insert",110},{"kp0",82},{"kp1",79},{"kp2",80},{"kp3",81},{"kp4",75},{"kp5",76},{"kp6",77},{"kp7",71},{"kp8",72},{"kp9",73},
          {"kpslash",98},{"kpstar",55},{"kpminus",74},{"kpplus",78},{"kpenter",96},{"kpdot",83},{"kpequal",117},{"f13",183},{"f18",188},{"f24",194},{"mute",113},{"volumedown",114},{"volumeup",115} };
        int ok = 1; for (size_t k = 0; k < sizeof want / sizeof *want; k++) if (hv_inject_key_code(want[k].n) != want[k].c) { ok = 0; printf("  key %s\n", want[k].n); }
        EXPECT(ok, "key names: caps lock, insert, numpad, F13-F24, volume keys carry their Linux codes");
        int codes[512] = {0}, dup = 0; static const char *all[] = {"capslock","insert","kp0","kp1","kp2","kp3","kp4","kp5","kp6","kp7","kp8","kp9","kpslash","kpstar","kpminus","kpplus","kpenter","kpdot","kpequal","f13","f14","f15","f16","f17","f18","f19","f20","f21","f22","f23","f24","mute","volumedown","volumeup"};
        for (size_t k = 0; k < sizeof all / sizeof *all; k++) { int c = hv_inject_key_code(all[k]); if (c <= 0 || c >= 512 || codes[c]++) dup = 1; }
        EXPECT(!dup, "key names: every new name exists and no two share a code"); }
      hv_inject_command(&j, "key enter", T, m, sizeof m); run(&j, 1, 200);
      { long long d = evt("K28v"), u = evt("K28^"); EXPECT(d > 0 && u - d >= HV_INJECT_KEY_MS && u - d < HV_INJECT_KEY_MS + 20, "tap off: key keeps its fixed %d ms down time (%lld ms)", HV_INJECT_KEY_MS, u - d); }
      setenv("G7_INJECT_TAP", "1", 1); fresh(&j); EXPECT(j.tap == 1, "G7_INJECT_TAP=1 turns tap mode on (the clone runner scrubs HV_*)");
      setenv("HV_INJECT_TAP", "0", 1); fresh(&j); EXPECT(j.tap == 0, "HV_INJECT_TAP=0 wins over G7_INJECT_TAP (same rule as FAST)");
      unsetenv("HV_INJECT_TAP"); setenv("G7_INJECT_TAP_HOLD_MS", "33", 1); setenv("G7_INJECT_TAP_DETECT_MS", "77", 1); fresh(&j);
      EXPECT(j.tap_hold_ms == 33 && j.tap_detect_ms == 77, "the two times are overridable by env (33 / 77 ms here)");
      unsetenv("G7_INJECT_TAP"); unsetenv("G7_INJECT_TAP_HOLD_MS"); unsetenv("G7_INJECT_TAP_DETECT_MS"); }
    /* tap: DOWN, wait for THAT report, hold >= hold_ms after delivery, UP */
    { tapfresh(&j, 30, 1); hv_inject_command(&j, "key enter", T, m, sizeof m); trun(&j, 300);
      long long d = evt("K28v"), u = evt("K28^");
      EXPECT(d > 0 && u - d >= 30 + HV_INJECT_TAP_MIN_HOLD_MS && u - d < 30 + HV_INJECT_TAP_MIN_HOLD_MS + 15 && j.tap_ok == 1 && j.tap_undelivered == 0 && ncancel == 0,
             "tap: delivery after 30 ms, UP only %d ms after delivery (DOWN->UP %lld ms), no recovery", HV_INJECT_TAP_MIN_HOLD_MS, u - d);
      tapfresh(&j, 0, 1); hv_inject_command(&j, "key enter", T, m, sizeof m); trun(&j, 200); d = evt("K28v"); u = evt("K28^");
      EXPECT(u - d >= HV_INJECT_TAP_MIN_HOLD_MS && u - d < HV_INJECT_TAP_MIN_HOLD_MS + 15, "tap: already delivered -> the minimum hold (%lld ms) still applies", u - d);
      tapfresh(&j, 0, 1); hv_inject_command(&j, "key shift+tab", T, m, sizeof m); trun(&j, 300);
      EXPECT(count("K") == 4 && strstr(ev, "K42v") < strstr(ev, "K15v") && strstr(ev, "K15^") < strstr(ev, "K42^") && keys_balanced(ev) && j.tap_seq == 2, "tap shift+tab: waits for the LAST down report (#2), ups in reverse order: %s", ev); }
    /* the 100 ms detector: not delivered -> no normal UP, recovery (cancel) and a count */
    { tapfresh(&j, -1, 1); hv_inject_command(&j, "key enter", T, m, sizeof m); trun(&j, 400);
      long long d = evt("K28v"), c = evt("C");
      EXPECT(count("K28^") == 0 && ncancel == 1 && c - d >= HV_INJECT_TAP_DETECT_MS && c - d < HV_INJECT_TAP_DETECT_MS + 15 && j.tap_undelivered == 1 && j.tap_recovered_cancel == 1 && !hv_inject_busy(&j) && strstr(lg, "tap RECOVERY"),
             "tap: DOWN never delivered -> at %lld ms the detector runs recovery (cancel x%d), NO normal UP, counted tap_undelivered=%llu, injector free again", c - d, ncancel, (unsigned long long)j.tap_undelivered);
      hv_inject_set_tap_times(&j, 20, 40); hv_inject_command(&j, "key tab", T, m, sizeof m); trun(&j, 300); EXPECT(j.tap_undelivered == 2 && evt("K15v") > 0 && count("K15^") == 0 && ncancel == 2, "tap: detect time is changeable (40 ms here), second failure counted");
      /* an OLDER delivered report must not satisfy the wait (no cumulative counter): delivered = 5, the DOWN is report #6 and stays undelivered */
      tapfresh(&j, -1, 1); kq = kd = 5; hv_inject_command(&j, "key enter", T, m, sizeof m); trun(&j, 300);
      EXPECT(j.tap_seq == 6 && kd == 5 && j.tap_ok == 0 && j.tap_undelivered == 1 && count("K28^") == 0, "tap: earlier delivered reports (kd=5) do not release report #6");
      /* delivered just before the detector fires (lag 90 ms < 100): still a normal tap */
      tapfresh(&j, 90, 1); hv_inject_command(&j, "key enter", T, m, sizeof m); trun(&j, 400); EXPECT(j.tap_ok == 1 && j.tap_undelivered == 0 && count("K28^") == 1, "tap: delivery at 90 ms (before the 100 ms detector) is still a normal tap");
      /* nothing queued for the DOWN (refused by the device): immediate recovery, no wait, no UP */
      tapfresh(&j, 0, 1); kt_refuse = 1; hv_inject_command(&j, "key enter", T, m, sizeof m); trun(&j, 50);
      EXPECT(j.tap_not_queued == 1 && j.tap_undelivered == 1 && ncancel == 1 && count("K28^") == 0, "tap: DOWN produced no report -> recovery at once (tap_not_queued=1)");
      /* no hooks: old fixed timing and a log line, nothing waited for */
      tapfresh(&j, -1, 0); hv_inject_command(&j, "key enter", T, m, sizeof m); trun(&j, 200); { long long d2 = evt("K28v"), u2 = evt("K28^"); EXPECT(u2 - d2 >= HV_INJECT_KEY_MS && u2 - d2 < HV_INJECT_KEY_MS + 15 && strstr(lg, "no key-delivery hooks"), "tap on without hooks: fixed %d ms as before, and the log says so", HV_INJECT_KEY_MS); } }
    /* hold: explicit DOWN / UP */
    { tapfresh(&j, 0, 1); hv_inject_command(&j, "keydown shift", T, m, sizeof m); trun(&j, 500);
      EXPECT(count("K42v") == 1 && count("K42^") == 0 && j.hold_key[0] == 42, "hold: keydown sends DOWN once and keeps the key down (no UP for 500 ms)");
      hv_inject_command(&j, "key a", T, m, sizeof m); trun(&j, 400);
      EXPECT(count("K30v") == 1 && count("K30^") == 1 && count("K42^") == 0 && j.tap_ok == 1, "hold: a tap of another key works while shift is held (shift+a), shift stays down");
      hv_inject_command(&j, "keyup shift", T, m, sizeof m); trun(&j, 50);
      EXPECT(count("K42^") == 1 && keys_balanced(ev) && j.hold_key[0] == 0, "hold: keyup releases it, nothing held");
      hv_inject_command(&j, "keydown ctrl", T, m, sizeof m); hv_inject_command(&j, "keydown alt", T, m, sizeof m); trun(&j, 50); hv_inject_command(&j, "keyup all", T, m, sizeof m); trun(&j, 50);
      EXPECT(count("K29^") == 1 && count("K56^") == 1 && keys_balanced(ev), "hold: keyup all releases every held key");
      hv_inject_command(&j, "keydown a", T, m, sizeof m); trun(&j, 50); hv_inject_command(&j, "abort", T, m, sizeof m);
      EXPECT(count("K30^") == 2 && keys_balanced(ev), "hold: abort releases a held key");
      hv_inject_command(&j, "keydown a", T, m, sizeof m); trun(&j, 50); hv_inject_release_all(&j);
      EXPECT(keys_balanced(ev), "hold: release_all (shutdown) releases a held key");
      hv_inject_command(&j, "keydown b", T, m, sizeof m); trun(&j, 50); int before = count("K"); hv_inject_device_reset(&j); trun(&j, 50);
      EXPECT(count("K") == before && j.released_on_reset == 1 && j.hold_key[0] == 0, "hold: USB reset forgets the held key without sending anything (the guest sees none)");
      /* the stuck-key guard */
      hv_inject_command(&j, "keydown c", T, m, sizeof m); trun(&j, HV_INJECT_HELD_MAX_MS - 1000); EXPECT(count("K46^") == 0, "stuck-key guard: still held before the limit");
      hv_inject_command(&j, "display 1920 1080", T, m, sizeof m);   /* any command = the sender is alive */
      trun(&j, HV_INJECT_HELD_MAX_MS - 1000); EXPECT(count("K46^") == 0, "stuck-key guard: a command resets the timer");
      trun(&j, 2500); EXPECT(count("K46^") == 1 && j.hold_guard_released == 1 && strstr(lg, "stuck-key guard"), "stuck-key guard: released after %d ms without any command", HV_INJECT_HELD_MAX_MS);
      /* left / right modifiers are different keys: releasing one side must not release the other (USB report: a bit per side) */
      { static const struct { const char *l, *r; int lc, rc; } side[] = { {"lshift","rshift",42,54}, {"lctrl","rctrl",29,97}, {"lalt","ralt",56,100}, {"lcmd","rcmd",125,126} };
        for (int k = 0; k < 4; k++) {
          char kd[24], ku[24], tag[24];
          tapfresh(&j, 0, 1);
          snprintf(kd, sizeof kd, "keydown %s", side[k].l); hv_inject_command(&j, kd, T, m, sizeof m);
          snprintf(kd, sizeof kd, "keydown %s", side[k].r); hv_inject_command(&j, kd, T, m, sizeof m); trun(&j, 50);
          snprintf(ku, sizeof ku, "keyup %s", side[k].l); hv_inject_command(&j, ku, T, m, sizeof m); trun(&j, 50);
          snprintf(tag, sizeof tag, "K%d^", side[k].lc); int left_up = count(tag);
          snprintf(tag, sizeof tag, "K%d^", side[k].rc); int right_up = count(tag);
          EXPECT(left_up == 1 && right_up == 0 && j.hold_key[0] == 0 && j.hold_key[1] == side[k].rc, "side modifiers: keyup %s releases only %s, %s stays held", side[k].l, side[k].l, side[k].r);
          snprintf(ku, sizeof ku, "keyup %s", side[k].r); hv_inject_command(&j, ku, T, m, sizeof m); trun(&j, 50);
          EXPECT(count(tag) == 1 && keys_balanced(ev), "side modifiers: keyup %s releases it, both sides balanced", side[k].r);
        }
        EXPECT(hv_inject_key_code("shift") == 42 && hv_inject_key_code("ctrl") == 29 && hv_inject_key_code("alt") == 56 && hv_inject_key_code("cmd") == 125, "the generic names are still the left keys");
      }
      EXPECT(hv_inject_command(&j, "keydown bogus", T, m, sizeof m) == -1 && hv_inject_command(&j, "keydown", T, m, sizeof m) == -1, "keydown with a bad / missing name is refused");
      /* a failing tap while another key is held: only the tap's own key is released (no cancel that would drop the held key) */
      tapfresh(&j, -1, 1); hv_inject_command(&j, "keydown shift", T, m, sizeof m); trun(&j, 20); hv_inject_command(&j, "key a", T, m, sizeof m); trun(&j, 300);
      EXPECT(ncancel == 0 && j.tap_recovered_up == 1 && count("K30^") == 1 && count("K42^") == 0, "hold + failing tap: the tap key gets a plain release, shift stays held, no cancel"); }
    /* keys of a rejected path stay rejected in tap mode */
    { tapfresh(&j, 0, 1); hv_inject_set_paths(&j, 0, "no USB keyboard", 1, NULL); EXPECT(hv_inject_command(&j, "keydown a", T, m, sizeof m) == -2 && hv_inject_command(&j, "keyup a", T, m, sizeof m) == -2, "no keyboard path: keydown / keyup answer REJECTED (-2) like key"); }

    /* ---- USB reset linkage ---- */
    { /* Hold + held button during a controller reset: forgotten, nothing sent, logged ONCE, the next ticks are quiet */
      rgfresh(&j, 0, 1); hv_inject_command(&j, "keydown shift", T, m, sizeof m); hv_inject_command(&j, "keydown ctrl", T, m, sizeof m); hv_inject_command(&j, "down 100 100", T, m, sizeof m); trun(&j, 3000);
      int before = count("K") + count("B");
      EXPECT(j.hold_key[0] && j.hold_key[1] && j.held_btn == 1 && j.resets_seen == 0, "reset: setup, two held keys and the held button, no reset seen (baseline generation is not a reset)");
      rg++; trun(&j, 100);
      EXPECT(count("K") + count("B") == before && !j.hold_key[0] && !j.hold_key[1] && !j.held_btn && j.released_on_reset == 3 && j.resets_seen == 1 && ncancel == 0, "reset: Hold keys + button dropped WITHOUT sending UP (events %d -> %d), released_on_reset=3, resets_seen=1, no cancel", before, count("K") + count("B"));
      { int n = 0; for (const char *q = lg; (q = strstr(q, "USB device reset")); q++) n++; EXPECT(n == 1, "reset: logged exactly once (%d line) although many ticks followed", n); }
      /* two resets between two ticks = one forget, both generations counted */
      hv_inject_command(&j, "keydown a", T, m, sizeof m); trun(&j, 20); rg += 2; trun(&j, 20);
      EXPECT(j.resets_seen == 3 && !j.hold_key[0] && j.released_on_reset == 4, "reset: two resets between ticks = one forget (released_on_reset 4), resets_seen counts both generations (3)");
      /* reconnect: the guest configured again, normal Hold works again and keyup is balanced within the new epoch */
      hv_inject_command(&j, "keydown b", T, m, sizeof m); trun(&j, 50); hv_inject_command(&j, "keyup b", T, m, sizeof m); trun(&j, 50);
      EXPECT(count("K48v") == 1 && count("K48^") == 1 && j.hold_key[0] == 0 && j.resets_seen == 3, "reset: after the reset a new keydown/keyup works (reconnect), no further reset seen");
      /* a keyup after the reset for a key forgotten by it is a no-op and sends no stray UP */
      hv_inject_command(&j, "keydown c", T, m, sizeof m); trun(&j, 20); rg++; trun(&j, 20); int k1 = count("K"); hv_inject_command(&j, "keyup c", T, m, sizeof m); trun(&j, 20);
      EXPECT(count("K") == k1 && count("K46^") == 0, "reset: keyup of a key the reset already forgot sends no stray UP");
      /* abort after a reset: nothing left to release, nothing sent */
      hv_inject_command(&j, "keydown d", T, m, sizeof m); trun(&j, 20); rg++; trun(&j, 20); int k2 = count("K"); hv_inject_command(&j, "abort", T, m, sizeof m); trun(&j, 20);
      EXPECT(count("K") == k2 && !hv_inject_busy(&j), "reset: abort after a reset sends nothing (the held list is already empty)");
      /* abort BEFORE the next tick sees the reset: the UP goes out (harmless on the fresh controller), then the tick sees the new generation with nothing held */
      hv_inject_command(&j, "keydown e", T, m, sizeof m); trun(&j, 20); rg++; hv_inject_command(&j, "abort", T, m, sizeof m); trun(&j, 20);
      EXPECT(count("K18^") == 1 && j.hold_key[0] == 0 && !hv_inject_busy(&j), "reset: abort racing the reset (before the poll) releases once; the later poll finds nothing held (benign extra UP on the new controller)"); }
    { /* tap in flight during a reset: DOWN sent, never delivered (the reset discarded it) */
      rgfresh(&j, -1, 1); hv_inject_command(&j, "key enter", T, m, sizeof m); trun(&j, 30);
      EXPECT(j.active && j.phase == 5 && count("K28v") == 1, "tap/reset: setup, DOWN sent and waiting for its report");
      rg++; trun(&j, 20);
      EXPECT(!hv_inject_busy(&j) && j.tap_reset_cancelled == 1 && ncancel == 0 && count("K28^") == 0 && j.tap_undelivered == 0 && j.released_on_reset == 0 && strstr(lg, "tap in flight is cancelled"), "tap/reset: tap cancelled by the reset (counted tap_reset_cancelled=1), no UP, no cancel call, not counted as a delivery failure, injector free");
      trun(&j, 400); EXPECT(j.tap_undelivered == 0 && j.tap_recovered_cancel == 0 && ncancel == 0, "tap/reset: the old 100 ms detector does not fire afterwards");
      klag = 0; hv_inject_command(&j, "key tab", T, m, sizeof m); trun(&j, 300);
      EXPECT(j.tap_ok == 1 && count("K15v") == 1 && count("K15^") == 1, "tap/reset: reconnect, the next tap is a normal delivered tap"); }
    { /* tap in flight in HOLD mode: held shift is forgotten too, the tap does not send its UP afterwards */
      rgfresh(&j, -1, 1); hv_inject_command(&j, "keydown shift", T, m, sizeof m); trun(&j, 20); hv_inject_command(&j, "key a", T, m, sizeof m); trun(&j, 30); int b4 = count("K");
      rg++; trun(&j, 400);
      EXPECT(count("K") == b4 && j.tap_reset_cancelled == 1 && j.released_on_reset == 1 && !hv_inject_busy(&j) && ncancel == 0, "hold+tap/reset: shift forgotten, tap cancelled, no UP of either key sent"); }
    { /* default behaviour: no tap mode, no reset hook -> exactly as before; hook present but default mode: an idle reset sends nothing */
      fresh(&j); hv_inject_command(&j, "key enter", T, m, sizeof m); run(&j, 1, 200);
      EXPECT(!strncmp(ev, "K28v@", 5) && strstr(ev, ";K28^@") && count("K") == 2 && j.reset_gen == NULL && j.resets_seen == 0, "default: no tap, no hooks: key enter = down 40 ms up (unchanged), reset polling inactive");
      fresh(&j); rg = 9; hv_inject_set_reset_gen(&j, rgh, NULL); hv_inject_command(&j, "key enter", T, m, sizeof m); run(&j, 1, 200); rg++; run(&j, 1, 100);
      EXPECT(count("K") == 2 && keys_balanced(ev) && j.resets_seen == 1 && j.released_on_reset == 0 && j.tap == 0, "default: with the hook (runner wiring) but no G7_INJECT_TAP, a normal key still balances and an idle reset sends nothing");
      fresh(&j); rg = 9; hv_inject_set_reset_gen(&j, rgh, NULL); hv_inject_command(&j, "key enter", T, m, sizeof m); run(&j, 1, 20); rg++; run(&j, 1, 200);
      EXPECT(count("K28v") == 1 && count("K28^") == 0 && !hv_inject_busy(&j), "default: a fixed-timing key in flight during a reset is dropped without UP (the reset released it on the guest side; not a stuck key)");
      fresh(&j); hv_inject_set_reset_gen(&j, NULL, NULL); hv_inject_command(&j, "click 960 397", T, m, sizeof m); run(&j, 1, 3000); EXPECT(count("B0v") == 1 && count("B0^") == 1, "default: click unchanged with the hook cleared again"); }
    /* ---- runner exit: bounded wait for the UP reports ---- */
    { /* delivered at once (guest consumes) */
      rgfresh(&j, 0, 1); hv_inject_set_key_delivery(&j, hq, hd2, hc, NULL); hv_inject_command(&j, "keydown shift", T, m, sizeof m); trun(&j, 20); hd_deliver_at = 3; kd = 0;
      int64_t t0 = wall_ms(); int r = hv_inject_release_all_wait(&j, HV_INJECT_RELEASE_WAIT_MS); int64_t dt = wall_ms() - t0;
      EXPECT(r == 1 && j.exit_released_delivered == 1 && j.exit_released_abandoned == 0 && count("K42^") == 1 && dt < 100 && strstr(lg, "delivered to the guest buffer"), "exit: UP delivered -> returns 1 after %lld ms, counted delivered, logged", (long long)dt); }
    { /* never delivered: waits at most the bound (200 ms), abandons, counts */
      rgfresh(&j, 0, 1); hv_inject_set_key_delivery(&j, hq, hd2, hc, NULL); hv_inject_command(&j, "keydown shift", T, m, sizeof m); trun(&j, 20); hd_deliver_at = 0;
      int64_t t0 = wall_ms(); int r = hv_inject_release_all_wait(&j, HV_INJECT_RELEASE_WAIT_MS); int64_t dt = wall_ms() - t0;
      EXPECT(r == 0 && j.exit_released_abandoned == 1 && j.exit_released_delivered == 0 && count("K42^") == 1 && dt >= 190 && dt < 400 && strstr(lg, "ABANDONED"), "exit: never delivered -> abandoned after %lld ms (bound %d), UP still sent once, counted, logged", (long long)dt, HV_INJECT_RELEASE_WAIT_MS);
      /* a request for more than the constant is clamped; 0 = no wait */
      rgfresh(&j, 0, 1); hv_inject_set_key_delivery(&j, hq, hd2, hc, NULL); hv_inject_command(&j, "keydown shift", T, m, sizeof m); trun(&j, 20);
      t0 = wall_ms(); hv_inject_release_all_wait(&j, 60000); dt = wall_ms() - t0; EXPECT(dt < 400 && j.exit_released_abandoned == 1, "exit: a request of 60000 ms is clamped to the constant (took %lld ms)", (long long)dt);
      rgfresh(&j, 0, 1); hv_inject_set_key_delivery(&j, hq, hd2, hc, NULL); hv_inject_command(&j, "keydown shift", T, m, sizeof m); trun(&j, 20);
      t0 = wall_ms(); hv_inject_release_all_wait(&j, 0); dt = wall_ms() - t0; EXPECT(dt < 50 && j.exit_released_abandoned == 1 && count("K42^") == 1, "exit: max_wait 0 sends the UP and does not wait (%lld ms), counted abandoned", (long long)dt); }
    { /* a controller reset during the wait: the queued reports are gone, stop waiting at once */
      rgfresh(&j, 0, 1); hv_inject_set_key_delivery(&j, hq, hd2, hc, NULL); hv_inject_command(&j, "keydown shift", T, m, sizeof m); trun(&j, 20); hd_bump_at = 4;
      int64_t t0 = wall_ms(); int r = hv_inject_release_all_wait(&j, HV_INJECT_RELEASE_WAIT_MS); int64_t dt = wall_ms() - t0;
      EXPECT(r == 0 && j.exit_released_abandoned == 1 && dt < 100, "exit: controller reset during the wait -> abandoned at once (%lld ms), not the full bound", (long long)dt); }
    { /* nothing held: nothing sent, no wait; no hooks: sent, unknown, no wait; reset before exit: nothing to release */
      rgfresh(&j, 0, 1); int64_t t0 = wall_ms(); int r = hv_inject_release_all_wait(&j, HV_INJECT_RELEASE_WAIT_MS); EXPECT(r == -1 && wall_ms() - t0 < 50 && count("K") == 0 && j.exit_released_abandoned == 0 && j.exit_released_delivered == 0, "exit: nothing held -> no report, no wait, no counter");
      tapfresh(&j, 0, 0); hv_inject_command(&j, "keydown a", T, m, sizeof m); trun(&j, 20); t0 = wall_ms(); r = hv_inject_release_all_wait(&j, HV_INJECT_RELEASE_WAIT_MS);
      EXPECT(r == -1 && wall_ms() - t0 < 50 && j.exit_released_unknown == 1 && count("K30^") == 1 && strstr(lg, "delivery unknown"), "exit: no hooks -> UP sent, outcome unknown, counted, no wait");
      rgfresh(&j, 0, 1); hv_inject_set_key_delivery(&j, hq, hd2, hc, NULL); hv_inject_command(&j, "keydown a", T, m, sizeof m); trun(&j, 20); int k0 = count("K"); rg++;
      t0 = wall_ms(); r = hv_inject_release_all_wait(&j, HV_INJECT_RELEASE_WAIT_MS); EXPECT(r == -1 && wall_ms() - t0 < 50 && count("K") == k0 && j.released_on_reset == 1, "exit: a reset the tick had not seen yet is applied first: held list forgotten, no UP, no wait");
      /* plain release_all never waits and keeps its old behaviour */
      rgfresh(&j, 0, 1); hv_inject_command(&j, "keydown a", T, m, sizeof m); trun(&j, 20); t0 = wall_ms(); hv_inject_release_all(&j); EXPECT(wall_ms() - t0 < 50 && count("K30^") == 1, "exit: hv_inject_release_all (old API) unchanged, no wait"); }

    /* ======== queue policy (per-job log, freeze detection on the absolute path, queue-full merge, stale clicks) ======== */
    {   HvInputSink sa = {k, mv, bt, NULL, NULL, ab}; char big[96];
        /* helper state: the click target of each B0v = the A( ) report before it */
        #define CLICK_TARGETS(out, n) do { n = 0; int lx_ = -1, ly_ = -1; for (const char *p_ = ev; *p_; p_++) { if (p_ != ev && p_[-1] != ';') continue; if (*p_ == 'A') sscanf(p_, "A(%d,%d", &lx_, &ly_); else if (*p_ == 'B' && p_[2] == 'v' && n < 64) { out[n][0] = lx_; out[n][1] = ly_; n++; } } } while (0)
        /* 1. NORMAL guest: identical events and timing with the policies on (default) and all off; the only difference is the added JOB lines */
        char ev_on[32768], ev_off[32768]; int n_jobs_on = 0;
        for (int pass = 0; pass < 2; pass++) {
            fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; ab_lag = 0; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m);
            if (pass) hv_inject_set_policy(&j, 0, 0, 0, 0);
            gx = gy = 10;
            hv_inject_command(&j, "move 100 100", T, m, sizeof m); run(&j, 1, 200); hv_inject_command(&j, "click 200 150", T, m, sizeof m); run(&j, 1, 300); hv_inject_command(&j, "dclick 300 250", T, m, sizeof m); run(&j, 1, 600);
            hv_inject_command(&j, "key enter", T, m, sizeof m); run(&j, 1, 200); hv_inject_command(&j, "down 50 60", T, m, sizeof m); run(&j, 1, 100); hv_inject_command(&j, "move 70 80", T, m, sizeof m); run(&j, 1, 100); hv_inject_command(&j, "up", T, m, sizeof m); run(&j, 1, 200);
            ab_lag = 2; hv_inject_command(&j, "click 400 300", T, m, sizeof m); run(&j, 1, 1500); ab_lag = 0;   /* a slow guest that does answer after 2 swallowed reports: 2 re-sends, never "frozen" */
            snprintf(pass ? ev_off : ev_on, 32768, "%s", ev);
            if (!pass) { n_jobs_on = j.job_lines > 0; EXPECT(!strstr(lg, "FROZEN") && j.frozen_jobs == 0 && j.merged_moves == 0 && j.dropped_moves == 0, "policy: normal guest: nothing frozen, merged or dropped"); }
        }
        EXPECT(!strcmp(ev_on, ev_off) && ev_on[0], "policy: normal and slow-but-alive guest: the event sequence AND every event time are identical with all policies on and off: %s", ev_on);
        EXPECT(n_jobs_on, "policy: the default has per-job lines");
        /* 2. the JOB line of a normal click */
        fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; ab_lag = 0; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); gx = gy = 10;
        hv_inject_command(&j, "click 400 300", T, m, sizeof m); run(&j, 1, 400);
        { const char *jl = strstr(lg, "JOB id="); EXPECT(jl && strstr(jl, "kind=click") && strstr(jl, "q_ms=1000 start_ms=1000") && strstr(jl, "down_ms=1020 up_ms=1080") && strstr(jl, "resends=0 end=exact depth=0") && strstr(jl, "fb=400,300 target=400,300"), "JOB line of a normal click: ids, times, resends, exact, depth, feedback: %s", jl ? jl : "(none)"); }
        /* 3. FROZEN feedback (the real run: pointer word fixed): 10 taps (move + click) every 100 ms. Default: nothing refused, all 10 clicks delivered in order; policy off: the queue saturates */
        for (int pass = 0; pass < 2; pass++) {
            fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); gx = gy = 10; ab_lag = 1000000;
            if (pass) hv_inject_set_policy(&j, 0, 0, 0, 600);
            int rej = 0, t_last = 0;
            for (int i = 0; i < 10; i++) {
                snprintf(big, sizeof big, "move %d %d", 100 + i * 10, 200); if (hv_inject_command(&j, big, T, m, sizeof m) != 0) rej++;
                snprintf(big, sizeof big, "click %d %d", 100 + i * 10, 200); if (hv_inject_command(&j, big, T, m, sizeof m) != 0) rej++;
                run(&j, 1, 100);
            }
            int64_t t0 = T; while (hv_inject_busy(&j) && T - t0 < 60000) { hv_inject_tick(&j, 1, gx, gy, T); T += 5; } t_last = (int)(T - t0);
            int tg[64][2], nt; CLICK_TARGETS(tg, nt); int ordered = 1; for (int i = 1; i < nt; i++) if (tg[i][0] <= tg[i - 1][0]) ordered = 0;
            if (!pass) {
                EXPECT(rej == 0 && j.refused_full == 0 && nt == 10 && ordered && tg[0][0] == 100 && tg[9][0] == 190 && count("B0v") == count("B0^") && btn_alt_ok(ev) && pos_btn_order_ok(ev) && !hv_inject_busy(&j),
                       "frozen feedback, default: 10 taps all accepted (%d refused), 10 clicks in order, down/up paired, queue drained %d ms after the last tap", rej, t_last);
                EXPECT(j.frozen_jobs >= 10 && strstr(lg, "end=frozen") && strstr(lg, "FROZEN at 10,10") && j.fz_carry == 1, "frozen feedback, default: jobs end as frozen and the log says so (frozen_jobs=%llu)", (unsigned long long)j.frozen_jobs);
                EXPECT(t_last < 3000, "frozen feedback, default: the burst is done %d ms after the last tap (old behaviour: about 2.6 s per job)", t_last);
            } else {
                EXPECT(rej > 0 && j.refused_full > 0 && nt < 10, "frozen feedback, policies OFF (the old behaviour): the queue saturates: %d refused, only %d of 10 clicks delivered", rej, nt);
            }
        }
        /* 4. a guest that lags but is ALIVE (feedback changes between checks to other wrong places) is never called frozen */
        fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); gx = gy = 10; ab_lag = 1000000;
        hv_inject_command(&j, "click 400 300", T, m, sizeof m);
        for (int i = 0; i < 700; i++) { gx = 10 + (int)(T / 20) % 50; hv_inject_tick(&j, 1, gx, gy, T); T += 5; }
        EXPECT(j.frozen_jobs == 0 && !strstr(lg, "FROZEN") && count("B0v") == 1 && j.abs_mismatch == 1 && strstr(lg, "end=timeout"), "moving wrong feedback is not frozen: waited the full deadline, one click, end=timeout");
        /* 5. freeze needs the SAME coordinate: a feedback that moves once restarts the count (4 same, 1 different, then agrees) */
        /* 6. freeze remembered across jobs is dropped when the feedback changes */
        fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); gx = gy = 10; ab_lag = 1000000;
        hv_inject_command(&j, "click 400 300", T, m, sizeof m); run(&j, 1, 1500);
        EXPECT(j.fz_carry == 1 && count("B0v") == 1 && j.abs_resent == 4 && evt("B0v") == 1620, "freeze after exactly %d same-place checks (4 re-sends): %s", HV_INJECT_ABS_FREEZE_N, ev);
        hv_inject_tick(&j, 1, 77, 88, T); EXPECT(j.fz_carry == 0, "the remembered freeze ends when the guest pointer moves");
        /* 7. strict mode keeps its meaning: no click without arrival, frozen or not */
        fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); hv_inject_command(&j, "strict on", T, m, sizeof m); gx = gy = 10; ab_lag = 1000000;
        hv_inject_command(&j, "click 400 300", T, m, sizeof m); run(&j, 1, 4000);
        EXPECT(count("B0v") == 0 && j.strict_skipped == 1 && j.frozen_jobs == 0 && strstr(lg, "end=strict-skipped"), "strict + frozen feedback: still no click, ended as strict-skipped");
        /* 8. QUEUE FULL, merge ON: a long job blocks (frozen detection off, 2.5 s); clicks and moves alternate; clicks are not refused while an older move can go */
        for (int pass = 0; pass < 2; pass++) {
            fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); gx = gy = 10; ab_lag = 1000000;
            hv_inject_set_policy(&j, 0, pass == 0, 0, 600);
            hv_inject_command(&j, "click 500 500", T, m, sizeof m); run(&j, 1, 50);   /* the blocker */
            int ca = 0, cr = 0;
            for (int i = 0; i < 12; i++) {
                snprintf(big, sizeof big, "move %d %d", 100 + i, 100); hv_inject_command(&j, big, T, m, sizeof m);
                snprintf(big, sizeof big, "click %d %d", 100 + i, 100); if (hv_inject_command(&j, big, T, m, sizeof m) == 0) ca++; else cr++;
            }
            int qd = j.qtail - j.qhead;
            if (pass == 0) EXPECT(ca == 12 && cr == 0 && j.refused_full == 0 && j.dropped_moves > 0 && qd <= HV_INJECT_QUEUE, "queue full, merge ON: all 12 clicks accepted (%d refused), %llu older moves dropped, depth %d", cr, (unsigned long long)j.dropped_moves, qd);
            else EXPECT(cr > 0 && j.refused_full > 0, "queue full, merge OFF (old): clicks are refused whole (%d refused)", cr);
            ab_lag = 0; { int64_t t0 = T; while (hv_inject_busy(&j) && T - t0 < 90000) { hv_inject_tick(&j, 1, gx, gy, T); T += 5; } }
            int tg[64][2], nt; CLICK_TARGETS(tg, nt); int ordered = 1; for (int i = 2; i < nt; i++) if (tg[i][0] <= tg[i - 1][0]) ordered = 0;
            EXPECT(ordered && count("B0v") == count("B0^") && btn_alt_ok(ev) && pos_btn_order_ok(ev) && !j.held_btn && j.btn_down == j.btn_up, "queue full %s: clicks run in the order given, every DOWN has its UP right after (%d clicks sent)", pass ? "merge OFF" : "merge ON", nt);
        }
        /* 9. a down...up pair is never split: down queued, then a flood of moves (merge) and keys, then up: exactly one DOWN then one UP, in that order, the held state ends clean */
        fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); gx = gy = 10; ab_lag = 1000000;
        hv_inject_command(&j, "click 500 500", T, m, sizeof m); run(&j, 1, 50); hv_inject_command(&j, "down 300 200", T, m, sizeof m);
        for (int i = 0; i < 40; i++) { snprintf(big, sizeof big, "move %d %d", 300 + i, 200); hv_inject_command(&j, big, T, m, sizeof m); if (i % 4 == 0) hv_inject_command(&j, "key tab", T, m, sizeof m); }
        hv_inject_command(&j, "up", T, m, sizeof m); ab_lag = 0; { int64_t t0 = T; while (hv_inject_busy(&j) && T - t0 < 90000) { hv_inject_tick(&j, 1, gx, gy, T); T += 5; } }
        EXPECT(count("B0v") == 2 && count("B0^") == 2 && btn_alt_ok(ev) && !j.held_btn && keys_balanced(ev) && j.btn_down == j.btn_up, "down ... flood ... up: the button pair is intact (2 DOWN incl. the blocker click, 2 UP, alternating), keys balanced");
        /* 10. only moves can be dropped: a full queue of clicks still refuses (nothing older to drop) and a MOVE then is dropped, not refused */
        fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); gx = gy = 10; ab_lag = 1000000; hv_inject_set_policy(&j, 0, 1, 0, 600);
        hv_inject_command(&j, "click 500 500", T, m, sizeof m); run(&j, 1, 50); for (int i = 0; i < HV_INJECT_QUEUE; i++) { snprintf(big, sizeof big, "click %d 9", 300 + i); hv_inject_command(&j, big, T, m, sizeof m); }
        EXPECT(hv_inject_command(&j, "click 99 9", T, m, sizeof m) == -1 && j.refused_full == 1, "queue full of clicks only: a further click is still refused whole (merge never drops a click)");
        EXPECT(hv_inject_command(&j, "move 99 9", T, m, sizeof m) == 0 && j.dropped_moves == 1 && j.qtail - j.qhead == HV_INJECT_QUEUE, "queue full of clicks only: a move is dropped (answered, not refused), the clicks keep their places");
        /* 11. STALE clicks (default OFF): with a limit a click that waited too long is not executed and logged; without it it runs */
        for (int pass = 0; pass < 2; pass++) {
            fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); gx = gy = 10; ab_lag = 1000000;
            hv_inject_set_policy(&j, 0, 1, pass == 0 ? 1000 : 0, 600);
            hv_inject_command(&j, "click 500 500", T, m, sizeof m); hv_inject_command(&j, "click 600 600", T, m, sizeof m); hv_inject_command(&j, "click 700 700", T, m, sizeof m); ab_lag = 1000000; run(&j, 1, 12000);
            if (pass == 0) EXPECT(count("B0v") == 1 && j.stale_dropped == 2 && strstr(lg, "end=stale") && strstr(lg, "STALE:") && !hv_inject_busy(&j), "stale limit 1000 ms: the click that ran kept its turn, the two that waited > 1 s were NOT executed and logged (stale_dropped=%llu)", (unsigned long long)j.stale_dropped);
            else EXPECT(count("B0v") == 3 && j.stale_dropped == 0, "stale limit off (default): all 3 clicks run, however long they waited");
        }
        fresh(&j); EXPECT(j.stale_ms == 0 && j.freeze_n == HV_INJECT_ABS_FREEZE_N && j.queue_merge == 1, "defaults: stale OFF, freeze %d, merge ON", HV_INJECT_ABS_FREEZE_N);
        /* 12. log flood control: 300 clean moves = no detail line, summaries only; a capped number of detail lines for many timeouts */
        fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; ab_lag = 0; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); gx = gy = 10;
        for (int i = 0; i < 300; i++) { snprintf(big, sizeof big, "move %d %d", 100 + (i % 500), 100); hv_inject_command(&j, big, T, m, sizeof m); run(&j, 1, 60); }
        EXPECT(j.job_lines == 0 && j.jobsum_lines >= 3 && strstr(lg, "JOBSUM exact=") && !strstr(lg, "JOB id="), "300 clean moves: no per-job line, %llu JOBSUM lines", (unsigned long long)j.jobsum_lines);
        fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); gx = gy = 10; hv_inject_set_policy(&j, 0, 1, 0, 20);
        for (int i = 0; i < 40; i++) { ab_lag = 1000000; snprintf(big, sizeof big, "key tab"); hv_inject_command(&j, big, T, m, sizeof m); run(&j, 1, 120); }
        EXPECT(j.job_lines == 20 && strstr(lg, "JOB-LOG: 20 detailed job lines") && !strstr(strstr(lg, "JOB-LOG:") + 1, "JOB-LOG:"), "detail lines stop at the cap (%llu), once noted", (unsigned long long)j.job_lines);
        /* 13. refused and aborted jobs get their JOB line */
        fresh(&j); hv_inject_init(&j, &sa, lgf, NULL); nmv = 0; abs_present = 1; hv_inject_command(&j, "display 1920 1080", T, m, sizeof m); gx = gy = 10; ab_lag = 1000000; hv_inject_set_policy(&j, 0, 0, 0, 600);
        for (int i = 0; i < 20; i++) { hv_inject_command(&j, "click 500 500", T, m, sizeof m); }
        run(&j, 1, 30);
        EXPECT(strstr(lg, "kind=click") && strstr(lg, "end=refused") && j.refused_full >= 3, "a refused click has its JOB line (end=refused)");
        hv_inject_command(&j, "abort", T, m, sizeof m); EXPECT(strstr(lg, "end=aborted") && strstr(lg, "end=dropped") && !hv_inject_busy(&j), "abort: the running job ends as aborted, the queued ones as dropped");
        #undef CLICK_TARGETS
    }
    printf("%s test_input_inject\n", bad ? "FAIL" : "PASS");
    return bad ? 1 : 0;
}

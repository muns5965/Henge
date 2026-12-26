/* INPUT-002: separate button commands (down / up / keydown / keyup) against a FULL queue in host/input_inject.c. No VM; a recorder stands where the machine would be.
   Two kinds of cases:
     CHECK  behaviour that holds today: a failure is a regression, exit 1.
     GAP    behaviour recorded as wrong today (a release is lost: the key or button stays down in the guest). exit 0 while it is as recorded, GAP_STRICT=1: exit 1 while a gap exists.
   "Stuck" is judged from the events the sink really got, after every queued job ran, BEFORE the 20 s stuck guard may act. Host result only; nothing here shows that a device run ever reached these states. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../host/input_inject.h"
static int bad, gaps; static int64_t T; static int kdn[256], bdn, nk, nb, viol;
static void k(uint16_t c, int d) { if (c > 255) return; if (d && kdn[c]) viol++; if (!d && !kdn[c]) viol++; kdn[c] = d; nk++; }
static void mv(int dx, int dy) { (void)dx; (void)dy; }
static void bt(int b, int d) { (void)b; if (d == bdn) viol++; bdn = d; nb++; }
static int gx, gy; static int ab(int x, int y, int w, int h) { (void)w; (void)h; gx = x; gy = y; return 1; }
static void lgf(void *c, const char *l) { (void)c; if (getenv("SAT_LOG")) printf("    | %s\n", l); }
static void fresh(HvInject *j) { HvInputSink s; memset(&s, 0, sizeof s); s.key = k; s.mouse_move = mv; s.mouse_button = bt; s.mouse_abs = ab; hv_inject_init(j, &s, lgf, NULL); memset(kdn, 0, sizeof kdn); bdn = nk = nb = viol = 0; T = 1000; gx = gy = 10; }
static int cmd(HvInject *j, const char *l) { char m[128]; return hv_inject_command(j, l, T, m, sizeof m); }
static void tick(HvInject *j, int n) { while (n-- > 0) { hv_inject_tick(j, 1, gx, gy, T); T += 5; } }
static void drain(HvInject *j) { for (int i = 0; i < 3600 && hv_inject_busy(j); i++) tick(j, 1); }   /* < 18 s: below HV_INJECT_HELD_MAX_MS */
static int depth(const HvInject *j) { return j->qtail - j->qhead; }
static void fill(HvInject *j, const char *l) { while (depth(j) < HV_INJECT_QUEUE) if (cmd(j, l)) break; }
static int keys(void) { int n = 0; for (int i = 0; i < 256; i++) n += kdn[i]; return n; }
#define CHECK(c, ...) do { int o = !!(c); printf("%s ", o ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!o) bad++; } while (0)
#define GAP(stuck, ...) do { int o = !!(stuck); printf("RESULT %s ", o ? "DEMONSTRATED GAP" : "PASS (no gap)"); printf(__VA_ARGS__); printf("\n"); gaps += o; } while (0)

int main(void) {
    HvInject j;
    /* ---- holds today ---- */
    fresh(&j); cmd(&j, "keydown shift"); tick(&j, 4); fill(&j, "key a"); CHECK(kdn[42] && cmd(&j, "keyup shift") == 0 && !kdn[42], "C1 held key + full queue: keyup accepted, released at once"); drain(&j); CHECK(!keys() && !viol, "C1 nothing held after the queue ran");
    fresh(&j); cmd(&j, "down 50 50"); tick(&j, 40); fill(&j, "key a"); CHECK(bdn && cmd(&j, "up") == 0 && !bdn, "C2 held button + full queue: up accepted, released at once"); drain(&j); CHECK(!keys() && !bdn && !viol, "C2 nothing held after the queue ran");
    fresh(&j); cmd(&j, "down 50 50"); fill(&j, "key a"); CHECK(cmd(&j, "up") == 0, "C3 waiting down + full queue: up accepted"); drain(&j); CHECK(!bdn && nb == 0, "C3 the waiting down is cancelled, the button is never pressed");
    fresh(&j); fill(&j, "key a"); CHECK(cmd(&j, "down 5 5") == -1 && cmd(&j, "keydown b") == -1 && cmd(&j, "up") == 0 && cmd(&j, "keyup b") == 0, "C4 refused down/keydown, their releases are still accepted"); drain(&j); CHECK(!keys() && !bdn && nb == 0 && !kdn[48] && !viol, "C4 nothing held");
    fresh(&j); fill(&j, "click 5 5"); j.q[(j.qhead + 3) % HV_INJECT_QUEUE].kind = 3; /* a waiting move (J_MOVE) */ CHECK(cmd(&j, "keydown shift") == 0 && depth(&j) == HV_INJECT_QUEUE, "C5 clicks + one move, full: the move gives way to keydown"); 
    /* ---- recorded gaps ---- */
    int g5 = cmd(&j, "keyup shift"); drain(&j); GAP(g5 == 0 && kdn[42], "G1 keydown took a dropped move's place in a full queue, keyup follows: shift stays DOWN");
    fresh(&j); cmd(&j, "key b"); tick(&j, 1); cmd(&j, "keydown shift"); fill(&j, "key a"); int r = cmd(&j, "keyup shift"); drain(&j); GAP(r == 0 && kdn[42], "G2 waiting keydown + full queue + keyup: keyup answered done, the keydown runs afterwards, shift stays DOWN");
    { int before = kdn[42]; for (int i = 0; i < 30 && kdn[42]; i++) { cmd(&j, "key a"); tick(&j, 200); } GAP(before && kdn[42], "G2b 30 s of ordinary key commands later shift is still DOWN (every command restarts the 20 s guard)"); }
    { int was = kdn[42]; tick(&j, 4200); CHECK(!kdn[42], "C6 the guard releases it after 20 s without any command (was held: %d)", was); }
    fresh(&j); cmd(&j, "key b"); tick(&j, 1); cmd(&j, "keydown shift"); cmd(&j, "keydown ctrl"); fill(&j, "key a"); r = cmd(&j, "keyup all"); drain(&j); GAP(r == 0 && keys(), "G3 the same with \"keyup all\" (sent when the window loses focus): %d key(s) stay DOWN", keys());
    fresh(&j); cmd(&j, "keydown shift"); tick(&j, 4); cmd(&j, "key b"); tick(&j, 1); cmd(&j, "keyup shift"); cmd(&j, "keydown shift"); fill(&j, "key a"); r = cmd(&j, "keyup shift"); drain(&j); GAP(r == 0 && kdn[42], "G4 held key, waiting keyup+keydown, full queue, keyup: the second press stays DOWN");
    fresh(&j); cmd(&j, "down 50 50"); tick(&j, 40); cmd(&j, "key b"); tick(&j, 1); cmd(&j, "up"); cmd(&j, "down 60 60"); fill(&j, "key a"); r = cmd(&j, "up"); drain(&j); GAP(r == 0 && bdn, "G5 held button, waiting up+down, full queue, up: the second press stays DOWN");
    /* ---- random mix, with and without queue_merge: every press gets its release, then the queue runs empty ---- */
    for (int merge = 1; merge >= 0; merge--) {
        int seqs = 4000, sk = 0, sb = 0, badseq = 0, full = 0; srand(20261226);
        for (int s = 0; s < seqs; s++) {
            fresh(&j); hv_inject_set_policy(&j, 5, merge, 0, 0); int hk[3] = {0}, hb = 0; const char *kn[3] = {"shift", "ctrl", "tab"};
            for (int i = 0; i < 90; i++) {
                char c[48]; int q = rand() % 12;
                if (q < 3) { snprintf(c, sizeof c, "%s %s", hk[q] ? "keyup" : "keydown", kn[q]); hk[q] ^= 1; }
                else if (q < 5) { if (hb) snprintf(c, sizeof c, "up"); else snprintf(c, sizeof c, "down %d %d", rand() % 900, rand() % 900); hb ^= 1; }
                else if (q < 8) snprintf(c, sizeof c, "click %d %d", rand() % 900, rand() % 900);
                else if (q < 10) snprintf(c, sizeof c, "move %d %d", rand() % 900, rand() % 900);
                else snprintf(c, sizeof c, "key a");
                if (depth(&j) >= HV_INJECT_QUEUE) full++;
                cmd(&j, c); tick(&j, rand() % 4);
            }
            for (int q = 0; q < 3; q++) if (hk[q]) { char c[24]; snprintf(c, sizeof c, "keyup %s", kn[q]); cmd(&j, c); }
            if (hb) cmd(&j, "up");
            drain(&j); if (hv_inject_busy(&j)) badseq++; sk += keys() > 0; sb += bdn;
        }
        CHECK(!badseq && full > 0, "R%d every random sequence ran empty (%d commands met a full queue)", 2 - merge, full);
        GAP(sk || sb, "R%d merge %s: %d of %d random sequences end with a key DOWN, %d with the button DOWN although every press got a release command", 2 - merge, merge ? "ON" : "OFF", sk, seqs, sb);
    }
    const char *st = getenv("GAP_STRICT"); int strict = st && !strcmp(st, "1");
    printf("%s test_input_queue_sat: %d regression(s), %d recorded gap(s)%s\n", bad || (strict && gaps) ? "FAILED" : "OK", bad, gaps, gaps ? " (INPUT-002 open: host/input_inject.c unchanged)" : "");
    return bad || (strict && gaps);
}

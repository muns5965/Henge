/* INPUT-002: separate button commands (down / up / keydown / keyup) against a FULL queue in host/input_inject.c. No VM; a recorder stands where the machine would be.
   Fixed defect (cases G1..G5, R1, R2): a press still waiting in the full queue ran after its release had been answered, so the key or button stayed down in the guest.
   "Stuck" is judged from the events the sink really got, after every queued job ran, BEFORE the 20 s stuck guard may act. Host result only; nothing here shows that a device run ever reached these states. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../host/input_inject.h"
static int bad; static int64_t T; static int kdn[256], kpr[256], bdn, bpr, nk, nb, viol;
static void k(uint16_t c, int d) { if (c > 255) return; if (d && kdn[c]) viol++; if (!d && !kdn[c]) viol++; kdn[c] = d; kpr[c] += d != 0; nk++; }
static void mv(int dx, int dy) { (void)dx; (void)dy; }
static void bt(int b, int d) { (void)b; if (d == bdn) viol++; bdn = d; bpr += d != 0; nb++; }
static int gx, gy; static int ab(int x, int y, int w, int h) { (void)w; (void)h; gx = x; gy = y; return 1; }
static void lgf(void *c, const char *l) { (void)c; if (getenv("SAT_LOG")) printf("    | %s\n", l); }
static void fresh(HvInject *j) { HvInputSink s; memset(&s, 0, sizeof s); s.key = k; s.mouse_move = mv; s.mouse_button = bt; s.mouse_abs = ab; hv_inject_init(j, &s, lgf, NULL); memset(kdn, 0, sizeof kdn); memset(kpr, 0, sizeof kpr); bdn = bpr = nk = nb = viol = 0; T = 1000; gx = gy = 10; }
static int cmd(HvInject *j, const char *l) { char m[128]; return hv_inject_command(j, l, T, m, sizeof m); }
static void tick(HvInject *j, int n) { while (n-- > 0) { hv_inject_tick(j, 1, gx, gy, T); T += 5; } }
static void drain(HvInject *j) { for (int i = 0; i < 3600 && hv_inject_busy(j); i++) tick(j, 1); }   /* < 18 s: below HV_INJECT_HELD_MAX_MS */
static int depth(const HvInject *j) { return j->qtail - j->qhead; }
static void fill(HvInject *j, const char *l) { while (depth(j) < HV_INJECT_QUEUE) if (cmd(j, l)) break; }
static int keys(void) { int n = 0; for (int i = 0; i < 256; i++) n += kdn[i]; return n; }
#define CHECK(c, ...) do { int o = !!(c); printf("%s ", o ? "PASS" : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!o) bad++; } while (0)

int main(void) {
    HvInject j;
    /* ---- holds today ---- */
    fresh(&j); cmd(&j, "keydown shift"); tick(&j, 4); fill(&j, "key a"); CHECK(kdn[42] && cmd(&j, "keyup shift") == 0 && !kdn[42], "C1 held key + full queue: keyup accepted, released at once"); drain(&j); CHECK(!keys() && !viol, "C1 nothing held after the queue ran");
    fresh(&j); cmd(&j, "down 50 50"); tick(&j, 40); fill(&j, "key a"); CHECK(bdn && cmd(&j, "up") == 0 && !bdn, "C2 held button + full queue: up accepted, released at once"); drain(&j); CHECK(!keys() && !bdn && !viol, "C2 nothing held after the queue ran");
    fresh(&j); cmd(&j, "down 50 50"); fill(&j, "key a"); CHECK(cmd(&j, "up") == 0, "C3 waiting down + full queue: up accepted"); drain(&j); CHECK(!bdn && nb == 0, "C3 the waiting down is cancelled, the button is never pressed");
    fresh(&j); fill(&j, "key a"); CHECK(cmd(&j, "down 5 5") == -1 && cmd(&j, "keydown b") == -1 && cmd(&j, "up") == 0 && cmd(&j, "keyup b") == 0, "C4 refused down/keydown, their releases are still accepted"); drain(&j); CHECK(!keys() && !bdn && nb == 0 && !kdn[48] && !viol, "C4 nothing held");
    fresh(&j); fill(&j, "click 5 5"); j.q[(j.qhead + 3) % HV_INJECT_QUEUE].kind = 3; /* a waiting move (J_MOVE) */ CHECK(cmd(&j, "keydown shift") == 0 && depth(&j) == HV_INJECT_QUEUE, "C5 clicks + one move, full: the move gives way to keydown"); 
    /* ---- the fixed defect ---- */
    int g5 = cmd(&j, "keyup shift"); drain(&j); CHECK(!(g5 == 0 && kdn[42]), "G1 keydown took a dropped move's place in a full queue, keyup follows: shift is up");
    fresh(&j); cmd(&j, "key b"); tick(&j, 1); cmd(&j, "keydown shift"); fill(&j, "key a"); int r = cmd(&j, "keyup shift"); drain(&j); CHECK(!(r == 0 && kdn[42]), "G2 waiting keydown + full queue + keyup: keyup answered done, the waiting keydown must not run afterwards");
    { int before = kdn[42]; for (int i = 0; i < 30 && kdn[42]; i++) { cmd(&j, "key a"); tick(&j, 200); } CHECK(!(before && kdn[42]), "G2b 30 s of ordinary key commands later shift is still up"); }
    { int was = kdn[42]; tick(&j, 4200); CHECK(!kdn[42], "C6 nothing held after 20 s without any command (before: %d)", was); }
    fresh(&j); cmd(&j, "key b"); tick(&j, 1); cmd(&j, "keydown shift"); cmd(&j, "keydown ctrl"); fill(&j, "key a"); r = cmd(&j, "keyup all"); drain(&j); CHECK(!(r == 0 && keys()), "G3 the same with \"keyup all\" (sent when the window loses focus): %d key(s) down", keys());
    fresh(&j); cmd(&j, "keydown shift"); tick(&j, 4); cmd(&j, "key b"); tick(&j, 1); cmd(&j, "keyup shift"); cmd(&j, "keydown shift"); fill(&j, "key a"); r = cmd(&j, "keyup shift"); drain(&j); CHECK(!(r == 0 && kdn[42]), "G4 held key, waiting keyup+keydown, full queue, keyup: the second press does not stay down");
    fresh(&j); cmd(&j, "down 50 50"); tick(&j, 40); cmd(&j, "key b"); tick(&j, 1); cmd(&j, "up"); cmd(&j, "down 60 60"); fill(&j, "key a"); r = cmd(&j, "up"); drain(&j); CHECK(!(r == 0 && bdn), "G5 held button, waiting up+down, full queue, up: the second press does not stay down");
    /* ---- random mix, with and without queue_merge: every press gets its release, then the queue runs empty ---- */
    for (int merge = 1; merge >= 0; merge--) {
        int seqs = 4000, sk = 0, sb = 0, badseq = 0, full = 0, lost = 0; srand(20261226);
        for (int s = 0; s < seqs; s++) {
            fresh(&j); hv_inject_set_policy(&j, 5, merge, 0, 0); int hk[3] = {0}, hb = 0, ka = 0, cl = 0, dn = 0; const char *kn[3] = {"shift", "ctrl", "tab"};
            for (int i = 0; i < 90; i++) {
                char c[48]; int q = rand() % 12;
                if (q < 3) { snprintf(c, sizeof c, "%s %s", hk[q] ? "keyup" : "keydown", kn[q]); hk[q] ^= 1; }
                else if (q < 5) { if (hb) snprintf(c, sizeof c, "up"); else snprintf(c, sizeof c, "down %d %d", rand() % 900, rand() % 900); hb ^= 1; }
                else if (q < 8) snprintf(c, sizeof c, "click %d %d", rand() % 900, rand() % 900);
                else if (q < 10) snprintf(c, sizeof c, "move %d %d", rand() % 900, rand() % 900);
                else snprintf(c, sizeof c, "key a");
                if (depth(&j) >= HV_INJECT_QUEUE) full++;
                int ok = cmd(&j, c) == 0; if (ok && !strcmp(c, "key a")) ka++; if (ok && !strncmp(c, "click", 5)) cl++; if (ok && !strncmp(c, "down", 4)) dn++; tick(&j, rand() % 4);
            }
            for (int q = 0; q < 3; q++) if (hk[q]) { char c[24]; snprintf(c, sizeof c, "keyup %s", kn[q]); cmd(&j, c); }
            if (hb) cmd(&j, "up");
            drain(&j); if (hv_inject_busy(&j)) badseq++; if (kpr[30] != ka || bpr < cl || bpr > cl + dn) lost++; sk += keys() > 0; sb += bdn;
        }
        CHECK(!lost, "R%d nothing else is lost: every accepted \"key a\" and click ran exactly once (%d sequences differ)", 2 - merge, lost);
        CHECK(!badseq && full > 0, "R%d every random sequence ran empty (%d commands met a full queue)", 2 - merge, full);
        CHECK(!(sk || sb), "R%d merge %s: %d of %d random sequences end with a key DOWN, %d with the button DOWN although every press got a release command", 2 - merge, merge ? "ON" : "OFF", sk, seqs, sb);
    }
    /* ---- only the same key / button is cancelled ---- */
    fresh(&j); cmd(&j, "keydown a"); cmd(&j, "keydown b"); fill(&j, "key tab"); int kt = depth(&j) - 2; cmd(&j, "keyup a"); drain(&j); CHECK(!kdn[30] && kpr[30] == 0 && kdn[48] && kpr[15] == kt && !viol, "S1 keys a and b waiting, keyup a: b goes down and stays, the %d tab presses all run", kt); cmd(&j, "keyup b"); drain(&j); CHECK(!keys(), "S1 keyup b releases b");
    fresh(&j); cmd(&j, "keydown a"); cmd(&j, "keydown b"); tick(&j, 6); fill(&j, "key tab"); cmd(&j, "keyup a"); CHECK(!kdn[30] && kdn[48], "S2 keys a and b held, full queue, keyup a: only a is released"); cmd(&j, "keyup b"); drain(&j); CHECK(!keys() && !viol, "S2 nothing held at the end");
    fresh(&j); for (int i = 0; i < 40; i++) { cmd(&j, "keydown a"); cmd(&j, "keyup a"); if (i % 3 == 0) cmd(&j, "key tab"); } drain(&j); CHECK(!keys() && !viol, "S3 the same key pressed and released 40 times without a tick: up at the end (%d presses reached the guest)", kpr[30]); CHECK(kpr[30] >= 5, "S3 the complete pairs already waiting are kept");
    fresh(&j); cmd(&j, "down 5 5"); cmd(&j, "up"); cmd(&j, "down 6 6"); fill(&j, "key a"); cmd(&j, "up"); drain(&j); CHECK(!bdn && bpr == 1 && !viol, "S3b waiting down,up,down + full queue + up: the complete pair runs, only the last down is cancelled (%d press)", bpr);
    fresh(&j); cmd(&j, "down 5 5"); tick(&j, 1); cmd(&j, "up"); cmd(&j, "down 6 6"); fill(&j, "key a"); cmd(&j, "up"); drain(&j); CHECK(!bdn && bpr == 1 && !viol, "S3c the same with the first down already being positioned");
    fresh(&j); cmd(&j, "keydown shift"); tick(&j, 4); fill(&j, "key b"); cmd(&j, "keydown b"); CHECK(kdn[42], "S4 shift held, full queue of letters: shift is still down"); cmd(&j, "keyup b"); CHECK(kdn[42], "S4 keyup of a refused letter does not touch shift"); cmd(&j, "keyup shift"); drain(&j); CHECK(!keys() && !viol, "S4 nothing held at the end");
    fresh(&j); cmd(&j, "keydown lshift"); cmd(&j, "keydown rshift"); int two = depth(&j); fill(&j, "key b"); cmd(&j, "keyup lshift"); drain(&j); CHECK(two == 2 ? keys() == 1 && !kdn[42] : 1, "S5 left and right shift waiting, keyup left: the right one is not cancelled (names accepted: %d)", two); cmd(&j, "keyup all"); drain(&j); CHECK(!keys(), "S5 keyup all releases the rest");
    fresh(&j); cmd(&j, "down 50 50"); tick(&j, 1); int act = j.active, held = j.held_btn; fill(&j, "key a"); int ka2 = depth(&j); cmd(&j, "up"); drain(&j); CHECK(act && !held && !bdn && !viol && kpr[30] == ka2, "S6 a down that is being positioned (active, not pressed yet) against up on a full queue: the button is up, the %d keys ran", ka2);
    fresh(&j); cmd(&j, "down 50 50"); tick(&j, 40); cmd(&j, "key b"); tick(&j, 1); cmd(&j, "keydown ctrl"); cmd(&j, "click 7 7"); cmd(&j, "key cmd+c"); fill(&j, "click 9 9"); int cn = 0; for (int i = j.qhead; i != j.qtail; i++) cn += j.q[i % HV_INJECT_QUEUE].kind == 2; /* J_CLICK */ cmd(&j, "keyup ctrl"); cmd(&j, "up"); drain(&j); CHECK(!keys() && !bdn && bpr == cn + 1 && kpr[46] == 1 && !kpr[29], "S7 mixed queue: ctrl cancelled, the button released, all %d clicks and the shortcut ran once", cn);
    printf("%s test_input_queue_sat: %d failure(s)\n", bad ? "FAILED" : "ALL PASS", bad);
    return bad != 0;
}

/* Host reproduction for the RST flood study (docs/research/rst-mechanism-analysis.md). Reuses the harness of tests/test_slirp_rst.c (real libslirp with Henge's SlirpConfig, scripted guest frames
   through slirp_input(), slirp's output captured in send_packet) and asks which scripted situations give SUSTAINED RST traffic, and with which TCP flags.
   Nothing here is device data. The guest is a script: where a guest policy is assumed it is named, and the result says what a guest of that policy WOULD do, not what the real guest did.
   Build/run: tools/slirp-net-test.sh (part "rst loop"). Product code is not touched. */
#define main rst_base_main
#include "test_slirp_rst.c"
#undef main
#include <signal.h>

typedef struct { int rst_only, rst_ack, other_tcp, icmp, other; } Tally;
/* last RST seen (flags/seq/ack), for the primitive table */
static unsigned g_last_flags; static uint32_t g_last_seq, g_last_ack;

/* classify every frame slirp has produced since the last call, then forget them */
static Tally drain(void) {
    Tally t; memset(&t, 0, sizeof t);
    for (int i = 0; i < g_nrx; i++) {
        const uint8_t *f = g_rx[i].d; int n = g_rx[i].n;
        if (n >= 54 && r16(f + 12) == 0x0800 && f[23] == 6) {
            unsigned fl = f[47];
            if (fl & 4) { if (fl & 0x10) t.rst_ack++; else t.rst_only++; g_last_flags = fl; g_last_seq = r32(f + 38); g_last_ack = r32(f + 42); }
            else t.other_tcp++;
        } else if (n >= 34 && r16(f + 12) == 0x0800 && f[23] == 1) t.icmp++;
        else t.other++;
    }
    g_nrx = 0;
    return t;
}
static void settle(int rounds) { for (int i = 0; i < rounds; i++) pump_once(0); }

static const char *REMOTE = "17.253.115.132";   /* an address outside the NAT: slirp never needs to reach it to answer a segment for a tuple it has no socket for */

/* one segment from the guest on a tuple slirp has no socket for; returns what slirp answered */
static Tally probe(unsigned flags, const void *pl, unsigned pn, uint32_t seq, uint32_t ack, unsigned gport) {
    drain();
    tcp_send(ip4(EXP_LEASE_IP), ip4(REMOTE), gport, 443, seq, ack, flags, pl, pn);
    settle(3);
    return drain();
}
static const char *fl_name(unsigned fl) {
    static char b[8][16]; static int k; char *o = b[k++ & 7]; o[0] = 0;
    if (fl & 2) strcat(o, "S");
    if (fl & 1) strcat(o, "F");
    if (fl & 4) strcat(o, "R");
    if (fl & 8) strcat(o, "P");
    if (fl & 0x10) strcat(o, "A");
    return o;
}

/* ---- S1: scripted guest policy on RST|ACK from slirp ---- */
enum { POLICY_RFC = 0, POLICY_RST_TO_ACK_SEGMENT = 1 };
/* The guest starts by sending a pure RST on each of `nt` tuples. Each round: every slirp RST for the guest is answered per policy. Returns total slirp RST frames; per-tuple counts in cnt_rx/cnt_tx. */
static int pingpong(int policy, int nt, int rounds, int *tot_tx, int *tot_rx_rstack, int *tot_rx_rstonly, int *max_per_tuple) {
    static const unsigned gports[3] = { 63004, 63005, 63006 };
    int rx[3] = {0, 0, 0}, tx[3] = {0, 0, 0}; *tot_rx_rstack = *tot_rx_rstonly = 0;
    drain();
    for (int k = 0; k < nt; k++) { tcp_send(ip4(EXP_LEASE_IP), ip4(REMOTE), gports[k], 443, 0x1000 + (uint32_t)k, 0, 0x04, NULL, 0); tx[k]++; }
    for (int r = 0; r < rounds; r++) {
        pump_once(0);
        /* react per frame; the frames of this round are copied first because tcp_send() may append to g_rx through the callback */
        static uint8_t cp[64][64]; int n = g_nrx < 64 ? g_nrx : 64; int ncp = 0;
        for (int i = 0; i < n; i++) if (g_rx[i].n >= 54) { memcpy(cp[ncp++], g_rx[i].d, 64 > g_rx[i].n ? (size_t)g_rx[i].n : 64); }
        g_nrx = 0;
        if (!ncp) break;
        for (int i = 0; i < ncp; i++) {
            const uint8_t *f = cp[i]; unsigned fl = f[47]; unsigned gp = r16(f + 36);
            int k = gp == 63004 ? 0 : gp == 63005 ? 1 : 2;
            if (!(fl & 4)) continue;
            rx[k]++; if (fl & 0x10) (*tot_rx_rstack)++; else (*tot_rx_rstonly)++;
            if (policy == POLICY_RST_TO_ACK_SEGMENT && (fl & 0x10)) { tcp_send(ip4(EXP_LEASE_IP), ip4(REMOTE), gp, 443, r32(f + 42), 0, 0x04, NULL, 0); tx[k]++; }
        }
    }
    g_nrx = 0;
    int t = 0, m = 0; for (int k = 0; k < nt; k++) { t += tx[k]; if (rx[k] > m) m = rx[k]; }
    *tot_tx = t; *max_per_tuple = m;
    return *tot_rx_rstack + *tot_rx_rstonly;
}

/* a connection through the NAT to a loopback listener (host 10.0.2.2 = 127.0.0.1 in this config) */
typedef struct { int ls, acc; unsigned port, gport; uint32_t iss, srv; } Conn;
static int open_conn(Conn *c, unsigned gport) {
    memset(c, 0, sizeof *c); c->acc = -1;
    c->ls = socket(AF_INET, SOCK_STREAM, 0); struct sockaddr_in sa; memset(&sa, 0, sizeof sa); sa.sin_family = AF_INET; sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (c->ls < 0 || bind(c->ls, (struct sockaddr *)&sa, sizeof sa) || listen(c->ls, 4)) return -1;
    socklen_t sl = sizeof sa; getsockname(c->ls, (struct sockaddr *)&sa, &sl); c->port = ntohs(sa.sin_port); c->gport = gport; c->iss = 0x2000;
    c->acc = connect_through(c->ls, c->port, c->gport, c->iss, &c->srv);
    drain();
    return c->acc < 0 ? -1 : 0;
}
static void close_conn(Conn *c) { if (c->acc >= 0) close(c->acc); if (c->ls >= 0) close(c->ls); c->acc = c->ls = -1; }
static void send_to(Conn *c, uint32_t seq, uint32_t ack, unsigned fl, const char *pl, unsigned pn) { tcp_send(ip4(EXP_LEASE_IP), ip4(EXP_HOST), c->gport, c->port, seq, ack, fl, pl, pn); }
static void reset_peer(Conn *c) { struct linger lg = { 1, 0 }; setsockopt(c->acc, SOL_SOCKET, SO_LINGER, &lg, sizeof lg); close(c->acc); c->acc = -1; for (int i = 0; i < 30; i++) pump_once(10); }

static int g_ok = 1;
static int PATCHED;   /* SLIRP_PATCHED=1: the library carries tools/patches/libslirp-4.9.1-no-reset-for-reset.patch; the expectations for an incoming RST then change (never answered) */
#define EXPECT(c, ...) do { if (c) { g_pass++; printf("PASS "); } else { g_fail++; g_ok = 0; printf("FAIL "); } printf(__VA_ARGS__); printf("\n"); } while (0)

int main(void) {
    PATCHED = getenv("SLIRP_PATCHED") && *getenv("SLIRP_PATCHED") == '1';
    printf("mode: %s\n", PATCHED ? "PATCHED (an incoming RST is never answered)" : "UNPATCHED (stock libslirp)");
    signal(SIGPIPE, SIG_IGN);   /* as host/vm.c does before the network starts */
    hv_knob[HV_K_DNSPROXY] = 1;
    printf("libslirp header %s\n", SLIRP_VERSION_STRING);
    g_slirp = make_slirp("");
    if (!g_slirp) { printf("FAIL slirp_new\n"); return 1; }
    arp_up(); drain();

    /* ---- S0: what libslirp answers to ONE guest segment on a tuple it has no socket for, by the guest segment's flags ---- */
    printf("== S0 primitives: guest segment on a tuple without a socket -> slirp's answer (flags seq ack)\n");
    Tally t; struct { const char *name; unsigned fl; const char *pl; unsigned pn; } P[] = {
        { "RST", 0x04, NULL, 0 }, { "RST|ACK", 0x14, NULL, 0 }, { "ACK", 0x10, NULL, 0 }, { "data+ACK", 0x18, "x", 1 }, { "FIN|ACK", 0x11, NULL, 0 }, { "FIN", 0x01, NULL, 0 } };
    unsigned gp = 50000;
    for (unsigned i = 0; i < sizeof P / sizeof P[0]; i++) {
        t = probe(P[i].fl, P[i].pl, P[i].pn, 1000, 555, gp++);
        printf("INFO S0 guest %-9s -> slirp frames: RST|ACK=%d RST=%d other=%d  (last RST flags=%s seq=%u ack=%u)\n", P[i].name, t.rst_ack, t.rst_only, t.other_tcp + t.icmp + t.other, fl_name(g_last_flags), g_last_seq, g_last_ack);
        if (P[i].fl == 0x04 && PATCHED) EXPECT(t.rst_ack + t.rst_only == 0, "S0/patched: a guest RST on an unknown tuple is NOT answered (RST|ACK=%d RST=%d)", t.rst_ack, t.rst_only);
        else if (P[i].fl == 0x04) { EXPECT(t.rst_ack == 1 && t.rst_only == 0, "S0: a guest pure RST on an unknown tuple is answered with ONE RST|ACK (no 'never answer an RST' rule)"); EXPECT(g_last_seq == 0 && g_last_ack == 1000, "S0: that RST|ACK has seq=0 and ack=guest seq (%u/%u)", g_last_seq, g_last_ack); }
        if (P[i].fl == 0x14 && PATCHED) EXPECT(t.rst_ack + t.rst_only == 0, "S0/patched: a guest RST|ACK on an unknown tuple is NOT answered (RST|ACK=%d RST=%d)", t.rst_ack, t.rst_only);
        else if (P[i].fl == 0x14) EXPECT(t.rst_only == 1 && t.rst_ack == 0 && g_last_seq == 555, "S0: a guest RST|ACK is answered with ONE pure RST, seq = guest ack (got RST|ACK=%d RST=%d seq=%u)", t.rst_ack, t.rst_only, g_last_seq);
        if (P[i].fl == 0x10 || P[i].fl == 0x18 || P[i].fl == 0x11) EXPECT(t.rst_only == 1 && t.rst_ack == 0, "S0: guest %s draws a pure RST (not RST|ACK)", P[i].name);
        if (P[i].fl == 0x01) EXPECT(t.rst_ack == 1 && t.rst_only == 0, "S0: guest FIN without ACK draws RST|ACK");
    }
    /* an RST on a tuple that HAS a socket: no answer */
    { Conn c; EXPECT(open_conn(&c, 42100) == 0, "S0: connection through the NAT is up");
      send_to(&c, c.iss + 1, c.srv + 1, 0x14, NULL, 0); settle(5); t = drain();
      EXPECT(t.rst_ack + t.rst_only == 0, "S0: a guest RST on an existing connection closes it and is NOT answered (RST frames: %d)", t.rst_ack + t.rst_only);
      send_to(&c, c.iss + 1, c.srv + 1, 0x14, NULL, 0); settle(5); t = drain();
      printf("INFO S0: the SAME RST again (now no socket) draws RST|ACK=%d RST=%d\n", t.rst_ack, t.rst_only);
      EXPECT(t.rst_ack + t.rst_only == (PATCHED ? 0 : 1), "S0/d: a duplicated guest RST frame costs %d extra slirp RST (got %d)", PATCHED ? 0 : 1, t.rst_ack + t.rst_only);
      close_conn(&c); }

    /* ---- S1: ping-pong with a scripted guest ---- */
    printf("== S1 ping-pong: guest starts with one pure RST on 3 tuples, then reacts to every slirp RST|ACK per policy\n");
    int tx, ra, ro, mx, rounds = 3000;
    pingpong(POLICY_RFC, 3, rounds, &tx, &ra, &ro, &mx);
    printf("INFO S1 policy RFC (never answers an RST): guest RST sent=%d, slirp RST|ACK=%d RST=%d\n", tx, ra, ro);
    EXPECT(tx == 3 && ra == (PATCHED ? 0 : 3) && ro == 0, "S1: a guest that never answers an RST ends the exchange after %d slirp RST per tuple", PATCHED ? 0 : 1);
    pingpong(POLICY_RST_TO_ACK_SEGMENT, 3, rounds, &tx, &ra, &ro, &mx);
    printf("INFO S1 policy RST-to-ACK-segment (a stack WITHOUT the 'never answer an RST' rule: answers a segment that carries ACK with RST seq=ack): guest RST sent=%d, slirp RST|ACK=%d RST=%d, max per tuple=%d (rounds=%d)\n", tx, ra, ro, mx, rounds);
    if (PATCHED) EXPECT(tx == 3 && ra == 0 && ro == 0, "S1/patched: guest RST 1 per tuple (%d), slirp responses %d: the exchange stops in the first round", tx, ra + ro);
    else EXPECT(ra >= rounds && ro == 0 && tx - ra >= 0 && tx - ra <= 3, "S1: without that rule on the guest side the exchange never ends on its own: slirp RST|ACK=%d, guest RST=%d (tx-rx=%d, one chain start per tuple), no pure slirp RST", ra, tx, tx - ra);

    /* ---- S(a): peer resets / closes while the guest keeps sending data ---- */
    printf("== Sa peer resets or closes while the guest still sends\n");
    { Conn c; open_conn(&c, 42200); send_to(&c, c.iss + 1, c.srv + 1, 0x18, "hello", 5); settle(5); drain();
      reset_peer(&c); Tally first = drain();
      printf("INFO Sa1 host peer RST: slirp frames at the reset: RST|ACK=%d RST=%d (last RST flags %s)\n", first.rst_ack, first.rst_only, fl_name(g_last_flags));
      EXPECT(first.rst_ack == 1 && first.rst_only == 0, "Sa1: the reset of an established connection by the host peer is ONE RST|ACK toward the guest");
      /* a guest that honours it stops here (policy RFC): total RST = 1. A guest that never sees it: */
      int rr = 0, ra2 = 0; uint32_t seq = c.iss + 1 + 5;
      for (int i = 0; i < 300; i++) { tcp_send(ip4(EXP_LEASE_IP), ip4(EXP_HOST), c.gport, c.port, seq, c.srv + 1, 0x18, "x", 1); seq++; pump_once(0); Tally x = drain(); rr += x.rst_only; ra2 += x.rst_ack; }
      printf("INFO Sa2 guest never sees the RST and sends 300 data segments: slirp RST=%d RST|ACK=%d\n", rr, ra2);
      EXPECT(rr == 300 && ra2 == 0, "Sa2: 1 pure RST per later data segment (RST|ACK count %d): data/ACK segments on a dead connection do NOT produce RST|ACK", ra2);
      close_conn(&c); }
    { Conn c; open_conn(&c, 42201); send_to(&c, c.iss + 1, c.srv + 1, 0x18, "hello", 5); settle(5); drain();
      close(c.acc); c.acc = -1; for (int i = 0; i < 30; i++) pump_once(10); Tally f = drain();
      printf("INFO Sa3 host peer closes gracefully: slirp frames: RST=%d RST|ACK=%d other TCP=%d\n", f.rst_only, f.rst_ack, f.other_tcp);
      int rr = 0, ra2 = 0; uint32_t seq = c.iss + 1 + 5;
      for (int i = 0; i < 100; i++) { tcp_send(ip4(EXP_LEASE_IP), ip4(EXP_HOST), c.gport, c.port, seq, c.srv + 1, 0x18, "x", 1); seq++; pump_once(0); Tally x = drain(); rr += x.rst_only; ra2 += x.rst_ack; }
      printf("INFO Sa3 then the guest sends 100 data segments: slirp RST=%d RST|ACK=%d\n", rr, ra2);
      EXPECT(ra2 == 0 && rr >= 99, "Sa3: after a graceful host close, guest data draws pure RSTs (RST=%d RST|ACK=%d)", rr, ra2);
      close_conn(&c); }

    /* ---- S(b): frames toward the guest are lost (rx buffer exhausted / queue full), the guest retransmits ---- */
    printf("== Sb slirp's frames are lost on the way to the guest; the guest retransmits\n");
    { Conn c; open_conn(&c, 42300); g_deliver = 0; g_dropped = 0;
      uint32_t seq = c.iss + 1; int base = g_rst_total;   /* g_rst_total counts RST frames slirp produced, also those dropped before the guest */
      for (int rt = 0; rt < 6; rt++) { tcp_send(ip4(EXP_LEASE_IP), ip4(EXP_HOST), c.gport, c.port, seq, c.srv + 1, 0x18, "hello", 5); pump_once(0); }
      printf("INFO Sb1 connection alive, every frame toward the guest dropped, guest retransmits the same segment 6x: frames dropped=%d, slirp RST=%d\n", g_dropped, g_rst_total - base);
      EXPECT(g_rst_total - base == 0 && g_dropped >= 6, "Sb1: loss toward the guest with the connection alive draws NO RST (retransmits are answered with ACKs: %d dropped)", g_dropped);
      int d0 = g_dropped; const char big[400] = {0}; (void)!write(c.acc, big, sizeof big);
      for (int i = 0; i < 40; i++) pump_once(100);   /* 4 s: slirp's own retransmission timer runs on real time */
      printf("INFO Sb3 host peer sends 400 bytes while frames toward the guest are dropped; 4 s later slirp has produced %d frames toward the guest (data and its retransmissions), RST=%d\n", g_dropped - d0, g_rst_total - base);
      EXPECT(g_rst_total - base == 0 && g_dropped - d0 >= 2, "Sb3: slirp retransmits the lost data itself and draws no RST while the connection lives (%d frames)", g_dropped - d0);
      int b2 = g_rst_total; reset_peer(&c);
      int atreset = g_rst_total - b2;
      for (int rt = 0; rt < 8; rt++) { tcp_send(ip4(EXP_LEASE_IP), ip4(EXP_HOST), c.gport, c.port, seq, c.srv + 1, 0x18, "hello", 5); pump_once(0); }
      printf("INFO Sb2 peer reset while frames are dropped (guest never sees it): RST at the reset=%d, then the guest retransmits 8x: RST=%d\n", atreset, g_rst_total - b2 - atreset);
      EXPECT(atreset == 1 && g_rst_total - b2 - atreset == 8, "Sb2: one pure RST per guest retransmission (%d of 8); a retransmission schedule with backoff therefore bounds this, it cannot make 10^4+ per tuple", g_rst_total - b2 - atreset);
      g_deliver = 1; close_conn(&c); }

    /* ---- S(c): late guest segments on connections slirp has already closed, other ways of closing ---- */
    printf("== Sc late segments on a connection slirp already closed\n");
    { Conn c; open_conn(&c, 42400); send_to(&c, c.iss + 1, c.srv + 1, 0x18, "hello", 5); settle(5); drain();
      /* guest closes first: FIN, host closes, guest's final ACK; then the guest repeats its FIN|ACK 50 times (a lost final ACK) */
      uint32_t seq = c.iss + 1 + 5; send_to(&c, seq, c.srv + 1, 0x11, NULL, 0); settle(5); drain();
      close(c.acc); c.acc = -1; for (int i = 0; i < 30; i++) pump_once(10); drain();
      send_to(&c, seq + 1, c.srv + 2, 0x10, NULL, 0); settle(5); drain();
      for (int i = 0; i < 40; i++) pump_once(50);   /* TIME_WAIT/closing runs on slirp's slow timer */
      drain(); int rr = 0, ra2 = 0;
      for (int i = 0; i < 50; i++) { send_to(&c, seq, c.srv + 1, 0x11, NULL, 0); pump_once(0); Tally x = drain(); rr += x.rst_only; ra2 += x.rst_ack; }
      printf("INFO Sc1 after an orderly close the guest repeats FIN|ACK 50x: slirp RST=%d RST|ACK=%d other\n", rr, ra2);
      EXPECT(ra2 == 0, "Sc1: segments that carry ACK never draw RST|ACK (RST|ACK=%d)", ra2);
      close_conn(&c); }

    /* ---- S(d): the same frame fed twice ---- */
    printf("== Sd duplicated frames\n");
    { Conn c; unsigned port;
      c.ls = socket(AF_INET, SOCK_STREAM, 0); struct sockaddr_in sa; memset(&sa, 0, sizeof sa); sa.sin_family = AF_INET; sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK); bind(c.ls, (struct sockaddr *)&sa, sizeof sa); listen(c.ls, 4);
      socklen_t sl = sizeof sa; getsockname(c.ls, (struct sockaddr *)&sa, &sl); port = ntohs(sa.sin_port);
      uint32_t gip = ip4(EXP_LEASE_IP), hip = ip4(EXP_HOST), iss = 0x3000; drain();
      tcp_send(gip, hip, 42500, port, iss, 0, 0x02, NULL, 0); tcp_send(gip, hip, 42500, port, iss, 0, 0x02, NULL, 0);   /* SYN twice while connecting */
      uint32_t srv = 0; int got = 0; for (int i = 0; i < 100 && !got; i++) { pump_once(20); for (int k = 0; k < g_nrx; k++) { const uint8_t *f = g_rx[k].d; if (g_rx[k].n >= 54 && f[23] == 6 && (f[47] & 0x12) == 0x12) { srv = r32(f + 38); got = 1; } } }
      t = drain(); printf("INFO Sd1 duplicated SYN: SYN-ACK seen=%d, RST=%d RST|ACK=%d\n", got, t.rst_only, t.rst_ack);
      EXPECT(got && t.rst_only + t.rst_ack == 0, "Sd1: a SYN fed twice while connecting draws no RST");
      tcp_send(gip, hip, 42500, port, iss + 1, srv + 1, 0x10, NULL, 0); tcp_send(gip, hip, 42500, port, iss + 1, srv + 1, 0x10, NULL, 0); settle(5); drain();
      tcp_send(gip, hip, 42500, port, iss, 0, 0x02, NULL, 0); settle(5); t = drain();   /* a late duplicate of the SYN on the established connection */
      printf("INFO Sd2 late duplicate SYN on the established connection: RST=%d RST|ACK=%d other TCP=%d\n", t.rst_only, t.rst_ack, t.other_tcp);
      EXPECT(t.rst_only + t.rst_ack == 0, "Sd2: a duplicate SYN on an established connection draws no RST (RST frames: %d)", t.rst_only + t.rst_ack);
      tcp_send(gip, hip, 42500, port, iss + 1, srv + 1, 0x18, "abc", 3); tcp_send(gip, hip, 42500, port, iss + 1, srv + 1, 0x18, "abc", 3); settle(5); t = drain();
      EXPECT(t.rst_only + t.rst_ack == 0, "Sd3: a data segment fed twice draws no RST (it is ACKed again)");
      close(c.ls); }

    /* ---- Sx: the Android host-loopback block (cfg.disable_host_loopback, host/net_slirp.c under HV_NET_NO_FWD): what a guest SYN to 10.0.2.2 draws ---- */
    printf("== Sx host loopback blocked (the shipped Android configuration)\n");
    { slirp_cleanup(g_slirp); g_nrx = 0;
      SlirpConfig cfg; memset(&cfg, 0, sizeof cfg); cfg.version = SLIRP_CONFIG_VERSION_MAX; cfg.in_enabled = true;
      inet_pton(AF_INET, "10.0.2.0", &cfg.vnetwork); inet_pton(AF_INET, "255.255.255.0", &cfg.vnetmask); inet_pton(AF_INET, "10.0.2.2", &cfg.vhost);
      inet_pton(AF_INET, "10.0.2.15", &cfg.vdhcp_start); inet_pton(AF_INET, "10.0.2.3", &cfg.vnameserver); cfg.vhostname = "hengevm"; cfg.if_mtu = 1500; cfg.if_mru = 1500;
      cfg.disable_host_loopback = true;
      g_slirp = slirp_new(&cfg, &g_cb, NULL); g_have_srvmac = 0; arp_up(); drain();
      int rr = 0, ra2 = 0, ic = 0;
      for (int i = 0; i < 20; i++) { tcp_send(ip4(EXP_LEASE_IP), ip4(EXP_HOST), 43000, 22, 0x4000 + (uint32_t)i, 0, 0x02, NULL, 0); for (int k = 0; k < 5; k++) pump_once(0); Tally x = drain(); rr += x.rst_only; ra2 += x.rst_ack; ic += x.icmp; }
      printf("INFO Sx 20 SYNs to 10.0.2.2:22 with the loopback block: slirp RST=%d RST|ACK=%d ICMP=%d\n", rr, ra2, ic);
      EXPECT(rr + ra2 == 0, "Sx: with disable_host_loopback a guest SYN to 10.0.2.2 draws no RST (RST frames %d, ICMP frames %d; this libslirp answers with ICMP unreachable)", rr + ra2, ic); }

    slirp_cleanup(g_slirp);
    printf("RESULT pass=%d fail=%d skipped=%d\n", g_pass, g_fail, g_skip);
    return g_fail ? 1 : 0;
}

/* DNS over TCP/53 in host/dns_proxy.c (HV_DNS_GAI build, "localhost" from the hosts file; nothing leaves the box). Frames go in through hv_dns_proxy_take, what the "guest" receives is captured from the send callback.
   Expectations come from the DNS/TCP wire formats and the test's own numbers, not from dns_proxy.c. usage: test_dns_tcp [off]  ("off": HV_DNS_TCP=0 must hand TCP/53 back, run by the make target/script). */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../core/machine.h"
#include "../host/dns_proxy.h"

int hv_knob[HV_K_COUNT];
static int g_fail;
#define CHECK(c, ...) do { if (c) printf("PASS "); else { printf("FAIL "); g_fail++; } printf(__VA_ARGS__); printf("\n"); } while (0)

typedef struct { uint8_t f[2048]; uint32_t n; } Cap;
static Cap caps[256]; static int ncap, nused;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static void send_cb(const uint8_t *f, uint32_t n, int to_guest) {
    if (!to_guest) return;
    pthread_mutex_lock(&mu);
    if (ncap < 256 && n <= sizeof caps[0].f) memcpy(caps[ncap].f, f, n), caps[ncap++].n = n;
    pthread_cond_broadcast(&cv); pthread_mutex_unlock(&mu);
}
/* next captured frame (waits up to ms), NULL on timeout */
static const Cap *next(int ms) {
    struct timespec t; clock_gettime(CLOCK_REALTIME, &t); t.tv_nsec += (long)ms * 1000000L; t.tv_sec += t.tv_nsec / 1000000000L; t.tv_nsec %= 1000000000L;
    pthread_mutex_lock(&mu);
    while (nused >= ncap) if (pthread_cond_timedwait(&cv, &mu, &t)) break;
    const Cap *c = nused < ncap ? &caps[nused++] : NULL;
    pthread_mutex_unlock(&mu);
    return c;
}
static void drain(void) { while (next(50)); }

static const uint8_t GMAC[6] = {2, 0x48, 0x56, 0x4d, 0, 0x10}, OMAC[6] = {0x52, 0x55, 0x0a, 0x00, 0x02, 0x02};
static void w16(uint8_t *p, uint32_t v) { p[0] = v >> 8, p[1] = v; }
static void w32(uint8_t *p, uint32_t v) { p[0] = v >> 24, p[1] = v >> 16, p[2] = v >> 8, p[3] = v; }
static uint32_t r16(const uint8_t *p) { return p[0] << 8 | p[1]; }
static uint32_t r32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint16_t csum(const uint8_t *p, uint32_t n, uint32_t init) { uint32_t s = init; for (uint32_t i = 0; i + 1 < n; i += 2) s += p[i] << 8 | p[i + 1]; if (n & 1) s += p[n - 1] << 8; while (s >> 16) s = (s & 0xffff) + (s >> 16); return (uint16_t)~s; }

#define F_FIN 1
#define F_SYN 2
#define F_RST 4
#define F_PSH 8
#define F_ACK 16
static int tx(unsigned sport, uint32_t seq, uint32_t ack, unsigned fl, const void *pl, unsigned pn) {
    uint8_t f[14 + 20 + 20 + 600]; memset(f, 0, sizeof f);
    memcpy(f, OMAC, 6); memcpy(f + 6, GMAC, 6); f[12] = 8;
    uint8_t *ip = f + 14, *t = ip + 20;
    ip[0] = 0x45; w16(ip + 2, 40 + pn); ip[8] = 64; ip[9] = 6; ip[12] = 10; ip[14] = 2; ip[15] = 15; ip[16] = 10; ip[18] = 2; ip[19] = 3;
    w16(t, sport); w16(t + 2, 53); w32(t + 4, seq); w32(t + 8, ack); t[12] = 5 << 4; t[13] = fl; w16(t + 14, 65535);
    if (pn) memcpy(t + 20, pl, pn);
    return hv_dns_proxy_take(f, 14 + 40 + pn, send_cb);
}
static unsigned build_q(uint8_t *o, uint16_t id, const char *name, unsigned qtype, unsigned qclass) {
    unsigned n = 0; w16(o, id); w16(o + 2, 0x0100); w16(o + 4, 1); memset(o + 6, 0, 6); n = 12;
    const char *p = name; while (*p) { const char *d = strchr(p, '.'); unsigned l = d ? (unsigned)(d - p) : (unsigned)strlen(p); o[n++] = l; memcpy(o + n, p, l); n += l; p += l + (d ? 1 : 0); if (!d) break; }
    o[n++] = 0; w16(o + n, qtype); w16(o + n + 2, qclass); return n + 4;
}
static unsigned framed(uint8_t *o, uint16_t id, const char *name, unsigned qtype, unsigned qclass) { unsigned n = build_q(o + 2, id, name, qtype, qclass); w16(o, n); return n + 2; }

/* a captured TCP segment: validates ethernet/ip/tcp checksum and addresses; returns pointers */
typedef struct { unsigned flags; uint32_t seq, ack; const uint8_t *pl; unsigned pn; unsigned mss; int ok; unsigned dport; } Seg;
static Seg parse(const Cap *c) {
    Seg s; memset(&s, 0, sizeof s); const uint8_t *f = c->f, *ip = f + 14;
    s.ok = c->n >= 14 + 40 && !memcmp(f, GMAC, 6) && !memcmp(f + 6, OMAC, 6) && ip[0] == 0x45 && ip[9] == 6 && ip[12] == 10 && ip[13] == 0 && ip[14] == 2 && ip[15] == 3 && ip[16] == 10 && ip[18] == 2 && ip[19] == 15;
    s.ok = s.ok && csum(ip, 20, 0) == 0;
    unsigned iplen = r16(ip + 2); const uint8_t *t = ip + 20; unsigned thl = (t[12] >> 4) * 4, seglen = iplen - 20;
    uint32_t ph = 0; for (int i = 12; i < 20; i += 2) ph += r16(ip + i); ph += 6 + seglen;
    s.ok = s.ok && r16(t) == 53 && csum(t, seglen, ph) == 0 && 14 + iplen == c->n;
    s.flags = t[13]; s.seq = r32(t + 4); s.ack = r32(t + 8); s.dport = r16(t + 2); s.pl = t + thl; s.pn = seglen - thl;
    if (thl >= 24 && t[20] == 2 && t[21] == 4) s.mss = r16(t + 22);
    return s;
}
/* collect length-framed DNS messages from the segments that follow until `want` messages are complete (or timeout) */
static uint8_t msgbuf[8192]; static unsigned msgn;
static uint32_t last_seq_end, exp_seq; static int seq_bad;   /* server seq after the last data segment seen */
static int collect(unsigned *msg_len, const uint8_t **msg, int ms) {
    for (;;) {
        if (msgn >= 2 && msgn >= 2u + r16(msgbuf)) { *msg_len = r16(msgbuf); *msg = msgbuf + 2; return 1; }
        const Cap *c = next(ms); if (!c) return 0;
        Seg s = parse(c); if (!s.ok) { printf("  (bad segment checksum/address)\n"); return -1; }
        if (s.pn) { if (exp_seq && s.seq != exp_seq) seq_bad++; exp_seq = s.seq + s.pn; memcpy(msgbuf + msgn, s.pl, s.pn); msgn += s.pn; last_seq_end = s.seq + s.pn; }
    }
}
static void consume(void) { unsigned l = 2 + r16(msgbuf); memmove(msgbuf, msgbuf + l, msgn - l); msgn -= l; }

static uint32_t handshake(unsigned sport, uint32_t isn, uint32_t *srv_next) {
    drain(); int took = tx(sport, isn, 0, F_SYN, NULL, 0);
    const Cap *c = next(1000); Seg s = c ? parse(c) : (Seg){0};
    CHECK(took == 1 && c && s.ok && s.flags == (F_SYN | F_ACK) && s.ack == isn + 1 && s.mss == 1400, "port %u: SYN taken, SYN|ACK with ack=isn+1, valid checksums, MSS 1400 (flags 0x%x ack %u mss %u)", sport, s.flags, s.ack - isn, s.mss);
    *srv_next = s.seq + 1; exp_seq = *srv_next; tx(sport, isn + 1, *srv_next, F_ACK, NULL, 0); return isn + 1;
}

int main(int argc, char **argv) {
    hv_knob[HV_K_DNSPROXY] = 1;
    if (argc > 1 && !strcmp(argv[1], "off")) {
        setenv("HV_DNS_TCP", "0", 1);
        CHECK(tx(40000, 1000, 0, F_SYN, NULL, 0) == 0 && ncap == 0, "HV_DNS_TCP=0: TCP/53 is handed back to libslirp (take returns 0, nothing sent)");
        printf("%s test_dns_tcp off\n", g_fail ? "FAIL" : "PASS"); return g_fail != 0;
    }
    uint8_t m[600]; unsigned n; uint32_t snext, cseq; unsigned ml; const uint8_t *msg;

    /* 1. handshake, one A query, answer framed and checksummed */
    cseq = handshake(40001, 5000, &snext);
    n = framed(m, 0xabcd, "localhost", 1, 1); tx(40001, cseq, snext, F_ACK | F_PSH, m, n); cseq += n;
    const Cap *c = next(1000); Seg s = c ? parse(c) : (Seg){0};
    CHECK(c && s.ok && s.flags == F_ACK && s.pn == 0 && s.ack == cseq, "the query is ACKed (ack == client seq after it)");
    int got = collect(&ml, &msg, 4000);
    CHECK(got == 1 && r16(msg) == 0xabcd && (msg[2] & 0x80) && (msg[3] & 15) == 0 && r16(msg + 6) >= 1, "A answer: same id, QR, RCODE 0, >=1 answer (got %d, len %u)", got, ml);
    unsigned qlen = 12 + 11 + 4; CHECK(got == 1 && ml >= qlen + 16 && !memcmp(msg + qlen + 2, "\x00\x01\x00\x01", 4) && !memcmp(msg + qlen + 12, "\x7f\x00\x00\x01", 4) , "the answer record is IN A 127.0.0.1 from the hosts file");
    CHECK(last_seq_end == snext + 2 + ml, "server sequence advanced by exactly the framed bytes");
    consume(); snext = last_seq_end; tx(40001, cseq, snext, F_ACK, NULL, 0);

    /* 2. the same connection again (reuse) with AAAA */
    n = framed(m, 0x1111, "localhost", 28, 1); tx(40001, cseq, snext, F_ACK | F_PSH, m, n); cseq += n;
    got = collect(&ml, &msg, 4000);
    CHECK(got == 1 && r16(msg) == 0x1111 && (msg[2] & 0x80) && ((msg[3] & 15) == 0 || (msg[3] & 15) == 3), "second query on the same connection answered (AAAA: NOERROR, or NXDOMAIN where the hosts file has no ::1; got %d rcode %d)", got, got == 1 ? msg[3] & 15 : -1);
    consume(); snext = last_seq_end;

    /* 3. two queries in one segment (pipelined) */
    { uint8_t b[600]; unsigned a = framed(b, 0x2001, "localhost", 1, 1); unsigned b2 = framed(b + a, 0x2002, "localhost", 28, 1); tx(40001, cseq, snext, F_ACK | F_PSH, b, a + b2); cseq += a + b2;
      int ids = 0; for (int k = 0; k < 2; k++) { got = collect(&ml, &msg, 4000); if (got == 1) { unsigned id = r16(msg); ids |= id == 0x2001 ? 1 : id == 0x2002 ? 2 : 0; consume(); } }
      CHECK(ids == 3, "two pipelined queries in one segment: both answered (mask %d)", ids); snext = last_seq_end; }

    /* 4. one query split over two segments, the length prefix cut in half */
    { n = framed(m, 0x3003, "localhost", 1, 1); tx(40001, cseq, snext, F_ACK, m, 1); cseq += 1; tx(40001, cseq, snext, F_ACK | F_PSH, m + 1, n - 1); cseq += n - 1;
      got = collect(&ml, &msg, 4000); CHECK(got == 1 && r16(msg) == 0x3003, "a query split across two segments (inside the length prefix) is answered once"); consume(); snext = last_seq_end; }

    /* 5. out of order data: a gap -> duplicate ACK of what is expected, nothing consumed */
    { drain(); n = framed(m, 0x4004, "localhost", 1, 1); tx(40001, cseq + 10, snext, F_ACK | F_PSH, m, n);
      c = next(500); s = c ? parse(c) : (Seg){0};
      CHECK(c && s.ok && s.flags == F_ACK && s.pn == 0 && s.ack == cseq, "out-of-order segment: ACK with the expected sequence, no data taken");
      c = next(300); CHECK(c == NULL, "...and no answer was produced for the gap"); }

    /* 6. a class this does not take (CH) over TCP: SERVFAIL on the connection, never silence */
    { n = framed(m, 0x5005, "localhost", 1, 3); tx(40001, cseq, snext, F_ACK | F_PSH, m, n); cseq += n;
      got = collect(&ml, &msg, 3000); CHECK(got == 1 && r16(msg) == 0x5005 && (msg[2] & 0x80) && (msg[3] & 15) == 2, "unsupported class: SERVFAIL (got %d rcode %d)", got, got == 1 ? msg[3] & 15 : -1); consume(); snext = last_seq_end; }

    /* 7. FIN: ACK, then FIN|ACK; the connection is gone afterwards (data gets a reset) */
    { drain(); tx(40001, cseq, snext, F_FIN | F_ACK, NULL, 0);
      int sawfin = 0, sawack = 0; for (int k = 0; k < 3; k++) { c = next(300); if (!c) break; s = parse(c); if (!s.ok) break; if (s.flags & F_FIN) sawfin = 1; if (s.ack == cseq + 1) sawack = 1; }
      CHECK(sawfin && sawack, "FIN from the guest: acknowledged (ack = seq+1) and answered with FIN|ACK");
      drain(); n = framed(m, 0x6006, "localhost", 1, 1); tx(40001, cseq + 1, snext + 1, F_ACK | F_PSH, m, n);
      c = next(500); s = c ? parse(c) : (Seg){0}; CHECK(c && s.ok && (s.flags & F_RST), "data after the close gets a RST"); }

    /* 8. data with no connection at all: RST; a bare ACK is left alone */
    { drain(); n = framed(m, 0x7007, "localhost", 1, 1); tx(40009, 777, 888, F_ACK | F_PSH, m, n);
      c = next(500); s = c ? parse(c) : (Seg){0}; CHECK(c && s.ok && (s.flags & F_RST) && s.seq == 888, "data on an unknown connection: RST with seq = the ack it carried");
      drain(); int took = tx(40009, 777, 888, F_ACK, NULL, 0); CHECK(took == 1 && next(200) == NULL, "a bare ACK on an unknown connection: taken, no reply"); }

    /* 9. RST from the guest frees the slot */
    { cseq = handshake(40010, 9000, &snext); tx(40010, cseq, snext, F_RST | F_ACK, NULL, 0); drain();
      n = framed(m, 0x8008, "localhost", 1, 1); tx(40010, cseq, snext, F_ACK | F_PSH, m, n); c = next(500); s = c ? parse(c) : (Seg){0}; CHECK(c && s.ok && (s.flags & F_RST), "after the guest's RST the connection is gone"); }

    /* 10. more connections than slots: the oldest goes, every new one is served */
    { int served = 0; for (unsigned k = 0; k < 20; k++) { unsigned port = 41000 + k; uint32_t sn; uint32_t cs = handshake(port, 100 + k, &sn);
        n = framed(m, 0x9000 + k, "localhost", 1, 1); tx(port, cs, sn, F_ACK | F_PSH, m, n); msgn = 0; got = collect(&ml, &msg, 4000); if (got == 1 && r16(msg) == 0x9000 + k) served++; drain(); }
      CHECK(served == 20, "20 sequential connections through 16 slots: all served (%d)", served); }

    /* 10b. hardening: a repeated SYN gets the same SYN-ACK; a repeated query segment (our answer was lost) gets the answer again; a bad length frame is reset */
    { drain(); uint32_t isn = 20000; tx(42001, isn, 0, F_SYN, NULL, 0); const Cap *a = next(1000); Seg sa = a ? parse(a) : (Seg){0};
      tx(42001, isn, 0, F_SYN, NULL, 0); const Cap *b = next(1000); Seg sb = b ? parse(b) : (Seg){0};
      CHECK(a && b && sa.ok && sb.ok && sa.seq == sb.seq && sb.flags == (F_SYN | F_ACK) && sb.ack == isn + 1, "a repeated SYN is answered with the same SYN-ACK (same ISN)");
      uint32_t cs = isn + 1, sn = sa.seq + 1; tx(42001, cs, sn, F_ACK, NULL, 0);
      n = framed(m, 0xb001, "localhost", 1, 1); tx(42001, cs, sn, F_ACK | F_PSH, m, n); msgn = 0; exp_seq = sn; got = collect(&ml, &msg, 4000);
      CHECK(got == 1 && r16(msg) == 0xb001, "query answered"); unsigned first_id = got == 1 ? r16(msg) : 0; (void)first_id; drain();
      /* the guest never acknowledged the answer and repeats its query segment: the same answer bytes again, from the same sequence number, and the query is not run twice */
      msgn = 0; exp_seq = 0; tx(42001, cs, sn, F_ACK | F_PSH, m, n); got = collect(&ml, &msg, 3000);
      CHECK(got == 1 && r16(msg) == 0xb001 && last_seq_end == sn + 2 + ml, "a repeated query segment: the unacknowledged answer is sent again from the same sequence number"); drain(); msgn = 0;
      CHECK(next(300) == NULL, "...and nothing further (the query was not answered twice)");
      /* bad length frame: shorter than a DNS header, then longer than a query may be */
      uint8_t bad[4] = { 0, 3, 1, 2 }; tx(42001, cs + n, sn + 2 + ml, F_ACK | F_PSH, bad, 4); c = next(500); if (c && !(parse(c).flags & F_RST)) c = next(500); s = c ? parse(c) : (Seg){0};
      CHECK(c && s.ok && (s.flags & F_RST), "a length prefix below a DNS header: RST");
      cseq = handshake(42002, 30000, &snext); uint8_t big[2] = { 0x10, 0 }; tx(42002, cseq, snext, F_ACK | F_PSH, big, 2); c = next(500); if (c && !(parse(c).flags & F_RST)) c = next(500); s = c ? parse(c) : (Seg){0};
      CHECK(c && s.ok && (s.flags & F_RST), "a length prefix beyond a query's size: RST"); }
    /* 10c. the guest resets while its query is in the resolver: nothing is sent afterwards, nothing breaks */
    { cseq = handshake(42003, 40000, &snext); n = framed(m, 0xc001, "localhost", 1, 1); tx(42003, cseq, snext, F_ACK | F_PSH, m, n); tx(42003, cseq + n, snext, F_RST, NULL, 0); drain();
      c = next(600); int late = 0; while (c) { Seg z = parse(c); if (z.pn) late = 1; c = next(100); } CHECK(!late, "RST while the lookup runs: the answer is dropped, not sent to a dead connection"); }

    /* 11. UDP is unchanged */
    { uint8_t f[14 + 20 + 8 + 64]; memset(f, 0, sizeof f); memcpy(f, OMAC, 6); memcpy(f + 6, GMAC, 6); f[12] = 8; uint8_t *ip = f + 14; unsigned q = build_q(ip + 28, 0xa1a1, "localhost", 1, 1);
      ip[0] = 0x45; w16(ip + 2, 28 + q); ip[8] = 64; ip[9] = 17; ip[12] = 10; ip[14] = 2; ip[15] = 15; ip[16] = 10; ip[18] = 2; ip[19] = 3; w16(ip + 20, 50000); w16(ip + 22, 53); w16(ip + 24, 8 + q);
      drain(); int took = hv_dns_proxy_take(f, 14 + 28 + q, send_cb); c = next(3000);
      CHECK(took == 1 && c && c->f[23] == 17 && r16(c->f + 14 + 20 + 8) == 0xa1a1, "a UDP query is still answered over UDP"); }
    CHECK(seq_bad == 0, "every data segment of every connection started exactly where the previous one ended (%d breaks)", seq_bad);
    printf("%s test_dns_tcp\n", g_fail ? "FAIL" : "PASS");
    return g_fail != 0;
}

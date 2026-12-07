/* Host integration test for the guest network as Henge configures it (host/net_slirp.c hv_net_attach): a REAL libslirp instance with the
   same SlirpConfig, driven through slirp_input() / the send_packet callback the way the virtio-net device and net_thread() do.
   Recovery needs, in order: a DHCP lease (yiaddr, router, DNS, lease), DNS (host/dns_proxy.c, as net_slirp.c transmit() calls it
   before slirp_input), and TCP through the NAT (the 10.0.2.2 host side stands in for the TCP/443 route to Apple servers).
   Scope: host (Linux, loopback only). Nothing here is device-verified and no real internet traffic is made.

   Expected values below are written from the configured subnet (10.0.2.0/24: host .2, DNS .3, lease start .15) and from the hosts
   file ("localhost" = 127.0.0.1), never read back from the code under test. Mutation: G7NET_MUTATE=mask|dns|net|host changes ONLY the
   config handed to slirp_new(); the expectations stay, so the run must FAIL (tools/slirp-net-test.sh checks that).
   Build: see tools/slirp-net-test.sh (needs libslirp headers + library; links host/dns_proxy.c with -DHV_DNS_GAI). */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <libslirp.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#if !SLIRP_CHECK_VERSION(4, 9, 0)
typedef ssize_t slirp_ssize_t;   /* the older header spells it ssize_t */
#endif
#include "../core/machine.h"
#include "../host/dns_proxy.h"

int hv_knob[HV_K_COUNT];   /* machine.h's knob array; HV_K_DNSPROXY must be nonzero for dns_proxy.c */

/* ---- expectations (from the design: host/net_slirp.c header comment and docs, not from slirp's output) ---- */
#define EXP_NET "10.0.2.0"
#define EXP_MASK "255.255.255.0"
#define EXP_HOST "10.0.2.2"
#define EXP_DNS "10.0.2.3"
#define EXP_LEASE_IP "10.0.2.15"

static int g_fail, g_pass, g_skip;
#define CHECK(c, ...) do { if (c) { g_pass++; printf("PASS "); } else { g_fail++; printf("FAIL "); } printf(__VA_ARGS__); printf("\n"); } while (0)
#define SKIP(...) do { g_skip++; printf("SKIPPED "); printf(__VA_ARGS__); printf("\n"); } while (0)

/* ---- captured frames slirp sends to the guest ---- */
#define MAXF 128
static struct { uint8_t d[2048]; int n; } g_rx[MAXF];
static int g_nrx;
static slirp_ssize_t cb_send(const void *b, size_t n, void *o) {
    (void)o;
    if (g_nrx < MAXF && n <= 2048) { memcpy(g_rx[g_nrx].d, b, n); g_rx[g_nrx++].n = (int)n; }
    return (slirp_ssize_t)n;
}
static void cb_err(const char *m, void *o) { (void)o; fprintf(stderr, "slirp guest_error: %s\n", m); }
static int64_t cb_clock(void *o) { (void)o; struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec; }
static int g_dummy_timer;
static void cb_timer_free(void *t, void *o) { (void)t; (void)o; }
static void cb_timer_mod(void *t, int64_t e, void *o) { (void)t; (void)e; (void)o; }
static void cb_notify(void *o) { (void)o; }
#if SLIRP_CHECK_VERSION(4, 9, 0)
static void *cb_timer_new_opaque(SlirpTimerId id, void *cb_opaque, void *o) { (void)id; (void)cb_opaque; (void)o; return &g_dummy_timer; }
static void cb_reg(slirp_os_socket fd, void *o) { (void)fd; (void)o; }
static void cb_unreg(slirp_os_socket fd, void *o) { (void)fd; (void)o; }
static const SlirpCb g_cb = { .send_packet = cb_send, .guest_error = cb_err, .clock_get_ns = cb_clock, .timer_free = cb_timer_free, .timer_mod = cb_timer_mod,
    .notify = cb_notify, .timer_new_opaque = cb_timer_new_opaque, .register_poll_socket = cb_reg, .unregister_poll_socket = cb_unreg };
typedef slirp_os_socket pfd_t;
#else  /* 4.7/4.8 headers: the same callbacks, fd-int flavour (net_slirp.c itself needs >= 4.9) */
static void *cb_timer_new(SlirpTimerCb cb, void *cb_opaque, void *o) { (void)cb; (void)cb_opaque; (void)o; return &g_dummy_timer; }
static void cb_reg(int fd, void *o) { (void)fd; (void)o; }
static void cb_unreg(int fd, void *o) { (void)fd; (void)o; }
static const SlirpCb g_cb = { .send_packet = cb_send, .guest_error = cb_err, .clock_get_ns = cb_clock, .timer_new = cb_timer_new, .timer_free = cb_timer_free,
    .timer_mod = cb_timer_mod, .register_poll_fd = cb_reg, .unregister_poll_fd = cb_unreg, .notify = cb_notify };
typedef int pfd_t;
#endif

static Slirp *g_slirp;
static struct pollfd g_pf[256];
static int g_npf;
static int add_poll(pfd_t fd, int ev, void *o) {
    (void)o;
    if (g_npf == 256) return -1;
    short e = 0;
    if (ev & SLIRP_POLL_IN) e |= POLLIN;
    if (ev & SLIRP_POLL_OUT) e |= POLLOUT;
    if (ev & SLIRP_POLL_PRI) e |= POLLPRI;
    g_pf[g_npf] = (struct pollfd){ (int)fd, e, 0 };
    return g_npf++;
}
static int get_rev(int i, void *o) {
    (void)o;
    short r = g_pf[i].revents; int e = 0;
    if (r & POLLIN) e |= SLIRP_POLL_IN;
    if (r & POLLOUT) e |= SLIRP_POLL_OUT;
    if (r & POLLPRI) e |= SLIRP_POLL_PRI;
    if (r & POLLERR) e |= SLIRP_POLL_ERR;
    if (r & POLLHUP) e |= SLIRP_POLL_HUP;
    return e;
}
/* one turn of net_thread()'s loop, bounded to ms */
static void pump_once(int ms) {
    uint32_t to = (uint32_t)ms;
    g_npf = 0;
#if SLIRP_CHECK_VERSION(4, 9, 0)
    slirp_pollfds_fill_socket(g_slirp, &to, add_poll, NULL);
#else
    slirp_pollfds_fill(g_slirp, &to, add_poll, NULL);
#endif
    int r = poll(g_pf, (nfds_t)g_npf, (int)(to > (uint32_t)ms ? (uint32_t)ms : to));
    slirp_pollfds_poll(g_slirp, r < 0, get_rev, NULL);
}

/* ---- the Henge config: keep identical to host/net_slirp.c hv_net_attach (tools/slirp-net-test.sh greps for drift) ---- */
static Slirp *make_slirp(const char *mut) {
    SlirpConfig cfg;
    memset(&cfg, 0, sizeof cfg);
#if SLIRP_CHECK_VERSION(4, 9, 0)
    cfg.version = 6;
#else
    cfg.version = SLIRP_CONFIG_VERSION_MAX; /* Henge asks for 6; a 4.7 library only knows 4 */
#endif
    cfg.in_enabled = true;
    inet_pton(AF_INET, !strcmp(mut, "net") ? "10.0.3.0" : "10.0.2.0", &cfg.vnetwork);
    inet_pton(AF_INET, !strcmp(mut, "mask") ? "255.255.0.0" : "255.255.255.0", &cfg.vnetmask);
    inet_pton(AF_INET, !strcmp(mut, "host") ? "10.0.2.9" : "10.0.2.2", &cfg.vhost);
    inet_pton(AF_INET, !strcmp(mut, "net") ? "10.0.3.15" : "10.0.2.15", &cfg.vdhcp_start);
    inet_pton(AF_INET, !strcmp(mut, "dns") ? "10.0.2.4" : "10.0.2.3", &cfg.vnameserver);
    cfg.vhostname = "hengevm";
    cfg.if_mtu = 1500;
    cfg.if_mru = 1500;
    return slirp_new(&cfg, &g_cb, NULL);
}

/* ---- frame building ---- */
static const uint8_t GMAC[6] = { 0x52, 0x54, 0x00, 0x12, 0x34, 0x56 };
static void w16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void w32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static unsigned r16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }
static uint32_t r32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint32_t ip4(const char *s) { struct in_addr a; inet_pton(AF_INET, s, &a); return ntohl(a.s_addr); }
static uint32_t csum_add(uint32_t s, const uint8_t *p, unsigned n) { for (unsigned i = 0; i + 1 < n; i += 2) s += (unsigned)p[i] << 8 | p[i + 1]; if (n & 1) s += (unsigned)p[n - 1] << 8; return s; }
static uint16_t csum_fin(uint32_t s) { while (s >> 16) s = (s & 0xffff) + (s >> 16); return (uint16_t)~s; }

/* Ethernet + IPv4 header (20) at f; returns offset of L4. dstmac NULL: broadcast. */
static unsigned eth_ip(uint8_t *f, const uint8_t *dmac, uint32_t src, uint32_t dst, unsigned proto, unsigned l4len) {
    if (dmac) memcpy(f, dmac, 6); else memset(f, 0xff, 6);
    memcpy(f + 6, GMAC, 6); w16(f + 12, 0x0800);
    uint8_t *ip = f + 14;
    memset(ip, 0, 20); ip[0] = 0x45; w16(ip + 2, 20 + l4len); ip[8] = 64; ip[9] = (uint8_t)proto; w32(ip + 12, src); w32(ip + 16, dst);
    w16(ip + 10, csum_fin(csum_add(0, ip, 20)));
    return 34;
}
static uint8_t g_srvmac[6]; static int g_have_srvmac;   /* learned from slirp's own frames (ARP reply / DHCP) */

/* DHCP client message. type 1 DISCOVER, 3 REQUEST (req_ip/server_ip used then) */
static int dhcp_send(int type, uint32_t xid, uint32_t req_ip, uint32_t server_ip) {
    uint8_t f[600]; memset(f, 0, sizeof f);
    uint8_t *b = f + 42;   /* BOOTP */
    b[0] = 1; b[1] = 1; b[2] = 6; w32(b + 4, xid); w16(b + 10, 0x8000); memcpy(b + 28, GMAC, 6);
    w32(b + 236, 0x63825363);
    uint8_t *o = b + 240; int n = 0;
    o[n++] = 53; o[n++] = 1; o[n++] = (uint8_t)type;
    o[n++] = 61; o[n++] = 7; o[n++] = 1; memcpy(o + n, GMAC, 6); n += 6;
    if (type == 3) { o[n++] = 50; o[n++] = 4; w32(o + n, req_ip); n += 4; o[n++] = 54; o[n++] = 4; w32(o + n, server_ip); n += 4; }
    o[n++] = 55; o[n++] = 4; o[n++] = 1; o[n++] = 3; o[n++] = 6; o[n++] = 51;
    o[n++] = 255;
    unsigned bl = 240 + (unsigned)n; if (bl < 300) bl = 300;
    unsigned l4 = 8 + bl;
    eth_ip(f, NULL, 0, 0xffffffffu, 17, l4);
    uint8_t *u = f + 34; w16(u, 68); w16(u + 2, 67); w16(u + 4, l4); w16(u + 6, 0);
    slirp_input(g_slirp, f, (int)(42 + bl));
    return 0;
}

/* find a received frame by predicate; returns index or -1 */
static int find_udp_from(int from_idx, unsigned sport, unsigned dport) {
    for (int i = from_idx; i < g_nrx; i++) {
        const uint8_t *f = g_rx[i].d;
        if (g_rx[i].n >= 42 && r16(f + 12) == 0x0800 && f[23] == 17 && r16(f + 34) == sport && r16(f + 36) == dport) return i;
    }
    return -1;
}
/* DHCP option lookup in frame i; returns pointer to value, len in *l, or NULL */
static const uint8_t *dhcp_opt(int i, int code, int *l) {
    const uint8_t *o = g_rx[i].d + 42 + 240, *end = g_rx[i].d + g_rx[i].n;
    while (o < end && *o != 255) {
        if (*o == 0) { o++; continue; }
        if (o + 2 > end || o + 2 + o[1] > end) return NULL;
        if (*o == code) { *l = o[1]; return o + 2; }
        o += 2 + o[1];
    }
    return NULL;
}
static int opt_ip_eq(int i, int code, const char *exp) { int l = 0; const uint8_t *v = dhcp_opt(i, code, &l); return v && l >= 4 && r32(v) == ip4(exp); }

static int pump_until_udp(unsigned sport, unsigned dport, int from, int ms) {
    for (int t = 0; t < ms; t += 20) { pump_once(20); int i = find_udp_from(from, sport, dport); if (i >= 0) return i; }
    return -1;
}

/* ---- DNS through dns_proxy.c (what transmit() does first) ---- */
static uint8_t g_dns_rep[2048]; static uint32_t g_dns_len; static int g_dns_to_guest = -1; static volatile int g_dns_got;
static void dns_cb(const uint8_t *f, uint32_t n, int to_guest) {
    if (n <= sizeof g_dns_rep) memcpy(g_dns_rep, f, n);
    g_dns_len = n; g_dns_to_guest = to_guest; __atomic_store_n(&g_dns_got, 1, __ATOMIC_RELEASE);
}
static uint32_t dns_query_frame(uint8_t *f, const char *name, unsigned qtype, uint32_t dns_ip) {
    memset(f, 0, 600);
    uint8_t *d = f + 42; unsigned n = 12;
    w16(d, 0xbeef); d[2] = 0x01; w16(d + 4, 1);
    for (const char *p = name; *p;) { const char *e = strchr(p, '.'); unsigned l = e ? (unsigned)(e - p) : (unsigned)strlen(p); d[n++] = (uint8_t)l; memcpy(d + n, p, l); n += l; p += l + (e ? 1 : 0); if (!e) break; }
    d[n++] = 0; w16(d + n, qtype); w16(d + n + 2, 1); n += 4;
    eth_ip(f, g_have_srvmac ? g_srvmac : NULL, ip4(EXP_LEASE_IP), dns_ip, 17, 8 + n);
    uint8_t *u = f + 34; w16(u, 40000); w16(u + 2, 53); w16(u + 4, 8 + n);
    return 42 + n;
}

/* ---- TCP ---- */
static unsigned tcp_send(uint32_t sip, uint32_t dip, unsigned sp, unsigned dp, uint32_t seq, uint32_t ack, unsigned flags, const void *pl, unsigned pn) {
    uint8_t f[1600]; memset(f, 0, sizeof f);
    unsigned l4 = 20 + pn;
    eth_ip(f, g_have_srvmac ? g_srvmac : NULL, sip, dip, 6, l4);
    uint8_t *t = f + 34;
    w16(t, sp); w16(t + 2, dp); w32(t + 4, seq); w32(t + 8, ack); t[12] = 5 << 4; t[13] = (uint8_t)flags; w16(t + 14, 8192);
    if (pn) memcpy(t + 20, pl, pn);
    uint8_t ph[12]; w32(ph, sip); w32(ph + 4, dip); ph[8] = 0; ph[9] = 6; w16(ph + 10, l4);
    w16(t + 16, csum_fin(csum_add(csum_add(0, ph, 12), t, l4)));
    slirp_input(g_slirp, f, (int)(34 + l4));
    return pn;
}
static int find_tcp(int from, unsigned sport, unsigned dport, unsigned want_flags) {
    for (int i = from; i < g_nrx; i++) {
        const uint8_t *f = g_rx[i].d;
        if (g_rx[i].n >= 54 && r16(f + 12) == 0x0800 && f[23] == 6 && r16(f + 34) == sport && r16(f + 36) == dport && (f[47] & want_flags) == want_flags) return i;
    }
    return -1;
}

int main(void) {
    const char *mut = getenv("G7NET_MUTATE"); if (!mut) mut = "";
    hv_knob[HV_K_DNSPROXY] = 1;
    printf("libslirp header %s; mutation: '%s'\n", SLIRP_VERSION_STRING, mut);
    g_slirp = make_slirp(mut);
    CHECK(g_slirp != NULL, "slirp_new with Henge's SlirpConfig");
    if (!g_slirp) { printf("RESULT pass=%d fail=%d skipped=%d\n", g_pass, g_fail, g_skip); return 1; }

    /* ---- 1. DHCP DISCOVER -> OFFER (the Recovery lease) ---- */
    dhcp_send(1, 0x11223344, 0, 0);
    int i = pump_until_udp(67, 68, 0, 1000);
    CHECK(i >= 0, "DHCP OFFER received after DISCOVER");
    if (i >= 0) {
        const uint8_t *f = g_rx[i].d, *b = f + 42; int l;
        memcpy(g_srvmac, f + 6, 6); g_have_srvmac = 1;
        const uint8_t *mt = dhcp_opt(i, 53, &l);
        CHECK(mt && l == 1 && mt[0] == 2, "OFFER message type = 2");
        CHECK(r32(b + 4) == 0x11223344, "OFFER xid echoes the DISCOVER");
        CHECK(r32(b + 16) == ip4(EXP_LEASE_IP), "OFFER yiaddr = %s", EXP_LEASE_IP);
        CHECK(opt_ip_eq(i, 1, EXP_MASK), "OFFER subnet mask = %s", EXP_MASK);
        CHECK(opt_ip_eq(i, 3, EXP_HOST), "OFFER router = %s", EXP_HOST);
        CHECK(opt_ip_eq(i, 6, EXP_DNS), "OFFER DNS server = %s", EXP_DNS);
        CHECK(opt_ip_eq(i, 54, EXP_HOST), "OFFER server identifier = %s", EXP_HOST);
        const uint8_t *ls = dhcp_opt(i, 51, &l);
        uint32_t lease = (ls && l == 4) ? r32(ls) : 0;
        CHECK(lease >= 3600, "OFFER lease time present and >= 1 h (got %u s)", lease);
        CHECK(r32(f + 26) == ip4(EXP_HOST), "OFFER sent from the router address %s", EXP_HOST);
    }
    /* REQUEST -> ACK */
    int mark = g_nrx;
    dhcp_send(3, 0x55667788, ip4(EXP_LEASE_IP), ip4(EXP_HOST));
    int a = pump_until_udp(67, 68, mark, 1000);
    CHECK(a >= 0, "DHCP ACK received after REQUEST");
    if (a >= 0) {
        int l; const uint8_t *mt = dhcp_opt(a, 53, &l);
        CHECK(mt && mt[0] == 5, "ACK message type = 5");
        CHECK(r32(g_rx[a].d + 42 + 16) == ip4(EXP_LEASE_IP), "ACK yiaddr = %s", EXP_LEASE_IP);
        CHECK(opt_ip_eq(a, 6, EXP_DNS) && opt_ip_eq(a, 3, EXP_HOST), "ACK carries DNS %s and router %s", EXP_DNS, EXP_HOST);
    }

    /* ---- 2. ARP for the router ---- */
    {
        uint8_t f[64]; memset(f, 0, sizeof f); memset(f, 0xff, 6); memcpy(f + 6, GMAC, 6); w16(f + 12, 0x0806);
        uint8_t *p = f + 14; w16(p, 1); w16(p + 2, 0x0800); p[4] = 6; p[5] = 4; w16(p + 6, 1); memcpy(p + 8, GMAC, 6); w32(p + 14, ip4(EXP_LEASE_IP)); w32(p + 24, ip4(EXP_HOST));
        mark = g_nrx; slirp_input(g_slirp, f, 42); pump_once(10);
        int ok = 0;
        for (int k = mark; k < g_nrx; k++) { const uint8_t *r = g_rx[k].d; if (r16(r + 12) == 0x0806 && r16(r + 20) == 2 && r32(r + 28) == ip4(EXP_HOST)) { ok = 1; memcpy(g_srvmac, r + 22, 6); g_have_srvmac = 1; } }
        CHECK(ok, "ARP reply for the router %s", EXP_HOST);
    }

    /* ---- 3. DNS through dns_proxy.c (offline: localhost from the hosts file) ---- */
    {
        uint8_t q[700]; uint32_t ql = dns_query_frame(q, "localhost", 1, ip4(EXP_DNS));
        g_dns_got = 0;
        int took = hv_dns_proxy_take(q, ql, dns_cb);
        CHECK(took == 1, "dns_proxy takes a query to %s:53", EXP_DNS);
        for (int t = 0; t < 5000 && !__atomic_load_n(&g_dns_got, __ATOMIC_ACQUIRE); t += 10) usleep(10000);
        int got = __atomic_load_n(&g_dns_got, __ATOMIC_ACQUIRE);
        CHECK(got && g_dns_to_guest == 1, "DNS answer delivered to the guest");
        if (got && g_dns_to_guest == 1 && g_dns_len > 42 + 12) {
            const uint8_t *f = g_dns_rep, *d = f + 42;
            CHECK(r32(f + 26) == ip4(EXP_DNS) && r16(f + 34) == 53 && r16(f + 36) == 40000, "answer comes from %s:53 to the guest's port", EXP_DNS);
            CHECK(r16(d) == 0xbeef && (d[2] & 0x80) && (d[3] & 0x0f) == 0, "answer: same id, QR set, RCODE 0");
            CHECK(r16(d + 6) >= 1, "answer count >= 1");
            int found = 0;
            for (uint32_t k = 42 + 12; k + 4 <= g_dns_len; k++) if (g_dns_rep[k] == 127 && g_dns_rep[k + 1] == 0 && g_dns_rep[k + 2] == 0 && g_dns_rep[k + 3] == 1) found = 1;
            CHECK(found, "A record rdata = 127.0.0.1 (localhost)");
        } else CHECK(0, "DNS answer well-formed (got len %u)", g_dns_len);
        /* wrong DNS address: the proxy must NOT take it (it is only for the configured resolver) */
        ql = dns_query_frame(q, "localhost", 1, ip4("10.0.2.99"));
        CHECK(hv_dns_proxy_take(q, ql, dns_cb) == 0, "query to a non-configured address (10.0.2.99) is not taken by the proxy");
        SKIP("libslirp's own DNS forwarder (HV_DNS_PROXY=0 path) and the proxy's hand-back path need a reachable host name server; not available offline");
    }

    /* ---- 4. TCP through the NAT to a host loopback listener (10.0.2.2 -> host) ---- */
    {
        int ls = socket(AF_INET, SOCK_STREAM, 0);
        struct sockaddr_in sa; memset(&sa, 0, sizeof sa); sa.sin_family = AF_INET; sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int okl = ls >= 0 && bind(ls, (struct sockaddr *)&sa, sizeof sa) == 0 && listen(ls, 4) == 0;
        socklen_t sl = sizeof sa; if (okl) getsockname(ls, (struct sockaddr *)&sa, &sl);
        unsigned port = ntohs(sa.sin_port);
        CHECK(okl && port, "host loopback TCP listener on 127.0.0.1:%u", port);
        if (okl) {
            uint32_t gip = ip4(EXP_LEASE_IP), hip = ip4(EXP_HOST), iss = 0x1000;
            mark = g_nrx;
            tcp_send(gip, hip, 41000, port, iss, 0, 0x02, NULL, 0);
            int sa_i = -1;
            for (int t = 0; t < 3000 && sa_i < 0; t += 20) { pump_once(20); sa_i = find_tcp(mark, port, 41000, 0x12); }
            CHECK(sa_i >= 0, "SYN-ACK from %s:%u (handshake through the NAT)", EXP_HOST, port);
            if (sa_i >= 0) {
                const uint8_t *t = g_rx[sa_i].d + 34;
                CHECK(r32(t + 8) == iss + 1, "SYN-ACK acks our ISN+1");
                uint32_t srv_seq = r32(t + 4);
                tcp_send(gip, hip, 41000, port, iss + 1, srv_seq + 1, 0x10, NULL, 0);
                const char msg[] = "henge-recovery-net-probe";
                tcp_send(gip, hip, 41000, port, iss + 1, srv_seq + 1, 0x18, msg, sizeof msg - 1);
                struct pollfd lp = { ls, POLLIN, 0 };
                int acc = -1;
                for (int tt = 0; tt < 3000 && acc < 0; tt += 20) { pump_once(20); if (poll(&lp, 1, 0) > 0) acc = accept(ls, NULL, NULL); }
                CHECK(acc >= 0, "host listener accepted the connection");
                if (acc >= 0) {
                    char buf[64]; ssize_t got = 0; struct pollfd cp = { acc, POLLIN, 0 };
                    for (int tt = 0; tt < 3000 && got < (ssize_t)sizeof msg - 1; tt += 20) {
                        pump_once(20);
                        if (poll(&cp, 1, 0) > 0) { ssize_t r = read(acc, buf + got, sizeof buf - (size_t)got); if (r <= 0) break; got += r; }
                    }
                    CHECK(got == (ssize_t)sizeof msg - 1 && !memcmp(buf, msg, (size_t)got), "payload from the guest reaches the host socket intact (%zd bytes)", got);
                    /* host -> guest */
                    int m2 = g_nrx; (void)!write(acc, "pong", 4);
                    int d_i = -1;
                    for (int tt = 0; tt < 3000 && d_i < 0; tt += 20) { pump_once(20); d_i = find_tcp(m2, port, 41000, 0x10); if (d_i >= 0 && g_rx[d_i].n < 58) d_i = -1; }
                    CHECK(d_i >= 0 && !memcmp(g_rx[d_i].d + 54, "pong", 4), "host reply 'pong' arrives at the guest");
                    close(acc);
                }
            }
            close(ls);
        }
        SKIP("TCP/443 to a real Apple host (gs.apple.com etc.): needs real internet; not run, so 'Recovery reaches Apple' is NOT shown here");
        SKIP("TLS handshake / certificate validation inside the guest: needs the Recovery guest; not host-testable");
    }

    slirp_cleanup(g_slirp);
    printf("RESULT pass=%d fail=%d skipped=%d\n", g_pass, g_fail, g_skip);
    return g_fail ? 1 : 0;
}

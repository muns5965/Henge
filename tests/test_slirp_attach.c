/* Host test of the guest network THROUGH THE REAL hv_net_attach (host/net_slirp.c compiled unchanged, with its own net thread, queues, hv_dns_proxy_take hook and
   share route). The virtio-net device is replaced by a 4-line stub: frames the "guest" sends go in through n.transmit (exactly as hv_virtio_net does), frames for
   the guest come out through hv_virtio_net_receive (captured here) after hv_net_poll().

   Covered: DHCP lease; DNS (a) via dns_proxy.c/getaddrinfo ("localhost" from the hosts file) and (b) via libslirp's forwarder to a LOCAL FAKE UDP RESOLVER on
   127.0.0.1:53 (resolv.conf is bind-mounted inside a private user+mount+net namespace by tools/slirp-net-test.sh; nothing leaves the box); TCP to the gateway
   10.0.2.2:443 forwarded to a LOCAL plain-TCP echo listener standing in for TCP/443 (NOT real TLS, NOT real internet); the 10.0.2.4:80 share route; link drop
   (peer FIN, refused connection while the listener is down, reconnect when it is back, DHCP renewal keeps the lease).
   Expectations are written from the subnet literals (10.0.2.0/24: host .2, DNS .3, share .4, lease .15) and from the fake servers' own data, never from net_slirp.c
   output. Scope: host (Linux), libslirp as found by the build (see header line); nothing here is device-verified.
   Build/run: tools/slirp-net-test.sh (needs tests/slirp_compat47.h only when libslirp < 4.9). */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <libslirp.h>
#include <sys/resource.h>
#include "../core/machine.h"
#include "../host/net_slirp.h"
#include "../host/dns_proxy.h"

int hv_knob[HV_K_COUNT];
/* linker seam: tools/slirp-net-test.sh links with -Wl,--wrap=pthread_create; fails exactly the call made while g_fail_thread is set */
static volatile int g_fail_thread;
int __real_pthread_create(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
int __wrap_pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*fn)(void *), void *arg) { if (g_fail_thread) return EAGAIN; return __real_pthread_create(t, a, fn, arg); }
static volatile int g_wakes;
void hv_machine_wake(HvMachine *m) { (void)m; __atomic_fetch_add(&g_wakes, 1, __ATOMIC_RELAXED); }

#define MAXF 512
static struct { uint8_t d[2048]; int n; } g_rx[MAXF];
static int g_nrx;
static int g_rx_ok = 1;   /* the stub's "guest has a receive buffer posted" */
int hv_virtio_net_receive(HvVirtioNet *n, const uint8_t *f, uint32_t len) {
    (void)n;
    if (!g_rx_ok) return 0;
    if (g_nrx < MAXF && len <= 2048) { memcpy(g_rx[g_nrx].d, f, len); g_rx[g_nrx++].n = (int)len; }
    return 1;
}

static int g_fail, g_pass, g_skip;
#define CHECK(c, ...) do { if (c) { g_pass++; printf("PASS "); } else { g_fail++; printf("FAIL "); } printf(__VA_ARGS__); printf("\n"); fflush(stdout); } while (0)
#define SKIP(...) do { g_skip++; printf("SKIPPED "); printf(__VA_ARGS__); printf("\n"); fflush(stdout); } while (0)

/* literals from the design (host/net_slirp.c header comment, host/share.h) */
#define EXP_MASK "255.255.255.0"
#define EXP_HOST "10.0.2.2"
#define EXP_DNS "10.0.2.3"
#define EXP_SHARE "10.0.2.4"
#define EXP_LEASE_IP "10.0.2.15"

static HvVirtioNet g_net;
static const uint8_t GMAC[6] = { 0x52, 0x54, 0x00, 0x12, 0x34, 0x56 };
static uint8_t g_srvmac[6]; static int g_have_srvmac;
static void w16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void w32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static unsigned r16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }
static uint32_t r32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint32_t ip4(const char *s) { struct in_addr a; inet_pton(AF_INET, s, &a); return ntohl(a.s_addr); }
static uint32_t csum_add(uint32_t s, const uint8_t *p, unsigned n) { for (unsigned i = 0; i + 1 < n; i += 2) s += (unsigned)p[i] << 8 | p[i + 1]; if (n & 1) s += (unsigned)p[n - 1] << 8; return s; }
static uint16_t csum_fin(uint32_t s) { while (s >> 16) s = (s & 0xffff) + (s >> 16); return (uint16_t)~s; }

static void guest_tx(const uint8_t *f, unsigned n) { g_net.transmit(g_net.opaque, f, n); }
/* the CPU thread's tick: hand queued frames to the device, then wait a little */
static void pump(int ms) { for (int t = 0; t < ms; t += 5) { hv_net_poll(); usleep(5000); } hv_net_poll(); }

static unsigned eth_ip(uint8_t *f, const uint8_t *dmac, uint32_t src, uint32_t dst, unsigned proto, unsigned l4len) {
    if (dmac) memcpy(f, dmac, 6); else memset(f, 0xff, 6);
    memcpy(f + 6, GMAC, 6); w16(f + 12, 0x0800);
    uint8_t *ip = f + 14;
    memset(ip, 0, 20); ip[0] = 0x45; w16(ip + 2, 20 + l4len); ip[8] = 64; ip[9] = (uint8_t)proto; w32(ip + 12, src); w32(ip + 16, dst);
    w16(ip + 10, csum_fin(csum_add(0, ip, 20)));
    return 34;
}
static void dhcp_send(int type, uint32_t xid, uint32_t ciaddr, uint32_t req_ip, uint32_t server_ip) {
    uint8_t f[600]; memset(f, 0, sizeof f);
    uint8_t *b = f + 42;
    b[0] = 1; b[1] = 1; b[2] = 6; w32(b + 4, xid); w16(b + 10, 0x8000); w32(b + 12, ciaddr); memcpy(b + 28, GMAC, 6);
    w32(b + 236, 0x63825363);
    uint8_t *o = b + 240; int n = 0;
    o[n++] = 53; o[n++] = 1; o[n++] = (uint8_t)type;
    o[n++] = 61; o[n++] = 7; o[n++] = 1; memcpy(o + n, GMAC, 6); n += 6;
    if (type == 3) { o[n++] = 50; o[n++] = 4; w32(o + n, req_ip); n += 4; o[n++] = 54; o[n++] = 4; w32(o + n, server_ip); n += 4; }
    o[n++] = 55; o[n++] = 4; o[n++] = 1; o[n++] = 3; o[n++] = 6; o[n++] = 51;
    o[n++] = 255;
    unsigned bl = 240 + (unsigned)n; if (bl < 300) bl = 300;
    unsigned l4 = 8 + bl;
    eth_ip(f, NULL, ciaddr, 0xffffffffu, 17, l4);
    uint8_t *u = f + 34; w16(u, 68); w16(u + 2, 67); w16(u + 4, l4);
    guest_tx(f, 42 + bl);
}
static int find_udp_from(int from, unsigned sport, unsigned dport) {
    for (int i = from; i < g_nrx; i++) {
        const uint8_t *f = g_rx[i].d;
        if (g_rx[i].n >= 42 && r16(f + 12) == 0x0800 && f[23] == 17 && r16(f + 34) == sport && r16(f + 36) == dport) return i;
    }
    return -1;
}
static int wait_udp(unsigned sport, unsigned dport, int from, int ms) {
    for (int t = 0; t < ms; t += 20) { pump(20); int i = find_udp_from(from, sport, dport); if (i >= 0) return i; }
    return -1;
}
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

/* ---- TCP ---- */
static void tcp_tx(uint32_t sip, uint32_t dip, unsigned sp, unsigned dp, uint32_t seq, uint32_t ack, unsigned flags, const void *pl, unsigned pn) {
    uint8_t f[1600]; memset(f, 0, sizeof f);
    unsigned l4 = 20 + pn;
    eth_ip(f, g_have_srvmac ? g_srvmac : NULL, sip, dip, 6, l4);
    uint8_t *t = f + 34;
    w16(t, sp); w16(t + 2, dp); w32(t + 4, seq); w32(t + 8, ack); t[12] = 5 << 4; t[13] = (uint8_t)flags; w16(t + 14, 8192);
    if (pn) memcpy(t + 20, pl, pn);
    uint8_t ph[12]; w32(ph, sip); w32(ph + 4, dip); ph[8] = 0; ph[9] = 6; w16(ph + 10, l4);
    w16(t + 16, csum_fin(csum_add(csum_add(0, ph, 12), t, l4)));
    guest_tx(f, 34 + l4);
}
/* a received TCP frame from sip:sport to the guest port dport with all of `flags` set (mask 0 -> none required) */
static int find_tcp(int from, uint32_t sip, unsigned sport, unsigned dport, unsigned flags) {
    for (int i = from; i < g_nrx; i++) {
        const uint8_t *f = g_rx[i].d;
        if (g_rx[i].n >= 54 && r16(f + 12) == 0x0800 && f[23] == 6 && r32(f + 26) == sip && r16(f + 34) == sport && r16(f + 36) == dport && (f[47] & flags) == flags) return i;
    }
    return -1;
}
static int wait_tcp(int from, uint32_t sip, unsigned sport, unsigned dport, unsigned flags, int ms) {
    for (int t = 0; t < ms; t += 20) { pump(20); int i = find_tcp(from, sip, sport, dport, flags); if (i >= 0) return i; }
    return -1;
}
static unsigned tcp_payload(int i, const uint8_t **p) {
    const uint8_t *f = g_rx[i].d; unsigned ihl = (f[14] & 15) * 4u, tl = r16(f + 16), doff = (f[14 + ihl + 12] >> 4) * 4u;
    *p = f + 14 + ihl + doff; return tl - ihl - doff;
}
static int find_payload(int from, uint32_t sip, unsigned sport, unsigned dport, const char *data, unsigned n) {
    for (int k = from; k < g_nrx; k++) {
        int j = find_tcp(k, sip, sport, dport, 0x10); if (j < 0) return -1;
        const uint8_t *p; if (tcp_payload(j, &p) == n && !memcmp(p, data, n)) return j;
        k = j;
    }
    return -1;
}
typedef struct { uint32_t gip, rip; unsigned gp, rp; uint32_t seq, ack; } Conn;
/* handshake: returns 0 on SYN-ACK, -1 if none */
static int conn_open(Conn *c, uint32_t rip, unsigned rp, unsigned gp, uint32_t iss, int *synack_idx, int ms) {
    c->gip = ip4(EXP_LEASE_IP); c->rip = rip; c->gp = gp; c->rp = rp; c->seq = iss + 1;
    int mark = g_nrx;
    tcp_tx(c->gip, rip, gp, rp, iss, 0, 0x02, NULL, 0);
    int i = wait_tcp(mark, rip, rp, gp, 0x12, ms);
    if (synack_idx) *synack_idx = i;
    if (i < 0) return -1;
    c->ack = r32(g_rx[i].d + 38) + 1;
    tcp_tx(c->gip, rip, gp, rp, c->seq, c->ack, 0x10, NULL, 0);
    return 0;
}
static void conn_send(Conn *c, const void *pl, unsigned n) { tcp_tx(c->gip, c->rip, c->gp, c->rp, c->seq, c->ack, 0x18, pl, n); c->seq += n; }

/* ---- local servers ---- */
static int listen_tcp(unsigned port) {
    int s = socket(AF_INET, SOCK_STREAM, 0); int one = 1; setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); a.sin_port = htons((uint16_t)port);
    if (bind(s, (struct sockaddr *)&a, sizeof a) != 0 || listen(s, 4) != 0) { close(s); return -1; }
    return s;
}
static int accept_wait(int ls, int ms) { for (int t = 0; t < ms; t += 20) { pump(20); struct pollfd p = { ls, POLLIN, 0 }; if (poll(&p, 1, 0) > 0) return accept(ls, NULL, NULL); } return -1; }
static ssize_t read_wait(int fd, char *b, size_t cap, size_t want, int ms) {
    size_t got = 0; struct pollfd p = { fd, POLLIN, 0 };
    for (int t = 0; t < ms && got < want; t += 20) { pump(20); if (poll(&p, 1, 0) > 0) { ssize_t r = read(fd, b + got, cap - got); if (r <= 0) break; got += (size_t)r; } }
    return (ssize_t)got;
}

/* fake resolver: answers every UDP query with one A record, 192.0.2.77 (TEST-NET-1), and remembers the first question name */
static int g_res_fd = -1; static char g_res_name[256]; static volatile int g_res_hits;
static void *resolver_thread(void *u) {
    (void)u; uint8_t q[512];
    for (;;) {
        struct sockaddr_in from; socklen_t fl = sizeof from;
        ssize_t n = recvfrom(g_res_fd, q, sizeof q, 0, (struct sockaddr *)&from, &fl);
        if (n < 17) continue;
        if (!g_res_hits) { unsigned o = 12, k = 0; while (o < (unsigned)n && q[o] && k + 1 < sizeof g_res_name) { unsigned l = q[o++]; for (unsigned j = 0; j < l && o < (unsigned)n; j++) g_res_name[k++] = (char)q[o++]; g_res_name[k++] = '.'; } g_res_name[k] = 0; }
        uint8_t r[512]; memcpy(r, q, (size_t)n);
        unsigned qe = 12; while (qe < (unsigned)n && q[qe]) qe += q[qe] + 1u; qe += 5;   /* name + 0 + type + class */
        r[2] = 0x81; r[3] = 0x80; w16(r + 6, 1); w16(r + 8, 0); w16(r + 10, 0);
        unsigned o = qe; r[o++] = 0xc0; r[o++] = 0x0c; w16(r + o, 1); o += 2; w16(r + o, 1); o += 2; w32(r + o, 60); o += 4; w16(r + o, 4); o += 2; r[o++] = 192; r[o++] = 0; r[o++] = 2; r[o++] = 77;
        sendto(g_res_fd, r, o, 0, (struct sockaddr *)&from, fl);
        __atomic_fetch_add(&g_res_hits, 1, __ATOMIC_RELAXED);
    }
    return NULL;
}
static int start_fake_resolver(void) {
    g_res_fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a; memset(&a, 0, sizeof a); a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); a.sin_port = htons(53);
    if (g_res_fd < 0 || bind(g_res_fd, (struct sockaddr *)&a, sizeof a) != 0) return -1;
    pthread_t t; pthread_create(&t, NULL, resolver_thread, NULL); pthread_detach(t); return 0;
}
static uint32_t dns_query(const char *name, uint16_t id, unsigned sport) {
    uint8_t f[600]; memset(f, 0, sizeof f);
    uint8_t *d = f + 42; unsigned n = 12;
    w16(d, id); d[2] = 0x01; w16(d + 4, 1);
    for (const char *p = name; *p;) { const char *e = strchr(p, '.'); unsigned l = e ? (unsigned)(e - p) : (unsigned)strlen(p); d[n++] = (uint8_t)l; memcpy(d + n, p, l); n += l; p += l + (e ? 1 : 0); if (!e) break; }
    d[n++] = 0; w16(d + n, 1); w16(d + n + 2, 1); n += 4;
    eth_ip(f, g_have_srvmac ? g_srvmac : NULL, ip4(EXP_LEASE_IP), ip4(EXP_DNS), 17, 8 + n);
    uint8_t *u = f + 34; w16(u, (unsigned)sport); w16(u + 2, 53); w16(u + 4, 8 + n);
    guest_tx(f, 42 + n);
    return n;
}
static int lo_up(void) {
    int s = socket(AF_INET, SOCK_DGRAM, 0); struct ifreq r; memset(&r, 0, sizeof r); strcpy(r.ifr_name, "lo");
    if (s < 0 || ioctl(s, SIOCGIFFLAGS, &r) != 0) return -1;
    r.ifr_flags |= IFF_UP; int rc = ioctl(s, SIOCSIFFLAGS, &r); close(s); return rc;
}
static int has_answer_ip(int i, const uint8_t exp[4]) {
    for (int k = 42 + 12; k + 4 <= g_rx[i].n; k++) if (!memcmp(g_rx[i].d + k, exp, 4)) return 1;
    return 0;
}

#include <dirent.h>
static int count_threads(void) { int n = 0; DIR *d = opendir("/proc/self/task"); if (!d) return -1; struct dirent *e; while ((e = readdir(d))) if (e->d_name[0] != '.') n++; closedir(d); return n; }
int main(void) {
    printf("libslirp header %s\n", SLIRP_VERSION_STRING);
    int in_ns = getenv("G7ATT_NS") != NULL;
    hv_knob[HV_K_DNSPROXY] = 1;
    if (in_ns && lo_up() != 0) { printf("SKIPPED loopback could not be brought up in the namespace\n"); return 2; }
    /* share route target: a unix socket server (10.0.2.4:80 -> this) */
    char shp[108]; snprintf(shp, sizeof shp, "/tmp/g7att-share-%d.sock", (int)getpid());
    unlink(shp);
    int shs = socket(AF_UNIX, SOCK_STREAM, 0); struct sockaddr_un su; memset(&su, 0, sizeof su); su.sun_family = AF_UNIX; snprintf(su.sun_path, sizeof su.sun_path, "%s", shp);
    int share_ok = bind(shs, (struct sockaddr *)&su, sizeof su) == 0 && listen(shs, 2) == 0;
    hv_net_set_share_socket(share_ok ? shp : NULL);
    /* ---- 0. honest status (host/net_status.h): an attach that FAILS must say ATTACH_FAILED(reason), install nothing, and never look like success.
       Failure is injected for real: RLIMIT_NOFILE 0 makes pipe() fail inside hv_net_attach. ---- */
    { char sl[900]; HvVirtioNet dummy; memset(&dummy, 0, sizeof dummy);
      hv_net_status_set(HV_NET_REQUESTED, "");
      CHECK(hv_net_state() == HV_NET_REQUESTED, "before attach the state is REQUESTED (not OK)");
      struct rlimit old, zero; getrlimit(RLIMIT_NOFILE, &old); zero = old; zero.rlim_cur = 0; setrlimit(RLIMIT_NOFILE, &zero);   /* soft only: the hard limit would not come back */
      int frc = hv_net_attach(NULL, &dummy);
      setrlimit(RLIMIT_NOFILE, &old);
      hv_net_status_line_get(sl, sizeof sl);
      CHECK(frc != 0 && hv_net_state() == HV_NET_ATTACH_FAILED, "pipe() failure: attach returns an error and the state is ATTACH_FAILED");
      CHECK(strstr(sl, "reason=wake_pipe_failed") && strstr(sl, "evidence=none") && !strstr(sl, "state=ATTACH_OK"), "failure line names the reason and carries no evidence: %.110s", sl);
      CHECK(dummy.transmit == NULL && hv_net_counters_live() == 0, "failed attach installs no transmit hook and the counters stay not-live");
      { /* pthread_create failure (was ignored: reported as attached with no network thread). Injected through the linker (-Wl,--wrap=pthread_create, see tools/slirp-net-test.sh): the next call fails with EAGAIN. */
        HvVirtioNet d2; memset(&d2, 0, sizeof d2); g_fail_thread = 1; int prc = hv_net_attach(NULL, &d2); g_fail_thread = 0; hv_net_status_line_get(sl, sizeof sl);
        CHECK(prc != 0 && hv_net_state() == HV_NET_ATTACH_FAILED && strstr(sl, "reason=net_thread_create_failed") && d2.transmit == NULL && hv_net_counters_live() == 0, "thread creation failure: ATTACH_FAILED(net_thread_create_failed), no transmit hook, counters not live: %.100s", sl); }
      CHECK(hv_net_attach(NULL, NULL) != 0 && hv_net_state() == HV_NET_ATTACH_FAILED, "attach without a device is refused as ATTACH_FAILED"); }
    int rc = hv_net_attach(NULL, &g_net);
    CHECK(rc == 0, "hv_net_attach returns 0 (real net_slirp.c)");
    CHECK(g_net.transmit != NULL, "attach installs the device's transmit hook");
    CHECK(hv_net_state() == HV_NET_ATTACH_OK, "after the retry the state is ATTACH_OK (the failure above did not stick)");
    { char sl[900]; hv_net_status_line_get(sl, sizeof sl); CHECK(strstr(sl, "dhcp=none dns=none tcp=none tls=none evidence=none") != NULL, "ATTACH_OK alone shows no stage and no evidence: %.130s", sl); }
    CHECK(hv_net_counters_live() == 1, "counters live after attach");
    if (rc != 0 || !g_net.transmit) { printf("RESULT pass=%d fail=%d skipped=%d\n", g_pass, g_fail, g_skip); return 1; }

    /* ---- 1. DHCP ---- */
    dhcp_send(1, 0x11223344, 0, 0, 0);
    int i = wait_udp(67, 68, 0, 2000);
    CHECK(i >= 0, "DHCP OFFER reaches the guest through hv_net_poll/hv_virtio_net_receive");
    if (i >= 0) {
        const uint8_t *f = g_rx[i].d, *b = f + 42; int l;
        memcpy(g_srvmac, f + 6, 6); g_have_srvmac = 1;
        const uint8_t *mt = dhcp_opt(i, 53, &l);
        CHECK(mt && l == 1 && mt[0] == 2, "OFFER message type = 2");
        CHECK(r32(b + 4) == 0x11223344, "OFFER xid echoes the DISCOVER");
        CHECK(r32(b + 16) == ip4(EXP_LEASE_IP), "OFFER yiaddr = %s", EXP_LEASE_IP);
        CHECK(opt_ip_eq(i, 1, EXP_MASK), "OFFER subnet mask = %s", EXP_MASK);
        CHECK(opt_ip_eq(i, 3, EXP_HOST), "OFFER router = %s", EXP_HOST);
        CHECK(opt_ip_eq(i, 6, EXP_DNS), "OFFER DNS = %s", EXP_DNS);
        const uint8_t *ls = dhcp_opt(i, 51, &l); uint32_t lease = (ls && l == 4) ? r32(ls) : 0;
        CHECK(lease >= 3600, "OFFER lease >= 1 h (got %u s)", lease);
    }
    int mark = g_nrx;
    dhcp_send(3, 0x55667788, 0, ip4(EXP_LEASE_IP), ip4(EXP_HOST));
    int a = wait_udp(67, 68, mark, 2000);
    CHECK(a >= 0, "DHCP ACK after REQUEST");
    if (a >= 0) { int l; const uint8_t *mt = dhcp_opt(a, 53, &l); CHECK(mt && mt[0] == 5 && r32(g_rx[a].d + 42 + 16) == ip4(EXP_LEASE_IP), "ACK type 5, yiaddr %s", EXP_LEASE_IP); }
    CHECK(__atomic_load_n(&g_wakes, __ATOMIC_RELAXED) > 0, "hv_machine_wake was called for guest-bound frames");
    CHECK(hv_net_tx_frames >= 2 && hv_net_rx_frames >= 2, "tx/rx frame counters advanced (tx %llu rx %llu)", (unsigned long long)hv_net_tx_frames, (unsigned long long)hv_net_rx_frames);

    /* ---- 2a. DNS via dns_proxy.c (getaddrinfo; "localhost" is in the hosts file) ---- */
    mark = g_nrx;
    dns_query("localhost", 0xbeef, 40001);
    i = wait_udp(53, 40001, mark, 6000);
    CHECK(i >= 0, "DNS answer (proxy path) delivered to the guest");
    if (i >= 0) {
        const uint8_t *f = g_rx[i].d, *d = f + 42; const uint8_t lo[4] = { 127, 0, 0, 1 };
        CHECK(r32(f + 26) == ip4(EXP_DNS) && r16(d) == 0xbeef && (d[2] & 0x80) && (d[3] & 15) == 0, "proxy answer from %s:53, same id, QR, RCODE 0", EXP_DNS);
        CHECK(has_answer_ip(i, lo), "proxy answer carries 127.0.0.1");
    }

    /* ---- 2a'. DNS over TCP/53 through the real transmit path: terminated by dns_proxy.c in front of libslirp (which would read /etc/resolv.conf, absent on Android) ---- */
    {
        Conn dc; int si = -1;
        int ok = conn_open(&dc, ip4(EXP_DNS), 53, 40101, 7000, &si, 4000);
        CHECK(ok == 0, "TCP/53 to %s: SYN-ACK from the DNS address (handshake through hv_net_attach)", EXP_DNS);
        if (ok == 0) {
            uint8_t q[2 + 40]; unsigned n = 12;
            memset(q + 2, 0, 12); q[2] = 0xca, q[3] = 0xfe, q[4] = 1, q[6] = 0, q[7] = 1;
            const char *nm = "localhost"; q[2 + n++] = 9; memcpy(q + 2 + n, nm, 9); n += 9; q[2 + n++] = 0; q[2 + n++] = 0; q[2 + n++] = 1; q[2 + n++] = 0; q[2 + n++] = 1;
            q[0] = (uint8_t)(n >> 8), q[1] = (uint8_t)n;
            mark = g_nrx; conn_send(&dc, q, 2 + n);
            int got = 0; const uint8_t lo[4] = { 127, 0, 0, 1 };
            for (int t = 0; t < 6000 && !got; t += 20) { pump(20); for (int k = mark; k < g_nrx; k++) { const uint8_t *f = g_rx[k].d; if (g_rx[k].n > 54 + 12 && f[23] == 6 && r16(f + 34) == 53 && r16(f + 36) == 40101 && g_rx[k].n - 54 > 14) { const uint8_t *d = f + 54 + 2; got = r16(d) == 0xcafe && (d[2] & 0x80) && (d[3] & 15) == 0 && memmem(d, g_rx[k].n - 56, lo, 4) != NULL; } } }
            CHECK(got, "TCP DNS answer (id 0xcafe, RCODE 0, 127.0.0.1) delivered to the guest on the connection");
        }
    }

    /* ---- 2b. DNS via libslirp's forwarder to the local fake resolver ---- */
    if (!in_ns) SKIP("fake-resolver DNS forwarder: needs the namespace with resolv.conf -> 127.0.0.1 (run through tools/slirp-net-test.sh)");
    else if (start_fake_resolver() != 0) SKIP("fake resolver could not bind 127.0.0.1:53");
    else {
        hv_knob[HV_K_DNSPROXY] = 0;   /* proxy declines: the query goes to libslirp -> host resolver (= our fake) */
        mark = g_nrx;
        dns_query("update.henge-test.invalid", 0x1234, 40002);
        i = wait_udp(53, 40002, mark, 6000);
        CHECK(i >= 0, "DNS answer (libslirp forwarder path) delivered to the guest");
        const uint8_t fake[4] = { 192, 0, 2, 77 };
        if (i >= 0) {
            const uint8_t *f = g_rx[i].d, *d = f + 42;
            CHECK(r32(f + 26) == ip4(EXP_DNS) && r16(d) == 0x1234 && (d[2] & 0x80), "forwarded answer appears to come from %s:53 with the guest's id", EXP_DNS);
            CHECK(has_answer_ip(i, fake), "answer carries the fake resolver's 192.0.2.77");
        }
        CHECK(g_res_hits >= 1 && !strcmp(g_res_name, "update.henge-test.invalid."), "the fake resolver itself received the question '%s' (hits %d)", g_res_name, g_res_hits);
        hv_knob[HV_K_DNSPROXY] = 1;
    }

    /* ---- 3. TCP/443 through the gateway to a local plain-TCP echo (NOT TLS, NOT internet) ---- */
    unsigned hp = in_ns ? 443 : 0; int ls = -1;
    if (in_ns) ls = listen_tcp(443);
    CHECK(ls >= 0, "local listener standing in for TCP/443 on 127.0.0.1:%u", hp);
#ifdef G7ATT_NOLOOP
    /* Build with -DHV_NET_NO_FWD (the Android guest-network runner): 10.0.2.2 must not reach the host's loopback, although a listener IS there. */
    if (ls >= 0) {
        Conn c; int sa; int m0 = g_nrx;
        int ok = conn_open(&c, ip4(EXP_HOST), 443, 41000, 0x1000, &sa, 2500);
        CHECK(ok != 0, "NO_FWD build: no SYN-ACK from %s:443 although a listener is on the host's loopback", EXP_HOST);
        printf("INFO NO_FWD build: libslirp %s answers the blocked connect with %s (informational: either way no data path exists)\n", SLIRP_VERSION_STRING, find_tcp(m0, ip4(EXP_HOST), 443, 41000, 0x04) >= 0 ? "an RST" : "silence (the guest's connect times out)");
        struct pollfd p = { ls, POLLIN, 0 };
        CHECK(poll(&p, 1, 200) == 0, "NO_FWD build: the loopback listener never saw a connection from the guest");
        close(ls);
    } else if (!in_ns) SKIP("TCP/443 stand-in needs the namespace (privileged port)");
#else
    if (ls >= 0) {
        Conn c; int sa;
        int ok = conn_open(&c, ip4(EXP_HOST), 443, 41000, 0x1000, &sa, 3000);
        CHECK(ok == 0, "SYN-ACK from %s:443 (guest -> gateway -> loopback listener)", EXP_HOST);
        if (ok == 0) {
            CHECK(r32(g_rx[sa].d + 42) == 0x1001, "SYN-ACK acks ISN+1");
            const char msg[] = "client-hello-standin-NOT-TLS";
            conn_send(&c, msg, sizeof msg - 1);
            int acc = accept_wait(ls, 3000);
            CHECK(acc >= 0, "listener accepted");
            if (acc >= 0) {
                char b[64]; ssize_t g = read_wait(acc, b, sizeof b, sizeof msg - 1, 3000);
                CHECK(g == (ssize_t)sizeof msg - 1 && !memcmp(b, msg, (size_t)g), "payload to :443 intact (%zd bytes)", g);
                int m2 = g_nrx; (void)!write(acc, "server-hello-standin", 20);
                int d = -1;
                for (int t = 0; t < 3000 && d < 0; t += 20) { pump(20); d = find_payload(m2, ip4(EXP_HOST), 443, 41000, "server-hello-standin", 20); }
                CHECK(d >= 0, "reply from the :443 stand-in reaches the guest");
                /* ---- 4. link drop: peer closes -> guest sees FIN; listener gone -> new SYN gets no SYN-ACK; listener back -> reconnect works ---- */
                int m3 = g_nrx; close(acc);
                int fin = wait_tcp(m3, ip4(EXP_HOST), 443, 41000, 0x01, 3000);
                CHECK(fin >= 0, "peer close is delivered to the guest as FIN");
            }
            close(ls);
            int m4 = g_nrx; Conn c2; int sa2;
            int okd = conn_open(&c2, ip4(EXP_HOST), 443, 41001, 0x2000, &sa2, 1500);
            (void)m4;
            CHECK(okd != 0, "listener down: NO SYN-ACK for a new connection (link/peer drop)");
            int rst = find_tcp(m4, ip4(EXP_HOST), 443, 41001, 0x04);
            CHECK(rst >= 0, "listener down: guest gets RST (connection refused, so a client retries instead of hanging)");
            ls = listen_tcp(443);
            CHECK(ls >= 0, "listener back up");
            if (ls >= 0) {
                Conn c3; int sa3;
                int ok3 = conn_open(&c3, ip4(EXP_HOST), 443, 41002, 0x3000, &sa3, 3000);
                CHECK(ok3 == 0, "reconnect after the drop: SYN-ACK again");
                if (ok3 == 0) {
                    conn_send(&c3, "again", 5);
                    int acc3 = accept_wait(ls, 3000); char b[16]; ssize_t g = acc3 >= 0 ? read_wait(acc3, b, sizeof b, 5, 3000) : -1;
                    CHECK(g == 5 && !memcmp(b, "again", 5), "data flows after the reconnect");
                    if (acc3 >= 0) close(acc3);
                }
                close(ls);
            }
        }
    } else if (!in_ns) SKIP("TCP/443 stand-in needs the namespace (privileged port)");
#endif
    /* DHCP renewal after the drop keeps the same lease */
    mark = g_nrx;
    dhcp_send(3, 0x99aabbcc, ip4(EXP_LEASE_IP), ip4(EXP_LEASE_IP), ip4(EXP_HOST));
    a = wait_udp(67, 68, mark, 2000);
    CHECK(a >= 0 && r32(g_rx[a].d + 42 + 16) == ip4(EXP_LEASE_IP), "DHCP renewal after the drop: ACK, same lease %s", EXP_LEASE_IP);
    /* receive back-pressure: no buffer posted -> frames are kept, delivered once posted */
    g_rx_ok = 0; mark = g_nrx;
    dhcp_send(1, 0xdeadbeef, 0, 0, 0); pump(300);
    CHECK(g_nrx == mark, "no receive buffer: nothing delivered (frames held in the queue)");
    g_rx_ok = 1; pump(100);
    CHECK(find_udp_from(mark, 67, 68) >= 0, "buffer posted again: the held OFFER is delivered");

    /* ---- 5. share route 10.0.2.4:80 -> unix socket ---- */
#ifdef G7ATT_NOLOOP
    { Conn c; int sa; int ok = conn_open(&c, ip4(EXP_SHARE), 80, 41010, 0x4000, &sa, 1200);
      CHECK(ok != 0, "NO_FWD build: no shared-folder route exists (no SYN-ACK from %s:80 although a share socket was offered)", EXP_SHARE); }
    if (0) {
#else
    if (share_ok) {
#endif
        Conn c; int sa;
        int ok = conn_open(&c, ip4(EXP_SHARE), 80, 41010, 0x4000, &sa, 3000);
        CHECK(ok == 0, "SYN-ACK from %s:80 (share route)", EXP_SHARE);
        if (ok == 0) {
            conn_send(&c, "GET /x", 6);
            struct pollfd p = { shs, POLLIN, 0 }; int acc = -1;
            for (int t = 0; t < 3000 && acc < 0; t += 20) { pump(20); if (poll(&p, 1, 0) > 0) acc = accept(shs, NULL, NULL); }
            char b[16]; ssize_t g = acc >= 0 ? read_wait(acc, b, sizeof b, 6, 3000) : -1;
            CHECK(g == 6 && !memcmp(b, "GET /x", 6), "request reaches the share unix socket");
            if (acc >= 0) close(acc);
        }
    } else SKIP("share socket could not be created");
    unlink(shp);
    /* ---- 6. the stages the host saw during this run, read from the real status line (expectations from what the test itself sent/received above) ---- */
    { char sl[900]; hv_net_status_line_get(sl, sizeof sl); printf("%s\n", sl);
      CHECK(strstr(sl, "state=ATTACH_OK") && strstr(sl, "dhcp=ack"), "status: ATTACH_OK, DHCP ack seen");
      CHECK(strstr(sl, "dns=answered"), "status: DNS answered (RCODE 0 + answer record seen)");
#ifdef G7ATT_NOLOOP
      SKIP("TCP-established status check: not applicable (the only established TCP in this build is the share route)");
#else
      if (in_ns) CHECK(strstr(sl, "tcp=established") && strstr(sl, "evidence=tcp_established"), "status: TCP established through the NAT, evidence tcp_established");
      else SKIP("TCP stage needs the namespace (TCP/443 stand-in)");
#endif
      CHECK(strstr(sl, "tls=none") != NULL, "status: tls=none (the stand-in speaks plain TCP, no TLS bytes were exchanged; the host never claims TLS)");
#ifdef G7ATT_NOLOOP
      CHECK(strstr(sl, "share_route=not_asked") != NULL, "status: NO_FWD build never tries a share route (share_route=not_asked)"); }
#else
      CHECK(strstr(sl, "share_route=") && (share_ok ? strstr(sl, "share_route=ok") != NULL : 1), "status: share route word present%s", share_ok ? " and ok" : ""); }
#endif
    /* ---- 7. VM stop: hv_net_detach ends the network thread and frees libslirp; nothing is serviced afterwards ---- */
    { int th0 = count_threads();
      uint64_t tx0 = hv_net_tx_frames; int wakes0;
      void (*saved_tx)(void *, const uint8_t *, uint32_t) = g_net.transmit; void *saved_op = g_net.opaque;
      CHECK(hv_net_detach() == 0, "hv_net_detach returns 0 (thread joined, libslirp released)");
      CHECK(count_threads() < th0, "the network thread is gone (threads %d -> %d)", th0, count_threads());
      wakes0 = g_wakes;   /* sampled after the join: teardown itself may still send (and wake for) a last frame while the thread ends; the check below is about what happens AFTER the stop */
      uint8_t junk[60]; memset(junk, 0xff, sizeof junk); junk[12] = 0x08; junk[13] = 0x06;
      CHECK(g_net.transmit == NULL, "the device's transmit hook is removed (virtio_net skips a NULL hook)");
      saved_tx(saved_op, junk, sizeof junk);   /* a stale caller: the backend still drops it */
      CHECK(hv_net_tx_frames == tx0, "a frame the guest sends after the stop is dropped (not counted, not queued)");
      int n0 = g_nrx; hv_net_poll(); CHECK(g_nrx == n0 && g_wakes == wakes0, "hv_net_poll after the stop delivers nothing");
      CHECK(hv_net_detach() == 0, "a second hv_net_detach is a no-op returning 0"); }
    printf("RESULT pass=%d fail=%d skipped=%d\n", g_pass, g_fail, g_skip);
    return g_fail ? 1 : 0;
}

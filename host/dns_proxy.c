/* The guest's DNS through the host's own resolver (issue #34).

   libslirp answers the guest's queries to 10.0.2.3 by sending them on to the host's first IPv4 name server, which
   fails where there is none (IPv6-only networks) or where the right one is somewhere else (a VPN's split DNS, iOS's
   per-interface resolvers). Here each UDP query is answered from DNSServiceQueryRecord instead, the resolver every
   iOS and macOS app uses: it knows the system's whole DNS configuration and caches.

   One query, one short-lived thread. The answer goes back as the frame 10.0.2.3 would have sent. A query this does
   not understand, or one whose lookup cannot even start, goes to libslirp as before; so do .local names (asking for
   those on iOS brings up the local network privacy prompt). */
#include "dns_proxy.h"
#include "machine.h"

/* HV_DNS_GAI: the portable backend (Android / Linux): the lookup is getaddrinfo (bionic's goes through netd, so it follows the active network and its DNS servers; libslirp's own
   choice reads /etc/resolv.conf, which Android does not have). It answers A and AAAA; every other type gets an empty NOERROR answer (a client then falls back to A / AAAA);
   a name that does not exist gets NXDOMAIN, a resolver that failed SERVFAIL. Without HV_DNS_GAI the Apple backend (DNSServiceQueryRecord) is used, unchanged. */
#ifdef HV_DNS_GAI
#include <netdb.h>
#include <sys/socket.h>
#include <netinet/in.h>
#ifdef EAI_NODATA
#define EAI_NODATA_COMPAT EAI_NODATA
#else
#define EAI_NODATA_COMPAT (-1000)
#endif
#else
#include <dns_sd.h>
#endif
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define MAX_QUERY 512
#define MAX_ANSWERS 64
#define MAX_RDATA 1024
#define MAX_INFLIGHT 64
#define TIMEOUT_MS 4000

typedef struct {
    uint16_t type, rclass, rdlen;
    uint32_t ttl;
    uint8_t rdata[MAX_RDATA];
} Answer;

typedef struct {
    HvDnsSend send;
    uint8_t frame[14 + 60 + 8 + MAX_QUERY]; /* the guest's query, for its addresses (and to hand back) */
    uint32_t len;
    uint32_t ip_off, udp_off, dns_off, qend; /* offsets into frame; qend: the end of the question */
    uint16_t qtype, qclass, udp_max;
    int edns;
    char name[1025];
    Answer ans[MAX_ANSWERS];
    int nans, nodata, failed, done;
    int tcp, tcp_gen;   /* nonzero: the query came over TCP/53 (slot+1 of the connection table, and its generation); the answer goes back on that connection */
} Query;

static atomic_int inflight;
#ifndef HV_DNS_GAI
static atomic_int unanswered_in_a_row;
#endif
static atomic_ullong answered, handed_back, timed_out;
/* Lifecycle (VM stop): once stopping is set, no new lookup is taken and no lookup sends anything; stop waits (bounded) for the lookups still running. A lookup thread is detached and
   a getaddrinfo call cannot be interrupted, so the wait is bounded and a lookup that outlives it only frees its own query and ends. */
static atomic_int stopping;
static pthread_mutex_t lifecycle_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t lifecycle_cv = PTHREAD_COND_INITIALIZER;
static void lookup_finished(void) {
    pthread_mutex_lock(&lifecycle_mu);
    atomic_fetch_sub(&inflight, 1);
    pthread_cond_broadcast(&lifecycle_cv);
    pthread_mutex_unlock(&lifecycle_mu);
}
void hv_dns_proxy_start(void) {
    pthread_mutex_lock(&lifecycle_mu);
    atomic_store(&stopping, 0);
    atomic_store(&answered, 0);
    atomic_store(&handed_back, 0);
    atomic_store(&timed_out, 0);
#ifndef HV_DNS_GAI
    atomic_store(&unanswered_in_a_row, 0);
#endif
    pthread_mutex_unlock(&lifecycle_mu);
}
int hv_dns_proxy_stop(int wait_ms) {
    struct timespec dl;
    clock_gettime(CLOCK_REALTIME, &dl);
    dl.tv_sec += wait_ms / 1000;
    dl.tv_nsec += (long)(wait_ms % 1000) * 1000000L;
    if (dl.tv_nsec >= 1000000000L) { dl.tv_sec++; dl.tv_nsec -= 1000000000L; }
    pthread_mutex_lock(&lifecycle_mu);
    atomic_store(&stopping, 1);
    while (atomic_load(&inflight) && pthread_cond_timedwait(&lifecycle_cv, &lifecycle_mu, &dl) == 0) { }
    int left = atomic_load(&inflight);
    pthread_mutex_unlock(&lifecycle_mu);
    return left ? -1 : 0;
}
#define GIVE_UP 8 /* lookups in a row the resolver took but never answered: back to libslirp for the session */

#ifndef HV_DNS_GAI
static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
#endif

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static void wr16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 8), p[1] = (uint8_t)v; }

/* The question's name in the form DNSServiceQueryRecord takes ("a.b.c.", dots and backslashes in labels escaped,
   other unprintable bytes as \DDD). Returns the offset after the name's terminating zero, or 0. */
static uint32_t read_name(const uint8_t *m, uint32_t len, uint32_t off, char *out, size_t cap, int *local) {
    size_t n = 0;
    const uint8_t *last = NULL;
    uint8_t lastlen = 0;
    for (;;) {
        if (off >= len) return 0;
        uint8_t l = m[off++];
        if (!l) break;
        if (l & 0xc0) return 0; /* no compression in a question we take */
        if (off + l > len) return 0;
        last = m + off, lastlen = l;
        for (uint8_t i = 0; i < l; i++) {
            uint8_t c = m[off + i];
            if (n + 5 >= cap) return 0;
            if (c == '.' || c == '\\') out[n++] = '\\', out[n++] = (char)c;
            else if (c <= ' ' || c >= 0x7f) n += (size_t)snprintf(out + n, cap - n, "\\%03u", c);
            else out[n++] = (char)c;
        }
        off += l;
        if (n + 2 >= cap) return 0;
        out[n++] = '.';
    }
    if (!n) out[n++] = '.';
    out[n] = 0;
    *local = last && lastlen == 5 && !strncasecmp((const char *)last, "local", 5);
    return off;
}

#ifndef HV_DNS_GAI
static void DNSSD_API on_record(DNSServiceRef ref, DNSServiceFlags flags, uint32_t ifindex, DNSServiceErrorType err,
                                const char *fullname, uint16_t rrtype, uint16_t rrclass, uint16_t rdlen,
                                const void *rdata, uint32_t ttl, void *ctx) {
    (void)ref, (void)ifindex, (void)fullname;
    Query *q = ctx;
    int more = (flags & kDNSServiceFlagsMoreComing) != 0;
    if (err == kDNSServiceErr_NoSuchRecord || err == kDNSServiceErr_NoSuchName) {
        q->nodata = 1; /* no such name, or nothing of this type: either way an empty answer */
    } else if (err) {
        q->failed = 1;
        q->done = 1;
        return;
    } else if (flags & kDNSServiceFlagsAdd) {
        /* Records of the type asked for, under the name asked for: a CNAME chain on the way (an intermediate
           result) is left out, the guest only needs what is at its end. */
        int wanted = rrtype == q->qtype || (q->qtype == 255 && rrtype != 5);
        if (wanted && q->nans < MAX_ANSWERS && rdlen <= MAX_RDATA) {
            Answer *a = &q->ans[q->nans++];
            a->type = rrtype, a->rclass = rrclass, a->rdlen = rdlen, a->ttl = ttl;
            memcpy(a->rdata, rdata, rdlen);
        }
    }
    /* Done at the end of a batch that answered (or said there is nothing); a batch of CNAMEs alone is not the end. */
    if (!more && (q->nans || q->nodata)) q->done = 1;
}

#endif

static uint16_t ip_checksum(const uint8_t *p, uint32_t n) {
    uint32_t s = 0;
    for (uint32_t i = 0; i + 1 < n; i += 2) s += (uint32_t)(p[i] << 8 | p[i + 1]);
    if (n & 1) s += (uint32_t)p[n - 1] << 8;
    while (s >> 16) s = (s & 0xffff) + (s >> 16);
    return (uint16_t)~s;
}

static void tcp_deliver(const Query *q, const uint8_t *dns, uint32_t n);
/* The reply frame, from 10.0.2.3:53 to the guest's port, with rcode and the answers that fit. */
static void reply(Query *q, int rcode) {
    if (atomic_load(&stopping)) return;   /* the VM is stopping: the send queue may already be gone */
    static const size_t cap = 14 + 20 + 8 + 4096;
    uint8_t *f = calloc(1, cap);
    if (!f) return;
    const uint8_t *in = q->frame;
    memcpy(f, in + 6, 6);     /* to the guest's MAC */
    memcpy(f + 6, in, 6);     /* from the one it sent to */
    f[12] = 0x08, f[13] = 0x00;
    uint8_t *ip = f + 14, *udp = ip + 20, *dns = udp + 8;
    uint32_t qlen = q->qend - q->dns_off;  /* header and question, as asked */
    memcpy(dns, in + q->dns_off, qlen);
    const uint8_t *qh = in + q->dns_off;
    dns[2] = (uint8_t)(0x80 | (qh[2] & 0x79)); /* QR, the opcode and RD as asked; not authoritative, not truncated */
    dns[3] = (uint8_t)(0x80 | (rcode & 15));   /* RA */
    wr16(dns + 4, 1);
    wr16(dns + 8, 0);
    uint32_t limit = q->tcp ? 4000u : q->udp_max, n = qlen, nans = 0;
    int truncated = 0;
    for (int i = 0; i < q->nans; i++) {
        const Answer *a = &q->ans[i];
        uint32_t need = 2 + 10 + a->rdlen;
        if (n + need + (q->edns ? 11 : 0) > limit) {
            truncated = 1;
            break;
        }
        uint8_t *r = dns + n;
        wr16(r, 0xc00c); /* the question's name */
        wr16(r + 2, a->type);
        wr16(r + 4, a->rclass);
        r[6] = (uint8_t)(a->ttl >> 24), r[7] = (uint8_t)(a->ttl >> 16), r[8] = (uint8_t)(a->ttl >> 8), r[9] = (uint8_t)a->ttl;
        wr16(r + 10, a->rdlen);
        memcpy(r + 12, a->rdata, a->rdlen);
        n += need;
        nans++;
    }
    if (truncated) dns[2] |= 0x02;
    wr16(dns + 6, nans);
    if (q->edns) { /* an OPT record back, as the guest sent one */
        uint8_t *r = dns + n;
        r[0] = 0;
        wr16(r + 1, 41);
        wr16(r + 3, 1232);
        memset(r + 5, 0, 6);
        n += 11;
        wr16(dns + 10, 1);
    } else {
        wr16(dns + 10, 0);
    }
    if (q->tcp) { tcp_deliver(q, dns, n); free(f); return; }   /* TCP/53: the same DNS message, length-prefixed, on the connection */
    uint32_t udplen = 8 + n, iplen = 20 + udplen;
    const uint8_t *qip = in + q->ip_off, *qudp = in + q->udp_off;
    ip[0] = 0x45;
    wr16(ip + 2, iplen);
    ip[8] = 64;
    ip[9] = 17;
    memcpy(ip + 12, qip + 16, 4); /* from 10.0.2.3 */
    memcpy(ip + 16, qip + 12, 4); /* to the guest */
    wr16(ip + 10, ip_checksum(ip, 20));
    wr16(udp, 53);
    memcpy(udp + 2, qudp, 2);
    wr16(udp + 4, udplen);
    wr16(udp + 6, 0); /* no UDP checksum: allowed over IPv4 */
    q->send(f, 14 + iplen, 1);
    free(f);
}

#ifdef HV_DNS_GAI
static void *lookup(void *arg) {
    Query *q = arg;
    int rcode = 0;
    if (q->qtype == 1 || q->qtype == 28) {
        char host[1025]; size_t n = strlen(q->name);
        if (n > 1 && q->name[n - 1] == '.') n--;                              /* the form getaddrinfo takes: no trailing dot */
        if (n == 0 || n >= sizeof host || memchr(q->name, '\\', n)) rcode = 3;   /* an escaped label (a dot or a control byte inside a label): not a host name */
        else {
            memcpy(host, q->name, n); host[n] = 0;
            struct addrinfo hints; memset(&hints, 0, sizeof hints);
            hints.ai_family = q->qtype == 1 ? AF_INET : AF_INET6; hints.ai_socktype = SOCK_STREAM;
            struct addrinfo *res = NULL;
            int e = getaddrinfo(host, NULL, &hints, &res);
            if (e == 0) {
                for (struct addrinfo *r = res; r && q->nans < MAX_ANSWERS; r = r->ai_next) {
                    Answer *a = &q->ans[q->nans];
                    if (q->qtype == 1 && r->ai_family == AF_INET) { memcpy(a->rdata, &((struct sockaddr_in *)r->ai_addr)->sin_addr, 4); a->rdlen = 4; }
                    else if (q->qtype == 28 && r->ai_family == AF_INET6) { memcpy(a->rdata, &((struct sockaddr_in6 *)r->ai_addr)->sin6_addr, 16); a->rdlen = 16; }
                    else continue;
                    int dup = 0; for (int i = 0; i < q->nans; i++) if (q->ans[i].rdlen == a->rdlen && !memcmp(q->ans[i].rdata, a->rdata, a->rdlen)) dup = 1;
                    if (dup) continue;
                    a->type = q->qtype; a->rclass = 1; a->ttl = 60; q->nans++;
                }
                freeaddrinfo(res);
            } else if (e == EAI_NONAME) rcode = 3;                         /* no such name */
            else if (e == EAI_NODATA_COMPAT) rcode = 0;                    /* the name exists, nothing of this family */
            else rcode = 2;                                                /* resolver failure: SERVFAIL */
        }
    }                                                                      /* any other type: empty NOERROR */
    if (rcode == 2) atomic_fetch_add(&timed_out, 1);
    reply(q, rcode);
    atomic_fetch_add(&answered, 1);
    free(q);
    lookup_finished();
    return NULL;
}
#else
static void *lookup(void *arg) {
    Query *q = arg;
    DNSServiceRef ref = NULL;
    DNSServiceErrorType err = DNSServiceQueryRecord(&ref, kDNSServiceFlagsReturnIntermediates, 0, q->name, q->qtype,
                                                    q->qclass, on_record, q);
    if (err != kDNSServiceErr_NoError && q->tcp) {
        reply(q, 2); /* a TCP query cannot go back to libslirp as a UDP frame: SERVFAIL */
    } else if (err != kDNSServiceErr_NoError) {
        if (!atomic_load(&stopping)) {
            q->send(q->frame, q->len, 0); /* libslirp, as before */
            atomic_fetch_add(&handed_back, 1);
        }
    } else {
        int fd = DNSServiceRefSockFD(ref);
        int64_t end = now_ms() + TIMEOUT_MS;
        while (!q->done && !atomic_load(&stopping)) {
            int64_t left = end - now_ms();
            if (left <= 0) break;
            struct pollfd p = {fd, POLLIN, 0};
            int r = poll(&p, 1, (int)(left < 100 ? left : 100));
            if (r > 0 && DNSServiceProcessResult(ref) != kDNSServiceErr_NoError) {
                q->failed = 1;
                break;
            }
        }
        DNSServiceRefDeallocate(ref);
        if (!q->done || q->failed) {
            atomic_fetch_add(&timed_out, 1);
            if (atomic_fetch_add(&unanswered_in_a_row, 1) + 1 == GIVE_UP && hv_knob[HV_K_DNSPROXY]) {
                hv_knob[HV_K_DNSPROXY] = 0; /* not hv_knob_set: no translation depends on it */
                fprintf(stderr, "hengevm: dns: %d lookups in a row unanswered by the system resolver: libslirp answers from now on\n", GIVE_UP);
            }
        } else {
            atomic_store(&unanswered_in_a_row, 0);
        }
        reply(q, q->done && !q->failed ? 0 : 2); /* SERVFAIL when nothing came */
        atomic_fetch_add(&answered, 1);
    }
    free(q);
    lookup_finished();
    return NULL;
}

#endif

int hv_dns_proxy_on(void) {
    return hv_knob[HV_K_DNSPROXY] != 0; /* HV_DNS_PROXY, on unless 0 (machine.c) */
}

static int take_udp(const uint8_t *p, uint32_t len, HvDnsSend send, int tcp_slot, int tcp_gen) {
    if (!hv_dns_proxy_on() || len < 14 + 20 + 8 + 12 || p[12] != 0x08 || p[13] != 0x00) return 0;
    const uint8_t *ip = p + 14;
    uint32_t ihl = (uint32_t)(ip[0] & 15) * 4;
    if ((ip[0] >> 4) != 4 || ihl < 20 || ip[9] != 17) return 0;
    if (ip[16] != 10 || ip[17] != 0 || ip[18] != 2 || ip[19] != 3) return 0; /* to 10.0.2.3 */
    if ((rd16(ip + 6) & 0x3fff) != 0) return 0;                            /* fragments: libslirp's */
    uint32_t iplen = rd16(ip + 2);
    if (iplen > len - 14 || iplen < ihl + 8 + 12) return 0;
    const uint8_t *udp = ip + ihl;
    if (rd16(udp + 2) != 53) return 0;
    uint32_t udplen = rd16(udp + 4);
    if (udplen < 8 + 12 || udplen > iplen - ihl || udplen - 8 > MAX_QUERY) return 0;
    const uint8_t *dns = udp + 8;
    uint32_t dlen = udplen - 8;
    /* A standard query with one question and nothing else but maybe an OPT record. */
    if ((dns[2] & 0xf8) != 0 || rd16(dns + 4) != 1 || rd16(dns + 6) || rd16(dns + 8) || rd16(dns + 10) > 1) return 0;
    Query *q = calloc(1, sizeof *q);
    if (!q) return 0;
    int local = 0;
    uint32_t off = read_name(dns, dlen, 12, q->name, sizeof q->name, &local);
    if (!off || off + 4 > dlen || local) {
        free(q);
        return 0;
    }
    q->qtype = rd16(dns + off), q->qclass = rd16(dns + off + 2);
    uint32_t qend = off + 4;
    q->udp_max = 512;
    if (rd16(dns + 10) == 1) { /* EDNS: its OPT record says how big an answer may be */
        if (qend + 11 > dlen || dns[qend] != 0 || rd16(dns + qend + 1) != 41) {
            free(q);
            return 0;
        }
        q->edns = 1;
        uint32_t size = rd16(dns + qend + 3);
        q->udp_max = (uint16_t)(size < 512 ? 512 : size > 1472 ? 1472 : size); /* one unfragmented frame */
    }
    if (q->qclass != 1 || q->qtype == 0 || q->qtype == 252 || q->qtype == 251) { /* IN only; no zone transfers */
        free(q);
        return 0;
    }
    pthread_mutex_lock(&lifecycle_mu);
    if (atomic_load(&stopping) || atomic_load(&inflight) >= MAX_INFLIGHT) {
        pthread_mutex_unlock(&lifecycle_mu);
        free(q);
        return 0;
    }
    atomic_fetch_add(&inflight, 1);
    pthread_mutex_unlock(&lifecycle_mu);
    memcpy(q->frame, p, 14 + iplen);
    q->len = 14 + iplen;
    q->ip_off = 14, q->udp_off = 14 + ihl, q->dns_off = 14 + ihl + 8, q->qend = q->dns_off + qend;
    q->send = send;
    q->tcp = tcp_slot, q->tcp_gen = tcp_gen;
    pthread_t t;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 256 * 1024);
    int ok = pthread_create(&t, &at, lookup, q) == 0;
    pthread_attr_destroy(&at);
    if (!ok) {
        free(q);
        lookup_finished();
        return 0;
    }
    return 1;
}


/* ---- DNS over TCP/53 ----
   libslirp reads /etc/resolv.conf to answer TCP queries for 10.0.2.3, and Android has none; guestfwd on 10.0.2.3:53 is refused (libslirp 4.7.0: slirp_add_unix returns -1, and newer libslirp
   keeps refusing it while its DNS is on). So the TCP side of 10.0.2.3:53 is ended here, in front of libslirp: a small server TCP with the 2-byte length framing, each message through the same
   lookup as a UDP query. On by default; HV_DNS_TCP=0 hands TCP/53 back to libslirp as before.
   What it is: handshake (a repeated SYN is answered with the same SYN-ACK), in-order data with ACKs, the guest's window honoured, sequence arithmetic modulo 2^32, FIN/RST, answers kept until
   acknowledged and sent again when the guest shows it missed them (a repeated segment of ours it already has, or a duplicate ACK), at most TCP_MAX_CONN connections (the least recently used
   goes), idle ones dropped after TCP_IDLE_MS. What it is not: there is no timer thread, so a lost answer is resent only when the guest speaks again (a TCP client does: it retransmits its query);
   no congestion control, no SACK, no window scaling (none is offered), no urgent data. */
#define TCP_MAX_CONN 16
#define TCP_IDLE_MS 30000
#define TCP_MSS 1400
#define TCP_OUT_MAX 8192
typedef struct {
    int used, gen, pending, fin_rcvd, est;
    uint8_t gmac[6], omac[6], gip[4];
    uint16_t gport;
    uint32_t isn, snd_una, rcv_nxt, nbuf, out_len, sent, wnd;   /* out[0..out_len) starts at snd_una; out[0..sent) has been sent, the rest waits for window */
    uint8_t buf[2 + MAX_QUERY];
    uint8_t out[TCP_OUT_MAX];
    int64_t last;
    HvDnsSend send;
} TcpConn;
static TcpConn tcp_conns[TCP_MAX_CONN];
static pthread_mutex_t tcp_mu = PTHREAD_MUTEX_INITIALIZER;
static uint32_t tcp_isn = 0x48564e53u;
static int tcp_gen_ctr;

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24), p[1] = (uint8_t)(v >> 16), p[2] = (uint8_t)(v >> 8), p[3] = (uint8_t)v; }
static int32_t seqdiff(uint32_t a, uint32_t b) { return (int32_t)(a - b); }   /* a - b modulo 2^32, signed: the order of two sequence numbers */

static uint16_t tcp_checksum(const uint8_t *ip, const uint8_t *seg, uint32_t n) {
    uint32_t s = 0;
    for (int i = 12; i < 20; i += 2) s += (uint32_t)(ip[i] << 8 | ip[i + 1]);
    s += 6 + n;
    for (uint32_t i = 0; i + 1 < n; i += 2) s += (uint32_t)(seg[i] << 8 | seg[i + 1]);
    if (n & 1) s += (uint32_t)seg[n - 1] << 8;
    while (s >> 16) s = (s & 0xffff) + (s >> 16);
    return (uint16_t)~s;
}

/* One segment from 10.0.2.3:53 to the connection's guest end. Under tcp_mu. */
static void tcp_emit(TcpConn *c, uint8_t flags, uint32_t seq, uint32_t ack, const uint8_t *pl, uint32_t pn, int mss) {
    uint8_t f[14 + 20 + 24 + TCP_MSS];
    uint32_t thl = mss ? 24 : 20;
    if (pn > TCP_MSS) pn = TCP_MSS;
    memset(f, 0, 14 + 20 + thl);
    memcpy(f, c->gmac, 6), memcpy(f + 6, c->omac, 6);
    f[12] = 0x08, f[13] = 0x00;
    uint8_t *ip = f + 14, *tcp = ip + 20;
    ip[0] = 0x45, ip[8] = 64, ip[9] = 6;
    wr16(ip + 2, 20 + thl + pn);
    ip[12] = 10, ip[13] = 0, ip[14] = 2, ip[15] = 3;
    memcpy(ip + 16, c->gip, 4);
    wr16(ip + 10, ip_checksum(ip, 20));
    wr16(tcp, 53), wr16(tcp + 2, c->gport);
    wr32(tcp + 4, seq), wr32(tcp + 8, ack);
    tcp[12] = (uint8_t)(thl / 4 << 4), tcp[13] = flags;
    wr16(tcp + 14, 0xffff);
    if (mss) tcp[20] = 2, tcp[21] = 4, wr16(tcp + 22, (uint32_t)mss);
    if (pn) memcpy(tcp + thl, pl, pn);
    wr16(tcp + 16, tcp_checksum(ip, tcp, thl + pn));
    c->send(f, 14 + 20 + thl + pn, 1);
}
#define F_FIN 0x01
#define F_SYN 0x02
#define F_RST 0x04
#define F_PSH 0x08
#define F_ACK 0x10

static void tcp_close(TcpConn *c) { c->used = 0; c->pending = 0; c->out_len = c->sent = 0; }

/* What is waiting in out[], as far as the guest's window and the MSS allow. */
static void tcp_pump(TcpConn *c) {
    while (c->sent < c->out_len) {
        int32_t room = (int32_t)c->wnd - (int32_t)c->sent;
        if (room <= 0) return;   /* zero window: wait for the guest to open it */
        uint32_t k = c->out_len - c->sent;
        if (k > TCP_MSS) k = TCP_MSS;
        if (k > (uint32_t)room) k = (uint32_t)room;
        tcp_emit(c, F_ACK | F_PSH, c->snd_una + c->sent, c->rcv_nxt, c->out + c->sent, k, 0);
        c->sent += k;
    }
}

/* All our data acknowledged and the guest has said goodbye (and no lookup is still running): say ours and let the connection go. */
static void tcp_maybe_fin(TcpConn *c) {
    if (c->used && c->fin_rcvd && c->pending == 0 && c->out_len == 0) { tcp_emit(c, F_FIN | F_ACK, c->snd_una, c->rcv_nxt, NULL, 0, 0); tcp_close(c); }
}

/* The answer to one query on its connection, length-prefixed, queued and sent. */
static void tcp_deliver(const Query *q, const uint8_t *dns, uint32_t n) {
    pthread_mutex_lock(&tcp_mu);
    TcpConn *c = &tcp_conns[q->tcp - 1];
    if (c->used && c->gen == q->tcp_gen) {
        if (c->pending > 0) c->pending--;
        if (c->out_len + 2 + n > TCP_OUT_MAX) { tcp_emit(c, F_RST | F_ACK, c->snd_una + c->sent, c->rcv_nxt, NULL, 0, 0); tcp_close(c); }   /* a guest that never takes its answers */
        else {
            wr16(c->out + c->out_len, n), memcpy(c->out + c->out_len + 2, dns, n);
            c->out_len += 2 + n;
            tcp_pump(c);
            tcp_maybe_fin(c);
        }
    }
    pthread_mutex_unlock(&tcp_mu);
}

/* A query this cannot answer (a type or class not taken): SERVFAIL on the connection, never a hand-back to libslirp. Under tcp_mu. */
static void tcp_servfail(TcpConn *c, const uint8_t *msg, uint32_t mlen) {
    uint8_t r[2 + 12];
    if (mlen < 12 || c->out_len + 14 > TCP_OUT_MAX) return;
    wr16(r, 12);
    memcpy(r + 2, msg, 12);
    r[4] = (uint8_t)(0x80 | (msg[2] & 0x79)), r[5] = (uint8_t)(0x80 | 2);
    memset(r + 6, 0, 8);   /* no question or answers echoed: counts zero */
    memcpy(c->out + c->out_len, r, 14), c->out_len += 14;
    tcp_pump(c);
}

/* Under tcp_mu: the complete messages in the connection's buffer become queries. */
static void tcp_messages(TcpConn *c, int slot) {
    while (c->used && c->nbuf >= 2) {
        uint32_t mlen = rd16(c->buf);
        if (mlen < 12 || mlen > MAX_QUERY) { tcp_emit(c, F_RST | F_ACK, c->snd_una + c->sent, c->rcv_nxt, NULL, 0, 0); tcp_close(c); return; }
        if (c->nbuf < 2 + mlen) return;
        uint8_t fr[14 + 20 + 8 + MAX_QUERY];
        memset(fr, 0, 14 + 28);
        memcpy(fr, c->omac, 6), memcpy(fr + 6, c->gmac, 6);
        fr[12] = 0x08, fr[13] = 0x00;
        uint8_t *ip = fr + 14;
        ip[0] = 0x45, ip[8] = 64, ip[9] = 17;
        wr16(ip + 2, 28 + mlen);
        memcpy(ip + 12, c->gip, 4);
        ip[16] = 10, ip[17] = 0, ip[18] = 2, ip[19] = 3;
        wr16(ip + 20, c->gport), wr16(ip + 22, 53), wr16(ip + 24, 8 + mlen);
        memcpy(ip + 28, c->buf + 2, mlen);
        uint8_t msg[MAX_QUERY]; memcpy(msg, c->buf + 2, mlen);
        c->nbuf -= 2 + mlen; memmove(c->buf, c->buf + 2 + mlen, c->nbuf);
        c->pending++;
        if (!take_udp(fr, 14 + 28 + mlen, c->send, slot + 1, c->gen)) { c->pending--; tcp_servfail(c, msg, mlen); }
    }
}

static int tcp_take(const uint8_t *p, uint32_t len, HvDnsSend send) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("HV_DNS_TCP"); on = !(e && e[0] == '0'); }
    if (!on) return 0;
    const uint8_t *ip = p + 14;
    uint32_t ihl = (uint32_t)(ip[0] & 15) * 4, iplen = rd16(ip + 2);
    if (iplen > len - 14 || iplen < ihl + 20 || (rd16(ip + 6) & 0x3fff) != 0) return 0;
    const uint8_t *t = ip + ihl;
    uint32_t thl = (uint32_t)(t[12] >> 4) * 4;
    if (thl < 20 || ihl + thl > iplen || rd16(t + 2) != 53) return 0;
    uint8_t fl = t[13];
    uint32_t seq = rd32(t + 4), ack = rd32(t + 8), pn = iplen - ihl - thl, wnd = rd16(t + 14);
    const uint8_t *pl = t + thl;
    uint16_t gport = rd16(t);
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    int64_t now = (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    pthread_mutex_lock(&tcp_mu);
    int slot = -1, freeslot = -1, oldest = -1;
    for (int i = 0; i < TCP_MAX_CONN; i++) {
        TcpConn *c = &tcp_conns[i];
        if (c->used && now - c->last > TCP_IDLE_MS) tcp_close(c);
        if (c->used && c->gport == gport && !memcmp(c->gip, ip + 12, 4)) slot = i;
        if (!c->used && freeslot < 0) freeslot = i;
        if (c->used && (oldest < 0 || c->last < tcp_conns[oldest].last)) oldest = i;
    }
    if (fl & F_RST) { if (slot >= 0) tcp_close(&tcp_conns[slot]); goto done; }
    if ((fl & F_SYN) && !(fl & F_ACK)) {
        if (slot >= 0 && seq + 1 == tcp_conns[slot].rcv_nxt - (tcp_conns[slot].est ? 0 : 0) && !tcp_conns[slot].est) {
            /* the same SYN again (our SYN-ACK did not arrive): the same SYN-ACK */
            TcpConn *c = &tcp_conns[slot]; c->last = now;
            tcp_emit(c, F_SYN | F_ACK, c->isn, c->rcv_nxt, NULL, 0, TCP_MSS);
            goto done;
        }
        if (slot < 0) slot = freeslot >= 0 ? freeslot : oldest;   /* oldest is valid when there is no free slot */
        TcpConn *c = &tcp_conns[slot];
        memset(c, 0, sizeof *c);
        c->used = 1, c->gen = ++tcp_gen_ctr, c->gport = gport, c->send = send, c->last = now, c->wnd = wnd;
        memcpy(c->gip, ip + 12, 4), memcpy(c->gmac, p + 6, 6), memcpy(c->omac, p, 6);
        c->rcv_nxt = seq + 1;
        tcp_isn += 64007u;
        c->isn = tcp_isn, c->snd_una = tcp_isn + 1;
        tcp_emit(c, F_SYN | F_ACK, c->isn, c->rcv_nxt, NULL, 0, TCP_MSS);
        goto done;
    }
    if (slot < 0) {   /* no such connection: data gets a reset, a bare ACK / FIN is let go */
        if (pn) {
            TcpConn tmp; memset(&tmp, 0, sizeof tmp);
            memcpy(tmp.gip, ip + 12, 4), memcpy(tmp.gmac, p + 6, 6), memcpy(tmp.omac, p, 6), tmp.gport = gport, tmp.send = send;
            tcp_emit(&tmp, (fl & F_ACK) ? F_RST : (F_RST | F_ACK), (fl & F_ACK) ? ack : 0, seq + pn, NULL, 0, 0);
        }
        goto done;
    }
    {
        TcpConn *c = &tcp_conns[slot];
        c->last = now;
        int ackit = 0, resend = 0;
        if (fl & F_ACK) {
            int32_t d = seqdiff(ack, c->snd_una);
            if (!c->est && ack == c->isn + 1) c->est = 1;
            if (d > 0 && (uint32_t)d <= c->sent) {   /* new data acknowledged: forget it */
                memmove(c->out, c->out + d, c->out_len - (uint32_t)d);
                c->out_len -= (uint32_t)d, c->sent -= (uint32_t)d, c->snd_una += (uint32_t)d;
            } else if (d == 0 && !pn && !(fl & (F_FIN | F_SYN)) && c->sent > 0 && wnd == c->wnd) resend = 1;   /* a duplicate ACK: the guest is missing something */
            c->wnd = wnd;
        }
        if (pn) {
            int32_t gap = seqdiff(seq, c->rcv_nxt);
            if (gap == 0 && c->nbuf + pn <= sizeof c->buf) { memcpy(c->buf + c->nbuf, pl, pn); c->nbuf += pn; c->rcv_nxt += pn; ackit = 1; }
            else if (gap == 0) { tcp_emit(c, F_RST | F_ACK, c->snd_una + c->sent, c->rcv_nxt, NULL, 0, 0); tcp_close(c); goto done; }   /* more than a query can be */
            else { ackit = 1; if (gap < 0) resend = 1; }   /* a repeat of what we have (so it has not seen our answer), or a gap: say what is expected */
        }
        if ((fl & F_FIN) && seq + pn == c->rcv_nxt && !c->fin_rcvd) { c->rcv_nxt++, c->fin_rcvd = 1, ackit = 1; }
        if (resend && c->sent > 0) c->sent = 0;   /* send from the first unacknowledged byte again */
        if (ackit) tcp_emit(c, F_ACK, c->snd_una + c->sent, c->rcv_nxt, NULL, 0, 0);
        if (pn) tcp_messages(c, slot);
        if (c->used) tcp_pump(c);
        tcp_maybe_fin(c);
    }
done:
    pthread_mutex_unlock(&tcp_mu);
    return 1;
}

int hv_dns_proxy_take(const uint8_t *p, uint32_t len, HvDnsSend send) {
    if (!hv_dns_proxy_on() || len < 14 + 20 + 8 + 12 || p[12] != 0x08 || p[13] != 0x00) return 0;
    const uint8_t *ip = p + 14;
    if ((ip[0] >> 4) == 4 && ip[9] == 6 && ip[16] == 10 && ip[17] == 0 && ip[18] == 2 && ip[19] == 3 && (ip[0] & 15) >= 5) return tcp_take(p, len, send);
    return take_udp(p, len, send, 0, 0);
}
void hv_dns_proxy_stats(uint64_t *n_answered, uint64_t *n_handed_back, uint64_t *n_timed_out) {
    *n_answered = atomic_load(&answered);
    *n_handed_back = atomic_load(&handed_back);
    *n_timed_out = atomic_load(&timed_out);
}

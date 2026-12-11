#ifndef HENGEVM_NET_STATUS_H
#define HENGEVM_NET_STATUS_H
/* Honest status of the guest network. Header only (static inline), no libslirp, no machine: it can be compiled into net_slirp.c, into stubs_portable.c and into a plain host test.

   State (what the HOST did, never what the guest achieved):
     OFF            the guest network was not asked for (no_net), or the build has none
     REQUESTED      asked for, attach not finished yet (the state between vm.c's request and hv_net_attach's result)
     ATTACH_OK      hv_net_attach() returned 0: libslirp and its thread exist. This is NOT "internet on".
     ATTACH_FAILED  hv_net_attach() or the board could not provide it; `reason` says why. Never shown as success.
   Stages (what the host can SEE in the frames crossing the virtio-net boundary; evidence, not proof of the internet):
     dhcp  none | requested | offered | ack | nak
     dns   none | asked | answered | failed         (answered = a reply with RCODE 0 and >= 1 answer record; failed = only replies without)
     tcp   none | syn | established | refused       (established = a SYN-ACK came back: libslirp connected on the host side; refused = only RST came back)
     tls   none | client_hello | server_hello | alert  (server_hello = the first handshake bytes of a server were seen; the rest is encrypted, so "completed" is NEVER claimed)
   `evidence` is the strongest stage seen, and is "none" unless the state is ATTACH_OK. The word "internet" is never printed. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef enum { HV_NET_OFF = 0, HV_NET_REQUESTED = 1, HV_NET_ATTACH_OK = 2, HV_NET_ATTACH_FAILED = 3 } HvNetState;

#define HVNS_RST_TOP 4      /* connections printed */
#define HVNS_RST_TRACK 64   /* connections tracked: the first 64 distinct ones that got an RST (bounded, 1 KiB) */
typedef struct HvNetStatus {
    int state;                       /* HvNetState, relaxed atomics */
    char reason[96];                 /* why OFF / FAILED (written before state, read after it) */
    uint64_t dhcp_req, dhcp_offer, dhcp_ack, dhcp_nak;
    uint64_t dns_q, dns_ok, dns_bad;
    uint64_t tcp_syn, tcp_synack, tcp_rst;
    uint64_t tls_ch, tls_sh, tls_alert;
    uint64_t tcp_rst_tx;             /* RST frames the guest SENT (dir 0); tcp_rst above is only the frames FOR the guest (dir 1) */
    uint64_t tcp_rst_ack;            /* of tcp_rst: how many carried ACK too (libslirp's reset of a closed/unknown connection is RST|ACK) */
    uint64_t rx_qdrop, tx_qdrop;     /* frames libslirp/the DNS proxy produced for the guest (rx) or the guest sent (tx) that did not fit the 512-slot queue: dropped, never delivered */
    uint64_t rst_key[HVNS_RST_TRACK], rst_cnt[HVNS_RST_TRACK];   /* the first HVNS_RST_TRACK distinct connections (remote ip, remote port, guest port) that got an RST, and how many RST frames each */
    uint64_t rst_untracked;          /* RST frames for connections beyond the HVNS_RST_TRACK tracked ones (a table full of other connections): rx total = tracked sum + this */
    uint64_t rx_dev_drop;            /* virtio-net rx_dropped as last sampled by hv_net_poll: frames the guest's posted receive buffer was too small for (dropped after being counted as delivered) */
    uint64_t rx_nobuf;               /* hv_net_poll rounds that found a frame waiting but no receive buffer posted by the guest (the frame stays queued; a long run of these = guest RX starved) */
    int share_route;                 /* -1 not asked, 1 route added, 0 asked but failed (non-fatal: a log line says so) */
} HvNetStatus;

static inline const char *hv_net_state_name(int s) {
    return s == HV_NET_OFF ? "OFF" : s == HV_NET_REQUESTED ? "REQUESTED" : s == HV_NET_ATTACH_OK ? "ATTACH_OK" : s == HV_NET_ATTACH_FAILED ? "ATTACH_FAILED" : "?";
}
#define HVNS_ADD(f) __atomic_fetch_add(&(f), 1, __ATOMIC_RELAXED)
#define HVNS_GET(f) __atomic_load_n(&(f), __ATOMIC_RELAXED)

static inline void hv_net_status_reset(HvNetStatus *s) { memset(s, 0, sizeof *s); s->share_route = -1; }

static inline void hv_net_status_store(HvNetStatus *s, int state, const char *reason) {
    snprintf(s->reason, sizeof s->reason, "%s", reason ? reason : "");
    for (char *p = s->reason; *p; p++) if (*p == '\n' || *p == '\r' || *p == ' ' || *p == '=') *p = '_';   /* one token: the line stays parseable */
    __atomic_store_n(&s->state, state, __ATOMIC_RELEASE);
}

/* ---- frame classification (Ethernet + IPv4 only; anything else is ignored) ---- */
static inline unsigned hvns_r16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }

/* DHCP message type (option 53) of the BOOTP packet at p (n bytes, UDP payload), or -1. */
static inline int hvns_dhcp_type(const uint8_t *p, uint32_t n) {
    if (n < 241 || p[236] != 0x63 || p[237] != 0x82 || p[238] != 0x53 || p[239] != 0x63) return -1;
    for (uint32_t i = 240; i < n;) {
        unsigned code = p[i];
        if (code == 255) break;
        if (code == 0) { i++; continue; }
        if (i + 1 >= n) break;
        unsigned l = p[i + 1];
        if (i + 2 + l > n) break;
        if (code == 53 && l == 1) return p[i + 2];
        i += 2 + l;
    }
    return -1;
}

/* dir 0 = frame the guest SENT (virtio-net tx), 1 = frame FOR the guest. */
static inline void hv_net_status_frame(HvNetStatus *s, int dir, const uint8_t *f, uint32_t len) {
    if (len < 14 + 20 || hvns_r16(f + 12) != 0x0800 || (f[14] >> 4) != 4) return;
    unsigned ihl = (unsigned)(f[14] & 15) * 4, proto = f[23];
    if (ihl < 20 || len < 14 + ihl + 8) return;
    const uint8_t *l4 = f + 14 + ihl; uint32_t l4n = len - 14 - ihl;
    if (proto == 17) {
        unsigned sp = hvns_r16(l4), dp = hvns_r16(l4 + 2);
        const uint8_t *pl = l4 + 8; uint32_t pn = l4n - 8;
        if (dir == 0 && dp == 67) { int t = hvns_dhcp_type(pl, pn); if (t == 1 || t == 3) HVNS_ADD(s->dhcp_req); }
        else if (dir == 1 && sp == 67) {
            int t = hvns_dhcp_type(pl, pn);
            if (t == 2) HVNS_ADD(s->dhcp_offer); else if (t == 5) HVNS_ADD(s->dhcp_ack); else if (t == 6) HVNS_ADD(s->dhcp_nak);
        } else if (dir == 0 && dp == 53) HVNS_ADD(s->dns_q);
        else if (dir == 1 && sp == 53 && pn >= 12) {
            unsigned fl = hvns_r16(pl + 2), an = hvns_r16(pl + 6);
            if ((fl & 0x8000) == 0) return;   /* a query, not a reply */
            if ((fl & 15) == 0 && an > 0) HVNS_ADD(s->dns_ok); else HVNS_ADD(s->dns_bad);
        }
    } else if (proto == 6 && l4n >= 20) {
        unsigned fl = l4[13], off = (unsigned)(l4[12] >> 4) * 4;
        if (dir == 0 && (fl & 0x12) == 0x02) HVNS_ADD(s->tcp_syn);
        else if (dir == 1 && (fl & 0x12) == 0x12) HVNS_ADD(s->tcp_synack);
        else if (dir == 1 && (fl & 0x04)) {
            HVNS_ADD(s->tcp_rst); if (fl & 0x10) HVNS_ADD(s->tcp_rst_ack);
            /* key = remote ip (the frame's source) | remote port | guest port. The first HVNS_RST_TRACK distinct connections are tracked (compare-exchange claim, bounded, no allocation, no lock);
               later ones are only added to rst_untracked, so a mass of RSTs outside the table is visible as such. */
            uint64_t key = (uint64_t)f[26] << 56 | (uint64_t)f[27] << 48 | (uint64_t)f[28] << 40 | (uint64_t)f[29] << 32 | (uint64_t)hvns_r16(l4) << 16 | hvns_r16(l4 + 2);
            int hit = 0;
            for (int i = 0; i < HVNS_RST_TRACK && !hit; i++) {
                uint64_t cur = __atomic_load_n(&s->rst_key[i], __ATOMIC_RELAXED), zero = 0;
                if (cur == 0 && __atomic_compare_exchange_n(&s->rst_key[i], &zero, key, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) cur = key;
                else if (cur == 0) cur = __atomic_load_n(&s->rst_key[i], __ATOMIC_RELAXED);
                if (cur == key) { HVNS_ADD(s->rst_cnt[i]); hit = 1; }
            }
            if (!hit) HVNS_ADD(s->rst_untracked);
        }
        else if (dir == 0 && (fl & 0x04)) HVNS_ADD(s->tcp_rst_tx);
        if (off >= 20 && l4n >= off + 6) {   /* TLS record header + handshake type */
            const uint8_t *pl = l4 + off;
            if (pl[0] == 0x16 && pl[1] == 0x03) { if (dir == 0 && pl[5] == 1) HVNS_ADD(s->tls_ch); else if (dir == 1 && pl[5] == 2) HVNS_ADD(s->tls_sh); }
            else if (pl[0] == 0x15 && pl[1] == 0x03 && dir == 1) HVNS_ADD(s->tls_alert);
        }
    }
}

static inline const char *hv_net_stage_dhcp(const HvNetStatus *s) {
    return HVNS_GET(s->dhcp_ack) ? "ack" : HVNS_GET(s->dhcp_nak) ? "nak" : HVNS_GET(s->dhcp_offer) ? "offered" : HVNS_GET(s->dhcp_req) ? "requested" : "none";
}
static inline const char *hv_net_stage_dns(const HvNetStatus *s) {
    return HVNS_GET(s->dns_ok) ? "answered" : HVNS_GET(s->dns_bad) ? "failed" : HVNS_GET(s->dns_q) ? "asked" : "none";
}
static inline const char *hv_net_stage_tcp(const HvNetStatus *s) {
    return HVNS_GET(s->tcp_synack) ? "established" : HVNS_GET(s->tcp_rst) ? "refused" : HVNS_GET(s->tcp_syn) ? "syn" : "none";
}
static inline const char *hv_net_stage_tls(const HvNetStatus *s) {
    return HVNS_GET(s->tls_sh) ? "server_hello" : HVNS_GET(s->tls_alert) ? "alert" : HVNS_GET(s->tls_ch) ? "client_hello" : "none";
}
/* Strongest stage seen; "none" unless the attach succeeded. */
static inline const char *hv_net_evidence(const HvNetStatus *s) {
    if (__atomic_load_n(&s->state, __ATOMIC_ACQUIRE) != HV_NET_ATTACH_OK) return "none";
    if (HVNS_GET(s->tls_sh)) return "tls_server_hello";
    if (HVNS_GET(s->tcp_synack)) return "tcp_established";
    if (HVNS_GET(s->dns_ok)) return "dns_answered";
    if (HVNS_GET(s->dhcp_ack)) return "dhcp_ack";
    return "none";
}

/* "rst_rx=N rst_rx_ack=N rst_tx=N rx_qdrop=N tx_qdrop=N rx_dev_drop=N rx_nobuf=N rst_conns=N rst_untracked=N rst_top=ip:rport/gport*count,..." (or "none"): the split the plain tcp_rst count lacks.
   rst_rx = per-FRAME count of RSTs for the guest, so one dead connection the guest keeps talking to counts many times. rst_conns = distinct connections that got an RST (saturates at HVNS_RST_TRACK, printed
   with a "+"); rst_untracked = RST frames of connections that did not fit the table; rst_top = the HVNS_RST_TOP tracked connections with the MOST RST frames (chosen among the first HVNS_RST_TRACK seen). */
static inline int hv_net_rst_text(const HvNetStatus *s, char *buf, size_t cap) {
    int used = 0, order[HVNS_RST_TOP], no = 0;
    for (int i = 0; i < HVNS_RST_TRACK; i++) {
        if (!HVNS_GET(s->rst_key[i])) continue;
        used++;
        uint64_t c = HVNS_GET(s->rst_cnt[i]); int p = no < HVNS_RST_TOP ? no : HVNS_RST_TOP;
        if (no == HVNS_RST_TOP && c <= HVNS_GET(s->rst_cnt[order[HVNS_RST_TOP - 1]])) continue;
        if (no < HVNS_RST_TOP) no++;
        p = no - 1;
        while (p > 0 && HVNS_GET(s->rst_cnt[order[p - 1]]) < c) { order[p] = order[p - 1]; p--; }
        order[p] = i;
    }
    int n = snprintf(buf, cap, "rst_rx=%llu rst_rx_ack=%llu rst_tx=%llu rx_qdrop=%llu tx_qdrop=%llu rx_dev_drop=%llu rx_nobuf=%llu rst_conns=%d%s rst_untracked=%llu rst_top=", (unsigned long long)HVNS_GET(s->tcp_rst),
                     (unsigned long long)HVNS_GET(s->tcp_rst_ack), (unsigned long long)HVNS_GET(s->tcp_rst_tx), (unsigned long long)HVNS_GET(s->rx_qdrop), (unsigned long long)HVNS_GET(s->tx_qdrop),
                     (unsigned long long)HVNS_GET(s->rx_dev_drop), (unsigned long long)HVNS_GET(s->rx_nobuf), used, used >= HVNS_RST_TRACK ? "+" : "", (unsigned long long)HVNS_GET(s->rst_untracked));
    for (int j = 0; j < no && n > 0 && (size_t)n < cap; j++) {
        int i = order[j]; uint64_t k = HVNS_GET(s->rst_key[i]);
        n += snprintf(buf + n, cap - (size_t)n, "%s%u.%u.%u.%u:%u/%u*%llu", j ? "," : "", (unsigned)(k >> 56) & 255, (unsigned)(k >> 48) & 255, (unsigned)(k >> 40) & 255, (unsigned)(k >> 32) & 255,
                      (unsigned)(k >> 16) & 0xffff, (unsigned)k & 0xffff, (unsigned long long)HVNS_GET(s->rst_cnt[i]));
    }
    if (!no && n > 0 && (size_t)n < cap) n += snprintf(buf + n, cap - (size_t)n, "none");
    return n;
}

/* One log line, "g7-net-status: key=value ...", no spaces inside a value. Returns the length (like snprintf, truncated to cap). */
static inline int hv_net_status_line(const HvNetStatus *s, char *buf, size_t cap) {
    int st = __atomic_load_n(&s->state, __ATOMIC_ACQUIRE);
    char rt[400]; hv_net_rst_text(s, rt, sizeof rt);
    return snprintf(buf, cap, "g7-net-status: state=%s reason=%s dhcp=%s dns=%s tcp=%s tls=%s evidence=%s dns_q=%llu dns_ok=%llu tcp_syn=%llu tcp_synack=%llu tcp_rst=%llu tls_ch=%llu tls_sh=%llu share_route=%s %s "
                    "(host view of frames at the virtio-net boundary; a successful attach only means libslirp started, not that the network works; tls completion is never claimed)",
                    hv_net_state_name(st), s->reason[0] ? s->reason : "none", hv_net_stage_dhcp(s), hv_net_stage_dns(s), hv_net_stage_tcp(s), hv_net_stage_tls(s), hv_net_evidence(s),
                    (unsigned long long)HVNS_GET(s->dns_q), (unsigned long long)HVNS_GET(s->dns_ok), (unsigned long long)HVNS_GET(s->tcp_syn), (unsigned long long)HVNS_GET(s->tcp_synack),
                    (unsigned long long)HVNS_GET(s->tcp_rst), (unsigned long long)HVNS_GET(s->tls_ch), (unsigned long long)HVNS_GET(s->tls_sh),
                    s->share_route < 0 ? "not_asked" : s->share_route ? "ok" : "failed", rt);
}
#endif

/* Host test of host/net_status.h (no libslirp, no machine): the guest-network status words and the frame classifier.
   Frames are built here from RFC literals (DHCP option 53 values 1/2/3/5/6, DNS header flags, TCP flag bits, TLS record type 0x16/0x15 + handshake type 1/2),
   never taken from net_slirp.c output. Scope: source/host (x86-64 Linux); nothing device-verified.
   Build: cc -std=gnu11 -Wall -Wextra -Ihost tests/test_net_status.c -o OUT && OUT   (tools/slirp-net-test.sh runs it too) */
#include <stdio.h>
#include <string.h>
#include "net_status.h"
static int fails, passes;
#define CHECK(c, ...) do { if (c) { passes++; printf("PASS "); } else { fails++; printf("FAIL "); } printf(__VA_ARGS__); printf("\n"); } while (0)
static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
/* Ethernet + IPv4 (ihl 5) + L4 header/payload; returns the total length */
static unsigned ip(uint8_t *f, unsigned proto, const uint8_t *l4, unsigned n) {
    memset(f, 0, 14 + 20); put16(f + 12, 0x0800); f[14] = 0x45; f[23] = (uint8_t)proto; memcpy(f + 34, l4, n); return 34 + n;
}
static unsigned udp(uint8_t *f, unsigned sp, unsigned dp, const uint8_t *pl, unsigned n) {
    uint8_t b[1500]; memset(b, 0, 8); put16(b, sp); put16(b + 2, dp); put16(b + 4, 8 + n); memcpy(b + 8, pl, n); return ip(f, 17, b, 8 + n);
}
static unsigned tcp(uint8_t *f, unsigned sp, unsigned dp, unsigned flags, const uint8_t *pl, unsigned n) {
    uint8_t b[1500]; memset(b, 0, 20); put16(b, sp); put16(b + 2, dp); b[12] = 5 << 4; b[13] = (uint8_t)flags; if (n) memcpy(b + 20, pl, n); return ip(f, 6, b, 20 + n);
}
static unsigned dhcp(uint8_t *f, int from_server, int type) {
    uint8_t p[300]; memset(p, 0, sizeof p); p[0] = from_server ? 2 : 1; p[236] = 0x63; p[237] = 0x82; p[238] = 0x53; p[239] = 0x63;
    p[240] = 53; p[241] = 1; p[242] = (uint8_t)type; p[243] = 255;
    return from_server ? udp(f, 67, 68, p, 244) : udp(f, 68, 67, p, 244);
}
static unsigned dnsq(uint8_t *f, int reply, unsigned rcode, unsigned an) {
    uint8_t p[32]; memset(p, 0, sizeof p); put16(p, 0xbeef); put16(p + 2, reply ? (0x8180 | rcode) : 0x0100); put16(p + 4, 1); put16(p + 6, an);
    return reply ? udp(f, 53, 40000, p, 32) : udp(f, 40000, 53, p, 32);
}
static void line(const HvNetStatus *s, char *b, size_t n) { hv_net_status_line(s, b, n); }
int main(void) {
    uint8_t f[1600]; unsigned n; char l[1024];
    HvNetStatus s; hv_net_status_reset(&s);
    /* 1. a fresh status is OFF and proves nothing */
    line(&s, l, sizeof l);
    CHECK(strstr(l, "state=OFF") && strstr(l, "dhcp=none dns=none tcp=none tls=none evidence=none"), "fresh status: OFF, every stage none: %.90s", l);
    /* 2. REQUESTED is not ATTACH_OK, and carries no evidence even with traffic */
    hv_net_status_store(&s, HV_NET_REQUESTED, "");
    n = dhcp(f, 0, 1); hv_net_status_frame(&s, 0, f, n); n = dhcp(f, 1, 5); hv_net_status_frame(&s, 1, f, n);
    line(&s, l, sizeof l);
    CHECK(strstr(l, "state=REQUESTED") && !strstr(l, "state=ATTACH_OK") && strstr(l, "evidence=none"), "REQUESTED with frames seen: still not OK, evidence none");
    /* 3. attach failure keeps its reason, is never OK, never carries evidence */
    hv_net_status_store(&s, HV_NET_ATTACH_FAILED, "slirp new returned\nnull=1");
    line(&s, l, sizeof l);
    CHECK(strstr(l, "state=ATTACH_FAILED reason=slirp_new_returned_null_1 ") && strstr(l, "evidence=none") && !strstr(l, "ATTACH_OK"), "ATTACH_FAILED(reason) sanitised to one token, evidence none: %.100s", l);
    /* 4. DHCP stages: request < offered < ack; nak is its own word */
    hv_net_status_reset(&s); hv_net_status_store(&s, HV_NET_ATTACH_OK, "");
    n = dhcp(f, 0, 1); hv_net_status_frame(&s, 0, f, n); CHECK(!strcmp(hv_net_stage_dhcp(&s), "requested"), "DISCOVER -> requested");
    n = dhcp(f, 1, 2); hv_net_status_frame(&s, 1, f, n); CHECK(!strcmp(hv_net_stage_dhcp(&s), "offered"), "OFFER -> offered");
    n = dhcp(f, 0, 3); hv_net_status_frame(&s, 0, f, n); n = dhcp(f, 1, 5); hv_net_status_frame(&s, 1, f, n);
    CHECK(!strcmp(hv_net_stage_dhcp(&s), "ack") && !strcmp(hv_net_evidence(&s), "dhcp_ack"), "ACK -> ack, evidence dhcp_ack (and nothing stronger)");
    HvNetStatus nk; hv_net_status_reset(&nk); n = dhcp(f, 1, 6); hv_net_status_frame(&nk, 1, f, n); CHECK(!strcmp(hv_net_stage_dhcp(&nk), "nak"), "NAK -> nak");
    /* 5. DNS: a query is only 'asked'; an empty / error reply is 'failed', not 'answered'; a reply with RCODE 0 and an answer is 'answered' */
    n = dnsq(f, 0, 0, 0); hv_net_status_frame(&s, 0, f, n); CHECK(!strcmp(hv_net_stage_dns(&s), "asked"), "query only -> asked");
    n = dnsq(f, 1, 3, 0); hv_net_status_frame(&s, 1, f, n); CHECK(!strcmp(hv_net_stage_dns(&s), "failed"), "NXDOMAIN reply -> failed");
    n = dnsq(f, 1, 0, 0); hv_net_status_frame(&s, 1, f, n); CHECK(!strcmp(hv_net_stage_dns(&s), "failed"), "RCODE 0 without an answer record -> still failed");
    n = dnsq(f, 1, 0, 1); hv_net_status_frame(&s, 1, f, n); CHECK(!strcmp(hv_net_stage_dns(&s), "answered") && !strcmp(hv_net_evidence(&s), "dns_answered"), "RCODE 0 + 1 answer -> answered");
    /* 6. TCP: SYN alone is 'syn' (not established); RST alone is 'refused'; SYN-ACK is 'established' */
    n = tcp(f, 40001, 443, 0x02, NULL, 0); hv_net_status_frame(&s, 0, f, n); CHECK(!strcmp(hv_net_stage_tcp(&s), "syn"), "SYN -> syn");
    n = tcp(f, 443, 40001, 0x14, NULL, 0); hv_net_status_frame(&s, 1, f, n); CHECK(!strcmp(hv_net_stage_tcp(&s), "refused"), "RST|ACK -> refused");
    n = tcp(f, 443, 40001, 0x12, NULL, 0); hv_net_status_frame(&s, 1, f, n); CHECK(!strcmp(hv_net_stage_tcp(&s), "established") && !strcmp(hv_net_evidence(&s), "tcp_established"), "SYN|ACK -> established");
    n = tcp(f, 40001, 443, 0x12, NULL, 0); hv_net_status_frame(&s, 0, f, n); CHECK(HVNS_GET(s.tcp_syn) == 1, "a SYN|ACK the guest SENDS is not counted as an outgoing SYN");
    /* 7. TLS: ClientHello / ServerHello recognised by record + handshake type; an alert is its own word; plain bytes are not TLS; completion never claimed */
    { const uint8_t ch[] = {0x16, 3, 1, 0, 5, 1, 0, 0, 1, 0}; n = tcp(f, 40001, 443, 0x18, ch, sizeof ch); hv_net_status_frame(&s, 0, f, n); CHECK(!strcmp(hv_net_stage_tls(&s), "client_hello"), "ClientHello -> client_hello"); }
    { const uint8_t xx[] = "GET / HTTP/1.1\r\n"; HvNetStatus pl; hv_net_status_reset(&pl); n = tcp(f, 40002, 443, 0x18, xx, sizeof xx); hv_net_status_frame(&pl, 0, f, n); CHECK(!strcmp(hv_net_stage_tls(&pl), "none"), "plain HTTP bytes -> tls none"); }
    { const uint8_t al[] = {0x15, 3, 3, 0, 2, 2, 40}; HvNetStatus a2; hv_net_status_reset(&a2); n = tcp(f, 443, 40001, 0x18, al, sizeof al); hv_net_status_frame(&a2, 1, f, n); CHECK(!strcmp(hv_net_stage_tls(&a2), "alert"), "alert record from the server -> alert"); }
    { const uint8_t sh[] = {0x16, 3, 3, 0, 5, 2, 0, 0, 1, 0}; n = tcp(f, 443, 40001, 0x18, sh, sizeof sh); hv_net_status_frame(&s, 1, f, n); }
    line(&s, l, sizeof l);
    CHECK(!strcmp(hv_net_stage_tls(&s), "server_hello") && strstr(l, "tls=server_hello evidence=tls_server_hello") && strstr(l, "tls completion is never claimed") && !strstr(l, "tls=ok") && !strstr(l, "internet=on"), "ServerHello -> server_hello, line never says ok/internet");
    /* 8. evidence follows the state: the same counters under FAILED / OFF / REQUESTED give evidence none */
    for (int st = HV_NET_OFF; st <= HV_NET_ATTACH_FAILED; st++) { if (st == HV_NET_ATTACH_OK) continue; hv_net_status_store(&s, st, "x"); CHECK(!strcmp(hv_net_evidence(&s), "none"), "state %s: evidence none although stages are filled", hv_net_state_name(st)); }
    /* 9. junk and non-IPv4 frames are ignored, not crashed on */
    { uint8_t j[20] = {0}; hv_net_status_frame(&s, 0, j, 20); hv_net_status_frame(&s, 1, f, 0); uint8_t a[60] = {0}; put16(a + 12, 0x0806); hv_net_status_frame(&s, 0, a, 60); CHECK(1, "short/ARP/zero-length frames ignored"); }
    /* 10. share route word */
    hv_net_status_reset(&s); s.share_route = 0; line(&s, l, sizeof l); CHECK(strstr(l, "share_route=failed") != NULL, "failed share route is reported, not hidden");
    /* 11. RST split: frames FOR the guest (rx, RST and RST|ACK), frames the guest SENT (tx), and the first distinct connections */
    {
        HvNetStatus r; hv_net_status_reset(&r); char t2[300];
        for (int i = 0; i < 6; i++) {   /* 6 distinct remote ports, the first three also repeated */
            n = tcp(f, 443, 50000 + (unsigned)i, i % 2 ? 0x14 : 0x04, NULL, 0); f[26] = 17; f[27] = 253; f[28] = 1; f[29] = (uint8_t)i;
            hv_net_status_frame(&r, 1, f, n);
            if (i < 3) hv_net_status_frame(&r, 1, f, n);
        }
        n = tcp(f, 50000, 443, 0x04, NULL, 0); hv_net_status_frame(&r, 0, f, n);
        n = tcp(f, 443, 50000, 0x10, NULL, 0); hv_net_status_frame(&r, 1, f, n);   /* plain ACK: not an RST */
        hv_net_rst_text(&r, t2, sizeof t2);
        CHECK(r.tcp_rst == 9 && r.tcp_rst_ack == 4 && r.tcp_rst_tx == 1, "rst counters: rx=9 (per frame), rx|ACK=4, guest-sent=1, plain ACK not counted: %s", t2);
        CHECK(strstr(t2, "rst_conns=6 rst_untracked=0 rst_top=17.253.1.0:443/50000*2,17.253.1.1:443/50001*2,17.253.1.2:443/50002*2,17.253.1.3:443/50003*1") != NULL, "rst_top = the 4 tracked connections with the most RST frames (ties keep first-seen order), 6 distinct seen: %s", t2);
        HvNetStatus z; hv_net_status_reset(&z); hv_net_rst_text(&z, t2, sizeof t2);
        CHECK(strstr(t2, "rst_top=none") && strstr(t2, "rx_qdrop=0 tx_qdrop=0 rx_dev_drop=0 rx_nobuf=0 rst_conns=0 rst_untracked=0"), "no RST: rst_top=none: %s", t2);
        line(&r, l, sizeof l); CHECK(strstr(l, "tcp_rst=9 ") && strstr(l, " rst_rx=9 ") && strstr(l, "rst_top=17.253.1.0"), "status line carries the split");
    }
    /* 12. a mass of RSTs: one late connection with a huge count beats the early ones in rst_top; connections beyond the table are counted as untracked, conns saturates with "+" */
    {
        HvNetStatus m; hv_net_status_reset(&m); char t3[500]; uint8_t g[80]; uint32_t k;
        for (unsigned i = 0; i < HVNS_RST_TRACK + 10; i++) { k = tcp(g, 443, 40000 + i, 0x04, NULL, 0); g[26] = 9; g[27] = 9; g[28] = 9; g[29] = 9; hv_net_status_frame(&m, 1, g, k); }
        k = tcp(g, 443, 40000 + 20, 0x04, NULL, 0); g[26] = 9; g[27] = 9; g[28] = 9; g[29] = 9; for (int i = 0; i < 1000; i++) hv_net_status_frame(&m, 1, g, k);   /* tracked connection #20: 1001 frames */
        k = tcp(g, 443, 40000 + HVNS_RST_TRACK + 3, 0x04, NULL, 0); g[26] = 9; g[27] = 9; g[28] = 9; g[29] = 9; for (int i = 0; i < 50; i++) hv_net_status_frame(&m, 1, g, k);   /* beyond the table */
        hv_net_rst_text(&m, t3, sizeof t3);
        CHECK(m.tcp_rst == HVNS_RST_TRACK + 10 + 1000 + 50, "mass: every RST frame counted: %llu", (unsigned long long)m.tcp_rst);
        CHECK(strstr(t3, "rst_conns=64+ ") && strstr(t3, "rst_untracked=60 ") && strstr(t3, "rst_top=9.9.9.9:443/40020*1001,") != NULL, "mass: 64+ tracked, 10+50 untracked (the beyond-table connection is not tracked), the hot connection leads rst_top: %s", t3);
        uint64_t sum = m.rst_untracked; for (int i = 0; i < HVNS_RST_TRACK; i++) sum += m.rst_cnt[i];
        CHECK(sum == m.tcp_rst, "mass: tracked sum + untracked == rst_rx");
        m.rx_dev_drop = 7; m.rx_nobuf = 9; hv_net_rst_text(&m, t3, sizeof t3); CHECK(strstr(t3, "rx_dev_drop=7 rx_nobuf=9"), "device drop / no-buffer counters are printed");
        line(&m, l, sizeof l); CHECK(strlen(l) < 1000, "status line fits the 1024-byte buffers: %zu", strlen(l));
    }
    printf("%d passed, %d failed\n", passes, fails);
    return fails ? 1 : 0;
}

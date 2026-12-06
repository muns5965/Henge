/* Host test for the portable DNS backend of host/dns_proxy.c (HV_DNS_GAI): a guest query frame to 10.0.2.3:53 in, the reply frame out. Needs no network: "localhost" resolves from the hosts file. */
#define _GNU_SOURCE
#include "../host/dns_proxy.h"
#include "../core/machine.h"
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <pthread.h>
#include <unistd.h>
#include <time.h>
int hv_knob[HV_K_COUNT];   /* machine.h's knob array; HV_K_DNSPROXY must be nonzero */
static int g_fail;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL line %d: ", __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); g_fail++; } } while (0)
static uint8_t g_rep[2048]; static uint32_t g_replen; static int g_to_guest = -1; static volatile int g_got;
static void send_cb(const uint8_t *f, uint32_t n, int to_guest) { if (n <= sizeof g_rep) memcpy(g_rep, f, n); g_replen = n; g_to_guest = to_guest; __atomic_store_n(&g_got, 1, __ATOMIC_RELEASE); }
static void wr16(uint8_t *p, unsigned v) { p[0] = v >> 8; p[1] = v; }
static uint16_t ipck(const uint8_t *p, unsigned n) { uint32_t s = 0; for (unsigned i = 0; i + 1 < n; i += 2) s += p[i] << 8 | p[i + 1]; while (s >> 16) s = (s & 0xffff) + (s >> 16); return (uint16_t)~s; }
static uint32_t build(uint8_t *f, const char *name, unsigned qtype) {
    memset(f, 0, 600);
    static const uint8_t gmac[6] = {2,0x48,0x56,0x4d,0,1}, hmac[6] = {0x52,0x55,10,0,2,2};
    memcpy(f, hmac, 6); memcpy(f + 6, gmac, 6); f[12] = 8;
    uint8_t *ip = f + 14, *udp = ip + 20, *d = udp + 8; unsigned n = 0;
    wr16(d, 0x1234); d[2] = 0x01; wr16(d + 4, 1); n = 12;
    for (const char *p = name; *p;) { const char *e = strchr(p, '.'); unsigned l = e ? (unsigned)(e - p) : (unsigned)strlen(p); d[n++] = l; memcpy(d + n, p, l); n += l; p += l + (e ? 1 : 0); if (!e) break; }
    d[n++] = 0; wr16(d + n, qtype); wr16(d + n + 2, 1); n += 4;
    ip[0] = 0x45; wr16(ip + 2, 20 + 8 + n); ip[8] = 64; ip[9] = 17; ip[12] = 10; ip[15] = 15; ip[16] = 10; ip[17] = 0; ip[18] = 2; ip[19] = 3; wr16(ip + 10, ipck(ip, 20));
    wr16(udp, 49152); wr16(udp + 2, 53); wr16(udp + 4, 8 + n);
    return 14 + 20 + 8 + n;
}
static int ask(const char *name, unsigned qtype) {
    uint8_t f[700]; uint32_t n = build(f, name, qtype);
    __atomic_store_n(&g_got, 0, __ATOMIC_RELEASE); g_replen = 0; g_to_guest = -1;
    int took = hv_dns_proxy_take(f, n, send_cb);
    for (int i = 0; took && i < 400 && !__atomic_load_n(&g_got, __ATOMIC_ACQUIRE); i++) usleep(10000);
    return took && __atomic_load_n(&g_got, __ATOMIC_ACQUIRE);
}
int main(void) {
    hv_knob[HV_K_DNSPROXY] = 1;
    CHECK(ask("localhost", 1), "no reply for localhost A");
    if (g_replen) {
        const uint8_t *ip = g_rep + 14, *udp = ip + 20, *d = udp + 8;
        CHECK(g_to_guest == 1, "reply not flagged to_guest");
        CHECK(ip[12] == 10 && ip[15] == 3 && ip[16] == 10 && ip[19] == 15, "reply addresses wrong: from %u.%u.%u.%u to %u.%u.%u.%u", ip[12], ip[13], ip[14], ip[15], ip[16], ip[17], ip[18], ip[19]);
        CHECK(ipck(ip, 20) == 0, "reply IP checksum bad");
        CHECK(udp[0] == 0 && udp[1] == 53 && udp[2] == 0xc0 && udp[3] == 0, "reply UDP ports wrong");
        CHECK(d[0] == 0x12 && d[1] == 0x34 && (d[2] & 0x80) && (d[3] & 15) == 0, "reply header: id %02x%02x flags %02x%02x", d[0], d[1], d[2], d[3]);
        unsigned an = d[6] << 8 | d[7]; CHECK(an >= 1, "no answer for localhost");
        const uint8_t *r = d + 12 + 11 + 4;   /* header, "localhost" = 1+9+1 bytes, qtype+qclass */
        CHECK(r[0] == 0xc0 && r[1] == 0x0c && r[2] == 0 && r[3] == 1 && r[10] == 0 && r[11] == 4 && r[12] == 127 && r[15] == 1, "A record is not 127.0.0.1");
    }
    CHECK(ask("localhost", 28), "no reply for localhost AAAA");
    CHECK(ask("example.invalid", 1), "no reply for a name that does not exist");
    if (g_replen) { const uint8_t *d = g_rep + 14 + 20 + 8; CHECK((d[3] & 15) == 3 && !(d[6] | d[7]), "an unknown name must be NXDOMAIN with no answer, got rcode %u an %u", d[3] & 15, d[6] << 8 | d[7]); }
    CHECK(ask("localhost", 16), "no reply for a TXT query");
    if (g_replen) { const uint8_t *d = g_rep + 14 + 20 + 8; CHECK((d[3] & 15) == 0 && !(d[6] | d[7]), "a type the backend does not serve must be an empty NOERROR, got rcode %u an %u", d[3] & 15, d[6] << 8 | d[7]); }
    uint64_t a, h, t; hv_dns_proxy_stats(&a, &h, &t); CHECK(a == 4, "answered counter %llu", (unsigned long long)a);
    puts(g_fail ? "DNS_GAI FAIL" : "DNS_GAI OK");
    return g_fail != 0;
}

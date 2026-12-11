/* Host test for the lifecycle of host/dns_proxy.c (HV_DNS_GAI): hv_dns_proxy_start / hv_dns_proxy_stop.
   getaddrinfo is replaced here by a controllable one ("slow.test" blocks until released, "fast.test" answers 127.0.0.1), so the test needs no network and no timing luck.
   What is checked: a lookup that finishes inside the wait is waited for; a lookup that outlives the wait makes stop return -1 and still never sends; after stop nothing is taken;
   start makes the proxy accept lookups again and resets the counters. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "../host/dns_proxy.h"
#include "../core/machine.h"
#include <netdb.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdatomic.h>
#include <pthread.h>
#include <unistd.h>
#include <time.h>
int hv_knob[HV_K_COUNT];
static int g_fail;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL line %d: ", __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); g_fail++; } } while (0)

static atomic_int g_release, g_slow_entered, g_sent;
int getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **res) {
    (void)service;
    if (node && !strcmp(node, "slow.test")) {
        atomic_fetch_add(&g_slow_entered, 1);
        while (!atomic_load(&g_release)) usleep(1000);
    }
    struct addrinfo *ai = calloc(1, sizeof *ai + sizeof(struct sockaddr_in));
    struct sockaddr_in *sa = (struct sockaddr_in *)(ai + 1);
    sa->sin_family = AF_INET; sa->sin_addr.s_addr = htonl(0x7f000001);
    ai->ai_family = hints && hints->ai_family ? hints->ai_family : AF_INET;
    if (ai->ai_family != AF_INET) { free(ai); *res = NULL; return EAI_NONAME; }
    ai->ai_socktype = SOCK_STREAM; ai->ai_addrlen = sizeof *sa; ai->ai_addr = (struct sockaddr *)sa;
    *res = ai;
    return 0;
}
void freeaddrinfo(struct addrinfo *ai) { free(ai); }

static void send_cb(const uint8_t *f, uint32_t n, int to_guest) { (void)f; (void)n; (void)to_guest; atomic_fetch_add(&g_sent, 1); }
static void wr16(uint8_t *p, unsigned v) { p[0] = v >> 8; p[1] = v; }
static uint16_t ipck(const uint8_t *p, unsigned n) { uint32_t s = 0; for (unsigned i = 0; i + 1 < n; i += 2) s += p[i] << 8 | p[i + 1]; while (s >> 16) s = (s & 0xffff) + (s >> 16); return (uint16_t)~s; }
static uint32_t build(uint8_t *f, const char *name) {
    memset(f, 0, 600);
    static const uint8_t gmac[6] = {2,0x48,0x56,0x4d,0,1}, hmac[6] = {0x52,0x55,10,0,2,2};
    memcpy(f, hmac, 6); memcpy(f + 6, gmac, 6); f[12] = 8;
    uint8_t *ip = f + 14, *udp = ip + 20, *d = udp + 8; unsigned n = 0;
    wr16(d, 0x1234); d[2] = 0x01; wr16(d + 4, 1); n = 12;
    for (const char *p = name; *p;) { const char *e = strchr(p, '.'); unsigned l = e ? (unsigned)(e - p) : (unsigned)strlen(p); d[n++] = l; memcpy(d + n, p, l); n += l; p += l + (e ? 1 : 0); if (!e) break; }
    d[n++] = 0; wr16(d + n, 1); wr16(d + n + 2, 1); n += 4;
    ip[0] = 0x45; wr16(ip + 2, 20 + 8 + n); ip[8] = 64; ip[9] = 17; ip[12] = 10; ip[15] = 15; ip[16] = 10; ip[17] = 0; ip[18] = 2; ip[19] = 3; wr16(ip + 10, ipck(ip, 20));
    wr16(udp, 49152); wr16(udp + 2, 53); wr16(udp + 4, 8 + n);
    return 14 + 20 + 8 + n;
}
static int take(const char *name) { uint8_t f[700]; uint32_t n = build(f, name); return hv_dns_proxy_take(f, n, send_cb); }
static int64_t now_ms(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000; }
static void wait_sent(int want) { for (int i = 0; i < 300 && atomic_load(&g_sent) < want; i++) usleep(10000); }
static void *releaser(void *arg) { usleep((useconds_t)(intptr_t)arg * 1000); atomic_store(&g_release, 1); return NULL; }

int main(void) {
    hv_knob[HV_K_DNSPROXY] = 1;
    hv_dns_proxy_start();

    /* 1. a normal lookup is answered */
    CHECK(take("fast.test") == 1, "fast lookup not taken");
    wait_sent(1);
    CHECK(atomic_load(&g_sent) == 1, "fast lookup was not answered (sent %d)", atomic_load(&g_sent));
    uint64_t a, h, t; hv_dns_proxy_stats(&a, &h, &t);
    CHECK(a == 1, "answered counter %llu, want 1", (unsigned long long)a);

    /* 2. stop with nothing running returns at once */
    { int64_t t0 = now_ms(); CHECK(hv_dns_proxy_stop(2000) == 0, "stop with no lookup must return 0"); CHECK(now_ms() - t0 < 500, "stop with no lookup took %lld ms", (long long)(now_ms() - t0)); }
    hv_dns_proxy_start();

    /* 3. a lookup that finishes inside the wait is waited for, and sends nothing once stop was called */
    int sent_before = atomic_load(&g_sent);
    atomic_store(&g_release, 0); atomic_store(&g_slow_entered, 0);
    CHECK(take("slow.test") == 1, "slow lookup not taken");
    for (int i = 0; i < 300 && !atomic_load(&g_slow_entered); i++) usleep(1000);
    CHECK(atomic_load(&g_slow_entered) == 1, "the slow lookup never started");
    pthread_t rt; pthread_create(&rt, NULL, releaser, (void *)(intptr_t)150);
    { int64_t t0 = now_ms(); int r = hv_dns_proxy_stop(3000); int64_t dt = now_ms() - t0;
      CHECK(r == 0, "stop must see the lookup finish (returned %d)", r);
      CHECK(dt >= 100, "stop returned after %lld ms: it did not wait for the running lookup", (long long)dt); }
    pthread_join(rt, NULL);
    usleep(50000);
    CHECK(atomic_load(&g_sent) == sent_before, "a lookup finished after stop was called, yet it sent a frame");

    /* 4. after stop nothing is taken */
    CHECK(take("fast.test") == 0, "a lookup was taken after stop");
    usleep(50000);
    CHECK(atomic_load(&g_sent) == sent_before, "a frame was sent after stop");

    /* 5. a lookup that outlives the wait: stop returns -1 in bounded time and the late lookup still sends nothing */
    hv_dns_proxy_start();
    atomic_store(&g_release, 0); atomic_store(&g_slow_entered, 0);
    CHECK(take("slow.test") == 1, "slow lookup (2) not taken");
    for (int i = 0; i < 300 && !atomic_load(&g_slow_entered); i++) usleep(1000);
    { int64_t t0 = now_ms(); int r = hv_dns_proxy_stop(200); int64_t dt = now_ms() - t0;
      CHECK(r == -1, "stop must report a lookup that outlived the wait (returned %d)", r);
      CHECK(dt >= 150 && dt < 1500, "stop took %lld ms for a 200 ms bound", (long long)dt); }
    atomic_store(&g_release, 1);
    usleep(150000);
    CHECK(atomic_load(&g_sent) == sent_before, "the late lookup sent a frame after stop");

    /* 6. start again: lookups are accepted, counters are reset */
    hv_dns_proxy_start();
    hv_dns_proxy_stats(&a, &h, &t);
    CHECK(a == 0 && h == 0 && t == 0, "counters not reset by start (%llu %llu %llu)", (unsigned long long)a, (unsigned long long)h, (unsigned long long)t);
    CHECK(take("fast.test") == 1, "lookup not taken after start");
    wait_sent(sent_before + 1);
    CHECK(atomic_load(&g_sent) == sent_before + 1, "lookup after start not answered");
    hv_dns_proxy_stop(2000);

    puts(g_fail ? "DNS_LIFECYCLE FAIL" : "DNS_LIFECYCLE OK");
    return g_fail != 0;
}

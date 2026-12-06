/* Host tests for core/hv_evq.h: order, ownership of the copy, no silent loss at the cap, producers vs one consumer, pending bits. */
#include "../core/hv_evq.h"
#include <assert.h>
#include <stdio.h>
static int g_fail;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)

typedef struct { uint32_t seen[8192]; uint32_t n; uint32_t lastw0; int order_ok; } Rec;
static void rec_fn(void *c, const uint32_t *w, uint32_t n) { Rec *r = c; if (r->n < 8192) r->seen[r->n] = n ? w[0] : 0xffffffffu; r->n++; (void)n; }

static void t_order_and_ownership(void) {
    HvEvq q; hv_evq_init(&q, 16, 4096);
    uint32_t buf[3] = { 1, 2, 3 };
    CHECK(hv_evq_push(&q, buf, 3) == 0);
    buf[0] = 99;                       /* the caller reuses its buffer: the queued copy must not change */
    CHECK(hv_evq_push(&q, buf, 3) == 0);
    uint32_t z = 7; CHECK(hv_evq_push(&q, &z, 0) == 0);   /* empty command is legal */
    Rec r = {0};
    CHECK(hv_evq_drain(&q, rec_fn, &r) == 3);
    CHECK(r.seen[0] == 1 && r.seen[1] == 99 && r.seen[2] == 0xffffffffu);
    CHECK(hv_evq_size(&q) == 0);
    CHECK(hv_evq_destroy(&q) == 0);
}

static void t_cap_refuses_never_drops(void) {
    HvEvq q; hv_evq_init(&q, 4, 1u << 20);
    uint32_t ok = 0, bad = 0;
    for (uint32_t i = 0; i < 10; i++) { if (hv_evq_push(&q, &i, 1) == 0) ok++; else bad++; }
    CHECK(ok == 4 && bad == 6 && hv_evq_refused(&q) == 6);
    Rec r = {0}; CHECK(hv_evq_drain(&q, rec_fn, &r) == 4);
    CHECK(r.seen[0] == 0 && r.seen[1] == 1 && r.seen[2] == 2 && r.seen[3] == 3);   /* the first four, in order; the refused six are the caller's to run */
    HvEvq b; hv_evq_init(&b, 100, 8);   /* byte cap */
    uint32_t w[2] = { 5, 6 };
    CHECK(hv_evq_push(&b, w, 2) == 0 && hv_evq_push(&b, w, 1) == -1);
    CHECK(hv_evq_destroy(&b) == 1);
    CHECK(hv_evq_destroy(&q) == 0);
}

static void t_push_during_drain_is_ordered(void) {
    HvEvq q; hv_evq_init(&q, 64, 4096);
    for (uint32_t i = 0; i < 3; i++) hv_evq_push(&q, &i, 1);
    struct C { HvEvq *q; uint32_t seen[16]; uint32_t n; } c = { &q, {0}, 0 };
    void h(void *x, const uint32_t *w, uint32_t n) { struct C *cc = x; (void)n; cc->seen[cc->n++] = w[0]; if (w[0] == 1) { uint32_t v = 100; hv_evq_push(cc->q, &v, 1); } }
    hv_evq_drain(&q, h, &c);
    CHECK(c.n == 4 && c.seen[0] == 0 && c.seen[1] == 1 && c.seen[2] == 2 && c.seen[3] == 100);   /* a command pushed by a handler runs after those already queued */
    hv_evq_destroy(&q);
}

typedef struct { HvEvq *q; uint32_t id, count; } Prod;
static void *prod_fn(void *a) {
    Prod *p = a; uint32_t sent = 0;
    while (sent < p->count) { uint32_t v[2] = { p->id, sent }; if (hv_evq_push(p->q, v, 2) == 0) sent++; else sched_yield(); }
    return NULL;
}
typedef struct { uint32_t next[4]; uint32_t total; int ordered; } Ck;
static void ck_fn(void *c, const uint32_t *w, uint32_t n) { Ck *k = c; (void)n; if (w[1] != k->next[w[0]]) k->ordered = 0; k->next[w[0]] = w[1] + 1; k->total++; }
static void t_producers_one_consumer(void) {
    HvEvq q; hv_evq_init(&q, 64, 1u << 20);
    enum { NP = 4, PER = 20000 };
    pthread_t th[NP]; Prod pr[NP];
    for (int i = 0; i < NP; i++) { pr[i] = (Prod){ &q, (uint32_t)i, PER }; pthread_create(&th[i], NULL, prod_fn, &pr[i]); }
    Ck k = { {0}, 0, 1 };
    while (k.total < NP * PER) hv_evq_drain(&q, ck_fn, &k);
    for (int i = 0; i < NP; i++) pthread_join(th[i], NULL);
    hv_evq_drain(&q, ck_fn, &k);
    CHECK(k.total == NP * PER);        /* nothing lost, nothing duplicated */
    CHECK(k.ordered);                  /* per-producer order kept */
    CHECK(hv_evq_destroy(&q) == 0);
}

static HvPendBits g_pb; static _Atomic uint32_t g_taken; static _Atomic int g_stop;
static void *pb_setter(void *a) { uint32_t bit = 1u << (uintptr_t)a; for (int i = 0; i < 100000; i++) { hv_pendbits_or(&g_pb, bit); } return NULL; }
static void *pb_taker(void *a) { (void)a; while (!atomic_load(&g_stop)) atomic_fetch_or(&g_taken, hv_pendbits_take(&g_pb)); return NULL; }
static void t_pendbits(void) {
    CHECK(hv_pendbits_take(&g_pb) == 0);
    hv_pendbits_or(&g_pb, 1); hv_pendbits_or(&g_pb, 8);
    CHECK(hv_pendbits_take(&g_pb) == 9 && hv_pendbits_take(&g_pb) == 0);
    pthread_t s[4], t[2];
    for (uintptr_t i = 0; i < 4; i++) pthread_create(&s[i], NULL, pb_setter, (void *)i);
    for (int i = 0; i < 2; i++) pthread_create(&t[i], NULL, pb_taker, NULL);
    for (int i = 0; i < 4; i++) pthread_join(s[i], NULL);
    atomic_store(&g_stop, 1);
    for (int i = 0; i < 2; i++) pthread_join(t[i], NULL);
    atomic_fetch_or(&g_taken, hv_pendbits_take(&g_pb));
    CHECK(atomic_load(&g_taken) == 0xfu);   /* every bit raised by any setter reached some taker */
}

int main(void) {
    t_order_and_ownership(); t_cap_refuses_never_drops(); t_push_during_drain_is_ordered(); t_producers_one_consumer(); t_pendbits();
    printf(g_fail ? "HV_EVQ FAIL (%d)\n" : "HV_EVQ OK\n", g_fail);
    return g_fail != 0;
}

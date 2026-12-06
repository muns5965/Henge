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

struct PdC { HvEvq *q; uint32_t seen[16]; uint32_t n; };
static void pd_h(void *x, const uint32_t *w, uint32_t n) { struct PdC *cc = x; (void)n; cc->seen[cc->n++] = w[0]; if (w[0] == 1) { uint32_t v = 100; hv_evq_push(cc->q, &v, 1); } }
static void t_push_during_drain_is_ordered(void) {
    HvEvq q; hv_evq_init(&q, 64, 4096);
    for (uint32_t i = 0; i < 3; i++) hv_evq_push(&q, &i, 1);
    struct PdC c = { &q, {0}, 0 };
    hv_evq_drain(&q, pd_h, &c);
    CHECK(c.n == 4 && c.seen[0] == 0 && c.seen[1] == 1 && c.seen[2] == 2 && c.seen[3] == 100);   /* a command pushed by a handler runs after those already queued */
    hv_evq_destroy(&q);
}

static void t_budget_and_size_cap(void) {
    HvEvq q; hv_evq_init(&q, 64, 64);
    for (uint32_t i = 0; i < 10; i++) CHECK(hv_evq_push(&q, &i, 1) == 0);
    Rec r = {0};
    CHECK(hv_evq_drain_n(&q, rec_fn, &r, 4) == 4 && hv_evq_size(&q) == 6);          /* the budget stops after 4; the rest stays queued */
    CHECK(r.seen[3] == 3);
    CHECK(hv_evq_drain_n(&q, rec_fn, &r, 4) == 4 && r.seen[7] == 7);                /* continues in order */
    CHECK(hv_evq_drain_n(&q, rec_fn, &r, 0) == 2 && r.seen[9] == 9);                /* 0 = no limit */
    uint32_t big[32] = {0};
    CHECK(hv_evq_push(&q, big, 17) == -1);                                          /* 68 bytes > 64-byte cap: refused before any allocation */
    CHECK(hv_evq_push(&q, big, 0xffffffffu) == -1);                                 /* absurd length from a corrupt command: refused, no huge malloc */
    CHECK(hv_evq_refused(&q) == 2);
    CHECK(hv_evq_destroy(&q) == 0);
}

/* A producer that was refused drains the queue itself while the real consumer is also draining: handlers must never overlap and the global order must hold. */
typedef struct { _Atomic int in; _Atomic uint32_t overlap; uint32_t last; uint32_t total; int ordered; } Ov;
static void ov_fn(void *c, const uint32_t *w, uint32_t n) { Ov *o = c; (void)n; if (atomic_fetch_add(&o->in, 1) != 0) atomic_fetch_add(&o->overlap, 1); if (o->total && w[0] != o->last + 1) o->ordered = 0; o->last = w[0]; o->total++; atomic_fetch_sub(&o->in, 1); }
typedef struct { HvEvq *q; Ov *o; } OvA;
static void *ov_drainer(void *a) { OvA *x = a; for (int i = 0; i < 20000; i++) hv_evq_drain(x->q, ov_fn, x->o); return NULL; }
static void t_concurrent_drainers_serialized(void) {
    HvEvq q; hv_evq_init(&q, 1024, 1u << 20);
    Ov o = { 0, 0, 0, 0, 1 }; OvA a = { &q, &o };
    pthread_t d[3]; for (int i = 0; i < 3; i++) pthread_create(&d[i], NULL, ov_drainer, &a);
    for (uint32_t i = 0; i < 50000;) { if (hv_evq_push(&q, &i, 1) == 0) i++; else hv_evq_drain(&q, ov_fn, &o); }   /* refused producer drains first, then retries: order kept */
    for (int i = 0; i < 3; i++) pthread_join(d[i], NULL);
    hv_evq_drain(&q, ov_fn, &o);
    CHECK(o.total == 50000 && o.ordered && atomic_load(&o.overlap) == 0);
    CHECK(hv_evq_destroy(&q) == 0);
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
    t_order_and_ownership(); t_cap_refuses_never_drops(); t_push_during_drain_is_ordered(); t_budget_and_size_cap(); t_concurrent_drainers_serialized(); t_producers_one_consumer(); t_pendbits();
    printf(g_fail ? "HV_EVQ FAIL (%d)\n" : "HV_EVQ OK\n", g_fail);
    return g_fail != 0;
}

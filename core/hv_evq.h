/* core/hv_evq.h - portable building blocks for moving device work out from under the machine-wide device lock (see docs/research/device-lock-narrowing-design.md, stage 1).
   Header-only, C11, no platform headers, not yet used by any device: it is the part of stage 1 that can be built and tested on any host.

   HvEvq: an ordered, bounded queue of owned command copies.
     - hv_evq_push() copies the words: the caller's buffer may be reused or freed at once (the library's command buffer does not outlive the callback).
     - FIFO per queue; any number of producers, ONE consumer (hv_evq_drain). The consumer calls the handler OUTSIDE the queue's mutex, so a handler may take other locks.
     - Never drops: when the queue is over its item or byte cap hv_evq_push() returns -1 and queues nothing. The caller then has to handle that command synchronously, and
       to keep the order it must first drain the queue itself (hv_evq_drain from the thread that is allowed to run handlers) and only then run the command. The count of such
       refusals is kept (hv_evq_refused) so a run can show whether the cap is ever reached.
   HvPendBits: a word of "this display cause bit was raised" flags. hv_pendbits_or() never loses a bit; hv_pendbits_take() returns and clears everything raised so far in one
     atomic step, so two takers never both see the same bit and a bit raised between two takes is seen by exactly one of them. */
#ifndef HV_EVQ_H
#define HV_EVQ_H
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct HvEvqNode { struct HvEvqNode *next; uint32_t n; uint32_t w[]; } HvEvqNode;
typedef struct {
    pthread_mutex_t mu;
    HvEvqNode *head, *tail;
    uint32_t items, max_items;
    uint64_t bytes, max_bytes;
    uint64_t pushed, popped, refused, high_items;
} HvEvq;

static inline void hv_evq_init(HvEvq *q, uint32_t max_items, uint64_t max_bytes) {
    memset(q, 0, sizeof *q);
    pthread_mutex_init(&q->mu, NULL);
    q->max_items = max_items; q->max_bytes = max_bytes;
}

/* 0 = queued (owned copy), -1 = refused (over a cap, or out of memory): nothing was queued and nothing was lost silently. */
static inline int hv_evq_push(HvEvq *q, const uint32_t *w, uint32_t n) {
    uint64_t sz = (uint64_t)n * 4u;
    HvEvqNode *nd = malloc(sizeof *nd + (size_t)sz);
    pthread_mutex_lock(&q->mu);
    if (!nd || q->items >= q->max_items || q->bytes + sz > q->max_bytes) {
        q->refused++;
        pthread_mutex_unlock(&q->mu);
        free(nd);
        return -1;
    }
    nd->next = NULL; nd->n = n;
    if (n) memcpy(nd->w, w, (size_t)sz);
    if (q->tail) q->tail->next = nd; else q->head = nd;
    q->tail = nd; q->items++; q->bytes += sz; q->pushed++;
    if (q->items > q->high_items) q->high_items = q->items;
    pthread_mutex_unlock(&q->mu);
    return 0;
}

/* Runs fn(ctx, words, n) for every queued command in push order, until the queue is empty (commands pushed meanwhile are included). Single consumer only.
   Returns how many were handled. fn runs without the queue mutex. */
static inline uint32_t hv_evq_drain(HvEvq *q, void (*fn)(void *ctx, const uint32_t *w, uint32_t n), void *ctx) {
    uint32_t done = 0;
    for (;;) {
        pthread_mutex_lock(&q->mu);
        HvEvqNode *nd = q->head;
        if (!nd) { pthread_mutex_unlock(&q->mu); return done; }
        q->head = nd->next; if (!q->head) q->tail = NULL;
        q->items--; q->bytes -= (uint64_t)nd->n * 4u; q->popped++;
        pthread_mutex_unlock(&q->mu);
        fn(ctx, nd->w, nd->n);
        free(nd);
        done++;
    }
}

static inline uint32_t hv_evq_size(HvEvq *q) { pthread_mutex_lock(&q->mu); uint32_t n = q->items; pthread_mutex_unlock(&q->mu); return n; }
static inline uint64_t hv_evq_refused(HvEvq *q) { pthread_mutex_lock(&q->mu); uint64_t n = q->refused; pthread_mutex_unlock(&q->mu); return n; }
/* Frees what is still queued without running it (teardown, after the producers have stopped). Returns how many were discarded. */
static inline uint32_t hv_evq_destroy(HvEvq *q) {
    uint32_t n = 0;
    for (HvEvqNode *nd = q->head; nd;) { HvEvqNode *x = nd->next; free(nd); nd = x; n++; }
    q->head = q->tail = NULL; q->items = 0; q->bytes = 0;
    pthread_mutex_destroy(&q->mu);
    return n;
}

typedef struct { _Atomic uint32_t bits; } HvPendBits;
static inline void hv_pendbits_or(HvPendBits *p, uint32_t b) { atomic_fetch_or_explicit(&p->bits, b, memory_order_release); }
static inline uint32_t hv_pendbits_take(HvPendBits *p) { return atomic_exchange_explicit(&p->bits, 0u, memory_order_acq_rel); }
#endif

/* Host test of hv_virtio_snd_poll with a backend whose poll() says "cannot play right now": the ring must drain by the wall clock for those ticks (the guest's
   audio clock keeps moving), restart its clock when the outage begins, and hand control back to the backend when poll() returns 0. virtio.h plumbing is stubbed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../devices/virtio_snd.c"

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL %s (line %d)\n", m, __LINE__); fails++; } else printf("PASS %s\n", m); } while (0)

void hv_machine_wake(HvMachine *m) { (void)m; }
int hv_pcie_attach(HvPcie *p, HvPciDev *d) { (void)p; (void)d; return 0; }
void hv_virtio_init(HvVirtio *v, HvMachine *m, int id, uint32_t cc, int nq, uint64_t f) { (void)v; (void)m; (void)id; (void)cc; (void)nq; (void)f; }
void hv_virtio_interrupt(HvVirtio *v) { (void)v; }
int hv_virtq_pop(HvVirtio *v, int q, HvVirtqElem *e) { (void)v; (void)q; (void)e; return 0; }
int hv_virtq_push(HvVirtio *v, int q, const HvVirtqElem *e, uint32_t n) { (void)v; (void)q; (void)e; (void)n; return 0; }
uint32_t hv_virtq_read(HvVirtio *v, const HvVirtqElem *e, uint32_t off, void *buf, uint32_t n) { (void)v; (void)e; (void)off; (void)buf; (void)n; return 0; }
uint32_t hv_virtq_write(HvVirtio *v, const HvVirtqElem *e, uint32_t off, const void *buf, uint32_t n) { (void)v; (void)e; (void)off; (void)buf; (void)n; return 0; }

static int down_flag, polls;
static int bpoll(void *o) { (void)o; polls++; return down_flag; }
static int bstart(void *o, unsigned c, unsigned f, unsigned r) { (void)o; (void)c; (void)f; (void)r; return 0; }
static void bstop(void *o) { (void)o; }
static void nap(long ms) { struct timespec t = {0, ms * 1000000L}; nanosleep(&t, NULL); }

int main(void) {
    HvVirtioSnd *d = calloc(1, sizeof *d);
    d->ring = calloc(1, HV_VSND_RING);
    d->frame_bytes = 4; d->rate_hz = 48000; d->running = 1;
    d->backend = (HvVirtioSndBackend){bstart, bstop, d, bpoll};
    atomic_store(&d->written, 100000);
    d->clock_start_ns = now_ns(); d->clock_start_consumed = 0;
    nap(30); hv_virtio_snd_poll(d);
    CHECK(polls == 1 && atomic_load(&d->consumed) == 0, "backend up: poll() called, the clock does not drain (the backend pulls)");
    down_flag = 1; nap(30); hv_virtio_snd_poll(d);
    uint64_t c1 = atomic_load(&d->consumed);
    CHECK(d->backend_down == 1 && c1 == 0, "outage begins: the clock restarts from the current position (no catch-up for the time before)");
    nap(50); hv_virtio_snd_poll(d);
    uint64_t c2 = atomic_load(&d->consumed);
    CHECK(c2 > 0 && c2 < 100000 && c2 % 4 == 0, "outage: the ring drains by the clock (about 50 ms of audio)");
    CHECK(c2 >= 4 * 48000 * 40 / 1000 && c2 <= 4 * 48000 * 200 / 1000, "outage: drained amount is in the 40..200 ms range");
    down_flag = 0; uint64_t before = atomic_load(&d->consumed); nap(30); hv_virtio_snd_poll(d);
    CHECK(d->backend_down == 0 && atomic_load(&d->consumed) == before, "backend back: the clock stops draining");
    d->running = 0; int p = polls; hv_virtio_snd_poll(d);
    CHECK(polls == p, "not running: poll() is not called");
    d->running = 1; d->backend.start = NULL; down_flag = 0; d->clock_start_ns = now_ns(); d->clock_start_consumed = atomic_load(&d->consumed);
    nap(30); hv_virtio_snd_poll(d);
    CHECK(atomic_load(&d->consumed) > before, "no backend at all: the clock drain is unchanged");
    d->backend.start = bstart; d->backend.poll = NULL;
    uint64_t k = atomic_load(&d->consumed); nap(30); hv_virtio_snd_poll(d);
    CHECK(atomic_load(&d->consumed) == k, "backend without poll(): behaves as before (no clock drain)");
    printf(fails ? "RESULT FAIL %d\n" : "RESULT pass\n", fails);
    free(d->ring); free(d);
    return fails != 0;
}

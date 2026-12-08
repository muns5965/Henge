/* Host test for the stamp completion path of devices/pvg_lite.c: hv_pvg_lite_complete() (called by pvg_metal.m from Metal completion handlers on arbitrary threads).
   HOST HARNESS: the REAL devices/pvg_lite.c driven through tests/test_pvg.c's flat-RAM machine (no Metal, no Apple code). Scope: x86/arm64 Linux host only.
   Not run on Apple hardware, not run on a device; pvg_metal.m is not compiled here, so "Metal calls it" is read from source (devices/pvg_metal.m: commit: completed handler, finishChannel).

   Rules the checks come from (repo docs, not guessed):
     - libapplegfx-vulkan/CLAUDE.md: "Stamps are monotonic. Never write 0 to a stamp cell. Predicate is >= target, not ==."
     - docs/arm64-litmus.md: stamp "wrap-aware >=, never 0, never backwards for an acquire reader".
     - tests/test_lock_narrow.c: "stamp never 0 / monotonic" on the doorbell path.
   The lagfx library (the Android path, same guest) keeps its cell at max(target, cur + 1): never below the target, never lower than before (src/protocol/stamp.c).
   Real-guest data (S26 run logs, 3 runs, 36,434 stamp-cell writes by the library): every completion advanced the cell by exactly 0x100; none was a duplicate, a decrease or a restart.

   Checks are explicit if / exit, not assert(). Exit 0 = all pass, 1 = a check failed, 2 = setup failure.
   Build + run: tools/stamp-complete-test.sh <build dir>      (or: cc -std=gnu11 -O1 -Icore -Ihost -Idevices tests/test_stamp_complete.c devices/pvg_lite.c -lpthread) */
#define PVG_TEST_NO_MAIN
#include "test_pvg.c"

#include <pthread.h>
#include <stdatomic.h>

static int g_fail, g_checks;
#define CHK(c, ...) do { g_checks++; if (!(c)) { g_fail++; printf("FAIL %s:%d: %s -- ", __FILE__, __LINE__, #c); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int wrap_lt(uint32_t a, uint32_t b) { return (int32_t)(a - b) < 0; }

/* ---- normal, duplicate ---- */
static void t_normal_duplicate(void) {
    dev_new(1); chan_setup(2, 1);
    int p0 = pends;
    for (uint32_t k = 1; k <= 6; k++) { hv_pvg_lite_complete(dev, 2, k * 256u); CHK(stamp_of(2) == k * 256u, "normal: stamp %u -> cell %x", k * 256u, stamp_of(2)); }
    CHK(pends == p0 + 6, "one interrupt per notice (%d)", pends - p0);
    CHK(Rg(0x1018) == 1u << 2 && Rg(0x1018) == 0, "status bit 2 set once, cleared by the read");
    hv_pvg_lite_complete(dev, 2, 1536u);   /* duplicate of the current stamp */
    CHK(stamp_of(2) == 1536u, "duplicate: the cell stays at the stamp (%x), it is not advanced past work that has not finished", stamp_of(2));
    CHK(Rg(0x1018) == 1u << 2, "duplicate: status bit and interrupt still raised (a waiter may be parked)");
}

/* ---- delayed / out of order: a late older notice must not lower the cell ---- */
static void t_out_of_order(void) {
    dev_new(1); chan_setup(2, 1); chan_setup(3, 1);
    hv_pvg_lite_complete(dev, 2, 30u);
    hv_pvg_lite_complete(dev, 2, 25u);
    CHK(stamp_of(2) == 30u, "RULE: late older stamp 25 after 30 must not lower the cell (cell=%u)", stamp_of(2));
    hv_pvg_lite_complete(dev, 2, 0u);
    CHK(stamp_of(2) == 30u, "RULE: stamp 0 is never stored over a non-zero stamp (cell=%u)", stamp_of(2));
    hv_pvg_lite_complete(dev, 2, 31u);
    CHK(stamp_of(2) == 31u, "a newer stamp after the late one is stored (cell=%u)", stamp_of(2));
    hv_pvg_lite_complete(dev, 3, 7u);
    CHK(stamp_of(3) == 7u && stamp_of(2) == 31u, "channels are independent");
    /* the status bit and interrupt are NOT suppressed for the late notice: the guest may be waiting for a stamp this notice stands for */
    (void)Rg(0x1018);
    int p0 = pends;
    hv_pvg_lite_complete(dev, 2, 10u);
    CHK(Rg(0x1018) == 1u << 2 && pends == p0 + 1, "late notice still sets status and interrupt (pends +%d)", pends - p0);
}

/* ---- wrap-aware ---- */
static void t_wrap(void) {
    dev_new(1); chan_setup(2, 1);
    *(uint32_t *)(pgp(fifo_pn) + 8) = 0xFFFFFF00u;                   /* the cell of channel 2 near the 32-bit wrap */
    hv_pvg_lite_complete(dev, 2, 0x00000100u);                         /* 0xFFFFFF00 + 0x200: newer across the wrap */
    CHK(stamp_of(2) == 0x00000100u, "wrap: a stamp just past the wrap is newer than 0xFFFFFF00 (cell=%08x)", stamp_of(2));
    *(uint32_t *)(pgp(fifo_pn) + 8) = 0xFFFFFF00u;
    hv_pvg_lite_complete(dev, 2, 0xFFFFFE00u);
    CHK(stamp_of(2) == 0xFFFFFF00u, "wrap: an older stamp below the cell is not stored (cell=%08x)", stamp_of(2));
    /* never 0: 0xFFFFFF00 -> 0 is a +0x100 signed step but the cell must not become 0 */
    *(uint32_t *)(pgp(fifo_pn) + 8) = 0xFFFFFF00u;
    hv_pvg_lite_complete(dev, 2, 0u);
    CHK(stamp_of(2) == 0xFFFFFF00u, "never 0: a zero stamp over 0xFFFFFF00 is not stored (cell=%08x)", stamp_of(2));
    *(uint32_t *)(pgp(fifo_pn) + 8) = 0xFFFFFFFFu;
    hv_pvg_lite_complete(dev, 2, 1u);
    CHK(stamp_of(2) == 1u, "wrap: 0xFFFFFFFF -> 1 is newer and stored (cell=%08x)", stamp_of(2));
    *(uint32_t *)(pgp(fifo_pn) + 8) = 0u;
    hv_pvg_lite_complete(dev, 2, 0x100u);
    CHK(stamp_of(2) == 0x100u, "first valid stamp over an empty cell is stored (cell=%08x)", stamp_of(2));
    *(uint32_t *)(pgp(fifo_pn) + 8) = 0u;
    hv_pvg_lite_complete(dev, 2, 0u);
    CHK(stamp_of(2) == 0u, "zero over an empty cell stays 0 (cell=%08x)", stamp_of(2));
    *(uint32_t *)(pgp(fifo_pn) + 8) = 0x10u;
    hv_pvg_lite_complete(dev, 2, 0x10u + 0x7FFFFFFFu);
    CHK(stamp_of(2) == 0x10u + 0x7FFFFFFFu, "2^31 boundary: a step of 2^31-1 is newer (cell=%08x)", stamp_of(2));
    *(uint32_t *)(pgp(fifo_pn) + 8) = 0x10u;
    hv_pvg_lite_complete(dev, 2, 0x10u + 0x80000000u);
    CHK(stamp_of(2) == 0x10u, "2^31 boundary: a step of exactly 2^31 is ambiguous and not stored (cell=%08x)", stamp_of(2));
}

/* ---- no stamp page / invalid channel (unchanged behaviour) ---- */
static void t_edges(void) {
    dev_new(1); W(0x1030, 0);
    hv_pvg_lite_complete(dev, 2, 5u);
    CHK(Rg(0x1018) == 1u << 2, "no stamp page: nothing stored, status and interrupt as before");
    uint32_t b0 = hv_pvg_lite_bad_complete_logged();
    dev_new(1); chan_setup(2, 1);
    hv_pvg_lite_complete(dev, 0, 5u); hv_pvg_lite_complete(dev, 99, 5u);
    CHK(Rg(0x1018) == 0 && stamp_of(0) == 0 && hv_pvg_lite_bad_complete_logged() >= b0, "invalid channels ignored");
}

/* ---- parallel: completion handlers on several threads (one Metal queue completes in order, but the handlers run on arbitrary threads) ---- */
#define PT 4
#define PN 20000
static atomic_int p_go, p_stop; static atomic_uint p_back;
static void *p_worker(void *u) {
    uint32_t t = (uint32_t)(uintptr_t)u;
    while (!atomic_load(&p_go)) {}
    for (uint32_t i = 1; i <= PN; i++) hv_pvg_lite_complete(dev, 2, (i * PT + (PT - 1 - t)) );   /* thread t carries stamps i*PT + (PT-1-t): the four threads deliver one global sequence in interleaved order */
    return NULL;
}
static void *p_monitor(void *u) {
    (void)u; uint32_t prev = 0;
    while (!atomic_load(&p_stop)) { uint32_t v = __atomic_load_n((uint32_t *)(pgp(fifo_pn) + 8), __ATOMIC_ACQUIRE); if (wrap_lt(v, prev)) atomic_fetch_add(&p_back, 1); else prev = v; }
    return NULL;
}
static void t_parallel(void) {
    dev_new(1); chan_setup(2, 1);
    atomic_store(&p_go, 0); atomic_store(&p_stop, 0); atomic_store(&p_back, 0);
    pthread_t w[PT], mon;
    pthread_create(&mon, NULL, p_monitor, NULL);
    for (uintptr_t t = 0; t < PT; t++) pthread_create(&w[t], NULL, p_worker, (void *)t);
    atomic_store(&p_go, 1);
    for (int t = 0; t < PT; t++) pthread_join(w[t], NULL);
    atomic_store(&p_stop, 1); pthread_join(mon, NULL);
    uint32_t maxs = PN * PT + (PT - 1);
    CHK(stamp_of(2) == maxs, "parallel: final cell == the largest stamp delivered (cell=%u want %u)", stamp_of(2), maxs);
    CHK(atomic_load(&p_back) == 0, "RULE parallel: an acquire reader never saw the cell go backward (%u backward steps)", atomic_load(&p_back));
}

int main(void) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    ram = aligned_alloc(0x4000, RSZ);
    if (!ram) return 2;
    alarm(120);
    t_normal_duplicate();
    t_out_of_order();
    t_wrap();
    t_edges();
    t_parallel();
    printf("test_stamp_complete: %d checks, %d failed (host harness; pvg_lite.c only, no Metal / Apple / device)\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}

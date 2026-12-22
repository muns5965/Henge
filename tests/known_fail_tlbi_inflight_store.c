/* KNOWN-FAIL (demonstrates a defect when it fails; keep OUT of default test lists until it passes).
   Question: can vCPU B store through a translation that vCPU A has already invalidated with TLBI + DSB and moved on from
   (the page being "freed and reused")? Guest rule: once TLBI ...IS; DSB ISH completes, no access of any CPU may use the old
   translation any more, and every access that did use it has been performed.
   Part 1 (deterministic): B is stopped between its TLB tag check and the store (what a host preemption of the vCPU thread does);
   A remaps, issues TLBI VAE1IS through the product code (hv_sysreg_sys -> hv_tlbi_drop_remote_va), the DSB equivalent, and
   writes a canary to the old page. If A's TLBI returned while B was still stopped, nobody waited for B's access; when B resumes its
   store lands in the old page.
   Part 2 (stress): same race without a pause, with spinner threads so the host preempts the vCPU threads (2 CPU cores).
   Two B modes: "plain" (one address space) and "stash" (B also switches to another address space and back through
   hv_tlb_switch_user, so the translation goes through the stash).
   Only the check-tag/load-addend/store sequence of the emitted code is re-implemented (tlbi_host_common.h fast_store); the
   TLBI, drop, stash, refill, sync are the product functions. x86-64 TSO is stronger than arm64: this host cannot show arm64
   reordering effects, only the missing wait.
   usage: tests/test_tlbi_host.sh known_fail_tlbi_inflight_store [seconds_per_mode=6] [spinners=2] */
#include "tlbi_host_common.h"

#define ASID_X 5
#define ASID_Y 6
static const uint64_t VA = 0x100000000ull, VAY = 0x100010000ull;
static uint64_t rootX, rootY;
static uint64_t *pteX, *pteY;

/* ---- part 1 ---- */
enum { S_IDLE, S_FILLED, S_PARKED, S_RESUMED, S_DONE };
static int b_state, b_go, b_cmd, b_timed_out, b_stop;
static void park_hook(void *arg) {
    (void)arg;
    __atomic_store_n(&b_state, S_PARKED, __ATOMIC_SEQ_CST);
    uint64_t t = now_ns();
    while (!__atomic_load_n(&b_go, __ATOMIC_SEQ_CST)) {
        if (now_ns() - t > 1500000000ull) { b_timed_out = 1; break; } /* A must be waiting for us: that is the correct protocol */
        __asm__ volatile("pause");
    }
    __atomic_store_n(&b_state, S_RESUMED, __ATOMIC_SEQ_CST);
}
static void *b_part1(void *arg) {
    HvCpu *B = (HvCpu *)arg;
    tc_set_live(B, 1);
    fast_store(B, VA, 0xB1, NULL, NULL, NULL); /* fills the TLB entry */
    __atomic_store_n(&b_state, S_FILLED, __ATOMIC_SEQ_CST);
    while (!__atomic_load_n(&b_stop, __ATOMIC_SEQ_CST) && __atomic_load_n(&b_state, __ATOMIC_SEQ_CST) != S_DONE) {
        if (__atomic_load_n(&b_cmd, __ATOMIC_SEQ_CST) == 2) break;
        hv_cpu_process_requests(B);
        if (__atomic_load_n(&b_state, __ATOMIC_SEQ_CST) == S_FILLED && __atomic_load_n(&b_cmd, __ATOMIC_SEQ_CST) == 1) {
            fast_store(B, VA + 0x123, 0xB2, park_hook, NULL, NULL); /* the in-flight store */
            hv_cpu_process_requests(B); /* block boundary: acknowledges what was posted */
            __atomic_store_n(&b_state, S_DONE, __ATOMIC_SEQ_CST);
        }
    }
    return NULL;
}
static int part1(void) {
    HvCpu *A = &vm.cpu[0], *B = &vm.cpu[1];
    int bad = 0;
    printf("part 1: deterministic in-flight store\n");
    *pteX = leaf(0);
    A->ttbr0_el1 = B->ttbr0_el1 = rootX | (uint64_t)ASID_X << 48;
    memset(data_host(0), 0xC5, PAGE16);
    memset(data_host(1), 0xC5, PAGE16);
    b_state = S_IDLE, b_go = 0, b_cmd = 0, b_timed_out = 0, b_stop = 0;
    tc_set_live(A, 1);
    pthread_t th;
    pthread_create(&th, NULL, b_part1, B);
    while (__atomic_load_n(&b_state, __ATOMIC_SEQ_CST) != S_FILLED) sched_yield();
    __atomic_store_n(&b_cmd, 1, __ATOMIC_SEQ_CST); /* B now performs a store and stops after its tag check */
    while (__atomic_load_n(&b_state, __ATOMIC_SEQ_CST) != S_PARKED) sched_yield();
    /* guest on A: page 0 is unmapped and reused (VA -> page 1), TLBI VAE1IS, DSB ISH, then the old page is written */
    __atomic_store_n(pteX, leaf(1), __ATOMIC_RELEASE);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    uint64_t t0 = now_ns();
    tlbi(A, T_VAE1IS, xt_va(VA, ASID_X));
    uint64_t dt = now_ns() - t0;
    int b_still_in_flight = __atomic_load_n(&b_state, __ATOMIC_SEQ_CST) == S_PARKED;
    memset(data_host(0), 0xC5, PAGE16); /* "reused": canary */
    __atomic_store_n(&b_go, 1, __ATOMIC_SEQ_CST);
    while (__atomic_load_n(&b_state, __ATOMIC_SEQ_CST) != S_DONE) sched_yield();
    __atomic_store_n(&b_cmd, 2, __ATOMIC_SEQ_CST);
    pthread_join(th, NULL);
    int dirty = data_host(0)[0x123] != 0xC5;
    printf("  A's TLBI+DSB returned after %.1f us; B was %s at that moment (B timed out waiting for A: %s)\n", dt / 1e3,
           b_still_in_flight ? "STILL BETWEEN TAG CHECK AND STORE" : "past its store", b_timed_out ? "yes (A waited for B)" : "no");
    printf("  old page, byte 0x123 after B resumed: 0x%02x (canary 0xc5)\n", data_host(0)[0x123]);
    if (b_still_in_flight) { bad++; printf("  VIOLATION: TLBI+DSB completed while a store using the old translation was still in flight\n"); }
    if (dirty) { bad++; printf("  VIOLATION: B's store landed in the old page AFTER the TLBI+DSB completed and the page was reused\n"); }
    if (!bad) printf("  ok: A waited for B's in-flight access (store performed before the TLBI completed)\n");
    return bad;
}

/* ---- part 2 ---- */
static int mode_stash;
/* A's progress: begin_seq = k just before it changes the PTE of its k-th remap, done_seq = k once TLBI + DSB of it returned.
   The k-th remap frees data page (k-1)%2. B classifies each of its stores:
   after_done: B read done_seq == k BEFORE it began the TLB check, and no later remap had begun when the store was done, yet the store
   went to the page freed by remap k = the TLB check itself used a translation that was invalidated before the check began. */
static uint64_t begin_seq, done_seq, b_stores, b_after_done;
static uint64_t canary_state; /* (k << 2 | page + 1) while remap k's freed page holds the canary; 0 otherwise */
static uint64_t b_in_canary, b_gap_n, b_gap_max, b_gap_sum;
static __thread uint64_t t_check;

static void stamp_hook(void *arg) { (void)arg; t_check = now_ns(); }
static pthread_barrier_t bar;
static void *spinner(void *arg) {
    volatile int *stop = arg;
    while (!*stop) __asm__ volatile("");
    return NULL;
}
static void *b_stress(void *arg) {
    HvCpu *B = (HvCpu *)arg;
    uint64_t ttX = rootX | (uint64_t)ASID_X << 48, ttY = rootY | (uint64_t)ASID_Y << 48;
    tc_set_live(B, 1);
    pthread_barrier_wait(&bar);
    uint64_t n = 0;
    while (!__atomic_load_n(&b_stop, __ATOMIC_RELAXED)) {
        hv_cpu_process_requests(B);
        uint64_t d0 = __atomic_load_n(&done_seq, __ATOMIC_SEQ_CST);
        tc_last_host = NULL;
        uint64_t cs0 = __atomic_load_n(&canary_state, __ATOMIC_SEQ_CST);
        t_check = 0;
        fast_store(B, VA + ((n * 64) & (PAGE16 - 1)), 0xB0, (n & 15) == 0 ? stamp_hook : NULL, NULL, NULL);
        if (t_check) {
            uint64_t g = now_ns() - t_check;
            b_gap_n++, b_gap_sum += g;
            if (g > b_gap_max) b_gap_max = g;
        }
        if (tc_last_host) {
            uint64_t cs1 = __atomic_load_n(&canary_state, __ATOMIC_SEQ_CST);
            if (cs0 && cs0 == cs1 && (int)((tc_last_host - data_host(0)) / (int64_t)PAGE16) == (int)(cs0 & 3) - 1) b_in_canary++;
            int pg = (int)((tc_last_host - data_host(0)) / (int64_t)PAGE16);
            uint64_t bg = __atomic_load_n(&begin_seq, __ATOMIC_SEQ_CST);
            b_stores++;
            if (d0 && bg == d0 && pg == (int)((d0 - 1) % 2)) b_after_done++;
        }
        n++;
        if (mode_stash) {
            hv_cpu_process_requests(B);
            uint64_t old = B->ttbr0_el1; /* process switch X -> Y -> X: X's user entries go to a stash and come back */
            B->ttbr0_el1 = ttY; hv_tlb_switch_user(B, old, ttY);
            hv_cpu_process_requests(B);
            fast_store(B, VAY + ((n * 64) & (PAGE16 - 1)), 0xB0, NULL, NULL, NULL);
            hv_cpu_process_requests(B);
            B->ttbr0_el1 = ttX; hv_tlb_switch_user(B, ttY, ttX);
        }
    }
    return NULL;
}
static int part2(int secs, int nspin, int stash) {
    HvCpu *A = &vm.cpu[0], *B = &vm.cpu[1];
    mode_stash = stash;
    printf("part 2 (%s): %d s, %d spinner threads\n", stash ? "stash: B switches address spaces" : "plain", secs, nspin);
    uint64_t ttX = rootX | (uint64_t)ASID_X << 48;
    A->ttbr0_el1 = B->ttbr0_el1 = ttX;
    hv_tlb_flush(B);
    *pteX = leaf(0);
    *pteY = leaf(20);
    memset(data_host(0), 0xC5, PAGE16);
    memset(data_host(1), 0xC5, PAGE16);
    b_stop = 0;
    begin_seq = done_seq = b_stores = b_after_done = canary_state = b_in_canary = b_gap_n = b_gap_max = b_gap_sum = 0;
    int stop_spin = 0;
    pthread_t tb, sp[8];
    pthread_barrier_init(&bar, NULL, 2);
    pthread_create(&tb, NULL, b_stress, B);
    for (int i = 0; i < nspin && i < 8; i++) pthread_create(&sp[i], NULL, spinner, &stop_spin);
    tc_set_live(A, 1);
    pthread_barrier_wait(&bar);
    uint64_t t_end = now_ns() + (uint64_t)secs * 1000000000ull, iters = 0, viol = 0, first_off = 0;
    int cur = 0;
    while (now_ns() < t_end) {
        int nw = 1 - cur;
        __atomic_store_n(&begin_seq, iters + 1, __ATOMIC_SEQ_CST);
        __atomic_store_n(pteX, leaf(nw), __ATOMIC_RELEASE); /* unmap old page, map the new one */
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        tlbi(A, T_VAE1IS, xt_va(VA, ASID_X));
        __atomic_store_n(&done_seq, iters + 1, __ATOMIC_SEQ_CST);
        memset(data_host(cur), 0xC5, PAGE16); /* the old page is freed and reused: canary */
        __atomic_store_n(&canary_state, (iters + 1) << 2 | (uint64_t)(cur + 1), __ATOMIC_SEQ_CST);
        for (int rep = 0; rep < 2; rep++) {
            spin_ns(rep ? 25000 : 2000);
            const uint8_t *p = data_host(cur);
            for (uint32_t o = 0; o < PAGE16; o += 8) {
                uint64_t w;
                memcpy(&w, p + o, 8);
                if (w != 0xC5C5C5C5C5C5C5C5ull) {
                    if (!viol) first_off = o;
                    viol++;
                    break;
                }
            }
        }
        __atomic_store_n(&canary_state, 0, __ATOMIC_SEQ_CST);
        cur = nw;
        iters++;
    }
    __atomic_store_n(&b_stop, 1, __ATOMIC_SEQ_CST);
    tc_set_live(A, 1);
    pthread_join(tb, NULL);
    stop_spin = 1;
    for (int i = 0; i < nspin && i < 8; i++) pthread_join(sp[i], NULL);
    pthread_barrier_destroy(&bar);
    printf("  %llu remaps+TLBI; stores that landed in a freed+reused page after TLBI+DSB: %llu (first at page offset 0x%llx)\n", (unsigned long long)iters,
           (unsigned long long)viol, (unsigned long long)first_off);
    printf("  B: %llu stores; %llu of them began their TLB check AFTER the TLBI+DSB of the remap that freed the page and still hit it (stale entry, not just in flight)\n",
           (unsigned long long)b_stores, (unsigned long long)b_after_done);
    printf("  B: %llu stores began and finished while the freed page held the canary; tag-check-to-store gap (sampled 1/16): avg %.0f ns, max %.1f us\n",
           (unsigned long long)b_in_canary, b_gap_n ? (double)b_gap_sum / (double)b_gap_n : 0.0, b_gap_max / 1e3);
    printf("  product counters: remote drop raced a walk/ijc fill (then posted + waited): race_kind %llu/%llu/%llu; posted_kind(why A had to wait for B) %llu/%llu/%llu/%llu\n",
           (unsigned long long)vm.m->stats.race_kind[0], (unsigned long long)vm.m->stats.race_kind[1], (unsigned long long)vm.m->stats.race_kind[2],
           (unsigned long long)vm.m->stats.posted_kind[0], (unsigned long long)vm.m->stats.posted_kind[1], (unsigned long long)vm.m->stats.posted_kind[2], (unsigned long long)vm.m->stats.posted_kind[3]);
    return viol != 0;
}

int main(int argc, char **argv) {
    int secs = argc > 1 ? atoi(argv[1]) : 6, nspin = argc > 2 ? atoi(argv[2]) : 2;
    if (tc_setup(2) != 0) return 2;
    vm.m->stats_interval = 1; /* only so that the race counters below count */
    rootX = alloc_table();
    rootY = alloc_table();
    pteX = map16(rootX, VA, leaf(0));
    pteY = map16(rootY, VAY, leaf(20));
    /* B uses VAY only in the Y address space; in X the VAY page is mapped too so the stash holds more than one entry */
    map16(rootX, VAY, leaf(21));
    int bad = 0;
    int b1 = part1();
    int b2 = part2(secs, nspin, 0);
    int b3 = part2(secs, nspin, 1);
    bad = b1 || b2 || b3;
    printf("%s (part1 %s, stress plain %s, stress stash %s)\n", bad ? "FAIL: defect demonstrated" : "PASS", b1 ? "FAIL" : "pass", b2 ? "FAIL" : "pass", b3 ? "FAIL" : "pass");
    return bad;
}

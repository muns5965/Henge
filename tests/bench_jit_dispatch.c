/* Host benchmark of the dispatcher's per-block cost, through the product run_loop (core/dispatch.c is #included, nothing copied):
   hv_fetch -> lookup (front cache / block hash) -> chaining and cache bookkeeping -> hv_enter. hv_enter is a stand-in (arm64 code
   cannot run here): it only picks the next guest PC from a fixed ring, so what is timed is exactly the dispatcher's C code and its
   shared-memory traffic between CPUs, NOT translated-code speed. Numbers are for THIS host (see the caveat printed) and say nothing
   about the phone: use them only to compare two builds of the same file on the same machine.
   usage: [BENCH_PIN=1] tests/test_jit_host.sh bench_jit_dispatch [ncpu=1] [nblocks=1024] [laps_millions=20] [reps=5] */
#include "../core/dispatch.c"
#include "test_jit_host.h"

#include <pthread.h>
#include <sched.h>

static TestVm vm;
#define M (vm.m)
#define STOP_PC 0x7ff00000ull

typedef struct {
    uint64_t *ring;      /* guest PCs, visited in order */
    uint32_t n, i;
    uint64_t left;       /* blocks still to run in this pass */
    char pad[64];
} Ring;
static Ring ring[HV_MAX_CPUS];
static uint32_t nblocks_g;

static void enter_hook(HvCpu *cpu, void *block) {
    (void)block;
    Ring *r = &ring[cpu->index];
    if (r->left == 0) {
        cpu->pc = STOP_PC;
        return;
    }
    r->left--;
    cpu->pc = r->ring[r->i];
    if (++r->i == r->n) r->i = 0;
}

typedef struct { HvCpu *cpu; uint64_t blocks; double ns; } Job;
static void *run_thread(void *arg) {
    Job *j = (Job *)arg;
    Ring *r = &ring[j->cpu->index];
    if (getenv("BENCH_PIN")) { /* one host cpu per vCPU thread (cpu index modulo the host's cpus): contention is then real traffic between cores, not time slicing */
        cpu_set_t cs;
        CPU_ZERO(&cs);
        CPU_SET((int)j->cpu->index % (int)sysconf(_SC_NPROCESSORS_ONLN), &cs);
        sched_setaffinity(0, sizeof cs, &cs);
    }
    r->left = j->blocks;
    j->cpu->pc = r->ring[r->i];
    /* thread CPU time, not wall time: other processes on a shared host preempt these threads (a descheduled thread is not slower code) */
    struct timespec c0, c1;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &c0);
    int rc = hv_run(j->cpu);
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &c1);
    j->ns = (double)(c1.tv_sec - c0.tv_sec) * 1e9 + (double)(c1.tv_nsec - c0.tv_nsec);
    if (rc != HV_EXIT_HALT) fprintf(stderr, "run rc %d\n", rc);
    return NULL;
}

int main(int argc, char **argv) {
    int ncpu = argc > 1 ? atoi(argv[1]) : 1;
    uint32_t n = argc > 2 ? (uint32_t)atoi(argv[2]) : 1024;
    double laps = argc > 3 ? atof(argv[3]) : 20.0;
    int reps = argc > 4 ? atoi(argv[4]) : 5;
    if (ncpu < 1 || ncpu > HV_MAX_CPUS) return 2;
    uint64_t pa = 0x80000000ull, size = 512ull << 20;
    if (test_vm_init(&vm, pa, size, 256, ncpu) != 0) { printf("init failed\n"); return 1; }
    M->stop_pc = STOP_PC;
    test_enter_hook = enter_hook;
    nblocks_g = n;
    /* n blocks of  nop; nop; b +8 ... spread 4 words apart across pages (every block its own start) */
    uint64_t span = 64; /* bytes between block starts: 16 per 1 KB, so n blocks cover n*64 bytes */
    if ((uint64_t)n * span > size) { printf("too many blocks\n"); return 2; }
    for (uint32_t k = 0; k < n; k++) {
        uint32_t *w = vm_word(&vm, pa + (uint64_t)k * span);
        w[0] = A_NOP, w[1] = A_NOP, w[2] = A_RET, w[3] = A_NOP;
    }
    uint64_t rng = 88172645463325252ull;
    for (int c = 0; c < ncpu; c++) {
        ring[c].ring = (uint64_t *)malloc(sizeof(uint64_t) * n);
        ring[c].n = n;
        for (uint32_t k = 0; k < n; k++) ring[c].ring[k] = pa + (uint64_t)k * span;
        /* a different random order per CPU: lookups do not line up between CPUs, and hash/jc accesses are not sequential */
        for (uint32_t k = n - 1; k > 0; k--) {
            rng ^= rng << 13, rng ^= rng >> 7, rng ^= rng << 17;
            uint32_t j = (uint32_t)(rng % (k + 1));
            uint64_t t = ring[c].ring[k];
            ring[c].ring[k] = ring[c].ring[j], ring[c].ring[j] = t;
        }
    }
    /* warm-up on CPU 0: translate every block once (this is translation, not what is measured) */
    Job w = {&vm.cpu[0], n, 0};
    run_thread(&w);
    if (getenv("BENCH_REVISIT")) { /* the first lap after translation: one timed pass over blocks the warm-up pass just made (what a revisit of fresh code costs: jc filled by the translation or not) */
        Job r1 = {&vm.cpu[0], n, 0};
        run_thread(&r1);
        printf("first revisit lap: %u blocks, %.1f ns/block (thread CPU time)\n", n, r1.ns / n);
        return 0;
    }
    uint64_t per = (uint64_t)(laps * 1e6);
    double best = 1e30, sum = 0;
    for (int rep = 0; rep < reps; rep++) {
        pthread_t th[HV_MAX_CPUS];
        Job jobs[HV_MAX_CPUS];
        for (int c = 0; c < ncpu; c++) jobs[c] = (Job){&vm.cpu[c], per, 0};
        for (int c = 1; c < ncpu; c++) pthread_create(&th[c], NULL, run_thread, &jobs[c]);
        run_thread(&jobs[0]);
        for (int c = 1; c < ncpu; c++) pthread_join(th[c], NULL);
        double worst = 0;
        for (int c = 0; c < ncpu; c++) if (jobs[c].ns > worst) worst = jobs[c].ns;
        double nsb = worst / (double)per;
        sum += nsb;
        if (nsb < best) best = nsb;
    }
    printf("dispatcher: %d cpu(s), %u distinct blocks, %.0fM blocks per cpu x %d: best %.1f ns/block, mean %.1f ns/block (thread CPU time, slowest cpu; %s, %d host cpus; host only)\n", ncpu, n, laps, reps,
           best, sum / reps, "x86-64 or arm64 host", (int)sysconf(_SC_NPROCESSORS_ONLN));
    return 0;
}

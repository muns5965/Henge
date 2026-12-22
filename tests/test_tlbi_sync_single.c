/* HV_TLBI_SYNC_SINGLE=1 (default OFF): the single-VA / small-range inner-shareable TLBI must not complete before the other vCPUs have left
   the accesses that began before it. This runs the harness of tests/known_fail_tlbi_inflight_store.c (part 1 deterministic, stress plain,
   stress with stash) with the switch forced ON and requires 0 stores in the freed+reused page. With the switch OFF the same harness still
   demonstrates the defect and stays in known_fail_tlbi_inflight_store.c.
   Model covered: B stopped between its tag check and its store (inside one translated block / one emitted sequence). It passes because B
   cannot acknowledge the posted TLBI (hv_cpu_process_requests) before that block has run to its exit, and A waits for the acknowledgement.
   Not covered (cannot be by a host test): arm64 memory ordering, the real emitted code, exit_req checks in JIT code.
   usage: tests/test_tlbi_host.sh test_tlbi_sync_single [seconds_per_mode=6] [spinners=2] */
#define main kf_main
#include "known_fail_tlbi_inflight_store.c"
#undef main

int main(int argc, char **argv) {
    hv_knob[HV_K_TLBISYNC] = 1;
    int rc = kf_main(argc, argv);
    uint64_t n = vm.m->stats.tlbi_sync_single;
    printf("HV_TLBI_SYNC_SINGLE=1: %llu single-page TLBIs were posted+waited (stats.tlbi_sync_single); vCPU0 sync waits %llu\n", (unsigned long long)n,
           (unsigned long long)vm.cpu[0].pc_state->perf.sync_n);
    CHECK(n > 0, "the switch had no effect (no TLBI went the posted path)");
    if (tc_fail) { printf("FAIL: %d of %d checks\n", tc_fail, tc_checks); return 1; }
    return rc;
}

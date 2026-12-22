/* KNOWN-FAIL (demonstrates a divergence from the architecture when it fails; keep OUT of default test lists until it passes).
   LDXR/STXR in core/memop.c (do_exclusive) remember the loaded VALUE (cpu->excl_val) and STXR succeeds when a host compare-and-swap
   from that value works. On hardware any store by another observer to the monitored location clears the global monitor, so
   STXR must FAIL after another CPU wrote the location, even if it wrote the same value back (A-B-A). Single-threaded and
   deterministic: the "other CPU" is a plain store between the guest's LDXR and STXR, driven through the product helper hv_mem_emulate.
   usage: tests/test_tlbi_host.sh known_fail_excl_aba */
#include "tlbi_host_common.h"
#include "memop.h"

#define LDXR_X1_X0 0xc85f7c01u /* ldxr x1, [x0]    */
#define STXR_W2_X3_X0 0xc8027c03u /* stxr w2, x3, [x0] */

static uint64_t run(const char *name, const uint64_t *interleaved, int n, int expect_fail) {
    HvCpu *c = &vm.cpu[0];
    volatile uint64_t *cell = (volatile uint64_t *)(vm.ram + 0x1000);
    *cell = 0x1111;
    c->x[0] = RAM_PA + 0x1000;
    c->excl_addr = ~0ull;
    int rc = hv_mem_emulate(c, LDXR_X1_X0, 0);
    CHECK(rc == 0 && c->x[1] == 0x1111, "%s: ldxr", name);
    for (int i = 0; i < n; i++) __atomic_store_n(cell, interleaved[i], __ATOMIC_SEQ_CST); /* another CPU's stores */
    c->x[3] = 0x2222;
    rc = hv_mem_emulate(c, STXR_W2_X3_X0, 0);
    uint64_t status = c->x[2];
    printf("  %-44s STXR status %llu (architecture: %s)  cell=%#llx\n", name, (unsigned long long)status, expect_fail ? "1 = fail" : "0 = success", (unsigned long long)*cell);
    CHECK(rc == 0, "%s: stxr", name);
    CHECK(status == (expect_fail ? 1u : 0u), "%s: STXR %s but another CPU had %s the location since the LDXR", name, status ? "failed" : "SUCCEEDED",
          n ? "written" : "not touched");
    return status;
}

int main(void) {
    if (test_vm_init(&vm, RAM_PA, RAM_SZ, 1, 1) != 0) return 2;
    printf("LDXR/STXR monitor semantics through hv_mem_emulate (MMU off)\n");
    run("control: nothing written in between", NULL, 0, 0);
    uint64_t other[] = {0x3333};
    run("control: other CPU wrote a different value", other, 1, 1);
    uint64_t same[] = {0x1111};
    run("ABA-0: other CPU stored the SAME value", same, 1, 1);
    uint64_t aba[] = {0x3333, 0x1111};
    run("ABA: other CPU stored 0x3333 then 0x1111", aba, 2, 1);
    printf("%s: %d checks, %d failures\n", tc_fail ? "FAIL: divergence demonstrated" : "PASS", tc_checks, tc_fail);
    return tc_fail != 0;
}

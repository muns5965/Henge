/* The guest-panic latch and the run outcome, as small pure functions so tests/test_panic_latch.c can replay the S26 sequence of 2026-12-01 (pvpanic event 2, then PSCI SYSTEM_RESET).
   The latch is independent of how the CPUs stopped: any pvpanic event the guest ever writes stays set until the process ends. */
#ifndef HV_PANIC_LATCH_H
#define HV_PANIC_LATCH_H
#include <stdint.h>
#define HV_PSCI_SYSTEM_OFF 0x84000008u
static inline void hv_panic_latch_note(volatile uint64_t *events, uint64_t v) { __atomic_fetch_or(events, v, __ATOMIC_RELEASE); }
static inline int hv_panic_latch_set(const volatile uint64_t *events) { return __atomic_load_n(events, __ATOMIC_ACQUIRE) != 0; }
/* The VERDICT outcome word. guest_panic wins over everything the host did not cause, and in particular over the SYSTEM_RESET a panicking kernel ends with. */
static inline const char *hv_run_outcome(int confirmed, int engine_fatal, int guest_panic, int guest_end, int have_psci, uint32_t psci_fn) {
    return !confirmed ? "not-confirmed" : engine_fatal ? "engine-fatal" : guest_panic ? "guest-panic" : !guest_end ? "host-stop" : !have_psci ? "halt-other" : psci_fn == HV_PSCI_SYSTEM_OFF ? "shutdown" : "restart";
}
#endif

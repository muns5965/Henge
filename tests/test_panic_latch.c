/* devices/panic_latch.h: the sequence of the S26 log 2026-12-01 (run 20261201-133643-515): pvpanic event 2 ("crash loaded", which does not halt the machine), the root-volume panic, then PSCI SYSTEM_RESET.
   Before the latch the VERDICT said outcome=restart guest_panic=0; it must say guest-panic, and no restart must be derived from it. */
#include "panic_latch.h"
#include <stdio.h>
#include <string.h>
static int bad;
#define EXPECT(c, ...) do { if (!(c)) { bad++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)
int main(void) {
    volatile uint64_t ev = 0;
    EXPECT(!hv_panic_latch_set(&ev), "nothing reported: not set");
    EXPECT(!strcmp(hv_run_outcome(1, 0, hv_panic_latch_set(&ev), 1, 1, 0x84000009u), "restart"), "no panic: a confirmed guest SYSTEM_RESET is a restart");
    hv_panic_latch_note(&ev, 2);   /* the S26 log: "guest reported a panic (pvpanic event 2)" */
    EXPECT(hv_panic_latch_set(&ev) && ev == 2, "event 2 sets the latch (it is not a halting event, but it is a panic)");
    EXPECT(!strcmp(hv_run_outcome(1, 0, hv_panic_latch_set(&ev), 1, 1, 0x84000009u), "guest-panic"), "event 2 then SYSTEM_RESET (fn 0x84000009): guest-panic, NOT restart");
    EXPECT(!strcmp(hv_run_outcome(1, 0, hv_panic_latch_set(&ev), 1, 1, 0x84000008u), "guest-panic"), "...and not shutdown either");
    EXPECT(!strcmp(hv_run_outcome(1, 0, hv_panic_latch_set(&ev), 0, 0, 0), "guest-panic"), "...and not host-stop when the app stopped the machine after the panic");
    hv_panic_latch_note(&ev, 1); hv_panic_latch_note(&ev, 0);
    EXPECT(ev == 3 && hv_panic_latch_set(&ev), "later events accumulate; a zero write clears nothing");
    EXPECT(!strcmp(hv_run_outcome(1, 1, 1, 1, 1, 0x84000009u), "engine-fatal"), "an engine fatal (the host's own failure) still comes first");
    EXPECT(!strcmp(hv_run_outcome(0, 0, 1, 1, 1, 0x84000009u), "not-confirmed"), "an unconfirmed stop is not-confirmed");
    EXPECT(!strcmp(hv_run_outcome(1, 0, 0, 1, 1, 0x84000008u), "shutdown") && !strcmp(hv_run_outcome(1, 0, 0, 0, 0, 0), "host-stop") && !strcmp(hv_run_outcome(1, 0, 0, 1, 0, 0), "halt-other"), "the other outcomes are unchanged");
    printf("%s test_panic_latch\n", bad ? "FAIL" : "PASS");
    return bad ? 1 : 0;
}

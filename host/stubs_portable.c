/* Host services the virtual Mac can run without, for hosts that do not have them yet (Linux, Android):
   the user-mode network (libslirp), audio, and the share socket. Each does nothing and says so, which the
   machine's setup already copes with (hv_net_attach failing leaves the guest without a network; the callers
   check). Replace a stub with the real thing when it exists. Apple builds do not compile this file. */
#include <stdint.h>
#include <stdio.h>

#include "audio_mac.h"
#include "net_slirp.h"

#ifndef HV_STUBS_REAL_NET   /* the guest-network build links host/net_slirp.c instead of these */
uint64_t hv_net_tx_frames, hv_net_rx_frames;
uint64_t hv_net_tx_bytes, hv_net_rx_bytes;   /* stay 0: no network here */
int hv_net_counters_live(void) { return 0; }   /* no guest network in this build: the perf byte/frame fields are null */

void hv_net_set_share_socket(const char *path) { (void)path; }
/* Honest status (host/net_status.h) in a build without the network: asking for it is reported as ATTACH_FAILED with the reason, never as success. */
static HvNetStatus g_status = {.share_route = -1};
void hv_net_status_set(int state, const char *reason) { hv_net_status_store(&g_status, state, reason); }
int hv_net_state(void) { return __atomic_load_n(&g_status.state, __ATOMIC_ACQUIRE); }
int hv_net_status_line_get(char *buf, size_t cap) { return hv_net_status_line(&g_status, buf, cap); }
int hv_net_attach(HvMachine *m, HvVirtioNet *n) {
    (void)m;
    (void)n;
    hv_net_status_set(HV_NET_ATTACH_FAILED, "no_user_mode_network_in_this_build");
    return -1; /* no user-mode network here */
}
void hv_net_poll(void) {}
#endif
#ifdef __ANDROID__
#include <stdlib.h>
#include "audio_android.c"   /* AAudio backend, a separate file; used only when HV_AAUDIO=1 */
void hv_audio_attach(HvVirtioSnd *d) { if (getenv("HV_AAUDIO") && !strcmp(getenv("HV_AAUDIO"), "1")) hv_audio_attach_android(d); }
#else
void hv_audio_attach(HvVirtioSnd *d) { (void)d; }
#endif

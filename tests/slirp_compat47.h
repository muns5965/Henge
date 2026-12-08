/* Build shim for tests/test_slirp_attach.c ONLY, used when the available libslirp headers are older than 4.9 (this Linux box has 4.7.0; the real
   runtime needs >= 4.9 because host/net_slirp.c uses slirp_os_socket / slirp_pollfds_fill_socket / register_poll_socket and asks for config version 6).
   It lets host/net_slirp.c compile UNCHANGED against 4.7 by mapping the 4.9 names to their 4.7 spellings and clamping cfg.version to what 4.7 accepts (4).
   With 4.9+ headers this header is a no-op, so the same test then runs the real version-6 path. It never ships and is not used by any product build.
   Scope: what a run through this shim proves is net_slirp.c's own logic (queues, threads, DNS hook, share route, lease/NAT behaviour of the library) on
   libslirp 4.7; it does NOT prove the 4.9 callback registration (register_poll_socket) works. */
#ifndef HENGE_SLIRP_COMPAT47_H
#define HENGE_SLIRP_COMPAT47_H
#include <libslirp.h>
#include <sys/types.h>
#if !SLIRP_CHECK_VERSION(4, 9, 0)
typedef ssize_t slirp_ssize_t;
typedef int slirp_os_socket;
#define register_poll_socket register_poll_fd
#define unregister_poll_socket unregister_poll_fd
#define slirp_pollfds_fill_socket slirp_pollfds_fill
static inline Slirp *henge_compat_slirp_new(const SlirpConfig *c, const SlirpCb *cb, void *o) {
    SlirpConfig k = *c;
    if (k.version > SLIRP_CONFIG_VERSION_MAX) k.version = SLIRP_CONFIG_VERSION_MAX;
    return slirp_new(&k, cb, o);
}
#define slirp_new henge_compat_slirp_new
#endif
#endif

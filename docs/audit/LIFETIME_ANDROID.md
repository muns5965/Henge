# Engine lifetime functions vs. the Android runner path (2026-12-10)

Scope: the original Henge lifetime family (hv_vm_destroy, hv_vm_pause/continue, hv_pvg_lite_destroy/state/quiesce, hv_vmapple_destroy, hv_net_detach, hv_dns_proxy_start/stop) against this fork.
Method: grep of the fork (host/, devices/, core/) and reading of the runner stop path (ui_runner_vm_clone.c main loop end, vm.c hv_vm_stop / hv_vm_quiesce / cpu0_thread). Android starts one runner process per VM; the process ends after the RESULT line.
Not device-verified: everything below is source reading plus host tests.

| Function | In this fork | Reached on the Android runner path | Class | Decision |
|---|---|---|---|---|
| hv_vm_destroy | no (no whole-VM teardown; state is static in vm.c) | no, the process ends instead | same-process VM re-create | not ported |
| hv_vm_pause / continue | no | no caller | app background / pause | not ported; decision belongs to an Android service-lifecycle task |
| hv_pvg_lite_destroy / state | no under those names; `hv_pvg_lite_stop` exists | stop: yes, from hv_vm_quiesce (after CPU threads are joined; skipped if a thread was not joined) | clean shutdown (already there) | nothing to add |
| hv_pvg_lite_quiesce | covered by hv_vm_quiesce + hv_pvg_lite_stop | yes | clean shutdown (already there) | nothing to add |
| Vulkan device only re-create | no | no | Vulkan-device-only re-create | separate GPU task |
| hv_vmapple_destroy | no | no | same-process re-create | not ported (devices are static; process exit frees them) |
| hv_net_detach | NO before this change | the network thread kept polling and servicing host sockets until process exit | clean shutdown | **implemented** (host/net_slirp.c, called from hv_vm_quiesce) |
| hv_dns_proxy_start/stop | no: dns_proxy.c has no long-lived thread; each query uses a short detached lookup thread bounded by its own timeout | lookups may end after the stop | clean shutdown (only the late callback) | no stop function; late `dns_send` is gated by the detach flag |
| block flush / blk worker stop | yes (hv_virtio_blk_stop, hv_vm_flush_disks_checked) | yes | clean shutdown (already there) | nothing to add |

## What changed
`hv_net_detach()` (host/net_slirp.c): sets a detached flag, asks the net thread to end and joins it (bound 5 s; if it does not end, libslirp is not freed under it and -1 is returned), then `slirp_cleanup`, drops queued frames, clears the device's transmit hook. The thread is now joinable (was detached). The wake pipe is kept open on purpose, because a late DNS lookup thread must never write to a reused fd; `dns_send`, `transmit` and `hv_net_poll` return early once detached. `hv_vm_quiesce` calls it after the CPU threads and disk workers are stopped; a failure there is only logged and does not block the disk flush. The non-network build has a stub.

## Not done / open
- Whether the Android app ends the runner with SIGTERM (handled: the runner's own loop stops the VM and runs this path) or SIGKILL (nothing runs): not verified; SIGKILL cannot be helped by any of this.
- Same-process VM re-create, pause/continue and Vulkan-device-only re-create are not needed by the current process-per-VM structure and are left to their own tasks.
- No DNS-lookup thread cancellation: a lookup can outlive the stop by up to its timeout; harmless after the detach flag.

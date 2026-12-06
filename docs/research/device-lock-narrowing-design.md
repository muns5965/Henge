# Device lock (dev_mu) narrowing: source audit and staged design

Status: DESIGN ONLY. No lock code was changed. Legend: [V] read in source, [L] from the Y700 22:32 log (Adreno 730, immediate write-back run), [I] inferred.

## 1. Who holds what

- [V] core/machine.c hv_phys_read / hv_phys_write: every MMIO access to a device whose `self_locked` is 0 runs inside `hv_dev_lock(m)` (one machine-wide `dev_mu`, non-recursive). Only the GIC is self_locked.
- [V] devices/pvg_lite.c registers the lagfx-backed gfx window with `hv_machine_add_mmio(... gfx_read_lagfx, gfx_write_lagfx ...)` (not self_locked). So a doorbell write by any vCPU calls `hv_pvg_lagfx_write` -> `lagfx_mmio_write` -> ring drain -> exec / pipeline build / write-back, ALL inside dev_mu. During that time every other vCPU's MMIO to xHCI, virtio (keyboard, mouse, blk), RTC etc. waits.
- [V] devices/vmapple.c `tick_locked` (CPU 0 tick) takes dev_mu and calls hv_pvg_lite_poll -> hv_pvg_lagfx_poll (-> lagfx_device_poll_completions) inside it. The tick and the doorbell therefore also exclude each other.
- [V] devices/pvg_lite.c: the display state (swaps, last_mapping, page tables, display_epoch, ...) is also guarded by dev_mu (live_surface_in_lock, hv_pvg_lite_display_epoch/swaps take `hv_dev_lock`). The library calls back into it during a drain: `lagfx_display_hook -> hv_pvg_lite_command`, `lagfx_surface_hook -> hv_pvg_lite_surface`, `display_cause -> hv_pvg_lagfx_signal_display`.
- [V] The library itself has its own teardown guard (`g_enter`/`inflight` in devices/pvg_lagfx.c), no mutex that serialises library entry: serialisation of drain vs poll vs signal is today provided ONLY by dev_mu.

## 2. What the library does under that lock (lagfx hold ledger, libapplegfx-vulkan arm64_hold.c)

- [V] res_end: submit (x_submit) -> bounded fence wait (x_wait, LAGFX_GPU_WAIT_MS default 2000 ms; a timeout returns PENDING and keeps the exec alive, polled later) -> exec_finish (f_wb write-back, f_hook capture, f_free).
- [V] A new exec while one is pending is skipped (`busy_skipped`, arm64_resources.c ~1343), so shortening the wait is NOT a free way to release the lock: it converts lock time into dropped draws.
- [L] Longest holds in the 22:32 run: exec_end 7,659 ms (mb=15.8: one 1920x1080 RGBA16F immediate write-back), pipe_fail 435 ms (once: failing 300 KB uber FS build + fallback + bundle write), pipe_build 39 ms. With write-back OFF (default) the 15.8 MB write-backs do not happen; that run is not representative of the default.
- [V] ms_pull_541 (opt-in 422f conversion): full re-read of both planes + CPU convert, only for surfaces the guest marked changed; host cost 15 ms per 4K surface; Android cost unmeasured (convert_ms_max counter added in lagfx 0a810c5).

## 3. Why a "just drop dev_mu around the doorbell" change is not safe yet

1. Lock inversion: if the gfx window becomes self_locked with a new `lagfx_mu`, a drain holds lagfx_mu and its display/surface callbacks need dev_mu (pvg_lite state), while `tick_locked` holds dev_mu and calls into the library (needs lagfx_mu): lagfx_mu -> dev_mu on one path, dev_mu -> lagfx_mu on the other = deadlock.
2. `display_cause -> hv_pvg_lagfx_signal_display` is also called with dev_mu held (display_events_tick), same inversion.
3. dev_mu is non-recursive: a callback that takes dev_mu when its caller (the tick) already holds it self-deadlocks.
4. devices/pvg_lite.c does not build on the Linux host (Apple headers), so the lock change cannot be exercised here; only a device run can show a deadlock.

## 4. Staged plan (each stage independently shippable, default OFF until a device run)

- Stage 0 (done): attribution (g7-gpu-hold phases incl. x_submit/x_wait/x_finish/f_wb/f_hook/f_free; p541 convert_ms_max). 
- Stage 1: remove the inversion first. Display callbacks from the library stop touching pvg_lite state directly: they append to a small mutex-protected queue (own lock, never held while taking another lock) and the tick (already under dev_mu) drains it. `display_cause` from the tick path becomes an atomic pending-bits word that the next library entry applies. Host-testable part: the queue/atomic-bits unit (portable C), the rest device-verified.
- Stage 2: give the library entry its own `lagfx_mu`; `tick_locked` uses `trylock` (skips a tick when busy: poll is already rate-limited and fail-open); gfx window becomes self_locked behind env HV_PVG_LAGFX_OWNLOCK=1 (default 0).
- Stage 3: device comparison with the existing HV_WD_DEVLOCK / dev_waits counters on and off (xHCI and input latency during a drain are the user-visible metric; INPUT-POS lines exist).
- Not planned: shortening LAGFX_GPU_WAIT_MS (drops draws), removing write-back from exec_end (guest visibility contract: write-back modes OFF/immediate/swap already exist and are the lever).

## 5. Expected effect (honest)

With write-back OFF the measured per-call holds are small (pipe_build 39 ms, one pipe_fail 435 ms); the 5.6 s / 7.9 s exec_end calls reported on S23/Y700 are from runs with immediate write-back or are 0-byte calls whose phase split (x_submit / x_wait / x_finish) has not been seen yet. Stage 2 helps input responsiveness during those calls but does not make them shorter. The write-back mode choice and the 0-byte long call attribution are therefore the first-order items; lock narrowing is second-order until the new log shows which phase the 0-byte calls spend time in.

## 6. Addendum (review of b645d4e; sources re-read)

- Surface hook is NOT queueable: `lagfx_surface_hook -> hv_pvg_lite_surface(p, mapping)` returns a `const uint8_t *` the library uses at once, so it needs a synchronous answer. Plan: it keeps taking dev_mu itself (lock order lagfx_mu -> dev_mu, the same order as the display hook's synchronous fallback), and the TICK is the only path that goes the other way (dev_mu -> lagfx_mu) and it uses trylock, so no cycle exists. Pointer lifetime (the mapping can be unmapped by the guest after the call returns) is an open item that must be settled by reading hv_pvg_lite_surface before stage 2: either the library finishes with the pointer inside the callback's dev_mu section, or a snapshot is returned.
- Display opcodes 1 (page set), 2 (ACK), 8 (swap) must keep their guest-visible order relative to each other and to the cause bits / IRQ. The queue in core/hv_evq.h is FIFO and refuses (never drops) at its cap; the caller's policy on refusal is "drain first, then run this command inline", which keeps the order. Cause bits go through HvPendBits (atomic OR / take), and the IRQ is raised by whoever takes a non-zero value, after the bits are written to the guest-visible word.
- trylock in tick: a skipped poll delays completion delivery. Needed before enabling: counters for consecutive skips and the longest gap; the tick runs at most 10 ms apart, and a fence signalled while a drain runs is noticed by the drain itself (res_end polls its own fence), so starvation needs a drain that never ends.
- Numbers: the 39 ms (pipe_build) and 435 ms (pipe_fail) figures are from the Y700 22:32 run, which had immediate write-back ON. They are per-call values of those phases, not a measurement of the lock share with write-back OFF; no OFF-mode run with the hold ledger exists yet.
- Implemented (host-testable part of stage 1): core/hv_evq.h (HvEvq, HvPendBits) + tests/test_hv_evq.c + tools/evq-test.sh (plain, ASan+UBSan, TSan: order, copy ownership, cap refusal without loss, 4 producers x 20,000 vs one consumer, bits never lost). Not used by any device yet; HV_PVG_LAGFX_OWNLOCK stays unimplemented/OFF.

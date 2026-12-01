# Platform compatibility audit (Android work vs. macOS / iOS / iPadOS / Linux)

Agent R, branch `wt7-R-henge-b`. Question from review: the Android work changes shared engine sources; can it regress the existing Apple and Linux paths?

## 1. What was compared (base choice)

* Both clones are **shallow** and `origin/main` is a single grafted commit (Henge `17e9ed9`, lagfx `ffea36d`) that is **not** an ancestor of `HEAD`, so `git merge-base` returns nothing.
* Chosen base: the **tree** of `origin/main` (`git diff origin/main HEAD`, numbers from `--numstat` / `--name-status`). It is the last upstream state the Apple builds were built from.
  Henge: 784 files changed, +92,997 / -695. lagfx: 780 files changed, +96,940 / -1,465.
* Every changed file is listed with its class in `docs/research/platform-compat-audit-files.tsv` (generated; columns: path, status, added, deleted, class, compiled_by).
* "Compiled by" was derived, not guessed: Apple build lists = `Makefile` (mac `hengevm`, `ios-lib` `IOS_SRC`), `tools/build_ios_restore.sh` (restore stack: `host/libusb_shim.c`, `host/install.c`, `third_party/*`), plus a transitive `#include "..."` closure from those sources for headers. A new `host/*.c` that is in none of those lists is not compiled by any Apple build.

## 2. Classification summary (Henge)

| Class | Files | Lines +/- | Compiled by | Risk to Apple/Linux |
|---|---:|---:|---|---|
| Android-only (`android/**`, `android-*.yml`) | 129 | +18,595/-0 | Android | none |
| Android/Linux-only new host files (`host/ui_runner*`, `g7_*`, `install_g*.c`, `touch_input.c`, `input_inject.c`, `vk_turnip.c`, `vmrun.c`, ... 89 files) | 89 | +16,945/-0 | Android, Linux tools; not in any Apple list | none (cannot link into Apple: not listed) |
| Android/Linux-only new vendored (`third_party/lzfse`, `third_party/apple_ca`) | 13 | +3,206/-0 | Android | none |
| Vulkan/lagfx-only (`devices/pvg_lagfx.{c,h}`, whole file under `#ifdef HV_WITH_LAGFX`) | 2 | +306/-0 | Android, Linux with the flag; iOS `IOS_SRC` globs `devices/*.c` but the TU is empty without the macro | none |
| Apple-only new (`ios/RefTest/**` app, 14 files) | 14 | +1,105/-0 | iOS (`build-reftest-ipa.yml`) | not an engine change |
| tool / doc / test-only (`docs/`, `tools/`, `tests/`, `.github/` other than android-*, `ios/RefTest/tests`) | 433 | +44,562/-123 | host tests, CI | none to product; tests/*.S, tests/*.c edits only change test programs |
| **COMMON ENGINE** (`core/`, `devices/`, `host/vm.c` etc., `Makefile`) | 70 | +6,215/-289 | macOS, iOS, Android, Linux | see section 3-5 |
| **COMMON ENGINE (vendored restore stack, `third_party/*` modified)** | 34 | +2,063/-283 | macOS `hengevm`, iOS restore libs, Android | see section 6 |

## 3. COMMON ENGINE files (all of them)

`+a/-d` are `git diff --numstat` values. "D#" refers to the default-behaviour list in section 4.

| File | Status | Lines | Compiled by | What changed / default behaviour | Risk |
|---|---|---|---|---|---|
| `Makefile` | M | +23/-0 | macOS, iOS (Makefile) | none (adds test targets only) | LOW |
| `core/cpu.h` | M | +56/-2 | macOS, iOS, Android, Linux | D3 layout: cntvoff moved to 0x4f8 (asserted), spare_4e8; new diag fields at struct end | MED |
| `core/dispatch.c` | M | +233/-23 | macOS, iOS, Android, Linux | D4 PC sample print, D5 emit-fail policy, D7 waitdiag; bulk is stats counters | MED |
| `core/dispatch.h` | M | +3/-0 | macOS, iOS, Android, Linux | none (hv_diag_blocks decl) | LOW |
| `core/emitfail.h` | A | +99/-0 | header-only, included by Apple-compiled sources | D5 policy (header-only) | LOW |
| `core/exception.c` | M | +102/-10 | macOS, iOS, Android, Linux | D6 halt via hv_machine_halt, CPU_ON denied while halting, psci_halt record | LOW |
| `core/jitstats.h` | A | +138/-0 | header-only, included by Apple-compiled sources | stats only (--stats / HV_STATS_EXACT) | LOW |
| `core/machine.c` | M | +76/-6 | macOS, iOS, Android, Linux | D1 HV_SWITCH_FLUSH default off; D2 SCTLR reset value; D3 cntvoff copy; D7 waitdiag; Linux futex path under #else | MED |
| `core/machine.h` | M | +106/-1 | macOS, iOS, Android, Linux | fields + hv_machine_halt decl | LOW |
| `core/memop.c` | M | +1/-0 | macOS, iOS, Android, Linux | one thread-local store per MMIO emulate (hv_mmio_diag_pc) | LOW |
| `core/mmu.c` | M | +1/-0 | macOS, iOS, Android, Linux | #undef PAGE_MASK (bionic); no-op on Apple | LOW |
| `core/sysreg.c` | M | +9/-2 | macOS, iOS, Android, Linux | D2 SCTLR forced bits; platform.h include; flush counters | MED |
| `core/translate.c` | M | +41/-5 | macOS, iOS, Android, Linux | D3 inline CNTVOFF subtract in the Apple commpage fast path; err codes; Apple path otherwise unchanged (#if __APPLE__) | MED |
| `core/translate.h` | M | +16/-0 | macOS, iOS, Android, Linux | error enum + HV_TEST_HOOKS (off by default) | LOW |
| `core/waitdiag.h` | A | +137/-0 | header-only, included by Apple-compiled sources | D7 unconditional clock reads + atomics around waits | LOW-MED |
| `devices/aes.c` | M | +10/-0 | macOS, iOS, Android, Linux | Apple path kept under #if __APPLE__ | LOW |
| `devices/bdif.c` | M | +131/-4 | macOS, iOS, Android, Linux | D8 default-ON rate-limited stderr USB diag; no register semantics change | LOW |
| `devices/bdif.h` | M | +2/-0 | macOS, iOS, Android, Linux | fields | LOW |
| `devices/cfg.h` | M | +9/-0 | macOS, iOS, Android, Linux | usb_on_normal_boot default 0, not copied into guest cfg | LOW |
| `devices/gicv3.c` | M | +74/-2 | macOS, iOS, Android, Linux | watch counters, active only if hv_gicv3_watch() called | LOW |
| `devices/gicv3.h` | M | +23/-0 | macOS, iOS, Android, Linux | diag structs | LOW |
| `devices/metallib.c` | M | +8/-0 | macOS, iOS, Android, Linux | Apple path kept under #if __APPLE__ | LOW |
| `devices/poll_limit.h` | A | +25/-0 | header-only, included by Apple-compiled sources | rate limit helper (pvg_lagfx only) | LOW |
| `devices/pvg_half.h` | A | +91/-0 | header-only, included by Apple-compiled sources | half-float display mode moved out of pvg_metal.m (same default 0=passthrough) | LOW |
| `devices/pvg_lite.c` | M | +866/-35 | macOS, iOS, Android, Linux | D9 command-header validation stricter + byte-wise ring_read; backend vtable p->be; display-event/VBL experiments default OFF (env) | MED |
| `devices/pvg_lite.h` | M | +98/-0 | macOS, iOS, Android, Linux | backend vtable, stats decls | LOW |
| `devices/pvg_metal.m` | M | +2/-34 | macOS, iOS, Android, Linux | -34/+2: half-float helpers moved to pvg_half.h; NOT compiled here | MED (unbuilt) |
| `devices/pvg_vbldiag.h` | A | +133/-0 | header-only, included by Apple-compiled sources | VBL experiment knob, default off | LOW |
| `devices/usb_diag_gate.h` | A | +21/-0 | header-only, included by Apple-compiled sources | D8 rate limiter | LOW |
| `devices/virtio.c` | M | +73/-18 | macOS, iOS, Android, Linux | D10 q_mu/isr_mu locks on every device; D11 duplicate avail-head policy; push release store | MED |
| `devices/virtio.h` | M | +7/-1 | macOS, iOS, Android, Linux | mutex fields, push now returns int | LOW |
| `devices/virtio_balloon.c` | M | +25/-1 | macOS, iOS, Android, Linux | Apple madvise path kept; extra stderr counters | LOW |
| `devices/virtio_blk.c` | M | +105/-3 | macOS, iOS, Android, Linux | worker fence/stop changes; hv_virtio_blk_stop; new drain | MED |
| `devices/virtio_blk.h` | M | +10/-0 | macOS, iOS, Android, Linux | decls | LOW |
| `devices/virtio_input.c` | M | +15/-4 | macOS, iOS, Android, Linux | D12 short-write handling + counters | LOW |
| `devices/virtio_input.h` | M | +9/-1 | macOS, iOS, Android, Linux | counters | LOW |
| `devices/virtio_usb.c` | M | +232/-22 | macOS, iOS, Android, Linux | restore/USB path: bounded ring, session binding, response-lost accounting (shared with Apple installer) | MED |
| `devices/virtio_usb.h` | M | +40/-2 | macOS, iOS, Android, Linux | API additions (_bound/_ex) | LOW |
| `devices/vmapple.c` | M | +24/-4 | macOS, iOS, Android, Linux | D3 cntvoff; D6 pvpanic via hv_machine_halt; D13 create fails if a requested disk worker did not start; usb_on_normal_boot default off | MED |
| `devices/xhci.c` | M | +29/-5 | macOS, iOS, Android, Linux | D14 slot-id bounds check; D15 full-queue coalesce; Linux->HID table fixes (hv_xhci_key_linux = Android only) | LOW |
| `devices/xhci.h` | M | +15/-0 | macOS, iOS, Android, Linux | counters | LOW |
| `host/crypto_portable.h` | A | +15/-0 | header-only, included by Apple-compiled sources | Apple keeps CommonCrypto (#if __APPLE__) | LOW |
| `host/disk.c` | M | +114/-10 | macOS, iOS, Android, Linux | D7 waitdiag + stats counters per I/O; F_NOCACHE/F_BARRIERFSYNC macros keep Apple behaviour; ledger 179: `HvDisk.cow` (NULL = every existing path byte-for-byte as before), `host/disk_cow.c` compiled inside disk.c (one TU), `st_mtimespec` on Apple; nothing opens a cow disk yet; ledger 180: `HvVmConfig.disk_overlay` (NULL default, configs are memset) selects `hv_disk_open_cow` in host/vm.c, no runner sets it | LOW-MED |
| `host/disk.h` | M | +26/-0 | see note | stats/trace decls | LOW |
| `host/enter.S` | M | +30/-23 | macOS, iOS, Android, Linux | SYM() macro: Apple keeps leading underscore; assembled output for Mach-O should be identical (NOT built here) | MED (unbuilt) |
| `host/g7_fb0.h` | A | +87/-0 | header-only, included by Apple-compiled sources | only used if G7_FB0=1 | LOW |
| `host/g7_fbprobe.h` | A | +167/-0 | header-only, included by Apple-compiled sources | D16 hv_fbp_video_check now used by hv_vm_boot_display | LOW |
| `host/install.c` | M | +256/-6 | macOS, iOS (restore stack), Android | D17 restore driver: stop points (compile-time HV_STOP_*), result/ownership changes | MED |
| `host/install.h` | M | +2/-0 | macOS, iOS (restore stack), Android | decls | LOW |
| `host/install_g0.h` | A | +36/-0 | header-only, included by Apple-compiled sources | header-only (restore stack) | LOW |
| `host/install_g1.h` | A | +58/-0 | header-only, included by Apple-compiled sources | header-only (restore stack) | LOW |
| `host/install_g2.h` | A | +43/-0 | header-only, included by Apple-compiled sources | header-only (restore stack) | LOW |
| `host/install_g3.h` | A | +38/-0 | header-only, included by Apple-compiled sources | header-only (restore stack) | LOW |
| `host/install_g4.h` | A | +42/-0 | header-only, included by Apple-compiled sources | header-only (restore stack) | LOW |
| `host/install_g5.h` | A | +52/-0 | header-only, included by Apple-compiled sources | header-only (restore stack) | LOW |
| `host/install_g6.h` | A | +52/-0 | header-only, included by Apple-compiled sources | header-only (restore stack) | LOW |
| `host/install_g7.h` | A | +27/-0 | header-only, included by Apple-compiled sources | header-only (restore stack) | LOW |
| `host/jit_region.c` | M | +100/-5 | macOS, iOS, Android, Linux | Apple path under #if __APPLE__; Linux memfd split is #else | LOW |
| `host/libusb_shim.c` | M | +321/-27 | macOS, iOS (restore stack), Android | D18 shared installer shim: epoch/ack-debt, queue wait 60 s instead of NO_DEVICE, control status mapping | HIGH (unbuilt) |
| `host/main.c` | M | +5/-3 | macOS (hengevm) | grep command line tweak only | LOW |
| `host/platform.h` | A | +68/-0 | header-only, included by Apple-compiled sources | Apple branch includes <mach/*>; rest non-Apple | LOW |
| `host/restore_registry.h` | A | +140/-0 | header-only, included by Apple-compiled sources | header-only (restore stack) | LOW |
| `host/restore_session.h` | A | +51/-0 | header-only, included by Apple-compiled sources | header-only (restore stack) | LOW |
| `host/surface_hold.h` | A | +29/-0 | header-only, included by Apple-compiled sources | HV_HOLD_LAST_SURFACE default off | LOW |
| `host/usb_desc.c` | A | +109/-0 | see note | compiled via #include in usb_host.c (Apple Makefiles list only usb_host.c) | LOW |
| `host/usb_desc.h` | A | +47/-0 | header-only, included by Apple-compiled sources | decls | LOW |
| `host/usb_host.c` | M | +269/-1 | macOS, iOS, Android, Linux | D19 hv_usb_reset/control variants + diagnostics; control now cancel-aware | MED (unbuilt) |
| `host/usb_host.h` | M | +70/-0 | see note | decls | LOW |
| `host/vm.c` | M | +724/-29 | macOS, iOS, Android, Linux | D16 boot display path, D20 shutdown quiesce, hv_vm_stop via hv_machine_halt, cursor wake listener always set; Apple signal/QoS code under #if __APPLE__ | MED (unbuilt) |
| `host/vm.h` | M | +145/-0 | see note | new config fields default 0, accessor decls | LOW |
New vendored directories `third_party/lzfse/` and `third_party/apple_ca/` (Android/Linux only, not in any Apple build list) and the new `devices/pvg_lagfx.h` (only used by the `HV_WITH_LAGFX` TU) are covered as directories/entries here.

Modified `third_party/*` (compiled into the Apple restore libraries by `tools/build_ios_restore.sh` / `make mac-restore`):

| File | Status | Lines |
|---|---|---|
| `third_party/curl_include/curl/curl.h` | M | +39/-0 |
| `third_party/idevicerestore/src/common.c` | M | +1/-1 |
| `third_party/idevicerestore/src/common.h` | M | +10/-0 |
| `third_party/idevicerestore/src/download.c` | M | +139/-2 |
| `third_party/idevicerestore/src/fdr.c` | M | +12/-0 |
| `third_party/idevicerestore/src/hv_stop.h` | A | +136/-0 |
| `third_party/idevicerestore/src/idevicerestore.c` | M | +249/-5 |
| `third_party/idevicerestore/src/idevicerestore.h` | M | +5/-0 |
| `third_party/idevicerestore/src/img4.c` | M | +113/-144 |
| `third_party/idevicerestore/src/img4.h` | M | +12/-0 |
| `third_party/idevicerestore/src/ipsw.c` | M | +21/-3 |
| `third_party/idevicerestore/src/recovery.c` | M | +118/-0 |
| `third_party/idevicerestore/src/restore.c` | M | +331/-21 |
| `third_party/libimobiledevice-glue/include/libimobiledevice-glue/socket.h` | M | +11/-0 |
| `third_party/libimobiledevice-glue/src/socket.c` | M | +19/-0 |
| `third_party/libimobiledevice/include/libimobiledevice/restore.h` | M | +1/-0 |
| `third_party/libimobiledevice/src/hv_life.c` | A | +16/-0 |
| `third_party/libimobiledevice/src/hv_life.h` | A | +30/-0 |
| `third_party/libimobiledevice/src/idevice.c` | M | +31/-4 |
| `third_party/libimobiledevice/src/idevice.h` | M | +2/-0 |
| `third_party/libimobiledevice/src/property_list_service.c` | M | +13/-0 |
| `third_party/libimobiledevice/src/restore.c` | M | +15/-1 |
| `third_party/libimobiledevice/src/restore.h` | M | +2/-0 |
| `third_party/libimobiledevice/src/reverse_proxy.c` | M | +165/-19 |
| `third_party/libimobiledevice/src/reverse_proxy.h` | M | +7/-0 |
| `third_party/libirecovery/include/libirecovery.h` | M | +6/-0 |
| `third_party/libirecovery/src/libirecovery.c` | M | +50/-0 |
| `third_party/libtatsu/src/tss.c` | M | +244/-2 |
| `third_party/libusbmuxd/src/libusbmuxd.c` | M | +193/-74 |
| `third_party/restore_config/config.h` | M | +9/-0 |
| `third_party/usbmuxd/src/device.c` | M | +42/-6 |
| `third_party/usbmuxd/src/main.c` | M | +9/-0 |
| `third_party/usbmuxd/src/usb.c` | M | +11/-1 |
| `third_party/usbmuxd/src/usb.h` | M | +1/-0 |
## 4. Default-behaviour changes in common engine code (not behind a default-off flag)

Everything not listed here is either additive (new fields, counters, accessors), under `#if defined(__APPLE__)` / `#else` with the Apple branch kept as before, or default-OFF behind an env var / config field / `-D` macro (see section 5).

| # | Where (file:function) | Before (origin/main) | After (HEAD) | Affects | Risk |
|---|---|---|---|---|---|
| D1 | `core/machine.c:knobs_init` | `HV_SWITCH_FLUSH` knob = 2 (on) unless the env var is set | knob stays 0 (off) unless `HV_SWITCH_FLUSH` is set; comment: upstream turned it off 2026-11-09 after a checked skip found a stale user TLB entry | all guests; ~3% slower on a 200-spawn loop (author's number), conservative direction | MED |
| D2 | `core/sysreg.c:write_reg` (SCTLR_EL1) and `core/machine.c:hv_cpu_reset_index` | SCTLR stored as written; reset value `0x30d00800` | every write forces ITD(bit7)=1, SED(bit8)=1, CP15BEN(bit5)=0; reset value `0x30d00980` | guest-visible on every platform (macOS 12 spin fix); architecturally correct for "no AArch32 at EL0" | MED |
| D3 | `devices/vmapple.c:hv_vmapple_reset_cpu` -> `core/machine.c:hv_cpu_reset_index` -> `core/translate.c:translate_counter`, `core/cpu.h` | CNTVOFF 0: virtual counter = host counter | `m->cntvoff = hv_counter()` at reset; every CPU copies it; virtual-counter reads (helper and inline commpage fast path) subtract it; `cntvoff` moved to `HvCpu` offset 0x4f8 (static asserts, `enter.S` offsets unaffected) | guest-visible time base on **all** platforms: guest `CNTVCT` now starts near 0 (intended, "as on a Mac / VZ"); physical counter unchanged | MED-HIGH (unverified on Apple) |
| D4 | `core/dispatch.c:run_loop` | no per-block diagnostics | one relaxed load+store per dispatched block; one stderr line `pc sample #n` per CPU every 200,000 blocks, always | stderr noise + a few ns per block on all platforms | LOW |
| D5 | `core/dispatch.c:lookup` / `run_loop` (`core/emitfail.h`) | a block that cannot be emitted: flush and retry without bound, or the single CPU parks | one flush, then the same block failing again = ENGINE FATAL, `hv_machine_halt(HV_HALT_ENGINE)` stops the whole VM | only when translation fails (was a hang before) | LOW |
| D6 | `core/exception.c:psci`, `devices/vmapple.c:pvpanic_write`, `host/vm.c:hv_vm_stop` | `cpu->halted = n` plain stores to every CPU | `hv_machine_halt()` under each CPU's `wake_mu`, first reason wins; PSCI halt record published; `CPU_ON` returns DENIED(-3) while the machine is halting; `HV_PSCI_LOG` prints the HVC pc instead of stale `cpu->pc` | shutdown/reset/panic paths, all platforms | LOW |
| D7 | `core/machine.c` (`hv_dev_lock`, `hv_cpu_sync`, `hv_big_lock`), `core/dispatch.c` (STW/park/off waits), `host/disk.c` (every read/write/flush), `devices/virtio_blk.c`, via `core/waitdiag.h` | none | two `clock_gettime` + relaxed atomic RMWs on shared `hv_wd_site[]` per wait, no off switch; `hv_cpu_sync` is the hot one (every TLB sync) | performance only, all platforms; not measured here | LOW-MED |
| D8 | `devices/bdif.c` USB diagnostics (`devices/usb_diag_gate.h`) | nothing printed | `bdif usb diag:` lines to stderr, first 100 events then every 2000th, always on | log volume only | LOW |
| D9 | `devices/pvg_lite.c:do_root`, `do_channel` | command header read word-wise; command rejected when length < 12 or > ring size | header read byte-wise through `ring_read`; rejected also when length > bytes pending or not a multiple of 4; backend calls go through `p->be` vtable (Apple = the same `hv_pvg_metal_*` functions) | Apple GPU command ring (macOS/iOS Metal path), only for malformed/straddling commands | MED (`pvg_metal.m` not buildable here) |
| D10 | `devices/virtio.c` (`hv_virtq_pop/push`, `common_write`, `bar_read`, `reset`) | no locks around queue state / ISR | `q_mu` around pop/push/config writes, `isr_mu` around ISR+interrupt; `hv_virtq_push` returns int; used-ring index published with a release store | every virtio device on all platforms; new lock order q_mu -> isr_mu (reset) and isr_mu -> GIC; `test_devices` could not be run here (needs arm64) | MED |
| D11 | `devices/virtio.c:virtq_pop_locked` | an avail entry naming a head that is still outstanding: log "taken again" and **hand it out again** | entry is left in place and re-looked at; after `HV_VIRTQ_DUP_MS` = 1000 ms it is skipped as a driver repeat (counted, logged) | only for a driver protocol violation or a stale ring slot | LOW |
| D12 | `devices/virtio_input.c:hv_virtio_input_poll` | pushed 8 bytes and counted delivered regardless of buffer size | pushes what was written; `delivered` counts only full 8-byte writes (`short_writes` otherwise) | virtio input on all platforms; identical when the guest buffer is >= 8 bytes | LOW |
| D13 | `devices/vmapple.c:hv_vmapple_create` | disk worker thread failure ignored | returns -1 if a requested root/aux disk worker did not start | create-time failure only | LOW |
| D14 | `devices/xhci.c:run_commands` | `slot` from the guest used as an index into `x->slots` for every command | slot outside 1..HV_XHCI_SLOTS (except ENABLE_SLOT/NOOP) completes with CC_SLOT_NOT_ENABLED (bounds fix) | all platforms; malformed guest only | LOW |
| D15 | `devices/xhci.c:hv_xhci_key` | queue full: newest report dropped | queue full: newest queued report replaced (final key state kept); `linux_to_hid[]` gains 0x56/0x63/0x6f; counters | `hv_xhci_key` (HID usage, Apple) differs only when the 16-report queue is full; `hv_xhci_key_linux` has no Apple caller | LOW |
| D16 | `host/vm.c:hv_vm_boot_display` (+ `g7_boot_fb_tick`) | PVG frame, else boot_args scan (checks: size, base in RAM) | PVG frame; **else** the guest's last-swapped PVG surface (8 MB malloc + copy per call, shown if not all black); else boot_args scan with `hv_fbp_video_check` (also requires rowbytes >= width*4 and depth 32); every call runs `g7_boot_fb_tick` (RAM scan of the first GiB every 2 s until a boot_args page is found, bounded log lines, PNG files only if `LAGFX_ARM64_DUMP_DIR` is set) | the macOS/iOS app's boot display before the first GPU frame; a hold of the last surface is default off | MED |
| D17 | `host/install.c`, `host/install.h` | restore driver | result/ownership and stop-point plumbing (`HV_STOP_*` are compile-time, default undefined) | macOS / iOS installer; not run here | MED |
| D18 | `host/libusb_shim.c` | OUT/IN transfer bookkeeping per endpoint; a full guest ring failed the transfer at once with NO_DEVICE; control errors mapped to STALL/TIMED_OUT/NO_DEVICE | connection epoch + ack-debt per endpoint, wait up to 60 s for ring room, extra error codes (CANCELLED/ERROR), cancel-aware control transfers, transfers hold a device reference | shared USB virtual bus of the macOS and iOS restore stack; compiled but not exercised here | HIGH (unverified) |
| D19 | `host/usb_host.c` | `hv_usb_control` | adds `hv_usb_control_c` (cancel flag), reset variants, descriptor printing via `usb_desc.c` (`#include`d) | macOS/iOS installer | MED |
| D20 | `host/vm.c:cpu0_thread`, `hv_vm_quiesce`, `hv_vm_start` | CPU 0 flushes disks and calls the exit callback right after `hv_run` | CPU 0 first joins the secondary CPU threads and the kicker (5 s bound each), stops the blk workers, flushes the disks only if that succeeded, then calls the exit callback; thread-creation failures stop the machine | VM shutdown on every platform | MED |
| D21 | `host/vm.c:move_now`, `left_update`, `button_now`, `wheel`; `devices/virtio_input.c:hv_virtio_input_send_group` | each REL_X / REL_Y / KEY / SYN was queued as a separate locked `hv_virtio_input_send`, so the wheel path (caller thread) could land between a move's REL events and its SYN | the same events in the same order, queued under ONE lock as a group (no interleaving between REL and its SYN) | mouse path on all platforms; identical byte stream when only one thread sends | LOW |
| D22 | `devices/virtio_input.c` (`coalesce`, `hv_virtio_input_set_coalesce`), `host/ui_runner_vm_clone.c` | event for event; a full ring drops the oldest single event (can be a SYN or a button edge) | **default OFF** in the device (macOS/iOS/Linux unchanged: a test asserts it); only the Android runner calls `hv_virtio_input_set_coalesce(mouse, 1)`: undelivered pure-motion groups merge with exact summed deltas (cap +-200/axis), a full ring drops whole groups without a button/key edge first | Android runner mouse backlog only | LOW |

### 4a. Resolution of D2, D3, D9, D16, D18 (task #41, agent R2)

Each item classified as (a) a real common-engine fix, kept for every platform, or (b) an Android-only constraint, now isolated so that macOS / iOS / Linux keep the origin/main default. Files touched by this step: `devices/pvg_lite.c`, `devices/pvg_lite.h`, `host/vm.c`, `host/vm.h`, `host/libusb_shim.c`, `host/usb_host.h`, `host/ui_runner_vm.c`, `host/ui_runner_vm_g4.c`, `host/ui_runner_vm_clone.c`, `host/ui_runner_vm_installed.c`, `host/g7_runner_real.c`. `core/sysreg.c`, `core/machine.c`, `core/translate.c`, `core/cpu.h` and `devices/vmapple.c` are unchanged by this step.

| # | Class | Evidence (what is known, what is not) | Action |
|---|---|---|---|
| D2 | (a) real shared fix, kept | `docs/upstream-parity-audit-2026-11-25.md` lists it as an upstream Leviidev/Henge follow-up (f512e8d) that the fork lacked, "2 lines, low risk"; the code comment records the macOS 12 guest spinning when SCTLR does not read back as it expects (`0x10007414519d`). ITD/SED read as 1 and CP15BEN as 0 on a CPU with no AArch32 at EL0, which is the case for the emulated CPU on every platform. It ports an Apple-guest fix, so it is not Android-motivated. A macOS guest that sets those bits itself gets the same values it would write (it writes SED/ITD = 1, CP15BEN = 0 on such a CPU); the only guest that sees a difference is one that writes the opposite value and expects it back, which the architecture does not allow here. Not run on Apple (no arm64 runner here; the upstream commit itself was not fetchable: GitHub access denied in this session). | none; documented |
| D3 | (a) real shared fix, kept | Upstream 8bde813 (same parity audit); `HvCpu.cntvoff` is placed at 0x4f8 "to keep CNTVOFF at the original's offset" (`core/cpu.h`), i.e. the original Henge has the same layout; purpose "macOS uptime/idle". Guest CNTVCT now starts near 0 as on a real Mac / VZ; CNTPCT unchanged. Layout is checked by `_Static_assert` and `enter.S` offsets do not move. Not run on Apple. The residual risk (a guest assuming CNTVCT is large) is not evidenced anywhere. | none; documented |
| D9 | split. (a) byte-wise header read through `ring_read`, `pending >= 12` and `length <= bytes pending`: shared defect fix. (b) `length % 4 != 0` rejection: no evidence it is needed on Apple | Without `length <= pending` a command longer than what the guest wrote moves `rp` past `wp`, and the free-running walk then reads stale ring bytes for up to ~4 GiB; the word-wise read straddling a page boundary of the channel's page table read the wrong word. Both are wrong on any platform and cannot change a well-formed command. The multiple-of-4 rule is only a hardening step; origin/main accepted such lengths. | `hv_pvg_lite_set_strict_len4()` (default OFF = origin/main); the Android clone runner (`host/ui_runner_vm_clone.c`) turns it on. Test: `tests/test_pvg.c` `s_len_checks` runs the default (length 13 accepted, consumed, stamped) and the strict mode (rejected). The backend vtable `p->be` is a pure indirection whose Apple default is the same `hv_pvg_metal_*` functions (`hv_pvg_apple_backend()`); `pvg_metal.m` itself is not buildable here. |
| D16 | split. (a) `hv_fbp_video_check` re-validation of the boot_args page at use time: shared (the scan already applied the same test when it found the page). (b) the guest's last-swapped PVG surface branch and `g7_boot_fb_tick` | The branch exists because the Android runners have no GPU backend (`host/pvg_metal_stub.c`), so there is never a "pvg_frame". On macOS / iOS it would run before the first GPU frame: an 8 MB `malloc` once, then a copy and an all-black scan per call (about 10 calls/s), and it could show a stale not-yet-drawn surface instead of the boot_args framebuffer. | `hv_vm_set_pvg_surface_fallback()` (default OFF = origin/main order: GPU frame, else boot_args; `g7_boot_fb_tick` also only when ON). The four Android `ui_runner_vm*.c` binaries call it with 1 before `hv_vm_create`. `host/vm.c` is not buildable here (arm64 engine); checked by x86 syntax-only compile and by a source check, not run. |
| D18 | split. (a) shared defect fixes: a transfer holds its own device reference (no use after `libusb_close`), `inflight` double-submission guard, epoch isolation of `g_outstanding` / `g_left` / debt between connections, deadlines on `CLOCK_MONOTONIC`, a worker that did not start refuses transfers, `hv_vusb_send_bound` (session-bound send). (b) behaviour that changes the outcome on a healthy path: waiting up to 60 s for ring room (origin/main: NO_DEVICE at once), ack-debt settling before the next OUT, ERROR on a dropped response (`hv_vusb_take_lost`), other error codes | (b) comes from the Y700 restore stalls (ledger "Y700 복원 로그", "후속 63/64", item 79): the failure was a lost/duplicate packet on the Android virtio-usb path. A full ring is back-pressure, not a missing device, so origin/main's NO_DEVICE was wrong in that situation on any platform; but no macOS / iOS run exists that shows the new waits are harmless, and a stuck endpoint (debt never settled) becomes a hard failure until the connection ends. Control-transfer code mapping beyond STALL/TIMED_OUT/NO_DEVICE is reachable only in `hv_usb_set_strict` mode, which nothing in the product enables, so it is already default-off. | `hv_libusb_set_strict_queue()` (default OFF = origin/main queueing); `host/g7_runner_real.c` `op_start` (the Android G7 restore runner) turns it on before `hv_install_start`. Tests: `tests/test_usb_faults.c` new scenario `default_mode` (full ring: IN and OUT end at once with NO_DEVICE, no wait) and all existing scenarios run with the mode ON; `tests/test_usb_stream.c` runs ON. |

Result: the rows D2/D3 stay unguarded on purpose (upstream-originated, evidence above); D9 / D16 / D18 are now default-origin/main on macOS, iOS and Linux and enabled only by Android-runner code. Not verified: any Apple run; the arm64 engine (`core/*`, `host/vm.c`) is only syntax-compiled for x86; `pvg_metal.m`, `ios/Henge` untouched and unbuilt.
| D23 | `host/vm.c:hv_vm_boot_display`, `host/vm.h:hv_vm_set_scanout_filter`, `host/scanout_hook.h`, `host/display_buf.h`, `host/g7_frame_file.h` | no filter on the PVG-surface picture; `HV_DISP_MAX_DIM` 4096 fixed; `g7ff_publish` limit 16384 | the filter pointer is NULL unless `devices/pvg_lagfx.c` (HV_WITH_LAGFX builds only) sets it under `LAGFX_GAMMA_APPLY=1`, so macOS/iOS/Linux behave as before; `HV_DISP_MAX_DIM` is `#ifndef`-overridable with the same 4096 default; `g7ff_publish` refuses above 8192 (the shared file cannot carry more) | Android lagfx builds with `LAGFX_GAMMA_APPLY=1` only | LOW |
| D24 | `devices/xhci.c:event_to` | event for the interrupter the TRB names; dropped silently when that ring is not set up | `hv_xhci_set_force_intr0(1)` (default 0) sends every event to interrupter 0 (QEMU vmapple `conditional-intr-mapping` equivalent); counters `intr_remapped`/`intr_dropped` are always on | knob OFF = unchanged on all platforms; only the Android clone runner can switch it (`--xhci-intr-zero`, default OFF) | LOW |
| D70 | `core/sysreg.c:write_reg` (SCTLR_EL1), `core/machine.c:hv_cpu_reset_index`, `devices/vmapple.c:hv_vmapple_reset_cpu`, `core/translate.c:translate_counter`, `core/cpu.h` (D2/D3 re-checked by R3, wave 10) | origin/main (fork snapshot 17e9ed9, 2026-11-09): SCTLR stored as written, reset `0x30d00800`, CNTVOFF 0 | **No difference from the ORIGINAL upstream Henge.** A shallow clone of https://github.com/Leviidev/Henge (main 7b55730, 2026-11-15, reachable) was compared with this branch: the SCTLR forced-bit line `v = (v \| 1u << 7 \| 1u << 8) & ~(uint64_t)(1u << 5);`, the reset value `0x30d00980`, `cpu->cntvoff = m->cntvoff`, `b->m->cntvoff = hv_counter()` in `hv_vmapple_reset_cpu`, the `LDR/SUB` of `HV_CPU_CNTVOFF` in `translate_counter` (Apple path, `#if __APPLE__`), `HV_CPU_CNTVOFF 0x4f8` and the `cntvoff` readers in `core/sysreg.c` / `devices/timer.c` are line-for-line identical (`git log -S` finds them upstream in 1f570ef, the first commit of that history; `core/translate.c` differs only by the added non-Apple `#else type = 0`, `core/cpu.h` only by the `spare_4e8` padding that keeps `cntvoff` at 0x4f8). The fork's origin/main is older than upstream main; the Apple build the project ships from upstream already has both. | Both are therefore NOT Android deviations: no guard added (a guard would make Android and Apple differ from upstream). Relative to the stale fork snapshot they do change guest-visible SCTLR / CNTVCT on Apple, which is what upstream ships. Not run on Apple here (no arm64 runner); the identity claim rests on text comparison, not on execution. | LOW (identity with upstream), unverified on a device |
| D71 | `core/machine.c:knobs_init` (D1 re-checked) | origin/main: `HV_SWITCH_FLUSH` default 2 | upstream main also defaults it OFF (same comment, 2026-11-09); only difference: with `HV_SWITCH_FLUSH=2` this branch checks 1 in 32 (`core/sysreg.c`), upstream 1 in 128. Reached only when the knob is set explicitly. | explicit knob only | LOW |
| D72 | `devices/xhci.c:event_to` (D24 review, wave 10) | counter `intr_dropped` incremented for any target >= `HV_XHCI_INTRS` although such an event is delivered to ring 0 (unchanged routing) | counter now counts only a target < `HV_XHCI_INTRS` whose ring is not set up (really dropped); both counters use relaxed atomics (they are process-wide and `event_to` may run on more than one thread). Event routing and every guest-visible byte unchanged, knob still default OFF. | log counters only | LOW |
| D73 | wave-9/10 common-engine diff since the audit base `f20814d` (`devices/pvg_lite.c`, `devices/pvg_lite.h`, `devices/virtio_input.c`, `devices/virtio_input.h`, `devices/xhci.c`, `devices/xhci.h`, `host/libusb_shim.c`, `host/usb_host.h`, `host/vm.c`, `host/vm.h`; 11 files, +262/-27) read line by line by R3 | n/a | No new unguarded behaviour change found. Verified: D9 `strict_len4`, D16 `pvg_surface_fallback` and D18 `strict_queue` are default OFF and restore origin/main's order/paths (the `boot_args_display` tail only adds the `hv_fbp_video_check` re-test the finder already applies); D21 group send emits the same events in the same order; D22 `coalesce` default 0 (`push_locked` identical to the old push when off); D23 `scanout_filter` NULL by default; D24 knob OFF. Always-on additions with no effect on emulated state: `ctl_*` / `select_seen` / `ev_subsel_seen` / `abs_info_seen` counters (relaxed atomics on control transfers / config writes), `status_buf_returned`, the longer `xhci-input:` / `virtio-input-*:` status lines, and in `hv_vm_boot_display` the calls `g7_fbp_src`, `frame_pvg_series` and the `d->source` field on the PVG-frame path (bounded stderr lines; files only when a frame folder is configured). Remaining Apple-visible default changes are the ones already listed (D1-D8, D10-D15, D17, D19, D20). Not run on Apple. | Apple/Linux: logging and counters only | LOW |
| D74 | `include/libapplegfx-vulkan.h` (lagfx, owner R3) | ABI | comment move only (`lagfx_build_info` trailing comment); no struct/symbol change. New tests: `abi-orig-symbols-unit` (caller compiled against `tests/abi/upstream_v1.h` only, calls all 20 original symbols for real, memset descriptor, every shell callback NULL singly and all NULL, garbage in `reserved[]`, read_memory returning zeros), `abi-v2-edge-unit` (NULL desc/errp, guard page behind a minimal ext, flags beyond struct_size, longer ext, all-zero descriptor). `nm -D` of the built shared library exports all 20 original symbols plus `lagfx_device_new_v2` / `lagfx_abi_version` (32 `lagfx_*` in total). Not tested: a real mos-qemu binary, 32-bit ABI, behaviour against the original library (origin/main) as a differential. | none | LOW |
| D65 | `core/dispatch.c:hv_flush_blocks`, `core/machine.[ch]` (knob `HV_K_JITREL`, stats `jit_release_*`), `host/jit_region.[ch]:hv_jit_release` | at a whole flush only `hv_jit_reset` (used = 0); the old code pages stay resident (or swapped) until overwritten | with `HV_JIT_RELEASE=1` (knob default 0 = unchanged, read from the environment like the other `HV_*` knobs) the dead region `[0, used)` is given back by `MADV_REMOVE` on the writable view of the memfd, whole pages only, after every CPU is parked and every translation / branch cache / return table is dropped (the same moment `HV_JIT_POISON` zeroes the region); `hv_jit_release` is a no-op on `__APPLE__`, on non-owned regions and without a split mapping | Android runner only (start-dialog checkbox, never remembered, sets the env); macOS / iOS / Linux unchanged: knob 0, and the function returns 0 on Apple | LOW |
| D45 | `host/ui_runner_vm_clone.c` (new option `--frame-file-auto-ms`, `publish_frame_file`, `frame_auto_look`), new `host/frame_auto.h`; lagfx `src/protocol/arm64_resources.c:lagfx_a64_res_present_idle` (via `lagfx_arm64_poll_completions` / `lagfx_device_pending_completions`) | `g7_frame.bin` written ONLY on a "frame" stdin line; mapped display surfaces owed to the guest (`LAGFX_ARM64_MAPPED_WRITEBACK=swap`, or a failed write-back) paid only when the NEXT display command arrives | runner: option absent = unchanged (`HvFrameAuto.interval_ms` 0, `frame_auto_look` returns at once); only `G7CloneBoot` passes it (`frameFileAutoMs` 1000, 0 = off); `ui_runner_vm_clone` is an Android-only binary, no Apple target links it. lagfx: the idle present exists only on the ARM64 + `LAGFX_ARM64_EXEC=1` path (Henge Android/Linux; mos-qemu x86 never reaches it) and does nothing unless a surface is owed (swap mode or a failed write-back); `LAGFX_PRESENT_IDLE=0` turns it off; no ABI change (`lagfx.h` untouched) | Apple platforms do not link either file; host test `tests/test_frame_auto.c` (tools/frame-auto-test.sh) and lagfx `arm64-mapped-unit` (case 3d-idle); not run on a device | Android runner only (the option is passed by `G7CloneBoot`) | LOW |
| D50 | `host/g7_bootenv.h` (new), `host/ui_runner_vm_clone.c` (`--boot-env-export`), `tests/test_g7_bootenv.c`, `tools/g7-bootenv-*` | none (new feature) | read-only export of a clone's GPT/APFS/CHRP-NVRAM/LocalPolicy facts as `g7-bootenv:` lines, then the runner exits before any machine config exists; opened with the O_RDONLY descriptors of `hv_clone_open`, no write call in the header (source rule in `tools/check-g7exec-launcher-source.sh`) | option default OFF; Android/Linux-only files (not in any Apple build list); no common-engine file (`core/`, `devices/`, `host/vm.*`, `host/disk.*`, `third_party/`) touched | LOW |
| D24 | `devices/xhci.c:event_to` | event for the interrupter the TRB names; dropped silently when that ring is not set up | `hv_xhci_set_force_intr0(1)` (default 0, a process default copied into each controller at create; wave 10: per-controller `force_intr0`, counters per controller, zero at create) sends every event to interrupter 0, also when the guest set that ring up (exactly QEMU `xhci_event()` in pin mode); counters `intr_remapped`/`intr_dropped` are always on | knob OFF = unchanged on all platforms; only the Android clone runner can switch it (`--xhci-intr-zero`, default OFF) | LOW |

Guest-visible or user-visible on Apple: D1, D2, D3, D9, D16 (and D18/D19/D20 for the installer and shutdown). These are the ones that need a device/CI check on macOS/iOS/iPadOS.

### 4f. F4 (wave 10): USB tablet, per-controller xHCI options (D55-D57)

| # | Where | Before | After | Why Apple is unchanged | Risk |
|---|---|---|---|---|---|
| D55 | `devices/xhci.c`, `devices/xhci.h` | one root port, one device (the keyboard), one `HvXhci` global state for the interrupter option | device state is per device (`HvXhciDev dev[2]`: slot, endpoint rings, endpoint-0 counters); `nports` is 1 unless `hv_xhci_set_tablet(1)` / `hv_xhci_configure(x, .., 1)` was called before `hv_xhci_create`; the tablet adds a second port, a second slot, QEMU usb-tablet descriptors and 6-byte absolute reports | `nports` = 1 by default, so MaxPorts, PORTSC range, the Supported Protocol capability, Address Device (port 2 is a TRB error), Enable Slot order and every keyboard report are the same bytes as before (`tests/test_xhci_keys.c`: the existing checks pass unchanged apart from the renamed fields, plus a check that the default controller reads MaxPorts 1 and refuses port 2). One deliberate corner: a command naming a slot no device was addressed in now lands in a scratch device instead of the keyboard's rings (a guest bug case only) | LOW |
| D56 | `host/vm.c` (`hv_vm_mouse_move`, `hv_vm_mouse_button`, `hv_vm_mouse_wheel` paths) | always the virtio-input mouse | `tablet_pointer()` = the controller has the tablet: relative moves are integrated into an absolute position and sent to the tablet, left/middle buttons and the vertical wheel go to the tablet, nothing goes to the virtio mouse; right button stays the Control-click | `tablet_pointer()` is false unless the tablet was enabled (only `--usb-tablet` of the Android clone runner does that), so the branches are not taken on macOS / iOS / Linux | LOW |
| D57 | `devices/pvg_lite.c`, `devices/pvg_lite.h` | no way to read the mode back | `hv_pvg_lite_mode()`: read-only getter of `display_w/display_h` | new function, no existing path calls it except the D56 branch | NONE |

Not verified on any Apple build (x86 host only: `devices/xhci.c` is compiled and tested natively, `host/vm.c` only syntax-checked).

## 5. Guarded changes (default OFF or Android-only code paths)

* `HV_TEST_HOOKS` (`core/translate.[ch]`), `HV_STATS_EXACT` / `--stats` (`core/jitstats.h`), `HV_HOLD_LAST_SURFACE` (`host/surface_hold.h`), `G7_FB0=1` (`host/g7_fb0.h`), `HV_PVG_DISPLAY_EVENTS`, `LAGFX_VBL_EXP`, `HV_PVG_TALLY`, `HV_PVG_TRACE_FILE` (`devices/pvg_lite.c`), `hv_gicv3_watch()` (`devices/gicv3.c`), `HvVmConfig.usb_on_normal_boot` / `HV_USB_ON_NORMAL` (`devices/cfg.h`, `vmapple.c`, default 0, never copied into the guest cfg region), `readonly_storage`, `usb_probe_on_normal_boot` (`host/vm.h`, default 0), `HV_USB_OUT_WINDOW` (`libusb_shim.c`, default unlimited).
* Platform splits that keep the Apple branch: `core/machine.c` (`__ulock_*` under `#if __APPLE__`, futex otherwise), `core/translate.c` (commpage read `#if __APPLE__`), `host/jit_region.c`, `host/enter.S` (`SYM()` adds the underscore only on Apple), `host/disk.c` (`F_NOCACHE`, `F_BARRIERFSYNC`), `devices/aes.c`, `devices/metallib.c`, `devices/virtio_balloon.c`, `host/vm.c` (SIGILL handlers, QoS, dispatch queue), `host/crypto_portable.h`.
* `host/touch_input.c`, `host/g7_nvram.h`, `host/ui_runner_vm_clone.c`, `host/input_inject.c`, `host/disk_policy.*`: new files, referenced only by `android/` JNI, `tools/*android*` scripts and Android workflows; not in `IOS_SRC`, the mac `hengevm` rule or the restore build, so they cannot change Apple behaviour. `devices/xhci.c`'s Linux key table and `devices/virtio_input.c` events are only driven by those Android files on the default path.
* The AUX/NVRAM persistence is in new `host/disk.c` counters + `host/g7_nvram.h` (Android-only); `host/disk.c` changes are bookkeeping only (see D7), `tests/test_aux_persist.c` passes.
* `devices/pvg_lagfx.c`: whole file under `#ifdef HV_WITH_LAGFX`.

No change found that is unguarded **and** demonstrably wrong for Apple/Linux, so no product code was changed by this audit. Items D1-D3, D9, D16, D18 were unguarded default changes; D9, D16 and D18 are isolated since section 4a (default = origin/main, Android runners opt in), D2 and D3 are kept as upstream-originated shared fixes; all still need an Apple CI run.

## 6. Vendored restore stack (`third_party/*`)

34 modified files, +2,063/-283, compiled into the macOS `hengevm` restore library and the iOS restore library as well as Android. New hooks are mostly under compile-time macros that are undefined in the shipped builds (`HV_TSS_HTTPS_ONLY`, `HV_STOP_AFTER_*`, `HV_STOP_BEFORE_ROOTFS`, `HV_TSS_NO_SEND`). Unguarded behaviour changes sit in the larger edits (`idevicerestore/src/img4.c` +113/-144, `libusbmuxd/src/libusbmuxd.c` +193/-74, `libtatsu/src/tss.c` +244, `reverse_proxy.c` +165/-19, `restore.c`, `download.c`, `usbmuxd/src/*`). These were **not** reviewed line by line and could not be built or run here; they are the largest unverified Apple-side surface after D18.

## 7. Regression gate that could be run on this host (x86_64 Linux, no arm64, no Apple SDK)

| Check | Result |
|---|---|
| `tools/engine-build.sh` with `CC=clang` on x86_64 | 7 of 11 core/host files compile (`classify operands mmu memop exception jit_region disk`); `translate dispatch sysreg machine` and `enter.S` need arm64 (inline asm / AArch64 assembler); no link, so `test_mmu test_shutdown test_jit test_mem test_exc` **not run** |
| `tools/devices-build.sh` | all 21 `devices/*.c` + `crypto_portable.c` + `pvg_metal_stub.c` compile on x86_64 (incl. `xhci.c`, `virtio_input.c`, `pvg_lite.c`, `pvg_lagfx.c`); `tests/devices_programs.S` needs arm64, so `test_devices` / `test_vm` / `vmrun` **not built or run**; `host/vm.c`, `usb_host.c`, `stubs_portable.c` pass `-fsyntax-only` with `-Wall -Wextra` (no diagnostics) |
| `make test-emitfail` | 42 checks, 0 failed |
| `make test-xhci-keys` (runs `test_xhci_keys` and `test_virtio_input_events`) | 36 PASS, 0 FAIL |
| `make test-pointer-overlay` | 15 PASS, 0 FAIL |
| `make test-aux-persist` | 9 PASS, 0 FAIL |
| `tools/poll-limit-test.sh` | all checks passed (plain and TSAN) |
| `tools/pvg-test.sh` (CC=gcc; clang lacks sanitizer runtimes here) | `test_pvg` 245 checks, 0 failed (plain and ASAN); `test_gicwatch` 21 checks, 0 failed |
| `tools/c0b0-test.sh` (CC=gcc) | 850 checks, 0 failed (plain and TSAN) |
| `make test-display-routing`, `test-jit-advice` | not runnable (`xcrun`/swift) |
| macOS `make all`, `make ios-lib`, `build-henge.yml`, `ios/RefTest` | **not run: no macOS/iOS toolchain here**; Apple compile/link status of this branch is unknown to this audit |

## 8. lagfx (`libapplegfx-vulkan`, branch `wt7-R-lagfx-b`)

Linux/Vulkan library only; no macOS/iOS build exists. Consumers: `mos-qemu` (Linux, x86 protocol, loaded at runtime) and Henge Android/Linux (`protocol_mode = ARM64_VMAPPLE`). 780 files: 692 added, 88 modified.

| Group | Class | Files (M) | Lines | Risk for the existing Linux/mos-qemu path |
|---|---|---:|---|---|
| all of `src/` (`vulkan`, `protocol`, `air2spv`, `translate`, `handlers`, `dispatchers`, `air`, `common`, `timer`, plus the 6 default-path files in the row below) | Vulkan/lagfx-only | 199 (72 M) | +37,665/-1,177 | new ARM64 code is selected by `protocol_mode == 1` / `LAGFX_ARM64_EXEC=1`; shared modules also edited (see below) |
| `include/libapplegfx-vulkan.h` | PUBLIC API | 1 (M) | +107/-0 | **ABI**: see below |
| `src/device.c`, `src/doorbell.c`, `src/display.c`, `src/shaders/*` | Vulkan/lagfx-only, default path | 6 (M, counted in the row above) | +275/-75 | see below |
| `tests/`, `examples/`, `tools/`, `docs/`, `.github/`, `README*` | tool/doc/test-only | 576 (+ meson/scripts) | n/a | none |

Findings (default path = `protocol_mode 0`, x86):

1. **Binary layout change in `lagfx_device_descriptor_t`.** New callbacks (`display_command`, `get_surface_desc`) were appended inside `lagfx_shell_callbacks_t`, which is embedded **first** in `lagfx_device_descriptor_t` (`shell`), so every later field (`mmio_region_size`, ...) moves. Source-compatible, but a `mos-qemu` binary built against the old header and loading the new `.so` at runtime would read shifted fields. Needs: rebuild `mos-qemu` against the new header, or move the new callbacks to the end of the descriptor. **Fixed afterwards (lagfx wt8-A-lagfx-b, Henge wt8-A-henge-b):** the new callbacks and `protocol_mode` / `ring_page_shift` moved into the versioned `lagfx_device_ext_t` (`lagfx_device_descriptor_t.ext`, the old `reserved[0]`); the original structs are bit-identical again and `devices/pvg_lagfx.c` passes its settings through `ext`. Host check only (header layout diff + old-header caller test in lagfx `tests/abi/`; Henge compiled with `-fsyntax-only`, not run on a device) and is an API decision.
2. `src/shaders/glsl/cursor.vert` + `cursor.vert.spv`: cursor glyph v coordinate no longer flipped (`v_uv = corner` instead of `1 - corner.y`), a visible change for every consumer (bug fix found by `tests/cursor-composite-unit.c`; the `.spv` must match the GLSL).
3. `lagfx_device_new` now rejects `protocol_mode > 1` and `ring_page_shift` not in {0,12,14} (0 keeps today's behaviour); doorbell `0x122c` and `0x100c` reads differ only for `protocol_mode == 1`.
4. `src/display.c` (+130/-64): default-display mode and fence-wait code reorganised; covered by the display tests below, not reviewed line by line.

Host results (lagfx, `meson setup` + `ninja -j2` of 609 targets, `meson test --num-processes 2`, Mesa lavapipe present): **227 OK, 0 FAIL, 2 SKIP (229)**; the two skips are tests that skip by design without their env fixtures (`LAGFX_PIPEFAIL_CHECK_DIR`, `LAGFX_DCE_SAMPLE`).

## 9. Not verified

* Any macOS, iOS, iPadOS build, link or run (no Apple SDK here). All "Apple unchanged" statements are from reading `#if` structure and diffs, not from a build.
* arm64 engine tests (`test_mmu test_shutdown test_jit test_mem test_exc test_devices test_vm vmrun`) were not run: the host is x86_64. The `android-engine.yml` `linux-arm64` job is the gate for those.
* No device (phone, tablet, Mac) was used. No performance measurement of D4/D7.
* `third_party/*` edits (section 6), `host/libusb_shim.c` (D18), `host/install.c`, `devices/virtio_usb.c`, `devices/pvg_metal.m`, `src/display.c` in lagfx were not fully read.

## 10. Keeping this current

`tools/platform-compat-gate.sh` lists the common-engine files that differ from a base ref and fails when a file on its high-risk list is missing from this document as a backticked path (`` `core/dispatch.c` ``). Usage: `tools/platform-compat-gate.sh [base-ref]`; env `PLATFORM_COMPAT_HIGH_RISK`, `PLATFORM_COMPAT_COMMON`, `PLATFORM_COMPAT_DOC` override the lists and doc path. If the base ref is not available (shallow checkout) it prints a notice and exits 0.

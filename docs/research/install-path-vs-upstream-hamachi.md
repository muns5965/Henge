# Install path vs upstream Henge and the Hamachi public record (research, 2026-12-12)

Scope: why the Android Recovery reinstall reaches "installing information loading" (about 225 s) and then goes black from about 441 s, with the guest still alive. Source and public-page reading only. No code was changed, nothing was run on a device, and nothing here claims to resolve the black screen.

Marks: [V] read in source or a public page; [I] inferred; [N] not known. Verdicts: same / differs / unknown.

## 0. Sources and what could not be read

- Our tree: worktree branch `agent/a1inst`, based on `226fc56e`.
- Upstream (Leviidev/Henge): the local ref `upstream/main` is `7b557301` (2026-11-15). The newest public `main` was also fetched read-only into a scratch bare repository outside the worktree: `86c81d0` (2026-12-11, "Mac hardware identity: the picker (#248)"). Upstream commit URLs are `https://github.com/Leviidev/Henge/commit/<sha>`.
  The files that matter here (`core/sysreg.c`, `devices/timer.c`, `devices/pl031.c`, `devices/vmapple.c`'s counter line, `devices/pvg_lite.c`'s display ops) did not change between `7b557301` and `86c81d0` except where a section below says so.
- Hamachi: the only public item found is the repository `https://github.com/ushiushim0/Hamachi-emu` (GitHub search metadata only: description "Run macOS on ARM64 Android phones - a virtual Mac with a JIT and Metal-to-Vulkan graphics", licence GPL-3.0, created 2026-12-10, last push 2026-12-10, 0 open issues). Its README, issues, commits and release notes could not be read: the page fetches for `https://github.com/ushiushim0/Hamachi-emu` and its raw README were not answered by the permission step, and the GitHub API for that repository is not enabled in this session. **Every Hamachi verdict below is therefore "unknown (not read)"**, not "same" or "differs". The task text says Hamachi reported "guest clock from 0"; that claim itself was not verified against Hamachi's pages. Nothing from Hamachi (GPL) was read or copied.

## 1. Verdict table

| # | Question | Verdict | One line |
|---|---|---|---|
| 1 | Guest virtual clock starts at 0 at boot | **same as upstream**; Hamachi unknown | We carry upstream's CNTVOFF change (`8b46f851` = original `8bde813`). No difference found that could explain the black screen. No host test pins it. |
| 2 | Guest display power-off vs black screen | **unknown**; display-event default **same as upstream** | Upstream documents idle display-off. Our timing fits idle display sleep but the one direct signature (display sleep op) is not seen in the 02:45 run. Host cannot tell the two apart. |
| 3 | DFU/restore route vs Recovery reinstall | **differs (structurally)**; an equivalent of upstream's route exists in our tree | Restore route is implemented and has completed on a device; its post-restore boot to desktop is not reached. Recovery route is ours only. |
| 4 | Other guest-visible differences | **differs** in several places, none proven causal | Guest RAM fixed at 2 GiB, stock identity (serial 1234, fixed MAC), Recovery selected by edited NVRAM, no display-event delivery. |

Defects reproduced on the host: **none**. No product change was made.

## 2. Question 1: guest virtual clock

Upstream [V]: commit `8bde8134e012966c5968c3e71baedcc1985ace59` (2026-11-10) "Guest virtual counter starts at 0 with the machine (CNTVOFF), as on a Mac: macOS no longer boots with days of uptime and user idle time". Its code comment in `core/machine.h` says that with the host's own count macOS 12 "took the user as idle for that long and put itself to sleep while still starting up: its window server never drew". A follow-up `cf0b231ccfb9f0a916659839264938dc70fb9cca` gives the Hypervisor.framework reference runner the same offset.

Ours [V]:
- `devices/vmapple.c:378-379` `hv_vmapple_reset_cpu()` sets `m->cntvoff = hv_counter()` before every CPU is reset; `core/machine.c:635` copies it into each CPU in `hv_cpu_reset_index()` (also used for PSCI CPU_ON, `core/exception.c:259`). Field and comment: `core/machine.h:318-322`, `core/cpu.h:99`.
- Register reads on non-Apple builds go through `core/sysreg.c:136` (CNTVCT = counter minus CNTVOFF), `:140-141` (CNTV_TVAL/CTL), `:248` (CNTV_CVAL write); CNTPCT is the unshifted host counter (`:135`), as upstream. The JIT's inline CNTVCT path is Apple-only: `core/translate.c:1462-1469` sets `type = 0` off Apple so every read takes the helper above.
- Timer deadlines: `devices/timer.c:6-17` compares `now - cntvoff` with the compare value and returns `cval + offset` as the host deadline, identical to upstream (`devices/timer.c` has zero diff against `86c81d0`).
- Android counter source: `host/platform.h:47-52` makes `mach_absolute_time()` from `CLOCK_MONOTONIC` at 24 MHz, so the host counter is device uptime (can be days) and the offset is what keeps the guest near 0. `CLOCK_MONOTONIC` does not count suspend; a suspended phone would make the guest clock stop, not jump.
- Our commit message for the port: `8b46f851` ("Same change as the original ... Not run on a device").
- The upstream instant-resume change `e23c95c205e4207c284678b8cafa36fe8d71c12b` (moves the clock on by time away, then nudges the pointer) concerns pause/resume only. We have no pause/resume on the Android runners, so it does not apply.

Verdict: **same**. The guest's virtual counter starts near 0 at machine creation on Android as on upstream. The "days of idle time at boot" mechanism upstream fixed cannot be what stops our install at 441 s, because the guest here had been up 441 s with a correct virtual counter.
Gaps [N]: no host test checks that `cpu->cntvoff == m->cntvoff` after `hv_vmapple_reset_cpu()` or that a helper-path CNTVCT read is near 0 right after reset (the existing counter checks are `tests/test_devices.c:526-531` and `tests/test_exc.c:120`, both only "advances"). The engine tests need an arm64 host; this sandbox is x86_64, so no run was possible here. Not reproducible, hence no fix commit.
Hamachi: unknown (not read).

## 3. Question 2: display power-off versus black screen

What the existing 02:45 Y700 run showed [V, from `docs/research/followup-ledger.md` entry 462, lines 3448-3453; raw log not in the repository]:
- Last injected input: the "continue" click at about 222 s.
- Screen swaps (spinner) ran at about 9.4 per second from 225 s until 403 s, then stopped. Two more swaps at 439.5 s (surface mapping 5 to 1, all black), black picture recorded at 441.4 s. Last GPU command 439.835 s, then none for 159 s.
- Host side clean: no surface read failure, no GPU loss, no rejected opcode. The black is content the guest drew (mapping-1 surface has 0 ppm non-black).
- Guest alive: timer-driven CPU activity, three CPUs in a WFI wait loop, no panic.

Timing observation [V arithmetic, I meaning]: swaps stopped 181 s after the last input (403 - 222) and the black picture came about 219 s after it (441.4 - 222). A display-sleep timer of about 3 minutes since the last pointer or key event would fit the first number. This is a coincidence-level match: no guest setting was read, and the recoveryOS default is unknown [N]. It is not evidence by itself.

What upstream says [V]:
- `e23c95c` says that macOS takes time away as idle and "its display goes off for being idle"; upstream wakes it by a pointer nudge. So upstream has seen idle display-off as a user-visible black screen on the same emulator design.
- `8bde813`'s comment links a wrong idle time to macOS sleeping while the window server never drew.
- Upstream README "Known limits" lists a dynamic-wallpaper stall that clears when an app opens; nothing about display power state. The related device change is the optional refresh event `0fa98dbb010dfeccf44387aff336862d369bea1d` (`HV_PVG_VBLANK=1`, "off until checked on a phone"): macOS asks for event 8 and a video wallpaper stops updating without it.

What our display path does [V]:
- Display ops handled on the PVG display channel are only 1 (set page), 2 (ack) and 8 (swap): `devices/pvg_lite.c:1304`, `:1414-1416`. Upstream handles the same three (`devices/pvg_lite.c` lines 556-582 of the fetched copy). Any other display-channel opcode is dropped with a stamp.
- The ledger records a public reverse-engineering source naming display-channel op `0x09` "CmdDisplaySleepState" (guest tells the device it entered or left display sleep) (ledger lines 2724-2731; payload meaning unconfirmed, Apple specification not checked). We do not act on it; upstream does not either. The 03:07 and some earlier runs logged op `0x09` pairs (payload 0,1 then 0,0) before long black periods (ledger 335, line 2712; 3372). For the 02:45 run, entry 462 lists the last commands (`0x44`, `0x43`) and no `0x09`. [N] whether the raw 02:45 log has an `unknown opcode` warning or `op09_events` count; that is a grep on the existing log, not a new diagnostic.
- Display events (`+0x100` pending, `+0x104` mask): the VBL/refresh bit is delivered only when the opt-in is on (`devices/pvg_lite.c:1554-1567`, default off); the swap bit and the mode-change bit are always sent (`:338`, `:968`). Upstream's equivalent is also default off. Same default, so this is not a difference between us and upstream. A host test already pins that the default delivers nothing even when the guest arms mask `0xc` (ledger 337, line 2728, `tests/test_pvg.c` `vbldefault`).
- Host display policy shows a guest-drawn black frame as black and never substitutes the boot framebuffer after a valid picture (`host/display_policy.h:1-24`). So host policy cannot be turning a live picture black. `host/black_watch.h` only records.

Verdict: **unknown**. Idle display sleep fits the timing and upstream confirms the mechanism exists, but the guest's own display-sleep signal (op `0x09`) is not seen in this run and no setting was read. Equally unproven: an installer-state change that stops rendering. The existing, non-code way to separate them is the touch or key test already proposed in ledger 462 (line 3453): if input brings the picture back, it was display sleep. That is a device run.
Hamachi: unknown (not read).

## 4. Question 3: DFU/idevicerestore route versus the Recovery reinstall route

Upstream's install [V] (upstream commits `a7b33d4`, `529f1eba3b7a1cde2c58788a6a8ae01e4588f35e` "installer ROM enumerates as Apple Mobile Device (DFU Mode)", `518738e9d3c946055cc791f270a1b3a6b76220bd`, `bb7f4c4ad47c1fe74a77d71338c6f48b076c0004`, README "Installs on the device ... restores it the way a Mac does"): the host boots Apple's ROM as an installer machine with the machine's ECID, the vendored idevicerestore talks to it over a virtual USB port, Apple's TSS server signs the personalization from the host, and the guest's restore ramdisk writes the system. Boot mode is the ROM's DFU mode; the guest needs no network and shows no Recovery installer. The restore VM RAM is `min(max(RAM, 2048), 4096)` MB (`ios/Henge/Installer.swift:226` at `86c81d0`). After the restore the Mac is booted normally (upstream reports Setup Assistant reached, `bb7f4c4`).

Ours has both routes:

| | Restore route (host-driven, execution build) | Recovery reinstall route |
|---|---|---|
| Start | ROM in DFU/installer mode (`installer=1`), host idevicerestore (`host/install.c:138` `FLAG_ERASE`, `third_party/idevicerestore`, `host/g7_restore.c`) | Normal boot (`installer=0`) of an already restored disk, with Recovery chosen by editing the aux NVRAM (`boot-command=recover`, `recovery-boot-mode=iboot`; `android/app/src/g7exec/java/dev/muns/hengeprobe/G7RecoveryExp.java:26-35`), then the guest's own installer GUI |
| Boot args / NVRAM | Restore ramdisk from the IPSW; no NVRAM edit | Empty kernel command line or a firmware-made `rp0=...BaseSystem.dmg` (`docs/research/boot-mode-nvram-evidence.md` section 1.6); the NVRAM edits persist across boots (ledger 2054-2064) |
| Guest network | Not needed (host does TSS and downloads) | Needed: the guest downloads install information itself through the host NAT (`docs/research/g7-net-install-path-2026-12-09.md` section 4, path B) |
| Apple contact | Host only, three approved TSS hosts | Guest to Apple, TLS with the guest clock, plus the guest's own personalization (flagged as the largest unknown in that document) |
| State | Implemented; Y700 restore succeeded (ledger 86, line 990: outcome SUCCESS_SIGNAL, pair done; ledger 1711, line 1711: 821.6 s). Earlier failures were USB-layer (ledger 858-862) | Implemented as an experiment. S23 reached the installer progress bar earlier (ledger 317, line 2587: user report, photo not seen) so "information loading" can pass in our emulator |

The Recovery "install information loading" step is exactly what the restore route avoids: no guest network, no installer GUI, no guest-side download or processing. Is there an implemented route in our tree that avoids it? **Yes, the restore route** (same engine family as upstream).
Its state on Android: restore completes; the first boot of the restored disk has not reached the desktop in any recorded run. Runs stop at the time limit with the Apple logo and progress bar (ledger 1471, 1822, 1914) or draw Setup Assistant's first screen with tearing and then black (ledger 2381). That is a separate open problem (GPU/display), not the install stall, and it is why the project fell back to Recovery reinstall. The post-restore reboot hand-off (service-owned restart) is host-tested only (`docs/audit/INSTALL_REBOOT_PATH.md`).

Verdict: **differs**. The restore route is the upstream-equivalent; the Recovery route is ours alone and adds a guest-side network and installer to the path. Whether the restore route would hit the same black screen after its own first reboot is [N]; it is the cheapest discriminating device comparison.
Hamachi: unknown (not read).

## 5. Question 4: other guest-visible differences on the Recovery install path

Each row is a difference from upstream's behaviour; none is shown to cause the stall.

| Item | Ours | Upstream | Note |
|---|---|---|---|
| Guest RAM | Fixed 2048 MiB, not selectable (`android/app/src/g7exec/java/dev/muns/hengeprobe/G7CloneBoot.java:51, :815`; runner accepts up to 4096, `host/ui_runner_vm_clone.c:154`) | Suggested 4 GB or more by device RAM; "macOS has little room under 4 GB, so it can be very slow" (`ios/Henge/Hardware.swift:38-52`); restore VM at least 2 GB, at most 4 GB | The 393-440 s window before the black screen is CPU heavy (ledger 3450). [I] memory pressure is a candidate; [N] no evidence. Cheapest A/B: 4096 MiB. Needs a code change to expose, so not done here. |
| Machine identity | Serial `1234`, one fixed MAC `02:48:56:4d:00:01`, same for every guest (`devices/cfg.c:109`; `host/vm.c:925`) | Since 2026-12-11 (`262e5ba2e7e6886f6dbdd17d2ea8ba347583e4d7`): serial, board serial, UUID, model and MAC derived from the ECID for non-installer boots; the installer boot keeps the stock identity | Apple servers read these (upstream commit text). The Recovery installer is a non-installer boot, so it differs from the newest upstream. [N] whether Apple's install-information service cares. Same as the older upstream (`7b557301`). |
| Display events | VBL bit off by default; swap and mode bits sent | Same default, experiment `HV_PVG_VBLANK` | Same. |
| Display sleep op `0x09` | Dropped | Dropped | Same; see section 3. |
| Recovery selection | NVRAM variables edited by the app; persist | None (no Recovery in the flow) | After an install the persisted variables could send the next reboot back to Recovery. [I] not shown; not reached yet (ledger 458, line 3429: first installer reboot unproven). |
| Pointer and keyboard | Input injection ends at "continue" (~222 s); no activity afterwards | Upstream nudges the pointer after resume to defeat idle | Fits section 3. |
| Virtqueue/blk settings | Duplicate-head skip after 1 s (`devices/virtio.c:216-230`, `devices/virtio.h:15`; ours only). Queue size and per-request segment limit not compared [N] | `518738e` (1024-entry queues), `bb7f4c4` (8 segments per request) | No sign of an effect in the 02:45 run; not examined further (no audit by instruction). |
| Time source for TLS | PL031 = host wall time plus offset (`devices/pl031.c`, zero diff with upstream) | Same | The download of 12.7 MB completed (ledger 3450), so TLS and clock were good enough then. |

## 6. What needs a device run

1. Touch or key input after the screen goes black, with the time to recovery noted (ledger 462's proposal). Separates idle display sleep from a rendering stop. Also read the existing log for `op09_events` and any `unknown opcode` near 403-441 s (no new capture).
2. Same device, restore route end to end, then normal boot: does the restored disk go black at a similar time, and does it survive past 441 s? Separates the install stall from the display problem.
3. Optional A/B, needs a deliberate change: Recovery run with 4096 MiB RAM.
4. Optional keepalive A/B: a pointer nudge every minute during "loading". Only to learn whether idle is the cause, not as a fix.

## 7. Not proven

- Black screen cause: none of the four items is shown to cause it.
- Hamachi: not read (blocked pages); no Hamachi claim is made.
- Clock: equality with upstream is by source and commit reading; no runtime check on arm64 here.
- 02:45 raw log was not available in this session; every run fact above is quoted from the ledger.

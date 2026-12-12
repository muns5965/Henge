# Install path after the Recovery installer screen: reboot / restart review (source only)

Scope: what has to work between "the installer runs" and "the VM boots the installed volume". Source review plus the existing
install-path docs; no device data past the installer screen exists (the longest run reached it at about 222 s and ended at its
time limit or by the user). Nothing below was run on a device.

## What exists (checked in source)

| Step | Where | State |
|---|---|---|
| Guest asks for a reset: PSCI SYSTEM_RESET halts the machine, the call, cpu, pc, lr and stack are recorded | `core/exception.c` psci(), `host/ui_runner_vm_clone.c` stop loop (`stop_kind=guest-initiated`) | implemented |
| The runner quiesces CPU threads and disk workers, then flushes disk and aux; exit code 0 on a confirmed stop | `host/ui_runner_vm_clone.c` end of main, `vm.c` | implemented |
| The VERDICT line carries `outcome=restart` only for a confirmed SYSTEM_RESET without guest panic; SYSTEM_OFF is `shutdown` | `hv_run_outcome`, VERDICT printf | implemented, covered by `tests/test_gpu_exec_verdict.py` |
| The app starts the same clone again: policy allows it only for a structured `restart` verdict, confirmed stop, flush ok, quiesced=1, not cancelled; at most 3 restarts in 10 minutes with 2 s / 8 s / 30 s waits | `G7RestartPolicy`, `G7RestartPolicyTest` | implemented |
| The restart reuses the clone, the USB mode and the time limit; the recovery-mode NVRAM write is NOT repeated | restart owner in the run service (since the change below; before it, the main activity) | implemented |
| Disk, aux (both NVRAM banks), ECID and ROM stay the same across runs; the host has no boot-target selection of its own (iBoot / LocalPolicy / APFS decide) | `docs/research/g7-net-install-path-2026-12-09.md` section 5 | by design |
| Start-time free-space check | `G7Storage.enoughFor` (minimum free bytes) | implemented (no check while running; a full disk shows as counted write failures) |

## Gaps found

1. **The restart decision lives in the main activity, not in the foreground service.** `cbootPoll()` reads the finished run's
   verdict, asks the policy and posts `restartCloneBoot` on the activity's handler. `restartClone`, `restartUsb`, `restartSeconds`
   are activity fields. Consequences:
   - If the activity is destroyed while the install runs (the person swipes the app away or backs out; rotation is handled by
     `configChanges`), nothing is left to read the verdict. After the guest's reboot request the run just ends; the service stops when
     idle. The install is not lost (disk and aux were flushed) but it does not continue by itself.
   - After the process dies and the person comes back, `restartClone` is gone, so even a finished `restart` verdict is not acted on.
   - Evidence: source only. No device run has shown this; no run has yet reached a guest reboot after the installer screen.
2. **Reset loop guard is time-based only (3 in 10 minutes).** A real install reboots a few times, far apart, so it fits; a
   reboot loop of a broken install is stopped after 3. No change needed, listed so the limit is known.
3. **No evidence yet that the first installer reboot works end to end.** Runs that ended in SYSTEM_RESET so far were early
   kernel panics (ledger entries around 166-170, 2429b9a builds), which exercised the restart path with the activity alive. Whether
   the installer's own reboot, the aux NVRAM it writes and the following boot of the installed volume work is unproven.
4. **Not verified: the non-COW (raw install disk) flush at the very end of an install** (`docs/research/g7-net-install-path-2026-12-09.md`
   section 5, marked unconfirmed). The runner flushes disk and aux after a confirmed stop; no device log of that for a long install exists.

No product code was changed: gap 1 needs a design decision, the others need device data.

## Decision needed for gap 1 (options)

- **A. Leave as is** and document that the app must stay open during the install. Cheapest; the install can be resumed by hand
  with "NVRAM as is".
- **B. Move the restart decision into the foreground service.** The service already outlives the activity and holds the wake lock. It
  would keep the clone, USB mode and time limit, run the policy, wait the backoff and call the same start path the activity uses (same
  gates: validate, isolation, ROM/ECID). Needs the start path to be callable without activity state (native/external dirs, runner
  status); a moderate change with a Java-only host test of the decision plus an unchanged policy test.
- **C. Persist a small "restart pending" record** (clone, usb mode, limit, count) in the app's files and let either the service or the
  activity pick it up on start. Survives process death, largest change.

Recommendation (applied, see Status): B, because it removes the dependency on the screen being open without adding persisted state.

## What the next device run should show (no new code)

Install with the macOS install preset and the app kept open. Record: the last `ui_runner_vm_clone VERDICT` line of each run
(`stop_kind`, `outcome`, `psci`, `quiesced`, `disk_flush`), whether "자동 재시작" appears in the status, and the first screen
after the restart.

## Status of option B (service-owned restart) — implemented, host-tested, NOT device-tested

What changed in the product: the restart decision and the start of the new runner moved out of the screen into a controller that the
foreground service drives (about once a second while a restart is possible). The screen registers the person's start options (clone, USB
mode, run-time limit) and a stop request, and only reads the controller's state to show "restart waiting".

Kept exactly: the policy class is unchanged (structured verdict with outcome=restart, confirmed stop, disk flush ok, quiesced; never after a
cancel or a guest panic; 3 per 10 minutes; waits 2 / 8 / 30 s; a person's own start resets it). The new runner is started through the same
start gates as a person's start, with the options captured at that start, and only after the previous runner has finished (process gone, log
closed). Each finished run is decided once. A person's stop (screen or notification) cancels a waiting restart. The service counts a waiting
restart as a live run: it does not stop itself and keeps the wake lock. If the controller's start is refused by the gates, the restart ends
and the message says why.

Host tests (fake runs, clock, timer, starter, no screen object at all): restart with the screen absent at the verdict; repeated ticks decide one
run once; stale timers ignored; cancel during the wait; flush failure / guest panic / not quiesced / shutdown / host stop / cancelled / no
verdict never restart; limit and waits; options identical on every restart; start waits for the previous runner and gives up if it never ends;
a refused start settles; the service stop and lock rules with a waiting restart. A source rule keeps the decision and the restart start out of
the screen (it fails on the previous screen code).

Still not covered: (1) death of the app process (force stop, system kill): nothing is persisted, so nothing restarts; that is option C and is
not implemented. (2) The Android classes (service, screen) are compiled and exercised only by the APK build and a device; the host tests cover
the controller and the stop policy, not the real service timing, the notification, or the screen showing the waiting state after a rotation.
(3) The gaps listed above that are about the guest (first installer reboot, boot of the installed volume, final flush, disk full) are unchanged
and unproven.

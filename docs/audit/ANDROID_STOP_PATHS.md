# Android: how a running VM is stopped (code reading, not device-tested)

| Trigger | What reaches the runner | Reaches quiesce (disk flush, net detach, PVG stop)? | Evidence |
|---|---|---|---|
| Stop button (clone boot) | "quit" line on the runner's stdin; after the app's wait, `Process.destroy()` (SIGTERM) | yes: loop ends, `hv_vm_stop`, CPU 0 runs `hv_vm_quiesce` then the flush, then the exit callback | `G7CloneBoot.Run.cancel`, `ui_runner_vm_clone.c` input loop and stop section, `vm.c` `hv_vm_quiesce` before `exit_cb` |
| SIGTERM / SIGINT to the runner | handler stores one atomic int (async-signal-safe); the main loop polls at most 10 ms and checks it first | yes, same stop path as above | `on_signal`, `sigaction` in `ui_runner_vm_clone.c` |
| App process ends, runner survives | the stdin pipe closes: `read()` returns 0 | yes ("input closed" stop) | input loop |
| Shared-file "app closed" flag | checked each loop turn | yes | `hv_shm_app_closed` (set by the viewer's JNI close) |
| Guest SYSTEM_OFF / RESET | engine exit callback | yes | loop |
| Task removed from recents, service destroyed, activity destroyed | nothing is sent: the run belongs to a foreground service and goes on | not applicable (the VM keeps running) | `G7RunService.onTaskRemoved/onDestroy` only log and release the wake lock |
| Package force-stop, low-memory kill of every process, device reboot | SIGKILL: nothing can run | no | cannot be handled in code |

Findings
- No path sends SIGKILL without a grace period for the clone-boot runner; `destroy()` is SIGTERM and the runner handles it.
- Defect (timing, not proven on a device): the runner waits only `--stop-wait-ms 5000` (its default) for the machine to stop. The stop includes the engine's bounded joins (5 s each) and the final disk flush, which run before the exit callback. A slow flush could therefore be cut off by the runner ending the process ("STOP NOT CONFIRMED"). The app now passes `--stop-wait-ms 20000`, and its own wait before SIGTERM is 25 s (was 15 s), so SIGTERM is only for a runner that is really stuck.
- Not changed: no SIGKILL escalation after SIGTERM (a hung runner stays until the user force-stops the app), no pause/continue, no same-process VM re-creation.

Unverified on a device: whether a real flush takes longer than 5 s, and whether the runner is signalled or just left when the app is swiped away on a given Android build.

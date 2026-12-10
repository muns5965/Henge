# Android run service: lifecycle audit (code reading, no device)

Policy kept: the VM keeps running when the app goes to the background, the screen goes off or the task is removed from the recent list
(foreground service). A stop request uses the existing graceful path: "quit" on the runner's input, SIGTERM after the app's wait
(25 s; the runner's own stop wait is 20 s). No auto-pause, no same-process VM re-creation, no save/restore.

| # | Item | Evidence | Real gap? | Change |
|---|---|---|---|---|
| 1 | Notification while a runner exists, Stop action | service: foreground notification with a content tap only, no action | yes (no Stop button) | Stop action -> same graceful cancel as the screen's stop button (clone boot: quit, then SIGTERM; restore: its own cancel) |
| 2a | Wake lock released when the runner exits | the lock was held until the service ended, up to 10 min after the last run | small (bounded, not a leak) | released 60 s after the last run ended (longer than the longest automatic-restart wait of 30 s); taken again at the next start or live poll |
| 2b | Service destroyed while a runner lives | nothing in the app does this (stopSelf only after 10 min without a run; stop calls only when no run is live); a system stop would | yes (would leave an unowned runner) | the clone-boot runner is asked to stop on its graceful path (no SIGKILL), the lock is kept for 30 s so the CPU stays awake for the flush, then it times out by itself |
| 3 | Reopening the app after the task was removed | the run state is process-wide static state; a recreated screen finds the run again. The runner's input is a pipe owned by the app process | partly by design | nothing changed; exact statement below |
| 4 | Restart policy | START_NOT_STICKY: a killed process has no run left to protect | no | none |

## What is and is not proven (item 3)

- While the app process lives, the run survives a swipe from the recent list only because the foreground service keeps the process. The code
  does not stop anything on task removal (it only logs now, with the live-run state, so a device log shows the outcome).
- Whether a given Android build keeps the process on a swipe is not provable from code.
- If the app process dies (system kill, force-stop), the runner's input pipe closes, the runner takes the "input closed" stop path and the VM
  stops. A new app process has no run object and cannot re-attach to a runner: it can only show the newest saved log.
  So "the VM keeps running" holds only while the app process lives.
- A pending automatic restart lives in the screen object; a screen destroyed while a restart is waiting loses it (not changed here).

## Not done on purpose
No SIGKILL step after SIGTERM, no pause, no re-attach to a runner of a dead app process, no change of the restart policy.
Unverified: device behaviour, and the Android compile (the service file was parse-checked only; the CI APK build is the first compile).

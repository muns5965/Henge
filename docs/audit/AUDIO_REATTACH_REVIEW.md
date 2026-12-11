# Sound path and reattach after the app's death (round 4 review, Agent 2)

Scope: the guest's sound (`host/audio_android.c`, `devices/virtio_snd.c`, `tests/test_audio_android.c`) and what a live run survives (run service, run screen, runner).
Not repeated: the earlier B-001..B-021 evidence. No device was used; the sandbox is x86, so the Android build is checked only by CI.

## 1. Sound: what the code does

virtio-snd keeps a 256 KiB ring (`HV_VSND_RING`). The AAudio data callback pulls from it (`hv_virtio_snd_pull`, lock free, silence on underrun). A transmit buffer goes back to the
guest only when its bytes were consumed, which paces the guest's audio clock. With no backend the CPU thread drains the ring by the wall clock (`hv_virtio_snd_poll`).
Off unless `HV_AAUDIO=1`. The host test drives the backend with a fake AAudio (parameter mapping, callback byte count, error callback only marks, restart reuse, format change, open failure).

## 2. Defects found and fixed (commits dc65daa3, 7f483353)

1. **A dead stream was never reopened and stalled the guest's audio clock.** The error callback only sets `g_dead`; the reopen happens in `start()`, which the guest calls only on a
   PCM start. While the stream was dead nobody pulled, and the wall-clock drain runs only when there is no backend (`!d->backend.start`), so the guest's transmit buffers were never
   returned for as long as the guest kept playing (a route change, an unplugged headset or a restarted audio server is the usual cause of a disconnect error). Fix: an optional
   `poll()` in the backend table, called each CPU tick while running; the AAudio backend reopens a dead stream there (at most once a second) and returns 1 meanwhile, which makes
   `hv_virtio_snd_poll` drain by the clock for that tick (the clock restarts from the current position when an outage begins). Tests: the fake-AAudio test (healthy, dead, rate
   limit, reopen, stopped stream never reopened) and a new test of `hv_virtio_snd_poll` itself (`tests/test_virtio_snd_down.c`: drain only while down, no catch-up, backend without
   `poll()` unchanged).
2. **The data callback trusted the requested layout.** It writes `frames * requested_frame_bytes`. A stream that AAudio opened with another channel count or sample format
   would be overrun. The opened stream is now queried and refused (closed, `-1`, so virtio-snd drains by the clock) on a mismatch. A different sample rate is not refused: the
   framework converts. Whether AAudio ever opens a different layout than requested was not observed; this is a guard, not a confirmed device defect.

## 3. Checked, no change

- `stop()` keeps the stream open for the next start; a format or rate change closes it first. `g_frame_bytes` is rewritten only after the old stream was closed; that `AAudioStream_close` waits for a running callback is AAudio's documented behaviour, not verified here.
- 32-bit PCM needs API 31; minSdk is 30. On API 30 the open fails and the guest is drained by the clock (same path as a refusal).
- Latency: low-latency performance mode, no buffer size or burst request. Not measured; no evidence of a problem.
- The runner never closes the stream at exit; process exit ends it.
- Counters: `underruns` counts only while running. It is not shown anywhere in the app.

## 4. Reattach after the app process dies

What exists (same process, the screen is recreated): the run lives in the static `G7CloneBoot.CURRENT` (set in `G7CloneBoot.java`, `CURRENT = run`, read by `current()`), the run screen keeps no run state
(comment above `onDestroy` in the run screen) and re-reads `current()` on creation, so a rotation or a back-and-forth finds the same runner, log and cancel. The foreground
service (`G7RunService`) keeps the process out of the cached state; `onTaskRemoved` only notes the swipe.

What is lost when the **app process** dies (killed by the system, force stop, crash):
- The runner is a child created with `ProcessBuilder` in the app process; its stdin/stdout are pipes owned by that process. Nothing can be reattached to those pipes.
- The runner treats a closed stdin as a stop (`host/ui_runner_vm_clone.c`, `read(0, ...) == 0` -> "input closed"), then ends the VM with its normal stop path (the disk flush is attempted).
  That is deliberate and also protects the disk from a second writer.
- The service returns `START_NOT_STICKY` ("a killed process has no run left to protect"), so nothing is restarted either.
- Whether the system also kills a child of a killed app (process group) was not measured here; if it does, the runner would die even without the EOF rule.

So a live VM does not survive its app; a new app process finds no run. The next start sees an ended run's files (log, shm file `g7_cloneboot.shm`, exit record).

## 5. What a real reattach would need (not implemented)

Not small, so no code. It would take all of:
1. The runner outside the app's process life: a service in its own `android:process`, which owns the child and the pipes, with the UI talking to it over a bound interface. Today
   `G7CloneBoot.Run` (Java, in the UI process) owns the process, the log writer, the status parser and the restart policy; these would move or be duplicated.
2. A control channel that survives a client: a named pipe or local socket in the app folder in place of stdin/stdout, with the runner ignoring the loss of a client (today's EOF = stop would
   have to become "client gone, keep running, stop on idle timeout") and one client at a time.
3. Frames: the shared-memory frame file already outlives a client (the runner writes it, the UI maps it), so display could reattach; input and status need item 2.
4. A policy for a run no UI claims (time limit, wake lock, notification), the stale-run recovery at app start, and the second-writer protection of the disk that EOF gives today.
5. An experiment first: kill the app process of a running clone on the device and see whether the runner lives (process group) and what the logs and exit records show.

Decision: keep as a design item, P3 (consistent with the Pause/Continue and Instant Resume deferral). It adds risk to the disk-safety rule and has no device evidence that app deaths happen
during a run (the exit-info records of earlier runs can show that; none was needed so far).

## 6. Unverified

- Everything in section 2 is host-tested only (fake AAudio, stubbed virtio plumbing); the Android build of `audio_android.c` with `-laaudio` and the two new symbols
  (`AAudioStream_getChannelCount`, `AAudioStream_getFormat`, API 26) is checked only by CI (the runner safety check allows `libaaudio.so`).
- No device run with `HV_AAUDIO=1`: whether a disconnect error occurs on the Y700 on a route change, how fast the reopen succeeds, and whether the guest behaves after it.
- Section 4's process-group statement.

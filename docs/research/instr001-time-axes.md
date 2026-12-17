# INSTR-001 / INSTR-002: which diagnostic line uses which clock

All clocks below are CLOCK_MONOTONIC underneath. The only common key is `mono_ms` (CLOCK_MONOTONIC in ms, the same number in every thread and process of the phone). Every other time is `mono_ms` minus a zero point, and the zero points differ. To join two lines, convert both to `mono_ms` with the anchor lines in the last section. Nothing here has been run on a device; the library rows are read from the library source, not verified on a device.

Switch: `G7_DIAG_VMCLK=0` removes the appended `mono_ms`, `g7-vtime`, the loop and library anchors (default ON). Per-line knobs are in `core/idlediag.h`.

| Line (prefix) | Printed by | Time field | Zero point | `mono_ms` on the line |
|---|---|---|---|---|
| `g7-mem`, `g7-mem-1s`, `g7-mem-map`, `g7-mem-pss` | runner 10 s loop (1 s for the first 30 s for `-1s`, 30 s for `-map`) | `t=<s>s` | start of the runner's main loop (`g7-clock-loop` line says its `t_ms` and `mono_ms`) | appended at the END of the line (new) |
| `g7-diag`, `g7-diag-thr`, `g7-diag-top` | same tick | `t=<s>s` | same | appended at the end (new) |
| `g7-jit`, `g7-jit-release`, `g7-lock`, `wd`, `wd-cpu`, `gfx-ch` (`age_ms` fields only) | same tick | `t=<s>s` (`gfx-ch`: none) | same | none (use the neighbouring `g7-mem` line of the same tick) |
| `g7-wfi`, `g7-pc-hist`, `g7-vtime` | same tick | `t=<s>s` | same | after `t=` (`mono_ms=<n>`) |
| `ui_runner_vm_clone INJECT:`, `INJECT-CMD:` (includes `INPUT-POS`, `INPUT-SPACE`) | runner, at the moment of the event | `t_ms` | start of the runner (`main`) | at the end: `t_ms=<n> mono_ms=<n>` (new) |
| `ui_runner_vm_clone FRAME-STAMP`, `SCREEN-HISTORY`, `BLACKWATCH`, `SCREEN-FIRST`, serial log | runner | `t_ms` | start of the runner | none; `t_ms = mono_ms - (mono_ms of g7-clock-loop - t_ms of g7-clock-loop)` |
| `hengevm: pvg-lite: cursor-fb change` | pvg-lite device, at the +0x1220 doorbell, stderr | `vbl_t=+S.Xms` | first vbl-diag note of the device (`none` before it) | `mono_ms=<n>` on every line (new) |
| `hengevm: pvg-lite: vbl-diag ...` | pvg-lite device, stderr | `t=+S.Xms` | first vbl-diag note of the device | none (the first `cursor-fb` line with a numeric `vbl_t` gives the mapping) |
| `g7-perf` csv / summary | runner (`g7perf_open` gets the loop start in CLOCK_MONOTONIC ms and the CLOCK_REALTIME ms at open) | see the csv header | the loop start | the two opening values let a row be mapped; the row columns themselves were not re-read for this table |
| `g7-fb0`, `g7-boot-fb` | engine device code, stderr | `t=<s>s` | the first scan of that probe (its own start), not the runner's | none |
| `stats <s>s: ...` (engine) | vCPU 0 thread, stderr, every `stats_interval` (10 s) | seconds | first call of the stats printer | none |
| `g7-gap`, `g7-gap-swap` (`at=+Nms`), `g7-gap-final` (`now=+Nms`), `diag cmd t=+Nms`, `g7-pvg-swap t=+Nms`, `g7-pvg-ops` | library (lagfx) | `+Nms` (`g7-gpu: t=+Ns` in seconds) | library t0 = its FIRST diagnostic observer, normally the first guest MMIO to the library device (library source: `diag_init_clock`) | none; `g7-clock-anchor` gives the first MMIO's `mono_ms` |

Notes
- `t=<s>s` of the 10 s tick is `now() - tstart` truncated to whole seconds; a line printed at a 10 s boundary can differ by up to 1 s from another line's `t_ms / 1000`.
- The g7-wfi / g7-pc-hist / g7-vtime windows cover the time since the previous 10 s tick, not a fixed 10.000 s.
- `g7-vtime`: the guest virtual counter is the host 24 MHz counter minus CNTVOFF (core/sysreg.c). The ratio shows whether that still holds on the device; it does not measure the guest's own idea of time beyond that counter.

## Anchor lines (print once)
- `g7-diag-knobs: ... mono_ms=<n>` near the start (which diagnostics are on).
- `g7-clock-loop: t=0s of the ... lines is t_ms=<a> (runner start = 0) mono_ms=<b>`: converts the 10 s lines' `t=` to `mono_ms` (`mono_ms = b + t*1000`) and the runner `t_ms` to `mono_ms` (`mono_ms = b - a + t_ms`).
- `g7-clock-anchor: first guest MMIO read|write +0x<off> to the lagfx device at mono_ms=<n>`: lagfx `+Nms` ~ `mono_ms - n` (an assumption from the library source: the library's t0 is its first diagnostic observer; the real offset can be a few ms to the length of the gap between device creation and the first access; unverified).
- First `hengevm: pvg-lite: cursor-fb change` line with `vbl_t=+X`: `vbl-diag t=+0 ~ mono_ms - X`.

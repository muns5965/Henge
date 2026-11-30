# Turnip A8xx Uber hang triage (agent C, host only; no device run)

Facts from existing logs (10 TU27/A840 runs + TU26/TU27 A725/A730): the hang exec always contains the first draw of the Uber fetch pipeline (n_bind 32); single-draw hangs also seen (1920x48, 1920x1080), and with raster order OFF (1795975331621) -> raster order is not the sole cause. Same hang class on Turnip 26 and 27, A725/A730/A840.
Host findings: bundle fs.spv passes spirv-val (1.2/1.3). All 14 OpLoopMerge in the fs are block-dispatch loops (one per function with unstructured CFG; entry function = 473-case switch, 162 calls), each guarded at 65536 iterations. No OpBranchConditional/OpSwitch operand is SSA-reachable from the 10 OpUndef (memory flow not analysed). pipeline-repro --draw of slow-build bundle pipefail_554e6075 on lavapipe with synthetic inputs COMPLETES (17.6 s total); not a reproduction (11/18 inputs synthetic). Exec-failure bundles from older builds carry the unfilled base descriptor (n_color 0, no formats): replaying them builds a different pipeline (that replay gave a spurious 120 s fence timeout). Fixed in lagfx (built descriptor kept).
Options (all default OFF, temporary diagnostics, not fixes): LAGFX_PIPELINE_CACHE=<file>; LAGFX_DISPATCH_MAX_ITERS=<1..65536>; LAGFX_SKIP_UBER=1 (skips draws of VfxXgh/A2Xghfc via the no_pipeline path; log line g7-uber-skip: draws=N pipes=M). Launcher wiring: only LAGFX_PIPELINE_CACHE is wired (checkbox); the other two are left to integration.

Minimal device tests (one 180 s VM run each, Turnip A8xx, same clone):
| # | setting | judge |
|1| baseline with this lagfx | exec-failure bundle now has desc.n_color 2 + formats; hang class unchanged |
|2| LAGFX_DISPATCH_MAX_ITERS=256 | Uber exec fence signalled, no DEVICE_LOST -> long/spinning dispatch loops; still hangs -> not iteration count (shader shape/compile) |
|3| LAGFX_SKIP_UBER=1 | g7-uber-skip draws>0, no unfinished fence/DEVICE_LOST, nonblack reaches Choose Startup Disk; DEVICE_LOST remains -> Uber not the only cause |
|4| LAGFX_VK_NO_RASTER_ORDER=1 + cap 256 | only if 2 alone still hangs |
|5| on-device pipeline-repro --draw of pipefail_554e6075 (Turnip) | completes -> hang needs real inputs; hangs -> independent of data |
|6| LAGFX_PIPELINE_CACHE on, run twice | 2nd run: no g7-pipe-slow-vk / small build_ms -> cache reused; no effect on the hang |

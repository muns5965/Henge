# g7_perf.csv / g7_perf_summary.json — contract (schema 2)

Written by the runner when started with `--perf-dir D` (the app always passes one per run: `g7_perf_<run stamp>`). Not a replacement for the log; it survives the log cap.

| Rule | Meaning |
|---|---|
| Schema | `schema` is the first CSV column and `g7_perf_summary/<n>` in the JSON. Schema 2 = the 137 schema-1 fields in their original order, then 22 GPU/write-back fields, then 32 per-vCPU fields = **191**. Only appending is allowed; `tests/test_g7_perf.c` pins the header hash (`5f8fe6a4feb0838e`) and proves schema 1 is a byte-exact prefix. An existing file with another header is moved to `g7_perf.<unix s>.old.csv`, never overwritten. |
| Units | Every field has a unit in the JSON (`ns`, `bytes`, `count`, `kb`, `ppm`). `*_ns` are nanoseconds, never ms/µs. |
| null vs 0 | Empty CSV cell / JSON `value: null` + `reason` = **not measured** (no such counter in this build, backend or mode). A real `0` = measured, nothing happened. |
| Cumulative vs interval | Cumulative counters are in `<name>`; `<name>_d` is the delta over `interval_ms` (empty for the first row, a missing read or a counter that went backwards). Throughput = `_d / interval_ms`. |
| Counter start | Per run: process counters start at runner start; GPU counters start when the library device is created and are never reset; the last (`final=1`) row carries the reading captured at library teardown. A VM restart is a new run folder. |
| Kinds | `counter` (exact count), `measured` (a time/size reading), `predicted` (model output, e.g. LAGFX_WB_DIRTY=2: the copies stay full). Saving = 1 − actual/full_equiv; a predicted saving is never shown as actual. |
| Snapshot consistency | **Approximate, not a point-in-time snapshot.** `lagfx_device_perf_snapshot` takes no lock and reads each field with one relaxed load, so two fields may come from slightly different instants (e.g. drain_ns already includes a drain whose sub-phases are not yet added; `gpu_sub_other_ns` is then left empty rather than clamped). Each field alone is monotonic. The per-vCPU counters are written only by their own thread (exact); sums over vCPUs are read one by one. |
| Overhead (host x86 measurements, not a phone) | counter update ≈ 3–5 ns; device-lock accounting ≈ +75 ns per lock/unlock pair (+ one 44 ns clock read on a contended acquire / TLBI sync); the 10 s sampler reads /proc and the snapshot once per interval on the main thread. Device overhead is unmeasured. |

## Baselines to compare (do not mix)
1. **Previous APK** (before the always-on glue changes) — the real baseline.
2. **New APK, every new option OFF** — still includes the always-on changes: glue mutex, release store of aligned 4-byte stamps, tick trylock, per-vCPU counters, lock accounting. Comparing 1 vs 2 isolates their cost.
3. **New APK, G7_LOCK_NARROW=2** (or other single option) — comparing 2 vs 3 isolates the option. Change one option at a time.

## Counter width, wraparound and conditional fields

- Cumulative counters are 64-bit unsigned (about 584 years to wrap at 1 GB/s; a 32-bit byte counter at 500 MB/s would wrap in 8.6 s, which is why
  none is used). Wraparound is NOT reconstructed.
- **Decrease policy.** A VM restart is a new runner process, so its first row has no previous sample and no interval cells (baseline). Inside one process
  nothing resets a perf counter, so a decrease between two reads is a *discontinuity*, never silently a "reset": the interval cell is empty (never an unsigned
  underflow), `g7perf_tick` counts it (`G7Perf.discont`) and logs `g7-perf: counter discontinuity ...`, and the new read becomes the baseline.
  Vectors (tests/test_g7_perf.c, section 3a): 100->150 = 50; 150->150 = 0; 150->20 = empty + discontinuity; 150->missing = empty; missing->150 = empty (baseline);
  near-max->small = empty + discontinuity; 0->0 = 0.
- This policy is for perf statistics only. GPU completion stamps and command/ring indexes have their own wrap rules in the guest protocol and are not covered here.
- 32-bit sources (if any appear later) must be widened by the producer before
  they reach the CSV; the consumer does not unwrap.
- Conditional fields: a column is valid only when its `valid` bit in the
  lagfx perf snapshot is set (GPU/write-back columns) or when the device
  exists (network, per-vCPU). Otherwise it is **null**, never 0. Cases that are
  always null today: GPU columns without lagfx, on the dynamic-rendering
  backend (framebuffer cache), and write-back row counters in modes that do
  not count rows.
- Snapshot reads are lock-free and per-field relaxed, so one row is
  approximate, not point-in-time.
- Test coverage: the decrease-policy vectors above are covered (78 checks, plain and ASan/UBSan). The no-lagfx and WB mode 1/2 valid-field cases were already covered.
  Not covered: a dedicated check that the dynamic-rendering (framebuffer-cache) fields are null, because that needs the library on that backend.

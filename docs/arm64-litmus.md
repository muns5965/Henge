# ARM64 litmus probe: memory ordering and GPU visibility of the GPU glue

Program: `tools/arm64-litmus/arm64_litmus.c` (CI builds it as `libg7arm64litmus.so`). Host test: `tools/arm64-litmus-test.sh <scratch dir>`.
It checks, in isolation and without a macOS guest, the assumptions of `devices/pvg_lagfx.c` `cb_write_memory`: bulk data with plain stores, then ONE 4-byte aligned
`__ATOMIC_RELEASE` stamp store, then `hv_dma_written()`, then an IRQ; a guest vCPU on another core polls the stamp with an acquire load and reads the data. And the GPU write-back:
Vulkan image -> `TRANSFER_WRITE` to `HOST_READ` barrier -> `vkWaitForFences` -> read of a HOST_VISIBLE|HOST_COHERENT staging buffer -> memcpy into guest RAM.

## Verification levels (kept separate on purpose)

| Level | What | Status of this probe |
|---|---|---|
| L1 | static AArch64 assembly: the release store is `stlr`, the acquire load `ldar`/`ldapr`, relaxed controls have neither | done on the host by `tools/arm64-litmus-test.sh` (and `tools/arm64-order-check.sh` for the glue file itself). NOT execution. |
| L2 | native ARM64 execution of the CPU litmus tests | needs a phone run. Nothing ran on ARM64 when this was written. |
| L3 | real Android Vulkan write-back visibility (real driver, real staging memory type) | needs a phone run. On the host only lavapipe (CPU) was exercised. |
| L4 | Henge JIT path (guest vCPU code executing through the JIT, JIT code-page invalidation) | NOT covered by this probe |
| L5 | macOS guest | NOT covered by this probe |

A PASS at L2/L3 on one phone, one run, is evidence, not proof (litmus tests only sample interleavings).

## What is reused and what is re-implemented

Reused (the real text, compiled in; the build prints `store code: REAL` / `alias code: REAL` and the JSON has `"glue":"real","alias":"real"`):
- `lagfx_ptr()` and `cb_write_memory()` are cut out of `devices/pvg_lagfx.c` unchanged by `tools/arm64-litmus/extract-glue.sh` (it fails if the release store, the memcpy path or the `hv_dma_written` call disappear from the function) and `#include`d. The probe's stores to "guest RAM" ARE the glue's stores: plain `memcpy` for the bulk write, one `__atomic_store_n(..., __ATOMIC_RELEASE)` for the 4-byte aligned stamp, `hv_wbg_write` from the real `core/hv_wbguard.h` (run with `wbg == NULL`, the default, i.e. without the frame pump's narrow path).
- `src/memory/task.c` of libapplegfx-vulkan (`lagfx_task_create`, `lagfx_task_map_host_memory`: PROT_NONE reservation, munmap hole, `mremap(old_size=0, MREMAP_FIXED)` duplicate mapping) is compiled in unchanged for the alias test: the guest-RAM memfd mapping is the writer's view, the task alias is the reader's view.

Re-implemented or stubbed (NOT the real code):
- `hv_dma_written()` is a counting stub; `hv_phys_ptr()` is a flat window over the test RAM (the real one is `core/machine.c` `hv_ram_lookup`), `HvMachine`/`HvPvgLagfx` are reduced structs, `lagfx_err_impl/lagfx_warn_impl` print to stderr.
- The guest side of the handshake: the "guest vCPU" is a pthread running `glue_poll()` (acquire load, wrap-aware `>=` predicate) and a verifier. It is native C, not JIT output.
- The classic MP/SB/LB litmus loops, the stamp wrap test and the whole GPU part (own Vulkan code, dlopen) are written for this probe; they are not Henge code.
- Without `-DLITMUS_REAL_GLUE` / `-DLITMUS_REAL_TASK` the probe falls back to its own copy of the same stores and says `REIMPLEMENTED`.

## `hv_dma_written()` from source (core/machine.c:548)

```c
void hv_dma_written(HvMachine *m, uint64_t pa, uint64_t len) {
    HvRam *r = hv_ram_lookup(m, pa);
    if (!r || !len || pa + len - r->pa > r->size) return;
    ... for each page of [pa, pa+len): if (__atomic_load_n(&r->code_pages[pg], __ATOMIC_ACQUIRE)) hv_invalidate_code(m, ...);
}
```
It only invalidates translated JIT code for pages that are marked as code pages (and kicks vCPUs through `hv_invalidate_code` when it does). It does NOT write, flush or fence guest data, and it is NOT a visibility mechanism for the guest: the acquire load inside it orders only its own read of `code_pages`. Guest-visible ordering of data against the stamp therefore comes only from the stores in `cb_write_memory`.

Why the `stlr` before it is still the correct ordering for the stamp: the guest polls the stamp cell and then reads the data. For that to be safe on arm64, every data store of the write-back must be visible before the stamp. A release store gives exactly that for all earlier stores of the writing thread (plain `memcpy` stores included); a plain store would not (arm64 may reorder store-store). `hv_dma_written()` and the IRQ come after the release and add nothing to this ordering, and they need not: they do not carry data. An open L4 question this probe cannot answer: between the stamp becoming visible and `hv_dma_written()` finishing, a guest that executes from a page holding code that was just DMA-written could run a stale translation; this concerns only code pages, not surface/command data.

## Tests and what they prove / do not prove

CPU part (default 3 s per test; `--secs N`; threads pinned with `sched_setaffinity` to a big/little pair read from `/sys/devices/system/cpu/cpuN/cpu_capacity` or max frequency, plus a same-cluster pair when it exists; reported in the output; if pinning is refused the output says so):

| Test | Kind | Meaning |
|---|---|---|
| `mp-release-acquire` | must pass | message passing with release flag / acquire load; 0 violations expected |
| `mp-relaxed` | negative control | no ordering. On arm64 violations may appear (EXPECTED-FAIL-SEEN: the test can detect). 0 on x86 TSO, and also possibly 0 on a phone (NOT-OBSERVED: then the correct-pattern PASS is weaker evidence; the summary says so) |
| `sb-seqcst-fence` / `sb-relaxed` | must pass / control | store buffering; the relaxed (0,0) is allowed on x86 and arm64 |
| `lb-acquire-release` / `lb-relaxed` | must pass / control | load buffering; relaxed (1,1) is allowed by the arm64 model but rarely seen |
| `glue-pattern-4KiB`, `-64KiB`, `-big` (16.5 MB) | must pass | the glue's real store path (memcpy then release stamp), a pinned acquire poller on another core, every word verified against the iteration number |
| `glue-pattern-64KiB-relaxed-stamp-control` | control | same with a relaxed stamp store |
| `selftest-bulk-detects-stamp-before-data` | must pass | fault injection: stamp published before the data; PASS means the verifier DID detect it (works on x86 too) |
| `alias-real-lagfx-task-64KiB`, `alias-memfd-mmap-fixed-64KiB` | must pass | writer through the guest-RAM memfd mapping, reader through the second mapping of the same pages (real task.c alias, and a hand-made MAP_FIXED alias) |
| `stamp-predicate-and-next`, `stamp-monotonic-wrap-threaded` | must pass | 32-bit stamp counter started 1000 below wrap, wrap-aware `>=`, never 0, never backwards for an acquire reader. `stamp-raw-unsigned-ge-across-wrap` is info: a plain unsigned `>=` is wrong across the wrap (harmless below 2^32 stamps) |

GPU part (Vulkan through `dlopen("libvulkan.so")`; skipped loudly when missing; the CPU part still runs): device-local buffer filled per 4 KiB page with an iteration-dependent pattern by `vkCmdFillBuffer`, copied into a device-local 512x512 RGBA8 image and from the image into a staging buffer (1 MiB), `TRANSFER_WRITE -> HOST_READ` buffer barrier, fence wait, every byte verified. The CPU first writes a sentinel into the staging memory so a stale cache line would show. The memory types are printed (coherent / cached / non-coherent); the staging type is picked as the glue does (first type in the buffer's `memoryTypeBits` with HOST_VISIBLE|HOST_COHERENT), plus a coherent+cached and a non-coherent one when they exist (non-coherent: with `vkInvalidateMappedMemoryRanges`, must pass).
- `gpu-staging-*-barrier`: must pass. `gpu-staging-*-NO-barrier` (barrier removed, expected to be allowed to fail on some GPUs) and `...NO-invalidate`: info only, never a program failure.
- `gpu-layered-*`: GPU result -> `cb_write_memory` (memcpy) into a memfd RAM -> release stamp -> reader on another core acquires through the second mapping and verifies (double-buffered, handshaked).
- `selftest-gpu-verifier-detects-missing-gpu-write`: fault injection, the GPU copy is skipped; PASS means the verifier flagged every iteration.

What it does NOT prove: that the guest's JIT-generated loads/stores have the same ordering as these C loops (L4/L5); that other cores, thermal states or driver versions behave the same; that every interleaving was tried; that a driver that passes "no barrier" is correct without one (the spec requires the barrier); anything about `HvWbGuard` with a non-NULL guard; the lock design of the glue.

## x86 results are not ARM64 results

The probe prints `THIS IS NOT AN ARM64 RUN` on x86 and the JSON has `"is_arm64":false` and `"detects_reordering":"not-applicable-x86"`. x86 TSO never reorders store-store or load-load, so the relaxed MP controls normally show 0 and the correct-pattern PASS carries no information about ARM64. Only `sb-relaxed` can show its weak outcome on x86 (store-buffer reordering exists there). Host runs prove only that the program builds, runs, verifies correctly, its self-tests detect injected faults, and (L1) the cross-compiled assembly has the right instructions.

## Running on a phone

CI (`android-g7lagfx.yml`, step "Build the ARM64 memory-order ...") ships `libg7arm64litmus.so` inside the G7 APK (link only, nothing is run on CI). No app button was added (that would touch the launcher source rules checked by `tools/check-g7exec-launcher-source.sh`). One way from a PC:

```
unzip -o <apk> lib/arm64-v8a/libg7arm64litmus.so -d x && adb push x/lib/arm64-v8a/libg7arm64litmus.so /data/local/tmp/arm64_litmus && adb shell "chmod 755 /data/local/tmp/arm64_litmus && /data/local/tmp/arm64_litmus --quick"
```
Full run (about 1 to 3 minutes): omit `--quick`. Options: `--secs N`, `--no-gpu`, `--gpu-only`, `--gpu-iters N`, `--gpu-secs N`, `--pair A,B`, `--vk-index N`, `--big-size BYTES`. The shell user may be allowed to pin threads and load `libvulkan.so`; if not, the output says so (a refused pin means weaker cross-core coverage; a missing Vulkan prints `GPU part SKIPPED`).

## Reading the result

Each test prints one line: `[STATUS] name kind=... iters= observed= violations=`. Status: `PASS` (must-pass test, 0 violations), `VIOLATION` (must-pass test failed: exit status 1), `EXPECTED-FAIL-SEEN` (a negative control or info test showed its weak outcome: the test can detect), `NOT-OBSERVED` (control showed nothing: neither a failure nor evidence), `SKIPPED` (loud, not tested), `ERROR` (test could not complete; overall becomes `PASS-WITH-GAPS`). The last line starting `LITMUS_JSON ` has the same data: `arch`, `is_arm64`, `glue`/`alias` (real or reimplemented), `hardware`, `cpus`, `pairs`, `detects_reordering` (`yes` only when an arm64 run saw the relaxed control fail), `overall` (`PASS`, `PASS-WITH-GAPS`, `VIOLATION`), `counts`, `tests[]`, `gpu` (device, api, driver, memory types, coherent/cached/non-coherent). Exit status is non-zero only for a violation in a must-pass test (including a self-test that failed to detect its injected fault).
A trustworthy phone result: `is_arm64 true`, `glue real`, all must-pass `PASS`, GPU `RAN`, and ideally `detects_reordering yes` (otherwise say that the controls did not demonstrate detection).

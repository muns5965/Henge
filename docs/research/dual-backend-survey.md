# Dual translator backend (lagfx / metal2vulkan / comparison run): change-scope survey

Status: SURVEY ONLY, nothing implemented in the product. Basis: lagfx fork at a8a6fe0 (branch fix-strip-restart), Henge at the commit that carries this file. Facts are marked **[read]** (read in the named file) or **[inferred]** (not verified). metal2vulkan was read only as allowed (README/API docs/RESOURCE-ID docs, generated SPIR-V and meta JSON of its standalone CLI).

## Two separate axes (corrected 2026-12-16 after review)

Implementation scope (what is replaced) and APK execution mode (what the user selects) are different things and are tracked separately.

| Implementation scope | Replaced part |
|---|---|
| A | shader translator only |
| B | translator + resource binding |
| C | whole Metal execution runtime (metal2vulkan-runtime) |

| APK execution mode | Meaning |
|---|---|
| existing | lagfx |
| alternative | metal2vulkan |
| comparison | run both, compare outputs |

Sections 1-4 below mostly describe scope B and the three execution modes on top of it. Scope A (translator only) is the seam in section 1 (resolver). **Scope C (whole runtime) is NOT surveyed yet**: its change set (command-stream decoding, resource/heap model, synchronisation, render path ownership) must still be read from the public runtime docs and our own lagfx/Henge files; listed as an open item, no estimate given.

## 0. Blocking facts before any design

1. **Policy/licence**: metal2vulkan is GPL-2.0-or-later OR LGPL-3.0-or-later; the standing approval only covers an isolated CLI build, same-AIR conversion tests, SPIR-V analysis, Vulkan result comparison. Linking it, copying/porting its code, or putting it in the product APK is NOT allowed. Therefore product use (direct link / inclusion in the APK) is OUTSIDE the current approval scope and is on hold until the owner decides; it has NOT been shown to be technically or licence-wise impossible (component licences, distribution terms, Android build and compatibility would be reviewed separately if the owner decides to integrate); what is possible now is the offline comparison (done for the integer kernel: `docs/metal2vulkan-vtmts-comparison.md`, harness `tools/m2v-exec`).
2. **Build**: it is a Rust workspace pinned to a nightly toolchain that this workspace cannot install; only a deviating stable build was done **[read]** (comparison doc). An Android aarch64 build was not attempted.
3. **Device features**: its modules need bufferDeviceAddress, shaderInt64, runtimeDescriptorArray with partially bound arrays, sampled/storage image array dynamic indexing (plus shaderInt8 for the lagfx module's dead member) **[read]** (harness); whether Adreno 730/840 drivers (system and Turnip) expose them is **not checked** (the lagfx exec already logs caps; a query is needed).

## 1. Where translated SPIR-V enters lagfx (the seams) [read]

| Path | Translation call | Consumption | Binding model |
|---|---|---|---|
| Compute (VTMTS) | `src/protocol/arm64_compute.c` `lagfx_a64_cmp_resolve_default` (l.226) calls `lagfx_air2spv_translate_module` (l.249), fills `lagfx_a64_cmp_kernel_t` {spv, entry, bind[], hashes} (header l.133-139); `kernel_get` (l.292) caches it; `lagfx_a64_cmp_kernel_finish` (l.272) checks bindings/features | `src/protocol/compute_exec.c` `lagfx_cx_pipe_create_ex` (l.29-84: one descriptor set layout + pipeline layout from `bind[]`, spec constants for local size), `lagfx_cx_record` (l.107-153: descriptor writes, `vkCmdPushConstants`, `vkCmdDispatch`); dispatch logic in `do_dispatch_core` (arm64_compute.c l.473) incl. threads->groups (`lagfx_cx_threads_to_groups`, compute_exec.c l.158) | set 0, binding = Metal slot order (tex, simg, buffers, sampler), storage buffers via descriptors |
| Compute resolver hook | `lagfx_a64_cmp_resolver_t` (arm64_compute.h l.140): a seam already exists (tests inject their own resolver) | same | same |
| Tile compute (imageblock) | `src/protocol/arm64_tile.c` l.175 and l.364 | `arm64_tile.c` l.238-240 (layouts), l.397 (`vkCreateComputePipelines`), l.569 (descriptor update) | own layout |
| Render (vertex/fragment) | `src/protocol/arm64_pipeline.c` l.596, l.715 (`lagfx_air2spv_translate_module_ex`) | `arm64_exec_run.c` l.1721 (pipeline layout), l.1495 (descriptor update), l.2430 (push constants for the imageblock path) | per-pipeline layouts built from lagfx binding allocation (`src/air2spv/binding_alloc.c`) |

## 2. What each mode needs to change

| Item | A | B (per kernel) | C (compare) |
|---|---|---|---|
| Translator entry | unchanged | a second resolver returning a kernel tagged `abi = identity` (SPIR-V + the push/array layout from its meta JSON) | both resolvers run for the same `(lib, function)`; two kernel objects per dispatch |
| `lagfx_a64_cmp_kernel_t` | unchanged | new fields: `abi`, push-block size/placement, spec-constant ids (it uses 0..2 and 5..7 + MultiRegion/DeepThreadgroup), no `bind[]` for buffers/images | both kinds stored, one marked "display", one "shadow" |
| `compute_exec.c` | unchanged | a second pipeline-create path (set 0 empty + set 1 arrays, 96-byte push range) and a record path that pushes: dispatch region, buffer slot bases `address - 2^31`, texture IDs, integer-channel word, tail word (layout in `docs/metal2vulkan-vtmts-comparison.md`) | record twice into one command buffer with separate output images |
| Resources (`arm64_resources.c`) | unchanged | buffers need device addresses (alloc flag + usage bit on every guest buffer mirror), images need a **resource-ID table**: stable element index per texture in two global image arrays (set 1), written when the texture is made; lagfx has no such table today **[read: images are bound per dispatch]** | additionally a second destination image per mapped surface, or readback + compare |
| Feature gating (`vk` caps) | unchanged | require BDA/Int64/runtime arrays; refuse (skip_tex-style counter) where absent | same, shadow disabled where absent |
| Outputs / write-back | unchanged | same mapped-view copy-out path | comparison = copy both outputs to host, word compare, counters + first diff logged; display takes lagfx unless configured |
| Capture/diagnostics | existing ccap | add `abi`/backend id to `cap_cdisp` | add diff records |
| Selection | none | env/app checkbox per kernel hash (e.g. `LAGFX_COMPUTE_BACKEND=m2v:<lib_hash>`) | `...=compare` |
| Henge side | none | the app already passes env flags to the clone (G7CloneBoot checkboxes) so a selector is a UI + env change; the BIG change is the build: Rust aarch64-android cross build of the converter library into the APK, workflow changes in `.github/workflows/android-g7lagfx.yml`, licence handling for a GPL/LGPL component inside a GPL-2.0-or-later app **[inferred, needs a legal/owner decision]** | same |
| Render path | unchanged | much larger: stage-in/attributes, render-target outputs, descriptor/argument-buffer conventions, pipeline state; not surveyed in detail **[not read]** | not recommended before compute is proven |

## 3. Effort and risk (rough, **[inferred]**)

- Offline comparison only (no product change): done for the integer kernel; extending to the YCbCr kernel (half-float math, samplers) is a small harness extension. Value: detects translator defects like the integer read bug; cost low.
- B for compute in the product: resolver + pipeline-create/record path + resource-ID table + BDA on all mirrors: a few thousand lines across `arm64_compute.c`, `compute_exec.c`, `arm64_resources.c`; plus build integration and licence decision. Risk: Adreno feature support, extra driver compile paths (the A2Xghfc -13 history shows device-only compile failures).
- C: B plus doubled execution; only meaningful as a diagnostic mode (default OFF).

## 4. Recommendation (not a decision)

Keep A as the only product backend. Use the offline harness as a translator oracle (same AIR, same inputs, compare words) for the kernels that matter (integer consumer done; YCbCr kernel next). Do not start B/C product work until (i) the S26 capture shows whether the integer-read fix explains the green L, (ii) the owner decides the licence question, (iii) a device feature query shows BDA/runtime arrays on Adreno.

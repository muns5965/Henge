# Comparison study: public Adreno reports of tiann/iDroid vs what lagfx already does (Adreno 730 / 840)

Date 2026-12-13. Docs only. No diagnostics, no captures, no product change, no device. lagfx source read-only at `/home/claude/muns5965/libapplegfx-vulkan` (HEAD 31debbb). Henge base dd4c956a.
Equivalence criterion: final behaviour versus original Henge Metal, not code identity. Nothing here is claimed to fix, or to explain, the black screen.

## 0. Result in one paragraph
**Every iDroid page was unreachable in this session** (section 1). The planner-relayed claims therefore stay **unverified**: this document cannot say what the pages actually say. What it can do, from lagfx source and the device evidence already stored in the repos, is state per claimed failure whether lagfx would be exposed to the same condition, so the lead can compare against the pages later. No host-reproducible gap was found.

## 1. [page-says] URLs requested and outcome
No page text was read. Each fetch returned a permission/provenance block ("nobody answered this permission request"). Per the task rules the block was not worked around (no mirror, no cache, no search-engine snippet, no other client) and the calls were not retried.

| URL | Outcome |
|---|---|
| https://github.com/tiann/iDroid (README) | NOT READ (blocked) |
| https://github.com/tiann/iDroid/tree/main/gpu (README.md text only) | NOT READ (blocked) |
| https://github.com/tiann/iDroid/issues/2 | NOT READ (blocked) |
| https://github.com/tiann/iDroid/issues/219 | NOT READ (blocked) |
| https://github.com/tiann/iDroid/discussions/517 | NOT READ (blocked) |

URLs actually read: **none**. No iDroid, Reims-vGPU, Hamachi or apple-silicon-anyos code or patch file was opened.

Planner-relayed claims (all **unverified**, listed only so section 3 has something to compare to):
- C1: Adreno 840, framebuffer fetch failure in a Core Animation shader named `luma_boost_lph`, followed by a graphics-service stop.
- C2: Adreno 740 runtime refusal for missing `shaderInt64`, `shaderOutputLayer`, `shaderOutputViewportIndex` and time-related extensions.
- C3: a GPU support table in discussion #517.
If the lead gets the page text (the user can paste it), sections 3 and 4 should be re-read against it; the lagfx side below does not depend on it.

## 2. [lagfx-code-says] What lagfx requires, gates or emulates (read from source and docs)
Sources: `docs/g7-adreno7xx-compat.md` sections 1, 2, 4; `docs/s8-compat-matrix.md`; `src/vulkan/instance.c`, `caps.h`, `render_pass.c`, `devinfo.c`; `src/air2spv/spv_builder.h`, `translate*.c`; `docs/air-translation-matrix.md`; `docs/agx-tag-correspondence.md` (row 118); `docs/shader-open-items-2026-12.md`; Henge `docs/research/s8-y700-compat.md`, `oss-air-builtins.md`, `census.md`, `fbfetch-vs-minus13.md`, `uber-13-host-analysis.md`, `followup-ledger.md`.

1. **Only one hard requirement.** A graphics queue plus `dynamicRendering` (core 1.3 or the KHR extension). Without dynamicRendering init is refused unless the legacy-render-pass opt-in is set (stock 730). Everything else is capability gated or optional (`docs/g7-adreno7xx-compat.md` section 1).
2. **shaderInt64**: queried; enabled only if reported (`instance.c` ~655-662, 814). Shaders that need it are refused and counted (`stub_missing_cap_int64`). An Int64 **narrowing** path exists for devices without it (index/address math as 32-bit; genuine 64-bit data and out-of-range constants are refused). Atomic64 is gated off without shaderInt64, no emulation. Same for shaderInt16/Int8/Float16 and 8/16-bit storage.
3. **Framebuffer fetch**: an input-attachment read. Dynamic backend needs dynamicRenderingLocalRead (core 1.4 or KHR ext; the code accepts the feature even when the extension list omits the name). Rasterization-order attachment access (EXT or ARM) is optional: without it overlapping primitives are split per primitive (`fbf_split_plan`). A device with dynamic rendering but **no local read** automatically selects the legacy render-pass backend with input attachments in GENERAL layout (`render_pass.c` `lagfx_vk_render_backend_select`, opt-out env). The comment there names "Adreno 740 system driver" as the motivating case; that attribution is source text only, no 740 log exists in the repos, and the path is host-verified only. Multisampled fetch is refused below the Vulkan 1.4 property. If neither works the fetch pipeline is stubbed and counted (`no_local_read`).
4. **ShaderOutputLayer / ShaderOutputViewportIndex / Layer / ViewportIndex**: **not required and not emitted.** The enum values exist in `spv_builder.h`, but no translator code declares the capability or writes the builtin; no device-feature check for shaderOutputLayer/shaderOutputViewportIndex exists in `instance.c`/`devinfo.c`. `docs/agx-tag-correspondence.md` (row 118) states the translator "never emits" a ViewportIndex output; `docs/spec-audit.md` says viewport arrays and `[[viewport_array_index]]` are not modelled. Henge `census.md` X13 lists `render_target_array_index` / `viewport_array_index` among entry attributes not handled, and `oss-air-builtins.md` proposes the mapping (Layer / ViewportIndex, needing ShaderLayer / ShaderViewportIndex on Vulkan 1.2 or the viewport-index-layer extension) as a **proposal, no Apple-compiler evidence**. So lagfx cannot refuse a device for missing these; the only exposure is the behavioural one (a guest vertex shader that does write them would have the output dropped or the shader refused, depending on the unknown-attribute path, which was not traced here).
5. **Time-related extensions**: grep of `src/` finds no use of shader-clock, calibrated-timestamps or timestamp-query extensions. CLOCK_MONOTONIC hits are host C timing only. Nothing time-related is required of the Vulkan device.
6. **Core Animation / `luma_boost_lph`**: the string does not occur in lagfx source or docs (grep). Shader names in lagfx logs are hashes (e.g. A2Xghfc family names, fs hash 378cd59c / 880f6031 / a08c83bf). No mapping from a Core Animation shader name to a lagfx PSO is recorded.

## 3. [classification] Per reported failure
Device evidence below is already in the repos (not re-fetched). Identity caveat from `g7-adreno7xx-compat.md` section 7: the 730 logs are chip id 0x7030001 with attribution NOT_RECORDED (S8 class); the Y700 attribution is likely but unproven; the 840 exports with a recorded device line are SM-S948N. Turnip logs show the same ids on a different driver, so "Adreno 730" below means stock driver, Vulkan 1.1.128, unless stated.

| # | Claim (unverified) | (a) lagfx behaviour | (b) device logs consistent? | (c) Classification |
|---|---|---|---|---|
| C1a | 840: framebuffer fetch failure in `luma_boost_lph` | Fetch needs local read; 840 stock reports dynamicRendering 1/1, local read 1/1, raster-order 1/1 (`s8-y700-compat.md` table), so lagfx takes the native path. Stock 840 fails `vkCreateGraphicsPipelines` with -13 on the large fetch fragment shader family (A2Xghfc, `followup-ledger.md` items 42-45, 103; `fbfetch-vs-minus13.md`; `uber-13-host-analysis.md`). | Same *kind* of event (driver refuses or fails a pipeline that has an input-attachment read), but no evidence ties it to the iDroid shader or shows the same cause. The A2Xghfc correlation with fetch is confounded with module size (fbfetch-vs-minus13.md). | **Gap needing device** (cause of the stock -13 is open; the iDroid report is at most one more data point on it). Not host-reproducible: -13 does not reproduce on lavapipe (9 bundles, `shader-open-items-2026-12.md` section 2). |
| C1b | graphics-service stop after the failure | lagfx logs pipeline failure and continues; on S26 Turnip A8xx 3 consecutive runs ended in VK_ERROR_DEVICE_LOST after a 26-34 s build (ledger 696-710, 761), on stock 840 DEVICE_LOST count 0 (ledger 857). No Android system-service stop is recorded in lagfx logs. | Not comparable: a host process device loss is not a system service stop. | **Not applicable** to lagfx evidence as recorded; **unknown, needs device** for any system-level effect. |
| C2a | 740: missing shaderInt64 | Gated; narrowing fallback; shaders needing real 64-bit data refused and counted. On 730 stock (shaderInt64 0/0): 19 pipeline refusals before the fix, 0 after, resolved=3 built=3 (ledger 345-349); residual Int64-narrowing refusals for out-of-range i64 constants remain. | Yes: the 730 logs are the same condition the claim describes for 740, and lagfx does not refuse at init. | **Handled differently** (gate + narrowing instead of a hard refusal), device-verified on 730 for the init/translation stage. Not verified on any 740. |
| C2b | 740: missing shaderOutputLayer / shaderOutputViewportIndex | Not required, not checked, not emitted (section 2, item 4). | No log in the repos lists these two features for any lagfx device; they cannot appear as a lagfx failure. | **Not applicable** as a startup/refusal cause; **gap needing device/AIR evidence** only as a fidelity question (does any real guest shader write a layer or viewport index?). Unproven either way; census X13 already lists it as unhandled. |
| C2c | 740: time-related extensions | Not used (section 2, item 5). | n/a | **Not applicable**. |
| C2d | 740 as a device | Only a source comment about "Adreno 740 system driver" without local read selects the legacy backend automatically. No 740 log. | n/a | **Already handled (host-verified, device-unverified)** for the missing-local-read half of the 740 story; the rest is unknown. |
| C3 | Support table in #517 | Not read. lagfx's own table is `g7-adreno7xx-compat.md` section 2 and `s8-y700-compat.md` section 1; its [U] cells (BDA, sync2, timeline on the 730 stock, demote on Turnip, 840 Turnip shaderInt64 detail) were already open. | n/a | **Unknown**: compare after the page is readable; a table cell can only fill a [U] if it names chip id, driver and API level. |

## 4. [unknown-needs-device] and open questions
- What the five pages say (all blocked). Also whether the reported 840 failure is the stock Qualcomm driver or another driver, which Android build, and whether it is a pipeline-creation failure (like lagfx's -13) or a runtime hang (like lagfx's DEVICE_LOST on Turnip A8xx).
- Whether the 840 `luma_boost_lph` shader has a lagfx counterpart. Only a mapping from guest PSO to Core Animation shader name could say; none exists in the repos.
- Whether any guest vertex shader writes a layer or viewport index (needs real AIR; `oss-air-builtins.md` item 213 already requests this).
- The first-attempt behaviour of the legacy backend with input attachments on a driver without local read (`render_pass.c`): host-verified only.
- No new device capture is proposed here (task rule).

## 5. Host-reproducible gap
**None found.** The only source-visible asymmetry (Layer / ViewportIndex never emitted, no capability or feature check) is a fidelity question that needs a real AIR fixture to turn into a fails-before/passes-after test; none is on hand (`oss-air-builtins.md`: "proposal, no Apple-compiler evidence"). No lagfx edit and no Henge product change was made.

## 5b. Corrections after planner review (ledger 481)
1. **dynamicRendering is not a global requirement.** The first item of section 3 ("only one hard requirement") is wrong as worded. The library has a legacy render-pass backend; on the stock Adreno 730 of the Y700 the device log records `backend=legacy reason=no_dynamic_rendering dynamic_rendering=0` (checked in the 12-12 run log under the uploaded export; a Recovery screen rendered with it per the planner). dynamicRendering is a requirement of the dynamic backend only.
2. **Framebuffer fetch, three separate levels:** legacy render-pass path implemented (yes); executed on Adreno 730 (yes, same log); pixel equivalence of every individual fetch operation (not verified). "Host-verified only" in section 3 refers to the first attempt of one sub-case and must not be read as the state of the whole path.
3. **shaderInt64:** narrowing is acceptable only for address arithmetic proven to fit; general 64-bit integer arithmetic needs a meaning-preserving translation; constants beyond 32 bits are never narrowed arbitrarily; 64-bit atomics need separate support; everything else is refused and counted. The present gate-and-refuse structure stays.
4. **Layer / viewport-index outputs:** potential fidelity gap; no implementation without evidence that a real guest shader writes them, and without checking the AIR meaning and the original Metal behaviour.
5. **A2Xghfc specialization:** the table-based key y01 has a recorded use on the Y700 (12-12 run log: `g7-spec-fs draws_with_specialized_module=84 modules_built=16 pipeline_create_failed=0 variant_reused=68`; that run predates the runtime specialization counters). The newer runtime specialization and its pixel equivalence on a GPU are still unverified. The two must not be recorded as one state.
6. **A2Xghfc vs the iDroid 840 report:** comparable only as "similar Adreno compatibility trouble". Same shader: unconfirmed. Same root cause: unconfirmed. Applicability of any iDroid fix: undetermined.
7. **Classification wording:** lagfx-side analysis complete; external iDroid comparison partial (no page was readable here).

## 6. Not claimed
- Not claimed: that any iDroid page says what the planner relayed (none was read).
- Not claimed: that any item here fixes, causes or explains the black screen.
- Not claimed: that the stock 840 -13 equals the iDroid framebuffer-fetch report.
- Not claimed: anything about Adreno 740 behaviour (no 740 device evidence exists).
- Not claimed: that Layer/ViewportIndex absence is harmless; only that lagfx does not require those features.
- Not claimed: device verification of any row; all rows marked host-verified rest on lavapipe.
- No code, patch or script from iDroid, Reims-vGPU, Hamachi or apple-silicon-anyos was read or used.

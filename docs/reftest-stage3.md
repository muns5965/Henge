# iPad Reference Test, stage 3 (Apple GPU reference batch)

App: `ios/RefTest`. Stage 3 asks the iPad's GPU a fixed list of questions about blending, sampling, clear/load/store, viewport/scissor coverage and framebuffer fetch, and exports the raw answers. Proposal and rationale: libapplegfx-vulkan `docs/metal-reference-differential-plan-2026-12.md` section 8 (approved). **Status: written but NOT compiled and NOT run anywhere.** The Swift and Metal Shading Language code can only be checked by the CI build (`build-reftest-ipa.yml`) and by a run on the device; Metal behaviour is unverified until then. Only the plain-C part is host-tested (below).

## What is in the batch (priority order)
| Test | Files | Question | Cases |
|---|---|---|---|
| T1 blend | `Stage3/S3Blend.swift`, `Shaders/s3_blend.metal.txt` | numeric result of all 15 source and 14 destination factors, 5 operations, two premultiplied-over configurations, on RGBA8, BGRA8 (7 configs) and RGBA16F (8x8 grid) | 36 + 7 + 36 |
| T2b ring replica | same | an analytic premultiplied shadow ring plus a hairline frame (synthetic, not the captured guest texture) composited ONE / ONE_MINUS_SRC_ALPHA, clamp_to_zero, nearest and linear, one quad or four bands; the control for "does an ideal composite show a black L" | 12 |
| T4 clear matrix | `Stage3/S3LoadStore.swift` | clear colours into RGBA8, BGRA8, RGBA8 sRGB, RGB10A2, RGBA16F, R8, RG8, R32Uint; clear to 0 and to 1 are the positive controls | 47 |
| T3 sampling | `Stage3/S3Sample.swift`, `s3_sample.metal.txt` | A8/R8/RG8/R16F/RGBA8 x clampToZero and three border colours x nearest/linear, 20 points; `read()`; swizzle, BGRA8 and sRGB views | 77 |
| T4 load/store | `S3LoadStore.swift`, `s3_fill.metal.txt` | clear/load/dontCare x store/dontCare over a known pattern, 4x4 block drawn | 14 |
| T2a coverage | `Stage3/S3Coverage.swift`, `s3_cover.metal.txt` | 16x16 coverage bitmaps: viewport/scissor cases, pixel-centre ties, sub-pixel edge sweeps (13 steps of 1/64 per edge) | 31 |
| T5 fb fetch | `Stage3/S3FbFetch.swift`, `s3_fbf.metal.txt` | per-pixel order of `[[color(0)]]` fetch over 64 overlapping triangles (one draw, instanced, two draws, two targets, `[[primitive_id]]`) | 6 |

The plain-C part (`Core/rt_s3.c`) holds SHA-256, half-float conversion, the manifest/hashes/capability writer, the comparison logic with tolerances and every case definition and expected value. Expected values are computed there from the public definitions (premultiplied blend equations, sRGB transfer function, IEEE half rounding, the top-left rule); they are claims under test, not measurements. T6 (bit exact FP16 / 64-bit) was optional and is NOT implemented.

## Classes and what they mean
`documented`: a rule the public documentation states (a mismatch is informative about the device, the expected value or my reading). `observed-hardware`: not fixed by the documentation (rounding at ties, linear weights, out-of-range clear values, pixel-centre ties, float blend precision, `read()` through a swizzle): the device value is recorded and compared report-only. `undefined`: DontCare content. It has no expected value, is never compared, and must never become a standard, a default or a reason to change a lagfx load-op. The manifest records per case `normative` (documented and compared), `verdict` (match, mismatch, not-compared) and for undefined cases only text observations.

## Device capability and compile settings
Every run records device name, machine identifier, OS version, all GPU family flags (apple1-9, common1-3, metal3), argument-buffer tier, 32-bit float filtering and more in `capability.json`. Shaders are compiled with `fastMathEnabled = false` and `languageVersion = 3.0`, each compile logged with the source SHA-256 (`compiles` in `manifest.json`). Stage 2 (`StockRun`) still compiles with options nil; that is unchanged and noted in the manifest. A test whose capability or pipeline is missing records `skipped: <reason>` and the run goes on. Not submitted on purpose: a scissor rectangle larger than the target, a zero-size viewport, source-alpha-saturated as a destination factor, an out-of-range layer index (possible validation aborts).
Each render is run twice; `determinism` records whether both runs were bit-identical. A progress file `henge-stage3-progress.txt` is written to the app's Documents folder after every group (visible in the Files app) in case the app is killed mid-run.

## Output
`henge-reftest3-<time>.zip` (deflated entries, expected well under 300 KB; the host simulation of the full case list gives about 94 KB) through the existing share sheet, and a copy in Documents: `stage3/manifest.json` (per case id, class, format, size, bytes per row, element type, tolerance, file, SHA-256, determinism, verdict, comparison text, note; harness meta; compile records; capability), `stage3/capability.json`, `stage3/hashes.txt` (`sha256sum -c` format), `stage3/summary.txt`, `stage3/<test>/<case>.bin` (raw readback, little endian).

## Host test
`ios/RefTest/tests/run_s3.sh <work dir>` (gcc or clang, zlib, python3): C tests under ASan/UBSan (SHA-256 vectors, every half value round-trip, comparison and tolerances including a mutation check, expected-value hand derivations, rasteriser and tie rule, manifest policy: undefined never compared, duplicate/traversal ids refused, full simulated bundle < 300 KB) and an independent python re-check (hashlib, struct half conversion, a rectangle-rule re-derivation of the coverage bitmaps, zipfile/json consistency of the manifest). It does not touch Swift or Metal. `tests/run.sh` (stage 2) is unchanged and still passes; `Core/rt_bundle.c` gained one function (`rt_zipw_add_deflated`), `Bridge.h` one include.

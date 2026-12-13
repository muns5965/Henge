# AIR compile and compare CI (December 2026)

Workflow `.github/workflows/air-compile-compare.yml`, script `tools/air-compile-compare.sh`. Counterpart in libapplegfx-vulkan: `tests/metal-ref-airref.h` and section 10 of `docs/air-translation-path-comparison-plan-2026-12.md`.
Nothing here builds, changes or ships the app; no compiled file is committed to either repository (artifacts live only in the workflow run).

## Purpose

The Apple A17 Pro reference data (`ios/RefTest` stage 3) was produced from Metal sources compiled on the device at run time. The question is what lagfx's AIR translation path makes of the AIR that Apple's compiler emits for the SAME sources. AIR can only be produced by the Apple toolchain, so the workflow compiles the sources on a macOS runner and, in the same run, hands the result to a Linux job that runs the comparison. A person who cannot download artifacts reads the whole result from the run log.

## Jobs

1. `compile` (macOS, label from input `macos_runner`, default `xcode-27`, the label that `build-reftest-ipa.yml` uses).
   * Records `sw_vers`, `xcodebuild -version`, the SDK versions, `xcrun --find metal` / `metallib`, `xcrun metal --version` (macosx and, when installed, iphoneos) in `tool-versions.txt`. If the compiler does not answer it tries `xcodebuild -downloadComponent MetalToolchain` once.
   * For each MIT-headed `ios/RefTest/App/Shaders/s3_*.metal.txt` (s3_fill, s3_cover, s3_blend, s3_sample, s3_fbf): copies it to `.metal`, requires the first line to be the MIT SPDX header and its sha256 to equal `source_sha256` in the Apple fixture manifest (taken from the pinned lagfx checkout); otherwise the file is not compiled and the row says so. The five stock shaders in the same directory carry another licence header and are never read or compiled.
   * Compiles with the options of the on-device harness (`App/Stage3/S3Harness.swift`, `library()`): `xcrun -sdk macosx metal -c -std=metal3.0 -fno-fast-math` (fast math off, language version 3.0); `s3_fbf` a second time with `-DS3F_PRIMID=1` (the only macro the harness sets) as variant `s3_fbf_primid`. When the iphoneos SDK is installed the same compiles are repeated with `-mios-version-min` (input `ios_min`).
   * Per variant and SDK: `.air`, text AIR (`metal -S -emit-llvm`, `llvm-dis` as fallback), `.metallib` (`xcrun -sdk <sdk> metallib`), sha256 of each in `status.tsv` and `artifacts.sha256`, and the exit code of every step. A shader that does not compile is a result (for example an integer `[[color(n)]]` input or `[[primitive_id]]` under the macOS target), never a job failure. If `s3_fbf` fails, a clearly labelled probe copy without the `[[color(n)]]`-input functions is compiled (`probe_s3_fbf`) so the other functions still reach the comparison.
   * `air-fastmath.txt`: per file, fast-math flags on floating-point instructions, `@air.fast_*` intrinsics, `air.compile.fast_math*` metadata, and the verdict `FAST-MATH-IN-AIR`.
   * Uploads the directory as artifact `air-ref` and prints everything to the log.
2. `compare` (ubuntu-24.04, `needs: compile`). Downloads `air-ref` of the same run, clones libapplegfx-vulkan at input `lagfx_sha`, installs the dependency list of its `ci.yml`, builds only the `metal-ref-*-lavapipe` test targets and runs them against `tests/fixtures/metal-ref/a17pro-ipados27.3` with `LAGFX_AIRREF_DIR` pointing at the artifact. It prints the complete per-case table (`TABLE|column|category|case|verdict|detail` lines plus a summary line), the stand-in results of the existing tests as a separate column, the mutation (sensitivity) run, and uploads `air-compare-results`.

Columns are never merged: S = SPIR-V stand-in, H = hand-written AIR, HA = hand-written vertex + captured Apple fragment, R = Apple-compiled AIR of the real sources.

## Inputs

| input | default | meaning |
|---|---|---|
| `lagfx_sha` | placeholder of 40 zeros | libapplegfx-vulkan commit that contains `tests/metal-ref-airref.h`. MUST be set (dispatch input, or edit the default and the matching `DEFAULT_LAGFX_SHA` for push runs). The run stops early with a message while it is the placeholder. |
| `lagfx_repo` | the GitHub URL of the fork | clone URL |
| `macos_runner` | `xcode-27` | runner label of the macOS job. If that label is not available to the repository, dispatch with `macos-latest` (GitHub-hosted); its Xcode and Metal toolchain are then whatever `tool-versions.txt` records, the Metal toolchain component may have to be downloaded, and the iphoneos SDK may be missing (the iphoneos variant is then skipped and the log says so). |
| `ios_min` | `17.0` | `-mios-version-min` of the iphoneos compile |

The workflow also runs on a push that touches its own paths (workflow file, script, the `s3_*` sources) with the defaults.

## Reading the result

* `status.tsv` (macOS job log and artifact): one row per variant and SDK with the sha256 checks and exit codes.
* `TABLE|R|xlate|...`: per function, translation by lagfx and `spirv-val`; `KNOWN-GAP` rows give the first translator or validator error.
* `TABLE|R|t4loadstore|`, `t1blend|`, `t5fbfetch|`: pixel comparison with the Apple data under the manifest tolerance (documented / observed-hardware / undefined classes as in the other reference tests; undefined cases are never compared).
* Exit code 0 even with `KNOWN-GAP` rows; the test fails on a harness error, a loader failure on the repository's own Apple-produced metallibs, or when the mutation run does not fail. The environment variable `LAGFX_AIRPATH_REQUIRE=1` (not set by the workflow) turns gaps and R differences into failures.

## Not verified when this was written

No macOS tool could be run where it was written. The script was run against a stand-in `xcrun` for its control flow only; the flags, the runner label, the toolchain component and the produced AIR are verified only by the first run of the workflow.

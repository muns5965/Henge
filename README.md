# Henge — Android / ARM64

[English](README.md) · [한국어](README.ko.md) · [Upstream Henge](https://github.com/Leviidev/Henge) · [Original iOS README](https://github.com/muns5965/Henge/blob/17e9ed9de5dd2aead31468c55ad4af0cd8df7a9b/README.md)

**Development status: 2026-12-10 — experimental Android port, not a production-ready macOS emulator.**

Henge runs Apple's ARM64 macOS guest using the upstream Henge CPU/JIT/MMU and virtual devices, extended for Android. It is not a QEMU rewrite. The Android graphics backend translates guest PVG commands through [libapplegfx-vulkan](https://github.com/muns5965/libapplegfx-vulkan) to Vulkan.

## Download and source

- [Android test APK (ZIP artifact)](https://github.com/muns5965/Henge/actions/runs/48446796739/artifacts/16354383749) — Henge `edf37283`, lagfx `1fff7e3`.
- [Successful Android CI run](https://github.com/muns5965/Henge/actions/runs/48446796739) — artifact available at verification; expires January 9, 2027. GitHub sign-in may be required. Extract the APK before installing.
- [Android development branch](https://github.com/muns5965/Henge/tree/research/g7-unified) · [capture-window branch](https://github.com/muns5965/Henge/tree/research/capture-window) · [Android build workflows](https://github.com/muns5965/Henge/tree/research/g7-unified/.github/workflows).
- The default main branch retains the upstream engine baseline; Android source is on the research branches. A successful build is not a successful device test.

## Current capabilities

| Area | Status / evidence |
| --- | --- |
| ARM64 emulation | JIT/MMU, VMAPPLE devices and Android runner implemented |
| IPSW restore | Restore completion reported on S26 Ultra (clones 004/005) |
| Recovery | Guest Recovery screen and live Vulkan rendering observed; S23 Ultra installer entry reported, internet requirement unresolved |
| Normal macOS desktop | Stable normal boot and complete interactive installation not established by the current evidence |
| Graphics | PVG replay, AIR→SPIR-V, Vulkan rendering and specialized shader paths implemented; visual correctness incomplete |
| Drivers | System Vulkan and optional Mesa Turnip/libadrenotools; device-specific behavior varies |
| Storage | COW clone workflow observed; separate AUX/overlay, preserve original base |
| Input | Relative mouse, USB tablet, keyboard and live-view controls implemented; pointer accuracy and latest routing require device verification |
| Networking | libslirp/DNS path under development; Recovery/BaseSystem connectivity remains unresolved |
| Audio | Not established as working on Android |
| KVM/AVF | Research direction, not an implemented Android acceleration backend |

## Device evidence

| Device | Observed / reported | Remaining limitations |
| --- | --- | --- |
| Galaxy S26 Ultra | IPSW restore, Recovery and guest rendering | Normal desktop, pixel accuracy, latest APK unverified |
| Galaxy S23 Ultra | Recovery/installer entry reported | Installation network requirement and rendering defects |
| Lenovo Legion Y700 (TB320FC / Adreno 730) | Live graphics and 1920×1080 / 1280×720 diagnostic runs | 1920×1080 window displacement, write-back cost |
| Galaxy Tab S8 | Earlier successful runs reported | Current-build, matched-condition verification pending |

These are observations from different builds and settings, not a compatibility certification or a minimum hardware specification.

## Installation and testing

1. Download and install the Android test APK on an ARM64 Android device. Allow sufficient storage for the IPSW, VM disk and overlays; keep existing VM data.
2. In Henge JIT Probe, obtain the supported IPSW (the documented restore path uses macOS Sequoia 15.6.1).
3. Run the ROM/DFU preparation function and approve the Apple ROM download if required. Check ROM and VM ECID readiness before restoring.
4. Open the separate Henge G7 launcher and select G7-EXEC for a new restore. Review the prerequisites and consent before starting. G7-PRE is read-only and does not generate ROM/ECID.
5. After restore completion, use the supported clone boot/direct boot path. Preserve the original base and use a fresh COW clone for experiments. Do not delete or recreate existing VM data merely to diagnose an error.
6. For bug reports, include device, Android version, APK commit, Vulkan driver, resolution, options and the same-run exported ZIP. For performance measurements disable audit, replay and GPU dump; use matched settings.

[Detailed Korean restore guide](https://github.com/muns5965/Henge/blob/research/g7-unified/docs/android-g7-restore-guide-ko.md) · [Android port notes](https://github.com/muns5965/Henge/blob/research/g7-unified/docs/android-port-notes.md)

## GPU and performance status

- December 4 S26 run: 16,226 of 16,354 draws processed (99.22%); zero GPU submission failures. This is one run's draw-processing rate, not Metal compatibility or pixel correctness.
- December 10 Y700 reports: 1920×1080 window displacement reproduced; 1280×720 remained centered. Root cause not established; lowering resolution is a workaround, not a fix.
- Specialized shader variant capacity and cache handling have been extended. Qualcomm Vulkan UNKNOWN (-13), PSO mismatch and pipeline lifetime/error-consumption issues remain under investigation.
- Optional asynchronous capture, early-frame screenshots, coordinate-lite records and same-run PNG/index ZIP export are implemented; latest device behavior and overhead remain unverified.
- Write-back dirty mode 1 retained 73% of baseline copy bytes in a randomized host test (27% reduction). Default mode remains 0; device gains and safety are not established.
- Latest READBENCH measures staging/RAM copy and hash speeds (first six qualifying write-backs, audit-enabled runs only). It is diagnostic, not a performance optimization. Staging memory bottleneck remains a hypothesis; Generation/Dirty improvements are not implemented.
- Latest reported lagfx host suite: 331 passed, 22 expected failures, 6 skipped, 0 unexpected failures; Java checks passed. Latest APK has not been device-verified.

## Roadmap

| Priority | Work |
| --- | --- |
| Correctness | 1920×1080 coordinates, shader/pipeline failures, resource lifetimes, device recreation and async error propagation |
| Installation | Recovery networking, reliable normal boot and complete macOS installation |
| Performance | Write-back/readback bandwidth, safe generation-based copy elimination, device lock cost, capture and JIT overhead |
| Validation | Independent merge-key mutation tests, matched device comparisons, expected-failure classification and sanitizers |

## Architecture and provenance

`macOS guest → Henge ARM64/JIT/MMU + VMAPPLE → PVG bridge → libapplegfx-vulkan → Vulkan driver → Android display`

Henge's upstream engine and Apple Metal backend remain credited to Leviidev and contributors. Android runner/UI, input and PVG integration extend that engine; the Vulkan backend extends MattJackson/libapplegfx-vulkan. Qualcomm Vulkan is an external runtime; Mesa Turnip and libadrenotools are optional. SnapMetal, SnapAdreno, air2ir3 and HyperWin are research references, not established code dependencies. A complete file/function-level provenance audit remains outstanding.

[Development ledger (through 409)](https://github.com/muns5965/Henge/blob/edf3728316517d801747889e95e68b6173362235/docs/research/followup-ledger.md) · [Architecture](https://github.com/muns5965/Henge/blob/research/g7-unified/docs/architecture.md) · [Historical GPU coverage census](https://github.com/muns5965/libapplegfx-vulkan/blob/b081343/docs/g7-gpu-coverage-census.md)

## License

[GPL-2.0-or-later](LICENSE) — upstream Henge and contributors. External components retain their respective licenses. See [licensing notes](https://github.com/muns5965/Henge/blob/research/g7-unified/docs/licensing.md). macOS and boot ROM are Apple property and are not distributed as part of Henge. Obtain them from Apple.

Code implementation, host tests, CI, device execution and visual correctness are separate evidence levels. Both language versions should be updated together.

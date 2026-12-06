# extmem probe: how to ship it for a device run (prepared, NOT wired into the app)

Source: `tools/extmem-probe/extmem_probe.c` in libapplegfx-vulkan (branch `agent/r7-wb-lagfx`; Henge's pin in the ledger still names the older `227959c`, bump it only after that branch is merged).
It asks one driver, per physical device and as SEPARATE lines, about: extension support + `minImportedHostPointerAlignment`, importable memory types, an actual host-pointer import (4 KiB .. one 1080p RGBA16F
surface), host<->GPU coherence through the imported pointer, a memfd alias, image-format support for the HOST_ALLOCATION handle, and (Android build) an AHardwareBuffer allocation + Vulkan import.
No lagfx code, no VM, no guest, no disk image. A lavapipe run on a Linux host is NOT evidence for Adreno / Turnip (see `docs/zero-copy-feasibility.md` in the library).

## Why it is not wired into the app

Following the `libg7gpucompat.so` pattern needs (a) a CI step, (b) `libg7extmem.so` added to the OPTIONAL list of `tools/check-g7-native-manifest.sh`, (c) a Java wrapper like `G7GpuCompat.java`
(one `ProcessBuilder`) and a button. `tools/check-g7exec-launcher-source.sh` allows exactly one `ProcessBuilder` in the launcher class and bans process creation in other g7exec classes except through
the existing wrappers; a new wrapper means touching those rules and the launcher UI, which is outside this task. Delivered instead: source, the CI build snippet below and the adb command.

## CI snippet (same shape as the gpucompat step in `.github/workflows/android-g7lagfx.yml`; link only, NOT run in CI)

```yaml
      - name: Build the host-memory import probe (tools/extmem-probe of the library; no lagfx code; system driver; link only, NOT run)
        run: |
          T="$NDK_ROOT/toolchains/llvm/prebuilt/linux-x86_64/bin"
          D=android/app/src/g7exec/jniLibs/arm64-v8a
          mkdir -p "$D"
          "$T/aarch64-linux-android30-clang" -std=gnu11 -O2 -w -pie -D__ANDROID__ \
            -I"$LAGFX_DIR/tools/extmem-probe" "$LAGFX_DIR/tools/extmem-probe/extmem_probe.c" \
            -L"$VULKAN_LIBDIR" -lvulkan -landroid -o "$D/libg7extmem.so"
          "$T/llvm-readelf" -d "$D/libg7extmem.so" | grep NEEDED
```

(`-D__ANDROID__` is predefined by the NDK clang; shown only to make the intent explicit and can be dropped. `-landroid` provides `AHardwareBuffer_*`. The AHB Vulkan block of the probe has only
been syntax-checked against stub headers; expect the first NDK build to need a fix.) A Turnip variant would need the stub/jump-table treatment of `tools/gpucompat-turnip-build.sh`: not prepared.

## adb command (no APK change, no VM)

```sh
adb push libg7extmem.so /data/local/tmp/extmem_probe        # or the Linux/NDK build output
adb shell chmod 755 /data/local/tmp/extmem_probe
adb shell /data/local/tmp/extmem_probe > extmem_<device>.txt   # the loader picks the system Vulkan driver
adb shell /data/local/tmp/extmem_probe -d 1                     # a single physical device
```

Read the `extmem:` lines per question; the last line `extmem-summary:` lists the per-device verdicts. A refused import prints its VkResult and is a RESULT (exit code stays 0).

## Runner side of the write-back audit (not done: would touch the perf contract)

`lagfx_device_wb_audit_json(device, buf, cap)` (library, same branch) returns one JSON object (top 8 resources, causes, fallbacks, hash / bookkeeping cost). A runner that wants a file writes it next to the
perf files, e.g. `g7_wb_audit.json` via tmp + rename, once at stop and optionally every N seconds. It must NOT add columns to `g7_perf.csv` (191 columns, header hash): the audit is deliberately outside
that schema. `devices/pvg_lagfx.c` would declare the symbol weak like `lagfx_device_perf_snapshot` and expose a wrapper; not implemented here.

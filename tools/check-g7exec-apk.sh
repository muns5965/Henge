#!/bin/bash
# What an APK may contain of the G7 execution build. Usage: tools/check-g7exec-apk.sh general|exec|start <apk>
#   general (assembleDebug, the app everyone installs): NO libg7runner.so, no G7ExecActivity/G7ExecLauncher class.
#   exec    (assembleG7exec): libg7runner.so is there as AArch64 (READELF), G7ExecActivity and G7ExecLauncher are there; and nothing else of the restore stack's test programs is required.
set -u
M=${1:?general|exec|start}; APK=${2:?apk}; READELF=${READELF:-readelf}
[ -f "$APK" ] || { echo "FAIL no such file: $APK"; exit 1; }
fail=0; bad() { echo "FAIL $*"; fail=1; }
L=$(unzip -l "$APK" 2>/dev/null)
echo "$L" | grep -q "AndroidManifest.xml" || { echo "FAIL not an APK: $APK"; exit 1; }
has_lib=$(echo "$L" | grep -c "lib/arm64-v8a/libg7runner.so")
has_cb=$(echo "$L" | grep -c "lib/arm64-v8a/libg7cloneboot.so")
has_cw=$(echo "$L" | grep -c "lib/arm64-v8a/libg7cowtool.so")
D=$(mktemp -d); trap 'rm -rf "$D"' EXIT
unzip -q -o "$APK" 'classes*.dex' -d "$D" 2>/dev/null
has_cls=$(cat "$D"/classes*.dex 2>/dev/null | grep -a -c "G7ExecLauncher\|G7ExecActivity\|G7LogProvider\|G7Isolation")
k_off=$(cat "$D"/classes*.dex 2>/dev/null | grep -a -c "G7-BUILD-KIND:EXEC-OFF"); k_on=$(cat "$D"/classes*.dex 2>/dev/null | grep -a -c "G7-BUILD-KIND:START-ON")
case $M in
  general)
    [ "$has_lib" = 0 ] || bad "the general APK contains libg7runner.so"
    [ "$has_cb" = 0 ] || bad "the general APK contains libg7cloneboot.so"
    [ "$has_cw" = 0 ] || bad "the general APK contains libg7cowtool.so"
    [ "$has_cls" = 0 ] || bad "the general APK contains the G7 execution launcher or activity"
    [ "$k_off" = 0 ] && [ "$k_on" = 0 ] || bad "the general APK carries a G7 build-kind marker"
    ;;
  exec|start)
    if [ "$M" = exec ]; then [ "$k_off" != 0 ] && [ "$k_on" = 0 ] || bad "the execution APK must carry the EXEC-OFF marker and not the START-ON one (off=$k_off on=$k_on)"
    else [ "$k_on" != 0 ] && [ "$k_off" = 0 ] || bad "the start APK must carry the START-ON marker and not the EXEC-OFF one (off=$k_off on=$k_on)"; fi
    [ "$has_lib" = 1 ] || bad "the execution APK does not contain libg7runner.so"
    [ "$has_cls" != 0 ] || bad "the execution APK does not contain the launcher/activity"
    [ "$has_cb" = 1 ] || bad "the execution APK does not contain libg7cloneboot.so"
    [ "$has_cw" = 1 ] || bad "the execution APK does not contain libg7cowtool.so (COW clone create/reset)"
    # the pipeline repro tool is linked with libapplegfx-vulkan: only the lagfx workflow builds it (G7_REQUIRE_PIPEREPRO=1); the plain g7exec workflow has no library
    if [ "${G7_REQUIRE_PIPEREPRO:-0}" = 1 ]; then
      # the lagfx workflow builds all of these and copies them into jniLibs; a build step that silently stops copying one only shows up on a device as "not in this APK". Each must be INSIDE the APK as AArch64.
      for nl in libg7pipelinerepro.so libg7pipelinerepro_tu.so libg7extmem.so libg7arm64litmus.so; do
        if echo "$L" | grep -q "lib/arm64-v8a/$nl"; then
          unzip -q -o "$APK" "lib/arm64-v8a/$nl" -d "$D"
          "$READELF" -h "$D/lib/arm64-v8a/$nl" 2>/dev/null | grep -q "AArch64" || bad "$nl is not AArch64"
          [ "$(stat -c %s "$D/lib/arm64-v8a/$nl")" -gt 5000 ] || bad "$nl is too small to be the real program"
          echo "  in APK: $nl $(stat -c %s "$D/lib/arm64-v8a/$nl") bytes sha256=$(sha256sum "$D/lib/arm64-v8a/$nl" | cut -c1-16)"
        else bad "the execution APK does not contain $nl"; fi
      done
      # the shader-variant batch (G7VariantBatch): the asset must be in the APK and every variant's fs.spv must match manifest.tsv's SHA (the app checks again before it runs)
      if echo "$L" | grep -q "assets/pipefail_variants.zip"; then
        unzip -q -o "$APK" assets/pipefail_variants.zip -d "$D"; mkdir -p "$D/pv"; unzip -q -o "$D/assets/pipefail_variants.zip" -d "$D/pv"
        nv=0
        while IFS=$'\t' read -r id fs vs st rest; do
          [ "$id" = id ] && continue; [ -d "$D/pv/$id" ] || { bad "pipefail_variants $id: folder missing"; continue; }
          nv=$((nv + 1))
          [ "$(sha256sum "$D/pv/$id/fs.spv" | cut -c1-16)" = "$fs" ] || bad "pipefail_variants $id: fs.spv SHA differs from asset-manifest.tsv"
          [ "$(sha256sum "$D/pv/$id/vs.spv" | cut -c1-16)" = "$vs" ] || bad "pipefail_variants $id: vs.spv SHA differs from asset-manifest.tsv"
          [ "$(sha256sum "$D/pv/$id/state" | cut -c1-16)" = "$st" ] || bad "pipefail_variants $id: state SHA differs from asset-manifest.tsv"
        done < "$D/pv/asset-manifest.tsv"
        [ "$nv" -ge 30 ] || bad "pipefail_variants.zip holds only $nv variant(s) with a manifest row (expected the Tab S8 + two S26 sets)"
        echo "  in APK: assets/pipefail_variants.zip, $nv variants, fs/vs/state SHA match asset-manifest.tsv"
      else bad "the execution APK does not contain assets/pipefail_variants.zip"; fi
    fi
    # first-time setup on a device with nothing installed: the ROM extractor and the IPSW downloader must ship in the SAME APK (a missing one only shows up as "libipswdl.so is not in this APK" on a new device)
    for nl in libvmrun.so libromextract.so libipswdl.so; do
      if echo "$L" | grep -q "lib/arm64-v8a/$nl"; then
        unzip -q -o "$APK" "lib/arm64-v8a/$nl" -d "$D"
        "$READELF" -h "$D/lib/arm64-v8a/$nl" 2>/dev/null | grep -q "AArch64" || bad "$nl is not AArch64"
        [ "$(stat -c %s "$D/lib/arm64-v8a/$nl")" -gt 20000 ] || bad "$nl is too small to be the real program"
      else bad "the execution APK does not contain $nl (first-time setup needs it)"; fi
    done
    # the live screen's shared-memory reader (g7shm_jni.c): a missing library only shows up on the device as "file" instead of "shared memory" in the screen caption
    if echo "$L" | grep -q "lib/arm64-v8a/libhenge_g7shm.so"; then
      unzip -q -o "$APK" "lib/arm64-v8a/libhenge_g7shm.so" -d "$D"
      "$READELF" -h "$D/lib/arm64-v8a/libhenge_g7shm.so" 2>/dev/null | grep -q "AArch64" || bad "libhenge_g7shm.so is not AArch64"
      [ "$(stat -c %s "$D/lib/arm64-v8a/libhenge_g7shm.so")" -gt 5000 ] || bad "libhenge_g7shm.so is too small to be the real library"
      if "$READELF" -lW "$D/lib/arm64-v8a/libhenge_g7shm.so" 2>/dev/null | awk '$1=="LOAD" && ($NF!="0x4000" && $NF!="0x10000"){x=1} END{exit !x}'; then bad "libhenge_g7shm.so has a LOAD segment aligned below 16 KiB"; fi
    else bad "the execution APK does not contain libhenge_g7shm.so (live screen shared-memory reader)"; fi
    grep -a -q "usage: vmrun --rom" "$D/lib/arm64-v8a/libvmrun.so" 2>/dev/null || bad "libvmrun.so is not vmrun"
    grep -a -q "romextract: cannot read" "$D/lib/arm64-v8a/libromextract.so" 2>/dev/null || bad "libromextract.so is not the ROM extractor"
    grep -a -q "dl: RESULT" "$D/lib/arm64-v8a/libipswdl.so" 2>/dev/null || bad "libipswdl.so is not the IPSW downloader"
    if [ "$has_cb" = 1 ]; then
      unzip -q -o "$APK" lib/arm64-v8a/libg7cloneboot.so -d "$D"
      "$READELF" -h "$D/lib/arm64-v8a/libg7cloneboot.so" 2>/dev/null | grep -q "AArch64" || bad "libg7cloneboot.so is not AArch64"
      grep -a -q "ui_runner_vm_clone" "$D/lib/arm64-v8a/libg7cloneboot.so" || bad "libg7cloneboot.so is not the clone-boot runner"
      grep -a -q "g7_frame_%s_%ux%u.png" "$D/lib/arm64-v8a/libg7cloneboot.so" || bad "libg7cloneboot.so lacks the frame-file writer (boot_args / PVG surface PNGs; host/vm.c)"
    fi
    if [ "$has_cw" = 1 ]; then
      unzip -q -o "$APK" lib/arm64-v8a/libg7cowtool.so -d "$D"
      "$READELF" -h "$D/lib/arm64-v8a/libg7cowtool.so" 2>/dev/null | grep -q "AArch64" || bad "libg7cowtool.so is not AArch64"
      grep -a -q "cow_tool RESULT" "$D/lib/arm64-v8a/libg7cowtool.so" || bad "libg7cowtool.so is not the COW clone tool"
      grep -a -q "ui_runner_vm_clone" "$D/lib/arm64-v8a/libg7cowtool.so" && bad "libg7cowtool.so is the boot runner, not the COW clone tool"
    fi
    if [ "$has_lib" = 1 ]; then
      unzip -q -o "$APK" lib/arm64-v8a/libg7runner.so -d "$D"
      "$READELF" -h "$D/lib/arm64-v8a/libg7runner.so" 2>/dev/null | grep -q "AArch64" || bad "libg7runner.so is not AArch64"
      grep -a -q "G7RUN RESULT" "$D/lib/arm64-v8a/libg7runner.so" || bad "libg7runner.so is not the G7 runner"
      grep -a -q "g7-result:" "$D/lib/arm64-v8a/libg7runner.so" || bad "libg7runner.so lacks the failure-summary line (not the execution build)"
    fi
    ;;
  *) echo "usage: $0 general|exec|start <apk>"; exit 64;;
esac
[ $fail = 0 ] && echo "OK  $M APK: G7 execution build content as required"
exit $fail

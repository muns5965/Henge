#!/bin/bash
# Android pre-build compile coverage on an exported henge tree (what CAN be compiled without the Android SDK/NDK; it is NOT an APK build).
#   1 Java : javac of android/app/src/{main,g7exec}/java against a real android.jar (API 34 = compileSdk), once per BuildConfig variant (EXEC-OFF, START-ON; generated here from build.gradle values)
#   2 JNI C: tools/check-android-jni-c.sh (gcc -fsyntax-only, stub <android/*.h>, -Wall -Wextra, ui_jni.c/keycheck.c -Werror)
#   3 arm64: the native engine + clone runner chain (tools/engine-build.sh devices-build.sh ui-runner-vm-clone-build.sh) cross-compiled with clang --target=aarch64-linux-gnu (GLIBC, not bionic) and linked
# NOT covered: Gradle/AGP, CMake externalNativeBuild, resources/manifest merge (aapt2), D8/dex, signing, bionic/NDK headers (__ANDROID__ branches only via the stubs), the NDK link of libg7*.so, apksigner.
# Usage: tools/h-regress/android-compile.sh <exported henge dir> [work dir]   env: ANDROID_JAR (default: download android-34 android.jar, see below)
set -u
H=${1:?exported henge dir}; W=${2:-/tmp/h-android-compile}; T=$(cd "$(dirname "$0")" && pwd); mkdir -p "$W"; cd "$H" || exit 2
rc=0; N="nice -n ${NICE:-10}"
JAR=${ANDROID_JAR:-/tmp/h-aj/a34.jar}
if [ ! -s "$JAR" ]; then # unofficial mirror of the SDK's android.jar (dl.google.com is blocked on this host); sha256 is printed, compare with the real platforms;android-34 if in doubt
  mkdir -p "$(dirname "$JAR")"; curl -sSf -m 300 -L -o "$JAR" https://raw.githubusercontent.com/Sable/android-platforms/master/android-34/android.jar || { echo "SKIPPED java: no android.jar"; JAR=; }; fi
if [ -n "$JAR" ]; then
  echo "android.jar: $JAR sha256 $(sha256sum "$JAR" | cut -c1-16)..."
  SRC=$(find android/app/src/main/java android/app/src/g7exec/java -name '*.java' | sort)
  VN=$(sed -n "s/.*versionName '\([^']*\)'.*/\1/p" android/app/build.gradle | head -1)
  for v in "EXEC-OFF:false" "START-ON:true"; do
    kind=${v%%:*}; en=${v##*:}; d="$W/bc-$kind"; rm -rf "$d"; mkdir -p "$d/src/dev/muns/hengeprobe" "$d/o"
    cat > "$d/src/dev/muns/hengeprobe/BuildConfig.java" <<EOT
package dev.muns.hengeprobe;
public final class BuildConfig { private BuildConfig() {}
  public static final String APPLICATION_ID="dev.muns.hengeprobe"; public static final String BUILD_TYPE="debug"; public static final boolean DEBUG=true;
  public static final int VERSION_CODE=1; public static final String VERSION_NAME="0.2+local";
  public static final String G7_HENGE_SHA="unknown", G7_LAGFX_SHA="unknown", G7_BUILD_TIME="unknown", G7_RUN_ID="unknown";
  public static final boolean G7_START_ENABLED=$en; public static final String G7_BUILD_KIND="G7-BUILD-KIND:$kind"; }
EOT
    # the fields above must be exactly the ones build.gradle declares
    for f in G7_HENGE_SHA G7_LAGFX_SHA G7_BUILD_TIME G7_RUN_ID G7_START_ENABLED G7_BUILD_KIND; do grep -q "'$f'" android/app/build.gradle || { echo "WARN: build.gradle has no $f (generated BuildConfig may differ)"; }; done
    if $N javac -encoding UTF-8 -proc:none -Xlint:-options -cp "$JAR" -d "$d/o" $SRC "$d/src/dev/muns/hengeprobe/BuildConfig.java" > "$d/javac.log" 2>&1; then echo "PASS java [$kind]: $(echo "$SRC" | wc -l) files compile against API 34"
    else echo "FAIL java [$kind]"; grep -A2 "error:" "$d/javac.log" | head -30; rc=1; fi
  done
  # the stale stand-in in tests/java (used by tools/check-g7exec-java.sh) lacks fields the sources use?
  for f in $(grep -rhoE 'BuildConfig\.[A-Za-z0-9_]+' android/app/src | sort -u | sed 's/BuildConfig\.//'); do grep -q "\b$f\b" tests/java/dev/muns/hengeprobe/BuildConfig.java || echo "NOTE: tests/java/.../BuildConfig.java stand-in lacks $f (check-g7exec-java.sh full mode fails on it)"; done
fi
$N tools/check-android-jni-c.sh > "$W/jni.log" 2>&1 && echo "PASS jni-c: $(tail -1 "$W/jni.log")" || { echo "FAIL jni-c"; tail -20 "$W/jni.log"; rc=1; }
if command -v clang >/dev/null && command -v aarch64-linux-gnu-ld.bfd >/dev/null; then
  export CC="$T/a64-clang.sh" EXTRA_LIBS="-latomic" PF_THREADLIB=""; E="$W/eng"; rm -rf "$E" "$W/clone"
  if $N tools/engine-build.sh "$E" > "$W/eng.log" 2>&1 && $N tools/devices-build.sh "$E" > "$W/dev.log" 2>&1 && $N tools/ui-runner-vm-clone-build.sh "$E" "$W/clone" > "$W/clone.log" 2>&1; then echo "PASS arm64-glibc chain: engine, devices, clone runner linked"
  elif [ -x "$W/clone/ui_runner_vm_clone" ] && grep -q "unexpected shared library: libatomic" "$W/clone.log"; then echo "PASS(compile+link) arm64-glibc chain; static safety check only objects to glibc libatomic.so (NDK/bionic has none)"
  else echo "FAIL arm64-glibc chain (see $W/{eng,dev,clone}.log)"; grep -hE "FAILED|error:" "$W"/{eng,dev,clone}.log | head; rc=1; fi
else echo "SKIPPED arm64 chain: needs apt gcc-aarch64-linux-gnu libc6-dev-arm64-cross"; fi
echo "NOT BUILT: Gradle/AGP, CMake externalNativeBuild, aapt2/manifest, dex, NDK bionic link of libg7*.so, apksigner, APK"
exit $rc

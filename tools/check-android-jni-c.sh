#!/bin/bash
# Pre-APK host compile check of the Android-only C sources (android/app/src/main/cpp/*.c, the NDK/JNI code), before the NDK build.
# gcc -fsyntax-only with: the JDK's jni.h, stand-in <android/*.h> from tools/android-stubs (signatures follow the NDK), the repo's own host/ headers.
# Catches: syntax errors, undeclared names, wrong argument counts/types toward our own host/ API, -Wall/-Wextra warnings (CMake builds with -Wall -Wextra; henge_ui with -Werror), JNI misuse that the JNIEnv type shows.
# Cannot catch: wrong NDK API use beyond the stubbed signatures; the AKEYCODE_* numbers (the stub keycodes.h is generated FROM host/key_map_table.h, so the
#   _Static_assert in keycheck.c is vacuous here; the real check is the NDK build in CI); Bionic-only headers. Also checks the host/ files that have an __ANDROID__ branch with -D__ANDROID__.
# Usage: [CC=gcc] [JNI_INCLUDE=<dir with jni.h>] tools/check-android-jni-c.sh
set -u
cd "$(dirname "$0")/.."
CC=${CC:-gcc}
# the NDK clang rejects these (errors by default); gcc only warns in gnu11
STRICT="-Werror=implicit-function-declaration -Werror=incompatible-pointer-types -Werror=int-conversion -Werror=return-type"
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
mkdir -p "$W/android"
J=${JNI_INCLUDE:-}
if [ -z "$J" ]; then
  for c in "${JAVA_HOME:-/nonexistent}/include" /usr/lib/jvm/*/include; do [ -f "$c/jni.h" ] && { J=$c; break; }; done
fi
[ -n "$J" ] && [ -f "$J/jni.h" ] || { echo "FAILED: jni.h not found (set JNI_INCLUDE or JAVA_HOME)"; exit 1; }
JMD=$J/linux; [ -d "$JMD" ] || JMD=$J
{ echo "#pragma once"; sed -n 's/^KEYMAP(\([A-Z0-9_]*\), *\([0-9]*\),.*/#define \1 \2/p' host/key_map_table.h; } > "$W/android/keycodes.h"
N=$(grep -c '^#define' "$W/android/keycodes.h"); [ "$N" -gt 50 ] || { echo "FAILED: generated keycodes.h has only $N codes"; exit 1; }
INC=(-I"$W" -Itools/android-stubs -I"$J" -I"$JMD" -Ihost -Icore -Idevices -Ithird_party )
for d in third_party/*/include; do INC+=(-I"$d"); done
rc=0; n=0
for f in android/app/src/main/cpp/*.c; do
  n=$((n+1))
  # henge_ui is built with -Werror in CMake; keep the same for all files here only when the CMake target does: ui_jni.c and keycheck.c
  case $f in *ui_jni.c|*keycheck.c) E=-Werror;; *) E=;; esac
  if ! out=$($CC -std=gnu11 -DANDROID -D__ANDROID__ $STRICT -Wall -Wextra $E -fsyntax-only "${INC[@]}" "$f" 2>&1); then echo "FAILED: $f"; echo "$out" | head -30; rc=1; fi
  [ -n "$out" ] && [ $rc = 0 ] && { echo "warnings in $f:"; echo "$out" | head -10; }
done
m=0
for f in $(grep -l '__ANDROID__' host/*.c core/*.c devices/*.c 2>/dev/null | sort); do
  m=$((m+1))
  if ! out=$($CC -std=gnu11 -DANDROID -D__ANDROID__ $STRICT -Wall -Wno-unused-parameter -fsyntax-only "${INC[@]}" "$f" 2>&1); then echo "FAILED (-D__ANDROID__): $f"; echo "$out" | grep -E "error" | head -15; rc=1; fi
done
echo "check-android-jni-c: $n JNI C files, $m host/core files with an __ANDROID__ branch, $N key codes in the generated stub"
[ $rc = 0 ] && echo "ANDROID-JNI-C OK" || echo "ANDROID-JNI-C FAILED"
exit $rc

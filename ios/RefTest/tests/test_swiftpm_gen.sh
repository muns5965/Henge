#!/bin/bash
# Host test of tools/make-reftest-swiftpm.sh: every expected file exists, the C sources / headers / shaders in the package are byte-identical to ios/RefTest (no divergence),
# every Swift file equals its ios/RefTest original behind exactly one added import line, no file of ios/RefTest/App is missing, and the stage 1 files are absent.
# Usage: ios/RefTest/tests/test_swiftpm_gen.sh <work dir>
set -eu
cd "$(dirname "$0")/../../.."
W=${1:?work dir}; rm -rf "$W"; mkdir -p "$W"
P=$(tools/make-reftest-swiftpm.sh "$W")
S=ios/RefTest; fail=0
bad() { echo "FAIL $*"; fail=1; }
for f in Package.swift Sources/RefTestC/rt_bundle.c Sources/RefTestC/rt_s3.c Sources/RefTestC/include/rt_bundle.h Sources/RefTestC/include/rt_s3.h Sources/AppModule/HengeRefTestApp.swift \
         Sources/AppModule/SmokeTest.swift Sources/AppModule/ResourceURL.swift Sources/AppModule/Stage3/S3Harness.swift; do [ -f "$P/$f" ] || bad "missing $f"; done
for c in rt_bundle.c rt_s3.c; do cmp -s "$S/Core/$c" "$P/Sources/RefTestC/$c" || bad "C source $c differs from ios/RefTest/Core"; done
for h in rt_bundle.h rt_s3.h; do cmp -s "$S/Core/$h" "$P/Sources/RefTestC/include/$h" || bad "header $h differs from ios/RefTest/Core"; done
# nothing but the Core files in the C target, and every Core .c/.h is in it
[ "$(cd "$P/Sources/RefTestC" && find . -type f | sort | tr '\n' ' ')" = "./include/rt_bundle.h ./include/rt_s3.h ./rt_bundle.c ./rt_s3.c " ] || bad "unexpected file set in Sources/RefTestC"
[ "$(cd "$S/Core" && ls | tr '\n' ' ')" = "rt_bundle.c rt_bundle.h rt_s3.c rt_s3.h " ] || bad "ios/RefTest/Core gained a file the generator does not know"
n=0; sh=0
for f in $(cd "$S/App" && find . -name '*.swift' | sort); do
  [ -f "$P/Sources/AppModule/$f" ] || { bad "missing swift $f"; continue; }
  [ "$(head -1 "$P/Sources/AppModule/$f")" = "import RefTestC" ] || bad "$f: first line is not the import"
  tail -n +2 "$P/Sources/AppModule/$f" | cmp -s - "$S/App/$f" || bad "$f differs from ios/RefTest/App beyond the import line"
  n=$((n+1))
done
for f in $(cd "$S/App/Shaders" && ls s3_*); do cmp -s "$S/App/Shaders/$f" "$P/Sources/AppModule/Resources/$f" || bad "shader $f differs"; sh=$((sh+1)); done
[ "$(cd "$P/Sources/AppModule" && find . -name '*.swift' | wc -l)" -eq "$n" ] || bad "package has swift files that ios/RefTest/App has not"
[ "$sh" -eq 5 ] || bad "expected 5 s3_ shader sources, found $sh"
[ "$(ls "$P/Sources/AppModule/Resources" | wc -l)" -eq 5 ] || bad "package resources must be exactly the 5 s3_ shaders"
for k in clear color_fill blit composite_over cursor; do [ ! -e "$P/Sources/AppModule/Resources/$k.metal.txt" ] || bad "stock shader $k must not be in the package"; done
grep -q REFTEST_NO_STOCK "$P/Package.swift" || bad "Package.swift does not define REFTEST_NO_STOCK"
[ ! -e "$P/Sources/RefTestC/test_usb_stream.c" ] && [ ! -e "$P/Sources/RefTestC/virtio.c" ] || bad "stage 1 sources must not be in the package"
grep -q 'REFTEST_NO_USB' "$P/Package.swift" || bad "Package.swift does not define REFTEST_NO_USB"
grep -q 'publicHeadersPath: "include"' "$P/Package.swift" || bad "Package.swift: no publicHeadersPath"
grep -q 'linkedLibrary("z")' "$P/Package.swift" || bad "Package.swift: zlib not linked"
# the stage 3 case count of the IPA is unchanged by the package: same rt_s3.c, same Swift
[ $fail -eq 0 ] && echo "OK: swiftpm generator output complete; $n swift files, 2 C sources + 2 headers, $sh s3_ shaders (stock shaders absent) identical to ios/RefTest" || exit 1

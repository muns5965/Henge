#!/bin/bash
# Host test of tools/make-reftest-swiftpm.sh: the package is PURE SWIFT (no .c/.h file, no C target, no import of a C module, no linked library), every expected file exists, every Swift file
# is byte-identical to its ios/RefTest/App original (so the 265 case ids, inputs and result format come from the same code as the IPA), the shaders are the 6 s3_* ones, the 5 stock
# shaders and the stage 1 (USB) C part are absent, stage 2 (bundle import, PNG, pixel statistics) is compiled in, and the Swift port carries every C function that the Swift code calls.
# Usage: ios/RefTest/tests/test_swiftpm_gen.sh <work dir>
set -eu
cd "$(dirname "$0")/../../.."
W=${1:?work dir}; rm -rf "$W"; mkdir -p "$W"
P=$(tools/make-reftest-swiftpm.sh "$W")
S=ios/RefTest; fail=0
bad() { echo "FAIL $*"; fail=1; }
for f in Package.swift Sources/AppModule/HengeRefTestApp.swift Sources/AppModule/SmokeTest.swift Sources/AppModule/ResourceURL.swift Sources/AppModule/RTCoreSwift.swift Sources/AppModule/Stage3/S3Harness.swift; do [ -f "$P/$f" ] || bad "missing $f"; done
# pure Swift
[ -z "$(find "$P" \( -name '*.c' -o -name '*.h' -o -name '*.m' -o -name '*.mm' -o -name '*.cpp' -o -name '*.modulemap' \) | head -1)" ] || bad "package contains C/ObjC/C++ files or a module map"
[ ! -e "$P/Sources/RefTestC" ] || bad "Sources/RefTestC must not exist"
grep -rq 'RefTestC' "$P" && bad "something still names RefTestC"
grep -q 'linkedLibrary\|linkedFramework\|publicHeadersPath\|cSettings\|cxxSettings\|unsafeFlags' "$P/Package.swift" && bad "Package.swift names linker/C settings"
[ "$(grep -c '\.executableTarget(' "$P/Package.swift")" -eq 1 ] || bad "Package.swift must have exactly one executableTarget"
grep -q '^ *\.target(\|\.systemLibrary(\|\.binaryTarget(\|\.plugin(' "$P/Package.swift" && bad "Package.swift has a second target kind"
for d in REFTEST_SWIFTPM REFTEST_NO_USB REFTEST_NO_STOCK; do grep -q "\.define(\"$d\")" "$P/Package.swift" || bad "Package.swift does not define $d"; done
grep -q '\.define("REFTEST_NO_STAGE2")' "$P/Package.swift" && bad "Package.swift must not define REFTEST_NO_STAGE2 (stage 2 bundle import is in the package)"
n=0
for f in $(cd "$S/App" && find . -name '*.swift' | sort); do
  [ -f "$P/Sources/AppModule/$f" ] || { bad "missing swift $f"; continue; }
  cmp -s "$P/Sources/AppModule/$f" "$S/App/$f" || bad "$f differs from ios/RefTest/App"
  grep -q '^import RefTestC' "$P/Sources/AppModule/$f" && bad "$f imports RefTestC"
  n=$((n+1))
done
[ "$(cd "$P/Sources/AppModule" && find . -name '*.swift' | wc -l)" -eq "$n" ] || bad "package has swift files that ios/RefTest/App has not"
# shaders
sh=0; for f in $(cd "$S/App/Shaders" && ls s3_*); do cmp -s "$S/App/Shaders/$f" "$P/Sources/AppModule/Resources/$f" || bad "shader $f differs"; sh=$((sh+1)); done
[ "$sh" -eq 6 ] || bad "expected 6 s3_ shader sources, found $sh"
[ "$(ls "$P/Sources/AppModule/Resources" | wc -l)" -eq 6 ] || bad "package resources must be exactly the 6 s3_ shaders"
for k in clear color_fill blit composite_over cursor; do [ ! -e "$P/Sources/AppModule/Resources/$k.metal.txt" ] || bad "stock shader $k must not be in the package"; done
# every rt_* function / type the Swift code calls (outside the stage 1/2 files compiled out) has a Swift definition in the port
used=$(cd "$S/App" && cat Stage3/*.swift RunSession.swift HengeRefTestApp.swift SmokeTest.swift MetalCheck.swift ResourceURL.swift FailureImport.swift StockRun.swift | grep -o '\brt_[a-z0-9_]*(' | tr -d '(' | sort -u)
for fn in $used; do grep -q "func $fn(\|struct $fn\b" "$S/App/RTCoreSwift.swift" || bad "the Swift code calls $fn but RTCoreSwift.swift does not define it"; done
for c in RT_PART_VS_BC RT_PART_FS_BC RT_PART_VS_SPV RT_PART_FS_SPV; do grep -q "let .*$c = rt_part" "$S/App/RTCoreSwift.swift" || bad "StockRun.swift uses $c but RTCoreSwift.swift does not define it"; done
echo "calls covered by the port: $(echo $used | wc -w)"
# the IPA still gets every C function from the bridging header
grep -q 'rt_s3.h' "$S/App/Bridge.h" || bad "Bridge.h lost rt_s3.h"
[ $fail -eq 0 ] && echo "OK: swiftpm generator output is pure Swift; $n swift files identical to ios/RefTest/App, $sh s3_ shaders (stock shaders absent), Package.swift has one Swift target" || exit 1

#!/bin/bash
# Preset identity test: the preset block of the launcher source (from "final Runnable reset" to the last preset card) is copied verbatim into a
# plain-JVM harness (stand-in widgets, no Android SDK) and run; every option value each preset leaves behind is compared with presets.snapshot,
# which was captured from the source BEFORE the UI step 2 changes. Usage: tests/g7-presets/run.sh <work dir> [--write-snapshot]
set -u
cd "$(dirname "$0")/../.." || exit 1
W=${1:?work dir}; MODE=${2:-}
A=android/app/src/g7exec/java/dev/muns/hengeprobe/G7ExecActivity.java; T=tests/g7-presets
rm -rf "$W"; mkdir -p "$W/cls" || exit 1
s=$(grep -n 'final Runnable reset = () -> {' $A | head -1 | cut -d: -f1); e=$(grep -n 'presetCard(this, presets, "GPU 진단용"' $A | head -1 | cut -d: -f1)
if [ -z "$s" ] || [ -z "$e" ] || [ "$e" -le "$s" ] || [ $((e - s)) -gt 80 ]; then echo "FAIL preset-identity: preset block markers not found in the launcher source"; exit 1; fi
sed -n "${s},${e}p" $A > "$W/region.txt"
grep -E '^\s*(private )?static int (indexOfSeconds|jitIndexFor)\(' $A > "$W/helpers.txt"
[ "$(wc -l < "$W/helpers.txt")" = 2 ] || { echo "FAIL preset-identity: helper methods not found"; exit 1; }
n=$(grep -c 'presetCard(this, presets, ' "$W/region.txt")
awk -v R="$W/region.txt" -v H="$W/helpers.txt" '/^\/\/@@HELPERS@@/{while((getline l < H)>0)print l; next} /^\/\/@@REGION@@/{while((getline l < R)>0)print l; next} {print}' $T/PresetHarness.template > "$W/PresetHarness.java"
X=android/app/src/g7exec/java/dev/muns/hengeprobe; J=android/app/src/main/java/dev/muns/hengeprobe
javac -encoding UTF-8 -sourcepath "$T/stub" -d "$W/cls" "$W/PresetHarness.java" $T/G7BootDialogUi.java $X/G7CloneBoot.java $X/G7ExecLauncher.java $X/G7Isolation.java $X/G7Storage.java $X/G7Clone.java $X/G7CloneProgress.java $X/G7FrameFile.java $X/G7ExecDumpExport.java $X/G7BootStage.java $X/G7CloneMonitor.java $X/G7RunVerdict.java $X/G7RestartPolicy.java $X/G7InputMap.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/dev/muns/hengeprobe/BuildConfig.java -sourcepath "$T/stub:android/app/src/g7exec/java" 2> "$W/javac.log" || { echo "FAIL preset-identity: javac"; head -20 "$W/javac.log"; exit 1; }
java -Dfile.encoding=UTF-8 -Dstdout.encoding=UTF-8 -cp "$W/cls" dev.muns.hengeprobe.PresetHarness > "$W/now.txt" 2> "$W/err.txt" || { echo "FAIL preset-identity: harness run"; head -5 "$W/err.txt"; exit 1; }
if [ "$MODE" = "--write-snapshot" ]; then cp "$W/now.txt" $T/presets.snapshot; echo "snapshot written: $(wc -l < $T/presets.snapshot) lines"; exit 0; fi
fail=0
[ "$n" = 5 ] || { echo "FAIL preset-identity: expected 5 preset cards in the block, found $n"; fail=1; }
[ "$(wc -l < "$W/now.txt")" = 10 ] || { echo "FAIL preset-identity: expected 10 result lines (5 presets x 2 starts)"; fail=1; }
while IFS= read -r line; do
  grep -qxF -- "$line" $T/presets.snapshot && echo "PASS preset-identity:$(echo "$line" | cut -d'|' -f1,2)" || { echo "FAIL preset-identity: differs from snapshot: $(echo "$line" | cut -d'|' -f1,2)"; fail=1; }
done < "$W/now.txt"
[ "$(wc -l < $T/presets.snapshot)" = "$(wc -l < "$W/now.txt")" ] || { echo "FAIL preset-identity: snapshot line count differs"; fail=1; }
[ $fail = 0 ] && echo "ALL PASS preset-identity (5 presets x 2 starting states equal the pre-change snapshot)"
exit $fail

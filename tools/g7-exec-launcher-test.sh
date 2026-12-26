#!/bin/bash
# The app side of the G7 execution build (android/app/src/g7exec/.../G7ExecLauncher.java) on a plain JVM with fake processes: nothing is started, nothing real is touched. Usage: tools/g7-exec-launcher-test.sh <build dir>
set -u
cd "$(dirname "$0")/.."
OUT=${1:?build dir}
# Private work area: every class dir and every JVM temp dir of THIS invocation lives under one fresh mktemp dir (unique per invocation, removed at exit), so concurrent runs and unrelated cleanups of /tmp/clone* cannot touch it. $OUT only receives the logs.
W=$(mktemp -d "${TMPDIR:-/tmp}/g7elt.XXXXXX") || { echo "FAILED mktemp"; exit 1; }
trap 'rm -rf "$W"' EXIT
mkdir -p "$W/jtmp" || exit 1
LOG="$W/test-output.log"; : > "$LOG"   # copied to $OUT at the end (even $OUT being deleted meanwhile cannot hurt the run)
# every JVM gets its own java.io.tmpdir and its output is kept so the final status can see FAIL lines
jrun() { java -Djava.io.tmpdir="$W/jtmp" "$@" 2>&1 | tee -a "$LOG"; return "${PIPESTATUS[0]}"; }
J=android/app/src/main/java/dev/muns/hengeprobe; X=android/app/src/g7exec/java/dev/muns/hengeprobe
OUT_CLS="$W/main"; mkdir -p "$OUT_CLS"
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$OUT_CLS" $X/G7ExecLauncher.java $X/G7Isolation.java $X/G7Storage.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/G7ExecLauncherTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2> "$OUT_CLS/javac.log" || { echo "FAILED javac"; head -30 "$OUT_CLS/javac.log"; exit 1; }
jrun -cp "$OUT_CLS" dev.muns.hengeprobe.G7ExecLauncherTest; R1=$?

# the g7start build type: the same launcher against the switch-ON stand-in of BuildConfig; the typed approval and the preflight still refuse everything that is not complete
O2="$W/starton"; rm -rf "$O2"; mkdir -p "$O2"
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O2" $X/G7ExecLauncher.java $X/G7Isolation.java $X/G7Storage.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/G7ExecStartOnTest.java tests/java-starton/dev/muns/hengeprobe/BuildConfig.java 2> "$O2/javac.log" || { echo "FAILED javac (start-on)"; head -30 "$O2/javac.log"; exit 1; }
jrun -cp "$O2" dev.muns.hengeprobe.G7ExecStartOnTest; R2=$?

# the isolation of an existing install pair (renames only), on mock files
O3="$W/isolation"; rm -rf "$O3"; mkdir -p "$O3"
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O3" $X/G7ExecLauncher.java $X/G7Isolation.java $X/G7Storage.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/G7ExecIsolationTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2> "$O3/javac.log" || { echo "FAILED javac (isolation)"; head -30 "$O3/javac.log"; exit 1; }
jrun -cp "$O3" dev.muns.hengeprobe.G7ExecIsolationTest; R3=$?
# the network probe's app side (G7NetProbe: one program, no arguments, own log, cancel), with fake processes; G7NetState (Android classes) is compiled by the APK build only
O4="$W/netprobe"; rm -rf "$O4"; mkdir -p "$O4"
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O4" $X/G7NetProbe.java $X/G7ExecLauncher.java $X/G7Isolation.java $X/G7Storage.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/G7NetProbeTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2> "$O4/javac.log" || { echo "FAILED javac (netprobe)"; head -30 "$O4/javac.log"; exit 1; }
jrun -cp "$O4" dev.muns.hengeprobe.G7NetProbeTest; R4=$?
# the storage list and the deletion of failed install pairs (mock files only)
O5="$W/storage"; rm -rf "$O5"; mkdir -p "$O5"
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O5" $X/G7ExecLauncher.java $X/G7Isolation.java $X/G7Storage.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/G7ExecStorageTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2> "$O5/javac.log" || { echo "FAILED javac (storage)"; head -30 "$O5/javac.log"; exit 1; }
jrun -cp "$O5" dev.muns.hengeprobe.G7ExecStorageTest; R5=$?
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O5" $X/G7ExecLauncher.java $X/G7Isolation.java $X/G7Storage.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/G7DiskUsageTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2>> "$O5/javac.log" || { echo "FAILED javac (diskusage)"; head -30 "$O5/javac.log"; exit 1; }
jrun -cp "$O5" dev.muns.hengeprobe.G7DiskUsageTest || R5=1
# the exit-record formatter (pure, no Android classes)
O6="$W/exitinfo"; rm -rf "$O6"; mkdir -p "$O6"
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O6" $X/G7ExitInfo.java tests/java/G7ExitInfoTest.java 2> "$O6/javac.log" || { echo "FAILED javac (exitinfo)"; head -30 "$O6/javac.log"; exit 1; }
jrun -cp "$O6" dev.muns.hengeprobe.G7ExitInfoTest; R6=$?
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O6" $X/G7ExitTrace.java tests/java/G7ExitTraceTest.java 2>> "$O6/javac.log" || { echo "FAILED javac (exittrace)"; head -30 "$O6/javac.log"; exit 1; }
jrun -cp "$O6" dev.muns.hengeprobe.G7ExitTraceTest; R7=$?
# the sparse clone of the install pair (mock files only)
O8="$W/clone"; rm -rf "$O8"; mkdir -p "$O8"
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O8" $X/G7ExecLauncher.java $X/G7Isolation.java $X/G7Storage.java $X/G7Clone.java $X/G7CloneProgress.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/G7CloneTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2> "$O8/javac.log" || { echo "FAILED javac (clone)"; head -30 "$O8/javac.log"; exit 1; }
jrun -cp "$O8" dev.muns.hengeprobe.G7CloneTest; R8=$?
# the clone-boot launcher (fake process) and the boot-stage estimate
O9="$W/cboot"; rm -rf "$O9"; mkdir -p "$O9"
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9" $X/G7ExecLauncher.java $X/G7Isolation.java $X/G7Storage.java $X/G7Clone.java $X/G7CloneProgress.java $X/G7CloneBoot.java $X/G7FrameFile.java $X/G7ExecDumpExport.java $X/G7BootStage.java $X/G7CloneMonitor.java $X/G7RunVerdict.java $X/G7RestartPolicy.java $X/G7InputMap.java tests/java/G7InputMapTest.java tests/java/G7CloneMonitorTest.java tests/java/G7RestartPolicyTest.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/G7CloneTest.java tests/java/G7CloneBootTest.java tests/java/G7BootStageTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2> "$O9/javac.log" || { echo "FAILED javac (cloneboot)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7CloneBootTest; R9=$?
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9" $X/G7CowClone.java tests/java/G7CowCloneTest.java tests/java/G7CloneBootTest.java tests/java/G7CloneTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java 2>> "$O9/javac.log" || { echo "FAILED javac (cow clone)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7CowCloneTest || R9=1
jrun -cp "$O9" dev.muns.hengeprobe.G7BootStageTest; R10=$?
# guest RAM choice (2048 / 3072 / 4096 MiB): per-clone setting, low-memory refusal, runner argument (fake process, fake memory provider)
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9" $X/G7GuestRam.java tests/java/G7GuestRamTest.java tests/java/G7CloneBootTest.java tests/java/G7CloneTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java 2>> "$O9/javac.log" || { echo "FAILED javac (guest ram)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7GuestRamTest || R10=1
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9" $X/G7AuxCompare.java $X/G7ExecLauncher.java $X/G7Isolation.java $X/G7Storage.java $X/G7Clone.java $X/G7CloneProgress.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/G7AuxCompareTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2>> "$O9/javac.log" || { echo "FAILED javac (auxcompare)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7AuxCompareTest || R10=1
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9" $X/G7CloneHistory.java $X/G7DiskLayout.java $X/G7ExecLauncher.java $X/G7Isolation.java $X/G7Storage.java $X/G7Clone.java $X/G7CloneProgress.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/G7CloneHistoryTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2>> "$O9/javac.log" || { echo "FAILED javac (clonehistory)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7CloneHistoryTest || R10=1
jrun -cp "$O9" dev.muns.hengeprobe.G7CloneMonitorTest || R10=1
jrun -cp "$O9" dev.muns.hengeprobe.G7RestartPolicyTest || R10=1
# the service-owned restart controller (fake runs, clock, timer and starter; no Activity)
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9" $X/G7RestartController.java $X/G7RunServicePolicy.java tests/java/G7RestartControllerTest.java || { echo "FAILED javac (restart controller)"; R10=1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7RestartControllerTest || R10=1
jrun -cp "$O9" dev.muns.hengeprobe.G7InputMapTest || R10=1
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9" $X/G7GamepadMap.java $X/G7InputMap.java tests/java/G7GamepadMapTest.java 2>> "$O9/javac.log" || { echo "FAILED javac (gamepad)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7GamepadMapTest || R10=1
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9" $X/G7ExecDumpExport.java $X/G7ExecLauncher.java $X/G7Isolation.java $X/G7Storage.java $X/G7Clone.java $X/G7CloneProgress.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/G7ExecDumpExportTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2>> "$O9/javac.log" || { echo "FAILED javac (dumpexport)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7ExecDumpExportTest || R10=1
# [run id + ZIP verification] one run id for all artefacts of a run; the ZIP-internal check (members, size/CRC, manifest vs files) on synthetic ZIPs and on the exporter's own ZIPs
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9" $X/G7ExecDumpExport.java $X/G7ZipVerify.java $X/G7RunId.java $X/G7ExecLauncher.java $X/G7Isolation.java $X/G7Storage.java $X/G7Clone.java $X/G7CloneProgress.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/G7ZipVerifyTest.java tests/java/G7ZipVerifyTzTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2>> "$O9/javac.log" || { echo "FAILED javac (zipverify)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7ZipVerifyTest || R10=1
jrun -cp "$O9" dev.muns.hengeprobe.G7ZipVerifyTzTest || R10=1   # a ZIP verifies in any time zone (the run id is the device's local time)
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9" $X/G7ExecDumpExport.java $X/G7CloneBoot.java $X/G7FrameFile.java $X/G7BootStage.java $X/G7CloneMonitor.java $X/G7RunVerdict.java $X/G7RestartPolicy.java $X/G7InputMap.java $X/G7ZipVerify.java $X/G7RunId.java $X/G7ExecLauncher.java $X/G7Isolation.java $X/G7Storage.java $X/G7Clone.java $X/G7CloneProgress.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/G7RunIdTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2>> "$O9/javac.log" || { echo "FAILED javac (runid)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7RunIdTest || R10=1
# the air-capture export (pipefail_* / segdump_* + the run's logs in one ZIP)
O9b="$W/aircap"; rm -rf "$O9b"; mkdir -p "$O9b"
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9b" $X/G7ExecDumpExport.java $X/G7AirCaptureExport.java $X/G7ExecLauncher.java $X/G7Isolation.java $X/G7Storage.java $X/G7Clone.java $X/G7CloneProgress.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/G7AirCaptureExportTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2> "$O9b/javac.log" || { echo "FAILED javac (aircap)"; head -30 "$O9b/javac.log"; R10=1; }
jrun -cp "$O9b" dev.muns.hengeprobe.G7AirCaptureExportTest || R10=1
# ONE export for everything a run leaves (VM log + GPU log + GPU dump + analysis bundle): the clone-004-then-003 situations
O9c="$W/runexp"; rm -rf "$O9c"; mkdir -p "$O9c"
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9c" $X/G7ExecDumpExport.java $X/G7AirCaptureExport.java $X/G7ExecLauncher.java $X/G7Isolation.java $X/G7Storage.java $X/G7Clone.java $X/G7CloneProgress.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/G7RunExportTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2> "$O9c/javac.log" || { echo "FAILED javac (runexp)"; head -30 "$O9c/javac.log"; R10=1; }
jrun -cp "$O9c" dev.muns.hengeprobe.G7RunExportTest || R10=1
# the pipeline-repro ladder (G7PipeRepro) against a fake runner script; AssetManager is a stub, no Android classes
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9" $X/G7PipeRepro.java $X/G7ExecLauncher.java $X/G7Isolation.java $X/G7Storage.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/android-stub/android/content/res/AssetManager.java tests/java/G7PipeReproTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2>> "$O9/javac.log" || { echo "FAILED javac (piperepro)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7PipeReproTest || R10=1
# the no-VM repro with --draw: arguments, LAGFX_* env cleaning, driver variables, several bundle roots, hang/cancel with fake runner scripts
O9d="$W/piperepro-draw"; rm -rf "$O9d"; mkdir -p "$O9d"
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9d" $X/G7PipeRepro.java $X/G7ExecLauncher.java $X/G7Isolation.java $X/G7Storage.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/android-stub/android/content/res/AssetManager.java tests/java/G7PipeReproDrawTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2> "$O9d/javac.log" || { echo "FAILED javac (piperepro-draw)"; head -30 "$O9d/javac.log"; exit 1; }
jrun -cp "$O9d" dev.muns.hengeprobe.G7PipeReproDrawTest || R10=1
# the capture draw list of the repro dialog (CAPLIST / CAPDRAW / CAPAUTO parsing, labels, default = automatic draw, fake runner)
O9e="$W/piperepro-caplist"; rm -rf "$O9e"; mkdir -p "$O9e"
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9e" $X/G7PipeRepro.java $X/G7ExecLauncher.java $X/G7Isolation.java $X/G7Storage.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/android-stub/android/content/res/AssetManager.java tests/java/G7PipeReproCapListTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2> "$O9e/javac.log" || { echo "FAILED javac (piperepro-caplist)"; head -30 "$O9e/javac.log"; exit 1; }
jrun -cp "$O9e" dev.muns.hengeprobe.G7PipeReproCapListTest || R10=1
# the GPU compat probe runner (G7GpuCompat) against fake runner scripts: verdict, no-RESULT honesty, timeout kill, saved report
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9" $X/G7GpuCompat.java $X/G7GpuCompatBatch.java $X/G7PipeRepro.java $X/G7ExecLauncher.java $X/G7Isolation.java $X/G7Storage.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/android-stub/android/content/res/AssetManager.java tests/java/dev/muns/hengeprobe/BuildConfig.java tests/java/G7GpuCompatTest.java 2>> "$O9/javac.log" || { echo "FAILED javac (gpucompat)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7GpuCompatTest || R10=1
# the read-only boot environment comparison of two clones (ROM, GPT, AUX NVRAM parsed like tools/g7-nvram-dump.py); synthetic fixtures only
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9" $X/G7BootEnvCompare.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/G7BootEnvCompareTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2>> "$O9/javac.log" || { echo "FAILED javac (bootenv)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7BootEnvCompareTest || R10=1
# the NVRAM variable editor (copy only), the boot-mode guard and the Recovery-candidate list; synthetic fixtures only
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9" $X/G7DiagClone.java $X/G7NvramWrite.java $X/G7RecoveryExp.java $X/G7BootMode.java $X/G7BootEnvCompare.java $X/G7CloneHistory.java $X/G7Clone.java $X/G7CloneProgress.java $X/G7ExecLauncher.java $X/G7Isolation.java $X/G7Storage.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/G7BootEnvCompareTest.java tests/java/G7NvramWriteTest.java tests/java/G7RecoveryExpTest.java tests/java/G7DiagCloneTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2>> "$O9/javac.log" || { echo "FAILED javac (nvramwrite)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7NvramWriteTest || R10=1
jrun -cp "$O9" dev.muns.hengeprobe.G7RecoveryExpTest || R10=1
jrun -cp "$O9" dev.muns.hengeprobe.G7DiagCloneTest || R10=1
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9" $X/G7RecoveryStages.java tests/java/G7RecoveryStagesTest.java || { echo "FAILED javac (recovery stages)"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7RecoveryStagesTest || R10=1
# the guest-network status line reader (host/net_status.h line -> words that never over-claim)
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9" $X/G7NetStatus.java tests/java/G7NetStatusTest.java || { echo "FAILED javac (net status)"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7NetStatusTest || R10=1
# the VERDICT line parser: old formats and the new optional root/AUX disk counters (also reads the runner's real printf format from host/ui_runner_vm_clone.c)
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9" $X/G7RunVerdict.java tests/java/G7RunVerdictTest.java 2>> "$O9/javac.log" || { echo "FAILED javac (runverdict)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7RunVerdictTest || R10=1
# the live full-screen view transform (zoom, pan, view to guest) and the soft-keyboard character mapping
javac -encoding UTF-8 -d "$O9" $X/G7LiveXform.java $X/G7InputMap.java tests/java/G7LiveXformTest.java 2>> "$O9/javac.log" || { echo "FAILED javac (livexform)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7LiveXformTest || R10=1
javac -encoding UTF-8 -d "$O9" $X/G7Progress.java tests/java/G7ProgressTest.java 2>> "$O9/javac.log" || { echo "FAILED javac (progress)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7ProgressTest || R10=1
javac -encoding UTF-8 -d "$O9" $X/G7UiPolicy.java tests/java/G7UiPolicyTest.java 2>> "$O9/javac.log" || { echo "FAILED javac (uipolicy)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7UiPolicyTest || R10=1
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9" android/app/src/g7exec/java/dev/muns/hengeprobe/G7BootEnvAuto.java tests/java/G7BootEnvAutoTest.java 2>> "$O9/javac.log" || { echo "FAILED javac (bootenvauto)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7BootEnvAutoTest || R10=1
# the external GPU driver file check (ELF shape, SHA-256 name, import into a private folder); synthetic files only
javac -encoding UTF-8 -d "$O9" $X/G7ExternalDriver.java tests/java/G7ExternalDriverTest.java 2>> "$O9/javac.log" || { echo "FAILED javac (externaldriver)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7ExternalDriverTest || R10=1
javac -encoding UTF-8 -d "$O9" $X/G7CrashLog.java tests/java/G7CrashLogTest.java 2>> "$O9/javac.log" || { echo "FAILED javac (crashlog)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7CrashLogTest || R10=1
# IpswDownload (cancel before the process exists) with a shell script standing in for libipswdl.so; android.os/android.system stubs
javac -encoding UTF-8 -d "$O9" $J/IpswRunLog.java $J/IpswDownload.java tests/java/android-stub/android/os/Build.java tests/java/android-stub/android/system/Os.java tests/java/android-stub/android/system/OsConstants.java tests/java/IpswDownloadTest.java 2>> "$O9/javac.log" || { echo "FAILED javac (ipswdownload)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.IpswDownloadTest || R10=1
# the per-run IPSW error log (IpswRunLog: naming, retention, size bound, no URL credentials, failure summary; IpswDownload: one log per run kept after success / failure / no space / cancel / native crash)
javac -encoding UTF-8 -d "$O9" $J/IpswRunLog.java $J/IpswDownload.java tests/java/android-stub/android/os/Build.java tests/java/android-stub/android/system/Os.java tests/java/android-stub/android/system/OsConstants.java tests/java/IpswRunLogTest.java tests/java/IpswDownloadLogTest.java 2>> "$O9/javac.log" || { echo "FAILED javac (ipsw run log)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.IpswRunLogTest || R10=1
jrun -cp "$O9" dev.muns.hengeprobe.IpswDownloadLogTest || R10=1
# RomPrep (lock, cancel, extractor timeout, verify-then-rename) with shell scripts standing in for the ROM extractor
javac -encoding UTF-8 -d "$O9" $J/RomPrep.java $J/VmRomCheck.java $J/RomSlice.java tests/java/RomPrepTest.java 2>> "$O9/javac.log" || { echo "FAILED javac (romprep)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.RomPrepTest || R10=1
javac -encoding UTF-8 -d "$O9" $X/G7IpswReplace.java tests/java/G7IpswReplaceTest.java 2>> "$O9/javac.log" || { echo "FAILED javac (ipswreplace)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7IpswReplaceTest || R10=1
javac -encoding UTF-8 -sourcepath android/app/src/g7exec/java -d "$O9" $X/G7CrashExport.java $X/G7ExecLauncher.java $J/G7ProbeLauncher.java $J/VmRomCheck.java $J/RomSlice.java $J/VmEcid.java $J/VmRunnerInstalledLauncher.java tests/java/G7CrashExportTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2>> "$O9/javac.log" || { echo "FAILED javac (crashexport)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7CrashExportTest || R10=1
javac -encoding UTF-8 -d "$O9" $X/G7BuildInfo.java tests/java/G7BuildInfoTest.java 2>> "$O9/javac.log" || { echo "FAILED javac (buildinfo)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7BuildInfoTest || R10=1
javac -encoding UTF-8 -d "$O9" $X/G7StartRefusal.java tests/java/G7StartRefusalTest.java 2>> "$O9/javac.log" || { echo "FAILED javac (startrefusal)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7StartRefusalTest || R10=1
javac -encoding UTF-8 -d "$O9" $X/G7RunServicePolicy.java tests/java/G7RunServicePolicyTest.java 2>> "$O9/javac.log" || { echo "FAILED javac (runservicepolicy)"; head -30 "$O9/javac.log"; exit 1; }
jrun -cp "$O9" dev.muns.hengeprobe.G7RunServicePolicyTest || R10=1
# the single definition of the boot settings (APP-001): new installation, update from an app without profiles, update to a newer recommendation, presets, comparison runs, and the recommended values against the environment lagfxEnv really builds.
# It replaces the preset snapshot of the launcher source (tests/g7-presets): the presets are now rows of that table, not code in the dialog; the table-to-control binding is a rule of check-g7exec-launcher-source.sh
O12="$W/profile"; mkdir -p "$O12"
javac -encoding UTF-8 -sourcepath "android/app/src/g7exec/java:android/app/src/main/java" -d "$O12" tests/java/G7BootProfileTest.java tests/java/dev/muns/hengeprobe/BuildConfig.java 2>> "$O12/javac.log" || { echo "FAILED javac (bootprofile)"; head -30 "$O12/javac.log"; exit 1; }
jrun -cp "$O12" dev.muns.hengeprobe.G7BootProfileTest || R10=1
# the PASS/ALL PASS lines of a test can be printed although a check failed: a FAIL line anywhere is a failure
NF=$(grep -c '^FAIL' "$LOG"); [ "$NF" = 0 ] || echo "g7-exec-launcher-test: $NF FAIL line(s) in $LOG"
mkdir -p "$OUT" 2>/dev/null; cp "$LOG" "$OUT/test-output.log" 2>/dev/null
for e in "$W"/*/javac.log; do cp "$e" "$OUT/javac-$(basename "$(dirname "$e")").log" 2>/dev/null; done
[ "$NF" = 0 ] && [ $R1 = 0 ] && [ $R2 = 0 ] && [ $R3 = 0 ] && [ $R4 = 0 ] && [ $R5 = 0 ] && [ $R6 = 0 ] && [ $R7 = 0 ] && [ $R8 = 0 ] && [ $R9 = 0 ] && [ $R10 = 0 ]

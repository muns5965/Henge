#!/bin/bash
# Source rules for the app side of the G7 execution build (android/app/src/g7exec). Finds direct uses, not names built at run time.
# Usage: tools/check-g7exec-launcher-source.sh
cd "$(dirname "$0")/.." || exit 1
X=android/app/src/g7exec; XJ=$X/java/dev/muns/hengeprobe; MAIN=android/app/src/main
L=$XJ/G7ExecLauncher.java; A=$XJ/G7ExecActivity.java
fail=0; bad() { echo "FAIL $*"; fail=1; }
[ -f "$L" ] && [ -f "$A" ] && [ -f "$X/AndroidManifest.xml" ] || { echo "FAIL missing launcher, activity or manifest"; exit 1; }
# the start switch comes only from the build type (BuildConfig): OFF in g7exec, ON only in g7start; the only public start passes exactly that constant
G=android/app/build.gradle
grep -qE '^\s*static final boolean START_ENABLED = BuildConfig\.G7_START_ENABLED;' "$L" || bad "START_ENABLED must be BuildConfig.G7_START_ENABLED (no literal true, no other source)"
[ "$(grep -c 'START_ENABLED' "$L" | tr -d ' ')" -le 7 ] || bad "START_ENABLED is used in too many places"
grep -q 'return startWith(REAL, G7ProbeLauncher::usableRomFile, START_ENABLED,' "$L" || bad "start() must pass the START_ENABLED constant"
[ "$(grep -c "G7_START_ENABLED" $G)" = 2 ] || bad "build.gradle must set G7_START_ENABLED exactly twice (g7exec false, g7start true)"
awk '/^        g7exec \{/{k="exec"} /^        g7start \{/{k="start"} /G7_START_ENABLED/{print k, $0}' $G > /tmp/g7sw.$$
grep -q "^exec .*'G7_START_ENABLED', 'false'" /tmp/g7sw.$$ || bad "the g7exec build type must set G7_START_ENABLED to false"
grep -q "^start .*'G7_START_ENABLED', 'true'" /tmp/g7sw.$$ || bad "the g7start build type must set G7_START_ENABLED to true"
rm -f /tmp/g7sw.$$
x=$(grep -rln "G7_START_ENABLED\|BuildConfig.G7_" android/app/src --include=*.java --include=*.xml | grep -v "^$XJ/G7Exec"); [ -z "$x" ] || { bad "the start switch is read outside the G7 execution classes:"; echo "$x"; }
x=$(grep -rn "G7_START_ENABLED" android/app/src/main 2>/dev/null); [ -z "$x" ] || { bad "the general source set names the start switch"; echo "$x"; }
[ "$(grep -c 'startWith(REAL' "$L")" = 1 ] || bad "REAL spawner is used in more than one place"
# one process creation, only here
n=$(grep -c 'new ProcessBuilder' "$L"); [ "$n" = 1 ] || bad "exactly one ProcessBuilder in the launcher (found $n)"
x=$(grep -rnE 'ProcessBuilder|Runtime\.getRuntime|\.exec\(' android/app/src --include=*.java | grep -E 'G7Exec' | grep -v "^$L:"); [ -z "$x" ] || { bad "process creation in the G7 execution activity:"; echo "$x"; }
# the binary and the launcher are named only in the g7exec source set
x=$(grep -rln 'libg7runner\|G7ExecLauncher\|G7ExecActivity\|g7exec' $MAIN 2>/dev/null); [ -z "$x" ] || { bad "the main source set names the G7 execution build:"; echo "$x"; }
grep -q 'LIB_NAME = "libg7runner.so"' "$L" || bad "LIB_NAME must be libg7runner.so"
# the ECID never travels on a command line and is never printed
x=$(grep -nE '"--ecid"|--ecid ' "$L"); [ -z "$x" ] || { bad "an --ecid option:"; echo "$x"; }
grep -q 'mask(' "$L" || bad "output must pass through mask()"
# the options: exactly the ones the runner needs; nothing that lowers a check
x=$(grep -nE '"--(installer|seed|aux-offset|min|force|skip|allow)' "$L"); [ -z "$x" ] || { bad "an option the runner must not get:"; echo "$x"; }
# nothing here deletes, moves or resets an install file
x=$(grep -nE '\.delete\(|renameTo|Files\.(delete|move)|RandomAccessFile\(.*"rw"|hv_install_disk' "$L" "$A"); [ -z "$x" ] || { bad "a delete/move/rewrite path:"; echo "$x"; }
# writes: only a NEW run log per run (CREATE_NEW: never appended to, never overwritten) and the work directory
[ "$(grep -c 'Files.newOutputStream' "$L")" = 1 ] || bad "exactly one output stream (the run log)"
grep -q 'Files.newOutputStream(log.toPath(), StandardOpenOption.CREATE_NEW' "$L" || bad "the run log must be opened with CREATE_NEW"
x=$(grep -nE 'FileOutputStream|FileWriter|StandardOpenOption.(APPEND|TRUNCATE_EXISTING)' "$L"); [ -z "$x" ] || { bad "a way to append to or overwrite a file:"; echo "$x"; }
# every CheckBox the boot dialog creates (shortBox) must be attached to the dialog: regroupBootDialog only places views that are children of `box`, so a created-but-never-added
# option is silently invisible (guest internet + vertex format 9 were, in 7d79b90)
for cb in $(grep -oE 'final CheckBox [A-Za-z0-9_]+ = shortBox' "$A" | awk '{print $3}'); do
  grep -qE "box\.addView\($cb\)" "$A" || bad "CheckBox $cb is created but never added to the boot dialog box (box.addView($cb))"
done
# the run state is process-wide (not in the Activity)
grep -q 'static volatile Run CURRENT' "$L" || bad "the run state must be process-wide (CURRENT)"
x=$(grep -nE 'G7ExecLauncher\.Run [a-z]+;|private .*Run run' "$A"); [ -z "$x" ] || { bad "the activity keeps run state in a field:"; echo "$x"; }
x=$(grep -nE 'FileOutputStream|FileWriter|Files\.write|createNewFile|openFileOutput' "$A"); [ -z "$x" ] || { bad "the activity writes files:"; echo "$x"; }
# the clone-boot launcher (G7CloneBoot): its own single process creation, the same start switch, no ECID on a command line, never names the original pair's files, writes only its own new log
CB=$XJ/G7CloneBoot.java
[ -f "$CB" ] || bad "G7CloneBoot.java is missing"
[ "$(grep -c 'new ProcessBuilder' "$CB")" = 1 ] || bad "exactly one ProcessBuilder in G7CloneBoot"
PR=android/app/src/g7exec/java/dev/muns/hengeprobe/G7PipeRepro.java
[ "$(grep -c 'new ProcessBuilder' "$PR")" = 1 ] || bad "exactly one ProcessBuilder in G7PipeRepro"
grep -q 'LIB_NAME = "libg7pipelinerepro.so"' "$PR" || bad "G7PipeRepro LIB_NAME must be libg7pipelinerepro.so"
grep -qE 'Runtime\.getRuntime|\.exec\(|delete\(|renameTo|Files\.(delete|move)' "$PR" && bad "G7PipeRepro must not delete, move or use Runtime.exec"
GC=android/app/src/g7exec/java/dev/muns/hengeprobe/G7GpuCompat.java
[ "$(grep -c 'new ProcessBuilder' "$GC")" = 1 ] || bad "exactly one ProcessBuilder in G7GpuCompat"
grep -qE 'Runtime\.getRuntime|\.exec\(|delete\(|renameTo|Files\.(delete|move)' "$GC" && bad "G7GpuCompat must not delete, move or use Runtime.exec"
grep -q 'G7PipeRepro.killTree(p)' "$GC" || bad "G7GpuCompat must kill the child tree on timeout"
grep -q 'G7PipeRepro.cancelActive(' "$A" || bad "the activity must kill a running reproduction (child process tree) in onDestroy"
grep -q 'static String killTree(Process p)' "$PR" && grep -q 'ROW_GEN_VERSION' "$PR" && grep -q 'countsAsDone' "$PR" || bad "G7PipeRepro lost the verified tree kill, the row-generator version or the resume rule"
grep -q 'return startWith(REAL, G7ProbeLauncher::usableRomFile, G7ExecLauncher.START_ENABLED, G7ExecLauncher::hasLiveRun,' "$CB" || bad "G7CloneBoot.start() must pass the START_ENABLED constant and the live-run check"
[ "$(grep -c 'startWith(REAL' "$CB")" = 1 ] || bad "G7CloneBoot: REAL spawner is used in more than one place"
grep -q 'LIB_NAME = "libg7cloneboot.so"' "$CB" || bad "G7CloneBoot LIB_NAME must be libg7cloneboot.so"
grep -q 'G7Clone.validate(' "$CB" || bad "G7CloneBoot must validate the clone before it starts"
grep -q 'G7Isolation.gate(' "$CB" || bad "G7CloneBoot must pass the isolation gate"
grep -q 'synchronized (G7ExecLauncher.START_LOCK)' "$CB" || bad "G7CloneBoot must hold the start lock"
x=$(grep -nE '"--ecid"|--ecid |"--installer|"--seed|macos_disk|macos_aux|"--readonly|\.delete\(|renameTo|Files\.(delete|move|copy)|FileOutputStream|FileWriter|RandomAccessFile' "$CB"); [ -z "$x" ] || { bad "G7CloneBoot: a forbidden option or file operation:"; echo "$x"; }
grep -q 'cmd.add("--usb-mode"); cmd.add(String.valueOf(usbMode))' "$CB" || bad "G7CloneBoot must pass the validated usb mode to the runner"
grep -q 'usbMode < USB_NONE || usbMode > USB_AUTOBOOT_FIX' "$CB" || bad "G7CloneBoot must reject an unknown usb mode before anything starts"
grep -q 'G7BootMode.refuse(bm, direct, cloneDir, priv, filesDir)' "$CB" && grep -q 'cmd.add("--boot-mode"); cmd.add(G7BootMode.runnerName(bm))' "$CB" || bad "G7CloneBoot must refuse an unconfirmed boot mode before anything starts and pass only the checked mode name to the runner"
grep -q 'static final boolean\[\] CONFIRMED = {true, false, false};' android/app/src/g7exec/java/dev/muns/hengeprobe/G7BootMode.java || bad "G7BootMode: only NORMAL may be confirmed (Recovery/auto stay unconfirmed until a variable is confirmed on a real image)"
! grep -nE 'FileOutputStream|FileWriter|RandomAccessFile|Files\.(write|copy|move|delete)' android/app/src/g7exec/java/dev/muns/hengeprobe/G7BootMode.java | grep -q . || bad "G7BootMode must not write or delete anything"
! grep -nE 'FileOutputStream|FileWriter|RandomAccessFile|Files\.(write|copy|move|delete)' android/app/src/g7exec/java/dev/muns/hengeprobe/G7BootModePlan.java | grep -q . && ! grep -q 'G7NvramWrite\.' android/app/src/g7exec/java/dev/muns/hengeprobe/G7BootModePlan.java || bad "G7BootModePlan is a pure plan table: no file writes, no G7NvramWrite call"
x=$(grep -rln 'G7NvramWrite\.' android/app/src | grep -v 'G7NvramWrite.java' | grep -v 'G7RecoveryExp.java'); [ -z "$x" ] || bad "G7NvramWrite may only be called by the COW-clone Recovery experiment (G7RecoveryExp.java): $x"
x=$(grep -rln 'G7RecoveryExp\.' android/app/src | grep -v 'G7RecoveryExp.java' | grep -v 'G7ExecActivity.java'); [ -z "$x" ] || bad "G7RecoveryExp must only be called from the experiment dialog in G7ExecActivity: $x"
grep -q 'G7CowClone.validate' android/app/src/g7exec/java/dev/muns/hengeprobe/G7ExecActivity.java && grep -n 'G7RecoveryExp.apply' android/app/src/g7exec/java/dev/muns/hengeprobe/G7ExecActivity.java | grep -q . || bad "the Recovery experiment must validate the clone as a COW clone before apply"
grep -q 'G7Clone.validateOriginal(pdir, ecid)' "$CB" && grep -q 'if (cloneDir == null) return new Start(false' "$CB" || bad "the direct boot must be validated by G7Clone.validateOriginal and the clone start must never fall back to the original when no clone is named"
grep -q 'strncmp(sf, "state=done' host/clone_dir.h && grep -q 'hv_direct_open(ecid_dir, ecid, &cl' host/ui_runner_vm_clone.c || bad "the runner's direct boot must go through hv_direct_open (state=done, ECID tag, plain single-link files, locked)"
grep -q 'usbMode == USB_AUTOBOOT_FIX && (direct || cloneDir == null || !"clone-001".equals(cloneDir.getName()))' "$CB" || bad "G7CloneBoot must limit mode E to clone-001 (and never to a direct boot)"
grep -q 'getCanonicalFile()' "$CB" || bad "G7CloneBoot must pass canonical paths to the runner"
grep -q 'mask(' "$CB" || bad "G7CloneBoot output must pass through mask()"
[ "$(grep -c 'Files.newOutputStream' "$CB")" = 1 ] && grep -q 'Files.newOutputStream(log.toPath(), StandardOpenOption.CREATE_NEW' "$CB" || bad "G7CloneBoot: exactly one output stream, the run log, CREATE_NEW"
# the activity: no intent input, no logging, starts only through the launcher
x=$(grep -nE 'getIntent|getExtras|getStringExtra|Log\.[a-z]\(' "$A" "$L"); [ -z "$x" ] || { bad "intent input or logging:"; echo "$x"; }
grep -q 'G7ExecLauncher.start(' "$A" || bad "the activity must start only through G7ExecLauncher.start"
# nothing is typed: no input field in the activity; the consent is a checked box passed as a boolean; the IPSW SHA-256 is the one built-in reference (64 lower-case hex digits), never an input
x=$(grep -nE 'EditText|getText\(\)\.toString|APPROVAL_PHRASE|approvalText' "$A" "$L"); [ -z "$x" ] || { bad "a typed input or the old approval phrase is still there:"; echo "$x"; }
grep -qE 'static final String IPSW_SHA256 = "[0-9a-f]{64}";' "$L" || bad "IPSW_SHA256 must be one built-in 64 lower-case hex literal"
grep -q 'G7ExecLauncher.start(nativeDir, ext, priv, getFilesDir(), consent.isChecked())' "$A" || bad "the activity must pass the checkbox state to start()"
grep -q 'CheckBox' "$A" || bad "the activity needs the consent check box"
# the log provider: read-only, not exported, only run logs by plain name
P=$XJ/G7LogProvider.java
[ -f "$P" ] || bad "the log provider is missing"
grep -q 'android:exported="false"' $X/AndroidManifest.xml && grep -q 'G7LogProvider' $X/AndroidManifest.xml || bad "the log provider must be declared and not exported"
[ "$(grep -c '<provider' $X/AndroidManifest.xml)" = 1 ] || bad "the g7exec manifest declares exactly one provider"
x=$(grep -nE 'exported="true"' $X/AndroidManifest.xml | grep -v 'G7ExecActivity'); [ "$(grep -c 'exported="true"' $X/AndroidManifest.xml)" = 1 ] || bad "only the activity may be exported"
grep -q 'G7ExecLauncher.logFile(' "$P" || bad "the provider must go through logFile() (plain run-log names only)"
x=$(grep -nE 'MODE_(WRITE|READ_WRITE|APPEND|TRUNCATE|CREATE)|FileOutputStream|\.delete\(|renameTo' "$P"); [ -z "$x" ] || { bad "the provider can write or remove:"; echo "$x"; }
grep -q 'MODE_READ_ONLY' "$P" || bad "the provider must open files read-only"
# the isolation class: rename only (one atomic move, never replacing), no delete/copy/write of any file content
I=$XJ/G7Isolation.java
x=$(grep -nE '\.delete\(|renameTo|Files\.delete|REPLACE_EXISTING|Files\.copy|FileOutputStream|FileWriter|RandomAccessFile|deleteOnExit|\.truncate' "$I"); [ -z "$x" ] || { bad "the isolation class deletes, replaces, copies or rewrites:"; echo "$x"; }
[ "$(grep -c 'Files\.move(' "$I")" = 1 ] || bad "the isolation class has exactly one Files.move"
grep -q 'ATOMIC_MOVE' "$I" || bad "the isolation move must be ATOMIC_MOVE"
grep -q 'START_LOCK' "$I" || bad "the isolation must hold the start lock"
# the lagfx run must keep writing its own log file (g7_lagfx_*.txt): lagfxEnv has to set LAGFX_LOG_FILE and LAGFX_LOG_LEVEL
grep -q 'env.put("LAGFX_LOG_FILE"' $XJ/G7CloneBoot.java || bad "G7CloneBoot.lagfxEnv no longer sets LAGFX_LOG_FILE"
grep -q 'env.put("LAGFX_LOG_LEVEL"' $XJ/G7CloneBoot.java || bad "G7CloneBoot.lagfxEnv no longer sets LAGFX_LOG_LEVEL"
# the GPU-exec checkbox is remembered (SharedPreferences, default ON) and its state is on the dialog and in the g7-gpu-options line
grep -q 'gpuExecInitial(opts.contains(KEY_GPU_EXEC_V2)' $A || bad "the GPU-exec checkbox must be restored from SharedPreferences (v2 key) with default ON"
grep -q 'GPU_EXEC_DEFAULT = true' $XJ/G7CloneBoot.java || bad "GPU exec dialog default must be ON"
grep -q 'putBoolean(KEY_GPU_EXEC_V2, gx.isChecked())' $A || bad "the GPU-exec checkbox must be saved when a start is requested"
grep -q 'note.append("gpu_exec=" + (gpuExec ? "ON" : "OFF")' $XJ/G7CloneBoot.java || bad "g7-gpu-options must state gpu_exec=ON/OFF"
# Render Replay capture: remembered, default OFF, passed only as LAGFX_ARM64_DUMP_DATA=1 and only with gpu exec and the dump folder
grep -q 'getBoolean(KEY_REPLAY, false)' $A && grep -q 'putBoolean(KEY_REPLAY, cdc.isChecked())' $A || bad "the Render Replay checkbox must be restored (default false) and saved"
[ "$(grep -c 'env.put("LAGFX_ARM64_DUMP_DATA"' $XJ/G7CloneBoot.java)" = 1 ] && grep -q 'if (captureData && gpuExec) { env.put("LAGFX_ARM64_DUMP_DATA", "1")' $XJ/G7CloneBoot.java || bad "LAGFX_ARM64_DUMP_DATA must be set in exactly one place, only for captureData && gpuExec"
[ "$(grep -c 'env.put("LAGFX_RES_HISTORY"' $XJ/G7CloneBoot.java)" = 1 ] && [ "$(grep -c 'env.put("G7_MARGIN_PROBE"' $XJ/G7CloneBoot.java)" = 1 ] && [ "$(grep -c 'env.put("LAGFX_ARM64_DUMP_PASS"' $XJ/G7CloneBoot.java)" = 1 ] && awk '/if \(captureData && gpuExec\) \{ env.put\("LAGFX_ARM64_DUMP_DATA"/{f=1} f&&/env.put\("LAGFX_RES_HISTORY"/{ok=1} END{exit !ok}' $XJ/G7CloneBoot.java || bad "the ledger-374 diagnostics (LAGFX_RES_HISTORY, LAGFX_ARM64_DUMP_PASS, G7_MARGIN_PROBE) must each be set in exactly one place, directly after the captureData && gpuExec switch"
grep -q 'render_replay=REQUESTED BUT NOT ACTIVE' $XJ/G7CloneBoot.java || bad "g7-gpu-options must say when Render Replay was requested but is not active"
# frame files: the engine writes them (host/vm.c, bounded, worker thread); the runner only asks for the last one and a flush, and writes nothing itself; the log line carries the source size
grep -q 'g7-frame: src=" + f.srcW + "x" + f.srcH' $XJ/G7CloneBoot.java || bad "the g7-frame log line must carry src=WxH"
grep -q 'FRAME-FILES-BEGIN' host/vm.c && grep -q 'FRAME-FILES-END' host/vm.c || bad "host/vm.c lost the FRAME-FILES region that tools/g7-frames-test.sh compiles"
grep -q 'g7_frame_%s_%ux%u.png' host/vm.c && grep -q 'boot_args_first' host/vm.c && grep -q 'frame_pvg_series("pvg_surface"' host/vm.c || bad "host/vm.c: boot_args and PVG-surface frame files must have distinct names"
grep -q 'define FRAME_MAX_FILES' host/vm.c && grep -q 'define FRAME_MAX_BYTES' host/vm.c && grep -q 'define FRAME_MAX_PX' host/vm.c || bad "host/vm.c: the frame files must stay bounded (count, bytes, pixels)"
grep -q 'hv_vm_save_last_frame();' host/ui_runner_vm_clone.c && grep -q 'hv_vm_frames_flush();' host/ui_runner_vm_clone.c || bad "the clone runner must save the last frame and flush before it stops the machine"
x=$(grep -nE 'fopen\([^)]*"[wa]|png_|fwrite|rename\(' host/ui_runner_vm_clone.c | grep -v '^[0-9]*:[[:space:]]*/[*]'); [ -z "$x" ] || { bad "the clone runner writes a file itself:"; echo "$x"; }
# per-draw diagnostics: default ON, remembered, always an explicit G7_DRAW_DIAG value (not an HV_ name), logged. The write consent is never remembered or pre-ticked.
grep -q 'getBoolean(KEY_DRAW_DIAG, true)' $A && grep -q 'putBoolean(KEY_DRAW_DIAG, dd.isChecked())' $A || bad "the draw-diag checkbox must be restored (default true) and saved"
grep -q 'env.put("G7_DRAW_DIAG", drawDiag ? "1" : "0")' $XJ/G7CloneBoot.java && grep -q 'draw_diag=' $XJ/G7CloneBoot.java || bad "lagfxEnv must pass an explicit G7_DRAW_DIAG=1/0 and log draw_diag=ON/OFF"
grep -q 'static volatile boolean drawDiag = true' $XJ/G7CloneBoot.java || bad "drawDiag must default to true"
x=$(grep -nE 'KEY_[A-Z_]+' $A | grep -iE 'consent|agree|ok\b|동의|write' | grep -v '^[0-9]*:.*//'); [ -z "$x" ] || { bad "a consent key is stored in preferences:"; echo "$x"; }
grep -q 'final CheckBox ok = shortBox(' $A && ! grep -qE 'ok\.setChecked|opts\.edit\(\)\.putBoolean\([^)]*ok\.isChecked' $A || bad "the clone write consent (ok) must stay unticked at every dialog open and never be saved"
# the storage class: the ONLY place that deletes (the person's confirmation is on the screen). One delete primitive (Files::delete, no recursion, no tree walk), no copy/move/rewrite, under the start lock and the isolation's gate
S=$XJ/G7Storage.java
x=$(grep -nE '\.delete\(|renameTo|Files\.walk|deleteRecursively|walkFileTree|REPLACE_EXISTING|Files\.copy|Files\.move|FileOutputStream|FileWriter|RandomAccessFile|deleteOnExit|\.truncate' "$S"); [ -z "$x" ] || { bad "the storage class uses a delete, tree walk, move, copy or rewrite other than its one primitive:"; echo "$x"; }
[ "$(grep -c 'Files::delete' "$S")" = 1 ] || bad "the storage class has exactly one delete primitive (Files::delete)"
[ "$(grep -c 'G7Isolation.gate(' "$S")" = 4 ] || bad "all four deletions (archives, forced archives, clones, current) must pass the isolation's gate"
[ "$(grep -c 'synchronized (G7ExecLauncher.START_LOCK)' "$S")" = 4 ] || bad "all four deletions must hold the start lock"
x=$(grep -nE '\.delete\(|Files\.delete|Files::delete|deleteRecursively|G7Storage\.delete'  $L $A | grep -v 'G7Storage\.delete\(Archives\|Current\|Clone\)' ); [ -z "$x" ] || { bad "something other than the storage class deletes:"; echo "$x"; }
# UI stability (research/g7-ui-fix): the live clone-boot monitor must not move the page under the person's finger; the input controls live in a fixed dock
x=$(grep -nE 'cbMon\.setTextIsSelectable|injOut\.setTextIsSelectable' "$A"); [ -z "$x" ] || { bad "a live monitor TextView is selectable again (a focused TextView scrolls the outer page on every setText):"; echo "$x"; }
grep -q 'cbMon.setFocusable(false)' "$A" && grep -q 'cbScroll.setDescendantFocusability(android.view.ViewGroup.FOCUS_BLOCK_DESCENDANTS)' "$A" || bad "the live monitor box must be non-focusable and block descendant focus"
x=$(grep -nE 'fullScroll\(' "$A"); [ -z "$x" ] || { bad "fullScroll moves focus and so scrolls the outer page; use scrollTo on the box:"; echo "$x"; }
grep -q 'cbImage.setAdjustViewBounds(false)' "$A" && ! grep -qE 'cbImage\.setMinimumHeight|cbImage\.setAdjustViewBounds\(true\)' "$A" || bad "the picture view must keep a fixed reserved height (no adjustViewBounds, no minimum-height toggling)"
grep -q 'if (text.equals(cbMonShown)) return;' "$A" || bad "the monitor text must be set only when it changed"
grep -q 'frame.addView(buildInputDock()' "$A" && grep -q 'frame.addView(sv, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f))' "$A" || bad "the input controls must sit in a fixed dock outside the scrolling page"
x=$(grep -nE 'buildInputTest\(root\)' "$A"); [ -z "$x" ] || { bad "the input controls were put back into the scrolling page:"; echo "$x"; }
grep -q 'buildInputTest(inputPanel)' "$A" && grep -q 'inputScroll = new ScrollView(this); inputScroll.addView(inputPanel)' "$A" || bad "the input panel must be built into inputPanel and shown in the dock"
grep -q 'cbPause = new CheckBox' "$A" && grep -q 'if (!uiPaused || r.finished()) refreshCloneView(r);' "$A" || bad "the pause toggle must freeze the monitor/picture refresh while cbootPoll keeps polling the run state"
[ "$(grep -c 'log.postDelayed(this::cbootPoll, 2000);' "$A")" = 1 ] || bad "cbootPoll must keep rescheduling itself (the run-state poll continues while paused)"
[ "$(grep -c 'if (!uiPaused || r.finished())' "$A")" -ge 3 ] || bad "the restore, network and clone-boot polls must all honour the pause toggle"
# NVRAM diagnostics / pre-seed (research/g7-nvram1): the pre-seed toggle is OFF every time the dialog opens (never remembered), is written for EVERY start ("0" when unchecked), and the runner has no default for it
grep -q 'final CheckBox nvp = shortBox(' "$A" && ! grep -qE 'nvp\.setChecked|opts\.(getBoolean|edit\(\))[^;]*nvp' "$A" || bad "the NVRAM pre-seed checkbox must start unchecked and must not be remembered"
[ "$(grep -c 'G7Storage.setPreseedMarker(privDir, nvp.isChecked())' "$A")" = 1 ] || bad "the pre-seed marker must be written exactly once per start from the checkbox state"
grep -q '"auto-boot=true' $XJ/G7Storage.java && ! grep -q 'boot-volume=' $XJ/G7Storage.java || bad "the app side may write auto-boot=true only; boot-volume is never written from the app"
R=host/ui_runner_vm_clone.c; N=host/g7_nvram.h
[ "$(grep -c 'g7nv_preseed_guarded(' $R)" = 1 ] && grep -q 'g7nv_spec_source(getenv("G7_NVRAM_PRESEED"), getenv("HENGE_NVRAM_PRESEED")' $R || bad "the runner must request the pre-seed only through g7nv_spec_source (env or marker file), exactly one call"
l1=$(grep -n 'g7nv_preseed_guarded(ad' $R | head -1 | cut -d: -f1); l2=$(grep -n 'hv_disk_set_trace(hv_vm_aux_disk()' $R | head -1 | cut -d: -f1); l3=$(grep -n 'hv_vm_start(1, on_exit_cb)' $R | head -1 | cut -d: -f1)
{ [ -n "$l1" ] && [ -n "$l2" ] && [ -n "$l3" ] && [ "$l1" -lt "$l2" ] && [ "$l2" -lt "$l3" ]; } || bad "$R: pre-seed, then the observer, then hv_vm_start"
grep -q 'if (!src) return NULL;' $N || bad "$N: with nothing requested the pre-seed must stay off"
grep -q 'NO valid v3' $N && grep -q 'NOTHING WRITTEN' $N || bad "$N: no store found must write nothing and say so"
[ "$(grep -c 'g7nv_summary(&g_nv)' $R)" = 1 ] || bad "$R: one g7-nvram summary at stop"
# JIT size (research/g7-hjit2): the runner gets --jit-mb only from the validated set {64,128,256,384,512,768}; default 256 (research/g7-integ7d: the 64 MiB region flushed 13x in 10 s and 45x in 20 s on the boot phase, 256 MiB 3-4x; earlier builds passed 64); the spinner offers exactly that set, selects the default (256) unless the Intent extra names a member, and is never remembered
grep -q 'JIT_MB_CHOICES = {64, 128, 256, 384, 512, 768};' "$CB" || bad "G7CloneBoot.JIT_MB_CHOICES must be exactly {64, 128, 256, 384, 512, 768}"
grep -q 'JIT_MB_DEFAULT = 256;' "$CB" && grep -q 'static volatile int jitMb = JIT_MB_DEFAULT;' "$CB" || bad "the JIT size default must be 256"
grep -q 'if (!validJitMb(jit)) return new Start(false' "$CB" || bad "G7CloneBoot must refuse a JIT size outside the set before anything starts"
grep -q 'cmd.add("--jit-mb"); cmd.add(String.valueOf(jit));' "$CB" && ! grep -qE 'cmd\.add\("--jit-mb"\); cmd\.add\("[0-9]' "$CB" || bad "--jit-mb must come only from the validated value, never a literal"
[ "$(grep -c '"--jit-mb"' "$CB")" = 2 ] || bad "G7CloneBoot names --jit-mb in exactly two places (command, log-note lookup)"
grep -q 'jit_mb=' "$CB" && grep -q 'g7-jit-config: jit_mb=' "$CB" || bad "the chosen JIT size must be written to the run log header and run-info.txt"
grep -q 'run_jit_mb=' $XJ/G7ExecDumpExport.java || bad "the export manifest must record the run's JIT size"
grep -q 'new android.widget.Spinner(this); jitSp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, jm))' "$A" || bad "the start dialog must have the JIT size spinner built from G7CloneBoot.JIT_MB_CHOICES"
grep -q 'String\[\] jm = new String\[G7CloneBoot.JIT_MB_CHOICES.length\]' "$A" || bad "the JIT spinner values must come from JIT_MB_CHOICES (no values of its own)"
grep -q 'G7CloneBoot.jitMb = G7CloneBoot.JIT_MB_CHOICES\[' "$A" || bad "the dialog must set jitMb only to a member of JIT_MB_CHOICES"
[ "$(grep -c 'G7CloneBoot.jitMb' "$A")" = 1 ] || bad "jitMb is set in exactly one place in the activity"
grep -q 'jitSp.setSelection(jitIndexFor(G7CloneBoot.readJitMarker(privDir)))' "$A" && grep -q 'return validJitMb(v) ? v : JIT_MB_DEFAULT;' "$CB" || bad "the test marker may only preselect the spinner, and an unknown value must fall back to the default 256 (no Intent input is allowed)"
x=$(grep -nE 'jitSp.*(KEY_|opts\.)' "$A"); [ -z "$x" ] || { bad "the JIT size must not be remembered between starts:"; echo "$x"; }
# JIT exact stats (research/g7-hjit3): default OFF, not remembered, one validated value, never an HV_ name, the marker only preselects, recorded like jit_mb
grep -q 'static volatile boolean statsExact = false;' "$CB" || bad "G7CloneBoot: statsExact must default to OFF"
grep -q 'STATS_EXACT_VALUE = "2048";' "$CB" || bad "G7CloneBoot: the one value passed for G7_STATS_EXACT must be 2048"
[ "$(grep -c 'env.put("G7_STATS_EXACT"' "$CB")" = 1 ] && grep -q 'env.put("G7_STATS_EXACT", STATS_EXACT_VALUE);' "$CB" && grep -q 'if (exact) {   // the only place it is set' "$CB" || bad "G7_STATS_EXACT must be set in exactly one place, only when ON, only to STATS_EXACT_VALUE"
grep -q 'env.remove("G7_STATS_EXACT"); env.remove("G7_STATS_EXACT_PEAK_MIB");' "$CB" || bad "an inherited G7_STATS_EXACT / PEAK value must be removed first"
! grep -qE 'env\.put\("(HV_STATS_EXACT|HV_STATS_EXACT_PEAK_MIB)"' "$CB" || bad "no HV_ name (the runner scrubs them) may be set by the launcher"
# integ7b T2: the peak budget: four validated values {100,150,200,unlimited}, default 100, set in one place only when exact is ON and the value is validated and positive, refused at start when invalid, never remembered, recorded like jit_exact, the UI says what 100 MiB cannot do
grep -q 'STATS_EXACT_PEAK_CHOICES = {100, 150, 200, 0};' "$CB" && grep -q 'STATS_EXACT_PEAK_DEFAULT = 100;' "$CB" || bad "G7CloneBoot: the exact peak budget choices must be {100, 150, 200, 0 = unlimited}, default 100"
[ "$(grep -c 'env.put("G7_STATS_EXACT_PEAK_MIB"' "$CB")" = 1 ] && grep -q 'if (validStatsExactPeak(pk) && pk > 0) env.put("G7_STATS_EXACT_PEAK_MIB", String.valueOf(pk));' "$CB" || bad "G7_STATS_EXACT_PEAK_MIB must be set in exactly one place, from a validated positive choice"
grep -q 'if (exactNow && !validStatsExactPeak(peakNow)) return new Start(false' "$CB" || bad "an unlisted exact peak budget must refuse the start"
grep -q 'G7CloneBoot.statsExactPeakMib = G7CloneBoot.STATS_EXACT_PEAK_CHOICES\[' "$A" && [ "$(grep -c 'G7CloneBoot.statsExactPeakMib' "$A")" = 1 ] || bad "statsExactPeakMib is set in exactly one place in the activity, from the spinner, to a member of the choice list"
grep -q 'jpkSp.setSelection(peakIndexFor(G7CloneBoot.readStatsExactPeakMarker(privDir)))' "$A" || bad "the jit_exact_peak marker may only preselect the spinner"
! grep -qE 'jpk.*(KEY_|opts\.)' "$A" || bad "the exact-stats peak spinner must not be remembered"
grep -q 'jit_exact_peak_mib=' "$CB" && grep -q 'run_jit_exact_peak_mib=' $XJ/G7ExecDumpExport.java || bad "the peak budget must be written to the log header, run-info.txt and the export manifest"
grep -q 'CANNOT record all of a boot' "$CB" && grep -q '144 MiB' "$CB" && grep -q '48 + 96' "$CB" || bad "the exact-stats text must say what 100 MiB cannot record and the 96/144 MiB (48 + 96) sizes"
grep -q '144 MiB(48+96)' "$A" || bad "the dialog's exact-stats label must name the 144 MiB peak (48+96)"
grep -q 'return "1".equals(new String(Files.readAllBytes(p), StandardCharsets.US_ASCII).trim());' "$CB" && grep -q 'jex.setChecked(G7CloneBoot.readStatsExactMarker(privDir))' "$A" || bad "the jit_exact marker may only preselect the checkbox, and only for the content 1"
[ "$(grep -c 'G7CloneBoot.statsExact\b' "$A")" = 1 ] && grep -q 'G7CloneBoot.statsExact = jex.isChecked();' "$A" || bad "statsExact is set in exactly one place in the activity, from the checkbox"
! grep -qE 'jex.*(KEY_|opts\.)' "$A" || bad "the exact-stats checkbox must not be remembered"
grep -q 'jit_exact=' "$CB" && grep -q 'g7-engine-diag:' "$CB" || bad "jit_exact and the engine diagnostics must be written to the run log header and run-info.txt"
grep -q 'run_jit_exact=' $XJ/G7ExecDumpExport.java || bad "the export manifest must record the run's exact-stats state"

# integ7b T4: the runner pre-seeds only through the guarded entry (backup first, clone only, restore or refuse to boot) and reads its marker whole or not at all
grep -q 'g7nv_preseed_guarded(ad, items, ni, stdout, &gd)' host/ui_runner_vm_clone.c && ! grep -qE '[^_]g7nv_preseed\(' host/ui_runner_vm_clone.c || bad "the clone runner must call g7nv_preseed_guarded, never g7nv_preseed directly"
grep -q 'g7nv_read_marker(mp, ftxt' host/ui_runner_vm_clone.c && grep -q 'if (gr.possibly_modified)' host/ui_runner_vm_clone.c || bad "the runner must read the marker with g7nv_read_marker and refuse to start when the aux is possibly modified"
! grep -qE 'define G7NV_DISK_(WRITE|FLUSH)|define G7NV_FREE_BYTES' host/ui_runner_vm_clone.c android -r || bad "the fault-injection macros must not be defined by shipped code"

# integ7b T9: the live preview is the runner's FULL-RESOLUTION picture file (G7FrameFile), drawn with bilinear filtering from one reused bitmap; the hex FRAME line is a low-resolution diagnostic only
! grep -q 'setFilterBitmap(false)' "$A" || bad "the live preview must not use setFilterBitmap(false) (no unsmoothed upscaling of a tiny copy)"
grep -q 'cbDrawable.setFilterBitmap(true)' "$A" && grep -q 'cbReader.read(ff, ' "$A" || bad "the preview must be drawn from the full-resolution file reader with filtering on"
! grep -qE 'f\.rgb|new int\[f\.w \* f\.h\]|createBitmap\(px' "$A" || bad "the activity must not build the preview from the hex diagnostic frame (Frame.rgb)"
grep -q 'previewToGuest(e.getX(), e.getY(), v.getWidth(), v.getHeight(), gw, gh, gw, gh)' "$A" || bad "the preview touch must map through the shown picture's own size (letterboxing included)"
grep -q 'w > 96 || h < 1 || h > 64' "$CB" || bad "the hex diagnostic must keep its 96x64 limits"
grep -q 'g7ff_publish(g_frame_dir, buf, w, h, seen)' host/ui_runner_vm_clone.c && grep -q 'rename(tmp, fin)' host/g7_frame_file.h || bad "the runner must publish the full picture file by temp file + rename"
! grep -qE 'FRAMEFILE.*data=|printf\("ui_runner_vm_clone FRAMEFILE[^\n]*hex' host/ui_runner_vm_clone.c || bad "no pixels on the FRAMEFILE line"
[ -f tests/java/G7FrameFileTest.java ] && grep -q 'g7-frameview-test' tools/g7-frameview-test.sh 2>/dev/null || [ -f tools/g7-frameview-test.sh ] || bad "the full-resolution picture test is missing"

# F1 early framebuffer observation: default OFF in the dialog (not remembered), G7_FB0 set only to "1" when asked (absent otherwise), the runner side only starts it on G7_FB0=1
grep -q 'static volatile boolean fb0 = false;' "$CB" && grep -q 'if (fb0) env.put("G7_FB0", "1");' "$CB" && [ "$(grep -c 'env.put("G7_FB0"' "$CB")" = 1 ] || bad "G7CloneBoot: fb0 must default to OFF and G7_FB0 must be set only to 1, only when asked"
grep -q 'fb0c.setChecked(false)' "$A" && ! grep -qE 'fb0c.*(KEY_|opts\.)' "$A" || bad "the fb0 checkbox must default to unchecked and must not be remembered"
grep -q 'if (!e || strcmp(e, "1") != 0) return;' host/vm.c && [ "$(grep -c 'g7_fb0_maybe_start();' host/vm.c)" = 1 ] || bad "host/vm.c: the g7-fb0 sampler must start only on G7_FB0=1, from exactly one place"
grep -q 'HV_FB0_MAX_DUMPS 3' host/g7_fb0.h && grep -q 'HV_FB0_PERIOD_MS 250' host/g7_fb0.h && grep -q 'HV_FB0_SECONDS 60' host/g7_fb0.h || bad "host/g7_fb0.h: the sampler's bounds (250 ms, 60 s, 3 dumps) changed"
# VBL experiment switch: default "0" = variable not set; only the three named values can ever be passed; the spinner is built from the same list and is not remembered
grep -q 'VBL_EXP_CHOICES = {"0", "tick_none", "bit3_once", "swap_no_or2", "bit3_on_enable", "upstream"};' "$CB" && grep -q 'static volatile String vblExp = "0";' "$CB" || bad "G7CloneBoot: the VBL experiment choices must be exactly {0, tick_none, bit3_once, swap_no_or2, bit3_on_enable, upstream}, default 0"
grep -q 'validVblExp(vx) && !"0".equals(vx)' "$CB" && [ "$(grep -c 'env.put("LAGFX_VBL_EXP"' "$CB")" = 1 ] || bad "G7CloneBoot: LAGFX_VBL_EXP may be set only from a validated, non-default value, in one place"
grep -q 'adapter\|setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, G7CloneBoot.VBL_EXP_CHOICES))' "$A" && ! grep -qE 'vblSp.*(KEY_|opts\.)' "$A" || bad "the VBL experiment spinner must be built from VBL_EXP_CHOICES and must not be remembered"
# the engine stats line and the runner's 10 s window line carry the JIT region size
grep -q 'of %.0f MB jit' core/dispatch.c || bad "core/dispatch.c: the stats line must show the JIT region size"
grep -q 'g7-jit: t=' host/ui_runner_vm_clone.c || bad "host/ui_runner_vm_clone.c: the g7-jit window line is missing"
for f in ' req=%llu' ' dup=%llu' ' ef_det=%llu' ' first_s=%.2f'; do grep -q -- "$f" host/ui_runner_vm_clone.c || bad "host/ui_runner_vm_clone.c: the g7-jit line lost the integ7 engine counters ($f)"; done
# the boot environment comparison (G7BootEnvCompare): read-only; its only write is the new text report (CREATE_NEW); nothing deleted/moved, no process, no write-mode open; the activity only calls it
BE=$XJ/G7BootEnvCompare.java
[ -f "$BE" ] || bad "G7BootEnvCompare.java is missing"
x=$(grep -nE 'ProcessBuilder|Runtime\.getRuntime|\.exec\(|\.delete\(|deleteIfExists|renameTo|Files\.(delete|move|copy)|FileOutputStream|FileWriter|RandomAccessFile\([^)]*"rw|StandardOpenOption\.(APPEND|TRUNCATE_EXISTING|WRITE|DELETE_ON_CLOSE)|setWritable|setLastModified|createNewFile|mkdir' "$BE"); [ -z "$x" ] || { bad "G7BootEnvCompare must only read (plus the one new report):"; echo "$x"; }
[ "$(grep -c 'Files\.write(' "$BE")" = 1 ] && grep -q 'StandardOpenOption.CREATE_NEW);' "$BE" || bad "G7BootEnvCompare: exactly one write, the report, with CREATE_NEW"
[ "$(grep -c 'new RandomAccessFile(' "$BE")" = 2 ] && [ "$(grep -c 'new RandomAccessFile([a-z]*, "r")' "$BE")" = 2 ] || bad "G7BootEnvCompare: RandomAccessFile only in mode \"r\""
grep -q 'G7BootEnvCompare.report(' "$A" && grep -q 'G7BootEnvCompare.listClones(' "$A" || bad "the activity must call G7BootEnvCompare"
! grep -qE 'boot-mode|boot-volume|recovery' "$BE" || bad "G7BootEnvCompare must not assume variable names (no NVRAM write, no recovery selection)"
# the execution manifest overlay: one activity, only the activity of this build
[ "$(grep -c '<activity' $X/AndroidManifest.xml)" = 1 ] || bad "the g7exec manifest declares exactly one activity"
# the general manifest does not mention it
grep -q 'G7Exec' $MAIN/AndroidManifest.xml && bad "the general manifest names G7Exec"
# the build type exists and is the only way to include the source set
grep -q 'g7exec {' android/app/build.gradle || bad "android/app/build.gradle lacks the g7exec build type"
# no binary is committed into the source set
x=$(find $X/jniLibs -type f ! -name .gitkeep 2>/dev/null); [ -z "$x" ] || { bad "a binary is committed under $X/jniLibs:"; echo "$x"; }
# T7: independent readback / wb-verify options: default OFF, set only when asked, not remembered
grep -q 'static volatile boolean gpuReadback = false, wbVerify = false, gammaApply = false, msLocalReadForce = false;' "$CB" && grep -q 'if (gpuReadback) env.put("LAGFX_GPU_READBACK", "1");' "$CB" && grep -q 'if (wbVerify) env.put("LAGFX_WB_VERIFY", "1");' "$CB" && [ "$(grep -c 'env.put("LAGFX_GPU_READBACK"' "$CB")" = 1 ] || bad "G7CloneBoot: readback/wb-verify must default OFF and be set only to 1, only when asked"
# gamma apply / MS local-read force: default OFF, set only to 1, only when asked, inherited values removed first
grep -q 'if (gammaApply) env.put("LAGFX_GAMMA_APPLY", "1");' "$CB" && grep -q 'if (msLocalReadForce) env.put("LAGFX_VK_FORCE_MS_LOCAL_READ", "1");' "$CB" && [ "$(grep -c 'env.put("LAGFX_GAMMA_APPLY"' "$CB")" = 1 ] && [ "$(grep -c 'env.put("LAGFX_VK_FORCE_MS_LOCAL_READ"' "$CB")" = 1 ] && grep -q 'env.remove("LAGFX_GAMMA_APPLY"); env.remove("LAGFX_VK_FORCE_MS_LOCAL_READ");' "$CB" || bad "G7CloneBoot: gamma-apply / ms-local-read-force must default OFF, be set only to 1, only when asked, and inherited values removed"
# mapped-surface release switch / write-shadow ledger (docs/research/mapped-release-switch.md): both default OFF, set only to 1, only when asked, inherited values removed first, checkboxes unchecked and not remembered, both named in the g7-gpu-options note
grep -q 'static volatile boolean mappedRelease = false, writeShadow = false;' "$CB" && grep -q 'if (mappedRelease) env.put("LAGFX_ARM64_MAPPED_RELEASE", "1");' "$CB" && grep -q 'if (writeShadow) env.put("LAGFX_ARM64_WRITE_SHADOW", "1");' "$CB" && [ "$(grep -c 'env.put("LAGFX_ARM64_MAPPED_RELEASE"' "$CB")" = 1 ] && [ "$(grep -c 'env.put("LAGFX_ARM64_WRITE_SHADOW"' "$CB")" = 1 ] && grep -q 'env.remove("LAGFX_ARM64_MAPPED_RELEASE"); env.remove("LAGFX_ARM64_WRITE_SHADOW");' "$CB" && grep -q 'note.append("mapped_release="' "$CB" || bad "G7CloneBoot: mapped-release / write-shadow must default OFF, be set only to 1, only when asked, inherited values removed, and named in the options note"
grep -q 'mrc.setChecked(false)' "$A" && grep -q 'wsc.setChecked(false)' "$A" && ! grep -qE '(mrc|wsc).*(KEY_|opts\.)' "$A" || bad "mapped-release / write-shadow checkboxes must default unchecked and not be remembered"
grep -q 'rbc.setChecked(false)' "$A" && grep -q 'wvc.setChecked(false)' "$A" && ! grep -qE '(rbc|wvc).*(KEY_|opts\.)' "$A" || bad "readback/wb-verify checkboxes must default unchecked and not be remembered"
# E4 boot-environment export (default OFF, read-only): the launcher passes --boot-env-export only from the validated field, never for the direct boot; the checkbox starts unchecked and is not remembered; the runner exports from the descriptors that
# hv_clone_open checked (O_RDONLY), BEFORE any machine/config exists, through host/g7_bootenv.h, which has no write/create/delete call and never prints the ECID
grep -q 'static volatile boolean bootEnvExport = false;' "$CB" || bad "G7CloneBoot: bootEnvExport must default to OFF"
[ "$(grep -c 'cmd.add("--boot-env-export")' "$CB")" = 1 ] && grep -q 'if (exportNow) cmd.add("--boot-env-export");' "$CB" || bad "G7CloneBoot: --boot-env-export must be added in exactly one place, only when the export switch is ON"
grep -q 'if (exportNow && direct) return new Start(false' "$CB" || bad "G7CloneBoot: the export must be refused for the direct boot before anything starts"
grep -q 'final CheckBox bec = shortBox(' "$A" && grep -q 'bec.setChecked(false)' "$A" && ! grep -qE 'bec\.(setChecked\((true|opts)|.*opts\.(getBoolean|edit))|opts\.[a-zA-Z]*\([^;]*bec' "$A" || bad "the boot-environment export checkbox must start unchecked and must not be remembered"
[ "$(grep -c 'G7CloneBoot.bootEnvExport = bec.isChecked()' "$A")" = 1 ] && grep -q 'G7CloneBoot.bootEnvExport = false;' "$A" || bad "the activity must set bootEnvExport from the checkbox once and clear it before a direct start"
BE=host/g7_bootenv.h
[ -f "$BE" ] || bad "$BE is missing"
x=$(grep -nE '\b(write|pwrite|pwritev|writev|ftruncate|truncate|unlink|unlinkat|rename|renameat|remove|mkdir|symlink|link|fsync|fdatasync|fopen|freopen|popen|system|socket|connect)[[:space:]]*\(|O_WRONLY|O_RDWR|O_CREAT|O_TRUNC|O_APPEND' $BE | grep -v '^[0-9]*:[[:space:]]*/[*]' | grep -v 'what it does NOT\|has no write call'); [ -z "$x" ] || { bad "$BE has a write/create/delete/network call:"; echo "$x"; }
grep -q 'open(in->rom_path, O_RDONLY' $BE || bad "$BE: the ROM must be opened read-only"
x=$(grep -nE '\bopen[[:space:]]*\(' $BE | grep -v 'O_RDONLY' | grep -v '^[0-9]*:[[:space:]]*/[*]'); [ -z "$x" ] || { bad "$BE has an open() that is not O_RDONLY:"; echo "$x"; }
grep -q 'g7be_data_diag(c, nx, &f, tag, idx)' $BE && grep -q '#define G7BE_DATA_LINES' $BE && grep -q 'data-diag-end lines=' $BE && grep -q 'g7be_lp_fields(c, w, f, d, fi++)' $BE || bad "$BE: the Data-volume targeted lookup (own line budget, end line) and the LocalPolicy field decoder must stay wired in"
x=$(sed -n '/^#define G7BE_DATA_LINES/,/^static void g7be_volume/p' $BE | grep -nE 'g7be_dfs|g7be_dd_collect\(&D, 2,'); [ -z "$x" ] || { bad "$BE: the Data volume must not be enumerated from its root:"; echo "$x"; }
# lossless Data-volume text extraction: chunked escaped lines + per-file textsum with the sha256 of all stored bytes stay wired in (no 400-character cut, no '.' replacement); the reassembly tool exists, is run by the host test and executes/imports nothing from a log
grep -q 'data-diag-textsum file=%s path=%s size=' $BE && grep -q 'g7be_dd_fullsha(D, e->id, in->size' $BE && grep -q '#define G7BE_DATA_CHUNK 360u' $BE && grep -q 'part=%u/%u' $BE && ! grep -q 'G7BE_DATA_LINE_LEN\|g7be_dd_sanitize' $BE || bad "$BE: the Data-volume text must stay lossless (360-byte parts, textsum with the whole-file sha256), without the old 400-character cut"
RT=tools/g7-diag-reassemble.py
[ -f "$RT" ] && [ -f tests/test_g7_diag_reassemble.py ] && grep -q 'g7-diag-reassemble.py' tools/g7-bootenv-test.sh && grep -q 'test_g7_diag_reassemble.py' tools/g7-bootenv-test.sh || bad "$RT, its unit test and their call in tools/g7-bootenv-test.sh must exist"
x=$(grep -nE '\b(eval|exec|__import__|importlib|subprocess|os\.system|os\.popen|pickle|marshal|ctypes)\b' $RT | grep -v '^[0-9]*:[[:space:]]*#' | grep -v 'executed, imported'); [ -z "$x" ] || { bad "$RT must not execute or import anything from a log:"; echo "$x"; }
x=$(grep -nE 'g7be_emit\([^;]*(ecid|ECID)[^;]*%' $BE | grep -v 'ecid_tag\|ecid_bytes_inside\|ecid_hex'); [ -z "$x" ] || { bad "$BE prints something named ecid:"; echo "$x"; }
[ "$(grep -c 'g7be_export(&bin)' $R)" = 2 ] || bad "$R: exactly two g7be_export calls (the --boot-env-export branch and boot_env_auto_phase)"
[ "$(grep -c 'boot_env_auto_phase(' $R)" = 3 ] || bad "$R: boot_env_auto_phase must be defined once and called twice (before the machine, after the confirmed stop)"
grep -q 'cmd.add("--boot-env-auto")' "$CB" || bad "G7CloneBoot: --boot-env-auto must be passed only from the validated field"
grep -q 'static volatile boolean bootEnvAuto = false;' "$CB" || bad "G7CloneBoot: bootEnvAuto must default to OFF"
l1=$(grep -n 'if (g_boot_env_export) {' $R | head -1 | cut -d: -f1); l2=$(grep -n 'hv_runner_make_config(&cfg' $R | head -1 | cut -d: -f1); l0=$(grep -n 'hv_clone_open(clone_dir' $R | head -1 | cut -d: -f1)
{ [ -n "$l0" ] && [ -n "$l1" ] && [ -n "$l2" ] && [ "$l0" -lt "$l1" ] && [ "$l1" -lt "$l2" ]; } || bad "$R: the export branch must come after the clone check (hv_clone_open) and before hv_runner_make_config / hv_vm_create"
grep -q 'g_boot_env_export && direct' $R || bad "$R: --boot-env-export must be refused together with --direct"
grep -q '.disk_fd = cl.disk_fd, .aux_fd = cl.aux_fd' $R || bad "$R: the export must read the descriptors that hv_clone_open checked (cl.disk_fd, cl.aux_fd)"

# the long-run (macOS install) preset must switch every diagnostic spinner OFF (the write-back audit once stayed on from a saved choice and cost ~470 s of hashing per run). Since APP-001 the presets are rows of the
# settings table G7BootProfile: each of the seven must have the OFF / default value there, must not be overridden by the preset and must not be in its "keep the person's choice" list (the values it leaves are run in G7BootProfileTest)
BP=$XJ/G7BootProfile.java; PRE=$(grep 'preset("장시간 실행(제한 없음·게스트 인터넷 켜짐)"' $BP); [ -n "$PRE" ] || bad "the long-run preset is missing from the settings table"
for kv in cpu=2 loglvl=info wbd=0 dv=0 ln=0 wa=0 fps=0; do k=${kv%%=*}; grep -qE "\{\"$k\", \"[^\"]*\", \"${kv#*=}\"," $BP || bad "the settings table does not default $k to ${kv#*=}"
  echo "$PRE" | grep -qE "[\" ]$k(=|[ \"])" && bad "the long-run preset overrides or keeps $k"; done
# the single settings table: every key is bound to a control in the activity, exactly once, and the presets / reset / log come from the table
for k in $(sed -n '/String\[\]\[\] SPEC = {/,/^    };/p' $BP | grep -oE '\{"[a-z0-9]+", "' | cut -d'"' -f2); do [ "$(grep -o "pf.put(\"$k\"," "$A" | wc -l)" = 1 ] || bad "setting $k of G7BootProfile must be bound to one control in the activity"; done
grep -q 'G7BootProfile.presets()' "$A" && grep -q 'G7BootProfile.apply(p.set, pf)' "$A" && grep -q 'G7BootProfile.verify(pv, pb.environment(), c)' $XJ/G7CloneBoot.java && grep -q 'G7BootProfile.logLines(profileValues, profileMismatch)' $XJ/G7CloneBoot.java || bad "presets, the check before the process starts and the log lines must come from G7BootProfile"

# the guest-reboot auto-restart belongs to the run service's controller: the screen registers the person's options and shows state, it never decides or starts a restart
ACT=$XJ/G7ExecActivity.java
! grep -qE 'restartPolicy|\.decide\(|restartCloneBoot|G7RestartPolicy' "$ACT" || bad "the activity must not decide or start an automatic restart (the run service's controller owns it)"
[ "$(grep -c 'G7CloneBoot.start(' "$ACT")" = 1 ] || bad "the activity must have exactly one clone-boot start (the person's own); a restart start there would be a second path"
grep -q 'restart().register(' "$ACT" && grep -q 'restart().cancel()' "$ACT" || bad "the activity must register the person's start options with the controller and cancel through it"
grep -q 'RESTART.tick()' $XJ/G7RunService.java && grep -q 'RESTART.waiting()' $XJ/G7RunService.java || bad "the run service must drive the controller and count a waiting restart as live"

# the runner scrubs every HV_* variable, so an experiment switch put in the environment under an HV_ name never reaches the machine (2026-12-22: HV_TLBI_SYNC_SINGLE was removed); the launcher must use a G7_ name that the runner applies after the scrub
! grep -nE 'env\.put\("HV_' $XJ/G7CloneBoot.java >/dev/null || bad "the launcher must not put an HV_* variable in the runner environment (the runner scrubs it); pass a G7_* name that the runner applies after its scrub"
grep -q 'G7_TLBI_SYNC_SINGLE' host/ui_runner_vm_clone.c && grep -q 'g7-hv-knobs' host/ui_runner_vm_clone.c || bad "the runner must apply G7_TLBI_SYNC_SINGLE after its scrub and print g7-hv-knobs"
[ $fail = 0 ] && echo "OK  G7 execution launcher source rules (switch off, one process creation, no ECID on a command line, no delete/move, not in the general source set)"
exit $fail

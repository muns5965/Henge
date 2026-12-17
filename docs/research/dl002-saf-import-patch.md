# DL-002: importing an existing IPSW (SAF picker) - patch NOT applied

Status: the native program part and `IpswDownload.importFrom` are implemented and tested on the host (see "What exists"). The Android UI part below uses
`android.*` classes (Activity, SAF, ContentResolver, ParcelFileDescriptor) and could **not be compile-checked in this sandbox** (no `android.jar`), so it is
written as a patch only and is **not applied**. `git apply --check` passes against the tree of this branch (agentB-instr002), which checks the text, not the Java.

## What exists (applied, host-tested)

| Piece | Where | Tested by |
|---|---|---|
| `ipsw_dl_import()`: copy to `NAME.import`, SHA-256 computed from the bytes written, size checked before and after, `rename` to `NAME` only if size and SHA-256 match; every failure / refusal / cancel removes `NAME.import` and changes nothing else (final file, `.part`, `.meta`) | `host/ipsw_dl.c`, `host/ipsw_dl.h` | `tests/test_ipsw_import.py` (`tools/ipswdl-test.sh`) |
| CLI: `ipsw_dl --dir DIR --import-from PATH` and `--import-fd N` (no network; the compiled-in size and SHA-256 decide, so the shipped build can only ever install the real IPSW) | `tests/ipsw_dl_tool.c` | same |
| `IpswDownload.importFrom(String src, Listener)` (command line `--dir DIR --import-from SRC`, same Result codes, per-run log with `mode=import`) | `android/app/src/main/java/dev/muns/hengeprobe/IpswDownload.java` | `tests/java/IpswImportTest.java` (`tools/ipswdl-log-test.sh`) |

Behaviour the tests pin down (synthetic 6 MiB files only): right file installed with exact bytes and mode 0600; wrong content / short / long / empty / directory / `/dev/null` /
hard link of the installed file / the partial file as source refused or rejected with the old file's bytes, inode and mtime unchanged; no space for a second copy refused before a
byte is written; SIGTERM mid-copy exits 8 and removes the temporary copy; a stale `NAME.import` from a crash is overwritten; the downloader's lock is respected; `.part` and `.meta`
are byte-, inode- and mtime-identical after success, failure and refusal; an inherited descriptor (`--import-fd`) and a `/proc/<pid>/fd/<n>` path work; the normal downloader
accepts the imported file (verifies it, sends nothing).

## What the patch below adds (UI, not applied)

A button "이미 있는 IPSW 가져오기" in the "설치 파일 준비" dialog (shown only when the IPSW is missing), the system file picker (`ACTION_OPEN_DOCUMENT`, nothing read until the person
picks), a size check from `OpenableColumns.SIZE` and a free-space check before anything is copied, the document opened with `openFileDescriptor(uri, "r")` and kept open while the
program runs, handed to it as `/proc/<this pid>/fd/<n>`, progress / cancel through the existing `prepShow` / `prepStop` / `prepDl` machinery, and result texts for success, SHA-256
mismatch, cancel, and "the program could not open the document".

## Must be checked on a device before this is trusted (not verifiable here)

1. Can the separate `libipswdl.so` process open `/proc/<parent pid>/fd/<n>` of the app (same uid, same SELinux domain, ptrace access check for the magic link)? If not, the program
   answers `RESULT 2 cannot open the source file`, and the patch shows the "move the file into the app folder" text; the fallback (method B of the register) is to let the person put
   the file in the app's own folder (`--import-from` with a normal path works as is).
2. What kind of descriptor does the document provider give (`fstat`): the program accepts only regular files (`S_ISREG`) whose size is exactly 16,814,137,790 bytes. A provider that
   hands out a pipe or a proxy descriptor is refused ("not a regular file"); that would need a different design (copy in Java with `MessageDigest`, then a verify-and-install step).
3. Read speed through the picker's descriptor (FUSE / MediaProvider) and the SHA-256 speed of `mbedtls` software SHA-256 on the phone (the copy is bound by the slower of the two;
   an ARMv8 SHA-256 path would help both the import and the existing verify).
4. 17.4 GiB of free space is needed at the moment of the copy (the old file, if any, stays until the new one is verified).

## Patch (apply with `git apply`, from the repository root)

```diff
--- a/android/app/src/g7exec/java/dev/muns/hengeprobe/(launcher) activity.java
+++ b/android/app/src/g7exec/java/dev/muns/hengeprobe/(launcher) activity.java
@@ -36,7 +36,7 @@
     private Button start, cancel, refresh, share, copy, isolate, netStart, netStop, netShare, delSel, delAll, delCur, delClone, cloneBtn, cloneFromBtn, diagCloneBtn, cbtn, directBtn, cbStop, cbShare, cbLagfx, cbFrame, cbCapture, auxBtn, cbCopy, cbDump;
     private File pendingExport;   // the ZIP the user is about to save with the system file picker
     private List<G7LogExport.Item> pendingLogItems; private boolean pendingLogZip; private String pendingLogName;   // a log export waiting for the save window (G7LogExport)
-    private static final int REQ_SAVE_ZIP = 77, REQ_EXT_DRIVER = 78, REQ_SAVE_LOG = 79;
+    private static final int REQ_SAVE_ZIP = 77, REQ_EXT_DRIVER = 78, REQ_SAVE_LOG = 79, REQ_IMPORT_IPSW = 80;
     private TextView cbMon; private ScrollView cbScroll;
     // UI-stability state (research/g7-ui-fix). uiPaused: the person froze the live monitor/picture/log; the VM and the run-state polls keep going. The fixed dock holds the input controls outside the scrolling page.
     private volatile boolean uiPaused; private CheckBox cbPause; private LinearLayout inputPanel; private ScrollView inputScroll; private Button inputToggle, cbBig; private TextView injMsg;
@@ -2540,6 +2540,11 @@
 
     @Override protected void onActivityResult(int req, int res, Intent data) {
         super.onActivityResult(req, res, data);
+        if (req == REQ_IMPORT_IPSW) {
+            if (res != RESULT_OK || data == null || data.getData() == null) { status.setText("IPSW 가져오기를 취소했습니다."); return; }
+            runIpswImport(data.getData());
+            return;
+        }
         if (req == REQ_EXT_DRIVER) {
             if (res != RESULT_OK || data == null || data.getData() == null) { status.setText("외부 드라이버 추가를 취소했습니다."); return; }
             final Uri src = data.getData(); status.setText("외부 드라이버 파일을 검사하는 중…");
@@ -2967,6 +2972,11 @@
         box.addView(labelRow("IPSW 다운로드 연결 수(다음 다운로드부터 적용, 저장됨)", connSp));
         if (missing) box.addView(ok);
         final AlertDialog[] dref = new AlertDialog[1];
+        if (!pf.ipsw) {   // DL-002: the IPSW is missing but the person may already have it on the phone: copy it in (SHA-256 is computed while copying; installed only if it is the expected file)
+            Button imp = new Button(this); imp.setAllCaps(false); imp.setText("이미 있는 IPSW 가져오기 (파일 선택, 복사하며 SHA-256 확인)");
+            imp.setOnClickListener(v -> { dref[0].dismiss(); pickIpswToImport(); });
+            box.addView(imp);
+        }
         if (pf.ipsw) {   // the IPSW exists: check it or fetch a fresh copy (the old file is replaced only after the new one is verified)
             Button chk = new Button(this); chk.setAllCaps(false); chk.setText("IPSW 무결성 검사 (네트워크 없음)"); chk.setOnClickListener(v -> { dref[0].dismiss(); runIpswJob(false); });
             Button redl = new Button(this); redl.setAllCaps(false); redl.setText("IPSW 다시 받기 (새 폴더에 받아 검증 후 교체)"); redl.setOnClickListener(v -> { dref[0].dismiss(); confirmRedownload(); });
@@ -2983,6 +2993,67 @@
         dlg.show();
     }
 
+    /** DL-002: lets the person choose an IPSW file they already have (the system file picker; nothing is read until they choose). */
+    private void pickIpswToImport() {
+        if (prepRunning) return;
+        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT); i.addCategory(Intent.CATEGORY_OPENABLE); i.setType("*/*");
+        try { startActivityForResult(i, REQ_IMPORT_IPSW); } catch (RuntimeException e) { status.setText("파일 선택 창을 열 수 없습니다: " + e.getClass().getSimpleName()); }
+    }
+
+    /** DL-002: the chosen document is opened here (the app holds the descriptor) and libipswdl.so, a separate process of this app, reads it through /proc/<this pid>/fd/<n> while it copies it
+     *  to ipsw.import in the app folder and computes the SHA-256. Only a file of the expected size AND SHA-256 is renamed to the IPSW name; every failure or stop removes the copy and leaves
+     *  an existing IPSW and any partial download exactly as they were. Needs the size of the folder's free space for a whole second copy (about 17.4 GiB). */
+    private void runIpswImport(final Uri src) {
+        if (prepRunning) return;
+        final File exe = new File(nativeDirRef, "libipswdl.so");
+        if (!exe.exists()) { status.setText("libipswdl.so가 이 APK에 없습니다."); return; }
+        final (launcher).Preflight pf0 = pfCache;
+        if (pf0 != null && pf0.pending) { status.setText("격리 작업이 끝나지 않은 상태라 IPSW 가져오기를 하지 않았습니다. 복구를 먼저 끝내세요."); return; }
+        final long expect = 16814137790L;
+        long size = -1;
+        try (android.database.Cursor c = getContentResolver().query(src, new String[] { android.provider.OpenableColumns.SIZE }, null, null, null)) {
+            if (c != null && c.moveToFirst() && !c.isNull(0)) size = c.getLong(0);
+        } catch (RuntimeException ignored) { }
+        if (size >= 0 && size != expect) { status.setText("고른 파일의 크기가 " + size + "바이트입니다. 이 앱이 쓰는 IPSW는 " + expect + "바이트입니다. 다른 파일이라 복사하지 않았습니다."); return; }
+        final String lowWarn = G7Storage.lowSpaceWarning(expect + 1073741824L, privDir.getUsableSpace());
+        if (lowWarn != null) { status.setText(lowWarn + " 아무것도 복사하지 않았고 기존 파일은 그대로입니다."); return; }
+        prepRunning = true; prepCancel = false;
+        prepBtn.setVisibility(View.GONE); prepText.setVisibility(View.VISIBLE); prepStop.setVisibility(View.VISIBLE); prepStop.setEnabled(false);
+        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
+        final File vmDir = privDir;
+        new Thread(() -> {
+            final IpswDownload d = new IpswDownload(exe, vmDir); d.setLog(getFilesDir(), ipswLogCtx()); prepDl = d;
+            runOnUiThread(() -> prepStop.setEnabled(true));
+            final String head = "IPSW 가져오는 중 (앱 저장소로 복사하며 SHA-256 계산, 네트워크 없음, 기존 파일·이어받기 파일은 건드리지 않음)\n";
+            prepShow(head);
+            final Meter mt = new Meter(0); final long[] lastUi = {0};
+            IpswDownload.Result r;
+            try (android.os.ParcelFileDescriptor pfd = getContentResolver().openFileDescriptor(src, "r")) {   // stays open until the program ends
+                if (pfd == null) throw new IOException("openFileDescriptor returned null");
+                r = d.importFrom("/proc/" + android.system.Os.getpid() + "/fd/" + pfd.getFd(), new IpswDownload.Listener() {
+                    @Override public void onProgress(long dn, long total) {
+                        long now = System.currentTimeMillis(); if (now - lastUi[0] < 1000 || total <= 0) return; lastUi[0] = now;
+                        prepShow(head + mt.line(dn, total));
+                    }
+                    @Override public void onLine(String line) { }
+                });
+            } catch (IOException | RuntimeException e) { r = new IpswDownload.Result(); r.code = -1; r.text = "선택한 파일을 열 수 없습니다: " + e.getClass().getSimpleName(); }
+            prepDl = null;
+            String res;
+            if (r.code == 0) res = "✔ IPSW를 복사하고 SHA-256을 확인해 설치했습니다.";
+            else if (r.code == 6) res = "✖ 크기는 맞지만 SHA-256이 기대값과 다릅니다. 이 앱이 쓰는 IPSW가 아니거나 손상된 파일입니다. 설치하지 않았고 복사본은 지웠습니다.";
+            else if (r.code == 8 || prepCancel) res = "• 가져오기를 중단했습니다. 복사본은 지웠고 기존 파일은 그대로입니다.";
+            else if (r.code == 2 && r.text.contains("cannot open the source")) res = "✖ 프로그램이 선택한 파일을 직접 열지 못했습니다(" + r.text + "). 파일을 앱 전용 폴더에 옮긴 뒤 다시 시도하는 방법이 필요합니다. 아무것도 바꾸지 않았습니다.";
+            else res = "✖ 코드 " + r.code + ": " + r.text + "\n기존 IPSW와 이어받기 파일은 그대로입니다.";
+            final String result = res;
+            prepRunning = false;
+            runOnUiThread(() -> {
+                getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
+                prepStop.setVisibility(View.GONE); prepText.setText(result); prepShown = result; stepsShown = ""; refreshSteps(); refreshIpswLog();
+            });
+        }, "g7-ipsw-import").start();
+    }
+
     private void confirmRedownload() {
         final CheckBox ok = new CheckBox(this); ok.setText("Apple 서버에서 약 15.7 GiB를 다시 받는 것에 동의합니다."); ok.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
         LinearLayout box = new LinearLayout(this); box.setOrientation(LinearLayout.VERTICAL); int pd = (int) (16 * getResources().getDisplayMetrics().density); box.setPadding(pd, pd, pd, 0);
```

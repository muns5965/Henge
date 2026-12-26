package dev.muns.hengeprobe;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.util.TypedValue;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.ImageView;
import android.widget.CheckBox;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.IOException;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;

/**
 * [G7-EXEC] Only in the g7exec build (never in the general APK). Shows what is there (files only: the binary is NOT executed to find out), and starts the G7 execution build
 * only through G7ExecLauncher, which refuses while the build's start switch is off (g7exec) and otherwise needs the person's consent (a checked box; nothing is typed) and the built-in IPSW SHA-256, which the runner verifies against the stored file.
 * No Intent extras are read. The ECID is never shown.
 */
public class G7ExecActivity extends Activity {
    private TextView status, log, summary;
    private CheckBox consent, isoConsent, netConsent;
    private android.widget.ProgressBar cloneBar;
    private Button start, cancel, refresh, share, copy, isolate, netStart, netStop, netShare, delSel, delAll, delCur, delClone, cloneBtn, cloneFromBtn, diagCloneBtn, cbtn, directBtn, cbStop, cbShare, cbLagfx, cbFrame, cbCapture, auxBtn, cbCopy, cbDump;
    private File pendingExport;   // the ZIP the user is about to save with the system file picker
    private List<G7LogExport.Item> pendingLogItems; private boolean pendingLogZip; private String pendingLogName;   // a log export waiting for the save window (G7LogExport)
    private static final int REQ_SAVE_ZIP = 77, REQ_EXT_DRIVER = 78, REQ_SAVE_LOG = 79, REQ_IMPORT_IPSW = 80;
    private TextView cbMon; private ScrollView cbScroll;
    // UI-stability state (research/g7-ui-fix). uiPaused: the person froze the live monitor/picture/log; the VM and the run-state polls keep going. The fixed dock holds the input controls outside the scrolling page.
    private volatile boolean uiPaused; private CheckBox cbPause; private LinearLayout inputPanel; private ScrollView inputScroll; private Button inputToggle, cbBig; private TextView injMsg;
    private String cbMonShown = "", cbNoteShown = "", logShown = "";
    private TextView auxOut;
    // Restart after a guest SYSTEM_RESET: owned by the run service's controller (same clone, same options, only a confirmed clean stop, loop limit); this screen registers the options and shows its state.
    // (the restart decision and start live in the run service's G7RestartController; this screen registers the person's options and only shows its state)
    // step card + folded details (the install screen shows only what is needed; everything else lives in `adv`)
    private LinearLayout ipswLogBox; private TextView ipswLogText; private Button ipswLogView, ipswLogExport; private volatile File ipswLogFile;   // the IPSW download failure box (IpswRunLog)
    private TextView stepsText; private android.widget.ProgressBar stepBar; private String stepsShown = ""; private Button restoreBtn, recExpBtn; private LinearLayout storageBox; private Button storageToggle; private TextView cloneHint; private volatile int cloneCountCache = 0, cowCountCache = 0; private Button advToggle, prepBtn, prepStop, autoBootBtn; private LinearLayout adv, dockView; private TextView prepText; private volatile IpswDownload prepDl; private volatile boolean prepRunning, prepCancel; private String prepShown = "";
    private static int indexOfSeconds(int sec) { for (int i = 0; i < G7CloneBoot.RUN_SECONDS_CHOICES.length; i++) if (G7CloneBoot.RUN_SECONDS_CHOICES[i] == sec) return i; return 0; }
    private ImageView cbImage; private TextView cbImageNote; private Object cbShownFrame;
    // integ7b T9: the live picture is the runner's full-resolution file (G7FrameFile), read into ONE reused Bitmap; the hex FRAME line is only a diagnostic text
    private final G7FrameFile.Reader cbReader = new G7FrameFile.Reader();
    private final G7FrameFile.AutoRefresh cbAutoPolicy = new G7FrameFile.AutoRefresh(); private CheckBox cbAuto;   // live refresh: default OFF, not remembered
    private android.graphics.Bitmap cbBitmap; private android.graphics.drawable.BitmapDrawable cbDrawable;
    private G7FrameFile.Info cbShownInfo; private long cbLastReadMs; private int cbShownW, cbShownH; private String cbFileNote = "";
    private static volatile boolean cloneCancel;   // static: the copy thread outlives the Activity; a recreated Activity's cancel button must still reach it
    private TextView storageInfo;
    // file checks (preflight with the ROM check, storage sizes, summary) run on this one worker thread, never on the screen thread; results are posted back
    private final java.util.concurrent.ExecutorService bg = java.util.concurrent.Executors.newSingleThreadExecutor(r -> { Thread t = new Thread(r, "g7-ui-bg"); t.setDaemon(true); return t; });
    private final java.util.concurrent.atomic.AtomicBoolean stepsBusy = new java.util.concurrent.atomic.AtomicBoolean(); private volatile boolean stepsAgain;
    private volatile boolean originValidCache = false;   // G7Clone.validateOriginal() == null: the install pair's FILES (not just the state flag) are consistent, so the G7 restore can be skipped
    private volatile G7ExecLauncher.Preflight pfCache; private volatile G7UiPolicy.PairAction pairCache = G7UiPolicy.PairAction.NONE; private volatile String usageCache = ""; private Button isoMain; private ScrollView svMain; private LinearLayout runScreen; private TextView runTitle, runStages; private android.widget.ProgressBar runBar; private boolean runScreenWanted; private String runShown = "";   // the restore screen is a display layer over the same activity: the run/stop logic is untouched
    private LinearLayout archiveBox;
    private final List<CheckBox> archiveBoxes = new ArrayList<>();
    private final List<CheckBox> forceBoxes = new ArrayList<>();   // folders with an unknown state but real data: deletable only through the detail dialog
    private Button delForce;
    private File privDir, nativeDirRef, extDirRef;
    /** The space a file really occupies (allocated blocks), not its 128 GiB logical size. */
    private static final G7Storage.Sizer SIZER = f -> { try { return android.system.Os.stat(f.getPath()).st_blocks * 512L; } catch (android.system.ErrnoException e) { throw new IOException(e.getMessage()); } };
    static { G7CloneHistory.sizer = SIZER; }
    // No run state lives in this Activity: G7ExecLauncher.current() is the one source, so a recreated screen (rotation, back and forth) sees and can cancel the same process.

    @Override
    protected void onDestroy() { stopUiWatchdog(); bg.shutdownNow(); cbFrameExec.shutdownNow(); G7PipeRepro.cancelActive("activity destroyed"); if (cloneDlg != null) { try { cloneDlg.dismiss(); } catch (RuntimeException ignored) { } cloneDlg = null; } super.onDestroy(); }

    @Override
    protected void onCreate(Bundle b) {
        G7CrashLog.install(getFilesDir());   // an uncaught Java exception is written to g7_app_crash.txt before the process dies
        final String prevCrash = G7CrashLog.lastEntry(getFilesDir(), 1500) + (G7CrashLog.steps(getFilesDir()).isEmpty() ? "" : "\n마지막 부팅 시작 단계:\n" + G7CrashLog.steps(getFilesDir()));   // shown once the layout exists (below)
        super.onCreate(b);
        // every boot start of this Activity writes the Android model / SoC into the VM log's g7-run-config ("device="): a raw g7_cboot log alone then says which tablet ran it
        G7CloneBoot.deviceTag = G7GpuIdentity.deviceTag(android.os.Build.MANUFACTURER, android.os.Build.MODEL, android.os.Build.VERSION.SDK_INT, android.os.Build.DEVICE, android.os.Build.HARDWARE,
                android.os.Build.VERSION.SDK_INT >= 31 ? android.os.Build.SOC_MANUFACTURER : null, android.os.Build.VERSION.SDK_INT >= 31 ? android.os.Build.SOC_MODEL : null);
        startUiWatchdog();
        if (b != null) {   // the system file picker can outlive this Activity (rotation, process death): the ZIP waiting to be saved is found again by its (validated) name
            String pz = b.getString("pendingExport");
            if (pz != null) pendingExport = G7ExecLauncher.logFile(getFilesDir(), pz);
        }
        if (android.os.Build.VERSION.SDK_INT >= 33 && checkSelfPermission(android.Manifest.permission.POST_NOTIFICATIONS) != android.content.pm.PackageManager.PERMISSION_GRANTED)
            requestPermissions(new String[]{android.Manifest.permission.POST_NOTIFICATIONS}, 7001);   // only so the foreground notice of a run is visible; the run works without it
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        final File ext = new File(getExternalFilesDir(null), "vm"), priv = new File(getFilesDir(), "vm");
        final File nativeDir = new File(getApplicationInfo().nativeLibraryDir);
        privDir = priv; nativeDirRef = nativeDir; extDirRef = ext;
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        int p = (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, 16, getResources().getDisplayMetrics());
        root.setPadding(p, p, p, p);
        final TextView titleV = add(root, "Henge G7 — macOS 설치", 20);
        quickInfo = add(root, "", 14);   // filled by onResume
        Button quickBoot = new Button(this); quickBoot.setText("▶ 부팅 시작"); root.addView(quickBoot);
        quickBoot.setOnClickListener(v -> { if (G7CloneBoot.hasLive() || !cbtn.isEnabled()) { status.setText("이미 실행 중이거나 재시작이 예약되어 있습니다."); return; } quickStart = true; confirmCloneBoot(); });
        Button quickExport = new Button(this); quickExport.setText("로그 내보내기 (실행이 끝난 뒤)"); root.addView(quickExport);
        quickExport.setOnClickListener(v -> chooseDumpExport());
        final TextView buildV = add(root, G7BuildInfo.line(BuildConfig.G7_HENGE_SHA, BuildConfig.G7_BUILD_TIME, BuildConfig.VERSION_CODE, BuildConfig.G7_LAGFX_SHA) + "  (눌러서 상세·복사)", 12);
        buildV.setOnClickListener(v -> {
            final String det = G7BuildInfo.detail(BuildConfig.G7_HENGE_SHA, BuildConfig.G7_LAGFX_SHA, BuildConfig.G7_BUILD_TIME, BuildConfig.G7_RUN_ID, BuildConfig.G7_BUILD_KIND, BuildConfig.VERSION_NAME, BuildConfig.VERSION_CODE, getPackageName());
            new AlertDialog.Builder(this).setTitle("빌드 정보").setMessage(det).setNegativeButton("닫기", null)
                    .setPositiveButton("복사", (d, w) -> { try { ((ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE)).setPrimaryClip(ClipData.newPlainText("henge-build-info", det)); status.setText("빌드 정보를 복사했습니다."); } catch (RuntimeException e) { status.setText("복사하지 못했습니다: " + e.getClass().getSimpleName()); } }).show();
        });
        final TextView descV = add(root, "시작하면: 128 GiB 희소 설치 디스크와 AUX를 이 앱의 개인 저장소에 만들고, 쓰기 가능한 가상 머신을 띄워 Apple 서명 서버(gs.apple.com 등)에 요청하며 복원을 진행합니다. 수 시간이 걸릴 수 있습니다. "
                + "화면을 켠 채 이 앱을 앞에 두세요. 취소하거나 시스템이 앱을 끝내도 미완성 쌍은 in_progress로 남고, 자동으로 재개·삭제·덮어쓰지 않습니다.", 13);
        summary = new TextView(this);
        summary.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        summary.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        summary.setPadding(0, 0, 0, 24);
        root.addView(summary);
        status = new TextView(this);
        status.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        status.setText("파일 상태를 확인하는 중…");
        statusWithPreflight("");
        root.addView(status);
        cloneBar = new android.widget.ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal); cloneBar.setMax(100); cloneBar.setVisibility(View.GONE); root.addView(cloneBar);
        final TextView ipswV = add(root, "IPSW: macOS 15.6.1 (24G90)\nSHA-256 무결성 검사: 자동. 시작할 때 앱이 파일의 SHA-256을 계산해 내장 참조값과 비교하고, 다르면 아무것도 만들지 않고 차단합니다(계산값과 참조값을 화면에 표시).", 13);
        consent = new CheckBox(this);
        consent.setText("설치 디스크·AUX 생성, 저장소 쓰기, Apple 서버 요청을 포함하는 실제 복원 실행에 동의합니다.");
        consent.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        root.addView(consent);
        start = new Button(this); start.setText("시작"); start.setEnabled(false); root.addView(start);
        consent.setOnCheckedChangeListener((v, on) -> { G7ExecLauncher.Run r = G7ExecLauncher.current(); start.setEnabled(on && (r == null || r.finished())); });
        cancel = new Button(this); cancel.setText("취소"); cancel.setEnabled(false); root.addView(cancel);
        refresh = new Button(this); refresh.setText("로그 새로고침"); root.addView(refresh);
        isoConsent = new CheckBox(this);
        isoConsent.setText("기존 설치 쌍(디스크·AUX·AUX 원본 복사·상태 파일)을 archives 폴더로 옮기는 데 동의합니다. 이름만 바꾸며 삭제·덮어쓰기·복사는 하지 않습니다.");
        isoConsent.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        root.addView(isoConsent);
        isolate = new Button(this); isolate.setText("기존 설치본 보관 / 끝나지 않은 보관 복구"); isolate.setEnabled(false); root.addView(isolate);
        isoConsent.setOnCheckedChangeListener((v, on) -> isolate.setEnabled(on));
        isolate.setOnClickListener(v -> {
            final java.util.function.IntSupplier st = () -> G7ExecLauncher.runnerStatus(android.os.Process.myPid(), getFilesDir());   // evaluated inside the start lock
            G7Isolation.Result r = G7Isolation.pending(priv) ? G7Isolation.recover(priv, st) : G7Isolation.isolate(priv, st);
            statusWithPreflight(r.message);
            isoConsent.setChecked(false);   // every isolation needs a fresh consent
            showSummary();
            if (!prevCrash.isEmpty()) status.post(() -> status.setText(status.getText() + "\n\n직전 앱 오류(g7_app_crash.txt):\n" + prevCrash));
        refreshStorage();
        });
        add(root, "[저장공간 관리] 격리된 설치 쌍과 지금 남아 있는 실패한 설치 쌍을 삭제해 공간을 확보합니다. 삭제는 되돌릴 수 없고, 확인 창에서 '삭제'를 눌러야만 실행됩니다(자동 삭제 없음). 지우는 것은 디스크·AUX·AUX 원본 복사·상태 파일·격리 메모뿐이며 ROM·IPSW·ECID·로그는 지우지 않습니다. 복원이 실행 중이면 삭제할 수 없고, 정상 설치가 끝난 디스크(state=done)는 지우지 않습니다.", 13);
        storageInfo = new TextView(this);
        storageInfo.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        root.addView(storageInfo);
        archiveBox = new LinearLayout(this);
        archiveBox.setOrientation(LinearLayout.VERTICAL);
        root.addView(archiveBox);
        delSel = new Button(this); delSel.setText("선택 삭제"); root.addView(delSel);
        delAll = new Button(this); delAll.setText("격리 파일 전체 삭제"); root.addView(delAll);
        delCur = new Button(this); delCur.setText("현재 실패한 설치 쌍 바로 삭제(격리하지 않음)"); root.addView(delCur);
        delForce = new Button(this); delForce.setText("내역 확인 후 삭제(상태 불명 + 데이터 남음)"); root.addView(delForce);
        delForce.setOnClickListener(v -> {
            final java.util.Map<String, String> tokens = new java.util.TreeMap<>(); final StringBuilder sb = new StringBuilder();
            for (CheckBox c : forceBoxes) if (c.isChecked()) { G7Storage.Item it = (G7Storage.Item) c.getTag(); tokens.put(it.name, it.forceToken()); sb.append("\n").append(it.name).append(" (상태 ").append(it.state).append(")").append(it.detail).append(it.measured ? "" : "\n  ※ 일부 크기를 측정하지 못해 실제 크기는 이보다 클 수 있음").append("\n"); }
            if (tokens.isEmpty()) { status.setText("'상태 불명 + 데이터 남음'으로 표시된 폴더를 선택하세요."); return; }
            new AlertDialog.Builder(this).setTitle("내역 확인 후 영구 삭제")
                    .setMessage("상태 파일을 읽을 수 없는데 디스크 데이터가 남아 있는 보관 폴더입니다. 정상 설치 원본인지 알 수 없습니다. 아래 파일만 영구 삭제하며 되돌릴 수 없습니다." + sb)
                    .setNegativeButton("취소", null)
                    .setPositiveButton("내역을 확인했고 삭제", (d, w) -> runDelete(() -> G7Storage.deleteArchivesForced(privDir, tokens, runnerSt(), SIZER).message)).show();
        });
        delSel.setOnClickListener(v -> {
            List<String> names = new ArrayList<>();
            for (CheckBox c : archiveBoxes) if (c.isChecked() && c.isEnabled()) names.add((String) c.getTag());
            if (names.isEmpty()) { status.setText("삭제할 보관 폴더를 선택하세요."); return; }
            confirmDeleteArchives(names);
        });
        delAll.setOnClickListener(v -> {
            List<String> names = new ArrayList<>();
            for (G7Storage.Item it : G7Storage.list(privDir, SIZER)) if (it.deletable) names.add(it.name);
            if (names.isEmpty()) { status.setText("삭제할 수 있는 격리 폴더가 없습니다."); return; }
            confirmDeleteArchives(names);
        });
        delCur.setOnClickListener(v -> confirmDeleteCurrent());
        delClone = new Button(this); delClone.setText("복제본 하나 삭제(vm/clones/, 설치 쌍은 그대로)"); root.addView(delClone);
        delClone.setOnClickListener(v -> confirmDeleteClone());
        cloneBtn = new Button(this); cloneBtn.setText("macOS 복제본 만들기 (독립 실행본 · 원본은 읽기만)"); root.addView(cloneBtn);
        cloneBtn.setOnClickListener(v -> confirmClone());
        cloneFromBtn = new Button(this); cloneFromBtn.setText("기존 복제본 복사 (그 복제본은 읽기만)"); root.addView(cloneFromBtn);
        cloneFromBtn.setOnClickListener(v -> confirmCloneFrom());
        diagCloneBtn = new Button(this); diagCloneBtn.setText("진단용 복제본 만들기 (복제본에만 부팅 로그 설정 · 원본 불변 확인)"); root.addView(diagCloneBtn);
        diagCloneBtn.setOnClickListener(v -> confirmDiagClone());
        cowMakeBtn = new Button(this); cowMakeBtn.setText("저용량 복제본 만들기 (COW · 디스크 복사 없음)"); root.addView(cowMakeBtn);
        cowMakeBtn.setOnClickListener(v -> confirmCowMake());
        cowResetBtn = new Button(this); cowResetBtn.setText("저용량 복제본 초기화 (변경분 삭제 + AUX 복원)"); root.addView(cowResetBtn);
        cowResetBtn.setOnClickListener(v -> confirmCowReset());
        recExpBtn = new Button(this); recExpBtn.setText("macOS 복구 모드 실행 (실험 · 저용량 복제본만)"); root.addView(recExpBtn);
        recExpBtn.setOnClickListener(v -> chooseRecoveryExp());
        Button recRestoreBtn = new Button(this); recRestoreBtn.setText("기존 부팅 설정 복원(백업에서 · 이 복제본의 NVRAM만)"); root.addView(recRestoreBtn);
        recRestoreBtn.setOnClickListener(v -> chooseRecoveryRestore());
        add(root, "[복제본 부팅] 검증된 복제본(vm/clones/)을 설치 단계가 아닌 일반 부팅으로 시험합니다. 이 복제본의 디스크·AUX만 쓰며 원본 설치 쌍은 사용하지 않습니다(최대 15분, 취소 가능). 화면이 나왔는지는 이 앱에서 '화면 프레임 수'와 부팅 단계 추정으로만 보입니다(실측 아님).", 13);
        cbtn = new Button(this); cbtn.setText("복제본 실행 (설정 보기·바꾸기)"); root.addView(cbtn);
        directBtn = new Button(this); directBtn.setText("원본 macOS 실행 (복제 없음 · 원본에 기록)"); root.addView(directBtn);
        cbStop = new Button(this); cbStop.setText("복제본 실행 중지"); cbStop.setEnabled(false); root.addView(cbStop);
        cbShare = new Button(this); cbShare.setText("복제본 부팅 로그 내보내기(전체 파일, ZIP/TXT)"); root.addView(cbShare);
        cbLagfx = new Button(this); cbLagfx.setText("lagfx(GPU) 로그 내보내기(전체 파일, ZIP/TXT)"); root.addView(cbLagfx);
        cbLagfx.setOnClickListener(v -> {   // the lagfx log NAMED by the newest run log (g7-lagfx-log:), never the newest lagfx file; no file for that run = an error text, not another run's log
            Object[] res = G7CloneBoot.lagfxLogOfNewestRun(getFilesDir());
            File f = (File) res[0];
            if (f == null) { status.setText("내보낼 GPU 로그가 없습니다.\n" + res[1]); return; }
            status.setText("내보내는 GPU 로그(이 실행 로그가 가리키는 파일), 기기 " + android.os.Build.MODEL + ":\n" + res[1]);
            chooseLogExport(java.util.Collections.singletonList(G7LogExport.snapshot(f)), "lagfx(GPU) 로그", false);
        });
        Button cbBoth = new Button(this); cbBoth.setText("부팅+GPU 로그 한 ZIP 내보내기(같은 실행 ID, 성능 CSV + 화면 PNG·index.txt 포함, 리소스 Blob 제외)"); root.addView(cbBoth);
        cbBoth.setOnClickListener(v -> {
            File cb = G7CloneBoot.newestCloneLog(getFilesDir());
            Object[] res = G7CloneBoot.lagfxLogOfNewestRun(getFilesDir());
            File lg = (File) res[0];
            String nm = G7LogExport.combinedName(cb);
            if (cb == null || nm == null) { status.setText("한 ZIP으로 내보낼 복제본 부팅 로그(g7_cboot_<번호>.txt)가 없습니다."); return; }
            List<G7LogExport.Item> items = G7LogExport.combinedItems(cb, lg, new File(getFilesDir(), "g7_perf_" + nm.substring("g7_run_".length(), nm.length() - 4)));
            { java.util.ArrayList<String> pn = new java.util.ArrayList<>(); items.addAll(G7LogExport.runPictureItems(dumpRoot(), cb, pn));   // the same run's screen pictures + index.txt (no resource blobs)
              G7LogExport.Item noteIt = G7LogExport.noteItem(getCacheDir(), pn); if (noteIt != null) items.add(noteIt); }
            chooseLogExport(items, "부팅+GPU 로그(" + items.size() + "개 파일" + (lg == null ? ", GPU 로그 없음" : "") + ")", true);
        });
        cbDump = new Button(this); cbDump.setText("실행 자료 내보내기(VM·GPU 로그 + GPU 덤프 + 분석 번들, 최신 실행 기본)"); root.addView(cbDump);
        cbDump.setOnClickListener(v -> chooseDumpExport());
        Button cbCrash = new Button(this); cbCrash.setText("앱 오류·종료 기록 내보내기 (부팅을 시작하지 못해도 가능, 한 ZIP)"); root.addView(cbCrash);
        cbCrash.setOnClickListener(v -> new AlertDialog.Builder(this).setTitle("앱 오류·종료 기록 ZIP")
                .setMessage("Java 오류 기록, 부팅 단계 기록, 시스템 종료 기록(네이티브 충돌 포함), 최근 VM 로그 3개, APK 빌드 정보를 한 ZIP으로 묶습니다. 아무것도 삭제하거나 바꾸지 않습니다.")
                .setNegativeButton("취소", null).setNeutralButton("파일로 저장", (d, w) -> buildCrashExport(true)).setPositiveButton("공유", (d, w) -> buildCrashExport(false)).show());
        Button pipeRepro = new Button(this); pipeRepro.setText("Pipeline repro (VM 없이)"); root.addView(pipeRepro);
        pipeRepro.setOnClickListener(v -> choosePipeRepro());
        Button extDrv = new Button(this); extDrv.setAllCaps(false); extDrv.setText("외부 GPU 드라이버 추가 (Vulkan 드라이버 .so 파일 · 검사 후 앱 안에 보관)"); root.addView(extDrv);
        extDrv.setOnClickListener(v -> {
            Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT); i.addCategory(Intent.CATEGORY_OPENABLE); i.setType("*/*");
            try { startActivityForResult(i, REQ_EXT_DRIVER); } catch (RuntimeException e) { status.setText("파일 선택 창을 열 수 없습니다: " + e.getClass().getSimpleName()); }
        });
        Button gpuCompat = new Button(this); gpuCompat.setText("GPU 호환 검사(그리기·Framebuffer Fetch·Subgroup, VM 부팅 없음)"); root.addView(gpuCompat);
        gpuCompat.setOnClickListener(v -> chooseGpuCompat());
        Button hwDiag = new Button(this); hwDiag.setText("하드웨어 진단 한 번에(ARM64 메모리 순서 · Vulkan 가시성 · 외부 메모리, VM 부팅 없음) + ZIP"); root.addView(hwDiag);
        hwDiag.setOnClickListener(v -> runHwDiag());
        cbCopy = new Button(this); cbCopy.setText("복제본 부팅 로그 끝부분 복사"); root.addView(cbCopy);
        add(root, "아래 상자는 '복제본 부팅'의 상태·로그입니다(복원 로그와 다름). 반복되는 USB 진단 줄은 화면에서만 묶어 보이며 로그 파일에는 모두 남습니다.", 12);
        cbMon = new TextView(this); cbMon.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11); cbMon.setTypeface(android.graphics.Typeface.MONOSPACE);
        cbMon.setFocusable(false); cbMon.setFocusableInTouchMode(false);   // live text: never selectable/focusable (a focused TextView scrolls the outer page on every setText); 'copy' button copies the log
        cbScroll = new ScrollView(this); cbScroll.addView(cbMon);
        cbScroll.setFocusable(false); cbScroll.setFocusableInTouchMode(false); cbScroll.setDescendantFocusability(android.view.ViewGroup.FOCUS_BLOCK_DESCENDANTS);
        cbScroll.setOnTouchListener((v, e) -> { v.getParent().requestDisallowInterceptTouchEvent(true); return false; });
        root.addView(cbScroll, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, (int) (getResources().getDisplayMetrics().density * 360)));
        cbFrame = new Button(this); cbFrame.setText("지금 화면 확인(러너에 요청)"); root.addView(cbFrame);
        cbCapture = new Button(this); cbCapture.setText("지금 단계별 프레임 캡처(옵션을 켠 실행만)"); root.addView(cbCapture);
        cbCapture.setOnClickListener(v -> { G7CloneBoot.Run r = G7CloneBoot.current(); if (r == null || r.finished()) status.setText("실행 중인 복제본 부팅이 없습니다."); else { String why = r.requestCapture(); status.setText(why != null ? "캡처 요청을 보내지 못했습니다: " + why : "캡처를 요청했습니다. 이 실행을 '단계별 프레임 캡처'를 켜고 시작했을 때만 저장됩니다. 결과는 러너 로그의 FRAME-CAPTURE 줄에 나옵니다(최대 8세트 / 400 MiB)."); } });
        cbFrame.setOnClickListener(v -> { G7CloneBoot.Run r = G7CloneBoot.current(); if (r == null || r.finished()) status.setText("실행 중인 복제본 부팅이 없습니다."); else { r.requestFrame(); status.setText("화면을 요청했습니다. 러너 응답이 아래(이미지 자리)에 표시됩니다. 화면이 아직 없으면 그 이유가 나옵니다."); } });
        cbAuto = shortBox("화면 자동 갱신 (기본 꺼짐, 기억 안 함; 켜면 약 5초마다 러너에 화면을 요청해 버튼 없이 갱신. 전체 해상도 사본을 읽으므로 4K에서는 요청마다 약 33 MB를 읽음)"); cbAuto.setChecked(false);
        cbAuto.setOnCheckedChangeListener((v, on) -> cbAutoPolicy.setOn(on)); root.addView(cbAuto);
        cbImage = new ImageView(this); cbImage.setAdjustViewBounds(false); cbImage.setFocusable(false);   // fixed reserved area: the page height never changes when a picture arrives
        root.addView(cbImage, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, (int) (getResources().getDisplayMetrics().density * 240)));
        cbBig = new Button(this); cbBig.setText("화면 크게 보기(현재 사본)"); cbBig.setAllCaps(false); root.addView(cbBig);
        cbBig.setOnClickListener(v -> showBigFrame());
        Button cbLive = new Button(this); cbLive.setText("실시간 전체 화면 (가로, 확대·이동, 터치 조작)"); cbLive.setAllCaps(false); root.addView(cbLive);
        cbLive.setOnClickListener(v -> openLiveScreen());
        cbImageNote = new TextView(this); cbImageNote.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12); cbImageNote.setMinLines(5); root.addView(cbImageNote);
        inputPanel = new LinearLayout(this); inputPanel.setOrientation(LinearLayout.VERTICAL);
        buildInputTest(inputPanel);   // the input controls live in the fixed dock below the scrolling page, not in the page
        add(root, "[AUX 비교] 복원 전(macos_aux.initial)과 복원 후(macos_aux.img)의 AUX를 읽기 전용으로 비교하고, 복제본들의 AUX가 원본과 같은지도 봅니다. 아무것도 쓰거나 바꾸지 않습니다.", 13);
        auxBtn = new Button(this); auxBtn.setText("AUX 비교 실행(읽기 전용)"); root.addView(auxBtn);
        auxOut = new TextView(this); auxOut.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12); auxOut.setTextIsSelectable(true); root.addView(auxOut);
        Button bootEnvBtn = new Button(this); bootEnvBtn.setText("G7 복제본 부팅 환경 비교(읽기 전용)"); root.addView(bootEnvBtn);
        bootEnvBtn.setOnClickListener(v -> chooseBootEnvCompare());
        add(root, "[Vulkan 장치 탐지] 이 폰의 Vulkan 장치와 기능을 읽기만 합니다(VkInstance 하나를 만들고 묻고 닫음). VM과 무관하며 아무것도 그리거나 쓰지 않습니다. GPU 이식(docs/gpu-research S5)의 근거 수집용입니다.", 13);
        final Button vkBtn = new Button(this); vkBtn.setText("Vulkan 장치 탐지(읽기 전용)"); root.addView(vkBtn);
        final TextView vkOut = new TextView(this); vkOut.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12); vkOut.setTextIsSelectable(true); root.addView(vkOut);
        vkBtn.setOnClickListener(v -> {
            vkBtn.setEnabled(false); vkOut.setText("탐지하는 중…");
            new Thread(() -> {
                final String text = "SDK " + android.os.Build.VERSION.SDK_INT + ", " + android.os.Build.MANUFACTURER + " " + android.os.Build.MODEL + "\n" + VulkanProbe.report();
                runOnUiThread(() -> { vkOut.setText(text); vkBtn.setEnabled(true); });
            }, "g7-vulkan-probe").start();
        });
        auxBtn.setOnClickListener(v -> {
            auxBtn.setEnabled(false); auxOut.setText("비교하는 중…");
            new Thread(() -> {
                StringBuilder o = new StringBuilder(G7AuxCompare.compareInitialToImage(privDir));
                o.append("\n[복제본 AUX ↔ 원본 복원 후 AUX]\n");
                for (File c : G7CloneBoot.listValid(privDir)) o.append(G7AuxCompare.compareCloneToOrigin(privDir, c)).append('\n');
                final String text = o.toString();
                runOnUiThread(() -> { auxOut.setText(text); auxBtn.setEnabled(true); });
            }, "g7-aux-compare").start();
        });
        cbtn.setOnClickListener(v -> confirmCloneBoot());
        directBtn.setOnClickListener(v -> confirmDirectBoot());
        cbStop.setOnClickListener(v -> {
            boolean wasPending = G7RunService.restart().cancel();   // cancels a waiting restart and every later one
            G7CloneBoot.Run r = G7CloneBoot.current();
            if (wasPending) { cbtn.setEnabled(true); directBtn.setEnabled(true); cbStop.setEnabled(false); G7RunService.stop(this); status.setText("예약된 자동 재시작을 취소했습니다."); }
            else if (r != null) { r.cancel(); status.setText("복제본 부팅 중지를 요청했습니다."); }
        });
        cbShare.setOnClickListener(v -> {   // the file on disk, not the Run object: still works after the app was restarted
            G7CloneBoot.Run r = G7CloneBoot.current();
            File f = r != null ? G7ExecLauncher.logFile(getFilesDir(), r.logName()) : null;
            if (f == null) f = logToShow();   // the LATEST start attempt (by the time in the file name), not the newest-modified boot log
            if (f == null) { status.setText("내보낼 복제본 부팅 로그 파일이 없습니다(g7_cboot_*.txt, g7_start_refused_*.txt 없음)."); return; }
            chooseLogExport(java.util.Collections.singletonList(G7LogExport.snapshot(f)), "복제본 부팅 로그", false);
        });
        cbCopy.setOnClickListener(v -> {
            File lf = logToShow();
            String t = lf == null ? "" : G7ExecLauncher.readTail(lf, G7CloneBoot.MAX_LOG_BYTES + 8192);
            if (t.isEmpty()) { status.setText("복사할 복제본 부팅 로그가 없습니다(g7_cboot_*.txt 없음 또는 비어 있음)."); return; }
            if (t.length() > 100000) t = t.substring(t.length() - 100000);
            t = "# " + logLabel(lf) + "\n" + t;
            try { ((ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE)).setPrimaryClip(ClipData.newPlainText("g7 clone boot log", t)); status.setText("복사: " + logLabel(lf) + " (" + t.length() + "자)"); }
            catch (RuntimeException e) { status.setText("복사 실패: " + e.getClass().getSimpleName() + " " + e.getMessage() + " (공유 버튼으로 파일을 보내세요)"); }
        });
        share = new Button(this); share.setText("복원 로그 파일 공유(전체)"); root.addView(share);
        copy = new Button(this); copy.setText("복원 로그 끝부분 복사"); root.addView(copy);
        add(root, "[네트워크 시험] Apple 서명 서버 주소 3개에 이름 조회·TCP 연결·TLS 핸드셰이크만 시험합니다(요청 본문 전송 없음, 최대 약 5분, 복원 없음). 복원이 실행 중일 때도 시작할 수 있어 비교에 쓸 수 있습니다.", 13);
        netConsent = new CheckBox(this);
        netConsent.setText("Apple 서버 3개 주소에 이름 조회·연결·TLS 핸드셰이크만 하는 네트워크 시험에 동의합니다(요청 본문 전송 없음).");
        netConsent.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        root.addView(netConsent);
        netStart = new Button(this); netStart.setText("네트워크 시험 시작"); netStart.setEnabled(false); root.addView(netStart);
        netStop = new Button(this); netStop.setText("네트워크 시험 중지"); netStop.setEnabled(false); root.addView(netStop);
        netShare = new Button(this); netShare.setText("네트워크 시험 로그 공유"); root.addView(netShare);
        netConsent.setOnCheckedChangeListener((v, on) -> { G7NetProbe.Run r = G7NetProbe.current(); netStart.setEnabled(on && (r == null || r.finished())); });
        netStart.setOnClickListener(v -> {
            G7NetProbe.Start ns = G7NetProbe.start(nativeDir, getFilesDir(), new G7NetState(this), netConsent.isChecked());
            status.setText(ns.message);
            netConsent.setChecked(false);   // every probe needs a fresh consent
            if (ns.started) { netStart.setEnabled(false); netStop.setEnabled(true); netPoll(); }
        });
        netStop.setOnClickListener(v -> { G7NetProbe.Run r = G7NetProbe.current(); if (r != null) { r.cancel(); status.setText("네트워크 시험 중지를 요청했습니다."); } });
        netShare.setOnClickListener(v -> shareFile(G7NetProbe.newestLog(getFilesDir()), "네트워크 시험 로그 공유"));
        log = new TextView(this);
        log.setTextIsSelectable(true);
        log.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        log.setTypeface(android.graphics.Typeface.MONOSPACE);
        log.setText(G7ExecLauncher.readLogTail(getFilesDir(), 6000));
        root.addView(log);
        showSummary();
        showCloneBox(G7CloneBoot.current());
        refreshStorage();
        String note = G7ExecLauncher.lastRunNote(getFilesDir());
        if (!note.isEmpty()) status.setText(status.getText() + "\n\n" + note);
        G7ExecLauncher.Run live = G7ExecLauncher.current();
        if (live != null && !live.finished()) { start.setEnabled(false); cancel.setEnabled(true); runScreenWanted = true; poll(); }
        if (G7CloneProgress.current().running) {   // a clone is running (Activity recreated): same popup, same locks against a second clone
            setDeleteButtons(false); cloneBtn.setEnabled(false); cloneFromBtn.setEnabled(false); cancel.setEnabled(true); showCloneProgress();
        }
        G7CloneBoot.Run cLive = G7CloneBoot.current();
        if (cLive != null && (!cLive.finished() || G7RunService.restart().active())) { cbtn.setEnabled(false); cbStop.setEnabled(true); cbootPoll(); }   // also while the service waits to restart: a re-attached screen shows that state
        G7NetProbe.Run netLive = G7NetProbe.current();
        if (netLive != null && !netLive.finished()) { netStop.setEnabled(true); netPoll(); }
        start.setOnClickListener(v -> startRestore());
        cancel.setOnClickListener(v -> { cloneCancel = true; G7ExecLauncher.Run r = G7ExecLauncher.current(); if (r != null) { r.cancel(); status.setText("취소를 요청했습니다(복원을 멈추고 쌍은 in_progress로 보존)."); } });
        refresh.setOnClickListener(v -> { G7ExecLauncher.Run r = G7ExecLauncher.current(); log.setText(r != null ? r.tail() : G7ExecLauncher.readLogTail(getFilesDir(), 6000)); showSummary(); });
        share.setOnClickListener(v -> shareLog());
        copy.setOnClickListener(v -> {
            String t = G7ExecLauncher.readLogTail(getFilesDir(), 100000);
            if (t.isEmpty()) { status.setText("복사할 로그가 없습니다."); return; }
            ((ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE)).setPrimaryClip(ClipData.newPlainText("g7 log", t));
            status.setText("로그 끝부분 " + t.length() + "자를 복사했습니다.");
        });
        {   // step card on top; everything that is not needed to install goes under one fold (nothing is removed: the same views, the same listeners)
            final float dpx = getResources().getDisplayMetrics().density;
            LinearLayout card = new LinearLayout(this); card.setOrientation(LinearLayout.VERTICAL); card.setPadding(0, 0, 0, (int) (12 * dpx));
            stepsText = new TextView(this); stepsText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15); card.addView(stepsText);
            stepBar = new android.widget.ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal); stepBar.setMax(100); stepBar.setVisibility(View.GONE); card.addView(stepBar);
            isoMain = new Button(this); isoMain.setAllCaps(false); isoMain.setVisibility(View.GONE); card.addView(isoMain);
            isoMain.setOnClickListener(v -> { G7UiPolicy.PairAction a = pairCache; if (a != G7UiPolicy.PairAction.NONE) confirmIsolate(a); });
            restoreBtn = new Button(this); restoreBtn.setAllCaps(false); restoreBtn.setText("설치 상태 확인"); card.addView(restoreBtn);   // always shown; what it offers depends on the pair state, not on the IPSW file
            restoreBtn.setOnClickListener(v -> openRestoreMenu());
            prepBtn = new Button(this); prepBtn.setAllCaps(false); prepBtn.setText("macOS 설치 파일 다운로드"); card.addView(prepBtn);
            prepText = new TextView(this); prepText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13); prepText.setVisibility(View.GONE); card.addView(prepText);
            prepStop = new Button(this); prepStop.setAllCaps(false); prepStop.setText("준비 중단"); prepStop.setEnabled(false); prepStop.setVisibility(View.GONE); card.addView(prepStop);
            prepBtn.setOnClickListener(v -> confirmPrep());
            ipswLogBox = new LinearLayout(this); ipswLogBox.setOrientation(LinearLayout.VERTICAL); ipswLogBox.setVisibility(View.GONE); card.addView(ipswLogBox);
            ipswLogText = new TextView(this); ipswLogText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13); ipswLogBox.addView(ipswLogText);
            ipswLogView = new Button(this); ipswLogView.setAllCaps(false); ipswLogView.setText("오류 로그 보기"); ipswLogBox.addView(ipswLogView); ipswLogView.setOnClickListener(v -> showIpswLog());
            ipswLogExport = new Button(this); ipswLogExport.setAllCaps(false); ipswLogExport.setText("오류 로그 내보내기"); ipswLogBox.addView(ipswLogExport); ipswLogExport.setOnClickListener(v -> exportIpswLog());
            autoBootBtn = new Button(this); autoBootBtn.setAllCaps(false); autoBootBtn.setText("macOS 실행"); autoBootBtn.setVisibility(View.GONE); card.addView(autoBootBtn);
            autoBootBtn.setOnClickListener(v -> chooseBootMode());
            prepStop.setOnClickListener(v -> { prepCancel = true; IpswDownload d = prepDl; if (d != null) d.cancel(); java.util.concurrent.atomic.AtomicBoolean rc = prepRomCancel; if (rc != null) rc.set(true); prepStop.setEnabled(false); });
            adv = new LinearLayout(this); adv.setOrientation(LinearLayout.VERTICAL); adv.setVisibility(View.GONE);
            java.util.List<View> keep = java.util.Arrays.asList(titleV, status, cloneBar, consent, start, cancel);
            java.util.List<View> move = new ArrayList<>();
            for (int i = 0; i < root.getChildCount(); i++) { View v = root.getChildAt(i); if (!keep.contains(v)) move.add(v); }
            // storage management (isolate / delete / usage) is its own fold, separate from the developer diagnostics
            storageBox = new LinearLayout(this); storageBox.setOrientation(LinearLayout.VERTICAL); storageBox.setVisibility(View.GONE);
            int sFrom = move.indexOf(isoConsent), sTo = move.indexOf(delClone);
            java.util.List<View> storageViews = new ArrayList<>();
            if (sFrom >= 0 && sTo >= sFrom) storageViews.addAll(move.subList(sFrom, sTo + 1));
            storageViews.add(cowResetBtn);
            for (View v : move) { root.removeView(v); if (storageViews.contains(v)) storageBox.addView(v); else adv.addView(v); }
            // order on the card: 1 install files (IPSW / ROM / ECID), 2 restore (status / test / new restore), then the real restore button below it (start)
            card.removeView(prepBtn); card.removeView(prepText); card.removeView(prepStop); card.removeView(ipswLogBox);
            card.addView(prepBtn, card.indexOfChild(restoreBtn)); card.addView(prepText, card.indexOfChild(restoreBtn)); card.addView(prepStop, card.indexOfChild(restoreBtn)); card.addView(ipswLogBox, card.indexOfChild(restoreBtn));
            root.addView(card, root.indexOfChild(titleV) + 1);
            // 3 clone + boot stay on the main screen right under the restore buttons (the same views and listeners, pulled back out of the fold): sparse clone, COW clone, clone from a clone, then normal / Recovery boot.
            // Storage management, deletion, quarantine and the developer diagnostics stay under the fold.
            LinearLayout cloneCard = new LinearLayout(this); cloneCard.setOrientation(LinearLayout.VERTICAL);
            final float dpc = getResources().getDisplayMetrics().density; cloneCard.setPadding(0, (int) (8 * dpc), 0, (int) (8 * dpc));
            TextView cloneHead = new TextView(this); cloneHead.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15); cloneHead.setText("3. 복제본 관리 (선택 사항 · 원본은 읽기만)"); cloneCard.addView(cloneHead);
            View[] cloneViews = { cloneBtn, cowMakeBtn, cloneFromBtn, diagCloneBtn };
            cloneHint = new TextView(this); cloneHint.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13); cloneCard.addView(cloneHint);
            for (View cv : cloneViews) { adv.removeView(cv); cloneCard.addView(cv); }
            TextView bootHead = new TextView(this); bootHead.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15); bootHead.setText("4. macOS 실행"); cloneCard.addView(bootHead);
            card.removeView(autoBootBtn);
            View[] bootViews = { autoBootBtn, cbtn, directBtn, recExpBtn, cbStop };
            for (View bv : bootViews) { adv.removeView(bv); storageBox.removeView(bv); cloneCard.addView(bv); }
            root.addView(cloneCard, root.indexOfChild(cancel) + 1);
            advToggle = new Button(this); advToggle.setAllCaps(false);
            storageToggle = new Button(this); storageToggle.setAllCaps(false); storageToggle.setText("저장공간 관리 ▼");
            storageToggle.setOnClickListener(v -> { boolean o = storageBox.getVisibility() != View.VISIBLE; storageBox.setVisibility(o ? View.VISIBLE : View.GONE); storageToggle.setText(o ? "저장공간 관리 ▲ 접기" : "저장공간 관리 ▼"); });
            root.addView(storageToggle, root.indexOfChild(cloneCard) + 1);
            root.addView(storageBox, root.indexOfChild(storageToggle) + 1);
            root.addView(advToggle, root.indexOfChild(storageBox) + 1);
            root.addView(adv, root.indexOfChild(advToggle) + 1);
            start.setText("macOS 설치 시작");
            advToggle.setOnClickListener(v -> setAdvanced(adv.getVisibility() != View.VISIBLE));
            setAdvanced(false);
            if (descV == null || ipswV == null) throw new IllegalStateException();   // (both are folded into adv above; kept referenced so a future edit cannot lose them silently)
            refreshSteps();
        }
        ScrollView sv = new ScrollView(this);
        svMain = sv;
        sv.addView(root);
        LinearLayout frame = new LinearLayout(this); frame.setOrientation(LinearLayout.VERTICAL);
        { final int pd = (int) (16 * getResources().getDisplayMetrics().density);
          runScreen = new LinearLayout(this); runScreen.setOrientation(LinearLayout.VERTICAL); runScreen.setPadding(pd, pd, pd, pd); runScreen.setVisibility(View.GONE);
          runTitle = new TextView(this); runTitle.setTextSize(TypedValue.COMPLEX_UNIT_SP, 20); runTitle.setText("macOS 15.6.1 설치 중"); runScreen.addView(runTitle);
          runBar = new android.widget.ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal); runBar.setMax(100); runScreen.addView(runBar);
          ScrollView rs = new ScrollView(this); runStages = new TextView(this); runStages.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16); runStages.setTypeface(android.graphics.Typeface.MONOSPACE); rs.addView(runStages);
          runScreen.addView(rs, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));
          Button toDetail = new Button(this); toDetail.setAllCaps(false); toDetail.setText("설정·상세 로그 화면으로"); toDetail.setOnClickListener(v -> { runScreenWanted = false; updateRunScreen(); }); runScreen.addView(toDetail);
          frame.addView(runScreen, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f)); }
        frame.addView(sv, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f));
        // the clone-boot button is a fixed bar under the scrolling settings (same Button object and click handler, only its place changed): it never scrolls out of view
        if (cbtn.getParent() instanceof android.view.ViewGroup) ((android.view.ViewGroup) cbtn.getParent()).removeView(cbtn);
        frame.addView(cbtn, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));
        frame.addView(buildInputDock(), new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT));   // fixed at the bottom: never scrolls away
        dockView = (LinearLayout) frame.getChildAt(frame.getChildCount() - 1);
        updateDock();   // hidden unless a clone boot is running
        setContentView(frame);
    }

    /** The fixed bottom area: pause toggle, show/hide of the input panel, the last input message, and the input panel itself (own small scroll area of fixed height). */
    private LinearLayout buildInputDock() {
        final float dp = getResources().getDisplayMetrics().density;
        LinearLayout dock = new LinearLayout(this); dock.setOrientation(LinearLayout.VERTICAL); dock.setPadding((int) (8 * dp), (int) (4 * dp), (int) (8 * dp), (int) (4 * dp));
        View line = new View(this); line.setBackgroundColor(0x66888888); dock.addView(line, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, (int) Math.max(1, dp)));
        LinearLayout head = new LinearLayout(this); head.setOrientation(LinearLayout.HORIZONTAL); dock.addView(head);
        inputToggle = new Button(this); inputToggle.setAllCaps(false); head.addView(inputToggle, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        cbPause = new CheckBox(this); cbPause.setText("로그·화면 갱신 일시정지(VM은 계속 실행)"); cbPause.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        head.addView(cbPause, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.4f));
        injMsg = new TextView(this); injMsg.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11); injMsg.setLines(2); injMsg.setEllipsize(android.text.TextUtils.TruncateAt.END); injMsg.setText("입력 메시지: 없음"); dock.addView(injMsg);
        inputScroll = new ScrollView(this); inputScroll.addView(inputPanel);
        dock.addView(inputScroll, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, (int) (getResources().getDisplayMetrics().heightPixels * 0.34f)));
        final Runnable setToggle = () -> inputToggle.setText(inputScroll.getVisibility() == View.VISIBLE ? "입력 패널 접기" : "입력 패널 펴기");
        setToggle.run();
        inputToggle.setOnClickListener(v -> { inputScroll.setVisibility(inputScroll.getVisibility() == View.VISIBLE ? View.GONE : View.VISIBLE); setToggle.run(); });
        cbPause.setOnCheckedChangeListener((v, on) -> {
            uiPaused = on;
            if (!on) { G7CloneBoot.Run r = G7CloneBoot.current(); if (r != null) refreshCloneView(r); }   // resume: one catch-up refresh
        });
        return dock;
    }

    // ---- live full-screen mode: the same running VM, the same frame loader and the same input path as the page; only the presentation is new ----
    private G7LiveView liveView; private android.app.Dialog liveDlg; private int liveOldOrientation; private boolean liveDouble;
    private long liveMoveMs; private int liveMoveX = -99, liveMoveY = -99;
    // the live picture from the runner's shared file (about 30 FPS when the runner publishes that fast); the page's file loader stays the fallback.
    // One reader thread per generation: a thread or a queued UI job of an older generation changes nothing. At most ONE picture waits for the UI thread (newer pictures are
    // simply not taken until it has been shown), and only two bitmaps exist (shown / being filled), so a slow UI cannot pile up memory.
    private final java.util.concurrent.atomic.AtomicInteger liveGen = new java.util.concurrent.atomic.AtomicInteger();
    private volatile boolean liveShmOn; private Thread liveShmThread; private TextView liveFps;
    private final java.util.concurrent.atomic.AtomicBoolean liveUiPending = new java.util.concurrent.atomic.AtomicBoolean();
    private android.graphics.Bitmap liveFront, liveSpare;   // UI thread only (the reader fills the spare only while nothing is pending)
    private final java.util.concurrent.atomic.AtomicLong liveShown = new java.util.concurrent.atomic.AtomicLong();
    private volatile long liveInputAt; private volatile int liveLatMs = -1;   // time from an input to the NEXT new picture shown (an upper bound of the reaction, and a new picture is not proof that the input caused it)

    private void startLiveShm() {
        if (!G7ShmFrame.LOADED) { if (liveFps != null) liveFps.setText("화면: 파일(공유 메모리 라이브러리 없음)"); return; }
        stopLiveShm();
        final int gen = liveGen.incrementAndGet();
        final String path = new File(getFilesDir(), "g7_cloneboot.shm").getPath();
        liveUiPending.set(false); liveFront = null; liveSpare = null; liveShown.set(0);
        Thread th = new Thread(() -> {
            G7ShmFrame f = new G7ShmFrame(); int[] wh = new int[2]; long[] st = new long[4];
            int badRead = 0, badBlit = 0, changed = 0; long draw0 = 0, lastHash = 0; boolean haveHash = false; long t0 = android.os.SystemClock.uptimeMillis(), lastBeatChange = t0, lastStat = 0, lastBeat = -1, pub0 = -1, shown0 = 0; int rx = 0; android.graphics.Bitmap fill = null;
            try {
                while (liveGen.get() == gen) {
                    long now = android.os.SystemClock.uptimeMillis();
                    if (!f.open(path, pidOfRun())) { setShmOn(gen, false, "화면: 파일(공유 메모리 연결 대기)"); lastBeat = -1; pub0 = -1; lastBeatChange = now; if (!nap(300)) return; continue; }
                    if (now - lastStat >= 500) {   // liveness: the runner's heartbeat must keep growing; a stopped or replaced runner drops us back to the file loader and we reconnect
                        lastStat = now;
                        boolean ok = f.stats(st) && st[0] == pidOfRun();
                        if (ok && st[1] != lastBeat) { lastBeat = st[1]; lastBeatChange = now; }
                        if (!ok || now - lastBeatChange > 3000) { f.close(); setShmOn(gen, false, "화면: 파일(공유 메모리 응답 없음, 다시 연결 중)"); lastBeat = -1; pub0 = -1; lastBeatChange = now; if (!nap(300)) return; continue; }
                        if (pub0 < 0) pub0 = st[2];
                    }
                    if (liveUiPending.get()) { if (!nap(2)) return; continue; }   // a picture is still waiting for the screen: take no newer one yet
                    int rc = f.next(wh);
                    if (rc != 1) {   // 0 = nothing newer (a still screen is normal); -1 over and over while the heartbeat is fine = the picture cannot be read
                        if (rc == 0) badRead = 0;   // a clean "nothing newer" proves the file is readable: only UNBROKEN failures count
                        if (rc < 0 && ++badRead >= 30) { badRead = 0; f.close(); setShmOn(gen, false, "화면: 파일(공유 메모리 읽기 반복 실패, 다시 연결 중)"); }
                        if (!nap(rc == 0 ? 4 : 100)) return; continue;
                    }
                    badRead = 0; rx++; { long hh = f.hash(); if (!haveHash || hh != lastHash) { changed++; lastHash = hh; haveHash = true; } }
                    android.graphics.Bitmap b = liveSpare0();
                    if (b == null || b.getWidth() != wh[0] || b.getHeight() != wh[1]) b = android.graphics.Bitmap.createBitmap(wh[0], wh[1], android.graphics.Bitmap.Config.ARGB_8888);
                    long tb = android.os.SystemClock.uptimeMillis();
                    if (f.blit(b) != 0) { if (++badBlit >= 10) { badBlit = 0; f.close(); setShmOn(gen, false, "화면: 파일(그림 변환 반복 실패, 다시 연결 중)"); if (!nap(300)) return; } continue; }
                    badBlit = 0;
                    long blitMs = android.os.SystemClock.uptimeMillis() - tb;
                    final android.graphics.Bitmap nb = b; final int w = wh[0], h = wh[1];
                    liveUiPending.set(true);
                    runOnUiThread(() -> {
                        try {
                            if (liveGen.get() != gen || liveView == null) return;
                            android.graphics.Bitmap old = liveFront; liveFront = nb; liveSpare = (old != null && old.getWidth() == w && old.getHeight() == h) ? old : null;
                            liveShmOn = true; liveShown.incrementAndGet();
                            liveView.setFrame(nb, w, h);
                            long ia = liveInputAt; if (ia != 0) { liveLatMs = (int) (android.os.SystemClock.uptimeMillis() - ia); liveInputAt = 0; }
                        } finally { if (liveGen.get() == gen) liveUiPending.set(false); }   // an older generation never touches the newer one's flag
                    });
                    long t1 = android.os.SystemClock.uptimeMillis();
                    if (t1 - t0 >= 1000) {
                        long shown = liveShown.get(); long dr = liveView != null ? liveView.draws() : 0; double sec = (t1 - t0) / 1000.0; long pub = f.stats(st) ? st[2] : -1;
                        G7CloneBoot.Run er = G7CloneBoot.current(); long es = er != null ? er.elapsedMs() / 1000 : -1; final String et = (er != null && er.gpuLost() ? "GPU 손실(그림 정지) · " : "") + (es >= 0 ? String.format(java.util.Locale.US, "경과 %02d:%02d:%02d · ", es / 3600, (es / 60) % 60, es % 60) : "");
                        final String t = et + String.format(java.util.Locale.US, "공유 메모리 · 읽음 %.0f · 바뀐 그림 %.0f · 화면 갱신 %.0f · 그려짐(onDraw) %.0f · 러너 게시 %s fps · 복사 %d ms · 입력→다음 그림 %s", rx / sec, changed / sec, (shown - shown0) / sec, (dr - draw0) / sec, pub >= 0 && pub0 >= 0 ? String.format(java.util.Locale.US, "%.0f", (pub - pub0) / sec) : "?", blitMs, liveLatMs >= 0 ? liveLatMs + " ms" : "-");
                        draw0 = dr;
                        rx = 0; changed = 0; shown0 = shown; pub0 = pub; t0 = t1;
                        runOnUiThread(() -> { if (liveGen.get() == gen && liveFps != null) liveFps.setText(t); });
                    }
                    if (!nap(1)) return;
                }
            } finally { f.close(); }
        }, "g7-live-shm-" + gen);
        th.setDaemon(true);
        liveShmThread = th;
        th.start();
    }
    /** The spare bitmap, taken from the UI thread's side only while nothing is pending (then the UI thread no longer touches it). */
    private android.graphics.Bitmap liveSpare0() { android.graphics.Bitmap b = liveSpare; liveSpare = null; return b; }
    private static boolean nap(long ms) { try { Thread.sleep(ms); return true; } catch (InterruptedException ie) { return false; } }
    private int pidOfRun() { G7CloneBoot.Run r = G7CloneBoot.current(); return r == null || r.finished() ? 0 : r.runnerPid; }
    /** Back to the file loader (on) / the shared picture is shown (UI thread decides). */
    private void setShmOn(int gen, boolean on, String text) {
        runOnUiThread(() -> { if (liveGen.get() != gen) return; liveShmOn = on; if (!on && liveFps != null) liveFps.setText(text); });
    }
    private void stopLiveShm() {
        liveGen.incrementAndGet(); liveShmOn = false;   // older readers and queued UI jobs now do nothing
        Thread t = liveShmThread; liveShmThread = null;
        if (t != null) { t.interrupt(); try { t.join(300); } catch (InterruptedException ignored) { } }
        liveFront = null; liveSpare = null; liveUiPending.set(false);
    }


    private void openLiveScreen() {
        G7CloneBoot.Run r = G7CloneBoot.current();
        if (r == null || r.finished()) { status.setText("실행 중인 복제본 부팅이 없습니다(전체 화면은 실행 중에만 열립니다)."); return; }
        if (liveDlg != null) return;
        liveOldOrientation = getRequestedOrientation();
        setRequestedOrientation(android.content.pm.ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
        final android.app.Dialog d = new android.app.Dialog(this, android.R.style.Theme_Black_NoTitleBar_Fullscreen) {
            @Override public boolean dispatchKeyEvent(android.view.KeyEvent e) {
                if (e.getKeyCode() == android.view.KeyEvent.KEYCODE_BACK) { if (e.getAction() == android.view.KeyEvent.ACTION_UP) closeLiveScreen(); return true; }
                if (G7InputMap.holdNameForAndroid(e.getKeyCode()) != null || G7GamepadMap.handlesKey(e.getKeyCode())) return G7ExecActivity.this.dispatchKeyEvent(e);   // hardware keyboard / gamepad: the page's key path
                return super.dispatchKeyEvent(e);
            }
            @Override public boolean dispatchGenericMotionEvent(android.view.MotionEvent e) {
                if (G7ExecActivity.this.gamepadMotion(e)) return true;
                return super.dispatchGenericMotionEvent(e);
            }
        };
        final android.widget.FrameLayout fl = new android.widget.FrameLayout(this);
        liveView = new G7LiveView(this);
        final TextView label = new TextView(this); label.setTextColor(android.graphics.Color.WHITE); label.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11); label.setBackgroundColor(0x66000000); label.setPadding(12, 4, 12, 4);
        liveView.setSink(new G7LiveView.Sink() {
            public void pointer(int gx, int gy, boolean force) { liveMove(gx, gy, force); }
            public void tap(int gx, int gy) {
                if (liveDouble) { liveDouble = false; liveSend("실시간 더블클릭", G7InputMap.dclick(gx, gy)); label.setText("더블클릭 " + gx + "," + gy); }
                else { liveSend("실시간 탭", G7InputMap.click(gx, gy)); label.setText("클릭 " + gx + "," + gy); }
            }
            public void dragStart(int gx, int gy) { liveSend("실시간 드래그 시작", G7InputMap.down(gx, gy)); label.setText("드래그 시작 " + gx + "," + gy); }
            public void dragEnd(int gx, int gy) { liveMoveMs = 0; liveSend("실시간 드래그 이동", G7InputMap.move(gx, gy)); liveSend("실시간 드래그 끝", G7InputMap.up()); label.setText("드래그 끝 " + gx + "," + gy); }
            public void info(String t) { label.setText(t); }
        });
        fl.addView(liveView, new android.widget.FrameLayout.LayoutParams(-1, -1));
        // the menu sits at the right edge, middle (macOS's menu bar and Dock stay free) and is collapsed to one small button until it is needed
        final LinearLayout bar = new LinearLayout(this); bar.setOrientation(LinearLayout.VERTICAL); bar.setAlpha(0.75f);
        final LinearLayout items = new LinearLayout(this); items.setOrientation(LinearLayout.VERTICAL); items.setVisibility(android.view.View.GONE);
        Button tg = new Button(this); tg.setText("\u2630"); tg.setAllCaps(false); tg.setMinWidth(0); tg.setMinimumWidth(0);
        tg.setOnClickListener(v -> items.setVisibility(items.getVisibility() == android.view.View.VISIBLE ? android.view.View.GONE : android.view.View.VISIBLE));
        Button kb = new Button(this); kb.setText("키보드"); kb.setAllCaps(false); kb.setOnClickListener(v -> { items.setVisibility(android.view.View.GONE); liveKeyboard(); });
        Button dbl = new Button(this); dbl.setText("더블클릭"); dbl.setAllCaps(false); dbl.setOnClickListener(v -> { liveDouble = true; label.setText("다음 탭은 더블클릭"); });
        Button one = new Button(this); one.setText("확대 초기화"); one.setAllCaps(false); one.setOnClickListener(v -> liveView.resetZoom());
        Button x = new Button(this); x.setText("닫기"); x.setAllCaps(false); x.setOnClickListener(v -> closeLiveScreen());
        items.addView(kb); items.addView(dbl); items.addView(one); items.addView(x);
        bar.addView(tg); bar.addView(items);
        fl.addView(bar, new android.widget.FrameLayout.LayoutParams(-2, -2, android.view.Gravity.END | android.view.Gravity.CENTER_VERTICAL));
        fl.addView(label, new android.widget.FrameLayout.LayoutParams(-2, -2, android.view.Gravity.BOTTOM | android.view.Gravity.START));
        liveFps = new TextView(this); liveFps.setTextColor(android.graphics.Color.WHITE); liveFps.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10); liveFps.setBackgroundColor(0x44000000); liveFps.setPadding(8, 2, 8, 2);
        fl.addView(liveFps, new android.widget.FrameLayout.LayoutParams(-2, -2, android.view.Gravity.TOP | android.view.Gravity.START));
        d.setContentView(fl);
        d.setOnDismissListener(di -> { if (liveDlg == d) liveCleanup(); });
        liveDlg = d;
        d.show();
        android.view.Window w = d.getWindow();
        if (w != null) {
            w.addFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            if (android.os.Build.VERSION.SDK_INT >= 28) { android.view.WindowManager.LayoutParams lp = w.getAttributes(); lp.layoutInDisplayCutoutMode = android.view.WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES; w.setAttributes(lp); }
            w.getDecorView().setSystemUiVisibility(android.view.View.SYSTEM_UI_FLAG_FULLSCREEN | android.view.View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | android.view.View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | android.view.View.SYSTEM_UI_FLAG_LAYOUT_STABLE | android.view.View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | android.view.View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        }
        if (cbBitmap != null && cbShownW > 0) liveView.setFrame(cbBitmap, cbShownW, cbShownH);
        else label.setText("화면을 기다리는 중입니다(첫 화면이 게시되면 표시됩니다)");
        startLiveShm();
        r.injectNote("app: live full-screen opened (landscape, VM kept running)");
        r.requestFrame();
    }

    @Override protected void onPause() { try { android.hardware.input.InputManager im = (android.hardware.input.InputManager) getSystemService(INPUT_SERVICE); if (im != null) im.unregisterInputDeviceListener(devListener); } catch (RuntimeException ignored) { } releaseHeldKeys("pause"); if (liveDlg != null) { if (liveView != null) liveView.releaseDrag(); liveSendUp(); } super.onPause(); }
    private void closeLiveScreen() { if (liveView != null) liveView.releaseDrag(); liveSendUp(); android.app.Dialog d = liveDlg; if (d != null) d.dismiss(); liveCleanup(); }
    private void liveCleanup() {
        stopLiveShm();
        liveDlg = null; liveView = null; liveKb = null; liveFps = null; liveDouble = false; java.util.Arrays.fill(liveMods, false);
        try { setRequestedOrientation(liveOldOrientation); } catch (RuntimeException ignored) { }
        G7CloneBoot.Run r = G7CloneBoot.current(); if (r != null) r.injectNote("app: live full-screen closed");
    }

    /** The pointer follows the finger: at most one command per 40 ms, and only when the guest point moved by 2+ pixels (the runner replaces an unfinished move by the newer one, so the queue does not fill). */
    private void liveMove(int gx, int gy, boolean force) {
        long now = android.os.SystemClock.uptimeMillis();
        if (!force && (now - liveMoveMs < 40 || (Math.abs(gx - liveMoveX) < 2 && Math.abs(gy - liveMoveY) < 2))) return;
        liveMoveMs = now; liveMoveX = gx; liveMoveY = gy; gamepad.syncPointer(gx, gy);
        liveSend("실시간 이동", G7InputMap.move(gx, gy));
    }

    private final G7InputMap.DisplayMemo dispMemo = new G7InputMap.DisplayMemo();
    private final G7InputMap.HeldKeys heldKeys = new G7InputMap.HeldKeys();
    /** Keys held down on a hardware keyboard are released in the guest when the window loses focus or the activity pauses (the UP would go to another window): one "keyup all", sent only when something is held. */
    private void releaseHeldKeys(String why) {
        gamepadSend(gamepad.releaseAll(), "gamepad released (" + why + ")");
        String line = heldKeys.releaseAllLine(); if (line == null) return;
        G7CloneBoot.Run r = G7CloneBoot.current();
        if (r != null && !r.finished()) { String f = r.sendInject(line); r.injectNote("app: held keys released (" + why + ")" + (f == null ? "" : " FAILED: " + f)); }
    }
    @Override public void onWindowFocusChanged(boolean hasFocus) { if (!hasFocus) releaseHeldKeys("focus lost"); super.onWindowFocusChanged(hasFocus); }
    /** A keyboard that disconnects (Bluetooth off, out of range, unplugged) while a key is held never sends its UP: the held keys are released when any input device is removed. Registered only while the activity is resumed; nothing is sent when no key is held. */
    private final android.hardware.input.InputManager.InputDeviceListener devListener = new android.hardware.input.InputManager.InputDeviceListener() {
        @Override public void onInputDeviceAdded(int id) { }
        @Override public void onInputDeviceChanged(int id) { }
        @Override public void onInputDeviceRemoved(int id) { releaseHeldKeys("input device removed"); }
    };
    @Override protected void onResume() {
        super.onResume();
        try { android.hardware.input.InputManager im = (android.hardware.input.InputManager) getSystemService(INPUT_SERVICE); if (im != null) im.registerInputDeviceListener(devListener, null); } catch (RuntimeException ignored) { }
        refreshQuickInfo();
        refreshIpswLog();   // a failed IPSW download from an earlier run of the app (or an earlier screen) keeps its log buttons
    }

    /** Always release a possibly held button (screen closed, app paused): harmless when nothing is held. */
    private void liveSendUp() { G7CloneBoot.Run r = G7CloneBoot.current(); if (r != null && !r.finished()) r.sendInject(G7InputMap.up()); }
    private void liveSend(String label, String cmd) {
        G7CloneBoot.Run r = G7CloneBoot.current();
        int gw = liveView != null && liveView.srcW() > 0 ? liveView.srcW() : cbShownW, gh = liveView != null && liveView.srcW() > 0 ? liveView.srcH() : cbShownH;   // the picture the finger sees is the guest pixel space
        if (r == null || r.finished() || gw <= 0) return;
        String dl = dispMemo.lineIfChanged(r, gw, gh);   // the runner keeps the size: sent again only when it changed
        if (dl != null) { String w = r.sendInject(dl); if (w != null) { dispMemo.forget(); injNote("입력 보내기 실패: " + w); return; } }
        String why = r.sendInject(cmd);
        if (why != null) injNote(label + " 실패: " + why);
        else if (liveInputAt == 0) liveInputAt = android.os.SystemClock.uptimeMillis();   // the first input nobody has seen an answer to yet
    }

    /** Soft keyboard: an on-screen key grid over the live picture (no text field: the app has no typed input). Shift / Ctrl / Alt / Cmd are sticky for the next key; each key is one runner key job (US layout). */
    private android.widget.LinearLayout liveKb; private final boolean[] liveMods = new boolean[4];   // shift, ctrl, alt, cmd
    private int liveDp(int dp) { return Math.round(dp * getResources().getDisplayMetrics().density); }
    private void liveKeyboardClose() {
        if (liveView == null) return;
        android.widget.FrameLayout fl = (android.widget.FrameLayout) liveView.getParent();
        if (liveKb != null) { fl.removeView(liveKb); liveKb = null; }
        android.widget.FrameLayout.LayoutParams lp = (android.widget.FrameLayout.LayoutParams) liveView.getLayoutParams();
        if (lp.leftMargin != 0) { lp.leftMargin = 0; liveView.setLayoutParams(lp); }
        java.util.Arrays.fill(liveMods, false);
    }
    private void liveKeyboard() {
        if (liveView == null) return;
        if (liveKb != null) { liveKeyboardClose(); return; }
        liveCompactKeyboard();
    }
    private Button liveCompactButton(String label, String description, Runnable action) {
        Button b = new Button(this); b.setAllCaps(false); b.setText(label);
        b.setContentDescription(description); b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        b.setPadding(0, 0, 0, 0); b.setMinWidth(0); b.setMinimumWidth(0); b.setMinHeight(0); b.setMinimumHeight(0);
        b.setOnClickListener(v -> action.run());
        return b;
    }
    /** Reserve a narrow side strip instead of covering the guest framebuffer. G7LiveView.onSizeChanged recalculates the shared draw/touch transform. */
    private void liveCompactKeyboard() {
        if (liveView == null) return;
        liveKeyboardClose();
        final android.widget.FrameLayout fl = (android.widget.FrameLayout) liveView.getParent();
        liveView.releaseDrag(); liveSendUp();
        final int width = liveDp(112);
        android.widget.FrameLayout.LayoutParams lp = (android.widget.FrameLayout.LayoutParams) liveView.getLayoutParams();
        lp.leftMargin = width; liveView.setLayoutParams(lp);
        LinearLayout kb = new LinearLayout(this); kb.setOrientation(LinearLayout.VERTICAL); kb.setBackgroundColor(0xEE202020);
        android.widget.ScrollView scroll = new android.widget.ScrollView(this);
        scroll.setFillViewport(false); scroll.setVerticalScrollBarEnabled(false);
        LinearLayout keys = new LinearLayout(this); keys.setOrientation(LinearLayout.VERTICAL);
        scroll.addView(keys, new android.widget.ScrollView.LayoutParams(-1, -2));
        kb.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1f));
        final String[] names = {"shift", "ctrl", "alt", "cmd"};
        final Button[] mods = new Button[4];
        final String[][] keyRows = {{"up","down"},{"left","right"},{"enter","space"},{"tab","esc"}};
        final String[][] labels = {{"↑","↓"},{"←","→"},{"Enter","Space"},{"다음","Esc"}};
        final String[][] descriptions = {{"위 방향키","아래 방향키"},{"왼쪽 방향키","오른쪽 방향키"},{"Enter","Space"},{"다음 항목 (Tab)","Escape"}};
        for (int i = 0; i < keyRows.length; i++) {
            LinearLayout row = new LinearLayout(this); row.setOrientation(LinearLayout.HORIZONTAL);
            for (int j = 0; j < 2; j++) {
                final String k = keyRows[i][j];
                row.addView(liveCompactButton(labels[i][j], descriptions[i][j], () -> liveKey(k, names, mods)), new LinearLayout.LayoutParams(0, liveDp(48), 1f));
            }
            keys.addView(row);
        }
        LinearLayout actions = new LinearLayout(this); actions.setOrientation(LinearLayout.HORIZONTAL);
        actions.addView(liveCompactButton("ABC", "전체 키보드", this::liveFullKeyboard), new LinearLayout.LayoutParams(0, liveDp(48), 1f));
        actions.addView(liveCompactButton("×", "키보드 닫기", this::liveKeyboardClose), new LinearLayout.LayoutParams(0, liveDp(48), 1f));
        kb.addView(actions);
        liveKb = kb;
        fl.addView(kb, new android.widget.FrameLayout.LayoutParams(width, -1, android.view.Gravity.LEFT | android.view.Gravity.CENTER_VERTICAL));
    }
    private void liveFullKeyboard() {
        if (liveView == null) return;
        liveKeyboardClose();
        final android.widget.FrameLayout fl = (android.widget.FrameLayout) liveView.getParent();
        final String[] modNames = { "shift", "ctrl", "alt", "cmd" };
        LinearLayout kb = new LinearLayout(this); kb.setOrientation(LinearLayout.VERTICAL); kb.setBackgroundColor(0xCC202020); kb.setPadding(6, 6, 6, 6);
        String[][] rows = { {"esc","1","2","3","4","5","6","7","8","9","0","minus","equal","backspace"}, {"tab","q","w","e","r","t","y","u","i","o","p","lbracket","rbracket","backslash"},
            {"a","s","d","f","g","h","j","k","l","semicolon","quote","enter"}, {"z","x","c","v","b","n","m","comma","dot","slash","up"}, {"space","left","down","right","grave","delete"} };
        final Button[] modBtn = new Button[4];
        for (String[] row : rows) {
            LinearLayout rl = new LinearLayout(this); rl.setOrientation(LinearLayout.HORIZONTAL);
            for (final String k : row) {
                Button b = new Button(this); b.setAllCaps(false); b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11); b.setPadding(0, 0, 0, 0); b.setMinWidth(0); b.setMinHeight(0); b.setText(keyLabel(k));
                b.setOnClickListener(v -> liveKey(k, modNames, modBtn));
                rl.addView(b, new LinearLayout.LayoutParams(0, (int) (getResources().getDisplayMetrics().density * 38), k.equals("space") ? 4f : 1f));
            }
            kb.addView(rl);
        }
        LinearLayout ml = new LinearLayout(this); ml.setOrientation(LinearLayout.HORIZONTAL);
        String[] mt = { "Shift", "Ctrl", "Alt", "Cmd" };
        for (int m = 0; m < 4; m++) {
            final int mi = m; Button b = new Button(this); b.setAllCaps(false); b.setText(mt[m]); b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11); b.setMinWidth(0); b.setMinHeight(0); modBtn[m] = b;
            b.setOnClickListener(v -> { liveMods[mi] = !liveMods[mi]; v.setAlpha(liveMods[mi] ? 1f : 0.5f); });
            b.setAlpha(liveMods[m] ? 1f : 0.5f);
            ml.addView(b, new LinearLayout.LayoutParams(0, (int) (getResources().getDisplayMetrics().density * 38), 1f));
        }
        kb.addView(ml);
        LinearLayout actions = new LinearLayout(this); actions.setOrientation(LinearLayout.HORIZONTAL);
        actions.addView(liveCompactButton("간편 키보드", "간편 키보드로 전환", this::liveCompactKeyboard), new LinearLayout.LayoutParams(0, liveDp(40), 1f));
        actions.addView(liveCompactButton("닫기", "키보드 닫기", this::liveKeyboardClose), new LinearLayout.LayoutParams(0, liveDp(40), 1f));
        kb.addView(actions);
        liveKb = kb;
        fl.addView(kb, new android.widget.FrameLayout.LayoutParams(-1, -2, android.view.Gravity.BOTTOM));
    }
    private static String keyLabel(String k) {
        switch (k) { case "minus": return "-"; case "equal": return "="; case "lbracket": return "["; case "rbracket": return "]"; case "backslash": return "\\"; case "semicolon": return ";"; case "quote": return "'";
            case "comma": return ","; case "dot": return "."; case "slash": return "/"; case "grave": return "`"; case "backspace": return "BS"; case "delete": return "Del"; case "space": return "Space";
            case "up": return "\u2191"; case "down": return "\u2193"; case "left": return "\u2190"; case "right": return "\u2192"; default: return k; }
    }
    private void liveKey(String k, String[] modNames, Button[] modBtn) {
        G7CloneBoot.Run r = G7CloneBoot.current(); if (r == null || r.finished()) { injNote("실행 중인 복제본 부팅이 없습니다."); return; }
        StringBuilder c = new StringBuilder();
        for (int i = 0; i < 4; i++) if (liveMods[i]) c.append(modNames[i]).append('+');
        c.append(k);
        String why = r.sendInject(G7InputMap.key(c.toString()));
        if (why != null) injNote("키 보내기 실패: " + why);
        for (int i = 0; i < 4; i++) if (liveMods[i]) { liveMods[i] = false; if (modBtn[i] != null) modBtn[i].setAlpha(0.5f); }   // sticky for one key
    }

    /** A one-time snapshot of the current picture in a dialog, at the picture's own resolution (a copy: the live bitmap keeps being reused). */
    private void showBigFrame() {
        if (cbBitmap == null || cbShownW == 0) { status.setText("확대할 화면이 아직 없습니다('지금 화면 확인'으로 요청하세요)."); return; }
        android.graphics.Bitmap snap = cbBitmap.copy(android.graphics.Bitmap.Config.ARGB_8888, false);
        if (snap == null) { status.setText("화면 사본을 만들 메모리가 부족합니다."); return; }
        snap.setDensity(android.graphics.Bitmap.DENSITY_NONE);
        android.graphics.drawable.BitmapDrawable bd = new android.graphics.drawable.BitmapDrawable(getResources(), snap); bd.setFilterBitmap(true);
        ImageView big = new ImageView(this); big.setImageDrawable(bd); big.setAdjustViewBounds(true); big.setScaleType(ImageView.ScaleType.FIT_CENTER);
        new AlertDialog.Builder(this).setTitle("화면 사본(원본 " + snap.getWidth() + "x" + snap.getHeight() + ", 갱신 안 됨)").setView(big).setPositiveButton("닫기", null).show();
    }

    /** Reads the runner's full-resolution picture file into the reused bitmap. Both sizes come from the file itself; a size that differs from the runner's last line is retried once with the file's own. True when a whole, consistent picture is now shown. */
    /** The picture file (8 MB at 1080p, 33 MB at 4K) is read and decoded on a worker thread into the bitmap that is NOT on screen; the screen thread only swaps the two bitmaps.
     *  One read at a time: while one is running the next poll asks again and gets the newest file. The flag is cleared on the screen thread, after the swap. */
    private final java.util.concurrent.atomic.AtomicBoolean cbFrameBusy = new java.util.concurrent.atomic.AtomicBoolean();
    private final java.util.concurrent.ExecutorService cbFrameExec = java.util.concurrent.Executors.newSingleThreadExecutor(r -> { Thread t = new Thread(r, "g7-frame-load"); t.setDaemon(true); return t; });   // one reused worker, not a thread per frame
    private android.graphics.Bitmap cbBack;   // worker-owned while cbFrameBusy is set, screen-thread-owned otherwise
    private void loadFullFrameAsync(final G7FrameFile.Info fi0) {
        if (!cbFrameBusy.compareAndSet(false, true)) return;
        final File ff = new File(getFilesDir(), G7FrameFile.NAME);
        final G7CloneBoot.Run reqRun = G7CloneBoot.current();   // a result that arrives after the run changed (new VM run) or the activity went away is dropped
        try { cbFrameExec.execute(() -> {
            G7FrameFile.Info fi = fi0; android.graphics.Bitmap done = null; String note = null; G7FrameFile.Info shownInfo = null; int dw = 0, dh = 0;
            try {
                for (int attempt = 0; attempt < 2; attempt++) {
                    final int w = fi.w, h = fi.h;
                    android.graphics.Bitmap bm = cbBack;
                    if (bm == null || bm.getWidth() != w || bm.getHeight() != h) { bm = android.graphics.Bitmap.createBitmap(w, h, android.graphics.Bitmap.Config.ARGB_8888); bm.setDensity(android.graphics.Bitmap.DENSITY_NONE); }   // intrinsic size = pixels, never density-scaled
                    final android.graphics.Bitmap target = bm;
                    int st = cbReader.read(ff, (argb, y0, rows, bw) -> { if (bw == target.getWidth() && y0 + rows <= target.getHeight()) target.setPixels(argb, 0, bw, 0, y0, bw, rows); });
                    if (st == G7FrameFile.OK && cbReader.width == w && cbReader.height == h) { done = target; dw = w; dh = h; shownInfo = fi; note = "화면 " + w + "x" + h + " (원본 해상도, 프레임 번호 " + cbReader.seq + ")"; break; }
                    if (st == G7FrameFile.OK) { fi = new G7FrameFile.Info(cbReader.width, cbReader.height, cbReader.seq); continue; }
                    note = "화면 파일을 읽지 못했습니다: " + G7FrameFile.statusName(st) + (st == G7FrameFile.TORN ? " (그림이 일부만 바뀌었을 수 있음, 다시 요청하세요)" : "");
                    break;
                }
            } catch (RuntimeException | OutOfMemoryError e) { note = "화면 파일을 읽는 중 오류: " + e.getClass().getSimpleName(); }
            final android.graphics.Bitmap fdone = done; final String fnote = note; final G7FrameFile.Info finfo = shownInfo; final int fw = dw, fh = dh;
            runOnUiThread(() -> {
                try {
                    if (isFinishing() || isDestroyed() || G7CloneBoot.current() != reqRun) return;
                    if (fnote != null) cbFileNote = fnote;
                    if (fdone != null) {
                        android.graphics.Bitmap old = cbBitmap;
                        cbBitmap = fdone; cbBack = old;   // the bitmap that was on screen is the next one to be written (after this swap the worker is idle)
                        cbDrawable = new android.graphics.drawable.BitmapDrawable(getResources(), cbBitmap); cbDrawable.setFilterBitmap(true);   // bilinear: the picture is shown smaller than it is
                        cbImage.setImageDrawable(cbDrawable);
                        cbShownW = fw; cbShownH = fh; cbShownInfo = finfo; cbImage.invalidate();
                        if (liveView != null && !liveShmOn) liveView.setFrame(cbBitmap, fw, fh);
                    }
                } finally { cbFrameBusy.set(false); }
            });
        }); } catch (java.util.concurrent.RejectedExecutionException e) { cbFrameBusy.set(false); }   // the activity is gone (executor shut down)
    }

    /** UI watchdog: a worker posts a tick to the screen thread every second; if the tick has not run after 2 s the screen thread's stack is sampled once and, when the tick finally runs, one
     *  line (delay + that stack) goes to the run log. Diagnosis only: it never touches the UI and logs at most 20 stalls per activity. Android's own ANR limit for input is 5 s. */
    private volatile boolean wdRun; private Thread wd;
    private void startUiWatchdog() {
        if (wd != null) return;
        wdRun = true;
        final android.os.Handler h = new android.os.Handler(android.os.Looper.getMainLooper());
        final Thread mainT = android.os.Looper.getMainLooper().getThread();
        wd = new Thread(() -> {
            int logged = 0;
            while (wdRun) {
                final long t0 = android.os.SystemClock.uptimeMillis(); final java.util.concurrent.atomic.AtomicLong ran = new java.util.concurrent.atomic.AtomicLong(0);
                h.post(() -> ran.set(android.os.SystemClock.uptimeMillis()));
                String stack = null;
                try {
                    while (ran.get() == 0 && wdRun) {
                        Thread.sleep(250);
                        long waited = android.os.SystemClock.uptimeMillis() - t0;
                        if (stack == null && waited >= 2000) { StringBuilder b = new StringBuilder(); StackTraceElement[] st = mainT.getStackTrace(); for (int k = 0; k < st.length && k < 14; k++) b.append(k == 0 ? "" : " <- ").append(st[k].getClassName().replaceFirst("^.*\\.", "")).append('.').append(st[k].getMethodName()).append(':').append(st[k].getLineNumber()); stack = b.toString(); if (logged < 20) { G7CloneBoot.Run r0 = G7CloneBoot.current(); if (r0 != null) r0.uiStall("begin: screen thread has not run a posted task for 2000 ms (input ANR limit 5000 ms); its stack now: " + stack); } }   // written NOW from this thread, so it is on disk even if the screen thread never recovers
                        if (waited >= 300000) break;
                    }
                    long d = ran.get() == 0 ? -1 : ran.get() - t0;
                    if (d >= 2000 && logged < 20) { logged++; G7CloneBoot.Run r = G7CloneBoot.current(); if (r != null) r.uiStall("end: screen thread was blocked " + d + " ms (stack at 2 s is in the begin line above)"); }
                    long rest = 1000 - (android.os.SystemClock.uptimeMillis() - t0); if (rest > 0) Thread.sleep(rest);
                } catch (InterruptedException e) { return; }
            }
        }, "g7-ui-watchdog");
        wd.setDaemon(true); wd.start();
    }
    private void stopUiWatchdog() { wdRun = false; Thread t = wd; wd = null; if (t != null) t.interrupt(); }

    private static boolean setIfChanged(TextView t, String cur, String next) { if (next.equals(cur)) return false; t.setText(next); return true; }


    private java.util.function.IntSupplier runnerSt() { return () -> G7ExecLauncher.runnerStatus(android.os.Process.myPid(), getFilesDir()); }   // evaluated inside the start lock

    private static String when(long ms) { return ms <= 0 ? "날짜 미상" : new java.text.SimpleDateFormat("yyyy-MM-dd HH:mm", java.util.Locale.US).format(new java.util.Date(ms)); }

    /** Free space and the list of isolated pairs with the space they really occupy; read again after every deletion. */
    private void refreshStorage() {
        bg.execute(() -> {
            final long free = privDir.getUsableSpace();
            boolean have0 = false; for (String n : G7Isolation.NAMES) if (new File(privDir, n).isFile()) have0 = true;
            final boolean have = have0;
            final String usage = G7Storage.currentPairUsage(privDir, SIZER);
            final String measured = G7Storage.usageSummary(privDir, SIZER, free);
            final long recl = G7Storage.reclaimable(privDir, SIZER); final boolean reclExact = G7Storage.reclaimableExact(privDir, SIZER);
            final List<G7Storage.Item> items = G7Storage.list(privDir, SIZER);
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                StringBuilder t = new StringBuilder("사용 가능한 저장공간: ").append(G7Storage.fmt(free)).append("  (새 복원 시작에 최소 ").append(G7Storage.fmt(G7Storage.MIN_FREE_BYTES)).append(" 필요, 추정값)");
                t.append("\n현재 설치 쌍(vm/): ").append(have || !usage.isEmpty() ? "실제 사용 " + usage : "없음");
                t.append("\n지울 수 있는 격리본·복제본: ").append(reclExact ? "" : "최소 ").append(G7Storage.fmt(recl)).append(reclExact ? "" : " (일부 크기를 측정하지 못함)");
                archiveBox.removeAllViews(); archiveBoxes.clear(); forceBoxes.clear();
                t.append("\n격리된 설치 파일: ").append(items.isEmpty() ? "없음" : items.size() + "개");
                t.append("\n").append(measured);
                storageInfo.setText(t);
                for (G7Storage.Item it : items) {
                    CheckBox c = new CheckBox(this);
                    c.setText(it.name + "\n" + when(it.createdMs) + " · 실제 " + (it.measured ? G7Storage.fmt(it.allocated) : "측정 불가(일부, 최소 " + G7Storage.fmt(it.allocated) + ")") + " · " + it.state + (it.deletable ? (it.note.isEmpty() ? "" : "\n(" + it.note + ")") : "\n(" + it.note + ")") + (it.deletable ? "" : it.detail));
                    c.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
                    if (it.forceable) { c.setTag(it); c.setEnabled(true); forceBoxes.add(c); }
                    else { c.setTag(it.name); c.setEnabled(it.deletable); archiveBoxes.add(c); }
                    archiveBox.addView(c);
                }
            });
        });
    }

    private void setDeleteButtons(boolean on) { delForce.setEnabled(on); delSel.setEnabled(on); delAll.setEnabled(on); delCur.setEnabled(on); delClone.setEnabled(on); }

    private void confirmDeleteArchives(final List<String> names) {
        long total = 0;
        for (G7Storage.Item it : G7Storage.list(privDir, SIZER)) if (names.contains(it.name)) total += it.allocated;
        final long shown = total;
        new AlertDialog.Builder(this).setTitle("영구 삭제 확인")
                .setMessage(names.size() + "개 보관 폴더(" + String.join(", ", names) + ")의 디스크·AUX·상태 파일을 영구 삭제합니다. 약 " + G7Storage.fmt(shown) + "을 되찾습니다. 되돌릴 수 없습니다.")
                .setNegativeButton("취소", null)
                .setPositiveButton("삭제", (d, w) -> runDelete(() -> G7Storage.deleteArchives(privDir, names, runnerSt(), SIZER).message)).show();
    }

    /** The data extents of a file by lseek(SEEK_DATA = 3, SEEK_HOLE = 4). Anything unexpected is "sparse-unsupported": the clone then copies nothing. */
    private static final G7Clone.Extents EXTENTS = (f, size) -> {
        List<long[]> out = new ArrayList<>();
        java.io.FileDescriptor fd = null;
        try {
            fd = android.system.Os.open(f.getPath(), android.system.OsConstants.O_RDONLY, 0);
            long pos = 0;
            while (pos < size) {
                long ds;
                try { ds = android.system.Os.lseek(fd, pos, 3); }
                catch (android.system.ErrnoException e) { if (e.errno == android.system.OsConstants.ENXIO) break; throw new IOException("sparse-unsupported"); }
                long he = android.system.Os.lseek(fd, ds, 4);
                if (he > size) he = size;
                if (ds < pos || he <= ds) throw new IOException("sparse-unsupported");
                out.add(new long[]{ds, he}); pos = he;
            }
        } catch (android.system.ErrnoException e) { throw new IOException("sparse-unsupported");
        } finally { if (fd != null) { try { android.system.Os.close(fd); } catch (android.system.ErrnoException ignored) { } } }
        return out;
    };

    private void confirmClone() {
        new AlertDialog.Builder(this).setTitle("희소 복제본 만들기")
                .setMessage("지금 vm/의 설치 쌍(디스크·AUX)을 vm/clones/clone-NNN/ 로 복제합니다. 원본은 읽기만 하고 바꾸지 않으며 상태(in_progress 또는 done)도 그대로입니다. 디스크의 구멍은 그대로 두고 실제 데이터만 복사하고(구멍 정보가 없는 파일시스템이면 복사하지 않습니다), 끝나면 데이터를 다시 읽어 검증합니다. 여유 공간이 복제본 크기 + 8GiB 이상 필요하고 몇 분 걸릴 수 있습니다. 취소 버튼으로 중단할 수 있습니다. 복제본 부팅은 아래 '복제본 부팅' 항목에서 따로 시작합니다.")
                .setNegativeButton("취소", null)
                .setPositiveButton("복제", (d, w) -> { cloneCancel = false; runClone(); }).show();
    }

    private AlertDialog cloneDlg;
    private android.widget.TextView cloneDlgText;
    private android.widget.ProgressBar cloneDlgBar;

    /** Shows the running clone in a popup (also after the Activity was recreated: the state is in G7CloneProgress); polls every 500 ms until it ends, then shows the result with a close button. Used by both clone paths. */
    private void showCloneProgress() {
        final G7CloneProgress pg = G7CloneProgress.current();
        cloneBar.setVisibility(View.VISIBLE);
        cloneBar.setProgress(pg.percent());
        final String text = pg.render(System.currentTimeMillis());
        status.setText(text);
        if (cloneDlg == null || !cloneDlg.isShowing()) {
            if (!pg.running && pg.ok != null && cloneDlg == null) return;   // finished earlier and already acknowledged: no popup
            cloneDlgText = new android.widget.TextView(this); cloneDlgText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14); cloneDlgText.setPadding(0, 0, 0, 16);
            cloneDlgBar = new android.widget.ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal); cloneDlgBar.setMax(100);
            LinearLayout box = new LinearLayout(this); box.setOrientation(LinearLayout.VERTICAL); box.setPadding(48, 24, 48, 0);
            box.addView(cloneDlgText); box.addView(cloneDlgBar);
            cloneDlg = new AlertDialog.Builder(this).setTitle("복제 진행").setView(box).setCancelable(false)
                    .setNegativeButton("취소", null).create();
            cloneDlg.show();
            // the cancel button must not dismiss the popup: the copy stops by itself and the result is shown here
            cloneDlg.getButton(AlertDialog.BUTTON_NEGATIVE).setOnClickListener(v -> {
                if (G7CloneProgress.current().running) { cloneCancel = true; ((Button) v).setEnabled(false); cloneDlgText.append("\n취소를 요청했습니다. 진행 중인 복사를 안전하게 멈추는 중입니다."); }
            });
        }
        cloneDlgBar.setProgress(pg.percent());
        if (pg.running) {
            cloneDlgText.setText(text);
            log.postDelayed(this::showCloneProgress, 500);
        } else {
            cloneDlgText.setText((pg.ok != null && pg.ok ? "복제가 끝났습니다.\n" : "복제가 끝나지 않았습니다.\n") + pg.message + "\n\n" + text);
            Button b = cloneDlg.getButton(AlertDialog.BUTTON_NEGATIVE);
            b.setText("닫기"); b.setEnabled(true);
            b.setOnClickListener(v -> { cloneDlg.dismiss(); cloneDlg = null; });
        }
    }

    /** Boot the restored ORIGINAL install pair itself, for a device with no room for a copy. Its own explanation and its own consent; one of the two (copy or original) at a time, never alongside a running machine. */
    private void confirmDirectBoot() {
        final String why = G7Clone.validateOriginal(privDir, G7ProbeLauncher.readEcid(privDir));
        if (why != null) { status.setText("원본 설치 쌍은 직접 부팅할 수 없습니다: " + why); return; }
        final String[] lm = new String[G7CloneBoot.RUN_SECONDS_CHOICES.length];
        for (int i = 0; i < lm.length; i++) { int sec = G7CloneBoot.RUN_SECONDS_CHOICES[i]; lm[i] = sec == 0 ? "제한 없음" : (sec % 60 == 0 ? (sec / 60) + "분" : sec + "초"); }
        final android.widget.Spinner limSp = new android.widget.Spinner(this); limSp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, lm));
        limSp.setSelection(indexOfSeconds(G7CloneBoot.RUN_SECONDS));   // default stays 15 min (RUN_SECONDS)
        final TextView info = new TextView(this); info.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        info.setText("복원이 끝난 원본 디스크·AUX(state=done)를 복사본 없이 그대로 부팅합니다. macOS는 일반 부팅에서도 디스크와 AUX에 기록하므로, 이 실행은 원본을 바꿉니다. 되돌릴 깨끗한 복사본은 없습니다(저장공간이 부족한 기기용). 같은 시간에 다른 실행·복제·복원은 시작되지 않고, 러너가 파일을 잠가 두 번째 실행도 막습니다. 아직 검증되지 않은 기능입니다. 직접 부팅을 한 뒤에도 원본의 \"완료\" 표시는 그대로 남지만 내용은 바뀌어 있을 수 있으므로, 시험은 복제본으로 하는 편이 안전합니다.");
        final CheckBox ok = shortBox("원본 디스크·AUX에 기록되고 되돌릴 복사본이 없다는 점을 이해하고 동의합니다");
        final LinearLayout box = new LinearLayout(this); box.setOrientation(LinearLayout.VERTICAL); int pad = (int) (8 * getResources().getDisplayMetrics().density); box.setPadding(pad * 2, pad, pad * 2, pad);
        box.addView(info); box.addView(labelRow("실행 시간", limSp)); box.addView(ok);
        new AlertDialog.Builder(this).setTitle("원본 직접 부팅").setView(box).setNegativeButton("취소", null)
                .setPositiveButton("부팅 시작", (d, w) -> {
                    int seconds = G7CloneBoot.RUN_SECONDS_CHOICES[Math.max(0, Math.min(G7CloneBoot.RUN_SECONDS_CHOICES.length - 1, limSp.getSelectedItemPosition()))];
                    G7CloneBoot.bootEnvExport = false; G7CloneBoot.bootEnvAuto = false;   // the export is clone-only; a flag left over from a clone start must not block or colour a direct start
                    G7CloneBoot.Start st = G7CloneBoot.startDirect(nativeDirRef, extDirRef, privDir, getFilesDir(), ok.isChecked(), runnerSt(), G7CloneBoot.USB_NONE, seconds);
                    status.setText(st.message);
                    showStartRefused(st, null);
                    if (st.started) { G7RunService.restart().register(G7RestartController.Params.direct(G7CloneBoot.USB_NONE, seconds), G7RunService.starterFor(nativeDirRef, extDirRef, privDir, getFilesDir())); cbtn.setEnabled(false); directBtn.setEnabled(false); cbStop.setEnabled(true); startRunService(); cbootPoll(); }
                }).show();
    }

    /** Read-only boot environment comparison of two existing clones (G7BootEnvCompare): ROM, GPT, AUX NVRAM. Nothing is written except the new text report in the app's files folder; no VM. */
    private void chooseBootEnvCompare() {
        final List<File> cl = G7BootEnvCompare.listClones(privDir);
        if (cl.size() < 2) { status.setText("비교할 복제본이 2개 이상 필요합니다(지금 " + cl.size() + "개)."); return; }
        final String[] names = new String[cl.size()]; final boolean[] on = new boolean[names.length];
        for (int i = 0; i < names.length; i++) names[i] = cl.get(i).getName();
        new AlertDialog.Builder(this).setTitle("비교할 복제본 정확히 2개 선택").setMultiChoiceItems(names, on, (d, w, c) -> on[w] = c).setNegativeButton("취소", null)
                .setPositiveButton("비교", (d, w) -> {
                    final List<String> pk = new java.util.ArrayList<>();
                    for (int i = 0; i < on.length; i++) if (on[i]) pk.add(names[i]);
                    if (pk.size() != 2) { status.setText("복제본을 정확히 2개 골라야 합니다."); return; }
                    final boolean live = G7CloneBoot.hasLive();
                    status.setText("부팅 환경 비교 중(읽기 전용)…");
                    new Thread(() -> {
                        String t; File saved = null;
                        try {
                            t = G7BootEnvCompare.report(privDir, pk.get(0), pk.get(1), new File(extDirRef, "rom.bin"), new File(privDir, "AVPBooter.vmapple2.bin"), live);
                            saved = G7BootEnvCompare.save(getFilesDir(), pk.get(0), pk.get(1), t);
                        } catch (Throwable e) { t = "비교 중 오류: " + e; }
                        final String text = t + (saved != null ? "\n저장한 보고서: " + saved.getPath() + "\n" : "\n보고서 파일을 저장하지 못했습니다.\n"); final File sf = saved;
                        runOnUiThread(() -> {
                            if (isFinishing() || isDestroyed()) return;
                            status.setText("부팅 환경 비교 끝" + (sf != null ? " / 저장: " + sf.getName() : ""));
                            TextView tv = new TextView(this); tv.setText(text); tv.setTextIsSelectable(true); tv.setTextSize(11); tv.setTypeface(android.graphics.Typeface.MONOSPACE);
                            ScrollView sv = new ScrollView(this); sv.addView(tv);
                            new AlertDialog.Builder(this).setTitle("G7 복제본 부팅 환경 비교").setView(sv).setPositiveButton("닫기", null)
                                    .setNeutralButton("복사", (dd, ww) -> { android.content.ClipboardManager cm = (android.content.ClipboardManager) getSystemService(CLIPBOARD_SERVICE); if (cm != null) cm.setPrimaryClip(android.content.ClipData.newPlainText("bootenv", text)); }).show();
                        });
                    }, "g7-bootenv").start();
                }).show();
    }

    private void confirmCloneFrom() {
        final List<File> clones = G7CloneBoot.listValid(privDir);
        if (clones.isEmpty()) { status.setText("복제 원본으로 쓸 검증된 복제본이 없습니다."); return; }
        final String[] names = new String[clones.size()];
        for (int i = 0; i < names.length; i++) names[i] = G7CloneHistory.label(getFilesDir(), privDir, clones.get(i));
        new AlertDialog.Builder(this).setTitle("복제할 기존 복제본 고르기")
                .setItems(names, (d, which) -> {
                    final File from = clones.get(which);
                    new AlertDialog.Builder(this).setTitle(from.getName() + " 을(를) 복제")
                            .setMessage(from.getName() + "의 지금 디스크·AUX 상태를 vm/clones/clone-NNN/ 로 복제합니다. " + from.getName() + "와 설치 원본은 읽기만 하고 바꾸지 않습니다. 복제 도중 그 복제본이 바뀌면 복제하지 않습니다. 그 복제본의 지금 디스크 상태 그대로 복사됩니다(게스트 macOS를 정상 종료하지 않고 VM만 멈췄다면 게스트 파일시스템이 정상 종료 상태가 아닐 수 있습니다). 정상 부팅이 확인된 복제본이라는 뜻은 아닙니다(구조·ECID 검증만 통과한 것). 여유 공간이 복제본 크기 + 8GiB 이상 필요하고 몇 분 걸릴 수 있습니다.")
                            .setNegativeButton("취소", null)
                            .setPositiveButton("복제", (dd, ww) -> { cloneCancel = false; runCloneFrom(from); }).show();
                })
                .setNegativeButton("취소", null).show();
    }

    /** Diagnostic clone (default OFF: only this button starts it). Copy of a chosen clone; boot-args "-v serial=3" is written to the COPY only; the source is fingerprinted before and after (G7DiagClone). */
    private void confirmDiagClone() {
        final List<File> clones = G7CloneBoot.listValid(privDir);
        if (clones.isEmpty()) { status.setText("진단용으로 복제할 검증된 복제본이 없습니다."); return; }
        final String[] names = new String[clones.size()];
        for (int i = 0; i < names.length; i++) names[i] = G7CloneHistory.label(getFilesDir(), privDir, clones.get(i));
        new AlertDialog.Builder(this).setTitle("진단용으로 복제할 복제본 고르기")
                .setItems(names, (d, which) -> {
                    final File from = clones.get(which);
                    new AlertDialog.Builder(this).setTitle(from.getName() + " 을(를) 진단용으로 복제")
                            .setMessage(from.getName() + "의 지금 디스크·AUX 를 새 복제본으로 복사하고, 새 복제본의 부팅 설정에만 boot-args=-v serial=3 을 씁니다. " + from.getName() + "는 읽기만 하며, 끝난 뒤 원본이 그대로인지 확인합니다. 새 복제본에 다른 boot-args 가 이미 있으면 덮어쓰지 않습니다. 부팅 인자가 게스트에 실제로 전달됐는지는 부팅 로그(cmdline, g7-serial)로만 알 수 있습니다.")
                            .setNegativeButton("취소", null)
                            .setPositiveButton("진단용 복제", (dd, ww) -> { cloneCancel = false; runDiagClone(from); }).show();
                })
                .setNegativeButton("취소", null).show();
    }

    private void runDiagClone(final File from) {
        setDeleteButtons(false); cloneBtn.setEnabled(false); cloneFromBtn.setEnabled(false); diagCloneBtn.setEnabled(false); cancel.setEnabled(true);
        final G7CloneProgress pg = G7CloneProgress.begin(from.getName(), System.currentTimeMillis()); showCloneProgress();
        new Thread(() -> {
            String m; boolean good = false;
            try {
                final java.io.File priv = privDir.getCanonicalFile();
                G7DiagClone.Outcome o = G7DiagClone.make(from, src -> G7Clone.cloneFromClone(src, G7ProbeLauncher.readEcid(priv), priv, runnerSt(), EXTENTS, SIZER, privDir::getUsableSpace, () -> cloneCancel, pg),
                        copy -> { G7RecoveryExp.Outcome ro = G7RecoveryExp.applyToClone(copy, G7DiagClone.LEVEL_V1); return new G7DiagClone.Outcome(ro.ok, ro.message, copy, ro.lines); });
                m = o.message + "\n" + android.text.TextUtils.join("\n", o.lines); good = o.ok;
            } catch (java.io.IOException | RuntimeException e) { m = "진단용 복제 중 예기치 못한 오류가 났습니다. 원본은 바뀌지 않았습니다."; }
            pg.finish(good, m);
            final String msg = m;
            runOnUiThread(() -> { refreshStorage(); showSummary(); setDeleteButtons(true); cloneBtn.setEnabled(true); cloneFromBtn.setEnabled(true); diagCloneBtn.setEnabled(true); cancel.setEnabled(false); status.setText(msg); });
        }, "g7-diag-clone").start();
    }

    private void runCloneFrom(final File from) {
        setDeleteButtons(false); cloneBtn.setEnabled(false); cloneFromBtn.setEnabled(false); cancel.setEnabled(true);
        final G7CloneProgress pg = G7CloneProgress.begin(from.getName(), System.currentTimeMillis()); showCloneProgress();
        new Thread(() -> {
            String m; boolean good = false;
            try {
                java.io.File priv = privDir.getCanonicalFile();
                G7Clone.Result r = G7Clone.cloneFromClone(from, G7ProbeLauncher.readEcid(priv), priv, runnerSt(), EXTENTS, SIZER, privDir::getUsableSpace, () -> cloneCancel, pg); m = r.message; good = r.ok;
            } catch (java.io.IOException | RuntimeException e) { m = "복제 중 예기치 못한 오류가 났습니다. 원본은 바뀌지 않았습니다."; }
            pg.finish(good, m);
            final String msg = m;
            runOnUiThread(() -> { refreshStorage(); showSummary(); setDeleteButtons(true); cloneBtn.setEnabled(true); cloneFromBtn.setEnabled(true); cancel.setEnabled(false); status.setText(msg); });
        }, "g7-clone-from").start();
    }

    private void confirmCloneBoot() {
        final List<File> clones = G7CloneBoot.listBootable(privDir);
        if (clones.isEmpty()) {
            List<String> all = G7CloneBoot.describeAll(privDir);
            recoveryBootFlow = false; quickStart = false;
            status.setText("부팅할 수 있는 검증된 복제본이 없습니다." + (all.isEmpty() ? "(복제본을 먼저 만드세요)" : "\n" + android.text.TextUtils.join("\n", all)));
            return;
        }
        final String[] names = new String[clones.size()];
        for (int i = 0; i < names.length; i++) names[i] = clones.get(i).getName();   // the spinner is only the value holder now; the person sees the picker below
        final int[] pick = {0};
        final Runnable[] ramSync = {null};   // set below: reloads the guest-RAM choice when another clone is picked
        pick[0] = defaultClone(clones);   // the clone of the last start; none remembered = the one used most recently
        { String want = cloneToBoot; if (want != null) for (int i = 0; i < clones.size(); i++) if (clones.get(i).getName().equals(want)) pick[0] = i; }   // preselect the clone a Recovery preparation just edited
        final int pad = (int) (8 * getResources().getDisplayMetrics().density);
        final String[] um = {"A. USB 없음", "B. USB 포트만", "C. 포트 + 초기 열거", "D. C + getenv 조회", "E. D + auto-boot 저장"};
        final String[] lm = new String[G7CloneBoot.RUN_SECONDS_CHOICES.length];
        for (int i = 0; i < lm.length; i++) { int sec = G7CloneBoot.RUN_SECONDS_CHOICES[i]; lm[i] = sec == 0 ? "제한 없음" : sec == 3600 ? "1시간" : (sec % 60 == 0 ? (sec / 60) + "분" : sec + "초"); }
        final android.widget.Spinner cloneSp = new android.widget.Spinner(this); cloneSp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, names));
        cloneSp.setSelection(pick[0]);
        final G7ClonePicker.View2 cloneView = G7ClonePicker.build(this, G7ClonePicker.rowsOf(getFilesDir(), privDir, clones), pick[0], "선택된 복제본", i -> { pick[0] = i; cloneSp.setSelection(i); });
        cloneSp.setOnItemSelectedListener(new android.widget.AdapterView.OnItemSelectedListener() {
            @Override public void onItemSelected(android.widget.AdapterView<?> p, View v, int i, long id) { pick[0] = i; if (ramSync[0] != null) ramSync[0].run(); }
            @Override public void onNothingSelected(android.widget.AdapterView<?> p) { }
        });
        final android.widget.Spinner usbSp = new android.widget.Spinner(this); usbSp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, um));
        final android.widget.Spinner bmSp = new android.widget.Spinner(this); bmSp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, new String[]{"일반 부팅 (Recovery 설정이 남아 있으면 먼저 지움)", "Recovery 부팅 (Recovery 설정을 써서 시작)", "기존 NVRAM 설정 그대로 부팅 (아무것도 바꾸지 않음)"})); bmSp.setSelection(0);   // never remembered; Recovery/auto are listed but unconfirmed (G7BootMode): the start is refused with the reason
        final TextView bmNote = new TextView(this); bmNote.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12); bmNote.setText("선택한 방식은 '부팅 시작'을 누를 때 이 복제본의 NVRAM(1 MiB)에만 적용되고, 바꾸기 전에 백업합니다. 기억하지 않아 매번 처음엔 일반 부팅입니다.");
        bmSp.setOnItemSelectedListener(new android.widget.AdapterView.OnItemSelectedListener() {
            @Override public void onItemSelected(android.widget.AdapterView<?> p, View v, int i, long id) { bmNote.setTextColor(i == 1 ? 0xFF9A6700 : 0xFF555555); }
            @Override public void onNothingSelected(android.widget.AdapterView<?> p) { }
        });
        final android.widget.Spinner limSp = new android.widget.Spinner(this); limSp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, lm));
        limSp.setSelection(indexOfSeconds(recoveryBootFlow ? 600 : 900));   // 10 min for a Recovery boot, 15 min otherwise: every earlier normal boot ended at the 3-minute limit while still running, so 3 minutes cannot show whether macOS finishes (the person can still pick 3 minutes)
        final String[] jm = new String[G7CloneBoot.JIT_MB_CHOICES.length];
        for (int i = 0; i < jm.length; i++) jm[i] = G7CloneBoot.JIT_MB_CHOICES[i] + " MiB" + (G7CloneBoot.JIT_MB_CHOICES[i] == G7CloneBoot.JIT_MB_DEFAULT ? " (기본)" : "");
        final android.widget.Spinner jitSp = new android.widget.Spinner(this); jitSp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, jm));
        jitSp.setSelection(jitIndexFor(G7CloneBoot.readJitMarker(privDir)));   // default 256 (JIT_MB_DEFAULT); the test marker file jit_mb only preselects, anything else falls back to 256; never remembered by the app
        // guest RAM (2048 default / 3072 / 4096 MiB): remembered PER CLONE (G7GuestRam, file next to vm_ecid.txt), applied to the runner's --ram-mb at the next start only; no disk or NVRAM is changed by it
        final String[] rl = new String[G7GuestRam.CHOICES.length];
        for (int i = 0; i < rl.length; i++) rl[i] = G7GuestRam.CHOICES[i] + " MiB" + (G7GuestRam.CHOICES[i] == G7GuestRam.DEFAULT_MB ? " (기본)" : i == rl.length - 1 ? " (실험, 기기 검증 전)" : " (기기 검증 전)");
        final android.widget.Spinner ramSp = new android.widget.Spinner(this); ramSp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, rl));
        optRamSp = ramSp;
        final TextView ramNote = new TextView(this); ramNote.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12); ramNote.setTextColor(0xFF555555);
        final Runnable ramShow = () -> {
            int mb = G7GuestRam.CHOICES[Math.max(0, Math.min(G7GuestRam.CHOICES.length - 1, ramSp.getSelectedItemPosition()))];
            G7GuestRam.mem = activityMem();
            boolean tuNow = G7CloneBoot.vkDriver != 0;
            String why = G7GuestRam.refusal(mb, G7CloneBoot.JIT_MB_CHOICES[Math.max(0, Math.min(G7CloneBoot.JIT_MB_CHOICES.length - 1, jitSp.getSelectedItemPosition()))], tuNow, G7GuestRam.mem);
            ramNote.setText(G7GuestRam.describe(mb, G7CloneBoot.JIT_MB_CHOICES[Math.max(0, Math.min(G7CloneBoot.JIT_MB_CHOICES.length - 1, jitSp.getSelectedItemPosition()))], tuNow, G7GuestRam.mem)
                    + "\n이 복제본에만 기억되고 다음 시작에 적용됩니다. 디스크·NVRAM은 바뀌지 않으며 설치된 macOS는 지워지지 않습니다. 복원(DFU) 단계에는 적용되지 않습니다(복원은 항상 2048 MiB).");
            ramNote.setTextColor(why != null ? 0xFFB00020 : mb != G7GuestRam.DEFAULT_MB ? 0xFF9A6700 : 0xFF555555);
        };
        final android.content.SharedPreferences prof = getSharedPreferences(PROFILE_PREFS, MODE_PRIVATE);
        final G7BootProfile.Plan plan = profilePlan(names[pick[0]]);
        final boolean[] own = {plan.custom};   // true = the person's own values are on the screen: only then a clone's remembered RAM is loaded
        final java.util.function.IntSupplier ownRam = () -> { String nm = names[Math.max(0, Math.min(names.length - 1, pick[0]))]; return prof.getInt("ram_custom_" + nm, G7GuestRam.load(privDir, nm)); };
        ramSync[0] = () -> { if (own[0]) ramSp.setSelection(G7GuestRam.indexOf(ownRam.getAsInt())); ramShow.run(); };
        ramSp.setOnItemSelectedListener(new android.widget.AdapterView.OnItemSelectedListener() { @Override public void onItemSelected(android.widget.AdapterView<?> p, View v, int i, long id) { ramShow.run(); } @Override public void onNothingSelected(android.widget.AdapterView<?> p) { } });
        ramSp.setSelection(G7GuestRam.indexOf(G7GuestRam.load(privDir, names[Math.max(0, Math.min(names.length - 1, pick[0]))])));
        final android.widget.RadioGroup gw = new android.widget.RadioGroup(this); gw.setOrientation(android.widget.RadioGroup.HORIZONTAL);
        final String[] gwl = {"끔", "즉시", "지연"};
        for (int i = 0; i < gwl.length; i++) { android.widget.RadioButton rb = new android.widget.RadioButton(this); rb.setText(gwl[i]); rb.setId(3000 + i); rb.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14); gw.addView(rb); }
        gw.check(3001);   // the default the earlier checkbox had: immediate
        final android.content.SharedPreferences opts = getSharedPreferences(OPTS_PREFS, MODE_PRIVATE);
        final boolean gxSaved = opts.contains(KEY_GPU_EXEC_V2);
        final boolean gxWas = G7CloneBoot.gpuExecInitial(opts.contains(KEY_GPU_EXEC_V2), opts.getBoolean(KEY_GPU_EXEC_V2, true));   // the last value used for a start; nothing saved yet (fresh install, or an upgrade from a build whose old key "gpu_exec" only carried the old OFF default) = ON
        final CheckBox gx = shortBox("GPU 실제 실행"); gx.setChecked(gxWas);
        final TextView gxState = new TextView(this); gxState.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        final Runnable gxShow = () -> { boolean on = gx.isChecked(); gxState.setText(on ? "현재: 켜짐 (Render/Blit를 Vulkan으로 실제 실행)" + (gxSaved ? (gxWas ? " - 지난 실행에서 켠 값을 불러옴" : "") : " - 기본값") : "현재: 꺼짐 (해석만 함, 진단용" + (gxSaved ? " - 지난 실행에서 끈 값을 불러옴" : "") + ")"); gxState.setTextColor(on ? 0xFFB00020 : 0xFF555555); };
        gx.setOnCheckedChangeListener((b, c) -> gxShow.run()); gxShow.run();
        final CheckBox pat = shortBox("화면 시험 패턴");
        final CheckBox nvp = shortBox("NVRAM 사전 설정 auto-boot=true (실험, 기본 꺼짐)");   // never remembered: unchecked every time the dialog opens
        final CheckBox de = shortBox("디스플레이 이벤트(VBL)");
        final android.widget.Spinner f53Sp = new android.widget.Spinner(this); f53Sp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, G7CloneBoot.FMT53_LABELS)); f53Sp.setSelection(G7CloneBoot.FMT53_OFF);   // fixed choices, never remembered, default OFF
        final View f53u = labelRow("fmt 53(R32Uint) 정수 뷰 (LAGFX_FMT53_UINTVIEW, 기본 끔, 기억 안 함). 정수 읽기 VTMTS 커널이 fmt 53 면을 읽을 때 필요: 끄면 그 dispatch는 거부됨(S26 끔 런 44건 거부, 강제 정수 런 153/153 실행·거부 0). S26 외 기종과 그래픽·타일 경로는 확인 안 됨. 자동은 raw-half를 무시함", f53Sp);
        final CheckBox f53 = shortBox("fmt 53(R32Uint) 하위16비트 half (LAGFX_FMT53_RAWHALF, 시험 비권장: 실제 소비자는 정수 읽기 커널이라 맞지 않음)");
        final android.widget.Spinner vblSp = new android.widget.Spinner(this); vblSp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, G7CloneBoot.VBL_EXP_CHOICES));   // index 0 = "0" = off (default); not remembered
        final CheckBox jex = shortBox("JIT 정확 통계 (G7_STATS_EXACT; 표 최대 96 MiB, 커지는 동안 최대 144 MiB(48+96); 일반 비교 실행은 끔)"); jex.setChecked(G7CloneBoot.readStatsExactMarker(privDir));   // default OFF; the test marker jit_exact only preselects; never remembered
        final String[] jpk = new String[G7CloneBoot.STATS_EXACT_PEAK_CHOICES.length];
        for (int i = 0; i < jpk.length; i++) { int v = G7CloneBoot.STATS_EXACT_PEAK_CHOICES[i]; jpk[i] = (v == 0 ? "제한 없음 (최대 144 MiB)" : v + " MiB") + (v == G7CloneBoot.STATS_EXACT_PEAK_DEFAULT ? " (기본)" : ""); }
        final android.widget.Spinner jpkSp = new android.widget.Spinner(this); jpkSp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, jpk));
        jpkSp.setSelection(peakIndexFor(G7CloneBoot.readStatsExactPeakMarker(privDir)));   // default 100 (index 0); the marker jit_exact_peak only preselects; never remembered
        final TextView jpkNote = new TextView(this); jpkNote.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12); jpkNote.setTextColor(0xFF9A6700);
        final Runnable jpkShow = () -> { int v = G7CloneBoot.STATS_EXACT_PEAK_CHOICES[Math.max(0, Math.min(jpk.length - 1, jpkSp.getSelectedItemPosition()))]; jpkNote.setText(!jex.isChecked() ? "정확 통계 꺼짐: 아래 한도는 쓰이지 않음" : v == 100 ? "100 MiB 한도: 표가 48 MiB(최대 72 MiB, 약 147만 키)에서 멈춰 부팅의 고유 블록 약 200만 개를 모두 기록할 수 없음. 넘친 만큼은 exact_overflow로 세고 exact_* 수치는 부분 결과" : "표 최대 96 MiB, 확장 중 최대 144 MiB(48+96). 고유 블록 약 200만 개를 모두 기록할 수 있음"); };
        jpkSp.setOnItemSelectedListener(new android.widget.AdapterView.OnItemSelectedListener() { @Override public void onItemSelected(android.widget.AdapterView<?> p, View v, int i, long id) { jpkShow.run(); } @Override public void onNothingSelected(android.widget.AdapterView<?> p) { } });
        jex.setOnCheckedChangeListener((b, c) -> jpkShow.run()); jpkShow.run();
        final android.widget.Spinner tub = new android.widget.Spinner(this); final File[] extDrv = externalDrivers(); final String[] drvLabels = new String[G7CloneBoot.VK_DRIVER_LABELS.length + extDrv.length];
        System.arraycopy(G7CloneBoot.VK_DRIVER_LABELS, 0, drvLabels, 0, G7CloneBoot.VK_DRIVER_LABELS.length);
        for (int xi = 0; xi < extDrv.length; xi++) drvLabels[G7CloneBoot.VK_DRIVER_LABELS.length + xi] = "외부 드라이버 " + extDrv[xi].getName() + " (직접 추가, 실험)";
        tub.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, drvLabels)); tub.setSelection(0);   // default = the system driver; never remembered; a Turnip choice that cannot load stops the run (no fallback)
        final CheckBox rbc = shortBox("독립 readback (LAGFX_GPU_READBACK=1, 기본 꺼짐, 기억 안 함; fence 대기로 프레임 경쟁을 가릴 수 있음)"); rbc.setChecked(false);
        final CheckBox wvc = shortBox("write-back 검증 (LAGFX_WB_VERIFY=1, 기본 꺼짐, 기억 안 함)"); wvc.setChecked(false);
        final CheckBox gac = shortBox("Gamma LUT 적용 (LAGFX_GAMMA_APPLY=1, 기본 꺼짐, 기억 안 함; RGB 평면 순서·색공간 미확정, 항등 테이블은 변화 없음)"); gac.setChecked(false);
        final CheckBox rca = shortBox("렌더 캐시 수정 A 끄기 (LAGFX_RES_LOOKUP_VERIFY_ROOT=0, 진단 전용 회귀 시험, 기본 꺼짐=수정 적용, 기억 안 함; 켜면 REDEFINE 뒤 낡은 객체 재사용 방지가 꺼짐)"); rca.setChecked(false);
        final CheckBox rcb = shortBox("렌더 캐시 수정 B 끄기 (LAGFX_RENDER_PIPE_VERIFY_DEP=0, 진단 전용 회귀 시험, 기본 꺼짐=수정 적용, 기억 안 함; 켜면 낡은 파이프라인 재사용 방지가 꺼짐)"); rcb.setChecked(false);
        final CheckBox dtc = shortBox("실험: drop-task operand를 task id로 해석 (LAGFX_DROP_TASK_OPERAND=task, 기본 꺼짐, 기억 안 함; 0x20 drop-task-cache operand를 task id로 직접 해석(기본은 slot>>1). 부팅 결과 비교용 진단. 기기 검증 전)"); dtc.setChecked(false);
        final CheckBox mrc = shortBox("실험: 화면 unmap 전달 (LAGFX_ARM64_MAPPED_RELEASE=1, 기본 꺼짐, 기억 안 함; 게스트가 IOSurface를 unmap하면(mapper op 2) 라이브러리가 그 표면의 되쓰기를 멈춤. 기기 검증 전)"); mrc.setChecked(false);
        final CheckBox wsc = shortBox("진단: 쓰기 섀도 장부 (LAGFX_ARM64_WRITE_SHADOW=1, 기본 꺼짐, 기억 안 함; 읽기 전용, unmap 뒤 게스트 메모리 쓰기를 집계·로그. 동작은 바뀌지 않음)"); wsc.setChecked(false);
        final CheckBox mlc = shortBox("MSAA 페치 강제 (LAGFX_VK_FORCE_MS_LOCAL_READ=1, 기본 꺼짐, 기억 안 함; 기기가 지원 안 함으로 보고해도 실행, 스펙 밖)"); mlc.setChecked(false);
        final CheckBox cpc = shortBox("Compute 실행 (LAGFX_ARM64_COMPUTE=1 + _TEX=1, 기본 켜짐, 마지막 선택을 기억; GPU 실제 실행과 함께만 적용. 게스트의 compute 세그먼트를 실행함. S26 기기 런에서 실행(dispatch 153~204건, 거부 0)이 확인됨. 일부 레코드 배치는 가정이고 Apple 출력과의 픽셀 대조는 없음; 해석하지 못하는 레코드는 그 dispatch만 건너뛰고 건너뛴 횟수를 로그에 남김. 끄는 것은 진단용)"); cpc.setChecked(opts.getBoolean(KEY_COMPUTE_V2, true)); final CheckBox nrc = shortBox("Raster-order 접근 끄기 실험 (LAGFX_VK_NO_RASTER_ORDER=1, 기본 꺼짐, 기억 안 함; framebuffer-fetch 파이프라인을 rasterization-order 플래그 없이 만듦. Turnip A8xx의 36~54초 컴파일·DEVICE_LOST와 관련이 있는지 가르는 시험이며, 겹치는 조각에서 오래된 값을 읽을 수 있음)");
        final CheckBox ldc = shortBox("예전 셰이더 변환(상태 기계 루프) 사용 (LAGFX_DISPATCH_ACYCLIC=0, 기본 꺼짐, 기억 안 함; 기본은 비순환 함수를 구조화된 분기로 변환. 새 변환에서 화면이 달라지는지 비교하는 시험용)"); nrc.setChecked(false);
        final android.widget.Spinner y541Sp = new android.widget.Spinner(this);   // fixed choices, no typed input
        y541Sp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, G7CloneBoot.RGB541_LABELS));
        y541Sp.setSelection(G7CloneBoot.RGB541_RAW);   // DIAGNOSTIC APK default = raw; choose "끔" to restore the previous behaviour
        final View y541 = labelRow("422f 영상 면(Metal 포맷 541) 처리 (LAGFX_422F_RGB541; 기본 = 원본 그대로(raw), 기억 안 함. 끄면 541 면은 지원 안 함으로 거절(S23 끔 런 compute 160/204 건너뜀). raw 값의 의미는 가정이며 Apple 값과의 대조는 없음)", y541Sp);
        final android.widget.Spinner algSp = new android.widget.Spinner(this);   // fixed choices, no typed input
        algSp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, G7CloneBoot.RENDER_PATH_LABELS));
        algSp.setSelection(0);
        final View alg = labelRow("렌더 경로 (기억 안 함)", algSp);
        final CheckBox hlc = shortBox("마지막 화면 유지 (--hold-last-surface, 기본 꺼짐, 기억 안 함; PVG 화면이 전부 검정이 되면 직전의 검정 아닌 화면을 계속 표시. 유지된 그림은 새로 렌더링된 화면이 아님 — 로그의 hold-last-surface 줄 held_frames로 구분; 게스트가 실제로 화면을 지운 경우에도 옛 그림이 보임)"); hlc.setChecked(false);
        final CheckBox poc = shortBox("호스트 포인터 표시 (--pointer-overlay, 기본 꺼짐, 기억 안 함; 호스트가 주입한 입력이 가리키는 위치를 미리보기 화면에 'HOST' 글자가 붙은 십자선으로 그림. 초록 = 게스트 포인터 피드백, 주황 = 호스트 추정. 호스트가 그린 표시일 뿐이며 게스트가 커서를 움직였다는 증거가 아님; 게스트가 입력을 무시해도 표시는 움직임)"); poc.setChecked(false);
        final CheckBox nvc = shortBox("NVRAM 변수 이름·길이 캡처 (--nvram-capture, 기본 꺼짐, 기억 안 함; 게스트가 aux 디스크로 읽고 쓰는 NVRAM 파티션 안의 변수 이름과 길이만 'g7-nvram: ... chrp' 줄로 기록(값은 auto-boot 등 5개 이름만 글자로, 나머지는 해시). 읽기 전용 관찰이며 부팅 모드를 바꾸지 않음. 줄 수 300개 제한)"); nvc.setChecked(false);
        final CheckBox bea = shortBox("부팅 전후 환경 자동 기록 (--boot-env-auto, 기본 켜짐; 일반 복제본 부팅에서 가상 머신을 만들기 전과 정지·flush 뒤에 같은 읽기 전용 내보내기를 한 번씩 하고 before/after/diff 파일을 실행 로그와 같은 이름표의 폴더에 남기며 내보내기 ZIP의 bootenv/에 넣습니다. NVRAM 원시 바이트는 넣지 않습니다. 원본 직접 부팅·COW 복제본에서는 건너뜁니다)");
        bea.setChecked(true);
        final CheckBox bec = shortBox("부팅 환경 내보내기 (--boot-env-export, 기본 꺼짐, 기억 안 함; 가상 머신을 만들지 않고 복제본의 디스크·AUX를 읽기 전용으로 열어 GPT 파티션, APFS 볼륨(이름·UUID·역할), Preboot/Recovery 항목 이름, NVRAM 변수 이름·길이와 시스템 구역 원시 바이트, LocalPolicy 파일 이름·sha256을 'g7-bootenv:' 줄로 이 실행 로그에 기록하고 끝남. 아무것도 쓰지 않으며 ECID는 기록하지 않음. 복제본 전용, 부팅하지 않음. 두 복제본의 로그를 tools/g7-bootenv-compare.py로 비교)"); bec.setChecked(false);
        final CheckBox xic = shortBox("xHCI 이벤트를 인터럽터 0으로 (--xhci-intr-zero, 기본 꺼짐, 기억 안 함; QEMU vmapple의 conditional-intr-mapping과 같은 동작: macOS가 이벤트 링 1·2를 지정해도 모든 xHCI 이벤트를 링 0으로 보냄. 키보드 입력이 게스트에 안 닿는 원인 후보에 대한 실험이며 효과는 미검증)"); xic.setChecked(false);   // default OFF, not remembered
        final CheckBox utc = shortBox("USB 태블릿 포인터 (--usb-tablet, 기본 켜짐, 마지막 선택을 기억; xHCI 두 번째 포트에 절대 좌표 USB 태블릿(QEMU usb-tablet 형식)을 추가하고, 켜면 포인터 입력을 virtio 마우스 대신 이 태블릿으로 보냄. 끄면 지금까지와 같음. USB 모드(A~E) 선택과 관계없이 동작하며, macOS가 태블릿을 인식하기 전에는 기존 상대 마우스가 그대로 쓰입니다. 효과는 미검증)"); utc.setChecked(opts.getBoolean(KEY_USB_TABLET, true));   // default ON and remembered (the last value used for a start): the USB tablet is the absolute pointer; until the guest has configured it the relative virtio mouse is used as before
        final CheckBox ffc = shortBox("빠른 화면 게시 (--shm-frame-ms 33 + --frame-file-auto-ms 250, 기본 꺼짐=100/1000ms, 기억 안 함; 실시간 전체 화면용: 공유 메모리로 약 30 FPS를 시도하고 안 되면 파일로 되돌아갑니다. 러너가 화면이 바뀔 때 최대 초당 4번 전체 해상도 파일을 씁니다(1080p 약 8 MB). 저장소 쓰기가 늘어나는 비용이 있고 효과·부담은 기기 미검증)");
        final CheckBox shc = shortBox("화면 이력 저장(진단) (--screen-history-dir, 기본 꺼짐, 기억 안 함: 화면이 바뀔 때 480x270 그림을 1초에 한 장 이하·60장·32 MiB까지 저장하고 로그 내보내기 ZIP에 넣습니다. 어떤 화면인지는 사람이 그림으로 판단합니다)");
        final CheckBox fcc = shortBox("단계별 프레임 캡처(진단) (--frame-capture-dir, 기본 꺼짐, 기억 안 함: 같은 순간의 PVG 표면 원본(RGBA16Float)과 BGRA8 변환본, 앱이 받는 공유 프레임, boot_args 프레임버퍼를 swap/mapping 번호·해상도·stride·SHA-256과 함께 저장합니다. 처음 PVG 출력, 경로·해상도 전환, 화면 내용이 크게 바뀔 때 자동으로, 또는 아래 \"지금 캡처\" 버튼으로 최대 8세트/400 MiB까지. Vulkan 렌더 직후 이미지(A)와 게스트 write-back(B)은 libapplegfx-vulkan 쪽이라 이 빌드에서는 \"미수집\"으로 표시됩니다. 로그 내보내기 ZIP의 frame_capture/ 폴더에 들어갑니다.)"); fcc.setChecked(false);
        final CheckBox gnc = shortBox("게스트 인터넷(사용자 모드 NAT) (기본 꺼짐, 마지막 선택을 기억: 켜면 게스트가 이 기기의 인터넷에 NAT로 접속합니다(DHCP 10.0.2.15, DNS 10.0.2.3). 별도 실행 파일(libg7cloneboot_net.so)로 시작하며 Turnip과 함께 켜면 libg7cloneboot_net_tu.so로 시작합니다. macOS 설치(복구)에 필요합니다. 끄면 게스트 네트워크는 완전히 꺼진 상태입니다.)"); gnc.setChecked(opts.getBoolean(KEY_GUEST_NET, false));
        final CheckBox f9c = shortBox("정점 형식 9를 Metal 순서(RGBA)로 (LAGFX_VERTEX_FMT9=rgba, 기본 꺼짐, 기억 안 함: 실험. 기본값은 BGRA 순서로 읽는 보정이며 '파란 UI가 빨갛게 보인다'는 이전 관찰에서 들어왔지만 근거 기록이 저장소에 없습니다. 켜고 색이 바르게 나오는지 같은 장면으로 비교해 주세요. 그 외에는 아무것도 바꾸지 않습니다.)"); f9c.setChecked(false);
        final CheckBox qrc = shortBox("격리 기록만 (GPU 장치 손실 때 쓰이던 파이프라인을 파일에 기록만 함, 아무것도 건너뛰지 않음; LAGFX_QUARANTINE_FILE, 기본 꺼짐, 기억 안 함; 기기 미검증)");
        final CheckBox qac = shortBox("격리 적용 (실험적 장애 회피, 기본 꺼짐: 기록된 파이프라인을 건너뜀. 컴파일 중 손실=즉시 적용, 여러 파이프라인을 쓴 실행 중 손실=같은 것이 두 번 기록돼야 적용. 같은 기기·드라이버·라이브러리 빌드에만 적용. 화면 일부가 안 그려질 수 있음; 건너뛴 수는 g7-quarantine 줄)");
        final CheckBox prc = shortBox("Qualcomm -13 자동 재시도(실패한 파이프라인을 의미 보존 변형으로 다시 만듦, 기본 꺼짐)");
        final CheckBox pra = shortBox("  근사 변형도 허용(결과가 다를 수 있음, 로그에 APPROX 표시; 위 항목이 켜져 있을 때만)");
        final CheckBox umo = shortBox("진단: 쓰지 않는 attachment의 쓰기 마스크 보정 끄기(수정 전 동작, 기본 꺼짐)");
        final CheckBox dlc = shortBox("진단: Metal DontCare attachment를 LOAD로 처리(기존 내용 보존, 기본 꺼짐)");
        final CheckBox dcc = shortBox("진단: Metal DontCare attachment를 CLEAR(0)로 처리(위 항목보다 우선, 기본 꺼짐)");
        final CheckBox qxc = shortBox("격리 목록 초기화 (이번 실행 시작 때 기록 파일을 비움; 위 두 항목 중 하나가 켜져 있을 때만)");
        final CheckBox suc = shortBox("Uber 건너뛰기 (임시 호환 경로, LAGFX_SKIP_UBER=1, 기본 꺼짐, 기억 안 함; VfxXgh/A2Xghfc 파이프라인을 만들지 않고 해당 draw를 건너뜀. 정식 해결이 아님; 건너뛴 draw 수는 g7-uber-skip 줄에 기록; Qualcomm 시동 디스크 화면과 비교용)"); suc.setChecked(false);
        final CheckBox dmc = shortBox("Dispatch 루프 상한 256 진단 (LAGFX_DISPATCH_MAX_ITERS=256, 기본 꺼짐, 기억 안 함; 번역된 Uber의 dispatch 루프 종료 조건을 65536에서 256으로 낮춤; 렌더 결과가 달라질 수 있는 진단 전용)"); dmc.setChecked(false);
        final CheckBox pcc = shortBox("파이프라인 캐시 파일 실험 (LAGFX_PIPELINE_CACHE=<앱 외부 파일 폴더>/g7_pipeline_cache.bin, 기본 꺼짐, 기억 안 함; 17~54초 컴파일의 결과를 파일에 저장해 다음 실행에서 드라이버가 재사용할 수 있게 함. 첫 컴파일은 줄이지 않고 DEVICE_LOST와 무관하며, Turnip이 실제로 재사용하는지는 기기 검증 안 됨)"); pcc.setChecked(false);
        final CheckBox tsc = shortBox("실험: TLB 무효화 동기화 (HV_TLBI_SYNC_SINGLE=1, 기본 꺼짐, 기억 안 함; 한 페이지·소범위 TLB 무효화가 다른 CPU의 진행 중인 접근이 끝날 때까지 기다림. 호스트 시험만 했고 기기 검증 안 됨; 성능이 낮아질 수 있음)"); tsc.setChecked(false);
        final CheckBox jrc = shortBox("JIT 죽은 코드 메모리 반환 (HV_JIT_RELEASE=1, 기본 꺼짐, 기억 안 함; 전체 비우기마다 죽은 코드 영역의 페이지를 시스템에 돌려줌. 256 MB 한도는 그대로. 효과는 기기 검증 안 됨; g7-jit-release 줄에 횟수 기록)"); jrc.setChecked(false);
        final CheckBox pac = shortBox("파이프라인 컴파일 비동기 실험 (LAGFX_PIPE_ASYNC=1, 기본 꺼짐, 기억 안 함; Turnip에서 20~30초 걸리는 컴파일 동안 장치 전체가 멈추지 않게 명령을 링에 보류함; Render Replay 캡처가 켜져 있으면 이 옵션은 동작하지 않고 동기로 컴파일함; 기기 검증 안 됨)"); pac.setChecked(false);
        final CheckBox pch = shortBox("파이프라인 채널별 보류 실험 (LAGFX_PIPE_CHAN_HOLD=1, 비동기 컴파일을 켠 경우에만 의미 있음, 기본 꺼짐, 기억 안 함; 컴파일을 기다리는 채널만 보류하고 다른 채널의 exec는 계속 실행. 가짜 느린 컴파일로 호스트 시험만 했고 기기 검증 안 됨)"); pch.setChecked(false);
        final CheckBox ssc = shortBox("SPIR-V SSA 승격 실험 (LAGFX_SPV_SSA=3, MAXPHI=8, 기본 꺼짐, 기억 안 함; 큰 셰이더의 로컬 변수를 값으로 바꿔 크기를 줄임, 동일 결과는 미증명)"); ssc.setChecked(false);
        final CheckBox fb0c = shortBox("초기 프레임버퍼 관찰 (g7-fb0, 60초; 기본 꺼짐, F0 전용 실행에서만 켜고 J0/J1 시간 비교에서는 끔)"); fb0c.setChecked(false);   // default OFF, not remembered
        final CheckBox gd = shortBox("셰이더·파이프라인 저장");
        final boolean cdcWas = opts.getBoolean(KEY_REPLAY, false);   // default OFF; the last value used for a start
        final CheckBox fdc = shortBox("최종 합성 draw 덤프 (LAGFX_ARM64_DUMP_FINAL=1, 기본 꺼짐, 기억 안 함: 화면 표면에 연결된 마지막 패스의 draw·버퍼 일부만 크기 제한으로 저장. GPU 실제 실행과 셰이더·파이프라인 저장도 필요)");
        final CheckBox nac = shortBox("NaN 최초 발생 추적 (LAGFX_ARM64_NAN_ATTR=1, 기본 꺼짐, 기억 안 함: 관찰만 하며 값은 바꾸지 않음. GPU 실제 실행과 셰이더·파이프라인 저장도 필요)");
        final CheckBox ndc = shortBox("draw별 NaN 상태 (LAGFX_ARM64_NAN_ATTR_DRAWS=1, 기본 꺼짐, 기억 안 함: NaN 최초 발생 추적과 함께 켬. 패스를 draw마다 나눠 느려질 수 있음. 관찰만 하며 값은 바꾸지 않음)");
        final CheckBox gwc = shortBox("30초 공백 관찰 (LAGFX_GAPWATCH=1, 기본 꺼짐, 기억 안 함: 게스트가 10초 넘게 GPU 명령을 안 보낼 때 호스트 상태만 주기적으로 기록. 응답·완료·인터럽트를 만들지 않음)");
        final CheckBox vcc = shortBox("VTMTS compute 캡처 (LAGFX_ARM64_DUMP_COMPUTE=vtmts, 기본 꺼짐, 기억 안 함: VTMTS dispatch의 상수 버퍼·샘플러·소스/대상 표면 바이트(전후)와 실제 실행된 셰이더 모듈을 별도 예산으로 저장. 관찰 전용. 셰이더/파이프라인 저장·GPU 실제 실행과 함께만 적용)"); vcc.setChecked(false);
        final CheckBox vkc = shortBox("VTMTS 커널만 끄기 (LAGFX_ARM64_COMPUTE_SKIP_KERNEL=VTMTS, 기본 꺼짐, 기억 안 함: 이름에 VTMTS가 들어간 compute 커널의 dispatch만 건너뛰고 횟수를 로그에 남김. 진단용 비교 시험이며 화면 보정이 아님)"); vkc.setChecked(false);
        // margin switch: only meaningful with the VTMTS capture (vcc); disabled and cleared while vcc is off, so it can never be on without it
        final CheckBox vmc = shortBox("VTMTS 여백 캡처 (LAGFX_ARM64_DUMP_COMPUTE_MARGIN=1, 기본 꺼짐, 기억 안 함: VTMTS 컴퓨트 캡처를 켰을 때만 적용. 예산을 넘는 쓰기 대상은 아래 몇 행과 오른쪽 몇 열만 저장해 소스 텍스처가 이미지 예산을 쓰게 함. 관찰 전용)"); vmc.setChecked(false); vmc.setEnabled(false);
        vcc.setOnCheckedChangeListener((vb, von) -> { vmc.setEnabled(von); if (!von) vmc.setChecked(false); });
        final CheckBox cdc = shortBox("Render Replay 캡처 (LAGFX_ARM64_DUMP_DATA=1)"); cdc.setChecked(cdcWas);
        final TextView cdcState = new TextView(this); cdcState.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        final int[] cdcFromChoices = { 0, 120, 250, 380 };   // capture window start (draw number): 0 = the library default, the first 256 draws; fixed choices only (no typed input)
        final android.widget.Spinner cdcFrom = new android.widget.Spinner(this); cdcFrom.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, new String[] { "캡처 구간: 처음부터 (기본)", "캡처 구간: draw 120번부터", "캡처 구간: draw 250번부터 (후반)", "캡처 구간: draw 380번부터 (끝쪽)" }));
        { int fromWas = opts.getInt(KEY_REPLAY_FROM, 0); for (int q = 0; q < cdcFromChoices.length; q++) if (cdcFromChoices[q] == fromWas) cdcFrom.setSelection(q); }
        final android.widget.Spinner cdcPass = new android.widget.Spinner(this); cdcPass.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, G7CloneBoot.CAPTURE_PASS_LABELS));   // fixed presets only; not remembered (a heavy capture must be chosen on purpose, every start)
        final CheckBox aau = shortBox("게스트 소리 출력 (AAudio, HV_AAUDIO=1, 실험, 기본 꺼짐: 켜면 게스트 오디오를 폰 스피커로 내보냅니다. 못 열면 소리 없이 계속)"); aau.setChecked(false);   // never persisted
        final CheckBox dmm = shortBox("물리 화면 크기 400×300mm (HV_DISPLAY_MM, 실험, 기본 꺼짐: 켜면 게스트에 원본 Mac 호스트와 같은 물리 크기를 알립니다. 꺼두면 현재 값 400×225mm)"); dmm.setChecked(false);   // never persisted
        final CheckBox injFast = shortBox("입력 빠른 처리 (G7_INJECT_FAST=1, 실험, 기본 꺼짐: 이동 대기 단축·키 연속 처리)"); injFast.setChecked(false);   // never persisted
        final CheckBox injTap = shortBox("키 탭 전달 확인 (G7_INJECT_TAP=1, 실험, 기본 꺼짐: DOWN 전달 확인 후 20ms 유지·UP)"); injTap.setChecked(false);   // never persisted
        final android.widget.Spinner dispMode = new android.widget.Spinner(this); dispMode.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, G7CloneBoot.DISPLAY_MODE_LABELS)); dispMode.setSelection(0);   // fixed choices, never persisted: every start begins at the default size
        final CheckBox cdcAsync = shortBox("캡처 비동기 기록 (LAGFX_CAPTURE_ASYNC=1, 성능 실험, 기본 꺼짐; 큐가 차면 그 exec의 캡처가 버려질 수 있음)"); cdcAsync.setChecked(false);   // never persisted: the first capture run stays synchronous
        final CheckBox dd = shortBox("그리기별 진단 (G7_DRAW_DIAG)"); dd.setChecked(opts.getBoolean(KEY_DRAW_DIAG, true));   // default ON, independent of Render Replay
        final TextView ddState = new TextView(this); ddState.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        final Runnable ddShow = () -> ddState.setText(dd.isChecked() ? "현재: 켜짐 (draw별 요약 로그, 용량 제한, 기본값)" : "현재: 꺼짐 (G7_DRAW_DIAG=0)");
        dd.setOnCheckedChangeListener((b, c) -> ddShow.run()); ddShow.run();
        final CheckBox ok = shortBox("복제본 디스크·AUX 쓰기 동의(원본은 쓰지 않음)");
        final LinearLayout box = new LinearLayout(this); box.setOrientation(LinearLayout.VERTICAL); box.setPadding(pad * 2, pad, pad * 2, pad);
        box.addView(cloneView.root); box.addView(labelRow("USB 모드", usbSp)); box.addView(labelRow("부팅 모드", bmSp)); box.addView(bmNote); box.addView(labelRow("실행 시간", limSp)); box.addView(labelRow("JIT 크기", jitSp)); box.addView(labelRow("게스트 RAM", ramSp)); box.addView(ramNote);
        final android.widget.Spinner fpsSp = new android.widget.Spinner(this); fpsSp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, FPS_LABELS)); fpsSp.setSelection(Math.max(0, Math.min(FPS_MS.length - 1, opts.getInt(KEY_FPS, 0))));   // the last choice is remembered (default 10 fps = the runner default); it overrides the older "빠른 화면 게시" box when above 10
        box.addView(labelRow("화면 갱신 속도 (10fps 초과를 고르면 아래 '빠른 화면 게시' 설정보다 우선)", fpsSp));
        optFpsSp = fpsSp;
        final android.content.SharedPreferences perfOpts = getSharedPreferences(OPTS_PREFS, MODE_PRIVATE);
        final android.widget.Spinner cpuSp = new android.widget.Spinner(this); { String[] l = new String[G7CloneBoot.CPU_CHOICES.length]; for (int i = 0; i < l.length; i++) l[i] = G7CloneBoot.CPU_CHOICES[i] + "개" + (G7CloneBoot.CPU_CHOICES[i] == G7CloneBoot.CPUS ? " (기본)" : " (실험)"); cpuSp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, l)); cpuSp.setSelection(Math.max(0, Math.min(l.length - 1, perfOpts.getInt(KEY_PERF_CPU, 0)))); }
        final android.widget.Spinner logSp = new android.widget.Spinner(this); { String[] l = {"info (기본)", "trace (진단용, 느려질 수 있음)", "warn"}; logSp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, l)); logSp.setSelection(Math.max(0, Math.min(l.length - 1, perfOpts.getInt(KEY_PERF_LOG, 0)))); }
        final android.widget.Spinner wbdSp = new android.widget.Spinner(this); { String[] l = {"0 전체 복사 (기본)", "1 변경 행만 (실험)", "2 검증 전용(복사량 그대로)", "3 변경 행만 + 행 비교 (LAGFX_WB_DIRTY_DIFF, 실험)"}; wbdSp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, l)); wbdSp.setSelection(Math.max(0, Math.min(l.length - 1, perfOpts.getInt(KEY_PERF_WBD, 0)))); }
        final android.widget.Spinner dvSp = new android.widget.Spinner(this); { String[] l = {"0 세그먼트마다 I/O (기본, 기존 방식)", "1 요청당 한 번에 I/O (벡터, 실험)"}; dvSp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, l)); dvSp.setSelection(Math.max(0, Math.min(l.length - 1, perfOpts.getInt(KEY_PERF_DV, 0)))); }
        final android.widget.Spinner lnSp = new android.widget.Spinner(this); { String[] l = {"0 끔 (기본)", "1 화면 복사만 잠금 밖 (프레임 찢김 가능, 실험)", "2 GPU 대기·되쓰기 잠금 밖 (실험)", "3 둘 다 (실험)"}; lnSp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, l)); lnSp.setSelection(Math.max(0, Math.min(l.length - 1, perfOpts.getInt(KEY_PERF_LN, 0)))); }
        final android.widget.Spinner waSp = new android.widget.Spinner(this); { String[] l = {"0 끔 (기본)", "1 되쓰기 감사 (진단 실행, 느려짐)"}; waSp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, l)); waSp.setSelection(Math.max(0, Math.min(l.length - 1, perfOpts.getInt(KEY_PERF_WA, 0)))); }
        optCpuSp = cpuSp; optLogSp = logSp; optWbdSp = wbdSp; optDvSp = dvSp; optLnSp = lnSp; optWaSp = waSp;
        box.addView(labelRow("게스트 vCPU 수 (4는 실험: 장치 잠금이 풀리기 전에는 느려질 수 있음)", cpuSp));
        box.addView(labelRow("라이브러리 로그 수준 (info가 기본, trace는 줄마다 기록해 느려질 수 있음)", logSp));
        box.addView(labelRow("GPU 되쓰기 범위 (LAGFX_WB_DIRTY, 되쓰기가 켜져 있을 때만 의미 있음)", wbdSp));
        box.addView(labelRow("GPU 되쓰기 감사 (LAGFX_WB_AUDIT; 진단 전용, 이 실행의 FPS·설치 시간은 성능 비교에 쓰지 않음; g7_wb_audit.json 생성)", waSp));
        box.addView(labelRow("장치 잠금 축소 (G7_LOCK_NARROW; 호스트 시험만 거침, 한 번에 하나만 바꿔 비교)", lnSp));
        box.addView(labelRow("디스크 I/O 방식 (VM 시작 때 정해짐; 1은 기기 검증 전 실험)", dvSp));
        box.addView(sectionLabel("GPU")); box.addView(gx); box.addView(gxState);
        box.addView(labelRow("화면 되쓰기", gw));
        box.addView(aau); box.addView(dmm); box.addView(injFast); box.addView(injTap); box.addView(gnc); box.addView(f9c); box.addView(y541); box.addView(f53u); box.addView(f53); box.addView(alg); box.addView(shc); box.addView(fcc); box.addView(nrc); box.addView(ldc); box.addView(pcc); box.addView(suc); box.addView(qrc); box.addView(qac); box.addView(qxc); box.addView(prc); box.addView(pra); box.addView(dlc); box.addView(dcc); box.addView(umo); box.addView(dmc); box.addView(hlc); box.addView(poc); box.addView(nvc); box.addView(xic); box.addView(utc); box.addView(ffc); box.addView(bec); box.addView(bea); box.addView(sectionLabel("Vulkan 드라이버")); box.addView(labelRow("Vulkan 드라이버 (Turnip 선택 시 실패해도 기본으로 바꾸지 않음)", tub)); box.addView(sectionLabel("실험 및 진단")); box.addView(pat); box.addView(nvp); box.addView(de); box.addView(labelRow("VBL 실험 (LAGFX_VBL_EXP; upstream = 원본 방식(bit 3만·원인 비트 없음), 기본 끔, 기억 안 함)", vblSp)); box.addView(fb0c); box.addView(rbc); box.addView(wvc); box.addView(gac); box.addView(rca); box.addView(rcb); box.addView(dtc); box.addView(mlc); box.addView(mrc); box.addView(wsc); box.addView(ssc); box.addView(pac); box.addView(pch); box.addView(cpc); box.addView(jex); box.addView(labelRow("정확 통계 메모리 한도", jpkSp)); box.addView(jpkNote); box.addView(gd); box.addView(dd); box.addView(ddState); box.addView(cdc); box.addView(fdc); box.addView(nac); box.addView(ndc); box.addView(gwc); box.addView(vcc); box.addView(vkc); box.addView(vmc); box.addView(cdcState); box.addView(cdcFrom); box.addView(cdcPass); box.addView(cdcAsync); box.addView(dispMode);
        box.addView(jrc); box.addView(tsc);
        box.addView(sectionLabel("GPU 기능 프로필 (실험, 기본값, 기억 안 함)"));
        final android.widget.Spinner gpSp = new android.widget.Spinner(this); gpSp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, G7CloneBoot.GPU_PROFILE_LABEL)); gpSp.setSelection(0); box.addView(gpSp);
        box.addView(sectionLabel("macOS에 알리는 GPU 기능만 바꿉니다(호스트 GPU·Vulkan·셰이더는 그대로). 대체 렌더링 경로를 고르는지는 기기에서 확인해야 하며, 화면이 깨지거나 부팅이 멈추면 성공이 아닙니다."));
        final Runnable cdcShow = () -> {
            boolean want = cdc.isChecked(), active = want && gx.isChecked() && gd.isChecked();
            cdcState.setText(!want ? "현재: 꺼짐 (기본값)" : active ? "현재: 켜짐 - draw별 버퍼·텍스처·어태치먼트 저장(최대 256 draw·128 MiB)" + (cdcWas ? " - 지난 실행에서 켠 값을 불러옴" : "")
                    : "현재: 켜짐으로 선택했지만 적용되지 않음 - GPU 실제 실행과 셰이더·파이프라인 저장도 켜야 합니다");
            cdcState.setTextColor(active ? 0xFFB00020 : want ? 0xFF9A6700 : 0xFF555555);
        };
        final TextView diagSavedTv = new TextView(this); diagSavedTv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        { final String sd = G7CloneBoot.savedDiagText(cdcWas, opts.getInt(KEY_REPLAY_FROM, 0), opts.getInt(KEY_PERF_LOG, 0), opts.getInt(KEY_PERF_WBD, 0), opts.getInt(KEY_PERF_DV, 0), opts.getInt(KEY_PERF_LN, 0), opts.getInt(KEY_PERF_WA, 0));
          diagSavedTv.setText(sd.isEmpty() ? "지난 실행에서 기억된 진단 설정: 없음 (정상 부팅 값)" : "지난 실행에서 쓴 진단 설정: " + sd + " ('사용자 지정'에 보존됨).");
          diagSavedTv.setTextColor(sd.isEmpty() ? 0xFF555555 : 0xFF9A6700); }
        { int at = box.indexOfChild(cdcState); box.addView(diagSavedTv, at + 1); }   // same place as before (right after the capture state line); declared above because the views must exist first
        cdc.setOnCheckedChangeListener((b, c) -> cdcShow.run()); gx.setOnCheckedChangeListener((b, c) -> { gxShow.run(); cdcShow.run(); }); gd.setOnCheckedChangeListener((b, c) -> cdcShow.run()); cdcShow.run();
        // every setting of G7BootProfile bound to its control: the ONE place where a name meets a view. The profile, the reset, the presets, the summary, the comparison and the log use only this map.
        final LinkedHashMap<String, G7BootProfile.Field> pf = new LinkedHashMap<>();
        pf.put("gx", boxField(gx)); pf.put("cpc", boxField(cpc)); pf.put("gd", boxField(gd)); pf.put("dd", boxField(dd)); pf.put("wsc", boxField(wsc)); pf.put("tsc", boxField(tsc)); pf.put("mrc", boxField(mrc)); pf.put("jrc", boxField(jrc));
        pf.put("de", boxField(de)); pf.put("f53", boxField(f53)); pf.put("utc", boxField(utc)); pf.put("gnc", boxField(gnc)); pf.put("bea", boxField(bea)); pf.put("bec", boxField(bec)); pf.put("cdc", boxField(cdc)); pf.put("fdc", boxField(fdc));
        pf.put("nac", boxField(nac)); pf.put("ndc", boxField(ndc)); pf.put("gwc", boxField(gwc)); pf.put("vcc", boxField(vcc)); pf.put("vkc", boxField(vkc)); pf.put("vmc", boxField(vmc)); pf.put("rbc", boxField(rbc)); pf.put("wvc", boxField(wvc));
        pf.put("gac", boxField(gac)); pf.put("rca", boxField(rca)); pf.put("rcb", boxField(rcb)); pf.put("dtc", boxField(dtc)); pf.put("mlc", boxField(mlc)); pf.put("nrc", boxField(nrc)); pf.put("ldc", boxField(ldc)); pf.put("f9c", boxField(f9c));
        pf.put("suc", boxField(suc)); pf.put("dmc", boxField(dmc)); pf.put("qrc", boxField(qrc)); pf.put("qac", boxField(qac)); pf.put("qxc", boxField(qxc)); pf.put("prc", boxField(prc)); pf.put("pra", boxField(pra)); pf.put("umo", boxField(umo));
        pf.put("dlc", boxField(dlc)); pf.put("dcc", boxField(dcc)); pf.put("pcc", boxField(pcc)); pf.put("pac", boxField(pac)); pf.put("pch", boxField(pch)); pf.put("ssc", boxField(ssc)); pf.put("jex", boxField(jex)); pf.put("pat", boxField(pat));
        pf.put("nvp", boxField(nvp)); pf.put("nvc", boxField(nvc)); pf.put("fb0c", boxField(fb0c)); pf.put("ffc", boxField(ffc)); pf.put("shc", boxField(shc)); pf.put("fcc", boxField(fcc)); pf.put("hlc", boxField(hlc)); pf.put("poc", boxField(poc));
        pf.put("xic", boxField(xic)); pf.put("aau", boxField(aau)); pf.put("dmm", boxField(dmm)); pf.put("cdcasync", boxField(cdcAsync)); pf.put("injfast", boxField(injFast)); pf.put("injtap", boxField(injTap));
        pf.put("wb", new G7BootProfile.Field() { @Override public String get() { return String.valueOf(gw.getCheckedRadioButtonId() - 3000); } @Override public void set(String v) { gw.check(3000 + Integer.parseInt(v)); } });
        pf.put("f53m", choiceField(f53Sp, null)); pf.put("y541", choiceField(y541Sp, null)); pf.put("usb", choiceField(usbSp, null)); pf.put("disp", choiceField(dispMode, null)); pf.put("fps", choiceField(fpsSp, null)); pf.put("alg", choiceField(algSp, null)); pf.put("gp", choiceField(gpSp, null)); pf.put("cdcpass", choiceField(cdcPass, null));   // these are numbered choices: the value is the number
        pf.put("ram", choiceField(ramSp, strings(G7GuestRam.CHOICES))); pf.put("cpu", choiceField(cpuSp, strings(G7CloneBoot.CPU_CHOICES))); pf.put("jit", choiceField(jitSp, strings(G7CloneBoot.JIT_MB_CHOICES))); pf.put("limit", choiceField(limSp, strings(G7CloneBoot.RUN_SECONDS_CHOICES)));
        pf.put("jpk", choiceField(jpkSp, strings(G7CloneBoot.STATS_EXACT_PEAK_CHOICES))); pf.put("cdcfrom", choiceField(cdcFrom, strings(cdcFromChoices))); pf.put("vbl", choiceField(vblSp, G7CloneBoot.VBL_EXP_CHOICES)); pf.put("loglvl", choiceField(logSp, G7CloneBoot.LOG_LEVEL_CHOICES));
        pf.put("wbd", choiceField(wbdSp, G7CloneBoot.WB_DIRTY_CHOICES)); pf.put("wa", choiceField(waSp, G7CloneBoot.WB_AUDIT_CHOICES)); pf.put("ln", choiceField(lnSp, G7CloneBoot.LOCK_NARROW_CHOICES)); pf.put("dv", choiceField(dvSp, G7CloneBoot.DISK_VEC_CHOICES));
        { final String[] dv = new String[drvLabels.length]; for (int i = 0; i < dv.length; i++) dv[i] = i < G7CloneBoot.VK_DRIVER_LABELS.length ? String.valueOf(i) : "ext:" + extDrv[i - G7CloneBoot.VK_DRIVER_LABELS.length].getName(); pf.put("vk", choiceField(tub, dv)); }
        final boolean recBoot = recoveryBootFlow;
        final java.util.function.Consumer<Boolean> load = custom -> {   // true = the person's own values, false = the recommendation
            LinkedHashMap<String, String> v = custom ? G7BootProfile.unpack(plan.customPack) : G7BootProfile.recommended();
            if (recBoot) v.put("limit", "600");
            own[0] = custom; if (custom) v.put("ram", String.valueOf(ownRam.getAsInt()));
            List<String> bad = G7BootProfile.apply(v, pf);
            if (!bad.isEmpty()) status.setText("적용하지 못한 설정: " + bad);
        };
        load.accept(plan.custom);
        { final int mj = G7CloneBoot.readJitMarker(privDir); if (mj != G7CloneBoot.JIT_MB_DEFAULT) jitSp.setSelection(jitIndexFor(mj)); if (G7CloneBoot.readStatsExactMarker(privDir)) jex.setChecked(true); }   // the test marker files still preselect; the start then reports them as a difference
        regroupBootDialog(box, pf, load, plan, cloneView.root, ramSp, ramNote, gxState, cloneSp, usbSp, bmSp, limSp, jitSp, tub, vblSp, jpkSp, gw, gx, dd, cpc, gd,
                new CheckBox[]{pat, de, fb0c, ffc, utc, poc, hlc, xic, gnc},
                new CheckBox[]{rbc, wvc, gac, rca, rcb, dtc, mlc, mrc, wsc, cpc, suc, dmc, gd, cdc, fdc, nac, ndc, gwc, vcc, vkc, vmc, nrc, ldc, f9c},
                new CheckBox[]{pcc, pac, pch, ssc, jrc, tsc, jex},
                new CheckBox[]{shc, nvc, nvp, dd, fcc},
                new CheckBox[]{bec, bea},
                new CheckBox[]{aau, dmm, injFast, injTap});
        box.addView(sectionLabel("동의 (체크하지 않으면 '부팅 시작'을 누른 뒤 한 번 묻습니다)")); box.addView(ok);
        final android.widget.ScrollView sv = new android.widget.ScrollView(this); sv.addView(box);   // the dialog's own buttons stay at the bottom; only the options scroll
        final boolean recFlow = recoveryBootFlow; recoveryBootFlow = false;
        final boolean quick = quickStart; quickStart = false;
        final boolean[] agreed = {false};   // the write consent given in the question before THIS start; never stored
        final Runnable startBody = () -> {
            G7CrashLog.step("BOOT-STEP-01", "boot start button pressed");
            int mode = Math.max(0, Math.min(4, usbSp.getSelectedItemPosition()));
            int limIdx = Math.max(0, Math.min(G7CloneBoot.RUN_SECONDS_CHOICES.length - 1, limSp.getSelectedItemPosition()));
            final int seconds = G7CloneBoot.RUN_SECONDS_CHOICES[limIdx];
            G7Storage.setPatternMarker(privDir, pat.isChecked());
            if (G7BootMode.mayTouchPreseedMarker(bec.isChecked())) G7Storage.setPreseedMarker(privDir, nvp.isChecked());   // "0" when unchecked, so an old marker can never carry over; an export-only run (no machine) leaves the marker alone
            G7CloneBoot.bootMode = G7BootMode.NORMAL;   /* the NVRAM change is applied by the app (applyBootChoice) before the start, never by the runner */   // an unconfirmed mode is refused by G7CloneBoot.start with the reason
            G7CloneBoot.gpuExec = gx.isChecked();
            opts.edit().putBoolean(KEY_GPU_EXEC_V2, gx.isChecked()).apply();   // remembered for the next dialog (a cancelled dialog saves nothing)
            { final int ci = Math.max(0, Math.min(G7CloneBoot.CPU_CHOICES.length - 1, cpuSp.getSelectedItemPosition())), li = Math.max(0, Math.min(G7CloneBoot.LOG_LEVEL_CHOICES.length - 1, logSp.getSelectedItemPosition())), wi = Math.max(0, Math.min(G7CloneBoot.WB_DIRTY_CHOICES.length - 1, wbdSp.getSelectedItemPosition()));
              G7CloneBoot.cpus = G7CloneBoot.CPU_CHOICES[ci]; G7CloneBoot.logLevel = G7CloneBoot.LOG_LEVEL_CHOICES[li]; G7CloneBoot.wbDirty = G7CloneBoot.WB_DIRTY_CHOICES[wi];
              final int di = Math.max(0, Math.min(G7CloneBoot.DISK_VEC_CHOICES.length - 1, dvSp.getSelectedItemPosition())); G7CloneBoot.diskVectored = G7CloneBoot.DISK_VEC_CHOICES[di];
              final int ni = Math.max(0, Math.min(G7CloneBoot.LOCK_NARROW_CHOICES.length - 1, lnSp.getSelectedItemPosition())); G7CloneBoot.lockNarrow = G7CloneBoot.LOCK_NARROW_CHOICES[ni];
              final int ai = Math.max(0, Math.min(G7CloneBoot.WB_AUDIT_CHOICES.length - 1, waSp.getSelectedItemPosition())); G7CloneBoot.wbAudit = G7CloneBoot.WB_AUDIT_CHOICES[ai];
              opts.edit().putInt(KEY_PERF_CPU, ci).putInt(KEY_PERF_LOG, li).putInt(KEY_PERF_WBD, wi).putInt(KEY_PERF_DV, di).putInt(KEY_PERF_LN, ni).putInt(KEY_PERF_WA, ai).apply(); }
            G7CloneBoot.jitMb = G7CloneBoot.JIT_MB_CHOICES[Math.max(0, Math.min(G7CloneBoot.JIT_MB_CHOICES.length - 1, jitSp.getSelectedItemPosition()))];
            final int ramSel = G7GuestRam.CHOICES[Math.max(0, Math.min(G7GuestRam.CHOICES.length - 1, ramSp.getSelectedItemPosition()))];
            { final LinkedHashMap<String, String> now = G7BootProfile.collect(pf); G7CloneBoot.profileValues = now;   // logged with the run and compared with the environment and arguments really built
              final boolean rec = G7BootProfile.diff(now).isEmpty(); final String cn = clones.get(pick[0]).getName(); final int had = G7GuestRam.load(privDir, cn);
              final android.content.SharedPreferences.Editor pe = prof.edit().putString("last_clone", cn);
              if (!recFlow) { pe.putBoolean("custom", !rec); if (!rec) pe.putString("custom_values", G7BootProfile.pack(G7BootProfile.forStorage(now))).putInt("ram_custom_" + cn, Integer.parseInt(now.get("ram"))); else if (had != G7GuestRam.DEFAULT_MB) pe.putInt("ram_custom_" + cn, had); }   // the clone's own RAM choice survives a run with the recommendation
              pe.apply(); }
            { final boolean ramSaved = G7GuestRam.save(privDir, clones.get(pick[0]).getName(), ramSel);   // this clone's own setting; the start reads it back, so a restart uses the same value
              if (!ramSaved) { status.setText("게스트 RAM 설정을 저장하지 못해 시작하지 않았습니다."); return; } }
            final int fpsSel = Math.max(0, Math.min(FPS_MS.length - 1, fpsSp.getSelectedItemPosition()));   // 10/20/30/60 fps = the runner's shared-memory publish interval 100/50/33/16 ms; 10 fps = the runner's own default (nothing on the command line)
            G7CloneBoot.quarantineFile = (qrc.isChecked() || qac.isChecked()) ? new java.io.File(getFilesDir(), "g7_lagfx_quarantine.txt").getPath() : null; G7CloneBoot.quarantineApply = qac.isChecked(); G7CloneBoot.quarantineReset = qxc.isChecked(); G7CloneBoot.pipeRetry = !prc.isChecked() ? 0 : pra.isChecked() ? 2 : 1; G7CloneBoot.dontCareMode = dcc.isChecked() ? 2 : dlc.isChecked() ? 1 : 0; G7CloneBoot.unwrittenMaskOff = umo.isChecked(); G7CloneBoot.holdLastSurface = hlc.isChecked(); G7CloneBoot.pointerOverlay = poc.isChecked(); G7CloneBoot.nvramCapture = nvc.isChecked(); G7CloneBoot.xhciIntrZero = xic.isChecked(); G7CloneBoot.usbTablet = utc.isChecked(); G7CloneBoot.frameFileAutoMs = (ffc.isChecked() || fpsSel > 0) ? (G7ShmFrame.LOADED ? 500 : 250) : 1000;
            G7CloneBoot.gpuProfile = Math.max(0, Math.min(G7CloneBoot.GPU_PROFILE_ENV.length - 1, gpSp.getSelectedItemPosition()));
            G7CloneBoot.rgb541Mode = y541Sp.getSelectedItemPosition(); G7CloneBoot.renderPath = algSp.getSelectedItemPosition(); G7CloneBoot.shmFrameMs = fpsSel > 0 ? FPS_MS[fpsSel] : ffc.isChecked() ? 33 : 0; G7CloneBoot.screenHistory = shc.isChecked(); G7CloneBoot.frameCapture = fcc.isChecked(); G7CloneBoot.guestNet = gnc.isChecked(); G7CloneBoot.fmt9Rgba = f9c.isChecked(); G7CloneBoot.bootEnvExport = bec.isChecked(); G7CloneBoot.bootEnvAuto = bea.isChecked(); G7CloneBoot.skipUber = suc.isChecked(); G7CloneBoot.dispatchCap256 = dmc.isChecked(); G7CloneBoot.fb0 = fb0c.isChecked(); G7CloneBoot.gpuReadback = rbc.isChecked(); G7CloneBoot.wbVerify = wvc.isChecked(); G7CloneBoot.gammaApply = gac.isChecked(); G7CloneBoot.resLookupVerifyRootOff = rca.isChecked(); G7CloneBoot.renderPipeVerifyDepOff = rcb.isChecked(); G7CloneBoot.dropTaskOperandTask = dtc.isChecked(); G7CloneBoot.msLocalReadForce = mlc.isChecked(); G7CloneBoot.mappedRelease = mrc.isChecked(); G7CloneBoot.writeShadow = wsc.isChecked(); G7CloneBoot.spvSsa = ssc.isChecked(); G7CloneBoot.pipeAsync = pac.isChecked(); G7CloneBoot.pipeChanHold = pch.isChecked(); G7CloneBoot.computeExp = cpc.isChecked(); G7CloneBoot.noRasterOrder = nrc.isChecked(); G7CloneBoot.oldDispatch = ldc.isChecked(); { File pxd = getExternalFilesDir(null); G7CloneBoot.pipeCacheFile = pcc.isChecked() ? new File(pxd != null ? pxd : getFilesDir(), "g7_pipeline_cache.bin") : null; }
            final int tubPos = tub.getSelectedItemPosition();
            if (tubPos >= G7CloneBoot.VK_DRIVER_LABELS.length && tubPos - G7CloneBoot.VK_DRIVER_LABELS.length < extDrv.length) {
                G7CloneBoot.externalDriverName = extDrv[tubPos - G7CloneBoot.VK_DRIVER_LABELS.length].getName(); G7CloneBoot.externalDriverDir = externalDriverStore(); G7CloneBoot.vkDriver = G7CloneBoot.VK_EXTERNAL;
            } else G7CloneBoot.vkDriver = Math.max(0, Math.min(G7CloneBoot.VK_DRIVER_FILES.length - 1, tubPos));
            G7CloneBoot.statsExact = jex.isChecked();
            G7CloneBoot.jitRelease = jrc.isChecked(); G7CloneBoot.tlbiSyncSingle = tsc.isChecked();
            G7CloneBoot.statsExactPeakMib = G7CloneBoot.STATS_EXACT_PEAK_CHOICES[Math.max(0, Math.min(G7CloneBoot.STATS_EXACT_PEAK_CHOICES.length - 1, jpkSp.getSelectedItemPosition()))];
            G7CloneBoot.vblExp = G7CloneBoot.VBL_EXP_CHOICES[Math.max(0, Math.min(G7CloneBoot.VBL_EXP_CHOICES.length - 1, vblSp.getSelectedItemPosition()))];
            G7CloneBoot.displayEvents = de.isChecked(); G7CloneBoot.fmt53RawHalf = f53.isChecked(); G7CloneBoot.fmt53Mode = Math.max(0, Math.min(G7CloneBoot.FMT53_LABELS.length - 1, f53Sp.getSelectedItemPosition()));
            G7CloneBoot.captureData = cdc.isChecked();
            G7CloneBoot.nanAttr = nac.isChecked() && gx.isChecked() && gd.isChecked();
            G7CloneBoot.nanAttrDraws = ndc.isChecked() && G7CloneBoot.nanAttr;
            G7CloneBoot.gapWatch = gwc.isChecked(); G7CloneBoot.vtmtsCapture = vcc.isChecked(); G7CloneBoot.vtmtsSkip = vkc.isChecked(); G7CloneBoot.vtmtsMargin = vmc.isChecked() && vcc.isChecked();
            G7CloneBoot.captureFinal = fdc.isChecked() && gx.isChecked() && gd.isChecked();
            int cdcFromVal = cdcFromChoices[Math.max(0, Math.min(cdcFromChoices.length - 1, cdcFrom.getSelectedItemPosition()))];
            G7CloneBoot.captureDrawFrom = cdcFromVal;
            G7CloneBoot.capturePassPreset = Math.max(0, Math.min(G7CloneBoot.CAPTURE_PASS_RANGES.length - 1, cdcPass.getSelectedItemPosition()));
            G7CloneBoot.displayModeIdx = Math.max(0, Math.min(G7CloneBoot.DISPLAY_MODE_VALUES.length - 1, dispMode.getSelectedItemPosition()));
            G7CloneBoot.captureAsync = cdcAsync.isChecked(); G7CloneBoot.injectFast = injFast.isChecked(); G7CloneBoot.aaudio = aau.isChecked(); G7CloneBoot.displayMm = dmm.isChecked(); G7CloneBoot.injectTap = injTap.isChecked();
            G7CloneBoot.drawDiag = dd.isChecked();
            opts.edit().putBoolean(KEY_DRAW_DIAG, dd.isChecked()).putInt(KEY_FPS, fpsSel).apply();
            opts.edit().putBoolean(KEY_USB_TABLET, utc.isChecked()).putBoolean(KEY_GUEST_NET, gnc.isChecked()).putBoolean(KEY_COMPUTE_V2, cpc.isChecked()).apply();
            opts.edit().putBoolean(KEY_REPLAY, cdc.isChecked()).putInt(KEY_REPLAY_FROM, G7CloneBoot.captureDrawFrom).apply();
            G7CloneBoot.gpuWritebackMode = Math.max(0, Math.min(2, gw.getCheckedRadioButtonId() - 3000));
            File xd = getExternalFilesDir(null);
            G7CloneBoot.airCaptureBase = new File(xd != null ? xd : getFilesDir(), "g7_aircapture");
            G7CloneBoot.gpuDumpDir = gd.isChecked() ? new File(xd != null ? xd : getFilesDir(), "g7_gpudump") : null;
            G7CrashLog.step("BOOT-STEP-02", "dialog settings read");
            G7CrashLog.mark("boot start pressed clone=" + clones.get(pick[0]).getName() + " usb=" + mode + " seconds=" + seconds);
            final File bootClone = clones.get(pick[0]);
            final int bootChoice = G7BootMode.effectiveDialogChoice(Math.max(0, Math.min(2, bmSp.getSelectedItemPosition())), bec.isChecked());   // 0 normal / 1 Recovery / 2 NVRAM as is; an export-only run (boot-env export checked) is always 2: it never writes the NVRAM
            final Runnable startNow = () -> {
            try {
            G7CloneBoot.Start st = G7CloneBoot.start(nativeDirRef, extDirRef, privDir, getFilesDir(), bootClone, ok.isChecked() || agreed[0] || recFlow, runnerSt(), mode, seconds);
            { final List<String> mm = G7CloneBoot.profileMismatch; status.setText(st.message + (st.started && mm != null && !mm.isEmpty() ? "\n⚠ 고른 설정과 실제 실행 인수가 다릅니다. 이 실행은 기준 시험으로 쓰지 마세요:\n" + android.text.TextUtils.join("\n", mm) : "")); }
            showStartRefused(st, bootClone);
            if (st.started) {
                G7RunService.restart().register(new G7RestartController.Params(bootClone, mode == G7CloneBoot.USB_AUTOBOOT_FIX ? G7CloneBoot.USB_PORT_GETENV : mode, seconds), G7RunService.starterFor(nativeDirRef, extDirRef, privDir, getFilesDir()));
                cbtn.setEnabled(false); cbStop.setEnabled(true); startRunService(); cbootPoll();
            }
            } catch (RuntimeException | Error ex) {   // the start must show its reason, not close the app
                G7CrashLog.record(Thread.currentThread().getName(), ex);
                status.setText("부팅 시작 중 오류가 나 시작하지 않았습니다: " + ex + "\n(자세한 내용: 앱 안 g7_app_crash.txt, 아래 '직전 앱 오류'에도 표시됩니다)");
            }
            };
            // Every start of a clone asks how to boot it (normal / Recovery / as the NVRAM is): leftover Recovery variables make even a "normal" start enter Recovery, and a normal start must not close the Recovery way for good.
            if (!recFlow) {
                G7CrashLog.step("BOOT-STEP-03", "boot-mode choice from the dialog=" + bootChoice + " clone=" + bootClone.getName());
                applyBootChoice(bootClone, bootChoice, G7RecoveryExp.hasRecoverySettings(bootClone), startNow);
            } else startNow.run();
        };
        final Runnable onStart = () -> {   // compares the screen with the recommendation, shows what differs and asks for the write consent when it was not ticked: one question at most
            if (recFlow) { startBody.run(); return; }
            final LinkedHashMap<String, String> cur = G7BootProfile.collect(pf);
            final List<String> diff = G7BootProfile.diff(cur);
            if (diff.isEmpty() && ok.isChecked()) { startBody.run(); return; }
            final AlertDialog.Builder q = new AlertDialog.Builder(this).setTitle(diff.isEmpty() ? "부팅 시작 확인" : "⚠ 권장 설정과 " + diff.size() + "개 다릅니다")
                    .setMessage(clones.get(pick[0]).getName() + " · " + (diff.isEmpty() ? G7BootProfile.NAME + " v" + G7BootProfile.VERSION : G7BootProfile.CUSTOM_NAME + "\n\n" + android.text.TextUtils.join("\n", diff))
                            + "\n\n부팅 모드: " + bmSp.getSelectedItem() + "\n시작하면 이 복제본의 디스크·AUX에 기록합니다(원본은 쓰지 않음).").setNegativeButton("취소", null);
            if (diff.isEmpty()) q.setPositiveButton("동의하고 시작", (d, w) -> { agreed[0] = true; startBody.run(); });
            else q.setPositiveButton("권장값으로 시작", (d, w) -> { agreed[0] = true; load.accept(false); startBody.run(); })
                  .setNeutralButton("현재 값으로 시작", (d, w) -> { agreed[0] = true; startBody.run(); });
            q.show();
        };
        if (quick) { onStart.run(); return; }   // the button on the main screen: the same values and the same question, without the settings window
        final AlertDialog dlg = new AlertDialog.Builder(this).setTitle(recFlow ? "Recovery 부팅 시작(설정 적용 완료: " + clones.get(pick[0]).getName() + ")" : "복제본 부팅").setView(sv)
                .setNegativeButton("취소", null)
                .setNeutralButton("도움말", null)
                .setPositiveButton(recFlow ? "Recovery 부팅 시작" : "부팅 시작", (d, w) -> onStart.run()).create();
        wireHelp(dlg);
        dlg.show();
        fitFullScreen(dlg);
        if (recFlow) dlg.getButton(AlertDialog.BUTTON_POSITIVE).performClick();   // one flow: the Recovery dialog already chose the clone and said what is written; the boot dialog's remembered options apply and it starts
    }

    /** Which profile applies now (G7BootProfile.planFor) and remembers that this recommendation was seen. Settings only: no clone, disk or NVRAM file is opened for writing. */
    private G7BootProfile.Plan profilePlan(String clone) {
        final android.content.SharedPreferences p = getSharedPreferences(PROFILE_PREFS, MODE_PRIVATE), o = getSharedPreferences(OPTS_PREFS, MODE_PRIVATE);
        final LinkedHashMap<String, String> old = new LinkedHashMap<>();   // what an app without profiles remembered
        final String[][] flags = {{KEY_GPU_EXEC_V2, "gx"}, {KEY_COMPUTE_V2, "cpc"}, {KEY_USB_TABLET, "utc"}, {KEY_GUEST_NET, "gnc"}, {KEY_DRAW_DIAG, "dd"}, {KEY_REPLAY, "cdc"}};
        for (String[] f : flags) if (o.contains(f[0])) old.put(f[1], o.getBoolean(f[0], false) ? "1" : "0");
        final Object[][] nums = {{KEY_PERF_CPU, "cpu", strings(G7CloneBoot.CPU_CHOICES)}, {KEY_PERF_LOG, "loglvl", G7CloneBoot.LOG_LEVEL_CHOICES}, {KEY_PERF_WBD, "wbd", G7CloneBoot.WB_DIRTY_CHOICES}, {KEY_PERF_DV, "dv", G7CloneBoot.DISK_VEC_CHOICES},
                {KEY_PERF_LN, "ln", G7CloneBoot.LOCK_NARROW_CHOICES}, {KEY_PERF_WA, "wa", G7CloneBoot.WB_AUDIT_CHOICES}};
        for (Object[] n : nums) if (o.contains((String) n[0])) { final String[] c = (String[]) n[2]; final int i = o.getInt((String) n[0], 0); if (i >= 0 && i < c.length) old.put((String) n[1], c[i]); }
        if (o.contains(KEY_REPLAY_FROM)) old.put("cdcfrom", String.valueOf(o.getInt(KEY_REPLAY_FROM, 0)));
        if (o.contains(KEY_FPS)) old.put("fps", String.valueOf(o.getInt(KEY_FPS, 0)));
        if (clone != null) { final int r = G7GuestRam.load(privDir, clone); if (!old.isEmpty() || r != G7GuestRam.DEFAULT_MB) old.put("ram", String.valueOf(r)); }
        final G7BootProfile.Plan plan = G7BootProfile.planFor(p.getString("seen_id", null), p.getInt("seen_version", 0), p.getBoolean("custom", false), p.getString("custom_values", null), old);
        if (plan.updated) {
            final android.content.SharedPreferences.Editor e = p.edit().putString("seen_id", G7BootProfile.ID).putInt("seen_version", G7BootProfile.VERSION).putBoolean("custom", false);
            if (plan.customPack != null) e.putString("custom_values", plan.customPack);
            e.apply();
        }
        if (!plan.note.isEmpty()) profileNote = plan.note;
        return plan;
    }
    /** The clone a start uses unless another is picked: the one of the last start, else the one whose AUX changed last. */
    private int defaultClone(List<File> clones) {
        final String last = getSharedPreferences(PROFILE_PREFS, MODE_PRIVATE).getString("last_clone", null); int best = 0; long t = -1;
        for (int i = 0; i < clones.size(); i++) { if (clones.get(i).getName().equals(last)) return i; final long m = new File(clones.get(i), "macos_aux.img").lastModified(); if (m > t) { t = m; best = i; } }
        return best;
    }
    private void refreshQuickInfo() {
        bg.execute(() -> {
            final List<File> cl = G7CloneBoot.listBootable(privDir); final String name = cl.isEmpty() ? null : cl.get(defaultClone(cl)).getName();
            final G7BootProfile.Plan plan = profilePlan(name); final java.util.Map<String, String> v = plan.values;
            runOnUiThread(() -> quickInfo.setText("가상 머신: " + (name == null ? "없음 (복제본을 먼저 만드세요)" : name) + "\n실행 프로필: " + plan.title() + "\n메모리 " + v.get("ram") + " MiB · GPU 가속 " + ("1".equals(v.get("gx")) ? "켜짐" : "꺼짐")
                    + (profileNote.isEmpty() ? "" : "\n" + profileNote)));
        });
    }
    private static String[] strings(int[] a) { String[] s = new String[a.length]; for (int i = 0; i < a.length; i++) s[i] = String.valueOf(a[i]); return s; }
    private static G7BootProfile.Field boxField(final CheckBox c) { return new G7BootProfile.Field() { @Override public String get() { return c.isChecked() ? "1" : "0"; } @Override public void set(String v) { c.setChecked("1".equals(v)); } }; }
    /** values == null: the value is the position itself. */
    private static G7BootProfile.Field choiceField(final android.widget.Spinner s, final String[] values) {
        return new G7BootProfile.Field() {
            @Override public String get() { int i = Math.max(0, s.getSelectedItemPosition()); return values == null ? String.valueOf(i) : values[Math.min(i, values.length - 1)]; }
            @Override public void set(String v) { int i = values == null ? Integer.parseInt(v) : java.util.Arrays.asList(values).indexOf(v); if (i < 0 || i >= s.getCount()) throw new IllegalArgumentException(v); s.setSelection(i); }
        };
    }
    static final String PROFILE_PREFS = "g7exec_boot_profile";
    private volatile String profileNote = "";   // kept while the screen lives: the message of the one open that applied a new recommendation
    private TextView quickInfo; private boolean quickStart;   // quickStart: the next confirmCloneBoot() starts from the main-screen button

    /** The boot dialog uses the whole window (portrait, landscape, split screen): the options scroll in the middle and the dialog's own buttons (cancel / help / start) stay in the bar at the bottom, always visible. Layout only. */
    private static void fitFullScreen(AlertDialog dlg) {
        android.view.Window w = dlg.getWindow();
        if (w == null) return;
        w.setLayout(android.view.ViewGroup.LayoutParams.MATCH_PARENT, android.view.ViewGroup.LayoutParams.MATCH_PARENT);
        w.setSoftInputMode(android.view.WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
    }

    /** Applies the boot-mode choice made in the boot dialog (0 normal / 1 Recovery / 2 NVRAM as is / 3 cancel), then starts. Backup first; any failure shows the reason and does NOT start. Normal clears Recovery variables only when present. */
    private void applyBootChoice(final File clone, final int w, final boolean hasRec, final Runnable startNow) {
        G7CrashLog.step("BOOT-STEP-04", "boot-mode choice=" + (w == 0 ? "normal" : w == 1 ? "recovery" : w == 2 ? "as-is" : "cancel") + " clone=" + clone.getName());
        if (w == 3) return;
        if (w == 2 || !G7BootMode.writesNvram(w, hasRec, G7CloneBoot.bootEnvExport)) { startNow.run(); return; }   // as is, or an export-only run: nothing is backed up or written
        if (w == 0 && !hasRec) { startNow.run(); return; }   // normal and nothing to clear: no write, no backup
        status.setText("NVRAM 백업 후 " + (w == 0 ? "Recovery 설정 해제" : "Recovery 설정 적용") + " 중… (" + clone.getName() + ")");
        new Thread(() -> {
            String[] berr = {""};
            final boolean already = w == 1 && G7RecoveryExp.alreadyApplied(clone, 3);   // a second press: no new backup (it would hold the edited state)
            final File bak = already ? null : G7RecoveryExp.backupRegion(clone, getFilesDir(), berr);
            final G7RecoveryExp.Outcome o = already ? new G7RecoveryExp.Outcome(true, "이 복제본에는 이미 Recovery 설정이 있어 다시 쓰지 않고 그대로 부팅합니다.", new java.util.ArrayList<String>())
                    : bak == null ? new G7RecoveryExp.Outcome(false, "NVRAM 백업을 만들지 못해 바꾸지 않았고 부팅도 하지 않았습니다: " + berr[0], new java.util.ArrayList<String>())
                    : w == 0 ? G7RecoveryExp.clear(clone) : G7RecoveryExp.applyToClone(clone, 3);
            if (w == 0 && bak != null) G7RecoveryExp.logClear(new File(getFilesDir(), "g7_recovery_exp.txt"), clone.getName(), bak.getName(), o);
            else if (w == 1 && !already) G7RecoveryExp.log(new File(getFilesDir(), "g7_recovery_exp.txt"), clone.getName(), "(boot-mode choice)", 3, o);
            runOnUiThread(() -> {
                status.setText((o.ok ? "" : "하지 않았습니다: ") + o.message + (bak != null ? "\n백업: " + bak.getName() : ""));
                if (o.ok) startNow.run();
            });
        }, "g7-bootmode").start();
    }

    /** The clone's NVRAM still says "start Recovery" (boot-command=recover / recovery-boot-mode, left by a Recovery experiment). Ask: clear it then boot normally, boot as is, or cancel. Clearing backs the 1 MiB NVRAM region up first and changes only those variables. */
    private void askClearRecovery(final File clone, final Runnable startNow) {
        final String msg = clone.getName() + "의 부팅 설정에 Recovery 시작 값이 남아 있어, 그대로 일반 부팅해도 Recovery로 들어갑니다.\n\n"
                + "설정 해제 후 일반 부팅: Recovery 관련 값(boot-command, recovery-boot-mode, iboot-failure-reason)만 지우고 부팅합니다. 디스크와 다른 설정은 그대로이며, 지우기 전에 NVRAM 백업을 만듭니다(되돌리기: '기존 부팅 설정 복원').\n"
                + "그대로 부팅: 아무것도 바꾸지 않고 시작합니다(Recovery로 들어갈 수 있음).";
        new AlertDialog.Builder(this).setTitle("Recovery 설정이 남아 있습니다").setMessage(msg)
                .setPositiveButton("설정 해제 후 일반 부팅", (d, w) -> {
                    String[] berr = {""};
                    File bak = G7RecoveryExp.backupRegion(clone, getFilesDir(), berr);
                    if (bak == null) { status.setText("NVRAM 백업을 만들지 못해 해제하지 않았고 부팅도 하지 않았습니다: " + berr[0]); return; }
                    G7RecoveryExp.Outcome o = G7RecoveryExp.clear(clone);
                    G7RecoveryExp.logClear(new File(getFilesDir(), "g7_recovery_exp.txt"), clone.getName(), bak.getName(), o);
                    if (!o.ok) { status.setText("Recovery 설정을 해제하지 못해 부팅하지 않았습니다: " + o.message); return; }
                    status.setText(o.message + "\n백업: " + bak.getName());
                    startNow.run();
                })
                .setNeutralButton("그대로 부팅", (d, w) -> startNow.run())
                .setNegativeButton("취소", null).show();
    }

    /** Boot-dialog options that are remembered between starts (SharedPreferences, private to the app). Every default is OFF except GPU 실제 실행 (ON since the first macOS boot tests). */
    /** the performance options of the start dialog (vCPU count, library log level, write-back range): remembered like the others; the macOS install preset sets log=info, wb=0, vCPU=2 and the 10 fps publish rate */
    static final String KEY_PERF_CPU = "perf_cpu_v1", KEY_PERF_LOG = "perf_log_v1", KEY_PERF_WBD = "perf_wbd_v1", KEY_PERF_DV = "perf_dv_v1", KEY_PERF_LN = "perf_ln_v1", KEY_PERF_WA = "perf_wa_v1";
    private android.widget.Spinner optRamSp, optCpuSp, optLogSp, optWbdSp, optFpsSp, optDvSp, optLnSp, optWaSp;
    static final String OPTS_PREFS = "g7exec_boot_options", KEY_USB_TABLET = "usb_tablet_v2", KEY_GUEST_NET = "guest_net_v1", KEY_COMPUTE_V2 = "compute_v2",   /* v2: Compute became a default-ON feature; no earlier key existed (it was never remembered) */ KEY_GPU_EXEC_V2 = "gpu_exec_v2",   /* v2: the old "gpu_exec" key was written on every start, so a stored false could be the old default, not a choice; it is ignored */ KEY_REPLAY = "render_replay", KEY_REPLAY_FROM = "render_replay_from", KEY_DRAW_DIAG = "draw_diag", KEY_FPS = "fps_sel";   // the write consent is NOT here: it is ticked by hand for every run

    /** Device memory as Android reports it (ActivityManager.MemoryInfo: totalMem, availMem), for the guest-RAM check; unknown = -1. */
    private G7GuestRam.MemProvider activityMem() {
        return new G7GuestRam.MemProvider() {
            private android.app.ActivityManager.MemoryInfo mi() { android.app.ActivityManager am = (android.app.ActivityManager) getSystemService(ACTIVITY_SERVICE); if (am == null) return null; android.app.ActivityManager.MemoryInfo m = new android.app.ActivityManager.MemoryInfo(); am.getMemoryInfo(m); return m; }
            @Override public long totalMib() { android.app.ActivityManager.MemoryInfo m = mi(); return m == null ? -1 : m.totalMem >> 20; }
            @Override public long availMib() { android.app.ActivityManager.MemoryInfo m = mi(); return m == null ? -1 : m.availMem >> 20; }
        };
    }

    /** The activity takes no Intent input (a source rule), so the test hook is a marker file; see G7CloneBoot.readJitMarker. */
    static int jitIndexFor(int mb) { int def = 0; for (int i = 0; i < G7CloneBoot.JIT_MB_CHOICES.length; i++) { if (G7CloneBoot.JIT_MB_CHOICES[i] == mb) return i; if (G7CloneBoot.JIT_MB_CHOICES[i] == G7CloneBoot.JIT_MB_DEFAULT) def = i; } return def; }
    static int peakIndexFor(int mib) { for (int i = 0; i < G7CloneBoot.STATS_EXACT_PEAK_CHOICES.length; i++) if (G7CloneBoot.STATS_EXACT_PEAK_CHOICES[i] == mib) return i; return 0; }
    /**
     * Re-arranges the already built boot-dialog views (see G7BootDialogUi): short option names with the detail behind an info mark,
     * groups (basic and screen/input open, the advanced ones folded), presets, reset, developer-mode switch and a live summary of what
     * the start button will apply. Every option keeps its own view object and default; nothing is added or removed here.
     */
    private void regroupBootDialog(final LinearLayout box, final java.util.Map<String, G7BootProfile.Field> pf, final java.util.function.Consumer<Boolean> load, final G7BootProfile.Plan plan, final View cloneRoot, final View ramField, final View ramNote, final View gxState, final android.widget.Spinner cloneSp, final android.widget.Spinner usbSp, final android.widget.Spinner bmSp, final android.widget.Spinner limSp,
                                   final android.widget.Spinner jitSp, final android.widget.Spinner tub, final android.widget.Spinner vblSp, final android.widget.Spinner jpkSp,
                                   final android.widget.RadioGroup gw, final CheckBox gx, final CheckBox dd, final CheckBox cpcRef, final CheckBox gdRef,
                                   CheckBox[] screen, CheckBox[] gpu, CheckBox[] perf, CheckBox[] log, CheckBox[] export, CheckBox[] devBoxes) {
        final G7BootDialogUi.Group gScreen = new G7BootDialogUi.Group(this, "화면·입력", true, false);
        final G7BootDialogUi.Group gGpu = new G7BootDialogUi.Group(this, "GPU 고급", false, true);
        final G7BootDialogUi.Group gPerf = new G7BootDialogUi.Group(this, "성능 실험", false, true);
        final G7BootDialogUi.Group gLog = new G7BootDialogUi.Group(this, "로그·진단", false, true);
        final G7BootDialogUi.Group gExp = new G7BootDialogUi.Group(this, "부팅 환경 내보내기", false, false);
        // the run-time tuning rows (JIT size, screen rate, vCPU, log level, write-back range / audit, device lock, disk I/O, screen write-back) and the four experimental toggles that used to sit open under the basic settings: one folded group, header always visible
        final G7BootDialogUi.Group gDev = new G7BootDialogUi.Group(this, "속도·로그·되쓰기 등 개발자 설정", false, false);
        final java.util.ArrayList<View> devFields = new java.util.ArrayList<>(java.util.Arrays.asList(jitSp, optFpsSp, optCpuSp, optLogSp, optWbdSp, optWaSp, optLnSp, optDvSp, gw));
        for (CheckBox c : devBoxes) gDev.boxes.add(c);
        final java.util.IdentityHashMap<View, G7BootDialogUi.Group> gm = new java.util.IdentityHashMap<>();
        final G7BootDialogUi.Group[] gs = {gScreen, gGpu, gPerf, gLog, gExp};
        final CheckBox[][] sets = {screen, gpu, perf, log, export};
        final java.util.ArrayList<CheckBox> all = new java.util.ArrayList<>();
        for (int i = 0; i < gs.length; i++) for (CheckBox c : sets[i]) { if (gm.containsKey(c)) continue; gm.put(c, gs[i]); gs[i].boxes.add(c); all.add(c); }
        final java.util.ArrayList<View> kids = new java.util.ArrayList<>();
        for (int i = 0; i < box.getChildCount(); i++) kids.add(box.getChildAt(i));
        box.removeAllViews();
        final LinearLayout top = new LinearLayout(this); top.setOrientation(LinearLayout.VERTICAL);
        final LinearLayout vk = new LinearLayout(this); vk.setOrientation(LinearLayout.VERTICAL);
        G7BootDialogUi.Group last = null; boolean seenGrouped = false;
        final LinearLayout simple = new LinearLayout(this); simple.setOrientation(LinearLayout.VERTICAL);   // the everyday part: machine, profile, memory, GPU
        final LinearLayout profBox = new LinearLayout(this); profBox.setOrientation(LinearLayout.VERTICAL);
        for (View v : kids) {
            final boolean ramRow = v instanceof LinearLayout && ((LinearLayout) v).getChildCount() == 2 && ((LinearLayout) v).getChildAt(1) == ramField;
            if (v == cloneRoot || ramRow || v == ramNote || v == gx || v == gxState) {
                simple.addView(v); if (v == cloneRoot) simple.addView(profBox);
            } else if (v instanceof CheckBox && gm.containsKey(v)) {
                seenGrouped = true; last = gm.get(v);
                last.body.addView(G7BootDialogUi.optionRow(this, (CheckBox) v));
            } else if (!seenGrouped && isDevField(v, devFields, devBoxes)) {
                gDev.body.addView(v);
            } else if (!seenGrouped) {
                top.addView(v);
            } else if (v instanceof TextView && "Vulkan 드라이버".contentEquals(((TextView) v).getText())) {
                vk.addView(v); last = null;
            } else if (v instanceof LinearLayout && ((LinearLayout) v).getChildCount() == 2 && ((LinearLayout) v).getChildAt(1) == tub) {
                vk.addView(v); last = null;
            } else if (v instanceof TextView && "실험 및 진단".contentEquals(((TextView) v).getText())) {
                // replaced by the group headers
            } else if (last != null) {
                last.body.addView(v);
            } else {
                top.addView(v);
            }
        }
        { boolean nonDefault = gw.getCheckedRadioButtonId() != 3001 || jitSp.getSelectedItemPosition() != jitIndexFor(G7CloneBoot.JIT_MB_DEFAULT);
          for (android.widget.Spinner q : new android.widget.Spinner[]{optFpsSp, optCpuSp, optLogSp, optWbdSp, optWaSp, optLnSp, optDvSp}) if (q != null && q.getSelectedItemPosition() != 0) nonDefault = true;
          for (CheckBox c : devBoxes) if (c.isChecked()) nonDefault = true;
          gDev.open = nonDefault; gDev.refreshHeader(); }
        final TextView sumTop = new TextView(this); sumTop.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14); sumTop.setTypeface(null, android.graphics.Typeface.BOLD);
        final TextView sumApplied = new TextView(this); sumApplied.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12); sumApplied.setBackgroundColor(0x14000000);
        final int pd = (int) (8 * getResources().getDisplayMetrics().density); sumApplied.setPadding(pd, pd, pd, pd);
        final TextView profTv = new TextView(this); profTv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15); profTv.setTypeface(null, android.graphics.Typeface.BOLD);
        final CheckBox dev = shortBox("개발자 고급 모드");
        dev.setChecked(plan.custom);
        final Runnable refresh = () -> {   // names every applied value from the same table (G7BootProfile)
            boolean d = dev.isChecked();
            gGpu.header.setVisibility(d ? View.VISIBLE : View.GONE); gPerf.header.setVisibility(d ? View.VISIBLE : View.GONE); gLog.header.setVisibility(d ? View.VISIBLE : View.GONE);
            for (G7BootDialogUi.Group g : new G7BootDialogUi.Group[]{gGpu, gPerf, gLog}) { if (!d) g.body.setVisibility(View.GONE); else g.refreshHeader(); }
            gScreen.refreshHeader(); gExp.refreshHeader(); gDev.refreshHeader();
            int n = gx.isChecked() ? 1 : 0; for (CheckBox c : all) { G7BootDialogUi.paint(c); if (c.isChecked()) n++; }
            G7BootDialogUi.paint(gx);
            sumTop.setText("선택된 기능: " + n + "개"); sumTop.setTextColor(n > 0 ? G7BootDialogUi.OK_GREEN : 0xFF222222);
            final LinkedHashMap<String, String> now = G7BootProfile.collect(pf); final List<String> df = G7BootProfile.diff(now);
            profTv.setText("실행 프로필: " + (df.isEmpty() ? G7BootProfile.NAME + " v" + G7BootProfile.VERSION : "⚠ " + G7BootProfile.CUSTOM_NAME + " (권장값과 " + df.size() + "개 다름)")); profTv.setTextColor(df.isEmpty() ? G7BootDialogUi.OK_GREEN : 0xFF9A6700);
            StringBuilder all1 = new StringBuilder("시작 시 적용: 복제본 " + cloneSp.getSelectedItem() + " · 부팅 모드 " + bmSp.getSelectedItem());
            for (java.util.Map.Entry<String, String> e : now.entrySet()) if (!"0".equals(e.getValue())) all1.append("\n").append(G7BootProfile.label(e.getKey())).append(": ").append("1".equals(e.getValue()) ? "켜짐(1)" : e.getValue());
            sumApplied.setText(all1 + "\n그 밖의 항목은 모두 꺼짐(0)" + (df.isEmpty() ? "" : "\n\n권장값과 다른 항목:\n" + android.text.TextUtils.join("\n", df)));
        };
        final LinearLayout presets = new LinearLayout(this); presets.setOrientation(LinearLayout.VERTICAL);
        for (final G7BootProfile.Preset p : G7BootProfile.presets()) presets.addView(G7BootDialogUi.presetCard(this, presets, p.name, p.text, v -> {
            final List<String> bad = G7BootProfile.apply(p.set, pf); if (!bad.isEmpty()) status.setText("적용하지 못한 설정: " + bad); refresh.run(); }));
        final LinearLayout ps = new LinearLayout(this); ps.setOrientation(LinearLayout.VERTICAL);
        { TextView pl = new TextView(this); pl.setText("프리셋 (아래 설정값만 바꿉니다. 복원·디스크 초기화·복제본 선택·부팅 모드는 바뀌지 않습니다)"); pl.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12); pl.setTextColor(0xFF555555); ps.addView(pl); }
        ps.addView(presets);
        profBox.addView(profTv);
        if (!profileNote.isEmpty()) { TextView pn = new TextView(this); pn.setText(profileNote); pn.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12); profBox.addView(pn); }
        profBox.addView(G7BootDialogUi.button(this, "권장 설정으로", v -> { load.accept(false); refresh.run(); }));   // the only reset
        if (plan.customPack != null) profBox.addView(G7BootDialogUi.button(this, "사용자 지정 불러오기", v -> { load.accept(true); refresh.run(); }));
        dev.setOnClickListener(v -> refresh.run());
        final G7BootDialogUi.Group adv = new G7BootDialogUi.Group(this, "고급 설정", false, false);
        box.addView(simple); box.addView(adv.header); box.addView(adv.body);
        final LinearLayout adv_box = adv.body; adv_box.addView(sumTop); adv_box.addView(ps); adv_box.addView(dev);
        adv_box.addView(sectionLabel("기본 실행 설정")); adv_box.addView(top);
        adv_box.addView(gDev.header); adv_box.addView(gDev.body);
        adv_box.addView(gScreen.header); adv_box.addView(gScreen.body);
        adv_box.addView(vk);
        adv_box.addView(gGpu.header); adv_box.addView(gGpu.body); adv_box.addView(gPerf.header); adv_box.addView(gPerf.body); adv_box.addView(gLog.header); adv_box.addView(gLog.body);
        adv_box.addView(gExp.header); adv_box.addView(gExp.body);
        adv_box.addView(sumApplied);
        refresh.run();
        final Runnable[] tick = new Runnable[1];
        tick[0] = () -> { refresh.run(); if (box.isAttachedToWindow()) box.postDelayed(tick[0], 400); };
        box.post(tick[0]);
    }

    /** A row of the run-time tuning group: a label row whose field is one of the given spinners / the write-back radio group, or one of the experimental check boxes. */
    private static boolean isDevField(View v, java.util.List<View> fields, CheckBox[] boxes) {
        if (v instanceof CheckBox) { for (CheckBox c : boxes) if (c == v) return true; return false; }
        if (v instanceof LinearLayout && ((LinearLayout) v).getChildCount() == 2) { View f = ((LinearLayout) v).getChildAt(1); for (View x : fields) if (x == f) return true; }
        return false;
    }
    private CheckBox shortBox(String text) { CheckBox c = new CheckBox(this); c.setText(text); c.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14); return c; }
    private TextView sectionLabel(String text) { TextView t = new TextView(this); t.setText(text); t.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12); t.setTypeface(null, android.graphics.Typeface.BOLD); t.setPadding(0, (int) (10 * getResources().getDisplayMetrics().density), 0, 0); return t; }
    private LinearLayout labelRow(String label, View field) {
        LinearLayout r = new LinearLayout(this); r.setOrientation(LinearLayout.HORIZONTAL); r.setGravity(android.view.Gravity.CENTER_VERTICAL);
        TextView t = new TextView(this); t.setText(label); t.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        r.addView(t, new LinearLayout.LayoutParams((int) (92 * getResources().getDisplayMetrics().density), LinearLayout.LayoutParams.WRAP_CONTENT));
        r.addView(field, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        return r;
    }
    /** The long descriptions that used to sit under every option; the button does not close the boot dialog. */
    private static final String HELP_TEXT =
            "USB 모드: A 없음(기존 복제본 부팅) / B USB 장치 포트만 / C 포트 + 초기 열거(일반 VM과 같은 조건) / D C + 복구 환경변수 5개 읽기 전용 조회(getenv) / E D + auto-boot를 true로 저장(clone-001 전용, 값을 바꿈)\n\n"
            + "실행 시간: 3분(GPU 시험용), 5분, 10분, 15분, 30분, 1시간, 제한 없음(중지 버튼으로 끝냄)\n\n"
            + "GPU 실제 실행: Render/Blit 명령을 Vulkan으로 실행(LAGFX_ARM64_EXEC). 끄면 해석만 함(진단용). 기본 켜짐; 끄고 시작하면 그 선택을 기억함.\n\n"
            + "화면 되쓰기(GPU 실행을 켰을 때만 의미 있음, LAGFX_ARM64_MAPPED_WRITEBACK): 끔 = flag 4·동기화 때만 / 즉시 = 그린 exec마다 되쓰기(=1) / 지연 = 디스플레이 명령 직전에 한 번(=swap, 실험)\n\n"
            + "화면 시험 패턴: 게스트 swap마다 색 막대를 surface에 씀. GPU 렌더링 없이 화면 전달 경로만 확인.\n\n"
            + "NVRAM 사전 설정(기본 꺼짐, 기억하지 않음): 부팅 전에 복제본 AUX 이미지에서 유효한 v3 NVRAM 저장소(\"3VVN\")를 찾으면 auto-boot=true를 추가함. 저장소를 못 찾으면 아무것도 쓰지 않고 로그(g7-nvram:)에 그렇게 남김. boot-volume은 값을 알 수 없어 여기서는 쓰지 않음.\n\n"
            + "디스플레이 이벤트(VBL): VBL ~60Hz와 디스플레이 원인 비트를 전달(HV_PVG_DISPLAY_EVENTS). 게스트가 enable 비트를 켰을 때만. 45초 정체 가설 시험.\n\n"
            + "JIT 정확 통계(기본 꺼짐, 기억하지 않음): 엔진이 \"이전에 번역한 블록\"을 정확한 집합으로 기록(G7_STATS_EXACT=2048). 표는 최대 96 MiB, 커지는 동안 최대 144 MiB(48+96). 메모리 한도 100 MiB를 고르면 표가 48 MiB(최대 72 MiB, 약 147만 키)에서 멈춰 부팅의 고유 블록 약 200만 개를 모두 기록할 수 없고(넘친 만큼 exact_overflow), 150 MiB 이상이면 모두 기록할 수 있음. 일반 A/B 비교 실행에서는 끔.\n\n"
            + "셰이더·파이프라인 저장: 게스트 셰이더·파이프라인 데이터를 앱 외부 저장 폴더 g7_gpudump에 크기 제한으로 저장.\n\n"
            + "그리기별 진단(G7_DRAW_DIAG, 기본 켜짐, 마지막 선택을 기억): 라이브러리가 draw별 요약을 로그에 남김(용량 제한). 켬=1, 끔=0을 항상 명시해 전달. Render Replay 캡처와 별개.\n\n"
            + "Render Replay 캡처(LAGFX_ARM64_DUMP_DATA=1, 기본 꺼짐, 마지막 선택을 기억): draw의 버퍼·텍스처·어태치먼트 전후 이미지 저장(최대 256 draw·128 MiB; 이 한도 안에서 64 MiB는 작업 재정의(0x38→0x44) 뒤 명령 공백 직후의 첫 패스용으로 따로 떼어 둠 - 별도 선택 불필요, 늘리지 않음). 셰이더 저장과 GPU 실행을 함께 켜야 하며 메모리 여유가 적으니 주의.\n\n"
            + "동의: 선택한 복제본의 디스크·AUX에 부팅 중 쓰기가 일어나는 것에 동의(원본은 쓰지 않음).";
    private void wireHelp(AlertDialog dlg) {
        dlg.setOnShowListener(x -> dlg.getButton(AlertDialog.BUTTON_NEUTRAL).setOnClickListener(v -> new AlertDialog.Builder(this).setTitle("옵션 설명").setMessage(HELP_TEXT).setPositiveButton("닫기", null).show()));
    }

    /** The restore run gets the same protection as a clone boot (foreground service + partial wake lock); the outcome of the request goes into the restore log. */
    private void startRestoreService() {
        G7CrashLog.step("BOOT-STEP-05", "RESTORE run started (not a clone boot: clone boots write BOOT-STEP-03/04/06 and a g7_cboot log); foreground service start requested");
        boolean ok = G7RunService.start(this);
        G7ExecLauncher.Run r = G7ExecLauncher.current();
        if (r != null) r.note("g7-service: restore service start requested, accepted by the system=" + ok);
        if (!ok) status.setText(status.getText() + "\n(포그라운드 서비스 시작 요청이 거부됐습니다. 실행은 보호 없이 계속됩니다.)");
        // a request that was accepted is not yet a service that is running: look again after the system had time to call onStartCommand, and write what is true into the log
        new android.os.Handler(android.os.Looper.getMainLooper()).postDelayed(() -> {
            G7ExecLauncher.Run x = G7ExecLauncher.current();
            boolean on = G7RunService.isActive(), lk = G7RunService.lockHeld();
            if (x != null && !x.finished()) x.note("g7-service: after 3 s: foreground_active=" + (on ? 1 : 0) + " wakelock_held=" + (lk ? 1 : 0));
            G7CrashLog.step("SVC-after-3s", "foreground_active=" + (on ? 1 : 0) + " wakelock_held=" + (lk ? 1 : 0) + (on ? "" : " TIMEOUT: onStartCommand did not reach startForeground within 3 s"));
            if (!on || !lk) status.setText(status.getText() + "\n(주의: 포그라운드 서비스" + (on ? "" : " 미활성") + (lk ? "" : " · WakeLock 미획득") + " — 이 실행은 Android가 늦추거나 종료할 수 있습니다.)");
        }, 3000);
    }

    /** Starts the foreground service for a run that just started and writes the outcome of the request into that run's log. */
    private void startRunService() {
        boolean ok = G7RunService.start(this);
        G7CloneBoot.Run r = G7CloneBoot.current();
        if (r != null) r.note("service start requested, accepted by the system=" + ok);
        if (!ok) status.setText(status.getText() + "\n(포그라운드 서비스 시작 요청이 거부됐습니다. 실행은 보호 없이 계속됩니다.)");
    }

    /** The clone-boot status box: the live run's monitor, or (no run object, e.g. after a restart) the newest saved clone log. Keeps the scroll at the end when the reader was at the end. */
    private void showCloneBox(G7CloneBoot.Run r) {
        String text;
        if (r != null) text = r.monitor().render(System.currentTimeMillis(), !r.finished(), r.finished() ? r.exitCode() : 0, r.stageSummary(), r.finished() ? r.verdict() : null, r.frameNote());
        else { text = G7CloneBoot.describeSaved(getFilesDir()); if (text.isEmpty()) text = "복제본 부팅 로그가 아직 없습니다."; }
        View c = cbScroll.getChildAt(0);
        boolean atEnd = cbScroll.getScrollY() + cbScroll.getHeight() >= c.getHeight() - 40;
        if (text.equals(cbMonShown)) return;   // unchanged: no setText, no layout pass
        cbMonShown = text; cbMon.setText(text);
        // no focus-moving full-scroll call here: it requests focus and so scrolls the outer page; a plain scrollTo changes only this box
        if (atEnd) cbScroll.post(() -> cbScroll.scrollTo(0, Math.max(0, cbMon.getHeight() - cbScroll.getHeight())));
    }

    /** The live monitor box and the picture/note. Not called while the person has paused the refresh (it is called once on resume and when the run has finished). */
    private void refreshCloneView(G7CloneBoot.Run r) {
        showCloneBox(r);
        G7FrameFile.Info fi = r.frameFile();
        long nowMs = System.currentTimeMillis();
        if (fi != null) cbAutoPolicy.answered(fi.seq);
        if (cbAutoPolicy.shouldRequest(nowMs, r.finished())) r.requestFrame();   // only when the person ticked the box
        if (fi != null && fi != cbShownInfo && nowMs - cbLastReadMs >= (liveView != null ? 150 : 1000)) { cbLastReadMs = nowMs; loadFullFrameAsync(fi); }   // throttled: at most one read a second, on a worker thread
        G7CloneBoot.Frame f = r.frame();   // the low-resolution diagnostic (96x64 hex line): statistics text only, never drawn
        if (cbShownW > 0 || f != null) {
            String n = (cbShownW > 0 ? cbFileNote : r.frameNote()) + (f != null ? ". 통계 분류(추정, 저해상도 진단 사본 " + f.w + "x" + f.h + "): " + f.cls + ", 검지 않은 화소 " + f.nonblackPct + "%, 색 " + f.colors + "종. 분류는 Apple 로고인지 부팅 화면인지 구분하지 못합니다. 이미지를 직접 보고 판단하세요." : "");
            if (setIfChanged(cbImageNote, cbNoteShown, n)) cbNoteShown = n;
            cbShownFrame = f;
        } else { String n = (cbFileNote.isEmpty() ? r.frameNote() : cbFileNote) + (r.frameAnsweredMs == 0 ? "" : " (응답 " + (System.currentTimeMillis() - r.frameAnsweredMs) / 1000 + "초 전)"); if (setIfChanged(cbImageNote, cbNoteShown, n)) cbNoteShown = n; }
    }

    private void cbootPoll() {
        final G7CloneBoot.Run r = G7CloneBoot.current();
        if (r == null) return;
        updateDock();
        if (!uiPaused || r.finished()) refreshCloneView(r);   // paused: the run state below is still polled, only the text and picture stay frozen
        if (r.finished()) {
            cbtn.setEnabled(true); directBtn.setEnabled(true); cbStop.setEnabled(false);
            String msg = "복제본 부팅이 끝났습니다(종료 코드 " + r.exitCode() + "). " + r.verdict();
            // the service decides and starts any restart; this screen only shows what it says (and keeps polling until that is settled)
            G7RestartController rc = G7RunService.restart();
            if (rc.active()) {
                if (rc.waiting()) {
                    cbtn.setEnabled(false); directBtn.setEnabled(false); cbStop.setEnabled(true);   // while waiting: no second start, and the stop button cancels the restart
                    msg += "\n" + rc.message() + " (약 " + Math.max(0, (rc.dueMs() - System.currentTimeMillis() + 999) / 1000) + "초 후 서비스가 시작합니다)";
                } else msg += "\n자동 재시작 여부를 서비스가 판단하는 중입니다.";
                status.setText(msg);
                log.postDelayed(this::cbootPoll, 1000);
                return;
            }
            if (!rc.message().isEmpty()) msg += "\n" + rc.message();
            status.setText(msg);
            return;
        }
        if (G7RunService.restart().active()) { cbtn.setEnabled(false); directBtn.setEnabled(false); cbStop.setEnabled(true); }   // a run the service restarted: the screen follows it
        log.postDelayed(this::cbootPoll, 2000);
    }

    private void runClone() {
        setDeleteButtons(false); cloneBtn.setEnabled(false); cloneFromBtn.setEnabled(false); cancel.setEnabled(true);
        final G7CloneProgress pg = G7CloneProgress.begin("설치 쌍", System.currentTimeMillis()); showCloneProgress();
        new Thread(() -> {
            String m; boolean good = false;
            try { G7Clone.Result r = G7Clone.clone(privDir, runnerSt(), EXTENTS, SIZER, privDir::getUsableSpace, () -> cloneCancel, pg); m = r.message; good = r.ok; }
            catch (RuntimeException e) { m = "복제 중 예기치 못한 오류가 났습니다. 원본은 바뀌지 않았습니다."; }
            pg.finish(good, m);
            final String msg = m;
            final boolean cont = autoBootAfterClone && good; autoBootAfterClone = false;
            runOnUiThread(() -> { refreshStorage(); showSummary(); setDeleteButtons(true); cloneBtn.setEnabled(true); cloneFromBtn.setEnabled(true); cancel.setEnabled(false); status.setText(msg); if (cont) autoBootFlow(); });
        }, "g7-clone").start();
    }

    /** Pick ONE clone folder (name and the space it frees), confirm, delete. The install pair and the other clones are not touched; a live boot or copy blocks it (checked again inside G7Storage). */
    private Button cowMakeBtn, cowResetBtn;

    /** COW clone: pick a verified sparse clone as the BASE; the runner makes clone-NNN with only an independent AUX (~32 MiB) and an empty overlay. The base is only read. */
    private volatile boolean autoBootAfterClone, autoBootAfterCow;   // step 4 chain: pair -> clone (if none) -> new COW -> boot dialog

    private volatile int recLevelPre = -1;   // preselected NVRAM level of the next Recovery dialog (6 = V1 verbose normal boot); consumed once

    /** Step 4: the boot kind and the disk use are two separate choices. Default = normal boot on the restored original (the original Henge way, nothing is made or copied). A COW clone is only made when the person picks "COW 안전 시험"; NVRAM edits (Recovery, V1) only ever touch a COW clone, never the original. */
    private void chooseBootMode() {
        if (G7CloneBoot.hasLive() || G7CloneProgress.current().running) { status.setText("복제본 부팅 또는 복제가 실행 중입니다. 끝난 뒤에 하세요."); return; }
        final boolean origOk = G7Clone.validateOriginal(privDir, G7ProbeLauncher.readEcid(privDir)) == null;
        final android.widget.RadioGroup kind = new android.widget.RadioGroup(this), disk = new android.widget.RadioGroup(this);
        final String[] kn = {"일반 부팅 (설치된 macOS 실행)", "일반 부팅 진단 (Verbose · V1 상세 로그)", "Recovery 부팅 (복구 환경)"};
        final String[] dn = {"원본 직접 사용 (기본)", "COW 안전 시험 (원본은 읽기 전용, 변경분은 별도 파일)"};
        for (int i = 0; i < kn.length; i++) { android.widget.RadioButton b = new android.widget.RadioButton(this); b.setText(kn[i]); b.setId(100 + i); kind.addView(b); }
        for (int i = 0; i < dn.length; i++) { android.widget.RadioButton b = new android.widget.RadioButton(this); b.setText(dn[i]); b.setId(200 + i); disk.addView(b); }
        kind.check(100); disk.check(origOk ? 200 : 201);
        if (!origOk) disk.getChildAt(0).setEnabled(false);
        final TextView note = new TextView(this); note.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12); note.setPadding(24, 12, 24, 4);
        note.setText("진단(V1)과 Recovery는 NVRAM을 고치므로 원본에는 쓰지 않고 COW 복제본에서만 합니다. 이미 COW 복제본이 딸린 원본은 직접 부팅할 수 없습니다(쓰기 보호). 실행 시간은 다음 부팅 창에서 고릅니다(15분·30분·1시간·제한 없음).");
        final LinearLayout box = new LinearLayout(this); box.setOrientation(LinearLayout.VERTICAL); box.setPadding(24, 8, 24, 8);
        TextView t1 = new TextView(this); t1.setText("부팅 방식"); box.addView(t1); box.addView(kind);
        TextView t2 = new TextView(this); t2.setText("디스크 사용 방식"); t2.setPadding(0, 16, 0, 0); box.addView(t2); box.addView(disk); box.addView(note);
        final android.widget.ScrollView sv = new android.widget.ScrollView(this); sv.addView(box);
        new AlertDialog.Builder(this).setTitle("macOS 부팅").setView(sv).setNegativeButton("취소", null).setPositiveButton("다음", (d, w) -> {
            final int k = kind.getCheckedRadioButtonId() - 100; final boolean cow = disk.getCheckedRadioButtonId() == 201;
            if (!cow) {
                if (k != 0) { status.setText("진단·Recovery는 COW 안전 시험에서만 할 수 있습니다(NVRAM을 원본에 쓰지 않기 위해). 디스크 사용 방식을 바꾸세요."); return; }
                confirmDirectBoot(); return;
            }
            if (k == 0) { autoBootFlow(); return; }   // COW + normal boot: make a COW (original or clone as base), then the boot dialog
            recLevelPre = k == 1 ? 6 : 3;
            if (G7CowClone.listValid(privDir).isEmpty()) { status.setText("먼저 저용량(COW) 복제본을 만드세요. 만든 뒤 같은 메뉴에서 다시 고르면 됩니다."); confirmCowMake(); return; }
            chooseRecoveryExp();
        }).show();
    }

    /** Step 4 of the install screen: boot macOS from the finished install pair. A clone is made when none exists, then a fresh COW clone of it (so the clone and clone-005 stay untouched), then the boot dialog opens on the new COW (15 minutes, normal boot mode; the start button there is the person's consent). Every step is the existing code. */
    private void autoBootFlow() {
        if (G7CloneBoot.hasLive() || G7CloneProgress.current().running) { status.setText("복제본 부팅 또는 복제가 실행 중입니다. 끝난 뒤에 하세요."); return; }
        final boolean origOk = G7Clone.validateOriginal(privDir, G7ProbeLauncher.readEcid(privDir)) == null;
        if (!origOk && G7CloneBoot.listValid(privDir).isEmpty()) { status.setText("복원이 끝난 설치 쌍이 없어 COW 복제본을 만들 수 없습니다. 먼저 설치(복원)를 끝내세요."); return; }
        // A finished install pair is the COW base itself: no intermediate full copy is made (the full copy stays an optional button).
        autoBootAfterCow = true; confirmCowMake();
    }

    private void confirmCowMake() {
        final List<File> bases = G7CloneBoot.listValid(privDir);
        final boolean origOk = G7Clone.validateOriginal(privDir, G7ProbeLauncher.readEcid(privDir)) == null;
        if (bases.isEmpty() && !origOk) { status.setText("기준으로 쓸 복원 완료 설치 쌍도, 검증된 복제본도 없습니다."); autoBootAfterCow = false; return; }
        int pre = -1; { String hint = cowBaseHint; cowBaseHint = null; if (hint != null) for (int i = 0; i < bases.size(); i++) if (bases.get(i).getName().equals(hint)) pre = i; }   // set by the refusal dialog: "new COW clone from the base that cannot boot"
        final G7ClonePicker.View2 pv = bases.isEmpty() ? null : G7ClonePicker.build(this, G7ClonePicker.rowsOf(getFilesDir(), privDir, bases), pre, "선택된 기준 복제본", null);
        final LinearLayout box = new LinearLayout(this); box.setOrientation(LinearLayout.VERTICAL);
        final android.widget.CheckBox useOrig = new android.widget.CheckBox(this);
        useOrig.setText("복원 완료 설치 쌍을 기준으로 사용 (중간 전체 복제 없음, 권장)"); useOrig.setChecked(origOk && pre < 0); useOrig.setEnabled(origOk); useOrig.setPadding(24, 8, 24, 8);
        if (origOk || bases.isEmpty()) box.addView(useOrig);
        if (pv != null) box.addView(pv.root);
        final TextView note = new TextView(this); note.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12); note.setPadding(36, 8, 36, 8);
        note.setText("디스크는 복사하지 않습니다. 새 폴더에는 독립 AUX(약 32 MiB)와 빈 변경분 파일만 만들어지고, 게스트가 쓴 부분만 거기에 쌓입니다. 기준(복원 완료 설치 쌍 또는 복제본)은 읽기 전용이 되며, COW 복제본이 남아 있는 동안 기준은 삭제·이동·직접 부팅할 수 없습니다. 같은 기준의 COW 복제본은 한 번에 하나만 실행할 수 있고, 부팅·복제가 진행 중이면 만들지 않습니다.");
        box.addView(note);
        final android.widget.ScrollView sv = new android.widget.ScrollView(this); sv.addView(box);
        new AlertDialog.Builder(this).setTitle("COW 복제본 기준 고르기").setView(sv).setOnCancelListener(x -> autoBootAfterCow = false).setNegativeButton("취소", (x, y) -> autoBootAfterCow = false)
                .setPositiveButton("COW 복제본 생성", (d, w) -> {
                    final String baseName;
                    if (origOk && useOrig.isChecked()) baseName = G7Storage.ORIGINAL_BASE;
                    else {
                        final int at = pv == null ? -1 : pv.selection();
                        if (at < 0) { status.setText("기준을 고르지 않아 만들지 않았습니다. 설치 쌍 항목을 켜거나 목록에서 복제본을 선택하세요."); autoBootAfterCow = false; return; }
                        baseName = bases.get(at).getName();
                    }
                    runCowJob("기준 " + (G7Storage.ORIGINAL_BASE.equals(baseName) ? "복원 완료 설치 쌍" : baseName) + "에서 COW 복제본을 만드는 중… (디스크 복사 없음)", () -> G7CowClone.create(nativeDirRef, privDir, baseName, runnerSt(),
                            () -> G7CloneBoot.hasLive() || G7CloneProgress.current().running), baseName);
                }).show();
    }

    /** Reset: the overlay is made empty again and the AUX is restored from the base's AUX, then the marker says complete. A clone whose reset was interrupted is not bootable until a reset finishes. */
    private void confirmCowReset() {
        final List<G7Storage.Item> all = G7Storage.listClones(privDir, SIZER);
        final List<G7Storage.Item> cows = new ArrayList<>();
        for (G7Storage.Item it : all) if (it.state.equals("cow")) cows.add(it);
        if (cows.isEmpty()) { status.setText("초기화할 COW 복제본이 없습니다."); return; }
        final String[] names = new String[cows.size()];
        for (int i = 0; i < names.length; i++) names[i] = cows.get(i).name + " · " + cows.get(i).note + " · 사용 " + G7Storage.fmt(cows.get(i).allocated);
        new AlertDialog.Builder(this).setTitle("초기화할 COW 복제본 고르기")
                .setItems(names, (d, which) -> {
                    final G7Storage.Item it = cows.get(which);
                    new AlertDialog.Builder(this).setTitle(it.name + " 초기화")
                            .setMessage(it.name + "의 변경분(약 " + G7Storage.fmt(it.allocated) + ")과 AUX를 지우고 기준 복제본의 처음 상태로 되돌립니다. 되돌릴 수 없습니다. 기준 복제본은 바뀌지 않습니다.\n초기화가 끝나기 전에는 이 복제본을 부팅할 수 없습니다.")
                            .setNegativeButton("취소", null)
                            .setPositiveButton("초기화", (dd, ww) -> runCowJob(it.name + " 초기화 중…", () -> G7CowClone.reset(nativeDirRef, privDir, it.name, runnerSt(),
                                    () -> G7CloneBoot.hasLive() || G7CloneProgress.current().running), null)).show();
                })
                .setNegativeButton("취소", null).show();
    }


    /** EXPERIMENT (G7RecoveryExp): edits the AUX NVRAM of a COW clone that is still byte-identical to its base, then the user boots that clone normally. Not a Recovery feature; nothing about it is confirmed on a device. */
    /** The log of the LATEST start attempt: a refusal record when the last attempt was refused, else the newest VM boot log. Judged by the times in the file names. */
    private File logToShow() {
        File filesDir = getFilesDir();
        if (G7StartRefusal.latest(filesDir) == G7StartRefusal.Latest.REFUSED) return G7StartRefusal.newest(filesDir);
        return G7CloneBoot.newestCloneLog(filesDir);
    }

    private String logLabel(File f) {
        long ms = f.getName().matches(G7StartRefusal.REGEX) ? G7StartRefusal.msOf(f.getName()) : G7StartRefusal.cbootMsOf(f.getName());
        String when = ms > 0 ? new java.text.SimpleDateFormat("MM-dd HH:mm:ss", java.util.Locale.US).format(new java.util.Date(ms)) : null;
        return G7StartRefusal.label(f.getName(), G7StartRefusal.latest(getFilesDir()), when);
    }

    private volatile String cowBaseHint;   // one-shot: the base the COW-make dialog preselects (never remembered)

    /** A start that was refused before any VM log existed: say so in a pop-up (the status line alone is easy to miss), and when the chosen clone is the base of COW clones offer the two safe ways on (boot that COW clone, or make a NEW COW clone from this base). Nothing is deleted or changed. */
    private void showStartRefused(final G7CloneBoot.Start st, final File chosen) {
        if (st == null || st.started || st.popup == null) return;
        final List<String> deps = st.dependents == null ? new ArrayList<String>() : st.dependents;
        final boolean baseCase = chosen != null && G7StartRefusal.isBaseCase(deps);
        final String clone = chosen == null ? "원본" : chosen.getName();
        final float dn = getResources().getDisplayMetrics().density;
        final LinearLayout box = new LinearLayout(this); box.setOrientation(LinearLayout.VERTICAL); box.setPadding((int) (20 * dn), (int) (8 * dn), (int) (20 * dn), (int) (8 * dn));
        final TextView body = new TextView(this); body.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15); body.setText(G7StartRefusal.popup(clone, st.message, baseCase ? deps : new ArrayList<String>(), st.refusalFile != null)); box.addView(body);
        final TextView det = new TextView(this); det.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12); det.setTextColor(0xFF555555); det.setPadding(0, (int) (6 * dn), 0, 0); det.setVisibility(View.GONE);
        det.setText(G7StartRefusal.detail(clone, st.message, deps, st.refusalFile == null ? null : st.refusalFile.getName())); det.setTextIsSelectable(true);
        final TextView more = new TextView(this); more.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13); more.setTextColor(0xFF1A5FB4); more.setText("자세히 ▾"); more.setPadding(0, (int) (10 * dn), 0, (int) (6 * dn));
        more.setOnClickListener(x -> { boolean open = det.getVisibility() == View.VISIBLE; det.setVisibility(open ? View.GONE : View.VISIBLE); more.setText(open ? "자세히 ▾" : "자세히 ▴"); });
        box.addView(more); box.addView(det);
        final AlertDialog[] dlg = new AlertDialog[1];
        if (baseCase) {
            final String dep = deps.get(0);
            Button mk = new Button(this); mk.setText("새 COW 복제본 만들기"); mk.setOnClickListener(x -> { dlg[0].dismiss(); cowBaseHint = chosen.getName(); confirmCowMake(); }); box.addView(mk);
            Button bt = new Button(this); bt.setText(dep + " 부팅 (기존 변경사항 유지)"); bt.setOnClickListener(x -> { dlg[0].dismiss(); cloneToBoot = dep; confirmCloneBoot(); }); box.addView(bt);
            Button cn = new Button(this); cn.setText("취소"); cn.setOnClickListener(x -> dlg[0].dismiss()); box.addView(cn);
        } else {
            Button ok = new Button(this); ok.setText("확인"); ok.setOnClickListener(x -> dlg[0].dismiss()); box.addView(ok);
        }
        final android.widget.ScrollView sv = new android.widget.ScrollView(this); sv.addView(box);
        dlg[0] = new AlertDialog.Builder(this).setTitle(G7StartRefusal.title(clone, baseCase ? deps : new ArrayList<String>())).setView(sv).create();
        dlg[0].show();
    }

    private volatile String cloneToBoot;   // set by a successful Recovery preparation: the clone-boot dialog preselects it (never remembered across app starts)

    private void chooseRecoveryRestore() {
        if (G7CloneBoot.hasLive() || G7CloneProgress.current().running) { status.setText("복제본 부팅 또는 복원이 실행 중입니다. 끝난 뒤에 하세요."); return; }
        final List<File> cows = G7CowClone.listValid(privDir);
        final List<File> withBackup = new java.util.ArrayList<>(); for (File c : cows) if (G7RecoveryExp.newestBackup(c, getFilesDir()) != null) withBackup.add(c);
        if (withBackup.isEmpty()) { status.setText("NVRAM 백업이 있는 COW 복제본이 없습니다(백업은 'macOS 복구 모드 실행'을 시작할 때 만들어집니다)."); return; }
        final String[] names = new String[withBackup.size()]; for (int i = 0; i < names.length; i++) names[i] = withBackup.get(i).getName() + " · 백업 " + G7RecoveryExp.newestBackup(withBackup.get(i), getFilesDir()).getName();
        new AlertDialog.Builder(this).setTitle("기존 부팅 설정 복원").setItems(names, (d, w) -> {
            final File clone = withBackup.get(w); final File bak = G7RecoveryExp.newestBackup(clone, getFilesDir());
            long ecid = G7ProbeLauncher.readEcid(privDir); String bad = G7CowClone.validate(clone, privDir, ecid);
            if (bad != null) { status.setText("이 복제본을 쓸 수 없습니다: " + bad); return; }
            status.setText("NVRAM 되돌리는 중…");
            new Thread(() -> {
                final G7RecoveryExp.Outcome o = G7RecoveryExp.restoreRegion(clone, bak);
                G7RecoveryExp.logRestore(new File(getFilesDir(), "g7_recovery_exp.txt"), clone.getName(), bak.getName(), o);
                runOnUiThread(() -> status.setText((o.ok ? "" : "하지 않았습니다: ") + o.message));
            }, "g7-recovery-restore").start();
        }).setNegativeButton("취소", null).show();
    }

    private static String LEVEL_ALREADY(int level) { return RECOVERY_LEVEL_UI[level] + ": 이 복제본에는 이미 이 설정이 적용돼 있어 다시 쓰지 않고 그대로 부팅합니다(기존 백업은 그대로 둠)."; }
    private static final String[] FPS_LABELS = {"10 fps (기본)", "20 fps", "30 fps", "60 fps"};
    private static final int[] FPS_MS = {0, 50, 33, 16};
    private volatile boolean recoveryBootFlow;   // set for the one boot dialog that follows a successful Recovery setting
    private static final String[] RECOVERY_LEVEL_UI = {"R0 기준(변경 없음)", "R1 — boot-command만", "R2 — recovery-boot-mode만", "R3 — Recovery 복합 설정(R1+R2)", "R4 — R3 + boot-volume 제거", "R5 — R4 + iboot-failure-reason", "V1 — 일반 부팅 진단(boot-args=-v serial=3, Recovery 아님)"};

    /** One dialog: pick the COW clone, pick the method (default R3), then "Recovery 부팅 시작" backs up the NVRAM region, applies the setting and opens the boot dialog on that clone. Nothing is booted before the person confirms the boot dialog. */
    private void chooseRecoveryExp() {
        if (G7CloneBoot.hasLive() || G7CloneProgress.current().running) { status.setText("복제본 부팅 또는 복원이 실행 중입니다. 끝난 뒤에 하세요."); return; }
        final List<File> cows = G7CowClone.listValid(privDir);
        if (cows.isEmpty()) { status.setText("부팅할 COW 복제본이 없습니다. 먼저 '저용량 복제본 만들기'로 기준(예: clone-004)의 복제본을 만드세요."); return; }
        final String[] bases = new String[cows.size()];
        int pre = cows.size() - 1;   // newest by name unless a clone was just made or prepared
        for (int i = 0; i < cows.size(); i++) {
            String b = "?";
            try { String[] ln = new String(java.nio.file.Files.readAllBytes(new File(cows.get(i), "cow_state.txt").toPath()), java.nio.charset.StandardCharsets.US_ASCII).split("\n"); if (ln.length > 1 && ln[1].startsWith("base=")) b = ln[1].substring(5); } catch (IOException ignored) { }
            bases[i] = b;
            if (cows.get(i).getName().equals(cloneToBoot)) pre = i;
        }
        final G7ClonePicker.View2 pv = G7ClonePicker.build(this, G7ClonePicker.rowsOf(getFilesDir(), privDir, cows), pre, "부팅 대상", null);
        final android.widget.Spinner lsp = new android.widget.Spinner(this); lsp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, RECOVERY_LEVEL_UI));
        lsp.setSelection(recLevelPre >= 0 ? recLevelPre : 3); recLevelPre = -1;   // R3 first: it reproduces the 001 state in one step and, on clone-005, led to the RecoveryOS screen; the single-variable levels are only for developers
        LinearLayout box = new LinearLayout(this); box.setOrientation(LinearLayout.VERTICAL); box.setPadding(24, 8, 24, 8);
        box.addView(pv.root);
        TextView msg = new TextView(this); msg.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        msg.setText("기준 복제본 디스크와 AUX는 바꾸지 않습니다. 시작하면 이 COW 복제본의 NVRAM 영역(1 MiB)만 먼저 백업하고 그 영역에만 Recovery 설정을 쓴 뒤 바로 부팅합니다(기본값: GPU ON · JIT 256 MiB · 10분). 시작을 누르면 이 COW 복제본의 변경분·NVRAM 쓰기에 동의하는 것으로 봅니다. 복제본의 AUX가 기준과 같을 때(방금 만들었거나 초기화한 상태)만 적용됩니다. 되돌리려면 '기존 부팅 설정 복원'과 'COW 복제본 초기화'를 쓰세요.");
        box.addView(msg);
        final LinearLayout adv = new LinearLayout(this); adv.setOrientation(LinearLayout.VERTICAL); adv.setVisibility(View.GONE);
        adv.addView(labelRow("시험 방식(개발자용)", lsp));
        final TextView advT = new TextView(this); advT.setText("고급 설정 ▾"); advT.setTextColor(G7ClonePicker.GREEN); advT.setPadding(12, 12, 12, 12);
        advT.setOnClickListener(v -> { boolean open = adv.getVisibility() == View.VISIBLE; adv.setVisibility(open ? View.GONE : View.VISIBLE); advT.setText(open ? "고급 설정 ▾" : "고급 설정 ▴"); });
        box.addView(advT); box.addView(adv);
        final android.widget.ScrollView sv = new android.widget.ScrollView(this); sv.addView(box);
        new AlertDialog.Builder(this).setTitle("Recovery 부팅 (실험)").setView(sv).setNegativeButton("취소", null).setPositiveButton("Recovery 부팅 시작", (d, w) -> {
            final int at = pv.selection();
            if (at < 0) { status.setText("부팅 대상을 고르지 않았습니다."); return; }
            final File clone = cows.get(at); final String baseName = bases[at]; final int level = lsp.getSelectedItemPosition();
            final File base = G7Storage.ORIGINAL_BASE.equals(baseName) ? privDir : new File(clone.getParentFile(), baseName);
            long ecid = G7ProbeLauncher.readEcid(privDir);
            String bad = G7CowClone.validate(clone, privDir, ecid);
            if (bad != null) { status.setText("이 복제본을 쓸 수 없습니다: " + bad); return; }
            status.setText("NVRAM 백업 후 Recovery 설정 적용 중… (" + clone.getName() + ")"); cloneBar.setIndeterminate(true); cloneBar.setVisibility(View.VISIBLE);
            new Thread(() -> {
                String[] berr = {""};
                final boolean already = G7RecoveryExp.alreadyApplied(clone, level);   // this clone already holds the setting (a second press): no new backup (it would hold the edited state), no reset, straight to the boot dialog
                final File bak = (level == 0 || already) ? null : G7RecoveryExp.backupRegion(clone, getFilesDir(), berr);   // the 1 MiB NVRAM region only; the ~33 MB AUX file is not copied
                final G7RecoveryExp.Outcome o = already ? new G7RecoveryExp.Outcome(true, LEVEL_ALREADY(level), new java.util.ArrayList<String>()) : (level != 0 && bak == null) ? new G7RecoveryExp.Outcome(false, "NVRAM 백업을 만들지 못해 적용하지 않았습니다: " + berr[0], new java.util.ArrayList<String>()) : G7RecoveryExp.apply(clone, base, level);
                G7RecoveryExp.log(new File(getFilesDir(), "g7_recovery_exp.txt"), clone.getName(), baseName, level, o);
                if (o.ok) cloneToBoot = clone.getName();
                runOnUiThread(() -> {
                    cloneBar.setIndeterminate(false); cloneBar.setVisibility(View.GONE);
                    status.setText((o.ok ? "" : "하지 않았습니다: ") + o.message + (bak != null ? "\n백업: " + bak.getName() + " (되돌리기 버튼으로 이 NVRAM만 복원)" : ""));
                    if (o.ok) { recoveryBootFlow = level != 6; confirmCloneBoot(); }   // level 6 = verbose NORMAL boot: the normal boot dialog   // the boot dialog opens on this clone; nothing starts until its button is pressed
                });
            }, "g7-recovery-exp").start();
        }).show();
    }

    /** Runs a COW job on a thread. `baseName` != null = a create: the done text names the new clone, its base and the really used size, and the Recovery boot dialog preselects the new clone. */
    private void runCowJob(final String progress, final java.util.function.Supplier<G7CowClone.Result> job, final String baseName) {
        setDeleteButtons(false); cowMakeBtn.setEnabled(false); cowResetBtn.setEnabled(false);
        status.setText(progress); cloneBar.setIndeterminate(true); cloneBar.setVisibility(View.VISIBLE);
        new Thread(() -> {
            String m;
            try {
                G7CowClone.Result r = job.get(); m = r.message;
                if (r.ok && baseName != null && r.name != null) {
                    cloneToBoot = r.name;
                    long a = G7CloneHistory.allocatedDir(new File(new File(privDir, "clones"), r.name));
                    m = "COW 복제본을 만들었습니다.\n신규 복제본: " + r.name + "\n기준 복제본: " + baseName + "\n실제 사용 용량: " + (a >= 0 ? G7Storage.fmt(a) : "측정 불가") + "\n(Recovery 부팅 화면에서 이 복제본이 자동으로 선택됩니다)\n" + r.message;
                }
            } catch (RuntimeException e) { m = "COW 복제본 작업 중 예기치 못한 오류가 났습니다. 기준 복제본은 바뀌지 않았습니다."; }
            final String msg = m;
            final boolean goBoot = autoBootAfterCow && baseName != null && cloneToBoot != null && msg.startsWith("COW 복제본을 만들었습니다"); autoBootAfterCow = false;
            runOnUiThread(() -> { cloneBar.setIndeterminate(false); cloneBar.setVisibility(View.GONE); refreshStorage(); showSummary(); setDeleteButtons(true); cowMakeBtn.setEnabled(true); cowResetBtn.setEnabled(true); statusWithPreflight(msg); if (goBoot) confirmCloneBoot(); });
        }, "g7-cow").start();
    }

    private void confirmDeleteClone() {
        final List<G7Storage.Item> items = G7Storage.listClones(privDir, SIZER);
        if (items.isEmpty()) { status.setText("삭제할 복제본이 없습니다."); return; }
        final String[] names = new String[items.size()];
        for (int i = 0; i < names.length; i++) names[i] = items.get(i).name + " · " + (items.get(i).state.equals("cow") ? "COW" : items.get(i).state.equals("cow-base") ? "기준(삭제 불가)" : "희소") + " · 확보 " + G7Storage.fmt(items.get(i).allocated);
        new AlertDialog.Builder(this).setTitle("삭제할 복제본 고르기")
                .setItems(names, (d, which) -> {
                    final G7Storage.Item it = items.get(which);
                    if (!it.deletable) { new AlertDialog.Builder(this).setTitle(it.name + " 삭제 불가").setMessage(it.note).setPositiveButton("확인", null).show(); return; }
                    new AlertDialog.Builder(this).setTitle(it.name + " 영구 삭제")
                            .setMessage(it.name + "을(를) 영구 삭제하고 약 " + G7Storage.fmt(it.allocated) + "을(를) 확보합니다. 되돌릴 수 없습니다. 설치 쌍과 다른 복제본은 지우지 않습니다."
                                    + (it.state.equals("cow") ? "\nCOW 복제본이라 이 복제본의 변경분과 AUX만 지우고, 기준 복제본의 디스크는 그대로 둡니다." : "") + (it.name.equals("clone-001") ? "\n\n주의: clone-001은 새 복제본을 만드는 기준(원본)으로 쓰던 복제본입니다. 지우면 다시 설치 쌍에서 복제해야 합니다." : "")
                                    + "\n복제본 부팅이나 복제가 진행 중이면 삭제되지 않습니다.")
                            .setNegativeButton("취소", null)
                            .setPositiveButton("삭제", (dd, ww) -> runDelete(() -> G7Storage.deleteClone(privDir, it.name, runnerSt(),
                                    () -> G7CloneBoot.hasLive() || G7CowClone.hasLive() || G7CloneProgress.current().running).message)).show();
                })
                .setNegativeButton("취소", null).show();
    }

    private void confirmDeleteCurrent() {
        new AlertDialog.Builder(this).setTitle("영구 삭제 확인")
                .setMessage("지금 vm/에 있는 실패한 설치 쌍(디스크·AUX·AUX 원본 복사·상태 파일)을 격리 없이 바로 영구 삭제합니다. 상태가 in_progress인 쌍만 지우며, 정상 설치가 끝난(done) 쌍은 지우지 않습니다. 되돌릴 수 없습니다.")
                .setNegativeButton("취소", null)
                .setPositiveButton("삭제", (d, w) -> runDelete(() -> G7Storage.deleteCurrent(privDir, runnerSt()).message)).show();
    }

    /** Deleting a large file can take a moment: off the screen thread; the buttons stay off until it ends. */
    private void runDelete(final java.util.function.Supplier<String> job) {
        setDeleteButtons(false);
        status.setText("삭제 중입니다…");
        new Thread(() -> {
            String m;
            try { m = job.get(); } catch (RuntimeException e) { m = "삭제 중 예기치 못한 오류가 났습니다. 남은 파일은 그대로이며 다시 시도할 수 있습니다."; }
            final String msg = m;
            runOnUiThread(() -> {
                refreshStorage(); showSummary(); setDeleteButtons(true);
                statusWithPreflight(msg);
            });
        }, "g7-delete").start();
    }

    private void poll() {
        log.postDelayed(() -> {
            G7ExecLauncher.Run r = G7ExecLauncher.current();
            if (r == null) return;
            if (!uiPaused || r.finished()) { String t = r.tail(); if (!t.equals(logShown)) { logShown = t; log.setText(t); } if (r.finished() || adv.getVisibility() == View.VISIBLE) showSummary(); }
            refreshSteps();
            if (r.finished()) { status.setText(G7ExecLauncher.meaning(r.exitCode())); cancel.setEnabled(false); if (r.exitCode() != 0) setAdvanced(true); /* a failure opens the details */ showBootMenuIfDone(r); } else poll();
        }, 2000);
    }

    private G7ExecLauncher.Run bootMenuHandled;   // the run whose success already switched the screen (once per run)

    /** After a restore that ended with exit 0 and a pair that says state=done: open the details and bring the boot buttons into view. Nothing is started; every boot still needs its own consent dialog. */
    private void showBootMenuIfDone(G7ExecLauncher.Run r) {
        String st = G7Storage.stateOf(new File(privDir, "g7_state.txt"));
        if (!G7UiPolicy.openBootMenu(r.finished(), r.exitCode(), st, bootMenuHandled == r)) return;
        bootMenuHandled = r; runScreenWanted = false; updateRunScreen();
        status.setText("복원이 끝났습니다(state=done). 아래 '복제본 관리'에서 복제본을 만든 뒤 '복제본 실행'을 누르세요(복제본은 선택 사항이며, 원본 직접 부팅은 원본을 바꿉니다).");
        cbtn.post(() -> cbtn.requestRectangleOnScreen(new android.graphics.Rect(0, 0, cbtn.getWidth(), cbtn.getHeight()), false));
        showSummary(); refreshStorage();
    }

    /** True when the start was NOT performed because an unfinished (in_progress) install pair exists and the offer was shown. */
    private boolean offerIsolateIfInProgress() {
        if (pairCache != G7UiPolicy.PairAction.OFFER_ISOLATE) return false;
        confirmIsolate(pairCache);
        return true;
    }

    /** The isolation from the main screen (and from the start button's offer): a confirmation dialog, then G7Isolation (recover when an isolation was interrupted, else isolate). The moves run off the screen thread. */
    /** The one place a restore is started (the advanced "시작" button and the restore menu both end here): same engine, same checks, the consent is the (always fresh) checkbox. */
    private void startRestore() {
        if (offerIsolateIfInProgress()) return;   // a left-over in_progress pair is offered for isolate-and-reload, never silently reused
        final File nativeDir = nativeDirRef, ext = extDirRef, priv = privDir;
        G7ExecLauncher.Start s = G7ExecLauncher.start(nativeDir, ext, priv, getFilesDir(), consent.isChecked());
        status.setText(s.message);
        consent.setChecked(false);   // every start needs a fresh consent
        if (s.started) { start.setEnabled(false); cancel.setEnabled(true); runScreenWanted = true; startRestoreService(); poll(); refreshSteps(); }
    }

    /** The always-visible restore menu: shows the real restore state (pair state, COW dependents) and offers only what the state allows. Nothing is deleted or overwritten here. */
    private void openRestoreMenu() {
        final G7ExecLauncher.Preflight pf = pfCache; final G7UiPolicy.PairAction pa = pairCache;
        G7ExecLauncher.Run r = G7ExecLauncher.current(); final boolean live = r != null && !r.finished();
        status.setText("설치 상태를 읽는 중…");
        bg.execute(() -> {
            final java.util.List<String> deps = G7Storage.cowDependents(new File(privDir, "clones"), G7Storage.ORIGINAL_BASE);
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                boolean ready = pf != null && pf.ipsw && pf.rom && pf.ecid;
                final G7UiPolicy.RestoreOffer offer = G7UiPolicy.restoreOffer(live, pa, ready, deps, new File(privDir, "clones").exists());
                String msg = G7UiPolicy.restoreStatus(pa, pf != null && pf.ipsw, pf != null && pf.rom, pf != null && pf.ecid, deps);
                AlertDialog.Builder db = new AlertDialog.Builder(this).setTitle("macOS 설치 상태").setNegativeButton("닫기", null);
                switch (offer) {
                    case NONE_RUNNING: msg += "\n복원이 진행 중입니다. 진행 화면에서 확인하거나 취소할 수 있습니다."; break;
                    case PREPARE_FIRST: msg += "\n먼저 'macOS 설치 파일 다운로드'로 없는 항목을 준비하세요."; db.setPositiveButton("설치 파일 다운로드", (d, w) -> confirmPrep()); break;
                    case START_NEW: msg += "\n새 복원은 설치 디스크·AUX를 만들고 Apple 서버에 요청합니다."; db.setPositiveButton("새로 설치…", (d, w) -> confirmNewRestore()); break;
                    case RECOVER_ISOLATION: msg += "\n끝나지 않은 격리를 먼저 복구해야 합니다."; db.setPositiveButton("격리 복구", (d, w) -> confirmIsolate(pa)); break;
                    case BLOCKED_BY_COW: msg += "\n보관(격리)할 수 없습니다: 위 COW 복제본이 이 복원본을 기준으로 쓰고 있어 복원본을 옮기면 복제본이 깨집니다. 새 복원은 그 복제본을 정리한 뒤에만 가능하며, 지금은 아무것도 옮기거나 지우지 않습니다."; break;
                    case UNREADABLE: msg += "\n상태를 읽을 수 없는 복원본은 옮기거나 지우지 않으므로 새 복원도 제안하지 않습니다. 앱 오류·종료 기록을 내보내 확인하세요."; break;
                    default: msg += "\n새 복원을 하려면 기존 복원본을 archives 폴더로 옮겨 보관(이름만 변경, 삭제·덮어쓰기 없음)해야 합니다. 보관한 복원본은 현재 앱에서 다시 불러오거나 부팅할 수 없습니다(보관 폴더에서 되돌리는 기능 없음). 삭제는 아니지만 재사용할 수 있다는 뜻은 아닙니다."; db.setPositiveButton("기존 복원본 보관 후 새 복원…", (d, w) -> confirmIsolate(pa)); break;
                }
                status.setText("");
                db.setMessage(msg).show();
            });
        });
    }

    /** Explicit consent for a new restore (its own box, never remembered), then the same start as the advanced button. */
    private void confirmNewRestore() {
        final CheckBox cb = new CheckBox(this); cb.setText("설치 디스크·AUX 생성, 저장소 쓰기, Apple 서버 요청을 포함하는 실제 복원 실행에 동의합니다.");
        new AlertDialog.Builder(this).setTitle("새 macOS 설치").setView(cb).setNegativeButton("취소", null)
                .setPositiveButton("설치 시작", (d, w) -> { consent.setChecked(cb.isChecked()); startRestore(); }).show();
    }

    private void confirmIsolate(final G7UiPolicy.PairAction a) {
        final boolean recover = a == G7UiPolicy.PairAction.RECOVER_FIRST;
        String msg = recover ? "끝나지 않은 격리를 마저 옮깁니다(이름만 바꾸며 삭제·덮어쓰기·복사는 하지 않습니다)."
                : a == G7UiPolicy.PairAction.OFFER_ISOLATE ? G7UiPolicy.offerText("사용 중인 공간: " + usageCache)
                : "이미 있는 설치 쌍(" + (a == G7UiPolicy.PairAction.KEEP_DONE ? "정상 설치가 끝난 상태" : "상태를 읽을 수 없음") + ")을 archives 폴더로 옮겨 보관합니다. 이름만 바꾸며 삭제·덮어쓰기·복사는 하지 않습니다. 옮기면 이 쌍으로는 부팅할 수 없고(보관 폴더에서 되돌리는 기능 없음), 새 복원은 처음부터 시작합니다.\n사용 중인 공간: " + usageCache;
        new AlertDialog.Builder(this).setTitle(recover ? "격리 복구" : "설치 쌍 격리").setMessage(msg)
                .setNegativeButton("취소", null)
                .setPositiveButton(recover ? "복구" : "격리", (d, w) -> {
                    status.setText("옮기는 중…");
                    bg.execute(() -> {
                        final G7Isolation.Result ir = recover ? G7Isolation.recover(privDir, runnerSt()) : G7Isolation.isolate(privDir, runnerSt());
                        runOnUiThread(() -> {
                            if (isFinishing() || isDestroyed()) return;
                            statusWithPreflight(ir.message + (ir.ok && !recover ? "\n\n격리했습니다. 'macOS 복원' 메뉴에서 새 복원을 시작할 수 있습니다." : ""));
                            showSummary(); refreshStorage(); refreshSteps();
                        });
                    });
                }).show();
    }

    private void netPoll() {
        log.postDelayed(() -> {
            G7NetProbe.Run r = G7NetProbe.current();
            if (r == null) return;
            if (!uiPaused || r.finished()) { String t = r.tail(); if (!t.equals(logShown)) { logShown = t; log.setText(t); } }
            if (r.finished()) { status.setText("네트워크 시험이 끝났습니다(종료 코드 " + r.exitCode() + (r.cancelled() ? ", 중지됨" : "") + "). '네트워크 시험 로그 공유'로 보내세요."); netStop.setEnabled(false); } else netPoll();
        }, 2000);
    }

    private void showSummary() {
        G7ExecLauncher.setAppInfo(android.os.Process.myPid(), System.currentTimeMillis() - (android.os.SystemClock.elapsedRealtime() - android.os.Process.getStartElapsedRealtime()));
        bg.execute(() -> {
            final String base = G7ExecLauncher.summary(getFilesDir(), new File(getFilesDir(), "vm")) + "\n" + G7ExecLauncher.runnerCheck(android.os.Process.myPid(), getFilesDir());
            runOnUiThread(() -> { if (isFinishing() || isDestroyed()) return; summary.setText(base + "\n(시스템 종료 기록을 읽는 중…)"); showExitInfoAsync(base); });
        });
    }

    /** The reason name from the SDK's own constants (the numbers are only a fallback inside G7ExitInfo). */
    private static String sdkReasonName(int r) {
        switch (r) {
            case android.app.ApplicationExitInfo.REASON_UNKNOWN: return "UNKNOWN";
            case android.app.ApplicationExitInfo.REASON_EXIT_SELF: return "EXIT_SELF";
            case android.app.ApplicationExitInfo.REASON_SIGNALED: return "SIGNALED";
            case android.app.ApplicationExitInfo.REASON_LOW_MEMORY: return "LOW_MEMORY";
            case android.app.ApplicationExitInfo.REASON_CRASH: return "CRASH";
            case android.app.ApplicationExitInfo.REASON_CRASH_NATIVE: return "CRASH_NATIVE";
            case android.app.ApplicationExitInfo.REASON_ANR: return "ANR";
            case android.app.ApplicationExitInfo.REASON_INITIALIZATION_FAILURE: return "INITIALIZATION_FAILURE";
            case android.app.ApplicationExitInfo.REASON_PERMISSION_CHANGE: return "PERMISSION_CHANGE";
            case android.app.ApplicationExitInfo.REASON_EXCESSIVE_RESOURCE_USAGE: return "EXCESSIVE_RESOURCE_USAGE";
            case android.app.ApplicationExitInfo.REASON_USER_REQUESTED: return "USER_REQUESTED";
            case android.app.ApplicationExitInfo.REASON_USER_STOPPED: return "USER_STOPPED";
            case android.app.ApplicationExitInfo.REASON_DEPENDENCY_DIED: return "DEPENDENCY_DIED";
            case android.app.ApplicationExitInfo.REASON_OTHER: return "OTHER";
            case android.app.ApplicationExitInfo.REASON_FREEZER: return "FREEZER";
            case android.app.ApplicationExitInfo.REASON_PACKAGE_STATE_CHANGE: return "PACKAGE_STATE_CHANGE";
            case android.app.ApplicationExitInfo.REASON_PACKAGE_UPDATED: return "PACKAGE_UPDATED";
            default: return null;
        }
    }

    /** One line about the trace of a record: an ANR trace is text (at most 4 KiB counted, first line shown); a native crash trace is a protobuf tombstone, which is kept as a file (at most 1 MiB, once per record) and never shown as text. Runs off the UI thread. */
    private String traceNote(android.app.ApplicationExitInfo e) {
        try (java.io.InputStream in = e.getTraceInputStream()) {
            if (in == null) return null;
            if (e.getReason() == android.app.ApplicationExitInfo.REASON_CRASH_NATIVE) {
                String name = "tombstone_" + e.getPid() + "_" + e.getTimestamp() + ".pb";
                G7ExitTrace.Result k = G7ExitTrace.keep(in, new File(getFilesDir(), "g7exitinfo"), name);
                switch (k.status) {
                    case ALREADY_THERE: return "네이티브 충돌 tombstone(protobuf)은 이미 보존됨: 앱 파일 g7exitinfo/" + name;
                    case LIMIT_REACHED: return "네이티브 충돌 tombstone(protobuf): 보관 한도(" + G7ExitTrace.MAX_FILES + "개/" + (G7ExitTrace.MAX_TOTAL_BYTES >> 20) + "MiB)에 도달해 저장하지 않음";
                    default: return "네이티브 충돌 tombstone(protobuf) " + k.bytes + "바이트 보존" + (k.status == G7ExitTrace.Status.KEPT_TRUNCATED ? " — 잘린 기록(원본이 더 큼)" : "") + ": 앱 파일 g7exitinfo/" + name;
                }
            }
            byte[] buf = new byte[4096]; int n = in.read(buf);
            if (n <= 0) return null;
            String first = new String(buf, 0, n, java.nio.charset.StandardCharsets.UTF_8); int nl = first.indexOf('\n'); if (nl > 0) first = first.substring(0, nl);
            return "ANR 텍스트 첫 줄: " + (first.length() > 120 ? first.substring(0, 120) : first);
        } catch (Throwable t) { return "trace 읽기 실패: " + t.getClass().getSimpleName(); }
    }

    /** Reads this package's historical process exit records (API 30+; reading only) on a worker thread and appends them to the summary when ready. */
    private void showExitInfoAsync(final String base) {
        new Thread(() -> {
            String text;
            try {
                android.app.ActivityManager am = (android.app.ActivityManager) getSystemService(ACTIVITY_SERVICE);
                java.util.List<android.app.ApplicationExitInfo> in = am.getHistoricalProcessExitReasons(getPackageName(), 0, 10);
                java.util.List<G7ExitInfo.Record> out = new java.util.ArrayList<>();
                for (android.app.ApplicationExitInfo e : in) out.add(new G7ExitInfo.Record(e.getPid(), e.getProcessName(), e.getTimestamp(), e.getReason(), e.getStatus(), e.getDescription(), e.getPss(), e.getRss(), sdkReasonName(e.getReason()), traceNote(e)));
                text = G7ExitInfo.format(out, android.os.Process.myPid(), 10);
            } catch (Throwable t) { text = "시스템 종료 기록을 읽지 못했습니다: " + t.getClass().getSimpleName() + "\n"; }
            final String t2 = text;
            runOnUiThread(() -> summary.setText(base + "\n" + t2));
        }, "g7-exitinfo").start();
    }


    /** Sends the whole newest run log (read-only, through G7LogProvider and the share sheet). */
    private void shareLog() { shareFile(G7ExecLauncher.newestLogFile(getFilesDir()), "G7 로그 공유"); }

    @Override protected void onSaveInstanceState(Bundle out) {
        super.onSaveInstanceState(out);
        if (pendingExport != null) out.putString("pendingExport", pendingExport.getName());
    }

    private File airCaptureRoot() { File xd = getExternalFilesDir(null); return new File(xd != null ? xd : getFilesDir(), "g7_aircapture"); }
    /** Drop-in folder for pipefail_* bundles taken from an export ZIP (copy the extracted pipefail_* folders here, e.g. with a file manager or adb). */
    private File importRoot() { File xd = getExternalFilesDir(null); return new File(xd != null ? xd : getFilesDir(), "g7_pipefail_import"); }
    private File dumpRoot() { File xd = getExternalFilesDir(null); return new File(xd != null ? xd : getFilesDir(), "g7_gpudump"); }

    /** GPU pipeline reproduction without a VM (G7PipeRepro): picks a pipefail_* bundle saved by a GPU-dump run, rebuilds that pipeline on this phone's Vulkan device, shows and saves the report. No clone, ROM or disk is touched. */
    private void choosePipeRepro() {
        if (G7CloneBoot.hasLive()) { status.setText("복제본 부팅이 실행 중입니다. 끝난 뒤에 재현 시험을 하세요(GPU를 함께 쓰면 결과를 해석하기 어렵습니다)."); return; }
        G7PipeRepro.vkDriver = 0;   // the dialog below picks the driver for this one run (default: the system driver, as before)
        if (!G7PipeRepro.isPackaged(nativeDirRef)) { status.setText("이 APK에는 재현 실행 파일(" + G7PipeRepro.LIB_NAME + ")이 없습니다."); return; }
        final List<File> bundles = G7PipeRepro.listBundles(dumpRoot(), airCaptureRoot(), importRoot());
        if (bundles.isEmpty() && G7VariantBatch.hasAsset(getAssets())) { new android.app.AlertDialog.Builder(this).setTitle("셰이더 변형 일괄 시험").setMessage("이 APK에 들어 있는 -13 셰이더 변형을 이 기기의 드라이버마다 차례로 시험하고 결과를 ZIP 하나로 만듭니다. VM은 시작하지 않습니다.").setNegativeButton("취소", null).setPositiveButton("실행", (d, w) -> runVariantBatch()).show(); return; }
        if (bundles.isEmpty()) { status.setText("재현할 번들이 없습니다. 부팅 대화상자에서 '셰이더·파이프라인 저장'을 켜고 실행하면, 파이프라인 생성이 실패한 경우에만 " + dumpRoot() + "/run-*/pipefail_* 폴더가 생깁니다."); return; }
        final String[] names = new String[bundles.size()];
        for (int i = 0; i < names.length; i++) names[i] = bundles.get(i).getParentFile().getParentFile() == null ? bundles.get(i).getName() : bundles.get(i).getParentFile().getParentFile().getName() + "/" + bundles.get(i).getParentFile().getName() + " / " + bundles.get(i).getName();
        final int[] pick = { 0 };
        final android.widget.CheckBox mx = new android.widget.CheckBox(this); mx.setText("변형 시험(Matrix) 포함: 진단 전용, 각 변형은 원본에서 따로 시작, 정상 실행에는 적용되지 않음");
        final android.widget.CheckBox rd = new android.widget.CheckBox(this); rd.setText("축소 사다리(Reduce): A2Xghfc 프래그먼트 셰이더를 단계별로 줄여 -13 원인 좁히기(행마다 별도 프로세스, 진단 전용)");
        final android.widget.LinearLayout opts = new android.widget.LinearLayout(this); opts.setOrientation(android.widget.LinearLayout.VERTICAL); final android.widget.CheckBox dr = new android.widget.CheckBox(this); dr.setText("그리기(Draw): 파이프라인이 만들어지면 합성 draw 1회 실행(--draw, 펜스 제한은 아래에서 선택, 마지막에 실행). 기본 꺼짐"); dr.setChecked(false);
        final android.widget.Spinner dts = new android.widget.Spinner(this);   // draw fence timeout: the library accepts 1-120 s; these are the choices
        final int[] dtMs = { 5000, 10000, 30000, 60000, 120000 };
        dts.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, new String[] { "Draw 펜스 제한 5초", "Draw 펜스 제한 10초(기본)", "Draw 펜스 제한 30초", "Draw 펜스 제한 60초", "Draw 펜스 제한 120초" })); dts.setSelection(1);
        final android.widget.CheckBox nr = new android.widget.CheckBox(this); nr.setText("실험 조건: Raster-order 끄기(LAGFX_VK_NO_RASTER_ORDER=1). 기본 꺼짐. 켜면 보고서 머리에 env=로 기록. 그 밖의 LAGFX_* 환경변수는 항상 제거");
        opts.addView(mx); opts.addView(rd); opts.addView(dr); opts.addView(dts); opts.addView(nr);
        rd.setText(rd.getText() + " [Reduce를 켜면 Draw는 실행되지 않음: 행마다 프로세스를 따로 띄우기 때문]");
        final android.widget.Spinner dsp = new android.widget.Spinner(this);   // the same three drivers as the VM start dialog; same bundle, different driver = comparable VkResult / time
        dsp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, G7CloneBoot.VK_DRIVER_LABELS));
        opts.addView(dsp);
        // Render Replay capture (--capture / --capture-draw): folders beside the chosen bundle and under the app's dump roots; the list follows the chosen bundle. Default OFF; checking it turns Draw on (the capture feeds the draw only).
        final android.widget.CheckBox capCb = new android.widget.CheckBox(this); capCb.setText("Render Replay 캡처 사용(--capture): 기록된 입력(REAL)으로 Draw. 기본 꺼짐. 켜면 Draw도 함께 실행(Reduce와는 함께 쓸 수 없음)");
        final android.widget.Spinner capSp = new android.widget.Spinner(this); final android.widget.Spinner capN = new android.widget.Spinner(this);   // lists, not typed numbers (this screen has no typed input)
        final android.widget.TextView capInfo = new android.widget.TextView(this);   // summary of the library's draw list (shader names, pipe_ref, counts, automatic choice)
        final List<G7PipeRepro.CapDraw> capDraws = new ArrayList<>();   // what capN shows, in order; empty = nothing to choose
        final int[] capGen = { 0 }; final String[] capKey = { "" }; final G7PipeRepro.Cancel[] capCancel = { null };
        capN.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, new String[] { "(캡처 폴더를 고르면 draw 목록을 읽습니다)" })); capN.setEnabled(false);
        final List<File> capList = new ArrayList<>();
        final Runnable refreshCaps = () -> {
            capList.clear(); capList.addAll(G7PipeRepro.listCaptures(bundles.get(pick[0]), dumpRoot(), airCaptureRoot(), importRoot()));
            String[] cn = new String[capList.size()]; for (int i = 0; i < cn.length; i++) cn[i] = capList.get(i).getParentFile() == null ? capList.get(i).getName() : capList.get(i).getParentFile().getName() + "/" + capList.get(i).getName();
            capSp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, cn.length > 0 ? cn : new String[] { "(캡처 폴더 없음: index.txt가 있는 폴더를 번들 옆이나 덤프 폴더에 두세요)" }));
            capCb.setEnabled(cn.length > 0); if (cn.length == 0) capCb.setChecked(false); capSp.setEnabled(cn.length > 0);
        };
        // The capture draw list comes from the library itself (pipeline-repro --list-capture-draws, no Vulkan device): every executed draw with the bundle's exact SPIR-V, shader names, pipe_ref, pass, target size, framebuffer fetch.
        // The default is the automatic choice (the draw the library takes without a number). Read on a worker thread; a stale answer (another folder / bundle picked meanwhile) is dropped.
        final Runnable loadDraws = () -> {
            if (capList.isEmpty()) { capDraws.clear(); capInfo.setText(""); capN.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, new String[] { "(캡처 폴더 없음)" })); capN.setEnabled(false); return; }
            final File cap = capList.get(Math.max(0, Math.min(capList.size() - 1, capSp.getSelectedItemPosition()))), bun = bundles.get(pick[0]);
            final String key = bun.getPath() + "|" + cap.getPath(); if (key.equals(capKey[0])) return; capKey[0] = key;
            final int gen = ++capGen[0]; if (capCancel[0] != null) capCancel[0].cancel("another folder chosen"); final G7PipeRepro.Cancel cc = new G7PipeRepro.Cancel(); capCancel[0] = cc;
            capDraws.clear(); capInfo.setText("draw 목록을 읽는 중…"); capN.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, new String[] { "(draw 목록을 읽는 중…)" })); capN.setEnabled(false);
            new Thread(() -> {
                final G7PipeRepro.CapList L = G7PipeRepro.listCaptureDraws(nativeDirRef, bun, cap, cc);
                runOnUiThread(() -> {
                    if (gen != capGen[0] || cc.isCancelled()) return;
                    capDraws.clear(); capInfo.setText(G7PipeRepro.capListSummary(L));
                    if (!L.hasMatch()) { capN.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, new String[] { G7PipeRepro.capListEmptyText(L) })); capN.setEnabled(false); return; }
                    capDraws.addAll(L.list); String[] lb = new String[L.list.size()]; for (int i = 0; i < lb.length; i++) lb[i] = G7PipeRepro.capDrawLabel(L, L.list.get(i));
                    capN.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, lb)); capN.setSelection(G7PipeRepro.capDefaultIndex(L)); capN.setEnabled(true);
                });
            }, "g7-cap-list").start();
        };
        capSp.setOnItemSelectedListener(new android.widget.AdapterView.OnItemSelectedListener() {
            @Override public void onItemSelected(android.widget.AdapterView<?> av, android.view.View v, int pos, long id) { loadDraws.run(); }
            @Override public void onNothingSelected(android.widget.AdapterView<?> av) { }
        });
        refreshCaps.run();
        opts.addView(capCb); opts.addView(capSp); opts.addView(capInfo); opts.addView(capN);
        new android.app.AlertDialog.Builder(this).setTitle("재현할 실패 번들").setSingleChoiceItems(names, 0, (d, w) -> { pick[0] = w; capKey[0] = ""; refreshCaps.run(); loadDraws.run(); }).setView(opts)
            .setOnDismissListener(dd -> { if (capCancel[0] != null) capCancel[0].cancel("dialog closed"); }).setNegativeButton("취소", null).setNeutralButton("변형 일괄 + ZIP", (d, w) -> runVariantBatch()).setPositiveButton("재현 시작", (d, w) -> {
                final File b = bundles.get(pick[0]); final boolean matrix = mx.isChecked(); final boolean reduce = rd.isChecked(); final boolean useCap = capCb.isChecked() && capCb.isEnabled() && !capList.isEmpty(); final boolean draw = (dr.isChecked() || useCap) && !reduce;   // draw is a single-run option: the ladder runs one process per row
                pipeCapture = null; pipeCaptureDraw = -1;
                if (useCap && reduce) { status.setText("Render Replay 캡처는 축소 사다리(Reduce)와 함께 쓸 수 없습니다. 둘 중 하나만 고르세요."); return; }
                if (useCap) {
                    pipeCapture = capList.get(Math.max(0, Math.min(capList.size() - 1, capSp.getSelectedItemPosition())));
                    if (capDraws.isEmpty()) { status.setText("Render Replay 캡처를 쓸 수 없습니다: draw 목록을 아직 읽는 중이거나, 번들과 SPIR-V가 같은 draw가 캡처에 없습니다(" + capInfo.getText() + ")."); pipeCapture = null; return; }
                    pipeCaptureDraw = capDraws.get(Math.max(0, Math.min(capDraws.size() - 1, capN.getSelectedItemPosition()))).n;   // the chosen listed draw (the automatic one by default), passed explicitly so the report records it
                    String ce = G7PipeRepro.captureError(new G7PipeRepro.Options().draw(true).capture(pipeCapture).captureDraw(pipeCaptureDraw), false);
                    if (ce != null) { status.setText(ce); pipeCapture = null; return; }
                }
                pipeDrawTimeoutMs = dtMs[Math.max(0, Math.min(dtMs.length - 1, dts.getSelectedItemPosition()))]; pipeNoRaster = nr.isChecked();
                G7PipeRepro.vkDriver = Math.max(0, Math.min(G7CloneBoot.VK_DRIVER_FILES.length - 1, dsp.getSelectedItemPosition()));
                if (!G7PipeRepro.isPackaged(nativeDirRef)) { status.setText("선택한 드라이버의 재현 실행 파일 또는 드라이버 파일이 이 APK에 없습니다(" + G7CloneBoot.vkDriverName(G7PipeRepro.vkDriver) + ")."); G7PipeRepro.vkDriver = 0; return; }
                if (!reduce) { startPipeRepro(b, matrix, false, null, false, draw); return; }
                // ladder: list the rows once (a few seconds), then let the person pick row groups and (when the run identity matches) resume. Check boxes only, nothing is typed.
                status.setText("행 목록을 읽는 중: " + b.getName() + " …");
                new Thread(() -> {
                    G7PipeRepro.Preview pv = null; String err = null;
                    try { File red = new File(getFilesDir(), "red-assets"); G7PipeRepro.stageRedAssets(getAssets(), red);   // staged first: the run identity includes the ladder input files
                          pv = G7PipeRepro.preview(nativeDirRef, b, red, false, getFilesDir(), pipeOptions()); }
                    catch (Throwable t) { err = String.valueOf(t); }
                    final G7PipeRepro.Preview pvf = pv; final String errf = err;
                    runOnUiThread(() -> {
                        if (pvf == null || pvf.listing.ids.isEmpty()) { status.setText("행 목록을 얻지 못했습니다" + (errf != null ? ": " + errf : "(--list-rows 결과 없음)") + ". 전체 사다리로 바로 실행하려면 다시 시도하세요."); return; }
                        chooseLadderGroups(b, matrix, pvf);
                    });
                }, "g7-pipe-list").start();
            }).show();
    }

    private int pipeDrawTimeoutMs = 10000; private boolean pipeNoRaster; private File pipeCapture; private int pipeCaptureDraw = -1;   // chosen in the repro dialog
    private G7PipeRepro.Options pipeOptions() {
        String vk = "";
        try { for (android.content.pm.FeatureInfo fi : getPackageManager().getSystemAvailableFeatures()) if (android.content.pm.PackageManager.FEATURE_VULKAN_HARDWARE_VERSION.equals(fi.name)) vk = " vkhw=0x" + Integer.toHexString(fi.version); } catch (RuntimeException ignored) {}
        String dev = android.os.Build.MANUFACTURER + " " + android.os.Build.MODEL + " " + android.os.Build.FINGERPRINT + " sdk=" + android.os.Build.VERSION.SDK_INT + vk;
        return new G7PipeRepro.Options().ids(dev, G7ExecLauncher.LAGFX_SHA);
    }

    /** Group check boxes with the row count of each, a resume box (only when the saved partial file has the SAME run identity; otherwise the reason is shown and the run starts fresh). */
    private void chooseLadderGroups(final File b, final boolean matrix, final G7PipeRepro.Preview pv) {
        final android.widget.LinearLayout col = new android.widget.LinearLayout(this); col.setOrientation(android.widget.LinearLayout.VERTICAL);
        final java.util.Map<String, android.widget.CheckBox> boxes = new java.util.LinkedHashMap<>();
        final android.widget.TextView hdr = new android.widget.TextView(this); hdr.setText("실행할 행 그룹(R0, R0V는 항상 실행). 전체 " + pv.listing.ids.size() + "행, 행마다 최대 40초, 전체 최대 14분."); col.addView(hdr);
        for (String[] g : G7PipeRepro.GROUPS) {
            int n = pv.groupCounts.containsKey(g[0]) ? pv.groupCounts.get(g[0]) : 0;
            android.widget.CheckBox cb = new android.widget.CheckBox(this); cb.setText(g[1] + " [" + n + "행]"); cb.setChecked(true); cb.setEnabled(n > 0); boxes.put(g[0], cb); col.addView(cb);
        }
        final android.widget.CheckBox rs = new android.widget.CheckBox(this);
        if (pv.resume.usable) { rs.setText("이어서 실행: 같은 실행 조건의 이전 부분 결과 " + pv.resume.done.size() + "행은 건너뜀, 시간 초과·충돌·행 없음 " + pv.resume.retry + "행은 다시 실행"); rs.setChecked(true); }
        else { rs.setText("이어서 실행 불가(처음부터 실행): " + pv.resume.reason); rs.setChecked(false); rs.setEnabled(false); }
        col.addView(rs);
        ScrollView sv = new ScrollView(this); sv.addView(col);
        new android.app.AlertDialog.Builder(this).setTitle("축소 사다리 행 선택").setView(sv).setNegativeButton("취소", null).setPositiveButton("실행", (d, w) -> {
            java.util.Set<String> sel = new java.util.HashSet<>();
            for (java.util.Map.Entry<String, android.widget.CheckBox> e : boxes.entrySet()) if (e.getValue().isChecked() && e.getValue().isEnabled()) sel.add(e.getKey());
            int enabled = 0; for (android.widget.CheckBox c : boxes.values()) if (c.isEnabled()) enabled++;
            boolean all = sel.size() == enabled;   // every non-empty group ticked = the old behaviour (all rows)
            startPipeRepro(b, matrix, true, all ? null : sel, rs.isChecked(), false);
        }).show();
    }

    private void startPipeRepro(final File b, final boolean matrix, final boolean reduce, final java.util.Set<String> groups, final boolean resume, final boolean draw) {
        final G7PipeRepro.Cancel cancel = new G7PipeRepro.Cancel();
        final android.widget.TextView prog = new android.widget.TextView(this); prog.setTextSize(13); prog.setPadding(32, 24, 32, 8);
        prog.setText(reduce ? "시작하는 중…" : "재현 중(최대 " + (G7PipeRepro.runTimeoutS / 60) + "분)…");
        final android.app.AlertDialog pd = new android.app.AlertDialog.Builder(this).setTitle("GPU 파이프라인 재현 중: " + b.getName()).setView(prog).setCancelable(false)
            .setNegativeButton("취소(자식 프로세스 종료)", null).create();
        pd.show();
        pd.getButton(android.app.AlertDialog.BUTTON_NEGATIVE).setOnClickListener(v -> { cancel.cancel("user"); prog.setText("취소하는 중: 자식 프로세스 트리를 종료하고 확인합니다…"); v.setEnabled(false); });
        status.setText("재현 중: " + b.getName() + (matrix ? " (Matrix 포함)" : "") + (draw ? " (Draw)" : "") + (reduce ? " (Reduce)" : ""));
        final G7PipeRepro.Options opt = pipeOptions().draw(draw).drawTimeoutMs(pipeDrawTimeoutMs).noRasterOrder(pipeNoRaster).capture(pipeCapture).captureDraw(pipeCaptureDraw).cancel(cancel).groups(groups).resume(resume).listener(p -> { final String t = "진행: 완료 " + p.done + "/" + p.selected + " (이어받음 " + p.resumed + ", BUILT " + p.built + ", 실패 " + p.failed + ", n/a " + p.na + "), 남음 " + p.remaining + (p.current.isEmpty() ? "" : "\n지금: " + p.current); runOnUiThread(() -> { if (!cancel.isCancelled()) prog.setText(t); }); });
        new Thread(() -> {
            G7PipeRepro.Result rr;
            try { rr = G7PipeRepro.run(nativeDirRef, b, matrix, reduce, getAssets(), getFilesDir(), opt); }
            catch (Throwable t) { rr = new G7PipeRepro.Result(false, -4, "재현 실행 중 오류: " + t + "\n(앱은 계속 실행 중입니다. 이 문구를 복사해 알려 주세요.)", null); }
            final G7PipeRepro.Result r = rr;
            runOnUiThread(() -> {
                try { pd.dismiss(); } catch (RuntimeException ignored) {}
                if (isFinishing() || isDestroyed()) return;
                status.setText("재현 종료(코드 " + r.exitCode + ")" + (r.file != null ? ", 저장: " + r.file.getName() : ""));
                android.widget.TextView tv = new android.widget.TextView(this); tv.setText(r.text); tv.setTextIsSelectable(true); tv.setTextSize(11); tv.setTypeface(android.graphics.Typeface.MONOSPACE);
                ScrollView sv = new ScrollView(this); sv.addView(tv);
                new android.app.AlertDialog.Builder(this).setTitle("GPU 파이프라인 재현 결과").setView(sv).setPositiveButton("닫기", null)
                    .setNeutralButton("복사", (dd, ww) -> { android.content.ClipboardManager cm = (android.content.ClipboardManager) getSystemService(CLIPBOARD_SERVICE); if (cm != null) cm.setPrimaryClip(android.content.ClipData.newPlainText("pipelinerepro", r.text)); }).show();
            });
        }, "g7-pipe-repro").start();
    }

    /** GPU compat probe (G7GpuCompat): draw / framebuffer fetch / fragment subgroup on the chosen driver with real fence wait + readback + pixel compare. No VM, no translation code, no clone/ROM/disk touched. */
    private void chooseGpuCompat() {
        if (G7CloneBoot.hasLive()) { status.setText("복제본 부팅이 실행 중입니다. 끝난 뒤에 검사하세요(GPU를 함께 쓰면 결과를 해석하기 어렵습니다)."); return; }
        final android.widget.Spinner dsp = new android.widget.Spinner(this);
        dsp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, G7CloneBoot.VK_DRIVER_LABELS));
        new android.app.AlertDialog.Builder(this).setTitle("GPU 호환 검사: 드라이버 선택").setView(dsp).setNegativeButton("취소", null).setNeutralButton("전체 일괄 + ZIP", (d, w) -> runGpuCompatBatch()).setPositiveButton("검사 시작", (d, w) -> {
            final int vk = Math.max(0, Math.min(G7CloneBoot.VK_DRIVER_FILES.length - 1, dsp.getSelectedItemPosition()));
            if (!G7GpuCompat.isPackaged(nativeDirRef, vk)) { status.setText("이 APK에는 선택한 드라이버(" + G7CloneBoot.vkDriverName(vk) + ")용 GPU 호환 검사 파일이 없습니다."); return; }
            status.setText("GPU 호환 검사 중(" + G7CloneBoot.vkDriverName(vk) + ", 최대 " + G7GpuCompat.timeoutS + "초)…");
            final String dev = android.os.Build.MANUFACTURER + " " + android.os.Build.MODEL + " (SDK " + android.os.Build.VERSION.SDK_INT + ")";
            new Thread(() -> {
                G7GpuCompat.Result rr;
                try { rr = G7GpuCompat.run(nativeDirRef, vk, getFilesDir(), dev, G7ExecLauncher.LAGFX_SHA); }
                catch (Throwable t) { rr = new G7GpuCompat.Result(false, -4, "검사 실행 중 오류: " + t + "\n(앱은 계속 실행 중입니다. 이 문구를 복사해 알려 주세요.)", null, "오류"); }
                final G7GpuCompat.Result r = rr;
                runOnUiThread(() -> {
                    if (isFinishing() || isDestroyed()) return;
                    status.setText("GPU 호환 검사 종료: " + r.verdict + (r.file != null ? " / 저장: " + r.file.getName() : ""));
                    android.widget.TextView tv = new android.widget.TextView(this); tv.setText(r.text); tv.setTextIsSelectable(true); tv.setTextSize(11); tv.setTypeface(android.graphics.Typeface.MONOSPACE);
                    ScrollView sv = new ScrollView(this); sv.addView(tv);
                    new android.app.AlertDialog.Builder(this).setTitle("GPU 호환 검사 결과").setView(sv).setPositiveButton("닫기", null)
                        .setNeutralButton("복사", (dd, ww) -> { android.content.ClipboardManager cm = (android.content.ClipboardManager) getSystemService(CLIPBOARD_SERVICE); if (cm != null) cm.setPrimaryClip(android.content.ClipData.newPlainText("gpucompat", r.text)); }).show();
                });
            }, "g7-gpucompat").start();
        }).show();
    }

    /** One tap: ARM64 litmus (CPU), Vulkan visibility and the external-memory probe in turn (G7HwDiag), one ZIP that is shared right away. No VM, no clone, no ROM, no disk image. */
    private void runHwDiag() {
        if (G7CloneBoot.hasLive()) { status.setText("복제본 부팅이 실행 중입니다. 끝난 뒤에 진단하세요(CPU·GPU를 함께 쓰면 결과를 해석하기 어렵습니다)."); return; }
        final String dev = android.os.Build.MANUFACTURER + " " + android.os.Build.MODEL + " (SDK " + android.os.Build.VERSION.SDK_INT + ")";
        status.setText("하드웨어 진단 시작(항목마다 최대 " + G7HwDiag.TIMEOUT_S + "초)…");
        new Thread(() -> {
            G7HwDiag.Result br = null; String err = null;
            try { br = G7HwDiag.runAll(nativeDirRef, getFilesDir(), dev, G7ExecLauncher.LAGFX_SHA, t -> runOnUiThread(() -> status.setText(t))); }
            catch (Throwable t) { err = "하드웨어 진단 중 오류: " + t; }
            final G7HwDiag.Result r = br; final String e = err;
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                if (r == null) { status.setText(e); return; }
                status.setText("하드웨어 진단 종료(실행 " + r.ran + ", APK에 없음 " + r.notPackaged + "): " + r.zip.getName());
                android.widget.TextView tv = new android.widget.TextView(this); tv.setText(r.summary); tv.setTextIsSelectable(true); tv.setTextSize(11); tv.setTypeface(android.graphics.Typeface.MONOSPACE);
                ScrollView sv = new ScrollView(this); sv.addView(tv);
                new android.app.AlertDialog.Builder(this).setTitle("하드웨어 진단 결과").setView(sv).setNegativeButton("닫기", null)
                    .setPositiveButton("ZIP 공유", (dd, ww) -> { try { shareZip(r.zip); } catch (RuntimeException ex) { status.setText("ZIP 공유 실패: " + ex.getClass().getSimpleName() + " (" + r.zip.getName() + " 은 앱 안에 있습니다)"); } }).show();
            });
        }, "g7-hwdiag").start();
    }

    /** One tap: the probe on every packaged driver in turn, one ZIP (reports + summary) that is shared right away. */
    /** Shader-variant batch (G7VariantBatch): every variant packaged in the APK, every packaged driver, one ZIP. No VM. */
    private void runVariantBatch() {
        if (G7CloneBoot.hasLive()) { status.setText("복제본 부팅이 실행 중입니다. 끝난 뒤에 시험하세요."); return; }
        if (!G7PipeRepro.isPackaged(nativeDirRef)) { status.setText("이 APK에는 재현 실행 파일(" + G7PipeRepro.LIB_NAME + ")이 없습니다."); return; }
        if (!G7VariantBatch.hasAsset(getAssets())) { status.setText("이 APK에는 변형 묶음(" + G7VariantBatch.ASSET + ")이 없습니다."); return; }
        final String dev = android.os.Build.MANUFACTURER + " " + android.os.Build.MODEL + " (SDK " + android.os.Build.VERSION.SDK_INT + ")";
        status.setText("셰이더 변형 일괄 시험 시작…");
        new Thread(() -> {
            G7VariantBatch.Result br = null; String err = null;
            try { br = G7VariantBatch.runAll(nativeDirRef, getAssets(), getFilesDir(), dev, t -> runOnUiThread(() -> status.setText(t))); }
            catch (Throwable t) { err = "변형 일괄 시험 중 오류: " + t; }
            final G7VariantBatch.Result r = br; final String e = err;
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                if (r == null) { status.setText(e); return; }
                status.setText("변형 일괄 시험 종료(실행 " + r.ran + "): " + r.zip.getName());
                try { shareZip(r.zip); } catch (RuntimeException ex) { status.setText("ZIP 공유 실패: " + ex.getClass().getSimpleName() + " (" + r.zip.getName() + " 은 앱 안에 있습니다)"); }
            });
        }, "g7-variant-batch").start();
    }

    private void runGpuCompatBatch() {
        if (G7CloneBoot.hasLive()) { status.setText("복제본 부팅이 실행 중입니다. 끝난 뒤에 검사하세요."); return; }
        final String dev = android.os.Build.MANUFACTURER + " " + android.os.Build.MODEL + " (SDK " + android.os.Build.VERSION.SDK_INT + ")";
        status.setText("GPU 호환 일괄 검사 시작(드라이버마다 최대 " + G7GpuCompat.timeoutS + "초)…");
        new Thread(() -> {
            G7GpuCompatBatch.Result br = null; String err = null;
            try { br = G7GpuCompatBatch.runAll(nativeDirRef, getFilesDir(), dev, G7ExecLauncher.LAGFX_SHA, t -> runOnUiThread(() -> status.setText(t))); }
            catch (Throwable t) { err = "일괄 검사 중 오류: " + t; }
            final G7GpuCompatBatch.Result r = br; final String e = err;
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                if (r == null) { status.setText(e); return; }
                status.setText("일괄 검사 종료(실행 " + r.ran + ", APK에 없음 " + r.notPackaged + "): " + r.zip.getName());
                if (r.ran == 0) return;
                try { shareZip(r.zip); } catch (RuntimeException ex) { status.setText("ZIP 공유 실패: " + ex.getClass().getSimpleName() + " (" + r.zip.getName() + " 은 앱 안에 있습니다)"); }
            });
        }, "g7-gpucompat-batch").start();
    }

    /** ONE export for everything a run leaves: every VM boot is listed (newest first, the newest preselected, with clone / time / driver / APK and what exists for it), and the ZIP of the chosen run holds exactly
     *  its VM log, its GPU log (by the name the VM log wrote), its GPU dump folder and its analysis bundle (pipefail, segdump). Only after the run has ended; nothing is deleted. */
    private void chooseDumpExport() {
        if (G7CloneBoot.hasLive()) { status.setText("복제본 부팅이 실행 중입니다. 실행이 끝난 뒤에 내보낼 수 있습니다(로그와 덤프가 아직 쓰이는 중)."); return; }
        final List<G7ExecDumpExport.DumpRun> runs = G7ExecDumpExport.unified(getFilesDir(), dumpRoot(), airCaptureRoot());
        if (runs.isEmpty()) { status.setText("내보낼 실행이 없습니다(VM 부팅 로그·덤프·분석 번들이 모두 없음). 먼저 복제본을 부팅하세요."); return; }
        final String[] names = new String[runs.size()];
        for (int i = 0; i < names.length; i++) names[i] = (i == 0 ? "[최신] " : "[이전] ") + runs.get(i).label();
        final int[] pick = {0};
        new AlertDialog.Builder(this).setTitle("내보낼 실행 선택(VM·GPU 로그, GPU 덤프, 분석 번들 한 ZIP)").setSingleChoiceItems(names, 0, (d, w) -> pick[0] = w)
                .setNegativeButton("취소", null)
                .setNeutralButton("파일로 저장", (d, w) -> buildExport(runs.get(pick[0]), true))
                .setPositiveButton("공유", (d, w) -> buildExport(runs.get(pick[0]), false)).show();
    }


    /** The system's process-exit records as text (API 30+; reading only; keeps native tombstones as before). Call on a worker thread. */
    private String exitInfoText() {
        try {
            android.app.ActivityManager am = (android.app.ActivityManager) getSystemService(ACTIVITY_SERVICE);
            java.util.List<android.app.ApplicationExitInfo> in = am.getHistoricalProcessExitReasons(getPackageName(), 0, 10);
            java.util.List<G7ExitInfo.Record> out = new java.util.ArrayList<>();
            for (android.app.ApplicationExitInfo e : in) out.add(new G7ExitInfo.Record(e.getPid(), e.getProcessName(), e.getTimestamp(), e.getReason(), e.getStatus(), e.getDescription(), e.getPss(), e.getRss(), sdkReasonName(e.getReason()), traceNote(e)));
            return G7ExitInfo.format(out, android.os.Process.myPid(), 10);
        } catch (Throwable t) { return "시스템 종료 기록을 읽지 못했습니다: " + t.getClass().getSimpleName() + "\n"; }
    }

    /** Crash/step/exit-info/VM-log/build-info ZIP; needs no finished run and no boot, and is allowed even while one runs (it only reads). */
    private void buildCrashExport(final boolean save) {
        status.setText("오류·종료 기록 ZIP을 만드는 중…");
        final String ver = getPackageName() + " " + BuildConfig.G7_BUILD_KIND + " " + BuildConfig.VERSION_NAME + " (" + BuildConfig.VERSION_CODE + ")";
        final String dev = android.os.Build.MANUFACTURER + " " + android.os.Build.MODEL + ", SDK " + android.os.Build.VERSION.SDK_INT + ", device " + android.os.Build.DEVICE;
        new Thread(() -> {
            String msg; File zip = null;
            try {
                G7CrashExport.Result r = G7CrashExport.export(getFilesDir(), exitInfoText(), ver, G7ExecLauncher.HENGE_SHA, G7ExecLauncher.LAGFX_SHA, dev, System.currentTimeMillis());
                zip = r.zip; msg = "오류·종료 기록 ZIP 완료: " + r.message;
            } catch (IOException | RuntimeException e) { msg = "오류·종료 기록 내보내기 실패: " + e.getClass().getSimpleName() + " " + e.getMessage(); }
            final String m = msg; final File z = zip;
            runOnUiThread(() -> {
                status.setText(m);
                if (z == null) return;
                if (!save) { try { shareZip(z); } catch (RuntimeException e) { status.setText(m + " / 공유 실패: " + e.getClass().getSimpleName()); } return; }
                pendingExport = z;
                Intent i = new Intent(Intent.ACTION_CREATE_DOCUMENT);
                i.addCategory(Intent.CATEGORY_OPENABLE); i.setType("application/zip"); i.putExtra(Intent.EXTRA_TITLE, z.getName());
                try { startActivityForResult(i, REQ_SAVE_ZIP); } catch (RuntimeException e) { status.setText(m + " / 저장 창을 열 수 없습니다: " + e.getClass().getSimpleName()); }
            });
        }, "g7-crash-export").start();
    }

    private void buildExport(final G7ExecDumpExport.DumpRun dr, final boolean save) {
        // the dialog may have stayed open while a boot started: a run in progress is still writing its logs and dump, so re-check right now, not only when the dialog opened
        if (G7CloneBoot.hasLive() || G7CloneProgress.current().running) { status.setText("복제본 부팅이 실행 중입니다. 실행이 끝난 뒤에 내보낼 수 있습니다."); return; }
        status.setText("ZIP을 만드는 중… (" + dr.id + ")");
        final String ver = android.os.Build.MANUFACTURER + " " + android.os.Build.MODEL + ", SDK " + android.os.Build.VERSION.SDK_INT + ", device " + android.os.Build.DEVICE + ", board " + android.os.Build.BOARD + ", hardware " + android.os.Build.HARDWARE
                + (android.os.Build.VERSION.SDK_INT >= 31 ? ", soc " + android.os.Build.SOC_MANUFACTURER + " " + android.os.Build.SOC_MODEL : "");
        new Thread(() -> {
            String msg; File zip = null;
            try {
                if (G7CloneBoot.hasLive()) throw new IOException("a boot started while the export was being prepared");
                G7ExecDumpExport.Result r = G7ExecDumpExport.export(getFilesDir(), dr, getPackageName() + " " + BuildConfig.G7_BUILD_KIND, G7ExecLauncher.HENGE_SHA, G7ExecLauncher.LAGFX_SHA, ver);
                zip = r.zip; msg = "내보내기 ZIP 완료: " + r.message;
            } catch (IOException | RuntimeException e) { msg = "내보내기 실패: " + e.getClass().getSimpleName() + " " + e.getMessage(); }
            final String m = msg; final File z = zip;
            runOnUiThread(() -> {
                status.setText(m);
                if (z == null) return;
                if (!save) { try { shareZip(z); } catch (RuntimeException e) { status.setText(m + " / 공유 실패: " + e.getClass().getSimpleName()); } return; }
                pendingExport = z;
                Intent i = new Intent(Intent.ACTION_CREATE_DOCUMENT);
                i.addCategory(Intent.CATEGORY_OPENABLE); i.setType("application/zip"); i.putExtra(Intent.EXTRA_TITLE, z.getName());
                try { startActivityForResult(i, REQ_SAVE_ZIP); } catch (RuntimeException e) { status.setText(m + " / 저장 창을 열 수 없습니다: " + e.getClass().getSimpleName()); }
            });
        }, "g7-dump-export").start();
    }

    /** Log export: ZIP (default) or the raw TXT, then the system save window; the work runs on a thread (startLogWrite). Nothing in the app's files is changed. */
    private void chooseLogExport(final List<G7LogExport.Item> items, final String label, final boolean zipOnly) {
        if (items == null || items.isEmpty()) { status.setText("내보낼 로그 파일이 없습니다."); return; }
        long total = 0; for (G7LogExport.Item it : items) total += it.limit;
        final String head = label + " " + (total / 1024) + " KiB" + (G7CloneBoot.hasLive() ? " (실행 중: 지금까지 기록된 부분)" : "");
        if (zipOnly || items.size() != 1) { openLogSave(items, true, G7LogExport.combinedName(G7CloneBoot.newestCloneLog(getFilesDir())) != null && items.size() != 1 ? G7LogExport.combinedName(G7CloneBoot.newestCloneLog(getFilesDir())) : G7LogExport.outName(items.get(0).file, true), head); return; }
        final File f = items.get(0).file;
        new AlertDialog.Builder(this).setTitle(head)
                .setItems(new CharSequence[] { "ZIP 압축(기본)", "TXT 원본" }, (d, which) -> openLogSave(items, which == 0, G7LogExport.outName(f, which == 0), head))
                .setNegativeButton("취소", null).show();
    }

    private void openLogSave(List<G7LogExport.Item> items, boolean zip, String name, String head) {
        pendingLogItems = items; pendingLogZip = zip; pendingLogName = name;
        Intent i = new Intent(Intent.ACTION_CREATE_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE); i.setType(zip ? "application/zip" : "text/plain"); i.putExtra(Intent.EXTRA_TITLE, name);
        status.setText(head + " → 저장 위치를 고르세요.");
        try { startActivityForResult(i, REQ_SAVE_LOG); } catch (RuntimeException e) { pendingLogItems = null; status.setText("저장 창을 열 수 없습니다: " + e.getClass().getSimpleName()); }
    }

    private void startLogWrite(final Uri dest, final List<G7LogExport.Item> items, final boolean zip, final String name) {
        status.setText(name + " 저장 중…");
        new Thread(() -> {
            String msg; boolean ok = false; long outBytes = -1;
            try {
                final java.io.OutputStream os = getContentResolver().openOutputStream(dest);
                if (os == null) throw new IOException("the save window gave no stream");
                G7LogExport.Progress pr = (done, tot) -> runOnUiThread(() -> status.setText(name + " 저장 중… " + (done >> 20) + " / " + (tot >> 20) + " MiB"));
                if (zip) G7LogExport.writeZip(items, os, pr); else G7LogExport.writeTxt(items.get(0), os, pr);
                try (android.database.Cursor c = getContentResolver().query(dest, new String[] { android.provider.OpenableColumns.SIZE }, null, null, null)) { if (c != null && c.moveToFirst() && !c.isNull(0)) outBytes = c.getLong(0); }
                ok = true;
                String where = Uri.decode(String.valueOf(dest.getLastPathSegment()));
                msg = "저장 완료: " + name + (outBytes >= 0 ? " (" + (outBytes >= 1 << 20 ? (outBytes >> 20) + " MiB" : (outBytes >> 10) + " KiB") + ")" : "") + "\n위치: " + where + "\n원본 로그는 앱 안에 그대로 있습니다.";
            } catch (IOException | RuntimeException e) {
                msg = "저장 실패: " + e.getClass().getSimpleName() + " " + e.getMessage() + "\n원본 로그는 앱 안에 그대로 있습니다.";
                try { android.provider.DocumentsContract.deleteDocument(getContentResolver(), dest); } catch (Exception ignore) { /* the half-written copy may stay; the source is intact */ }
            }
            final String m = msg; final boolean fok = ok;
            runOnUiThread(() -> { status.setText(m); if (fok) Toast.makeText(this, "로그를 저장했습니다", Toast.LENGTH_SHORT).show(); });
        }, "g7-log-export").start();
    }

    private void shareZip(File z) {
        Uri u = Uri.parse("content://" + G7LogProvider.AUTHORITY + "/" + z.getName());
        Intent i = new Intent(Intent.ACTION_SEND);
        i.setType("application/zip");
        i.putExtra(Intent.EXTRA_STREAM, u);
        i.setClipData(ClipData.newRawUri("g7 export", u));
        i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        startActivity(Intent.createChooser(i, "ZIP 공유"));
    }

    @Override protected void onActivityResult(int req, int res, Intent data) {
        super.onActivityResult(req, res, data);
        if (req == REQ_IMPORT_IPSW) {
            if (res != RESULT_OK || data == null || data.getData() == null) { status.setText("IPSW 가져오기를 취소했습니다."); return; }
            runIpswImport(data.getData());
            return;
        }
        if (req == REQ_EXT_DRIVER) {
            if (res != RESULT_OK || data == null || data.getData() == null) { status.setText("외부 드라이버 추가를 취소했습니다."); return; }
            final Uri src = data.getData(); status.setText("외부 드라이버 파일을 검사하는 중…");
            new Thread(() -> {
                String msg;
                try (java.io.InputStream in = getContentResolver().openInputStream(src)) {
                    G7ExternalDriver.Info info = in == null ? null : G7ExternalDriver.importFrom(in, externalDriverStore(), G7ExternalDriver.MAX_BYTES);
                    msg = info == null ? "파일을 열 수 없습니다." : info.ok ? "외부 드라이버를 추가했습니다: " + info.storedName + " (" + info.summary() + "). 구조만 검사한 것이며 이 기기에서 동작한다는 뜻이 아닙니다. 부팅 대화상자의 'GPU 드라이버' 목록에서 고를 수 있습니다." : "외부 드라이버를 추가하지 않았습니다. " + info.summary();
                } catch (IOException | RuntimeException e) { msg = "외부 드라이버를 읽지 못했습니다: " + e.getClass().getSimpleName(); }
                final String m = msg; runOnUiThread(() -> status.setText(m));
            }, "g7-ext-driver").start();
            return;
        }
        if (req == REQ_SAVE_LOG) {
            final List<G7LogExport.Item> items = pendingLogItems; final boolean zip = pendingLogZip; final String name = pendingLogName; pendingLogItems = null;
            if (res != RESULT_OK || data == null || data.getData() == null || items == null) { status.setText("저장을 취소했습니다(원본 로그는 앱 안에 그대로 있습니다)."); return; }
            startLogWrite(data.getData(), items, zip, name);
            return;
        }
        if (req != REQ_SAVE_ZIP) return;
        final File z = pendingExport; pendingExport = null;
        if (res != RESULT_OK || data == null || data.getData() == null || z == null) { status.setText("저장을 취소했습니다(ZIP은 앱 안에 그대로 있습니다: " + (z == null ? "-" : z.getName()) + ")."); return; }
        final Uri dest = data.getData();
        new Thread(() -> {
            String msg;
            try { G7ExecDumpExport.copyTo(z, getContentResolver().openOutputStream(dest)); msg = "저장 완료: " + z.getName(); }
            catch (IOException | RuntimeException e) { msg = "저장 실패: " + e.getClass().getSimpleName() + " " + e.getMessage(); }
            final String m = msg; runOnUiThread(() -> status.setText(m));
        }, "g7-dump-save").start();
    }

    private File externalDriverStore() { return new File(getFilesDir(), "g7_ext_drivers"); }
    /** The driver files the person added, newest name order; only names the runner accepts. */
    private File[] externalDrivers() {
        File[] l = externalDriverStore().listFiles((d, n) -> G7ExternalDriver.isStoredName(n));
        if (l == null) return new File[0];
        java.util.Arrays.sort(l); return l;
    }

    private void shareFile(File f, String title) {
        if (f == null) { status.setText("공유할 로그가 없습니다."); return; }
        Uri u = Uri.parse("content://" + G7LogProvider.AUTHORITY + "/" + f.getName());
        Intent i = new Intent(Intent.ACTION_SEND);
        i.setType("text/plain");
        i.putExtra(Intent.EXTRA_STREAM, u);
        i.setClipData(ClipData.newRawUri("g7 log", u));
        i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        startActivity(Intent.createChooser(i, title));
    }

    // ---- TEMPORARY guest input test (research/g7-input). Normal virtual-device events only (virtual USB keyboard, virtual mouse), sent as text lines to the running clone-boot runner's input
    // (host/input_inject.h); nothing writes guest memory and nothing skips a step of the Startup Disk flow. The runner's INJECT lines say how far each event got; "delivered" there means a
    // report/event was written into a buffer the guest's driver posted, NOT that a guest application acted on it. ----
    private TextView injOut, injCoord; private android.widget.SeekBar injX, injY; private TextView injXY; private CheckBox injPreviewClick, injPreviewMoveOnly, injKeys; private long injHoverMs; private int injHoverX = -1, injHoverY = -1;

    private void injButton(LinearLayout row, String label, final String cmd, final boolean sizeFirst) {
        Button b = new Button(this); b.setText(label); b.setAllCaps(false);
        b.setOnClickListener(v -> injSend(label, cmd, sizeFirst));
        row.addView(b, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
    }

    private LinearLayout injRow(LinearLayout root) { LinearLayout row = new LinearLayout(this); row.setOrientation(LinearLayout.HORIZONTAL); root.addView(row); return row; }

    private void buildInputTest(LinearLayout root) {
        add(root, "[임시] 게스트 입력 시험: 가상 USB 키보드/가상 마우스의 정상 이벤트만 보냅니다(게스트 메모리에 쓰지 않고, 시동 디스크 절차를 건너뛰지 않습니다). 아래 로그의 'delivered'는 게스트 드라이버가 올려둔 버퍼에 보고서가 쓰였다는 뜻일 뿐, 게스트 앱이 처리했다는 뜻이 아닙니다.", 12);
        String[][] keys = {{"Enter", "enter"}, {"Tab", "tab"}, {"Shift+Tab", "shift+tab"}, {"Space", "space"}, {"Esc", "esc"}, {"Up", "up"}, {"Down", "down"}, {"Left", "left"}, {"Right", "right"}};
        LinearLayout row = null;
        for (int i = 0; i < keys.length; i++) { if (i % 3 == 0) row = injRow(root); injButton(row, keys[i][0], G7InputMap.key(keys[i][1]), false); }
        row = injRow(root);
        injButton(row, "클릭(현재 위치)", "inject click", false); injButton(row, "더블클릭(현재 위치)", "inject dclick", false); injButton(row, "입력 중단", "inject abort", false);
        row = injRow(root);
        injXY = new TextView(this); injXY.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12); root.addView(injXY);
        android.widget.SeekBar.OnSeekBarChangeListener sl = new android.widget.SeekBar.OnSeekBarChangeListener() {
            public void onProgressChanged(android.widget.SeekBar sb, int p, boolean user) { injXY.setText("X " + injX.getProgress() + "  Y " + injY.getProgress() + "  (게스트 1920x1080)"); }
            public void onStartTrackingTouch(android.widget.SeekBar sb) { sb.getParent().requestDisallowInterceptTouchEvent(true); }
            public void onStopTrackingTouch(android.widget.SeekBar sb) { }
        };
        injX = new android.widget.SeekBar(this); injX.setMax(G7InputMap.GUEST_W - 1); injX.setProgress(G7InputMap.RESTART_X); injX.setOnSeekBarChangeListener(sl); root.addView(injX);
        injY = new android.widget.SeekBar(this); injY.setMax(G7InputMap.GUEST_H - 1); injY.setProgress(G7InputMap.RESTART_Y); injY.setOnSeekBarChangeListener(sl); root.addView(injY);
        sl.onProgressChanged(injX, 0, false);
        row = injRow(root);
        Button cb = new Button(this); cb.setText("클릭 X,Y"); cb.setAllCaps(false); cb.setOnClickListener(v -> injAt(false)); row.addView(cb, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        Button db = new Button(this); db.setText("더블클릭 X,Y"); db.setAllCaps(false); db.setOnClickListener(v -> injAt(true)); row.addView(db, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        add(root, "프리셋은 이 화면 하나에만 맞습니다: macOS 15.6.1 'Choose Startup Disk' 창, PVG 표면 1920x1080(g7_frame_pvg_surface_last_t143s). Macintosh HD 아이콘 중심 960,397 / Restart 버튼 중심 1190,550. Restart는 HD를 선택하기 전에는 회색입니다. 다른 창·버전·해상도에서는 위치가 달라집니다.", 11);
        row = injRow(root);
        Button hd = new Button(this); hd.setText("Macintosh HD 클릭 (960,397)"); hd.setAllCaps(false); hd.setOnClickListener(v -> injSend("Macintosh HD", G7InputMap.click(G7InputMap.HD_X, G7InputMap.HD_Y), true)); row.addView(hd, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        Button rs = new Button(this); rs.setText("Restart 클릭 (1190,550)"); rs.setAllCaps(false); rs.setOnClickListener(v -> injSend("Restart", G7InputMap.click(G7InputMap.RESTART_X, G7InputMap.RESTART_Y), true)); row.addView(rs, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        injPreviewClick = new CheckBox(this); injPreviewClick.setText("위 미리보기 이미지를 탭하면 그 게스트 위치를 클릭(끄면 좌표만 표시)"); injPreviewClick.setChecked(true); root.addView(injPreviewClick);
        injPreviewMoveOnly = new CheckBox(this); injPreviewMoveOnly.setText("미리보기는 클릭 없이 포인터 이동만(손가락/마우스를 따라 이동)"); root.addView(injPreviewMoveOnly);
        injKeys = new CheckBox(this); injKeys.setText("하드웨어 키보드/D-pad 전달: 방향키, Enter, Tab, Space, Esc, Backspace, Delete를 게스트로(복제본 부팅 실행 중일 때만)"); injKeys.setChecked(true); root.addView(injKeys);
        injPad = new CheckBox(this); injPad.setText("게임패드를 키보드/포인터로 전달(기본 꺼짐, 기억 안 함): 십자키·왼쪽 스틱=방향키, A·Start=Enter, B=Esc, X=Space, 오른쪽 스틱=포인터 이동, 오른쪽 스틱 누름=클릭. 게스트에는 게임패드가 생기지 않습니다(키보드와 포인터로만 보입니다)");
        injPad.setChecked(gamepad.enabled());
        injPad.setOnCheckedChangeListener((b, on) -> gamepadSend(gamepad.setEnabled(on), on ? null : "gamepad off, keys released"));
        root.addView(injPad);
        CheckBox injStrict = new CheckBox(this); injStrict.setText("엄격 클릭: 좌표 지정 클릭은 게스트 포인터 피드백으로 도달이 확인될 때만(좌표 없는 '현재 위치' 클릭은 해당 없음, 기본 꺼짐)"); root.addView(injStrict);
        injStrict.setOnCheckedChangeListener((strictBtn, on) -> { G7CloneBoot.Run r = G7CloneBoot.current(); if (r == null || r.finished()) { injNote("실행 중인 복제본 부팅이 없습니다(엄격 클릭 설정은 실행 중에만 보냅니다)."); return; } String why = r.sendInject(G7InputMap.strict(on)); injNote(why == null ? "엄격 클릭 " + (on ? "켬" : "끔") + " 명령을 러너 입력에 썼습니다(적용 여부는 입력 로그의 'strict click mode' 줄로 확인)." : "엄격 클릭 보내기 실패: " + why); });
        injCoord = new TextView(this); injCoord.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12); injCoord.setText("미리보기 터치: 아직 없음"); root.addView(injCoord);
        cbImage.setScaleType(ImageView.ScaleType.FIT_CENTER);
        cbImage.setOnTouchListener((v, e) -> {
            v.getParent().requestDisallowInterceptTouchEvent(true);
            int act = e.getActionMasked();
            if (act != android.view.MotionEvent.ACTION_DOWN && act != android.view.MotionEvent.ACTION_UP && act != android.view.MotionEvent.ACTION_MOVE) return true;
            // the shown picture IS the guest picture at its own size (the runner's file): its pixel size is both the aspect ratio of what is drawn and the coordinate space; the view's size is read now, so a rotation is covered
            int gw = cbShownW > 0 ? cbShownW : G7InputMap.GUEST_W, gh = cbShownH > 0 ? cbShownH : G7InputMap.GUEST_H;
            int[] g = cbShownW <= 0 ? null : G7InputMap.previewToGuest(e.getX(), e.getY(), v.getWidth(), v.getHeight(), gw, gh, gw, gh);
            injCoord.setText(String.format(java.util.Locale.US, "미리보기 터치 (%.0f,%.0f) 뷰 %dx%d -> 게스트 %s (그림 %dx%d)", e.getX(), e.getY(), v.getWidth(), v.getHeight(), g == null ? "없음(여백)" : g[0] + "," + g[1], gw, gh));
            if (g != null && injPreviewMoveOnly.isChecked()) injPreviewMove(g, gw, gh, act == android.view.MotionEvent.ACTION_UP || act == android.view.MotionEvent.ACTION_DOWN);
            else if (act == android.view.MotionEvent.ACTION_UP && g != null && injPreviewClick.isChecked()) injSend("미리보기 탭", G7InputMap.click(g[0], g[1]), gw, gh);
            return true;
        });
        cbImage.setOnGenericMotionListener((v, e) -> {   // an external mouse / DeX pointer hovering over the preview: the guest pointer follows it, no click
            if (e.getActionMasked() != android.view.MotionEvent.ACTION_HOVER_MOVE || cbShownW <= 0) return false;
            int[] g = G7InputMap.previewToGuest(e.getX(), e.getY(), v.getWidth(), v.getHeight(), cbShownW, cbShownH, cbShownW, cbShownH);
            if (g != null) injPreviewMove(g, cbShownW, cbShownH, false);
            return true;
        });
        injOut = new TextView(this); injOut.setTextSize(TypedValue.COMPLEX_UNIT_SP, 10); injOut.setTypeface(android.graphics.Typeface.MONOSPACE); injOut.setFocusable(false); injOut.setText("입력 로그: 없음");
        ScrollView sv = new ScrollView(this); sv.addView(injOut); sv.setFocusable(false); sv.setDescendantFocusability(android.view.ViewGroup.FOCUS_BLOCK_DESCENDANTS);
        sv.setOnTouchListener((v, e) -> { v.getParent().requestDisallowInterceptTouchEvent(true); return false; });
        root.addView(sv, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, (int) (getResources().getDisplayMetrics().density * 110)));
        injTick();
    }

    private void injTick() {
        G7CloneBoot.Run r = G7CloneBoot.current();
        if (r != null && injOut != null) { String t = r.injectTail(); if (!t.isEmpty() && !t.equals(injShown)) { injShown = t; injOut.setText(t); } }
        if (r != null && r.injectRejected != null && !r.injectRejected.equals(injRejShown)) { injRejShown = r.injectRejected; injNote("입력 거부됨(게스트에 전달되지 않음, 이번 실행 누적 " + r.injectRejectedCount + "건): " + injRejShown); }
        cbImage.postDelayed(this::injTick, 500);
    }
    private String injShown = "", injRejShown = "";

    /** Move-only: at most one command per 120 ms and only when the guest point changed by 3+ pixels (the runner's queue is 16 deep); force = always send (finger down / up). */
    private void injPreviewMove(int[] g, int gw, int gh, boolean force) {
        long now = android.os.SystemClock.uptimeMillis();
        if (!force && (now - injHoverMs < 120 || (Math.abs(g[0] - injHoverX) < 3 && Math.abs(g[1] - injHoverY) < 3))) return;
        injHoverMs = now; injHoverX = g[0]; injHoverY = g[1];
        injSend("미리보기 이동", G7InputMap.move(g[0], g[1]), gw, gh);
    }

    /** Keyboard path: a hardware keyboard / D-pad / remote key that has a guest key name goes to the runner as "inject key NAME" (down+up pair made by the runner); everything else stays with Android. */
    /** Gamepad (option B, opt-in): an Android gamepad drives the guest's existing keyboard and pointer; the guest has no gamepad. Off by default, not remembered; see G7GamepadMap. */
    private final G7GamepadMap gamepad = new G7GamepadMap(G7InputMap.GUEST_W, G7InputMap.GUEST_H);
    private CheckBox injPad;
    private void gamepadSend(java.util.List<String> lines, String note) {
        if (lines.isEmpty()) return;
        G7CloneBoot.Run r = G7CloneBoot.current();
        if (r == null || r.finished()) return;
        String why = null;
        for (String l : lines) { String w = r.sendInject(l); if (w != null) why = w; }
        if (note != null) r.injectNote("app: " + note + (why == null ? "" : " FAILED: " + why));
    }
    /** Joystick motion events (sticks and the D-pad hat). Returns true when the event was a gamepad one and the option is on. */
    boolean gamepadMotion(android.view.MotionEvent e) {
        if (!gamepad.enabled() || (e.getSource() & android.view.InputDevice.SOURCE_JOYSTICK) != android.view.InputDevice.SOURCE_JOYSTICK || e.getAction() != android.view.MotionEvent.ACTION_MOVE) return false;
        G7CloneBoot.Run r = G7CloneBoot.current();
        if (r == null || r.finished()) return false;
        float rx = e.getAxisValue(android.view.MotionEvent.AXIS_Z), ry = e.getAxisValue(android.view.MotionEvent.AXIS_RZ);   // most pads report the right stick as Z / RZ ...
        if (rx == 0f && ry == 0f) { rx = e.getAxisValue(android.view.MotionEvent.AXIS_RX); ry = e.getAxisValue(android.view.MotionEvent.AXIS_RY); }   // ... some as RX / RY
        gamepadSend(gamepad.axes(e.getAxisValue(android.view.MotionEvent.AXIS_X), e.getAxisValue(android.view.MotionEvent.AXIS_Y), e.getAxisValue(android.view.MotionEvent.AXIS_HAT_X), e.getAxisValue(android.view.MotionEvent.AXIS_HAT_Y), rx, ry, android.os.SystemClock.uptimeMillis()), null);
        return true;
    }
    @Override public boolean onGenericMotionEvent(android.view.MotionEvent e) { return gamepadMotion(e) || super.onGenericMotionEvent(e); }

    @Override public boolean dispatchKeyEvent(android.view.KeyEvent e) {
        if (gamepad.enabled() && (e.getSource() & android.view.InputDevice.SOURCE_GAMEPAD) == android.view.InputDevice.SOURCE_GAMEPAD && G7GamepadMap.handlesKey(e.getKeyCode())) {
            G7CloneBoot.Run gr = G7CloneBoot.current();
            if (gr != null && !gr.finished()) {
                if (e.getAction() == android.view.KeyEvent.ACTION_DOWN && e.getRepeatCount() == 0) gamepadSend(gamepad.key(e.getKeyCode(), true), null);
                else if (e.getAction() == android.view.KeyEvent.ACTION_UP) gamepadSend(gamepad.key(e.getKeyCode(), false), null);
                return true;
            }
        }
        String name = G7InputMap.holdNameForAndroid(e.getKeyCode());
        G7CloneBoot.Run r = G7CloneBoot.current();
        if (name == null || injKeys == null || !injKeys.isChecked() || r == null || r.finished()) return super.dispatchKeyEvent(e);
        // real down / up: the key stays down in the guest while it is held (the guest repeats it itself); Android's own repeats are not forwarded; modifiers are keys too
        if (e.getAction() == android.view.KeyEvent.ACTION_DOWN && e.getRepeatCount() == 0) {
            String why = r.sendInject(G7InputMap.keyDown(name));
            if (why == null) heldKeys.down(name);
            injNote(why == null ? "키 " + name + " 누름을 러너 입력에 썼습니다(전달 확인 아님)" : "키 보내기 실패: " + why);
        } else if (e.getAction() == android.view.KeyEvent.ACTION_UP) {
            String why = r.sendInject(G7InputMap.keyUp(name));
            heldKeys.up(name);
            if (why != null) injNote("키 떼기 실패: " + why);
        }
        return true;   // DOWN and UP both swallowed so the page does not also scroll / change focus
    }

    private void injAt(boolean dbl) {
        int x = injX.getProgress(), y = injY.getProgress();
        if (x < 0 || y < 0 || x >= G7InputMap.GUEST_W || y >= G7InputMap.GUEST_H) { injNote("범위 밖입니다(0-1919, 0-1079)."); return; }
        injSend(dbl ? "더블클릭 " + x + "," + y : "클릭 " + x + "," + y, dbl ? G7InputMap.dclick(x, y) : G7InputMap.click(x, y), true);
    }

    /** One button press: the app's own step goes into the trail first, then the runner's lines follow. sizeFirst: tell the runner the picture size the coordinates are in (1920x1080, the size the presets were measured at). */
    private void injSend(String label, String cmd, boolean sizeFirst) { injSend(label, cmd, sizeFirst ? G7InputMap.GUEST_W : 0, sizeFirst ? G7InputMap.GUEST_H : 0); }
    /** dw x dh: the picture size the coordinates are in (0: do not send a size). The preview tap passes the shown picture's own size. */
    private void injSend(String label, String cmd, int dw, int dh) {
        G7CloneBoot.Run r = G7CloneBoot.current();
        if (r == null || r.finished()) { injNote("실행 중인 복제본 부팅이 없습니다."); return; }
        r.injectNote("app: button '" + label + "' pressed");
        if (dw > 0 && dh > 0) { String dl = dispMemo.lineIfChanged(r, dw, dh); if (dl != null) { String w = r.sendInject(dl); if (w != null) { dispMemo.forget(); injNote("입력 보내기 실패: " + w); return; } } }
        String why = r.sendInject(cmd);
        injNote(why == null ? "러너 입력에 썼습니다(전달 확인 아님): " + cmd + " (거부되면 REJECTED가 표시됩니다. 아래 입력 로그에서 단계를 확인하세요)" : "입력 보내기 실패: " + why);
    }

    /** Input feedback goes to the page's status line and also to the fixed dock (the page may be scrolled far away from the status line). */
    private void injNote(String m) { status.setText(m); if (injMsg != null) injMsg.setText(m); }

    private TextView add(LinearLayout root, String s, int sp) {
        TextView t = new TextView(this);
        t.setText(s);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        t.setPadding(0, 0, 0, 24);
        root.addView(t);
        return t;
    }

    private static String mark(boolean ok) { return ok ? "✔ " : "✖ "; }

    /** The step card: what is ready (the same file checks as the preflight text) and, while or after a restore ran, the steps the RUNNER reported with the current step's own percent and the total elapsed time. No overall percent exists and none is made up. Only changed text is set (no flicker). */
    private void refreshSteps() {
        if (stepsText == null) return;
        if (!stepsBusy.compareAndSet(false, true)) { stepsAgain = true; return; }   // one check at a time; a request that arrives meanwhile is repeated once
        bg.execute(() -> {
            G7ExecLauncher.Preflight pf = null; G7UiPolicy.PairAction pa = G7UiPolicy.PairAction.NONE; String us = "";
            try {
                pf = G7ExecLauncher.preflight(nativeDirRef, extDirRef, privDir);
                boolean have = false; for (String n : G7Isolation.NAMES) if (new File(privDir, n).exists()) have = true;
                pa = G7UiPolicy.pairAction(have, G7Storage.stateOf(new File(privDir, "g7_state.txt")), G7Isolation.pending(privDir));
                us = G7Storage.currentPairUsage(privDir, SIZER);
                cloneCountCache = G7CloneBoot.listValid(privDir).size(); cowCountCache = G7CowClone.listValid(privDir).size();
                try { File cp = privDir.getCanonicalFile(); originValidCache = pa == G7UiPolicy.PairAction.KEEP_DONE && G7Clone.validateOriginal(cp, G7ProbeLauncher.readEcid(cp)) == null; } catch (IOException | RuntimeException e) { originValidCache = false; }
            } catch (RuntimeException e) { /* the card keeps its last content */ }
            final G7ExecLauncher.Preflight pf2 = pf; final G7UiPolicy.PairAction pa2 = pa; final String us2 = us;
            runOnUiThread(() -> {
                stepsBusy.set(false);
                if (isFinishing() || isDestroyed()) return;
                if (pf2 != null) { pfCache = pf2; pairCache = pa2; usageCache = us2; applySteps(pf2); updateIsoMain(); }
                if (stepsAgain) { stepsAgain = false; refreshSteps(); }
            });
        });
    }

    /** The main-screen isolation button: shown whenever an install pair (or an unfinished isolation) is in the way of a new restore. The same G7Isolation code and the same gates as the button under the details; a confirmation dialog stays. */
    /** The restore screen replaces the settings screen while a run is live (and after it until the person leaves it); everything else stays in the settings screen, including the past process exit records (the details log). */
    private void updateRunScreen() {
        if (runScreen == null) return;
        G7ExecLauncher.Run r = G7ExecLauncher.current();
        boolean live = r != null && !r.finished();
        boolean okDone = r != null && r.finished() && r.exitCode() == 0 && "done".equals(G7Storage.stateOf(new File(privDir, "g7_state.txt")));
        boolean show = runScreenWanted && r != null && r.progress.started();
        runScreen.setVisibility(show ? View.VISIBLE : View.GONE); svMain.setVisibility(show ? View.GONE : View.VISIBLE); cbtn.setVisibility(show ? View.GONE : View.VISIBLE);   // the fixed boot button belongs to the settings screen, not to the restore progress screen
        if (!show) return;
        java.util.List<String> lines = r.progress.stageLines(okDone, false);
        StringBuilder b = new StringBuilder();
        for (String l : lines) {
            if (l.startsWith("OK|")) b.append("✔ ").append(l.substring(3)).append('\n');
            else if (l.startsWith("RUN|")) b.append("▶ ").append(l.substring(4)).append('\n');
            else if (l.startsWith("WAIT|")) b.append("· ").append(l.substring(5)).append('\n');
            else b.append(l).append('\n');
        }
        String fr = r.progress.failure();
        if (!live && !okDone) b.append("\n✖ ").append(fr.isEmpty() ? "복원이 끝나지 않았습니다(종료 코드 " + r.exitCode() + ")" : fr).append('\n');
        b.append('\n').append(G7Progress.overall(lines)).append("\n경과 ").append(r.progress.elapsed(System.currentTimeMillis()));
        String t = b.toString(); if (!t.equals(runShown)) { runShown = t; runStages.setText(t); }
        runTitle.setText(okDone ? "macOS 15.6.1 설치 완료" : live ? "macOS 15.6.1 설치 중" : "macOS 15.6.1 설치 중단");
        int pc = r.progress.currentPct();
        if (!live || pc < 0) { runBar.setIndeterminate(live && pc < 0); if (!live) runBar.setProgress(okDone ? 100 : 0); } else { runBar.setIndeterminate(false); runBar.setProgress(pc); }
    }

    private void updateIsoMain() {
        if (isoMain == null) return;
        G7UiPolicy.PairAction a = pairCache; G7ExecLauncher.Run r = G7ExecLauncher.current(); boolean live = r != null && !r.finished();
        boolean show = !live && a != G7UiPolicy.PairAction.NONE;
        isoMain.setVisibility(show ? View.VISIBLE : View.GONE);
        if (show) isoMain.setText(a == G7UiPolicy.PairAction.RECOVER_FIRST ? "끝나지 않은 격리 복구" : a == G7UiPolicy.PairAction.OFFER_ISOLATE ? "끝나지 않은 설치 쌍 격리하고 새로 시작 준비" : "기존 설치 쌍 격리(보관)");
    }

    /** status = head + the preflight text; the file checks run on the worker thread. */
    private void statusWithPreflight(final String head) {
        if (!head.isEmpty()) status.setText(head);
        bg.execute(() -> {
            final String t = G7ExecLauncher.preflight(nativeDirRef, extDirRef, privDir).text;
            runOnUiThread(() -> { if (!isFinishing() && !isDestroyed()) status.setText(head.isEmpty() ? t : head + "\n\n" + t); });
        });
    }

    private void applySteps(G7ExecLauncher.Preflight pf) {
        G7ExecLauncher.Run r = G7ExecLauncher.current();
        long now = System.currentTimeMillis();
        StringBuilder b = new StringBuilder("macOS Sequoia 15.6.1 (24G90)\n");
        b.append(mark(pf.ipsw)).append("IPSW ").append(pf.ipsw ? "준비됨" : "없음").append('\n');
        b.append(mark(pf.rom)).append("ROM ").append(pf.rom ? "준비됨" : "없음").append('\n');
        b.append(mark(pf.ecid)).append("VM 고유 ECID ").append(pf.ecid ? "준비됨" : "없음").append('\n');
        b.append(pf.pending ? "✖ 설치 디스크·AUX: 끝나지 않은 격리가 있음(자세히 보기에서 복구)\n" : pf.clean ? "✔ 설치 디스크·AUX: 새로 만들 수 있음\n" : "• 설치 디스크·AUX: 이미 있음(자동 재개·덮어쓰기 없음)\n");
        if (!(pf.ipsw && pf.rom && pf.ecid)) b.append("※ 없는 항목은 아래 '설치 파일 준비' 버튼으로 이 화면에서 준비합니다.\n");
        boolean live = r != null && !r.finished();
        if (r != null && r.progress.started()) {
            b.append("\n복원 진행").append(live ? "" : " (마지막 실행, 끝남)").append('\n');
            java.util.List<String> rows = r.progress.rows(now);
            boolean failed = !live && r.exitCode() != 0;
            if (rows.isEmpty()) b.append(failed ? "✖ 단계 보고 없이 끝남\n" : "▶ 복원 도구의 단계 보고를 기다리는 중\n");
            for (String row : rows) {
                int k = row.indexOf('|'); String label = row.substring(0, k), st = row.substring(k + 1);
                if (st.startsWith("done:")) b.append("✔ ").append(label).append("  ").append(st.substring(5)).append('\n');
                else { int pc = Integer.parseInt(st.substring(4)); b.append(live ? "▶ " : failed ? "✖ 중단됨: " : "• 마지막 단계: ").append(label).append(pc >= 0 ? " " + pc + "%" : "").append('\n'); String xt = r.progress.transferText(); if (!xt.isEmpty() && label.startsWith("이미지 전송")) b.append("    ").append(xt).append('\n'); }
            }
            String fr = r.progress.failure();
            if (!fr.isEmpty()) b.append("✖ ").append(fr).append("\n설치 상태: 실패(디스크·AUX는 in_progress로 보존됨). 이어받기는 지원하지 않으며, 복구에서 격리한 뒤 처음부터 다시 시작해야 합니다.\n");
            b.append("전체 경과 ").append(r.progress.elapsed(now)).append("\n※ 퍼센트는 현재 단계 기준입니다(전체 진행률은 제공되지 않음).");
        }
        boolean missing = !(pf.ipsw && pf.rom && pf.ecid);
        int pv = !prepRunning && !live ? View.VISIBLE : View.GONE;   // always shown (state and connection choice); only hidden while a preparation or a run is going
        if (prepBtn.getVisibility() != pv) prepBtn.setVisibility(pv);
        String pt = missing ? "macOS 설치 파일 다운로드" : "설치 파일 상태 · 다운로드 설정 (모두 준비됨)";
        if (!pt.contentEquals(prepBtn.getText())) prepBtn.setText(pt);
        int bv = !live && !prepRunning && pairCache == G7UiPolicy.PairAction.KEEP_DONE ? View.VISIBLE : View.GONE;   // step 4 only for a finished install pair
        if (autoBootBtn.getVisibility() != bv) autoBootBtn.setVisibility(bv);
        // availability by state: creating a clone / running the original needs a finished install pair; running a clone needs a valid one (an existing valid clone stays runnable)
        boolean idle = !live && !prepRunning && !G7CloneBoot.hasLive() && !G7CloneProgress.current().running;
        boolean doneOrig = pairCache == G7UiPolicy.PairAction.KEEP_DONE;
        int nClones = cloneCountCache, nCow = cowCountCache;
        cloneBtn.setEnabled(idle && doneOrig); cowMakeBtn.setEnabled(idle && (doneOrig || nClones > 0)); cloneFromBtn.setEnabled(idle && nClones > 0); diagCloneBtn.setEnabled(idle && nClones > 0);
        cbtn.setEnabled(idle && (nClones > 0 || nCow > 0)); directBtn.setEnabled(idle && doneOrig); recExpBtn.setEnabled(idle && nCow > 0);
        String hint = doneOrig ? "" : (nClones > 0 || nCow > 0) ? "설치가 끝난 원본이 없어 새 복제본 만들기와 원본 실행은 사용할 수 없습니다. 기존 복제본은 실행할 수 있습니다." : "macOS 설치가 끝나야 복제본을 만들거나 실행할 수 있습니다.";
        if (!hint.contentEquals(cloneHint.getText())) { cloneHint.setText(hint); cloneHint.setVisibility(hint.isEmpty() ? View.GONE : View.VISIBLE); }
        if (!live && originValidCache) b.append("\n유효한 설치 원본이 있어 G7 실제 복원을 건너뛸 수 있습니다");
        if (!live && G7Clone.hasDirectBootMarker(privDir)) b.append("\n원본을 직접 실행한 기록이 있습니다 (원본이 변경되었을 수 있음). 시험은 복제본 사용을 권장합니다");
        String t = b.toString();
        if (!t.equals(stepsShown)) { stepsShown = t; stepsText.setText(t); }
        updateRunScreen();
        int vis = live && r.progress.hasStep() ? View.VISIBLE : View.GONE;
        if (stepBar.getVisibility() != vis) stepBar.setVisibility(vis);
        if (vis == View.VISIBLE) {
            int pc = r.progress.currentPct();
            if (pc < 0) { if (!stepBar.isIndeterminate()) stepBar.setIndeterminate(true); }
            else { if (stepBar.isIndeterminate()) stepBar.setIndeterminate(false); if (stepBar.getProgress() != pc) stepBar.setProgress(pc); }
        }
    }

    /** The preparation of what a new device lacks (ECID, ROM, IPSW) from this screen: the same code as the developer app (VmEcid, RomPrep, IpswDownload); nothing that exists is replaced or re-downloaded. */
    /** Speed and time left from the bytes received so far (smoothed); the first reading has no speed yet. */
    private static final class Meter {
        long t = -1, b = -1; double ema = 0; final long start;
        Meter(long startBytes) { start = startBytes; }
        String line(long dn, long total) {
            long now = System.currentTimeMillis();
            if (t >= 0 && now > t && dn >= b) { double inst = (dn - b) / ((now - t) / 1000.0); ema = ema == 0 ? inst : 0.8 * ema + 0.2 * inst; }
            t = now; b = dn;
            String sp = ema > 1 ? String.format(java.util.Locale.US, "%.1f MiB/s", ema / 1048576.0) : "계산 중";
            String eta = ema > 1 && total > dn ? hmsText((total - dn) / ema) : "계산 중";
            return String.format(java.util.Locale.US, "%.2f / %.2f GiB (%.1f%%)\n속도 %s · 남은 시간 %s", dn / 1073741824.0, total / 1073741824.0, 100.0 * dn / Math.max(1, total), sp, eta);
        }
    }
    private static String hmsText(double sec) { long s = (long) sec; return s >= 3600 ? (s / 3600) + "시간 " + (s % 3600 / 60) + "분" : s >= 60 ? (s / 60) + "분 " + (s % 60) + "초" : s + "초"; }

    /** Integrity check of the finished IPSW (no network, nothing is changed) or a re-download into a scratch folder that replaces the old file only after the new one is verified. */
    private void runIpswJob(final boolean redownload) {
        if (prepRunning) return;
        final File exe = new File(nativeDirRef, "libipswdl.so");
        if (!exe.exists()) { status.setText("libipswdl.so가 이 APK에 없습니다."); return; }
        final G7ExecLauncher.Preflight pf0 = pfCache;
        if (pf0 != null && pf0.pending) { status.setText("격리 작업이 끝나지 않은 상태라 IPSW 작업을 하지 않았습니다. 복구를 먼저 끝내세요."); return; }   // NOT !clean: a restored install pair is the normal case here
        final long need = 16814137790L + 1073741824L;
        final String lowWarn = redownload ? G7Storage.lowSpaceWarning(need, privDir.getUsableSpace()) : null;
        if (lowWarn != null) { status.setText(lowWarn + " 기존 파일은 그대로입니다."); return; }
        prepRunning = true; prepCancel = false;
        prepBtn.setVisibility(View.GONE); prepText.setVisibility(View.VISIBLE); prepStop.setVisibility(View.VISIBLE); prepStop.setEnabled(false);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        final File vmDir = privDir; final int par = ipswParallel();
        new Thread(() -> {
            final File workDir = redownload ? new File(vmDir, "ipsw_redl") : vmDir;
            final IpswDownload d = new IpswDownload(exe, workDir); d.setParallel(par); d.setRecvBuffer(ipswRecvBuf()); d.setKeepAlive(ipswKeepAlive()); d.setLog(getFilesDir(), ipswLogCtx()); prepDl = d;
            runOnUiThread(() -> prepStop.setEnabled(true));
            final String head = redownload ? "IPSW 다시 받는 중 (새 폴더, 기존 파일은 검증 끝난 뒤에만 교체)\n" : "IPSW 무결성 검사 중 (SHA-256 계산, 네트워크 없음, 아무것도 바꾸지 않음)\n";
            prepShow(head);
            final Meter mt = new Meter(0); final long[] lastUi = {0};
            IpswDownload.Result r = d.run(0, new IpswDownload.Listener() {
                @Override public void onProgress(long dn, long total) {
                    long now = System.currentTimeMillis(); if (now - lastUi[0] < 1000 || total <= 0) return; lastUi[0] = now;
                    prepShow(head + mt.line(dn, total));
                }
                @Override public void onLine(String line) { }
            });
            prepDl = null;
            String res;
            if (redownload && r.code == 0) {
                String why = G7IpswReplace.replace(new File(workDir, G7ExecLauncher.IPSW_NAME), new File(vmDir, G7ExecLauncher.IPSW_NAME), 16814137790L);
                res = why == null ? "✔ 새 IPSW를 받아 SHA-256을 확인하고 기존 파일을 바꿨습니다." : "✖ " + why;
            } else if (r.code == 0) res = "✔ IPSW 무결성 검사 통과(SHA-256 일치). 아무것도 바꾸지 않았습니다.";
            else if (r.code == 6) res = "✖ IPSW의 SHA-256이 기대값과 다릅니다(손상 가능). 아무것도 지우거나 바꾸지 않았습니다. 필요하면 '다시 받기'를 쓰세요.";
            else if (r.code == 8) res = redownload ? "• 중단했습니다. 받은 부분은 새 폴더에 남아 있고, 다시 받기를 누르면 이어받습니다. 기존 IPSW는 그대로입니다." : "• 검사를 중단했습니다. 아무것도 바꾸지 않았습니다.";
            else res = "✖ 코드 " + r.code + ": " + r.text + (redownload ? "\n기존 IPSW는 그대로입니다." : "");
            final String result = res;
            prepRunning = false;
            runOnUiThread(() -> {
                getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                prepStop.setVisibility(View.GONE); prepText.setText(result); prepShown = result; stepsShown = ""; refreshSteps(); refreshIpswLog();
            });
        }, "g7-ipsw").start();
    }

    private static final int[] IPSW_CONN = {1, 2, 4, 8};
    /** DL-001 comparison switch (default OFF = as before): the program's receive read-ahead buffer for the next IPSW download. Stored in the same preferences as the connection count. */
    /** DL-001 comparison switch (default OFF = as before): reuse the TLS connection between the segment requests of a worker, for the next IPSW download. */
    private boolean ipswKeepAlive() { return getSharedPreferences(OPTS_PREFS, MODE_PRIVATE).getBoolean("ipsw_keepalive", false); }
    private boolean ipswRecvBuf() { return getSharedPreferences(OPTS_PREFS, MODE_PRIVATE).getBoolean("ipsw_recv_buf", false); }
    private int ipswParallel() { int v = getSharedPreferences(OPTS_PREFS, MODE_PRIVATE).getInt("ipsw_parallel", 4); for (int c : IPSW_CONN) if (c == v) return v; return 4; }

    private void confirmPrep() {
        if (prepRunning) return;
        final G7ExecLauncher.Preflight pf = pfCache;   // the last background check (never computed on the screen thread)
        if (pf == null) { status.setText("파일 상태를 아직 확인하는 중입니다. 잠시 뒤 다시 누르세요."); refreshSteps(); return; }
        final boolean missing = !(pf.ipsw && pf.rom && pf.ecid);
        File ipf = new File(privDir, G7ExecLauncher.IPSW_NAME);
        StringBuilder m = new StringBuilder(missing ? "지금 없는 항목만 준비합니다. 이미 있는 파일은 다시 받거나 바꾸지 않습니다.\n\n" : "필요한 설치 파일이 모두 준비돼 있습니다. 이 창에서는 아무것도 받거나 바꾸지 않습니다. 복원 완료 디스크와 AUX도 건드리지 않습니다.\n\n");
        m.append(pf.ecid ? "• ECID: 이미 있음\n" : "• ECID: 이 기기에서 무작위로 만들어 vm_ecid.txt에 저장합니다(네트워크 없음, DFU 시험 불필요).\n");
        m.append(pf.rom ? "• ROM: 이미 있음\n" : "• ROM: Apple 서버(updates.cdn-apple.com)에서 859,848바이트 조각을 받아 풀고 크기·SHA-256을 확인합니다.\n");
        m.append(pf.ipsw ? "• IPSW: 이미 있음 (" + G7ExecLauncher.IPSW_NAME + (ipf.isFile() ? ", " + G7Storage.fmt(ipf.length()) : "") + ")\n" : "• IPSW: Apple 서버에서 약 15.7 GiB를 받습니다(이어받기 지원, 받은 뒤 SHA-256 확인). 와이파이를 권장하며, 앱을 앞에 두고 화면을 켜 두세요.\n");
        m.append("\n이 앱 저장소의 여유 공간: ").append(String.format(java.util.Locale.US, "%.1f GiB", privDir.getUsableSpace() / 1073741824.0));
        final android.widget.Spinner connSp = new android.widget.Spinner(this);
        final String[] cl = new String[IPSW_CONN.length]; for (int i = 0; i < cl.length; i++) cl[i] = IPSW_CONN[i] + "개 연결" + (IPSW_CONN[i] == 4 ? " (기본)" : "");
        connSp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, cl));
        { int cur = ipswParallel(); for (int i = 0; i < IPSW_CONN.length; i++) if (IPSW_CONN[i] == cur) connSp.setSelection(i); }
        final CheckBox ok = new CheckBox(this); ok.setText("위 내용(Apple 서버에서 받기 포함)에 동의합니다."); ok.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        LinearLayout box = new LinearLayout(this); box.setOrientation(LinearLayout.VERTICAL); int pd = (int) (16 * getResources().getDisplayMetrics().density); box.setPadding(pd, pd, pd, 0);
        TextView mt = new TextView(this); mt.setText(m.toString()); mt.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14); box.addView(mt);
        box.addView(labelRow("IPSW 다운로드 연결 수(다음 다운로드부터 적용, 저장됨)", connSp));
        final CheckBox rbuf = new CheckBox(this); rbuf.setText("수신 버퍼 사용 (성능 비교용, 기본 꺼짐, 다음 다운로드부터 적용)"); rbuf.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14); rbuf.setChecked(ipswRecvBuf()); box.addView(rbuf);
        final CheckBox kal = new CheckBox(this); kal.setText("연결 재사용 (성능 비교용, 기본 꺼짐, 다음 다운로드부터 적용)"); kal.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14); kal.setChecked(ipswKeepAlive()); box.addView(kal);
        if (missing) box.addView(ok);
        final AlertDialog[] dref = new AlertDialog[1];
        if (!pf.ipsw) {   // DL-002: the IPSW is missing but the person may already have it on the phone: copy it in (SHA-256 is computed while copying; installed only if it is the expected file)
            Button imp = new Button(this); imp.setAllCaps(false); imp.setText("이미 있는 IPSW 가져오기 (파일 선택, 복사하며 SHA-256 확인)");
            imp.setOnClickListener(v -> { dref[0].dismiss(); pickIpswToImport(); });
            box.addView(imp);
        }
        if (pf.ipsw) {   // the IPSW exists: check it or fetch a fresh copy (the old file is replaced only after the new one is verified)
            Button chk = new Button(this); chk.setAllCaps(false); chk.setText("IPSW 무결성 검사 (네트워크 없음)"); chk.setOnClickListener(v -> { dref[0].dismiss(); runIpswJob(false); });
            Button redl = new Button(this); redl.setAllCaps(false); redl.setText("IPSW 다시 받기 (새 폴더에 받아 검증 후 교체)"); redl.setOnClickListener(v -> { dref[0].dismiss(); confirmRedownload(); });
            box.addView(chk); box.addView(redl);
        }
        final AlertDialog dlg = new AlertDialog.Builder(this).setTitle(missing ? "설치 파일 준비" : "설치 파일 상태").setView(box).setNegativeButton(missing ? "취소" : "닫기", null).setPositiveButton(missing ? "준비 시작" : "확인", null).create();
        dref[0] = dlg;
        dlg.setOnDismissListener(x -> getSharedPreferences(OPTS_PREFS, MODE_PRIVATE).edit().putInt("ipsw_parallel", IPSW_CONN[Math.max(0, Math.min(IPSW_CONN.length - 1, connSp.getSelectedItemPosition()))]).putBoolean("ipsw_recv_buf", rbuf.isChecked()).putBoolean("ipsw_keepalive", kal.isChecked()).apply());
        dlg.setOnShowListener(x -> dlg.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            if (!missing) { dlg.dismiss(); return; }   // nothing to prepare: information only
            if (!ok.isChecked()) { Toast.makeText(this, "동의에 체크해야 시작합니다.", Toast.LENGTH_SHORT).show(); return; }
            dlg.dismiss(); runPrep(!pf.ecid, !pf.rom, !pf.ipsw);
        }));
        dlg.show();
    }

    /** DL-002: lets the person choose an IPSW file they already have (the system file picker; nothing is read until they choose). */
    private void pickIpswToImport() {
        if (prepRunning) return;
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT); i.addCategory(Intent.CATEGORY_OPENABLE); i.setType("*/*");
        try { startActivityForResult(i, REQ_IMPORT_IPSW); } catch (RuntimeException e) { status.setText("파일 선택 창을 열 수 없습니다: " + e.getClass().getSimpleName()); }
    }

    /** DL-002: the chosen document is opened here (the app holds the descriptor) and libipswdl.so, a separate process of this app, reads it through /proc/<this pid>/fd/<n> while it copies it
     *  to ipsw.import in the app folder and computes the SHA-256. Only a file of the expected size AND SHA-256 is renamed to the IPSW name; every failure or stop removes the copy and leaves
     *  an existing IPSW and any partial download exactly as they were. Needs the size of the folder's free space for a whole second copy (about 17.4 GiB). */
    private void runIpswImport(final Uri src) {
        if (prepRunning) return;
        final File exe = new File(nativeDirRef, "libipswdl.so");
        if (!exe.exists()) { status.setText("libipswdl.so가 이 APK에 없습니다."); return; }
        final G7ExecLauncher.Preflight pf0 = pfCache;
        if (pf0 != null && pf0.pending) { status.setText("격리 작업이 끝나지 않은 상태라 IPSW 가져오기를 하지 않았습니다. 복구를 먼저 끝내세요."); return; }
        final long expect = 16814137790L;
        long size = -1;
        try (android.database.Cursor c = getContentResolver().query(src, new String[] { android.provider.OpenableColumns.SIZE }, null, null, null)) {
            if (c != null && c.moveToFirst() && !c.isNull(0)) size = c.getLong(0);
        } catch (RuntimeException ignored) { }
        if (size >= 0 && size != expect) { status.setText("고른 파일의 크기가 " + size + "바이트입니다. 이 앱이 쓰는 IPSW는 " + expect + "바이트입니다. 다른 파일이라 복사하지 않았습니다."); return; }
        final String lowWarn = G7Storage.lowSpaceWarning(expect + 1073741824L, privDir.getUsableSpace());
        if (lowWarn != null) { status.setText(lowWarn + " 아무것도 복사하지 않았고 기존 파일은 그대로입니다."); return; }
        prepRunning = true; prepCancel = false;
        prepBtn.setVisibility(View.GONE); prepText.setVisibility(View.VISIBLE); prepStop.setVisibility(View.VISIBLE); prepStop.setEnabled(false);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        final File vmDir = privDir;
        new Thread(() -> {
            final IpswDownload d = new IpswDownload(exe, vmDir); d.setLog(getFilesDir(), ipswLogCtx()); prepDl = d;
            runOnUiThread(() -> prepStop.setEnabled(true));
            final String head = "IPSW 가져오는 중 (앱 저장소로 복사하며 SHA-256 계산, 네트워크 없음, 기존 파일·이어받기 파일은 건드리지 않음)\n";
            prepShow(head);
            final Meter mt = new Meter(0); final long[] lastUi = {0};
            IpswDownload.Result r;
            try (android.os.ParcelFileDescriptor pfd = getContentResolver().openFileDescriptor(src, "r")) {   // stays open until the program ends
                if (pfd == null) throw new IOException("openFileDescriptor returned null");
                r = d.importFrom("/proc/" + android.system.Os.getpid() + "/fd/" + pfd.getFd(), new IpswDownload.Listener() {
                    @Override public void onProgress(long dn, long total) {
                        long now = System.currentTimeMillis(); if (now - lastUi[0] < 1000 || total <= 0) return; lastUi[0] = now;
                        prepShow(head + mt.line(dn, total));
                    }
                    @Override public void onLine(String line) { }
                });
            } catch (IOException | RuntimeException e) { r = new IpswDownload.Result(); r.code = -1; r.text = "선택한 파일을 열 수 없습니다: " + e.getClass().getSimpleName(); }
            prepDl = null;
            String res;
            if (r.code == 0) res = "✔ IPSW를 복사하고 SHA-256을 확인해 설치했습니다.";
            else if (r.code == 6) res = "✖ 크기는 맞지만 SHA-256이 기대값과 다릅니다. 이 앱이 쓰는 IPSW가 아니거나 손상된 파일입니다. 설치하지 않았고 복사본은 지웠습니다.";
            else if (r.code == 8 || prepCancel) res = "• 가져오기를 중단했습니다. 복사본은 지웠고 기존 파일은 그대로입니다.";
            else if (r.code == 2 && r.text.contains("cannot open the source")) res = "✖ 프로그램이 선택한 파일을 직접 열지 못했습니다(" + r.text + "). 파일을 앱 전용 폴더에 옮긴 뒤 다시 시도하는 방법이 필요합니다. 아무것도 바꾸지 않았습니다.";
            else res = "✖ 코드 " + r.code + ": " + r.text + "\n기존 IPSW와 이어받기 파일은 그대로입니다.";
            final String result = res;
            prepRunning = false;
            runOnUiThread(() -> {
                getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                prepStop.setVisibility(View.GONE); prepText.setText(result); prepShown = result; stepsShown = ""; refreshSteps(); refreshIpswLog();
            });
        }, "g7-ipsw-import").start();
    }

    private void confirmRedownload() {
        final CheckBox ok = new CheckBox(this); ok.setText("Apple 서버에서 약 15.7 GiB를 다시 받는 것에 동의합니다."); ok.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        LinearLayout box = new LinearLayout(this); box.setOrientation(LinearLayout.VERTICAL); int pd = (int) (16 * getResources().getDisplayMetrics().density); box.setPadding(pd, pd, pd, 0);
        TextView mt = new TextView(this); mt.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        mt.setText("기존 IPSW는 지우지 않습니다. 앱 저장소의 새 폴더에 받고, 크기와 SHA-256이 맞을 때만 기존 파일을 바꿉니다. 실패하거나 중단하면 기존 파일이 그대로입니다(중단한 부분은 이어받습니다). 복원 완료 디스크·AUX·ROM·ECID·COW는 건드리지 않습니다.\n\n여유 공간 "
                + String.format(java.util.Locale.US, "%.1f GiB (필요 약 17.4 GiB)", privDir.getUsableSpace() / 1073741824.0) + "\n연결 수 " + ipswParallel() + "개");
        box.addView(mt); box.addView(ok);
        final AlertDialog dlg = new AlertDialog.Builder(this).setTitle("IPSW 다시 받기").setView(box).setNegativeButton("취소", null).setPositiveButton("받기 시작", null).create();
        dlg.setOnShowListener(x -> dlg.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            if (!ok.isChecked()) { Toast.makeText(this, "동의에 체크해야 시작합니다.", Toast.LENGTH_SHORT).show(); return; }
            dlg.dismiss(); runIpswJob(true);
        }));
        dlg.show();
    }

    // ---- IPSW download error log (IpswRunLog / IpswDownload.setLog): one g7_ipsw_dl_*.txt per run in the app's files directory, kept after any outcome, newest 5 ----

    /** One line about this device and build for the log's first lines (no secrets): model, SoC, SDK, ABI, app build, henge commit. */
    private String ipswLogCtx() {
        StringBuilder abi = new StringBuilder(); String[] abis = android.os.Build.SUPPORTED_ABIS; if (abis != null) for (String x : abis) { if (abi.length() > 0) abi.append(','); abi.append(x); }
        String soc = android.os.Build.VERSION.SDK_INT >= 31 ? android.os.Build.SOC_MANUFACTURER + " " + android.os.Build.SOC_MODEL : "-";
        return "model=" + android.os.Build.MANUFACTURER + " " + android.os.Build.MODEL + ", device=" + android.os.Build.DEVICE + ", board=" + android.os.Build.BOARD + ", hardware=" + android.os.Build.HARDWARE + ", soc=" + soc
                + ", sdk=" + android.os.Build.VERSION.SDK_INT + ", abi=" + abi + ", app=" + getPackageName() + " " + BuildConfig.G7_BUILD_KIND + " " + BuildConfig.VERSION_NAME + " (" + BuildConfig.VERSION_CODE + "), henge=" + G7ExecLauncher.HENGE_SHA;
    }

    /** Shows the failure box (cause, codes, resume yes/no, the two buttons) when the NEWEST IPSW log is a failure; hides it otherwise or while a download runs. Reads files off the screen thread. */
    private void refreshIpswLog() {
        if (ipswLogBox == null) return;
        final File dir = getFilesDir();
        new Thread(() -> {
            final File lf = IpswRunLog.newest(dir);
            final IpswRunLog.Summary s = lf == null ? null : IpswRunLog.summarize(lf);
            final boolean fail = s != null && IpswRunLog.isFailure(s);
            final String txt = fail ? "마지막 IPSW 다운로드가 끝까지 되지 않았습니다.\n" + IpswRunLog.describe(s) + "로그 파일: " + lf.getName() : "";
            runOnUiThread(() -> {
                ipswLogFile = fail ? lf : null; ipswLogText.setText(txt);
                ipswLogBox.setVisibility(fail && !prepRunning ? View.VISIBLE : View.GONE);
            });
        }, "g7-ipsw-log").start();
    }

    private void showIpswLog() {
        final File lf = ipswLogFile;
        if (lf == null) { status.setText("볼 IPSW 로그가 없습니다."); return; }
        new Thread(() -> {
            final String t = IpswRunLog.readForView(lf, 60000);
            runOnUiThread(() -> {
                TextView tv = new TextView(this); tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11); tv.setTypeface(android.graphics.Typeface.MONOSPACE); tv.setTextIsSelectable(true); tv.setText(t);
                tv.setPadding(24, 16, 24, 16);
                ScrollView sv = new ScrollView(this); sv.addView(tv);
                new AlertDialog.Builder(this).setTitle(lf.getName()).setView(sv).setPositiveButton("닫기", null).show();
            });
        }, "g7-ipsw-log-view").start();
    }

    /** Export through the same save window / share sheet as the other logs (chooseLogExport / openLogSave / startLogWrite, shareFile). Save: the newest log, or all kept IPSW logs as one ZIP when there are several. */
    private void exportIpswLog() {
        final File lf = ipswLogFile;
        if (lf == null) { status.setText("내보낼 IPSW 로그가 없습니다."); return; }
        new AlertDialog.Builder(this).setTitle("IPSW 오류 로그 내보내기")
                .setItems(new CharSequence[] { "파일로 저장 (ZIP 또는 TXT)", "다른 앱으로 공유 (이 로그 1개)" }, (d, which) -> {
                    if (which == 1) { try { shareFile(lf, "IPSW 오류 로그 공유"); } catch (RuntimeException e) { status.setText("공유 실패: " + e.getClass().getSimpleName()); } return; }
                    List<File> all = IpswRunLog.list(getFilesDir());
                    List<G7LogExport.Item> items = new ArrayList<>();
                    if (all.size() > 1) { for (File f : all) items.add(G7LogExport.snapshot(f)); openLogSave(items, true, G7LogExport.outName(lf, true), "IPSW 다운로드 로그 " + items.size() + "개"); }
                    else { items.add(G7LogExport.snapshot(lf)); chooseLogExport(items, "IPSW 다운로드 로그", false); }
                })
                .setNegativeButton("취소", null).show();
    }

    private void prepShow(final String t) {
        runOnUiThread(() -> { if (!t.equals(prepShown)) { prepShown = t; prepText.setText(t); } });
    }

    private volatile java.util.concurrent.atomic.AtomicBoolean prepRomCancel;   // set by the stop button while the ROM is prepared

    private void runPrep(final boolean needEcid, final boolean needRom, final boolean needIpsw) {
        if (prepRunning) return;
        prepRunning = true; prepCancel = false;
        prepBtn.setVisibility(View.GONE); prepText.setVisibility(View.VISIBLE); prepStop.setVisibility(View.VISIBLE); prepStop.setEnabled(false);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        final File vmDir = privDir, nativeDir = nativeDirRef, cacheDir = getCacheDir(), filesDir = getFilesDir();
        new Thread(() -> {
            final StringBuilder done = new StringBuilder();
            boolean fail = false;
            if (needEcid) {   // local only; an existing but unreadable file is reported and NEVER replaced
                VmEcid.Result er = VmEcid.loadOrCreate(vmDir);
                boolean good = er.status == VmEcid.Status.CREATED || er.status == VmEcid.Status.LOADED;
                done.append(good ? "✔ ECID 준비됨\n" : "✖ ECID: " + er.status + " — " + er.detail + "\n");
                fail = !good;
            }
            if (!fail && needRom) {
                prepShow(done + "▶ ROM 받는 중…");
                StringBuilder acc = new StringBuilder();
                final java.util.concurrent.atomic.AtomicBoolean romCancel = new java.util.concurrent.atomic.AtomicBoolean(prepCancel);
                prepRomCancel = romCancel;
                runOnUiThread(() -> prepStop.setEnabled(true));
                File rom;
                try { rom = RomPrep.ensure(filesDir, cacheDir, nativeDir, acc, romCancel); }
                finally { prepRomCancel = null; runOnUiThread(() -> prepStop.setEnabled(false)); }
                done.append(rom != null ? "✔ ROM 준비됨\n" : romCancel.get() ? "• ROM: 중단했습니다. 다시 누르면 처음부터 받습니다.\n" : "✖ ROM 준비 실패\n" + acc + "\n");
                fail = rom == null;
            }
            if (!fail && needIpsw && !prepCancel) {
                File exe = new File(nativeDir, "libipswdl.so");
                if (!exe.exists()) { done.append("✖ IPSW: libipswdl.so가 이 APK에 없습니다.\n"); fail = true; }
                else {
                    runOnUiThread(() -> prepStop.setEnabled(true));
                    final IpswDownload d = new IpswDownload(exe, vmDir); d.setParallel(ipswParallel()); d.setRecvBuffer(ipswRecvBuf()); d.setKeepAlive(ipswKeepAlive()); d.setLog(getFilesDir(), ipswLogCtx()); prepDl = d;
                    final String base = done.toString(); final long[] lastUi = {0}; final Meter pmeter = new Meter(0);
                    IpswDownload.Result r = d.run(0, new IpswDownload.Listener() {
                        @Override public void onProgress(long dn, long total) {
                            long now = System.currentTimeMillis();
                            if (now - lastUi[0] < 1000 || total <= 0) return;
                            lastUi[0] = now;
                            prepShow(base + "▶ IPSW 받는 중: " + pmeter.line(dn, total));
                        }
                        @Override public void onLine(String line) { }
                    });
                    prepDl = null;
                    boolean good = r.code == 0;
                    done.append(good ? "✔ IPSW 준비됨(SHA-256 확인)\n" : r.code == 8 ? "• IPSW: 중단했습니다. 받은 부분은 남아 있고 다시 누르면 이어받습니다.\n" : "✖ IPSW: 코드 " + r.code + " " + r.text + "\n");
                    fail = !good;
                }
            }
            final String result = done.toString() + (fail ? "준비가 끝나지 않았습니다. 위 항목을 확인하고 다시 시도하세요." : "준비가 끝났습니다.");
            prepRunning = false;
            runOnUiThread(() -> {
                getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                prepStop.setVisibility(View.GONE); prepText.setText(result); prepShown = result; stepsShown = ""; refreshSteps(); refreshIpswLog();
            });
        }, "g7-prep").start();
    }

    private void setAdvanced(boolean open) { adv.setVisibility(open ? View.VISIBLE : View.GONE); advToggle.setText(open ? "고급 설정 및 진단 ▲ 접기" : "고급 설정 및 진단 ▼"); if (open) showSummary(); }

    /** The keyboard / mouse dock exists only while a clone boot runs (never during a restore or when nothing runs). */
    private void updateDock() {
        if (dockView == null) return;
        G7CloneBoot.Run c = G7CloneBoot.current();
        int vis = c != null && !c.finished() ? View.VISIBLE : View.GONE;
        if (dockView.getVisibility() != vis) dockView.setVisibility(vis);
    }
}

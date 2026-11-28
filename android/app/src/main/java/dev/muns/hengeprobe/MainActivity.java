package dev.muns.hengeprobe;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.graphics.Typeface;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.os.Build;
import android.os.Bundle;
import android.os.StatFs;
import android.system.Os;
import android.system.OsConstants;
import android.text.Editable;
import android.text.InputType;
import android.text.TextWatcher;
import android.util.TypedValue;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

/** One screen: run the JIT mapping probe over growing region sizes and show the result as text. */
public class MainActivity extends Activity {
    static {
        System.loadLibrary("henge_probe");
    }

    /** One region size: map, run code at start/middle/end, sample pages, close. */
    private native String runSize(int mib, String crashPath, String progressPath);

    /** Multi-thread patch test; stage 1..5 (see mt_jni.c), seconds only matters for stages 1, 2 and 5. */
    private native String runMt(int stage, int seconds, String crashPath, String progressPath);

    /** Guest-RAM test (mem_jni.c): mode 0 sparse (size in GiB), 1 dense (size in MiB), 2 system info. type 0 anon, 1 memfd, 2 file. */
    private native String runMem(int mode, int type, int size, String filesDir, String crashPath, String progressPath);

    /** Clears the cancel request; called once before a run of stages. */
    private native void beginMt();

    /** Asks the running multi-thread test to stop at its next check; does not block. */
    private native void cancelMt();

    private static final int[] SIZES_MIB = {1, 16, 64, 256, 768};

    private TextView output;
    private Button runButton;
    private Button mtButton;
    private Button longButton;
    private Button cancelButton;
    private Button memButton;
    private Button denseButton;
    private Button reclaimButton;
    private Button engineButton;
    private Button bigVmButton;
    private Button vmrunButton;
    private Button romDiagButton;
    private EditText romSlicePc, romSliceLen;
    private Button romSliceButton, romSliceCopyButton;
    private EditText romBranchTarget;
    private Button romBranchButton;
    private EditText romAddrTarget;
    private Button romAddrButton;
    private EditText romConstTarget;
    private Button romConstButton;
    /** One reader for the whole process: its 4 KiB running total restarts with the process. */
    private static final RomSlice ROM_SLICE = RomSlice.forGenuineRom();
    /** The direct-branch search keeps no state (it returns addresses only, so it does not draw on the 4 KiB total of the reader). */
    private static final RomBranchFinder ROM_BRANCH = RomBranchFinder.forGenuineRom();
    /** The address-reference search (ADRP + ADD/LDR/STR) is stateless as well: addresses and register numbers only, no ROM bytes. */
    private static final AddrRefFinder ROM_ADDR = AddrRefFinder.forGenuineRom();
    /** The constant-generation search (raw 4-byte + adjacent MOVZ/MOVK) is stateless too: addresses and register numbers only, no ROM bytes. */
    private static final ConstFinder ROM_CONST = ConstFinder.forGenuineRom();
    /**
     * What the ROM-diagnostic result area holds (shown text and copy text; the slice reader and the branch search share it, one result at a time)
     * and whether a result from the worker may still be shown: see RomSliceResultSlot.
     * A field of the activity, so a recreated activity starts empty. Its methods may be called from any thread; the widgets are changed on the UI thread only.
     */
    private final RomSliceResultSlot romSliceSlot = new RomSliceResultSlot();
    private Button vmrunVerboseButton;
    private Button installerVerboseButton;
    private Button usbNormalButton;
    private Button usbProbeButton;
    private CheckBox diagProbeCheckBox;   // read (not consumed) by runVmrun; applies only to the normal-boot family below it, never to installer/restore/tss/g0/g2/g3/irecv/dnload modes
    private CheckBox diagProbeCallerCheckBox;   // same contract as diagProbeCheckBox, for HV_DIAG_PROBE_CALLER instead; mutually exclusive with it at the engine level (host/vmrun.c diag_probe_install refuses both), not enforced here -- checking both just shows the engine's own conflict message in the run's output
    private Button installerButton;
    private File crashFile;
    private File progressFile;
    private volatile boolean running;
    private volatile IpswDownload ipswDl;
    private volatile boolean dlDialogOpen;   // the confirmation dialog is up (or its status read is running): no second dialog, no delete meanwhile
    private volatile boolean dlWatching;     // watching a download that another process (earlier tap, other window) is already running
    private Button dlStopButton;
    private ScrollView pageScroll;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        crashFile = new File(getFilesDir(), "last_crash.txt");
        progressFile = new File(getFilesDir(), "progress.txt");

        int pad = (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, 16, getResources().getDisplayMetrics());
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(pad, pad * 2, pad, pad);

        // Finished tests (also the ROM boot, DFU, restore-tool, TLS, BuildManifest and TSS probes) live in one section that starts folded; the IPSW download buttons stay on top.
        final LinearLayout done = new LinearLayout(this);
        done.setOrientation(LinearLayout.VERTICAL);
        done.setVisibility(View.GONE);

        runButton = new Button(this);
        runButton.setText("JIT 크기 시험 실행 (1~768 MiB)");
        runButton.setOnClickListener(v -> runNow());
        done.addView(runButton);

        mtButton = new Button(this);
        mtButton.setText("다중 스레드 패치 시험 (1~4단계, 약 20초)");
        mtButton.setOnClickListener(v -> runMtNow(false));
        done.addView(mtButton);

        longButton = new Button(this);
        longButton.setText("장시간 반복 (60초)");
        longButton.setOnClickListener(v -> runMtNow(true));
        done.addView(longButton);

        memButton = new Button(this);
        memButton.setText("게스트 메모리 시험 (2~8 GiB 예약, 일부 페이지)");
        memButton.setOnClickListener(v -> runMemNow(0));
        done.addView(memButton);

        denseButton = new Button(this);
        denseButton.setText("단계적 사용 시험 (종류별 1 GiB까지 실제 사용)");
        denseButton.setOnClickListener(v -> runMemNow(1));
        done.addView(denseButton);

        reclaimButton = new Button(this);
        reclaimButton.setText("메모리 반납 시험 (balloon 대체 호출)");
        reclaimButton.setOnClickListener(v -> runMemNow(2));
        done.addView(reclaimButton);

        engineButton = new Button(this);
        engineButton.setText("엔진 시험 실행 (mmu/jit/mem/exc/devices/vm)");
        engineButton.setOnClickListener(v -> runEngineNow());
        done.addView(engineButton);

        bigVmButton = new Button(this);
        bigVmButton.setText("VM 대용량 시험 (RAM 2048MB, JIT 768MB)");
        bigVmButton.setOnClickListener(v -> runBigVmNow());
        done.addView(bigVmButton);

        romDiagButton = new Button(this);
        romDiagButton.setText("ROM 진단 (읽기 전용, 네트워크 없음)");
        romDiagButton.setOnClickListener(v -> runRomDiagnostic());
        done.addView(romDiagButton);

        TextView sliceHelp = new TextView(this);
        sliceHelp.setText("ROM 구간 읽기: 앱 내부 ROM의 지정한 구간만 화면에 표시합니다 (읽기 전용, VM 실행·네트워크 없음, 파일 저장 없음). PC는 게스트 주소(16진), 길이는 4~512바이트이며 요청 합계는 프로세스당 4096바이트까지입니다.");
        sliceHelp.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        done.addView(sliceHelp);
        romSlicePc = new EditText(this);
        romSlicePc.setHint("PC (16진)");
        romSlicePc.setText(RomSlice.DEFAULT_PC);
        romSlicePc.setSingleLine(true);
        romSlicePc.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        done.addView(romSlicePc);
        romSliceLen = new EditText(this);
        romSliceLen.setHint("길이 (바이트)");
        romSliceLen.setText(RomSlice.DEFAULT_LEN);
        romSliceLen.setSingleLine(true);
        romSliceLen.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        done.addView(romSliceLen);
        TextWatcher dropCopy = new TextWatcher() {   // any diagnostic field edited: what is shown is no longer what the fields say
            @Override public void beforeTextChanged(CharSequence c, int a, int b, int d) { }
            @Override public void onTextChanged(CharSequence c, int a, int b, int d) { }
            @Override public void afterTextChanged(Editable e) { onRomDiagInputChanged(); }
        };
        romSlicePc.addTextChangedListener(dropCopy);
        romSliceLen.addTextChangedListener(dropCopy);
        romSliceButton = new Button(this);
        romSliceButton.setText("ROM 구간 읽기 (읽기 전용)");
        romSliceButton.setOnClickListener(v -> runRomSlice());
        done.addView(romSliceButton);

        TextView branchHelp = new TextView(this);
        branchHelp.setText("직접 분기 참조 검색: 앱 내부 ROM 전체에서 지정한 주소로 직접 분기(BL, B)하는 위치의 주소만 찾습니다 (읽기 전용, VM 실행·네트워크 없음, 파일 저장 없음, ROM 바이트는 표시하지 않음). 결과는 호출자 확정이 아닌 후보이며, 간접 호출(BLR)·조건 분기는 찾지 않습니다.");
        branchHelp.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        done.addView(branchHelp);
        romBranchTarget = new EditText(this);
        romBranchTarget.setHint("대상 주소 (16진)");
        romBranchTarget.setText(RomBranchFinder.DEFAULT_TARGET);
        romBranchTarget.setSingleLine(true);
        romBranchTarget.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        romBranchTarget.addTextChangedListener(dropCopy);
        done.addView(romBranchTarget);
        romBranchButton = new Button(this);
        romBranchButton.setText("직접 분기 참조 검색 (읽기 전용)");
        romBranchButton.setOnClickListener(v -> runRomBranch());
        done.addView(romBranchButton);

        TextView addrHelp = new TextView(this);
        addrHelp.setText("주소 참조 검색: 앱 내부 ROM 전체에서 지정한 데이터(RAM) 주소를 ADRP로 만드는 위치와, 그 뒤 8개 명령 이내의 ADD·LDR·STR 사용 후보를 찾습니다 (읽기 전용, VM 실행·네트워크 없음, 파일 저장 없음, ROM 바이트는 표시하지 않음). 결과는 구문상 후보이며 실제 사용의 증거가 아닙니다. 분기·호출과 레지스터 덮어쓰기에서 멈추고, 조건 분기는 가로지릅니다.");
        addrHelp.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        done.addView(addrHelp);
        romAddrTarget = new EditText(this);
        romAddrTarget.setHint("대상 주소 (16진)");
        romAddrTarget.setText(AddrRefFinder.DEFAULT_TARGET);
        romAddrTarget.setSingleLine(true);
        romAddrTarget.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        romAddrTarget.addTextChangedListener(dropCopy);
        done.addView(romAddrTarget);
        romAddrButton = new Button(this);
        romAddrButton.setText("주소 참조 검색 (ADRP, 읽기 전용)");
        romAddrButton.setOnClickListener(v -> runRomAddr());
        done.addView(romAddrButton);

        TextView constHelp = new TextView(this);
        constHelp.setText("상수 생성 검색: 앱 내부 ROM 전체에서 지정한 32비트 값을 세 가지 방식으로 찾습니다 — (1) 그 값이 리틀엔디안 4바이트 데이터로 그대로 있는 위치, "
                + "(2) MOVZ 또는 MOVN 한 명령어만으로 그 값 전체가 만들어지는 위치, (3) 서로 바로 붙은 MOVZ→MOVK 명령어 쌍이 같은 레지스터에 그 값을 만드는 위치 "
                + "(읽기 전용, VM 실행·네트워크 없음, 파일 저장 없음, ROM 바이트는 표시하지 않음). 셋 다 후보이며 실행 확정이 아닙니다. "
                + "명령어 검색은 바로 붙은 명령만 보며, 사이에 다른 명령이 있거나 ORR·ADD·메모리 로드·실행 중 계산된 값으로 만든 경우, 조건 분기로 나뉜 경로는 찾지 못합니다.");
        constHelp.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        done.addView(constHelp);
        romConstTarget = new EditText(this);
        romConstTarget.setHint("대상 값 (16진, 32비트)");
        romConstTarget.setText(ConstFinder.DEFAULT_TARGET);
        romConstTarget.setSingleLine(true);
        romConstTarget.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        romConstTarget.addTextChangedListener(dropCopy);
        done.addView(romConstTarget);
        romConstButton = new Button(this);
        romConstButton.setText("상수 생성 검색 (읽기 전용)");
        romConstButton.setOnClickListener(v -> runRomConst());
        done.addView(romConstButton);

        romSliceCopyButton = new Button(this);
        romSliceCopyButton.setText("표시된 결과 복사");
        romSliceCopyButton.setEnabled(false);
        romSliceCopyButton.setOnClickListener(v -> copyRomDiag());
        done.addView(romSliceCopyButton);

        diagProbeCheckBox = new CheckBox(this);
        diagProbeCheckBox.setText("진단 프로브 켜기 (HV_DIAG_PROBE=1, 읽기 전용, 일반 부팅류에만 적용 — 설치기/복원/TSS/G0/G2/G3/irecv/dnload 모드는 항상 꺼짐)");
        diagProbeCheckBox.setChecked(false);
        done.addView(diagProbeCheckBox);

        diagProbeCallerCheckBox = new CheckBox(this);
        diagProbeCallerCheckBox.setText("호출자 진단 켜기 (HV_DIAG_PROBE_CALLER=1, 읽기 전용, 일반 부팅류에만 적용 — 위 진단 프로브와 동시에 켜면 엔진이 둘 다 설치하지 않고 충돌 메시지만 출력, 부팅은 정상 진행)");
        diagProbeCallerCheckBox.setChecked(false);
        done.addView(diagProbeCallerCheckBox);

        vmrunButton = new Button(this);
        vmrunButton.setText("ROM 일반 부팅 시험 (vmrun, 30초)");
        vmrunButton.setOnClickListener(v -> runVmrun(false));
        done.addView(vmrunButton);

        vmrunVerboseButton = new Button(this);
        vmrunVerboseButton.setText("ROM 일반 부팅 시험 + 상세 로그 (log=3, 30초)");
        vmrunVerboseButton.setOnClickListener(v -> { verboseMode = true; runVmrun(false); });
        done.addView(vmrunVerboseButton);

        usbNormalButton = new Button(this);
        usbNormalButton.setText("[시험] 일반 부팅 + USB 장치만 노출 (log=3, 3초, 설치기 설정 아님)");
        usbNormalButton.setOnClickListener(v -> { usbNormalMode = true; runVmrun(false); });
        done.addView(usbNormalButton);

        usbProbeButton = new Button(this);
        usbProbeButton.setText("[시험] 일반 부팅 + USB 프로브 (log=3, 5초, 설치기 설정 아님)");
        usbProbeButton.setOnClickListener(v -> { usbProbeMode = true; usbNormalMode = true; runVmrun(false); });
        done.addView(usbProbeButton);
        final TextView usbProbeNote = new TextView(this);
        usbProbeNote.setText("위 버튼: 설치기(DFU)로 들어가지 않고 일반 부팅(installer=0) 상태에서 호스트 쪽 USB 프로브 스레드만 추가로 띄웁니다(--usb-probe). "
                + "이 스레드는 실제로 USB 리셋을 보내고, 장치/구성 디스크립터 조회(GET_DESCRIPTOR), 표준 GET_STATUS·GET_CONFIGURATION을 수행하며, "
                + "상태가 DFU로 보이면 추가로 GET_STATE·GET_STATUS를 보냅니다. SET_CONFIGURATION, DNLOAD, ABORT, CLRSTATUS는 보내지 않습니다. "
                + "단순 조회나 무상태 검사가 아니라 실제 USB 제어 전송입니다. 위 '일반 부팅 + USB 장치만 노출' 버튼은 이 버튼과 무관하게 그대로 동작합니다.");
        usbProbeNote.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        done.addView(usbProbeNote);

        installerVerboseButton = new Button(this);
        installerVerboseButton.setText("ROM 설치기(DFU) 부팅 + 상세 로그 (log=3, 30초)");
        installerVerboseButton.setOnClickListener(v -> { verboseMode = true; runVmrun(true); });
        done.addView(installerVerboseButton);

        installerButton = new Button(this);
        installerButton.setText("ROM 설치기(DFU) 부팅 시험 (VM 고유 ECID, 30초)");
        installerButton.setOnClickListener(v -> runVmrun(true));
        done.addView(installerButton);

        final Button irecvVerboseButton = new Button(this);
        irecvVerboseButton.setText("복원 라이브러리 USB 연결 시험 + 상세 로그 (log=3, 30초)");
        irecvVerboseButton.setOnClickListener(v -> { verboseMode = true; runVmrun(true, true); });
        done.addView(irecvVerboseButton);

        final Button irecvButton = new Button(this);
        irecvButton.setText("복원 라이브러리 USB 연결 시험 (libirecovery로 장치 열기, 30초)");
        irecvButton.setOnClickListener(v -> runVmrun(true, true));
        done.addView(irecvButton);
        final TextView irecvNote = new TextView(this);
        irecvNote.setText("위 버튼: 설치기(DFU)로 부팅한 뒤 복원 도구가 쓰는 libirecovery로 가상 USB 장치를 열고 닫기만 합니다. "
                + "USB 구성(SET_CONFIGURATION 1)을 선택하므로 장치 상태가 바뀔 수 있습니다. 펌웨어 전송·Apple 서명 요청·IPSW 다운로드는 하지 않습니다. 복원 도구가 쓰는 장치 이벤트(나타남/사라짐, 다시 붙기)를 듣고, 끝나면 '다운로드·업로드·중단 요청이나 데이터 전송이 없었는지'를 결과 표(events, boundary)에 적습니다.");
        irecvNote.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        done.addView(irecvNote);

        final Button dnloadButton = new Button(this);
        dnloadButton.setText("DFU 더미 DNLOAD 시험 A0~A2 (16바이트 1회, 실제 ROM으로 전송)");
        dnloadButton.setOnClickListener(v -> new android.app.AlertDialog.Builder(this)
                .setTitle("실제 ROM에 DNLOAD를 보냅니다")
                .setMessage("설치기(DFU)로 부팅한 가상 장치에 USB 요청 6개를 보냅니다: GET_CONFIGURATION, 필요하면 SET_CONFIGURATION(1), "
                        + "GET_STATE, 0으로 채운 16바이트 DNLOAD(블록 0) 1회, GET_STATE. GET_STATUS·ABORT·길이 0 DNLOAD·두 번째 블록은 보내지 않고, "
                        + "예상 밖의 응답이 하나라도 나오면 즉시 멈춥니다. Apple 서명 요청·IPSW 다운로드·복원은 하지 않습니다. 실행할까요?")
                .setNegativeButton("취소", null)
                .setPositiveButton("실행", (d, w) -> runVmrun(true, false, true))
                .show());
        done.addView(dnloadButton);
        final TextView dnloadNote = new TextView(this);
        dnloadNote.setText("위 버튼: 결과는 '요청과 응답' 기록이며 ROM이 그 바이트를 펌웨어로 받아들였다는 뜻이 아닙니다. 누를 때마다 새 빈 디스크로 다시 부팅합니다.");
        dnloadNote.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        done.addView(dnloadNote);

        final Button a3Button = new Button(this);
        a3Button.setText("DFU 시험 A3: A0~A2 재현 + GET_STATUS 1회 (실제 ROM으로 전송)");
        a3Button.setOnClickListener(v -> new android.app.AlertDialog.Builder(this)
                .setTitle("실제 ROM에 DNLOAD와 GET_STATUS를 보냅니다")
                .setMessage("A0~A2(리셋, 구성, GET_STATE, 0으로 채운 16바이트 DNLOAD 블록 0, GET_STATE)를 앞선 시험과 똑같이 재현합니다. "
                        + "A2가 상태 5일 때만 GET_STATUS를 정확히 1회 보내고 그 뒤에는 아무것도 보내지 않습니다. GET_STATUS는 장치 상태를 앞으로 진행시킬 수 있습니다. "
                        + "ABORT·두 번째 GET_STATUS·길이 0 DNLOAD·두 번째 블록·Apple 서명 요청·IPSW 다운로드·복원은 하지 않습니다. 실행할까요?")
                .setNegativeButton("취소", null)
                .setPositiveButton("실행", (d, w) -> runVmrun(true, false, true, true))
                .show());
        done.addView(a3Button);

        final Button a4Button = new Button(this);
        a4Button.setText("DFU 시험 A4: A0~A3 재현 + ABORT 1회 + GET_STATE 1회 (실제 ROM으로 전송)");
        a4Button.setOnClickListener(v -> new android.app.AlertDialog.Builder(this)
                .setTitle("실제 ROM에 ABORT를 보냅니다")
                .setMessage("A0~A3(리셋, 구성, GET_STATE, 0으로 채운 16바이트 DNLOAD, GET_STATE, GET_STATUS 1회)를 앞선 시험과 똑같이 재현합니다. "
                        + "GET_STATUS가 오류 없음(bStatus 0)과 상태 5를 돌려줄 때만 DFU ABORT를 정확히 1회 보내고, 이어서 GET_STATE를 1회 보낸 뒤 아무것도 보내지 않습니다. "
                        + "CLR_STATUS·재시도·두 번째 ABORT·길이 0 DNLOAD·두 번째 블록·Apple 서명 요청·IPSW 다운로드·복원은 하지 않습니다. 실행할까요?")
                .setNegativeButton("취소", null)
                .setPositiveButton("실행", (d, w) -> runVmrun(true, false, true, 4))
                .show());
        done.addView(a4Button);

        final Button a6Button = new Button(this);
        a6Button.setText("DFU 시험 A6: A0~A5 재현 + (세션이 바뀌면) 새 세션 재탐색 1회 (실제 ROM으로 전송)");
        a6Button.setOnClickListener(v -> new android.app.AlertDialog.Builder(this)
                .setTitle("실제 ROM에서 세션이 바뀌면 새 세션을 한 번 다시 조회합니다")
                .setMessage("A0~A5(앞선 A4 시험과 동일: 리셋, 구성, GET_STATE, DNLOAD, GET_STATE, GET_STATUS, ABORT, GET_STATE)를 똑같이 재현합니다. "
                        + "그 과정에서 USB 세션이 바뀌고 장치가 다시 온라인이면, 새 세션에 대해 GET_CONFIGURATION·필요하면 SET_CONFIGURATION(1)·GET_STATE를 딱 1회씩만 더 보내고 멈춥니다. "
                        + "세션이 안 바뀌었거나 다시 온라인이 아니면 A4 시험과 똑같이 끝납니다. 재시도·ABORT·DNLOAD·두 번째 GET_STATE·Apple 서명 요청·IPSW 다운로드·복원은 하지 않습니다. 실행할까요?")
                .setNegativeButton("취소", null)
                .setPositiveButton("실행", (d, w) -> runVmrun(true, false, true, 6))
                .show());
        done.addView(a6Button);

        final Button selftestButton = new Button(this);
        selftestButton.setText("복원 도구 자체 시험 (앱 안에서 적재·스레드·loopback, 잘못된 IPSW 3종)");
        selftestButton.setOnClickListener(v -> runRestoreSelftest());
        done.addView(selftestButton);
        final TextView selftestNote = new TextView(this);
        selftestNote.setText("위 버튼: 복원 도구 전체(usbmuxd·libirecovery·libtatsu·idevicerestore)를 이 앱 안에서 시작해 가짜 IPSW 3개로 깔끔히 실패하는지, "
                + "usbmuxd가 loopback에서 ListDevices에 답하는지 봅니다. 네트워크·장치·Apple 서버를 쓰지 않습니다. 실제 복원이 되는지와는 별개입니다.");
        selftestNote.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        done.addView(selftestNote);

        final Button tlsButton = new Button(this);
        tlsButton.setText("HTTPS·CA 저장소 확인 (공개 사이트)");
        tlsButton.setOnClickListener(v -> runTlsCheck(false));
        done.addView(tlsButton);

        final Button appleButton = new Button(this);
        appleButton.setText("Apple 서명 서버 TLS 확인 (GET 한 번)");
        appleButton.setOnClickListener(v -> runTlsCheck(true));
        done.addView(appleButton);

        final Button bmButton = new Button(this);
        bmButton.setText("BuildManifest 부분 조회 (Apple CDN, Range 요청만)");
        bmButton.setOnClickListener(v -> runBuildManifestProbe());
        done.addView(bmButton);
        final TextView bmNote = new TextView(this);
        bmNote.setText("macOS 15.6.1 IPSW(약 16 GiB)에서 BuildManifest.plist만 Range 요청으로 읽습니다(최대 24회·4 MiB, 강한 ETag 필수, 파일 저장 없음). "
                + "전체 다운로드·TSS 요청·복원은 하지 않습니다. 결과(요청 범위·응답 코드·칩/보드 일치)가 이 화면에 나옵니다.");
        bmNote.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        done.addView(bmNote);

        final Button tssButton = new Button(this);
        tssButton.setText("TSS 서명 가능성 확인 (Apple 서버로 1회 전송)");
        tssButton.setOnClickListener(v -> confirmTssProbe());
        done.addView(tssButton);
        final TextView tssNote = new TextView(this);
        tssNote.setText("가상 Mac을 DFU까지 부팅해 ROM이 알려주는 ECID·APNonce·SEPNonce를 읽고, macOS 15.6.1 Erase Install 구성으로 만든 서명 요청을 Apple에 정확히 1회 보냅니다. "
                + "누르면 먼저 확인 창이 나옵니다. 받은 서명 값은 저장·표시하지 않습니다. 복원·IPSW 전체 다운로드·펌웨어 전송은 하지 않습니다.");
        tssNote.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        done.addView(tssNote);

        final Button tssLpolButton = new Button(this);
        tssLpolButton.setText("TSS 연쇄 확인: AP→LocalPolicy→RecoveryOS (Apple 서버로 최대 3회 전송)");
        tssLpolButton.setOnClickListener(v -> confirmTssLpolProbe());
        done.addView(tssLpolButton);
        final TextView tssLpolNote = new TextView(this);
        tssLpolNote.setText("위 TSS 버튼과 같은 장치 읽기로 시작하지만, AP(메인) 서명이 발급되면 이어서 LocalPolicy 요청, 그것도 받아들여지면 RecoveryOS root ticket 요청까지 자동으로 진행합니다. "
                + "각 요청은 정확히 1회이며 재시도가 없고, 받아들여지지 않은 첫 단계에서 즉시 멈춥니다(다음 단계로 넘어가지 않음). 누르면 먼저 확인 창이 나옵니다. "
                + "받은 서명 값·ECID·nonce는 저장·표시하지 않습니다. 복원·IPSW 전체 다운로드·펌웨어 전송은 하지 않습니다.");
        tssLpolNote.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        done.addView(tssLpolNote);

        final Button dlButton = new Button(this);
        dlButton.setText("IPSW 다운로드 (전체 15.66 GiB, 이어받기)");
        dlButton.setOnClickListener(v -> confirmIpswDownload());
        root.addView(dlButton);
        dlStopButton = new Button(this);
        dlStopButton.setText("다운로드 중단 (나중에 이어받기 가능)");
        dlStopButton.setEnabled(false);
        dlStopButton.setOnClickListener(v -> { IpswDownload d = ipswDl; if (d != null) { d.cancel(); Toast.makeText(this, "중단 요청함", Toast.LENGTH_SHORT).show(); } });
        root.addView(dlStopButton);
        final Button dlStatusButton = new Button(this);
        dlStatusButton.setText("IPSW 다운로드 상태 보기");
        dlStatusButton.setOnClickListener(v -> showIpswStatus());
        root.addView(dlStatusButton);
        final Button dlDeleteButton = new Button(this);
        dlDeleteButton.setText("IPSW 받던 파일 삭제 (처음부터 다시)");
        dlDeleteButton.setOnClickListener(v -> confirmIpswDelete());
        root.addView(dlDeleteButton);
        final TextView dlNote = new TextView(this);
        dlNote.setText("macOS 15.6.1 IPSW(16,814,137,790바이트, 약 15.66 GiB)를 앱 내부 저장소에 끝까지 받습니다. 이미 받은 부분(Range·강한 ETag·If-Range)에서 이어받고, 끊기면 자동으로 다시 연결합니다. "
                + "받는 동안 화면이 꺼지지 않으니 앱을 앞에 두세요(포그라운드 서비스는 아직 없습니다). 전체를 받고 SHA-256이 기대값과 같을 때만 최종 파일로 확정합니다. "
                + "누르면 먼저 확인 창이 나옵니다. 서명(TSS)·복원·VM 실행은 하지 않습니다.");
        dlNote.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        root.addView(dlNote);

        final Button pfButton = new Button(this);
        pfButton.setText("복원 도구 장치 감지 (실제 복원 도구 시작만, Apple 요청 없음)");
        pfButton.setOnClickListener(v -> { preflightMode = true; runVmrun(true, false, false, 2); });
        root.addView(pfButton);
        final Button pfaButton = new Button(this);
        pfaButton.setText("복원 도구 정지점 A (BuildManifest·루트FS 확인, 추출 전 정지, Apple 요청 없음)");
        pfaButton.setOnClickListener(v -> { preflightMode = true; preflightStageA = true; runVmrun(true, false, false, 2); });
        root.addView(pfaButton);
        final TextView pfaNote = new TextView(this);
        pfaNote.setText("위 버튼과 같지만 복원 도구가 더 나아가, IPSW의 BuildManifest를 메모리로 읽고 이 가상 Mac의 build identity를 고르고 구성요소 존재를 확인한 뒤, "
                + "루트 파일시스템을 추출하기 '직전'에 스스로 멈춥니다(시험 전용 정지점, 도구가 직접 보고). 루트 파일시스템의 ZIP 경로·압축 방식·크기, 추출이 필요한지, 여유 공간, 작업 폴더에 쓴 파일이 있는지를 표로 보여줍니다. "
                + "Apple 서명 요청·이미지 전송·추출·디스크 쓰기는 하지 않습니다.");
        pfaNote.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        root.addView(pfaNote);
        final TextView pfNote = new TextView(this);
        pfNote.setText("받아 둔 IPSW를 열고 가상 Mac(DFU)을 실제 복원 도구(idevicerestore)로 감지·식별한 뒤, 복원 도구 자체의 '실행 안 함' 지점에서 멈춥니다. "
                + "Apple 서명 요청·이미지 전송·루트 파일시스템 추출·디스크 쓰기는 하지 않고, 네트워크 요청은 연결 전에 모두 거부합니다(그 거부는 이 프로그램의 HTTP 클라이언트에만 적용). "
                + "결과는 '복원 성공'이 아니라 preflight_completed 입니다. ECID는 표시하지 않습니다. 약 1~2분.");
        pfNote.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        root.addView(pfNote);

        final Button g0Button = new Button(this);
        g0Button.setText("[G0] 복원 진입점 시험 (install 경로, 정지점 A까지, 저장장치 읽기 전용, Apple 요청 없음)");
        g0Button.setOnClickListener(v -> new android.app.AlertDialog.Builder(this)
                .setTitle("복원 진입점(G0)을 시험합니다")
                .setMessage("앱의 복원 시작 경로(hv_install_start)를 한 번 실행하되, 복원 도구가 루트 파일시스템을 추출하기 직전의 정지점 A에서 스스로 멈추게 합니다. "
                        + "디스크와 aux는 읽기 전용으로 열고, 새로 만들거나 지우지 않습니다(이미 있어야 합니다). Apple 서명 요청·이미지 전송·추출·디스크 쓰기·가상 Mac 네트워크는 없습니다. "
                        + "ECID는 만들지 않고(이미 있어야 함) 화면에도 표시하지 않습니다. "
                        + "통과 조건: 정지점 도달 + 반환값 217 + 세션 정리 완료 + 연결·장치 요청 0건 + 저장장치 쓰기 0건 + 크기·내용 불변. 연결 거부가 생기면 통과가 아닙니다. 약 1~3분. 실행할까요?")
                .setNegativeButton("취소", null)
                .setPositiveButton("실행", (d, w) -> { g0Mode = true; runVmrun(true, false, false, 2); })
                .show());
        root.addView(g0Button);
        final TextView g0Note = new TextView(this);
        g0Note.setText("결과는 '복원 성공'이 아니라 g0_passed 입니다. 앞의 정지점 A 버튼과 달리 복원 도구를 install 경로(전용 usbmuxd·세션·정리 포함)로 시작합니다. "
                + "디스크·aux가 없으면 아무것도 만들지 않고 멈춥니다(먼저 일반/설치기 부팅 시험을 한 번 해 두세요). 이 시험은 로그 파일을 저장하지 않습니다.");
        g0Note.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        root.addView(g0Note);

        final Button g2Button = new Button(this);
        g2Button.setText("[G2] 복원 진입점 + 실제 Apple 서명 요청 (TSS 응답까지, 저장장치 읽기 전용) — 실제 Apple 서버에 연결함");
        g2Button.setOnClickListener(v -> new android.app.AlertDialog.Builder(this)
                .setTitle("G2: 실제 Apple 서버에 연결합니다")
                .setMessage("앱의 복원 시작 경로(hv_install_start)를 실제 idevicerestore 엔진으로 한 번 실행합니다. G0과 달리 이번에는 실제 Apple 서명 서버(gs.apple.com 및 그 CDN 별칭, 443번 포트)에 "
                        + "AP, LocalPolicy, RecoveryOS root ticket 서명 요청 3건을 순서대로 보내고, 세 응답을 받으면(FLAG_SHSHONLY) 엔진이 스스로 멈춥니다 — 루트 파일시스템 추출, 펌웨어 전송, 디스크 쓰기는 하지 않습니다. "
                        + "디스크와 aux는 읽기 전용으로 열고, 새로 만들거나 지우지 않습니다(이미 있어야 합니다). 허용되는 연결은 전용 usbmuxd와 위 세 서명 호스트뿐이며, 그 외 목적지로의 연결은 모두 거부되고 그 자체로 실패로 처리됩니다. "
                        + "서명 티켓은 파일로 저장하지 않고 화면에도 표시하지 않습니다. ECID는 만들지 않고(이미 있어야 함) 화면에도 표시하지 않습니다. "
                        + "이것은 복원이 아닙니다 — 서명 단계가 실제 엔진 경로에서 정상 동작하는지 보는 진단이며, 통과해도 macOS 설치 성공을 뜻하지 않습니다. 약 1~3분. 실제 Apple 서버로 서명 요청을 보낼까요?")
                .setNegativeButton("취소", null)
                .setPositiveButton("전송", (d, w) -> { g2Mode = true; runVmrun(true, false, false, 2); })
                .show());
        root.addView(g2Button);
        final TextView g2Note = new TextView(this);
        g2Note.setText("결과는 '복원 성공'이 아니라 g2_passed 입니다. G0과 달리 실제 Apple 서버에 연결합니다(이 버튼만 그렇습니다). "
                + "디스크·aux가 없으면 아무것도 만들지 않고 멈춥니다(먼저 일반/설치기 부팅 시험을 한 번 해 두세요). 이 시험은 로그 파일을 저장하지 않습니다.");
        g2Note.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        root.addView(g2Note);

        final Button g3Button = new Button(this);
        g3Button.setText("[G3] 서명 + 펌웨어 전송 (DFU→Recovery 재접속까지, 저장장치 읽기 전용) — 실제 Apple 서버 + 실제 기기 펌웨어 전송");
        g3Button.setOnClickListener(v -> new android.app.AlertDialog.Builder(this)
                .setTitle("G3: 실제 Apple 서버 + 기기에 펌웨어를 전송합니다")
                .setMessage("G2와 같이 실제 Apple 서명 서버(gs.apple.com 및 그 CDN 별칭, 443번 포트)에 서명 요청 3건을 보내 응답을 받은 뒤, G2와 달리 거기서 멈추지 않고 그 서명된 iBSS/iBEC를 "
                        + "USB로 기기에 실제 전송합니다(DFU 모드 해제). 기기가 끊어졌다가 Recovery 모드로 다시 연결되는 것을 확인하면(벤더링 복원 도구 자신의 정지점) 즉시 멈춥니다 — "
                        + "그 다음 단계(논스 재확인, 디스크 쓰기가 들어가는 실제 복원)는 하지 않습니다. 디스크와 aux는 읽기 전용으로 열고, 새로 만들거나 지우지 않습니다(이미 있어야 합니다). "
                        + "허용되는 연결은 전용 usbmuxd와 위 세 서명 호스트뿐이며, 그 외 목적지로의 연결은 모두 거부되고 그 자체로 실패로 처리됩니다. 서명 티켓은 파일로 저장하지 않고 화면에도 표시하지 않습니다. "
                        + "ECID는 만들지 않고(이미 있어야 함) 화면에도 표시하지 않습니다. "
                        + "이것은 복원이 아닙니다 — 서명과 펌웨어 전송이 실제 엔진 경로에서 정상 동작하는지 보는 진단이며, 통과해도 macOS 설치 성공을 뜻하지 않습니다. 기기가 실제로 DFU에서 Recovery로 전환됩니다. 약 1~3분. 진행할까요?")
                .setNegativeButton("취소", null)
                .setPositiveButton("전송", (d, w) -> { g3Mode = true; runVmrun(true, false, false, 2); })
                .show());
        root.addView(g3Button);
        final TextView g3Note = new TextView(this);
        g3Note.setText("결과는 '복원 성공'이 아니라 g3_passed 입니다. G2와 달리 실제로 기기에 서명된 펌웨어를 전송하고 DFU→Recovery 전환을 확인합니다(이 버튼만 그렇습니다). "
                + "디스크·aux가 없으면 아무것도 만들지 않고 멈춥니다(먼저 일반/설치기 부팅 시험을 한 번 해 두세요). 이 시험은 로그 파일을 저장하지 않습니다.");
        g3Note.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        root.addView(g3Note);

        final Button g4Button = new Button(this);
        g4Button.setText("[G4] 서명 + RecoveryOS 진입 (MODE_RESTORE까지, 저장장치 읽기 전용) — 실제 Apple 서버 + 실제 기기 펌웨어 전송");
        g4Button.setOnClickListener(v -> new android.app.AlertDialog.Builder(this)
                .setTitle("G4: 실제 Apple 서버 + 기기에 펌웨어를 전송하고 RecoveryOS까지 진입시킵니다")
                .setMessage("G3과 같이 실제 Apple 서명 서버에 서명 요청을 보내고 서명된 iBSS/iBEC를 기기에 전송해 Recovery 모드로 전환한 뒤, G3과 달리 거기서 멈추지 않고 "
                        + "AppleLogo·iBoot가 불러오는 구성요소·복원 램디스크·디바이스트리·(있으면 SEP 펌웨어)·커널캐시를 추가로 전송합니다(모두 같은 서명 티켓 사용, 새 Apple 요청 없음). "
                        + "기기가 그 램디스크로 재부팅해 실제 MODE_RESTORE로 전환된 것을 확인하면(벤더링 복원 도구 자신의 정지점) 즉시 멈춥니다 — "
                        + "그 다음 단계(실제 디스크 복원, ASR/FDR)는 하지 않습니다. 디스크와 aux는 읽기 전용으로 열고, 새로 만들거나 지우지 않습니다(이미 있어야 합니다). "
                        + "허용되는 연결은 전용 usbmuxd와 세 서명 호스트뿐이며, 그 외 목적지로의 연결은 모두 거부되고 그 자체로 실패로 처리됩니다. 서명 티켓은 파일로 저장하지 않고 화면에도 표시하지 않습니다. "
                        + "ECID는 만들지 않고(이미 있어야 함) 화면에도 표시하지 않습니다. "
                        + "이것은 복원이 아닙니다 — 서명·펌웨어 전송·RecoveryOS 진입이 실제 엔진 경로에서 정상 동작하는지 보는 진단이며, 통과해도 macOS 설치 성공을 뜻하지 않습니다. 기기가 실제로 DFU→Recovery→Restore로 전환됩니다. "
                        + "대기 시간이 G3보다 길 수 있습니다(최대 7분). 진행할까요?")
                .setNegativeButton("취소", null)
                .setPositiveButton("전송", (d, w) -> { g4Mode = true; runVmrun(true, false, false, 2); })
                .show());
        root.addView(g4Button);
        final TextView g4Note = new TextView(this);
        g4Note.setText("결과는 '복원 성공'이 아니라 g4_passed 입니다. G3과 달리 RecoveryOS 구성요소까지 전송하고 Recovery→Restore 전환(MODE_RESTORE)을 확인합니다(이 버튼만 그렇습니다). "
                + "디스크·aux가 없으면 아무것도 만들지 않고 멈춥니다(먼저 일반/설치기 부팅 시험을 한 번 해 두세요). 이 시험은 로그 파일을 저장하지 않습니다.");
        g4Note.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        root.addView(g4Note);

        final Button g5Button = new Button(this);
        g5Button.setText("[G5] restored 핸드셰이크 (복원 시작 명령 전까지, 저장장치 읽기 전용) — 실제 Apple 서버 + 실제 기기 펌웨어 전송");
        g5Button.setOnClickListener(v -> new android.app.AlertDialog.Builder(this)
                .setTitle("G5: restored 서비스와의 첫 통신까지만 진행합니다 (복원 시작 명령은 보내지 않음)")
                .setMessage("G4와 같이 실제 Apple 서명 서버에 서명 요청을 보내고 서명된 펌웨어를 기기에 전송해 RecoveryOS까지 진입시키고 MODE_RESTORE 전환을 확인한 뒤, G4와 달리 거기서 멈추지 않고 "
                        + "실제 restore_device() 코드로 들어가 restored 서비스에 연결해 서비스 종류·프로토콜 버전을 확인하고, HardwareInfo·SavedDebugInfo를 조회하고, (있으면) BBTicket을 복사합니다 "
                        + "(모두 로컬 usbmuxd 연결 위의 통신이며, 새로운 Apple 요청은 없습니다). FDR을 시작하거나 실제 복원 시작 명령(restored_start_restore)을 보내기 직전에 즉시 멈춥니다 — "
                        + "그 다음 단계(FDR, ASR, 실제 디스크 쓰기)는 하지 않습니다. 디스크와 aux는 읽기 전용으로 열고, 새로 만들거나 지우지 않습니다(이미 있어야 합니다). "
                        + "허용되는 연결은 전용 usbmuxd와 세 서명 호스트뿐이며, 그 외 목적지로의 연결은 모두 거부되고 그 자체로 실패로 처리됩니다. 서명 티켓은 파일로 저장하지 않고 화면에도 표시하지 않습니다. "
                        + "ECID는 만들지 않고(이미 있어야 함) 화면에도 표시하지 않습니다. "
                        + "이것은 복원이 아닙니다 — restored와의 첫 통신이 실제 엔진 경로에서 정상 동작하는지 보는 진단이며, 통과해도 macOS 설치 성공을 뜻하지 않습니다. 기기가 실제로 DFU→Recovery→Restore로 전환되고 RecoveryOS가 restored를 구동합니다. "
                        + "대기 시간이 G4보다 길 수 있습니다(최대 약 8분). 진행할까요?")
                .setNegativeButton("취소", null)
                .setPositiveButton("전송", (d, w) -> { g5Mode = true; runVmrun(true, false, false, 2); })
                .show());
        root.addView(g5Button);
        final TextView g5Note = new TextView(this);
        g5Note.setText("결과는 '복원 성공'이 아니라 g5_passed 입니다. G4와 달리 restore_device()로 들어가 restored 핸드셰이크·HardwareInfo 조회 성공과 복원 시작 명령·FDR 호출 0건을 확인합니다(이 버튼만 그렇습니다). "
                + "디스크·aux가 없으면 아무것도 만들지 않고 멈춥니다(먼저 일반/설치기 부팅 시험을 한 번 해 두세요). 이 시험은 로그 파일을 저장하지 않습니다.");
        g5Note.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        root.addView(g5Note);

        final Button g6Button = new Button(this);
        g6Button.setText("[G6] Reverse Proxy + 복원 옵션 구성 (복원 시작 명령 전까지, 저장장치 읽기 전용) — 실제 Apple 서버 + 실제 기기 펌웨어 전송");
        g6Button.setOnClickListener(v -> new android.app.AlertDialog.Builder(this)
                .setTitle("G6: Reverse Proxy 연결과 복원 옵션 구성까지만 진행합니다 (복원 시작 명령은 보내지 않음)")
                .setMessage("G5와 같이 실제 Apple 서명 서버에 서명 요청을 보내고 서명된 펌웨어를 기기에 전송해 RecoveryOS까지 진입시키고 restored 핸드셰이크·HardwareInfo 조회를 확인한 뒤, G5와 달리 거기서 멈추지 않고 "
                        + "Reverse Proxy에 연결을 시도하고(이 기기 빌드는 FDR 스레드가 아니라 Reverse Proxy 경로로 컴파일됩니다) 복원 옵션 plist를 메모리에 구성합니다 "
                        + "(모두 로컬 usbmuxd 연결 위의 통신이며, 새로운 Apple 요청은 없습니다). 실제 복원 시작 명령(restored_start_restore)을 보내기 직전에 즉시 멈춥니다 — "
                        + "그 다음 단계(ASR, 실제 디스크 쓰기)는 하지 않습니다. 디스크와 aux는 읽기 전용으로 열고, 새로 만들거나 지우지 않습니다(이미 있어야 합니다). "
                        + "허용되는 연결은 전용 usbmuxd와 세 서명 호스트뿐이며, 그 외 목적지로의 연결은 모두 거부되고 그 자체로 실패로 처리됩니다. 서명 티켓은 파일로 저장하지 않고 화면에도 표시하지 않습니다. "
                        + "ECID는 만들지 않고(이미 있어야 함) 화면에도 표시하지 않습니다. "
                        + "이것은 복원이 아닙니다 — Reverse Proxy 연결과 복원 옵션 구성이 실제 엔진 경로에서 정상 동작하는지 보는 진단이며, 통과해도 macOS 설치 성공을 뜻하지 않습니다. 기기가 실제로 DFU→Recovery→Restore로 전환되고 RecoveryOS가 restored와 Reverse Proxy를 구동합니다. "
                        + "대기 시간이 G5보다 길 수 있습니다(최대 약 9분). 진행할까요?")
                .setNegativeButton("취소", null)
                .setPositiveButton("전송", (d, w) -> { g6Mode = true; runVmrun(true, false, false, 2); })
                .show());
        root.addView(g6Button);
        final TextView g6Note = new TextView(this);
        g6Note.setText("결과는 '복원 성공'이 아니라 g6_passed 입니다. G5와 달리 Reverse Proxy 연결 성공과 복원 옵션 plist 필수 필드 확인, 복원 시작 명령 호출 0건을 확인합니다(이 버튼만 그렇습니다). "
                + "디스크·aux가 없으면 아무것도 만들지 않고 멈춥니다(먼저 일반/설치기 부팅 시험을 한 번 해 두세요). 이 시험은 로그 파일을 저장하지 않습니다.");
        g6Note.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        root.addView(g6Note);

        // C0 + B0: the synthetic screen and input test (no virtual machine). On top, not in the folded section of finished tests.
        final Button uiTestButton = new Button(this);
        uiTestButton.setText("[C0/B0] 합성 화면·입력 시험 (VM 없음)");
        uiTestButton.setOnClickListener(v -> startActivity(new android.content.Intent(this, DisplayTestActivity.class)));
        root.addView(uiTestButton);
        final TextView uiTestNote = new TextView(this);
        uiTestNote.setText("가상 머신을 실행하지 않습니다. 합성 화면을 그리고, 터치·키 입력이 시뮬레이션 포인터와 카운터에 반영되는지만 봅니다. 네트워크·Apple·펌웨어·디스크와 무관합니다.");
        uiTestNote.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        root.addView(uiTestNote);
        // C1-1: the same screen through a separate process (the runner), still no virtual machine.
        final Button c1Button = new Button(this);
        c1Button.setText("[C1-1] 별도 프로세스(실행기) 화면·입력 시험 (VM 없음)");
        c1Button.setOnClickListener(v -> startActivity(new android.content.Intent(this, DisplayTestActivity.class).putExtra("runner", true)));
        root.addView(c1Button);
        final TextView c1Note = new TextView(this);
        c1Note.setText("앱이 실행기 프로세스(libuirunner.so)를 따로 시작하고, 화면·입력·포인터 피드백이 공유 파일을 거쳐 오갑니다. 실행기에도 가상 머신·ROM·디스크·네트워크 코드가 없습니다(합성 모드). "
                + "화면을 닫으면 종료 신호를 보내고 5초까지 기다린 뒤에만 강제 종료하며, 강제 종료는 로그와 화면에 표시됩니다.");
        c1Note.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        root.addView(c1Note);
        // C1-3: information screen of the VM runner. It starts nothing itself; it only reports VmRunnerLauncher's
        // own switch (VmRunnerLauncher.startEnabled()), whichever way that currently reads in this build.
        final Button c13Button = new Button(this);
        c13Button.setText("[C1-3] VM 실행기 정보");
        c13Button.setOnClickListener(v -> startActivity(new android.content.Intent(this, VmRunnerActivity.class)));
        root.addView(c13Button);
        final TextView c13Note = new TextView(this);
        c13Note.setText("VM 실행기가 APK에 들어 있는지와 시작이 켜져 있는지 꺼져 있는지를 보여 줍니다. 이 화면 자체는 프로세스를 시작하지 않습니다.");
        c13Note.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        root.addView(c13Note);
        // [G4 UI] information screen, same shape as [C1-3] above but for the G4 diagnostic runner's
        // Java launcher. It starts nothing itself; it only reports VmRunnerG4Launcher's own switch
        // (VmRunnerG4Launcher.startEnabled()), whichever way that currently reads in this build -- this note's
        // own text below is written not to hardcode either state, since the switch has already changed once.
        final Button g4uiButton = new Button(this);
        g4uiButton.setText("[G4 UI] G4 복원 진단 실행기 정보");
        g4uiButton.setOnClickListener(v -> startActivity(new android.content.Intent(this, VmRunnerG4Activity.class)));
        root.addView(g4uiButton);
        final TextView g4uiNote = new TextView(this);
        g4uiNote.setText("G4 UI 진단 바이너리가 APK에 들어 있는지와 실행이 켜져 있는지 꺼져 있는지를 보여 줍니다. 이 화면 자체는 프로세스를 시작하지 않고, Apple 서버로 어떤 요청도 보내지 않습니다. 실제로 켜져 있는지는 화면을 열어서 확인하세요(이 빌드에서는 "
                + (VmRunnerG4Launcher.startEnabled() ? "활성입니다 — [A-G4] 버튼을 누르면 실제로 Apple 서버에 요청이 갑니다." : "비활성입니다.") + ")");
        g4uiNote.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        root.addView(g4uiNote);
        // [A-INST] readiness screen of the installed-disk boot path (VmRunnerInstalledLauncher; its start switch is off in this build).
        // A diagnostic only: it lists which files exist and whether the runner is in this APK; it starts nothing and
        // cannot tell whether macOS is installed on any disk.
        final Button instButton = new Button(this);
        instButton.setText("[A-INST] 설치 디스크 부팅 준비 상태");
        instButton.setOnClickListener(v -> startActivity(new android.content.Intent(this, VmRunnerInstalledActivity.class)));
        root.addView(instButton);
        final TextView instNote = new TextView(this);
        instNote.setText("설치된 디스크로 부팅하는 실행기가 APK에 있는지, 외부 vm/ 폴더에 rom.bin·disk.img·aux.img가 있는지를 보여 줍니다. 부팅 버튼이 아니며 아무것도 시작하지 않습니다. 파일이 있어도 macOS가 설치됐는지는 알 수 없습니다.");
        instNote.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        root.addView(instNote);
        // [G7-PRE] The G7 preflight on this phone's real files: starts only g7_probe (G7ProbeLauncher), a program that reads files and exits.
        final Button g7Button = new Button(this);
        g7Button.setText("[G7-PRE] G7 사전검사 (읽기 전용)");
        g7Button.setOnClickListener(v -> startActivity(new android.content.Intent(this, G7ProbeActivity.class)));
        root.addView(g7Button);
        final TextView g7Note = new TextView(this);
        g7Note.setText("ROM·IPSW·ECID·저장공간·디렉터리 권한을 G7 사전검사로 확인합니다. 복원·디스크 생성·Apple 요청은 하지 않습니다.");
        g7Note.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        root.addView(g7Note);
        // [A] The real VM's screen. Whether this can ever start a process is decided entirely by
        // VmRunnerLauncher.startEnabled(), checked first thing in VmDisplayActivity.onCreate() before anything
        // else is read or touched -- this button's own job is only to find the same rom/disk/aux this app's
        // normal-boot button already uses (never downloading or creating a blank disk/aux itself: those stay
        // vmrun's job) and hand their paths on as Intent extras, or refuse outright if any of the three is
        // missing. Nothing here writes to rom/disk/aux; it only locates them.
        final Button vmDisplayButton = new Button(this);
        vmDisplayButton.setText("[A] 실제 VM 화면");
        final boolean[] vmDisplayBusy = {false};
        vmDisplayButton.setOnClickListener(v -> {
            if (vmDisplayBusy[0]) return;
            vmDisplayBusy[0] = true;
            new Thread(() -> {
                StringBuilder acc = new StringBuilder();
                File base = new File(getExternalFilesDir(null), "vm");
                File priv = new File(getFilesDir(), "vm");
                File rom = findLocalRom(acc); // local-only: never downloads (that stays the separate, explicit "ROM 다운로드" flow)
                File disk = new File(base, "disk.img").isFile() ? new File(base, "disk.img") : new File(priv, "blank_disk.img");
                File aux = new File(base, "aux.img").isFile() ? new File(base, "aux.img") : new File(priv, "blank_aux.img");
                final String refusal;
                if (rom == null) {
                    refusal = "ROM이 없어 실행하지 않았습니다. 먼저 일반 또는 설치기 부팅 시험으로 ROM을 받아 두세요 (이 버튼은 다운로드하지 않습니다). 네트워크 요청은 하지 않았습니다.\n" + acc;
                } else if (!disk.isFile() || !aux.isFile()) {
                    refusal = "디스크 또는 aux 파일이 아직 없습니다(" + disk.getName() + ", " + aux.getName() + "). 이 화면은 저장장치를 만들지 않습니다. 먼저 일반 또는 설치기 부팅 시험을 한 번 실행해 파일을 만든 뒤 다시 누르세요.\n" + acc;
                } else {
                    refusal = null;
                }
                runOnUiThread(() -> {
                    vmDisplayBusy[0] = false;
                    if (refusal != null) { show(refusal); return; }
                    android.content.Intent i = new android.content.Intent(this, VmDisplayActivity.class);
                    i.putExtra("rom", rom.getAbsolutePath());
                    i.putExtra("disk", disk.getAbsolutePath());
                    i.putExtra("aux", aux.getAbsolutePath());
                    startActivity(i);
                });
            }).start();
        });
        root.addView(vmDisplayButton);
        final TextView vmDisplayNote = new TextView(this);
        vmDisplayNote.setText("기존 일반/설치기 부팅 시험이 이미 찾아 둔 ROM·디스크·AUX 경로를 그대로 전달합니다. 셋 중 하나라도 없으면 아무것도 만들지 않고 실행을 거부합니다. 실제로 시작되는지는 VmRunnerLauncher의 활성화 여부가 따로 결정합니다.");
        vmDisplayNote.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        root.addView(vmDisplayNote);
        // [A-G4] The G4-track counterpart of [A] above. Whether this can ever start a process is decided
        // entirely by VmRunnerG4Launcher.startEnabled(), checked first thing in VmDisplayG4Activity.onCreate()
        // before anything else is read or touched -- this button's own job is only to LOCATE what G4 needs
        // (rom/disk/aux, same ones the normal-boot and [A] buttons already use; the IPSW already downloaded by
        // 'IPSW 다운로드'; the ECID already created by a prior installer/G-series run) and hand their paths on as
        // Intent extras, or refuse outright if any is missing -- it never downloads, creates, or generates any
        // of them itself. workdir is the one exception: a scratch directory for G4's own restore work files,
        // separate from the existing G4 install-diagnostic button's own workdir (so the two distinct G4
        // binaries never share one), created here the same way that button already creates its own.
        final Button vmDisplayG4Button = new Button(this);
        vmDisplayG4Button.setText(VmRunnerG4Launcher.startEnabled()
                ? "[A-G4] G4 VM 화면(실행 활성 — 실제 Apple 서버 요청)"
                : "[A-G4] G4 VM 화면(이 빌드에서는 실행 비활성)");
        final boolean[] vmDisplayG4Busy = {false};
        vmDisplayG4Button.setOnClickListener(v -> {
            if (vmDisplayG4Busy[0]) return;
            vmDisplayG4Busy[0] = true;
            new Thread(() -> {
                StringBuilder acc = new StringBuilder();
                File base = new File(getExternalFilesDir(null), "vm");
                File priv = new File(getFilesDir(), "vm");
                File rom = findLocalRom(acc); // local-only: never downloads
                File disk = new File(base, "disk.img").isFile() ? new File(base, "disk.img") : new File(priv, "blank_disk.img");
                File aux = new File(base, "aux.img").isFile() ? new File(base, "aux.img") : new File(priv, "blank_aux.img");
                File ipsw = new File(ipswDir(), "UniversalMac_15.6.1_24G90_Restore.ipsw"); // never downloads
                File ecidFile = new File(priv, VmEcid.FILE);
                final String refusal; final String ecidHex; final File workdir;
                if (rom == null) {
                    refusal = "ROM이 없어 실행하지 않았습니다. 먼저 일반 또는 설치기 부팅 시험으로 ROM을 받아 두세요 (이 버튼은 다운로드하지 않습니다). 네트워크 요청은 하지 않았습니다.\n" + acc;
                    ecidHex = null; workdir = null;
                } else if (!disk.isFile() || !aux.isFile()) {
                    refusal = "디스크 또는 aux 파일이 아직 없습니다(" + disk.getName() + ", " + aux.getName() + "). 이 화면은 저장장치를 만들지 않습니다. 먼저 일반 또는 설치기 부팅 시험을 한 번 실행해 파일을 만든 뒤 다시 누르세요.\n" + acc;
                    ecidHex = null; workdir = null;
                } else if (!ipsw.isFile()) {
                    refusal = "받아 둔 IPSW가 없습니다(" + ipsw.getName() + "). 'IPSW 다운로드'로 먼저 받으세요. 이 화면은 다운로드하지 않습니다.\n" + acc;
                    ecidHex = null; workdir = null;
                } else if (!ecidFile.isFile()) {
                    refusal = "이 VM의 ECID 파일이 아직 없습니다(" + VmEcid.FILE + "). 이 화면은 ECID를 만들지 않습니다. 먼저 설치기 또는 G0/G2/G3/G4/G5/G6 부팅 시험을 한 번 실행하세요.\n" + acc;
                    ecidHex = null; workdir = null;
                } else {
                    VmEcid.Result er = VmEcid.loadOrCreate(priv); // the file above already exists, so this only loads it
                    if (er.status != VmEcid.Status.LOADED) {
                        refusal = "ECID 파일을 읽지 못했습니다(" + er.detail + "). 이 화면은 ECID를 만들지 않습니다.\n" + acc;
                        ecidHex = null; workdir = null;
                    } else {
                        refusal = null;
                        ecidHex = String.format("0x%x", er.value);
                        workdir = new File(getFilesDir(), "rs_g4ui"); // this binary's own scratch directory, never shared with the other G4 binary's "rs_g4"
                        workdir.mkdirs();
                    }
                }
                final File romF = rom, diskF = disk, auxF = aux, ipswF = ipsw;
                runOnUiThread(() -> {
                    vmDisplayG4Busy[0] = false;
                    if (refusal != null) { show(refusal); return; }
                    android.content.Intent i = new android.content.Intent(this, VmDisplayG4Activity.class);
                    i.putExtra("rom", romF.getAbsolutePath());
                    i.putExtra("disk", diskF.getAbsolutePath());
                    i.putExtra("aux", auxF.getAbsolutePath());
                    i.putExtra("ipsw", ipswF.getAbsolutePath());
                    i.putExtra("ecid", ecidHex);
                    i.putExtra("workdir", workdir.getAbsolutePath());
                    startActivity(i);
                });
            }).start();
        });
        root.addView(vmDisplayG4Button);
        final TextView vmDisplayG4Note = new TextView(this);
        vmDisplayG4Note.setText("기존 ROM·디스크·AUX·IPSW·ECID 경로를 그대로 전달합니다(아무것도 내려받거나 새로 만들지 않습니다; workdir만 이 화면 전용 빈 디렉터리를 새로 만듭니다). 실제로 시작되는지는 VmRunnerG4Launcher의 활성화 여부가 따로 결정합니다. "
                + (VmRunnerG4Launcher.startEnabled()
                        ? "이 빌드에서는 실행이 활성입니다 — 다섯 경로가 모두 있으면 이 화면을 여는 순간 실제 Apple 서명 서버에 요청을 보내고 가상 게스트를 DFU→Recovery→RecoveryOS까지 진행시킵니다(관찰 전용 모드 없음)."
                        : "이 빌드에서는 비활성입니다(화면을 열어도 아무 프로세스도 시작되지 않고 Apple 서버로 어떤 요청도 보내지 않습니다)."));
        vmDisplayG4Note.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        root.addView(vmDisplayG4Note);

        // Shows and exports vm/snapshot.bmp -- the one-shot capture G0-G6 and the normal/installer boot test all
        // write to the same shared path whenever --snapshot is given (host/vmrun.c's g_capture_screen()/the normal
        // path's own snap block). Reads nothing here; SnapshotViewActivity does its own existence/format checks.
        final Button snapshotViewButton = new Button(this);
        snapshotViewButton.setText("📷 최근 스냅샷 보기/내보내기");
        snapshotViewButton.setOnClickListener(v -> startActivity(new android.content.Intent(this, SnapshotViewActivity.class)));
        root.addView(snapshotViewButton);
        final TextView snapshotViewNote = new TextView(this);
        snapshotViewNote.setText("G0~G6 또는 일반/설치기 부팅 시험이 --snapshot으로 남긴 가장 최근 화면 캡처(PVG_FRAME 또는 BOOT_ARGS_FRAME)를 앱 안에서 바로 보여주고, 원하면 다운로드 폴더 등으로 내보냅니다(Android/data 폴더 접근 제한과 무관).");
        snapshotViewNote.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
        root.addView(snapshotViewNote);

        final Button toggle = new Button(this);
        toggle.setText("▶ 완료된 시험 펼치기 (끝난 시험 전부, 다시 쓰지 않음)");
        toggle.setOnClickListener(v -> {
            boolean open = done.getVisibility() != View.VISIBLE;
            done.setVisibility(open ? View.VISIBLE : View.GONE);
            toggle.setText(open ? "▼ 완료된 시험 접기" : "▶ 완료된 시험 펼치기 (끝난 시험 전부, 다시 쓰지 않음)");
        });
        root.addView(toggle);
        root.addView(done);

        cancelButton = new Button(this);
        cancelButton.setText("시험 취소 (다중 스레드·메모리)");
        cancelButton.setOnClickListener(v -> {
            cancelMt();
            Toast.makeText(this, "취소 요청함 (멈추면 앱 강제 종료)", Toast.LENGTH_SHORT).show();
        });
        root.addView(cancelButton);

        Button copy = new Button(this);
        copy.setText("결과 복사");
        copy.setOnClickListener(v -> copyResult());
        root.addView(copy);

        output = new TextView(this);
        output.setTypeface(Typeface.MONOSPACE);
        output.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        output.setTextIsSelectable(true);
        // The whole page scrolls (buttons and result together). Before, only the result box scrolled, and with this many buttons it was squeezed to nothing and the buttons
        // below the screen could not be reached.
        root.addView(output, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        // the same copy button under the result (the one above scrolls out of sight when a run brings the result into view), and a way back to the top
        Button copyBottom = new Button(this);
        copyBottom.setText("결과 복사");
        copyBottom.setOnClickListener(v -> copyResult());
        root.addView(copyBottom);
        Button toTop = new Button(this);
        toTop.setText("맨 위로");
        toTop.setOnClickListener(v -> pageScroll.smoothScrollTo(0, 0));
        root.addView(toTop);
        pageScroll = new ScrollView(this);
        pageScroll.setFillViewport(true);
        pageScroll.addView(root, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        setContentView(pageScroll);

        StringBuilder sb = new StringBuilder(deviceInfo());
        String crash = readFile(crashFile);
        String progress = readFile(progressFile);
        if (crash != null) {
            sb.append("\n이전 실행이 비정상 종료됨 (신호 기록):\n").append(crash);
        } else if (progress != null) {
            sb.append("\n이전 실행이 도중에 끝남. 마지막으로 시작한 단계 (원인은 알 수 없음):\n").append(progress);
        }
        //noinspection ResultOfMethodCallIgnored
        crashFile.delete();
        //noinspection ResultOfMethodCallIgnored
        progressFile.delete();
        sb.append("\n위쪽의 ROM 부팅 시험 버튼을 쓰세요. 이전에 끝난 시험은 \"완료된 시험 펼치기\" 안에 있습니다.\n");
        output.setText(sb.toString());
    }

    private String deviceInfo() {
        long page = -1;
        try {
            page = Os.sysconf(OsConstants._SC_PAGESIZE);
        } catch (Exception ignored) {
        }
        long build = 0;
        String sha = "?";
        try {
            android.content.pm.PackageInfo pi = getPackageManager().getPackageInfo(getPackageName(), 0);
            build = pi.getLongVersionCode();
            sha = pi.versionName;
        } catch (Exception ignored) {
        }
        return "빌드 번호: " + build + " (CI 실행 번호; 클수록 최신, 커밋 " + sha + ")\n기기: " + Build.MANUFACTURER + " " + Build.MODEL + "\n"
                + "Android " + Build.VERSION.RELEASE + " (API " + Build.VERSION.SDK_INT + ")\n"
                + "ABI: " + Build.SUPPORTED_ABIS[0] + ", 페이지 크기: " + page + "\n";
    }

    private String readFile(File f) {
        if (!f.exists() || f.length() == 0) return null;
        try (FileInputStream in = new FileInputStream(f)) {
            byte[] data = new byte[(int) Math.min(f.length(), 4096)];
            int n = in.read(data);
            return new String(data, 0, Math.max(n, 0), StandardCharsets.UTF_8);
        } catch (IOException e) {
            return null;
        }
    }

    private void show(String text) {
        runOnUiThread(() -> output.setText(deviceInfo() + "\n" + text));
    }

    /** The native test runs off the main thread, so a slow or stuck size cannot freeze the screen. */
    private void runNow() {
        if (running) return;
        running = true;
        runButton.setEnabled(false);
        new Thread(() -> {
            StringBuilder acc = new StringBuilder();
            boolean failed = false;
            for (int mib : SIZES_MIB) {
                show(acc + "실행 중: " + mib + " MiB ...\n");
                String r = runSize(mib, crashFile.getAbsolutePath(), progressFile.getAbsolutePath());
                acc.append(r).append('\n');
                show(acc.toString());
                if (!r.contains("RESULT: PASS")) {
                    failed = true;
                    break;
                }
            }
            //noinspection ResultOfMethodCallIgnored
            progressFile.delete();
            acc.append(failed ? "중단: 위 크기에서 실패했습니다.\n" : "모든 크기 통과 (매핑·3곳 실행·표본 페이지)\n");
            show(acc.toString());
            running = false;
            runOnUiThread(() -> runButton.setEnabled(true));
        }).start();
    }

    private void setButtons(boolean enabled) {
        if (!enabled) romSliceSlot.invalidate(RomSliceResultSlot.Reason.OTHER_RUN_STARTED);   // any run starting replaces what is on the screen: an earlier ROM-diagnostic result is no longer "what is shown"
        runOnUiThread(() -> {
            // a run starts: bring the result box into view once (the user can scroll away afterwards)
            if (!enabled && pageScroll != null && output != null) pageScroll.post(() -> pageScroll.smoothScrollTo(0, output.getTop()));
            runButton.setEnabled(enabled);
            mtButton.setEnabled(enabled);
            longButton.setEnabled(enabled);
            memButton.setEnabled(enabled);
            denseButton.setEnabled(enabled);
            reclaimButton.setEnabled(enabled);
            engineButton.setEnabled(enabled);
            bigVmButton.setEnabled(enabled);
            vmrunButton.setEnabled(enabled);
            romDiagButton.setEnabled(enabled);
            romSliceButton.setEnabled(enabled);
            romSliceCopyButton.setEnabled(enabled && romSliceSlot.copy() != null);
            romBranchButton.setEnabled(enabled);
            romAddrButton.setEnabled(enabled);
            romConstButton.setEnabled(enabled);
            romSlicePc.setEnabled(enabled);    // the fields stay as they were while a read or a search runs
            romSliceLen.setEnabled(enabled);
            romBranchTarget.setEnabled(enabled);
            romAddrTarget.setEnabled(enabled);
            romConstTarget.setEnabled(enabled);
            vmrunVerboseButton.setEnabled(enabled);
            installerVerboseButton.setEnabled(enabled);
            usbNormalButton.setEnabled(enabled);
            usbProbeButton.setEnabled(enabled);
            installerButton.setEnabled(enabled);
            diagProbeCheckBox.setEnabled(enabled);   // read fresh by the next runVmrun call; disabling it mid-run only prevents changing it, never clears it
            diagProbeCallerCheckBox.setEnabled(enabled);   // same contract as diagProbeCheckBox above
        });
    }

    /** Several threads run the patched branch while another rewrites it. Stages 1-4, or the long run (stage 5). */
    private void runMtNow(boolean longRun) {
        if (running) return;
        running = true;
        setButtons(false);
        beginMt(); // once per run of stages, so a cancel press is never lost between stages
        new Thread(() -> {
            StringBuilder acc = new StringBuilder();
            int[] stages = longRun ? new int[] {5} : new int[] {1, 2, 3, 4};
            int[] secs = longRun ? new int[] {60} : new int[] {3, 4, 0, 0};
            int fail = 0, incomplete = 0, unpinned = 0, pass = 0;
            boolean cancelled = false;
            for (int i = 0; i < stages.length && !cancelled; i++) {
                show(acc + "실행 중: 단계 " + stages[i] + " ...\n");
                String r = runMt(stages[i], secs[i], crashFile.getAbsolutePath(), progressFile.getAbsolutePath());
                acc.append(r).append('\n');
                show(acc.toString());
                if (r.contains("RESULT: PASS")) pass++;
                else if (r.contains("RESULT: CANCELLED")) cancelled = true;
                else if (r.contains("RESULT: INCOMPLETE")) incomplete++;
                else if (r.contains("RESULT: UNPINNED")) unpinned++;
                else fail++;
            }
            //noinspection ResultOfMethodCallIgnored
            progressFile.delete();
            acc.append("요약: PASS ").append(pass).append(", FAIL ").append(fail).append(", INCOMPLETE ").append(incomplete)
                    .append(", UNPINNED ").append(unpinned).append(cancelled ? ", 취소됨" : "").append('\n');
            acc.append("PASS는 이 기기·이 패치 형태에서 문제가 관찰되지 않았다는 뜻이며 증명이 아닙니다.\n");
            show(acc.toString());
            running = false;
            setButtons(true);
        }).start();
    }

    /** Guest RAM shapes: anonymous, memfd, file. kind 0 sparse (2-8 GiB), 1 dense (1 GiB really used), 2 reclaim (balloon stand-ins). */
    private void runMemNow(int kind) {
        if (running) return;
        running = true;
        setButtons(false);
        beginMt(); // clears the shared cancel request once per run
        final String dir = getFilesDir().getAbsolutePath();
        new Thread(() -> {
            StringBuilder acc = new StringBuilder();
            int pass = 0, mapFailed = 0, setupFailed = 0, unsupported = 0, skipped = 0, fail = 0;
            boolean cancelled = false;
            String[] names = {"anonymous", "memfd", "file"};
            if (kind == 0) {
                acc.append(runMem(2, 0, 0, dir, crashFile.getAbsolutePath(), progressFile.getAbsolutePath())).append('\n');
                show(acc.toString());
            }
            for (int type = 0; type < 3 && !cancelled; type++) {
                int[] sizes = kind == 0 ? new int[] {2, 4, 6, 8} : kind == 1 ? new int[] {1024} : new int[] {0};
                int mode = kind == 0 ? 0 : kind == 1 ? 1 : 3;
                for (int size : sizes) {
                    show(acc + "실행 중: " + names[type] + " ...\n");
                    String r = runMem(mode, type, size, dir, crashFile.getAbsolutePath(), progressFile.getAbsolutePath());
                    acc.append(r).append('\n');
                    show(acc.toString());
                    if (r.contains("RESULT: PASS")) pass++;
                    else if (r.contains("RESULT: CANCELLED")) {
                        cancelled = true;
                        break;
                    } else if (r.contains("RESULT: MAP_FAILED")) {
                        mapFailed++;
                        break; // larger sizes of this shape will not map either
                    } else if (r.contains("RESULT: SETUP_FAILED")) {
                        setupFailed++;
                        break;
                    } else if (r.contains("RESULT: UNSUPPORTED")) unsupported++;
                    else if (r.contains("RESULT: SKIPPED")) skipped++;
                    else fail++;
                }
            }
            //noinspection ResultOfMethodCallIgnored
            progressFile.delete();
            acc.append("요약: PASS ").append(pass).append(", MAP_FAILED ").append(mapFailed).append(", SETUP_FAILED ").append(setupFailed)
                    .append(", UNSUPPORTED ").append(unsupported).append(", SKIPPED ").append(skipped).append(", FAIL ").append(fail)
                    .append(cancelled ? ", 취소됨" : "").append('\n');
            acc.append(kind == 1
                    ? "실제 메모리를 사용한 시험입니다. 앱이 강제 종료되면 다음 실행 때 마지막 단계가 표시됩니다.\n"
                    : kind == 2
                    ? "반납 호출의 성공, 데이터, 메모리 사용량 변화는 따로 봅니다. 사용량이 줄지 않아도 실패가 아닙니다.\n"
                    : "PASS는 매핑과 표본 페이지가 동작했다는 뜻이며, 그만큼의 RAM을 쓸 수 있다는 뜻은 아닙니다.\n");
            show(acc.toString());
            running = false;
            setButtons(true);
        }).start();
    }

    /**
     * Runs the engine's own tests (built from core/ and host/ with the NDK) as separate processes. They sit in the
     * app's native library directory under lib*.so names. A separate process keeps the engine's signal handling
     * away from the app, and a crash there cannot take the app down.
     */
    private void runEngineNow() {
        runTests(new String[] {"mmu", "jit", "mem", "exc", "devices", "vm"}, null);
    }

    /** The VM test at the VM's default sizes (2048 MB RAM, 768 MB JIT): reports process memory too. */
    private void runBigVmNow() {
        runTests(new String[] {"vm"}, new String[] {"HV_TEST_BIG", "1"});
    }

    private void runTests(final String[] tests, final String[] extraEnv) {
        if (running) return;
        running = true;
        setButtons(false);
        final String libDir = getApplicationInfo().nativeLibraryDir;
        new Thread(() -> {
            StringBuilder acc = new StringBuilder();
            int ok = 0, failed = 0;
            for (String t : tests) {
                show(acc + "실행 중: test_" + t + " ...\n");
                File exe = new File(libDir, "libtest_" + t + ".so");
                acc.append("== test_").append(t).append(" ==\n");
                if (!exe.exists()) {
                    acc.append("  실행 파일 없음: ").append(exe).append("\n");
                    failed++;
                    continue;
                }
                try {
                    ProcessBuilder pb = new ProcessBuilder(exe.getAbsolutePath()).directory(getFilesDir()).redirectErrorStream(true);
                    pb.environment().put("HV_TEST_WORK", getFilesDir().getAbsolutePath()); // test_devices writes two small disk images
                    pb.environment().put("TMPDIR", getCacheDir().getAbsolutePath());
                    if (extraEnv != null) for (int e = 0; e + 1 < extraEnv.length; e += 2) pb.environment().put(extraEnv[e], extraEnv[e + 1]);
                    Process p = pb.start();
                    StringBuilder text = new StringBuilder();
                    Thread reader = new Thread(() -> {
                        try (java.io.BufferedReader br = new java.io.BufferedReader(new java.io.InputStreamReader(p.getInputStream()))) {
                            String line;
                            while ((line = br.readLine()) != null) {
                                synchronized (text) {
                                    text.append(line).append('\n');
                                }
                            }
                        } catch (IOException ignored) {
                        }
                    });
                    reader.start();
                    boolean done = p.waitFor(120, java.util.concurrent.TimeUnit.SECONDS);
                    if (!done) p.destroyForcibly();
                    reader.join(2000);
                    String out;
                    synchronized (text) {
                        out = text.toString();
                    }
                    // Only the lines that matter: failures, summaries, and anything that is not an "ok" line.
                    for (String line : out.split("\n")) {
                        if (!line.trim().endsWith(": ok")) acc.append("  ").append(line).append('\n');
                    }
                    int okLines = out.split(": ok", -1).length - 1;
                    if (okLines > 0) acc.append("  (\"ok\" 줄 ").append(okLines).append("개 생략)\n");
                    // The summary line ("N checks, M failures" and the like) must be there with N > 0 and M == 0.
                    java.util.regex.Matcher sm = java.util.regex.Pattern
                            .compile("^(\\d+) (?:checks|programs)\\b.*?(\\d+) failures", java.util.regex.Pattern.MULTILINE).matcher(out);
                    long total = -1, bad = -1;
                    while (sm.find()) {
                        total = Long.parseLong(sm.group(1));
                        bad = Long.parseLong(sm.group(2));
                    }
                    if (!done) {
                        acc.append("  RESULT: TIMEOUT (120 s)\n");
                        failed++;
                    } else if (p.exitValue() != 0) {
                        int code = p.exitValue();
                        acc.append("  RESULT: FAIL (exit code ").append(code).append(")");
                        if (code > 128) acc.append(" - 128 초과: 시그널 종료일 수 있음(").append(code - 128).append("번, 확정 아님)");
                        if (total < 0) acc.append(" - 요약 줄 없음(출력 버퍼가 비워지기 전에 종료됐을 수 있음)");
                        acc.append('\n');
                        failed++;
                    } else if (total <= 0 || bad != 0) {
                        acc.append("  RESULT: FAIL (종료 코드 0이지만 요약 줄이 없거나 검사 0건/실패 있음: 검사 ").append(total)
                                .append(", 실패 ").append(bad).append(")\n");
                        failed++;
                    } else {
                        acc.append("  RESULT: PASS (검사 ").append(total).append("건, 실패 0)\n");
                        ok++;
                    }
                } catch (Exception e) {
                    acc.append("  RESULT: FAIL (실행할 수 없음: ").append(e).append(")\n");
                    failed++;
                }
                show(acc.toString());
            }
            acc.append("요약: PASS ").append(ok).append(", FAIL ").append(failed).append('\n');
            acc.append("엔진의 번역 코드가 이 기기에서 실행된 결과입니다. 게스트 부팅과는 별개입니다.\n");
            show(acc.toString());
            running = false;
            setButtons(true);
        }).start();
    }


    /**
     * Runs host/vmrun.c on real files the user put in the app's external files dir, vm/rom.bin, disk.img, aux.img and an
     * optional config.txt ("ecid=0x..", "seed=0x..", "ram_mb=..", "cpus=..", "jit_mb=..", "seconds=..", "log=..").
     * Shows what vmrun prints: where CPU 0 is (pc, exception level, ESR/FAR) and why the machine stopped.
     */

    private static final String ROM_URL = "https://updates.cdn-apple.com/2024SummerFCS/fullrestores/062-52859/932E0A8F-6644-4759-82DA-F8FA8DEA806A/UniversalMac_14.6.1_23G93_Restore.ipsw";
    private static final long ROM_BLOCK_OFFSET = 5349700747L;
    private static final int ROM_BLOCK_LENGTH = 859848;
    /** True if the file is exactly the known AVPBooter ROM (size and SHA-256). The decision lives in VmRomCheck (shared with the [A-INST] report). */
    private static boolean isGenuineRom(File f) { return VmRomCheck.isGenuine(f); }

    /** One line about a ROM candidate: existence, size, SHA-256 verdict. Read-only: no network, nothing is created or deleted. */
    private static String romInfo(File f) { return VmRomCheck.info(f); }

    /**
     * A usable ROM without any network: the external vm/rom.bin if it is the genuine one, else the cached private copy if genuine.
     * A bad file is reported but never deleted here. Returns null if neither is usable.
     */
    private File findLocalRom(StringBuilder acc) {
        File ext = new File(new File(getExternalFilesDir(null), "vm"), "rom.bin");
        File internal = new File(new File(getFilesDir(), "vm"), "AVPBooter.vmapple2.bin");
        if (isGenuineRom(ext)) {
            acc.append("ROM: 외부 vm/rom.bin 사용 (크기·SHA-256 정상).\n");
            return ext;
        }
        if (ext.exists()) acc.append("ROM: 외부 vm/rom.bin이 정상 ROM이 아닙니다 (지우지 않음).\n");
        if (isGenuineRom(internal)) {
            acc.append("ROM: 앱 내부 저장본 사용 (크기·SHA-256 정상, 다시 받지 않음).\n");
            return internal;
        }
        if (internal.exists()) acc.append("ROM: 앱 내부 저장본이 정상 ROM이 아닙니다.\n");
        return null;
    }

    /**
     * Asks on the UI thread whether Apple's CDN may be contacted, and blocks the calling worker thread until the person answers
     * (never call on the UI thread). Not cancelable by tapping outside; no answer within 10 minutes counts as a refusal. Only a "yes" lets a request go out.
     */
    private boolean confirmRomDownload(StringBuilder acc) {
        final java.util.concurrent.CountDownLatch latch = new java.util.concurrent.CountDownLatch(1);
        final java.util.concurrent.atomic.AtomicInteger choice = new java.util.concurrent.atomic.AtomicInteger(0); // 0 waiting, 1 yes, 2 no/timeout; first writer wins
        final AlertDialog[] dlg = {null};
        show(acc + "ROM이 없습니다. 다운로드 허용 여부를 기다리는 중입니다 (아직 네트워크 요청 없음).\n");
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed()) { choice.compareAndSet(0, 2); latch.countDown(); return; }
            if (choice.get() != 0) return; // already timed out
            dlg[0] = new AlertDialog.Builder(this)
                    .setTitle("ROM 다운로드 확인")
                    .setMessage("사용할 수 있는 ROM(AVPBooter)이 없습니다.\n허용하면 Apple 서버(updates.cdn-apple.com)에 HTTP Range 요청 1건(약 840KB)을 보내 ROM을 받아 크기·SHA-256을 확인합니다. 거부하면 아무 요청도 하지 않고 중단합니다.")
                    .setCancelable(false)
                    .setPositiveButton("다운로드 허용", (d, w) -> { choice.compareAndSet(0, 1); latch.countDown(); })
                    .setNegativeButton("거부", (d, w) -> { choice.compareAndSet(0, 2); latch.countDown(); })
                    .show();
        });
        try {
            if (!latch.await(10, java.util.concurrent.TimeUnit.MINUTES) && choice.compareAndSet(0, 2)) {
                acc.append("ROM 다운로드: 10분간 응답이 없어 거부로 처리했습니다.\n");
                runOnUiThread(() -> { if (dlg[0] != null && dlg[0].isShowing()) dlg[0].dismiss(); });
            }
        } catch (InterruptedException e) {
            choice.compareAndSet(0, 2);
            Thread.currentThread().interrupt();
        }
        boolean yes = choice.get() == 1;
        acc.append(yes ? "ROM 다운로드: 사용자가 허용했습니다.\n" : "ROM 다운로드: 허용되지 않았습니다.\n");
        return yes;
    }

    /** ROM diagnostic button: reports both candidates, read-only (no network, no file created or deleted). */
    private void runRomDiagnostic() {
        if (running) return;
        running = true;
        setButtons(false);
        new Thread(() -> {
            StringBuilder acc = new StringBuilder("ROM 진단 (읽기 전용: 네트워크·파일 생성·삭제 없음)\n");
            try {
                File ext = new File(new File(getExternalFilesDir(null), "vm"), "rom.bin");
                File internal = new File(new File(getFilesDir(), "vm"), "AVPBooter.vmapple2.bin");
                acc.append("외부 ").append(ext).append(": ").append(romInfo(ext)).append('\n');
                acc.append("내부 ").append(internal).append(": ").append(romInfo(internal)).append('\n');
                StringBuilder pick = new StringBuilder();
                File use = findLocalRom(pick);
                acc.append(use == null ? "→ 지금 실행하면: 사용할 ROM 없음, 다운로드 확인 대화상자가 뜹니다 (허용해야만 Apple 요청).\n"
                        : "→ 지금 실행하면: " + use + " 사용, 네트워크 요청 없음.\n");
            } catch (Exception e) {
                acc.append("진단 오류: ").append(e).append('\n');
            }
            show(acc.toString());
            running = false;
            setButtons(true);
        }).start();
    }

    /**
     * Any ROM-diagnostic field (PC, length, search target) was edited (UI thread): the result for the old values is wiped whichever request it
     * belonged to (the two requests share one result area), and if it was on the screen a one-line notice replaces it.
     */
    private void onRomDiagInputChanged() {
        boolean wasShown = romSliceSlot.invalidate(RomSliceResultSlot.Reason.INPUT_CHANGED);
        if (romSliceCopyButton != null) romSliceCopyButton.setEnabled(false);
        if (wasShown) show(ROM_DIAG_STALE_NOTICE);
    }

    private static final String ROM_DIAG_STALE_NOTICE = "진단 입력값이 변경되어 이전 결과를 지웠습니다. 다시 실행해 주십시오.\n";

    /** What a ROM-diagnostic request computes on its worker thread: the screen text and the copy text (null when there is nothing to copy). */
    private interface RomDiagWork { String[] run(File internalRom); }

    /**
     * Reads the slice the two fields name from the app's own ROM copy (and only that one). The worker thread only reads the file and builds the
     * texts; what is shown, the run state and the buttons are settled on the UI thread, by whether the request is still the current one.
     */
    private void runRomSlice() {
        if (running) return;
        final String pc = romSlicePc.getText().toString(), len = romSliceLen.getText().toString();   // read on the UI thread
        startRomDiag("ROM 구간 읽기 오류: ", rom -> {
            RomSlice.Result r = ROM_SLICE.read(rom, pc, len);
            return new String[] { RomSlice.screenText(r), RomSlice.copyText(r) };
        });
    }

    /**
     * Searches the whole app-own ROM for direct B/BL branches to the target address in the field and shows their addresses (no ROM bytes). Same
     * request flow as the slice reader. A refused search and a search with no hit are different results: a refusal shows its reason, no hit shows "0건".
     */
    private void runRomBranch() {
        if (running) return;
        final String target = romBranchTarget.getText().toString();   // read on the UI thread
        startRomDiag("직접 분기 참조 검색 오류: ", rom -> {
            RomBranchFinder.Result r = ROM_BRANCH.find(rom, target);
            return new String[] { RomBranchFinder.screenText(r), RomBranchFinder.copyText(r) };
        });
    }

    /**
     * Searches the whole app-own ROM for the ADRP words that build the page of the address in the field and for the ADD/LDR/STR candidates
     * right after them (addresses and register numbers only, no ROM bytes). Same request flow as the other two; a refusal shows its reason, no hit shows "0건".
     */
    private void runRomAddr() {
        if (running) return;
        final String target = romAddrTarget.getText().toString();   // read on the UI thread
        startRomDiag("주소 참조 검색 오류: ", rom -> {
            AddrRefFinder.Result r = ROM_ADDR.find(rom, target);
            return new String[] { AddrRefFinder.screenText(r), AddrRefFinder.copyText(r) };
        });
    }

    /**
     * Searches the whole app-own ROM for the target 32-bit value as raw little-endian data bytes, and as an adjacent MOVZ→MOVK instruction
     * pair on one register (addresses and register numbers only, no ROM bytes). Same request flow as the other three; a refusal shows its
     * reason, no hit shows "0건".
     */
    private void runRomConst() {
        if (running) return;
        final String target = romConstTarget.getText().toString();   // read on the UI thread
        startRomDiag("상수 생성 검색 오류: ", rom -> {
            ConstFinder.Result r = ROM_CONST.find(rom, target);
            return new String[] { ConstFinder.screenText(r), ConstFinder.copyText(r) };
        });
    }

    /**
     * The one request flow of the ROM diagnostics (UI thread). Contract this relies on (keep it true when adding code): every path that starts a
     * run checks "if (running) return;" before it sets running and calls setButtons(false), so no other run can start while a diagnostic request
     * is in flight; and a request calls publish() exactly once. So DISCARDED_SILENT does not occur on the normal path; if it ever does, the
     * request leaves running and the buttons to whoever owns them.
     */
    private void startRomDiag(final String errorTitle, final RomDiagWork work) {
        running = true;
        setButtons(false);                                   // wipes an earlier result ...
        final long gen = romSliceSlot.begin();               // ... and only then starts this request (the other order would void it)
        new Thread(() -> {
            String text, copy = null;
            try {
                File internal = new File(new File(getFilesDir(), "vm"), "AVPBooter.vmapple2.bin");
                String[] out = work.run(internal);
                text = out[0];
                copy = out[1];
            } catch (Exception e) {
                text = errorTitle + e + "\n";
            }
            final String screenText = text, copyText = copy;
            runOnUiThread(() -> {
                RomSliceResultSlot.Publish p = romSliceSlot.publish(gen, screenText, copyText);
                if (p == RomSliceResultSlot.Publish.ACCEPTED) show(screenText);
                else if (p == RomSliceResultSlot.Publish.DISCARDED_NOTICE) show(ROM_DIAG_STALE_NOTICE);
                if (p != RomSliceResultSlot.Publish.DISCARDED_SILENT) {   // silent: another run or a newer request owns the run state and the buttons
                    running = false;
                    setButtons(true);
                }
            });
        }).start();
    }

    /** Only on the user's tap: puts the last shown result (slice bytes or branch addresses, no path) on the clipboard. */
    private void copyRomDiag() {
        String t = romSliceSlot.copy();
        if (t == null) return;
        ClipboardManager cm = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
        if (cm == null) return;
        cm.setPrimaryClip(ClipData.newPlainText("ROM diagnostic", t));
        Toast.makeText(this, "표시된 결과를 복사했습니다", Toast.LENGTH_SHORT).show();
    }

    /**
     * The AVPBooter ROM in the app's private folder: the cached one if its size and SHA-256 are right, else downloaded from
     * Apple (one HTTP Range request for the 859,848 bytes that hold it, as Henge's iOS app does) and unpacked by
     * libromextract.so. Each failure has its own message in acc. Returns null on failure.
     */
    private File ensureRom(StringBuilder acc) {
        File dir = new File(getFilesDir(), "vm");
        dir.mkdirs();
        File rom = new File(dir, "AVPBooter.vmapple2.bin");
        if (isGenuineRom(rom)) {
            acc.append("ROM: 저장된 파일의 크기와 SHA-256이 맞습니다 (다시 받지 않음).\n");
            return rom;
        }
        if (rom.exists()) {
            acc.append("ROM: 저장된 파일이 맞지 않아 지우고 다시 받습니다.\n");
            rom.delete();
        }
        File block = new File(getCacheDir(), "rom_block.bin");
        String failure = "응답 없음";
        boolean got = false;
        for (int attempt = 1; attempt <= 3 && !got; attempt++) {
            java.net.HttpURLConnection c = null;
            try {
                c = (java.net.HttpURLConnection) new java.net.URL(ROM_URL).openConnection();
                c.setConnectTimeout(20000);
                c.setReadTimeout(30000);
                c.setRequestProperty("Range", "bytes=" + ROM_BLOCK_OFFSET + "-" + (ROM_BLOCK_OFFSET + ROM_BLOCK_LENGTH - 1));
                int status = c.getResponseCode();
                if (status != 206) {
                    failure = "HTTP 상태 " + status + " (206 아님: Range 요청이 받아들여지지 않음)";
                } else {
                    long total = 0;
                    try (java.io.InputStream in = c.getInputStream(); java.io.FileOutputStream out = new java.io.FileOutputStream(block)) {
                        byte[] buf = new byte[65536];
                        int n;
                        while ((n = in.read(buf)) > 0) {
                            out.write(buf, 0, n);
                            total += n;
                        }
                    }
                    if (total != ROM_BLOCK_LENGTH) failure = "받은 바이트 " + total + " (기대 " + ROM_BLOCK_LENGTH + ")";
                    else got = true;
                }
            } catch (SecurityException e) {
                acc.append("ROM 다운로드 중단: 앱에 네트워크 권한(INTERNET)이 없습니다 (재시도하지 않음): ").append(e).append('\n');
                return null;
            } catch (Exception e) {
                failure = "네트워크 오류: " + e;
            } finally {
                if (c != null) c.disconnect();
            }
            if (!got) {
                acc.append("ROM 다운로드 ").append(attempt).append("/3 실패: ").append(failure).append('\n');
                try { Thread.sleep(attempt * 1000L); } catch (InterruptedException ignored) { }
            }
        }
        if (!got) return null;
        acc.append("ROM: 859,848바이트 받음 (HTTP 206).\n");
        try {
            File exe = new File(getApplicationInfo().nativeLibraryDir, "libromextract.so");
            if (!exe.exists()) {
                acc.append("ROM 추출기(libromextract.so)가 이 APK에 없습니다.\n");
                return null;
            }
            Process p = new ProcessBuilder(exe.getAbsolutePath(), block.getAbsolutePath(), rom.getAbsolutePath()).redirectErrorStream(true).start();
            String out = new String(readAll(p.getInputStream()), StandardCharsets.UTF_8);
            int rc = p.waitFor();
            acc.append(out);
            if (rc != 0 || !isGenuineRom(rom)) {
                String why;
                switch (rc) {
                    case 3: why = "받은 조각의 크기가 다릅니다"; break;
                    case 4: why = "LZFSE 해제 실패"; break;
                    case 5: why = "내부 리소스 포크 형식 오류"; break;
                    case 6: why = "LZVN 해제 실패"; break;
                    case 7: why = "크기 또는 SHA-256 불일치 (받은 데이터가 예상한 ROM이 아님)"; break;
                    default: why = "추출기 종료 코드 " + rc;
                }
                acc.append("ROM 추출 실패: ").append(why).append('\n');
                rom.delete();
                return null;
            }
            acc.append("ROM: 추출 성공, 크기와 SHA-256 확인됨.\n");
            return rom;
        } catch (Exception e) {
            acc.append("ROM 추출 중 오류: ").append(e).append('\n');
            return null;
        } finally {
            block.delete();
        }
    }

    private static byte[] readAll(java.io.InputStream in) throws IOException {
        java.io.ByteArrayOutputStream bo = new java.io.ByteArrayOutputStream();
        byte[] buf = new byte[8192];
        int n;
        while ((n = in.read(buf)) > 0) bo.write(buf, 0, n);
        return bo.toByteArray();
    }

    private void runVmrunNow() {
        runVmrun(false);
    }

    /** installer=true boots the ROM in DFU (installer) mode. Both modes use new blank disk/aux files each time and log PSCI calls. */
    private void runVmrun(final boolean installer) {
        runVmrun(installer, false);
    }

    /** irecv=true (needs installer): the program with libirecovery in it opens the virtual USB device through the library (--irecv-probe instead of --usb-probe). */
    private void runVmrun(final boolean installer, final boolean irecv) {
        runVmrun(installer, irecv, false);
    }

    /** dnload=true (needs installer): --dnload-probe, stage A0-A2 of the DFU download test (host/dnload_probe.h), run by the same program as irecv. */
    private void runVmrun(final boolean installer, final boolean irecvIn, final boolean dnload) {
        runVmrun(installer, irecvIn, dnload, 2);
    }

    /** a3=true (with dnload): --dnload-probe-a3, A0-A2 and then one GET_STATUS. */
    private void runVmrun(final boolean installer, final boolean irecvIn, final boolean dnload, final boolean a3) {
        runVmrun(installer, irecvIn, dnload, a3 ? 3 : 2);
    }

    /** stage (with dnload): 2 = --dnload-probe (A0-A2), 3 = --dnload-probe-a3 (+ one GET_STATUS), 4 = --dnload-probe-a4 (+ one ABORT and one GET_STATE),
        6 = --dnload-probe-a6 (same A0-A5; if that ends in a session change with the guest back online, one read-only re-discovery, see host/dnload_probe.h). */
    private void runVmrun(final boolean installer, final boolean irecvIn, final boolean dnload, final int stage) {
        final boolean tss = tssMode;
        tssMode = false;
        final boolean tssLpol = tssLpolMode;
        tssLpolMode = false;
        final boolean usbN = usbNormalMode;
        usbNormalMode = false;
        final boolean usbP = usbProbeMode;
        usbProbeMode = false;
        final boolean verbose = verboseMode || usbN;
        verboseMode = false;
        final boolean pf = preflightMode;
        final boolean pfA = preflightStageA;
        preflightMode = false;
        preflightStageA = false;
        final boolean g0 = g0Mode;
        g0Mode = false;
        final boolean g2 = g2Mode;
        g2Mode = false;
        final boolean g3 = g3Mode;
        g3Mode = false;
        final boolean g4 = g4Mode;
        g4Mode = false;
        final boolean g5 = g5Mode;
        g5Mode = false;
        final boolean g6 = g6Mode;
        g6Mode = false;
        final boolean irecv = irecvIn;
        // HV_DIAG_PROBE / HV_DIAG_PROBE_CALLER (host/vmrun.c diag_probe_install): read-only diagnostic logging, normal-boot family only.
        // Read here (not consumed/cleared, unlike the one-shot mode flags above) so each checkbox reflects "next normal-boot run", not "next run of any kind".
        final boolean diag = !installer && !tss && !tssLpol && !pf && !g0 && !g2 && !g3 && !g4 && !g5 && !g6 && !irecv && !dnload && diagProbeCheckBox != null && diagProbeCheckBox.isChecked();
        final boolean diagCaller = !installer && !tss && !tssLpol && !pf && !g0 && !g2 && !g3 && !g4 && !g5 && !g6 && !irecv && !dnload && diagProbeCallerCheckBox != null && diagProbeCallerCheckBox.isChecked();
        if (running) return;
        running = true;
        setButtons(false);
        final String libDir = getApplicationInfo().nativeLibraryDir;
        new Thread(() -> {
            StringBuilder acc = new StringBuilder();
            try {
                File base = new File(getExternalFilesDir(null), "vm");
                File rom = new File(base, "rom.bin"); // a ROM placed here is used as it is; otherwise the app fetches and checks its own
                // disk and aux: the ones in that folder if present, else blank ones in the app's private folder (made by vmrun)
                File priv = new File(getFilesDir(), "vm"); // created only once a ROM is settled (a refused download changes no files)
                File disk = new File(base, "disk.img").exists() ? new File(base, "disk.img") : new File(priv, "blank_disk.img");
                File aux = new File(base, "aux.img").exists() ? new File(base, "aux.img") : new File(priv, "blank_aux.img");
                acc.append("폴더: ").append(base).append('\n');
                File exe = new File(libDir, g6 ? "libvmrung6.so" : g5 ? "libvmrung5.so" : g4 ? "libvmrung4.so" : g3 ? "libvmrung3.so" : g2 ? "libvmrung2.so" : g0 ? "libvmrung0.so" : pf ? "libvmrunpreflight.so" : tssLpol ? "libvmruntsslpol.so" : tss ? "libvmruntss.so" : irecv || dnload ? "libvmrunirecv.so" : "libvmrun.so");
                final File pfIpsw = new File(ipswDir(), "UniversalMac_15.6.1_24G90_Restore.ipsw");
                if (!exe.exists()) acc.append(g6 ? "G6 시험용 vmrun이 이 APK에 없습니다(빌드 실패). 아무것도 전송하지 않았습니다.\n" : g5 ? "G5 시험용 vmrun이 이 APK에 없습니다(빌드 실패). 아무것도 전송하지 않았습니다.\n" : g4 ? "G4 시험용 vmrun이 이 APK에 없습니다(빌드 실패). 아무것도 전송하지 않았습니다.\n" : g3 ? "G3 시험용 vmrun이 이 APK에 없습니다(빌드 실패). 아무것도 전송하지 않았습니다.\n" : g2 ? "G2 시험용 vmrun이 이 APK에 없습니다(빌드 실패). 아무것도 전송하지 않았습니다.\n" : g0 ? "G0 시험용 vmrun이 이 APK에 없습니다(빌드 실패). 아무것도 하지 않았습니다.\n" : pf ? "복원 도구가 들어간 vmrun이 이 APK에 없습니다(빌드 실패). 아무것도 하지 않았습니다.\n" : tssLpol ? "TSS 연쇄 시험용 vmrun이 이 APK에 없습니다(빌드 실패). 아무것도 전송하지 않았습니다.\n" : tss ? "TSS 시험용 vmrun이 이 APK에 없습니다(빌드 실패). 아무것도 전송하지 않았습니다.\n" : irecv || dnload ? "libirecovery가 들어간 vmrun이 이 APK에 없습니다(빌드 실패).\n" : "vmrun 실행 파일이 이 APK에 없습니다.\n");
                else if ((pf || g0 || g2 || g3 || g4 || g5 || g6) && !pfIpsw.isFile()) acc.append("받아 둔 IPSW가 없습니다(").append(pfIpsw.getName()).append("). 'IPSW 다운로드'로 먼저 받으세요. 아무것도 하지 않았습니다.\n");
                else if ((g0 || g2 || g3 || g4 || g5 || g6) && (!disk.isFile() || !aux.isFile())) acc.append("디스크 또는 aux 파일이 아직 없습니다(").append(disk.getName()).append(", ").append(aux.getName()).append("). G0/G2/G3/G4/G5/G6는 저장장치를 만들지 않습니다. 먼저 일반 또는 설치기 부팅 시험을 한 번 실행해 파일을 만든 뒤 다시 누르세요. 아무것도 하지 않았습니다.\n");
                else if ((rom = findLocalRom(acc)) == null && !confirmRomDownload(acc)) {
                    acc.append("ROM이 없어 실행하지 않았습니다. 네트워크 요청은 하지 않았습니다.\n");
                } else if (rom == null && (rom = ensureRom(acc)) == null) {
                    acc.append("ROM을 준비하지 못해 실행하지 않았습니다. 위 메시지가 사유입니다 (다시 묻지 않고 종료).\n");
                    base.mkdirs();
                } else {
                    priv.mkdirs();
                    java.util.Map<String, String> cfg = new java.util.HashMap<>();
                    File cf = new File(base, "config.txt");
                    if (cf.exists()) {
                        try (java.io.BufferedReader br = new java.io.BufferedReader(new java.io.FileReader(cf))) {
                            String line;
                            while ((line = br.readLine()) != null) {
                                int eq = line.indexOf('=');
                                if (eq > 0 && !line.trim().startsWith("#")) cfg.put(line.substring(0, eq).trim(), line.substring(eq + 1).trim());
                            }
                        }
                    }
                    java.util.List<String> cmd = new java.util.ArrayList<>();
                    cmd.add(exe.getAbsolutePath());
                    cmd.add("--rom"); cmd.add(rom.getAbsolutePath());
                    cmd.add("--disk"); cmd.add(disk.getAbsolutePath());
                    cmd.add("--aux"); cmd.add(aux.getAbsolutePath());
                    if (!g0 && !g2 && !g3 && !g4 && !g5 && !g6) { cmd.add("--make-blank"); cmd.add("--recreate-blank"); cmd.add("--psci-log"); } // G0/G2/G3/G4/G5/G6 never create, recreate or remove storage
                    if (g0) { File g0Work = new File(getFilesDir(), "rs_g0"); g0Work.mkdirs(); cmd.add("--install-g0"); cmd.add(pfIpsw.getAbsolutePath()); cmd.add("--workdir"); cmd.add(g0Work.getAbsolutePath()); }
                    if (g2) { File g2Work = new File(getFilesDir(), "rs_g2"); g2Work.mkdirs(); cmd.add("--install-g2"); cmd.add(pfIpsw.getAbsolutePath()); cmd.add("--workdir"); cmd.add(g2Work.getAbsolutePath()); }
                    if (g3) { File g3Work = new File(getFilesDir(), "rs_g3"); g3Work.mkdirs(); cmd.add("--install-g3"); cmd.add(pfIpsw.getAbsolutePath()); cmd.add("--workdir"); cmd.add(g3Work.getAbsolutePath()); }
                    if (g4) { File g4Work = new File(getFilesDir(), "rs_g4"); g4Work.mkdirs(); cmd.add("--install-g4"); cmd.add(pfIpsw.getAbsolutePath()); cmd.add("--workdir"); cmd.add(g4Work.getAbsolutePath()); }
                    if (g5) { File g5Work = new File(getFilesDir(), "rs_g5"); g5Work.mkdirs(); cmd.add("--install-g5"); cmd.add(pfIpsw.getAbsolutePath()); cmd.add("--workdir"); cmd.add(g5Work.getAbsolutePath()); }
                    if (g6) { File g6Work = new File(getFilesDir(), "rs_g6"); g6Work.mkdirs(); cmd.add("--install-g6"); cmd.add(pfIpsw.getAbsolutePath()); cmd.add("--workdir"); cmd.add(g6Work.getAbsolutePath()); }
                    if (pf) { File pfWork = new File(getFilesDir(), "rs_pf"); pfWork.mkdirs(); cmd.add("--restore-preflight"); cmd.add(pfIpsw.getAbsolutePath()); if (pfA) cmd.add("--restore-preflight-stop-a"); cmd.add("--workdir"); cmd.add(pfWork.getAbsolutePath()); }
                    if (installer && !pf && !g0 && !g2 && !g3 && !g4 && !g5 && !g6) cmd.add(tssLpol ? "--tss-probe-lpol" : tss ? "--tss-probe" : dnload ? (stage >= 6 ? "--dnload-probe-a6" : stage >= 4 ? "--dnload-probe-a4" : stage == 3 ? "--dnload-probe-a3" : "--dnload-probe") : irecv ? "--irecv-probe" : "--usb-probe");
                    else if (usbP && !pf && !g0 && !g2 && !g3 && !g4 && !g5 && !g6) cmd.add("--usb-probe"); // new button: installer stays 0; only --usb-probe is added (never --irecv-probe/--dnload-probe/--tss-probe)
                    if (installer || (!usbN && "1".equals(cfg.get("installer")))) cmd.add("--installer"); // the USB experiment must stay a normal boot
                    if (usbP) cfg.put("seconds", "5"); // same polling-loop risk as usbN, plus a little extra time for the probe's reset+descriptor exchange and any ROM reaction after
                    else if (usbN) cfg.put("seconds", "3"); // the normal boot ended after 10 ms; with the USB port it may sit in a polling loop printing ~1M lines/s
                    if (verbose) cfg.put("log", "3"); // after config.txt was read: log=3 replaces any config value, so --log is passed once
                    acc.append(g6 ? "모드: G6 Reverse Proxy + 복원 옵션 구성 (install 경로, Reverse Proxy 연결·옵션 plist 구성까지, 복원 시작 명령 전, 저장장치 읽기 전용)\n" : g5 ? "모드: G5 restored 핸드셰이크 (install 경로, restored 연결·HardwareInfo 조회·BBTicket 복사까지, 복원 시작 명령 전, 저장장치 읽기 전용)\n" : g4 ? "모드: G4 서명 + RecoveryOS 진입 (install 경로, RecoveryOS 구성요소 전송 + MODE_RESTORE 확인까지, 저장장치 읽기 전용)\n" : g3 ? "모드: G3 서명 + 펌웨어 전송 (install 경로, DFU→Recovery 재접속까지, 저장장치 읽기 전용)\n" : g2 ? "모드: G2 복원 진입점 + 실제 Apple 서명 요청 (install 경로, 실제 TSS 응답까지, 저장장치 읽기 전용)\n" : g0 ? "모드: G0 복원 진입점 시험 (install 경로, 정지점 A, 저장장치 읽기 전용)\n" : installer ? (verbose ? "모드: 설치기(DFU) 부팅 (상세 로그 log=3)\n" : "모드: 설치기(DFU) 부팅\n") : usbP ? "모드: 일반 부팅 + USB 프로브 (시험, installer=0, --usb-probe로 리셋·디스크립터 조회 수행, log=3, 5초)\n" : usbN ? "모드: 일반 부팅 + USB 장치만 노출 (시험, installer=0, run_installer 0, log=3, 3초)\n" : verbose ? "모드: 일반 부팅 (상세 로그 log=3)\n" : "모드: 일반 부팅\n");
                    if (diag) acc.append("진단: HV_DIAG_PROBE=1 (읽기 전용, 이 실행에만 적용)\n");
                    if (diagCaller) acc.append("진단: HV_DIAG_PROBE_CALLER=1 (읽기 전용, 이 실행에만 적용)\n");
                    if (diag && diagCaller) acc.append("주의: 두 진단을 동시에 켰습니다 — 엔진이 둘 다 설치하지 않고 충돌 메시지만 출력합니다 (부팅은 정상 진행).\n");
                    Long vmEcid = null;
                    if ((g0 || g2 || g3 || g4 || g5 || g6) && !cfg.containsKey("ecid") && !new File(priv, VmEcid.FILE).isFile()) {
                        acc.append("이 VM의 ECID 파일이 아직 없습니다. G0/G2/G3/G4/G5/G6는 ECID를 만들지 않습니다. 먼저 설치기 부팅 시험을 한 번 실행하세요. 아무것도 하지 않았습니다.\n");
                        show(acc.toString()); running = false; setButtons(true); return;
                    }
                    if (installer && !cfg.containsKey("ecid")) {
                        VmEcid.Result er = VmEcid.loadOrCreate(priv);
                        switch (er.status) {
                            case CREATED: acc.append("이 VM의 ECID를 새로 만들어 ").append(er.detail).append("에 저장했습니다.\n"); break;
                            case LOADED: acc.append("기존 ECID를 ").append(er.detail).append("에서 읽음").append(tss || tssLpol || pf || g0 || g2 || g3 || g4 || g5 || g6 ? " (값은 표시하지 않음)" : ": " + String.format("0x%x", er.value)).append('\n'); break;
                            default:
                                acc.append("ECID를 쓸 수 없어 멈춥니다(파일은 바꾸지 않았습니다): ").append(er.detail)
                                   .append(er.status == VmEcid.Status.CORRUPT ? " — 내용을 확인하고, 버리려면 직접 지운 뒤 다시 누르세요.\n" : "\n");
                                show(acc.toString()); running = false; setButtons(true); return;
                        }
                        vmEcid = er.value;
                        cfg.put("ecid", String.format("0x%x", vmEcid));
                    }
                    String[][] map = {{"ecid", "--ecid"}, {"seed", "--seed"}, {"ram_mb", "--ram-mb"}, {"cpus", "--cpus"},
                            {"jit_mb", "--jit-mb"}, {"seconds", "--seconds"}, {"log", "--log"}, {"aux_offset", "--aux-offset"}};
                    for (String[] m : map) if (cfg.containsKey(m[0])) { cmd.add(m[1]); cmd.add(cfg.get(m[0])); }
                    File snap = new File(getExternalFilesDir(null), "vm/snapshot.bmp");
                    cmd.add("--snapshot"); cmd.add(snap.getAbsolutePath());
                    java.util.List<String> shown = new java.util.ArrayList<>(cmd);
                    if (tss || tssLpol || pf || g0 || g2 || g3 || g4 || g5 || g6) for (int k = 0; k + 1 < shown.size(); k++) if (shown.get(k).equals("--ecid")) shown.set(k + 1, "(표시 안 함)");
                    acc.append("명령: ").append(android.text.TextUtils.join(" ", shown)).append('\n');
                    show(acc.toString());
                    ProcessBuilder pb = new ProcessBuilder(cmd).directory(getFilesDir()).redirectErrorStream(true);
                    pb.environment().put("TMPDIR", getCacheDir().getAbsolutePath());
                    if (usbN) pb.environment().put("HV_USB_ON_NORMAL", "1"); // this one run only; the engine's default boot is unchanged
                    // HV_DIAG_PROBE / HV_DIAG_PROBE_CALLER: read-only diagnostic logging (host/vmrun.c diag_probe_install). Both are already
                    // false for installer/restore/TSS/G0/G2/G3/G4/irecv/dnload runs regardless of either checkbox (computed above). Each is explicitly
                    // removed when off, in case this process ever inherited one from its own environment. Checking both at once is not blocked
                    // here: the engine itself refuses to install either and prints a conflict message instead (acc already warned about this above).
                    if (diag) pb.environment().put("HV_DIAG_PROBE", "1");
                    else pb.environment().remove("HV_DIAG_PROBE");
                    if (diagCaller) pb.environment().put("HV_DIAG_PROBE_CALLER", "1");
                    else pb.environment().remove("HV_DIAG_PROBE_CALLER");
                    Process p = pb.start();
                    // Output handling: the reader never stops reading (a full pipe would stall vmrun). It keeps (a) text: every line except the high-volume
                    // trace kinds, which the summaries below scan, (b) the last 200 lines of everything for the screen, (c) the whole output in a log file
                    // (not for the Apple-facing tss/preflight modes: nothing from those runs is stored), and updates the screen at most every 300 ms.
                    final StringBuilder text = new StringBuilder();
                    final java.util.ArrayDeque<String> ring = new java.util.ArrayDeque<>();
                    final long[] counts = {0, 0}; // lines read, bytes written to the log file
                    final boolean[] textFull = {false};
                    final java.util.ArrayList<String> g0Kept = new java.util.ArrayList<>();   // G0 only: the result lines for the verdict, kept apart from text (2 MB cap) and the screen ring
                    final boolean[] g0Overflow = {false};
                    final java.util.ArrayList<String> g2Kept = new java.util.ArrayList<>();   // G2 only: same idea as g0Kept
                    final boolean[] g2Overflow = {false};
                    final java.util.ArrayList<String> g3Kept = new java.util.ArrayList<>();   // G3 only: same idea as g0Kept
                    final boolean[] g3Overflow = {false};
                    final java.util.ArrayList<String> g4Kept = new java.util.ArrayList<>();   // G4 only: same idea as g0Kept
                    final boolean[] g4Overflow = {false};
                    final java.util.ArrayList<String> g5Kept = new java.util.ArrayList<>();   // G5 only: same idea as g0Kept
                    final boolean[] g5Overflow = {false};
                    final java.util.ArrayList<String> g6Kept = new java.util.ArrayList<>();   // G6 only: same idea as g0Kept
                    final boolean[] g6Overflow = {false};
                    final RunLog runLog = (tss || tssLpol || pf || g0 || g2 || g3 || g4 || g5 || g6) ? null : RunLog.open(this, (installer ? "installer" : irecv ? "irecv" : dnload ? "dnload" : usbP ? "normal_usb_probe" : usbN ? "normal_usb" : "normal") + (verbose ? "_log3" : ""), acc.toString());
                    if (runLog != null && runLog.note != null) acc.append(runLog.note).append('\n');
                    final java.util.concurrent.atomic.AtomicBoolean uiPending = new java.util.concurrent.atomic.AtomicBoolean(false);
                    Thread reader = new Thread(() -> {
                        long lastUi = 0;
                        try (java.io.BufferedReader br = new java.io.BufferedReader(new java.io.InputStreamReader(p.getInputStream()))) {
                            String line;
                            while ((line = br.readLine()) != null) {
                                synchronized (text) {
                                    counts[0]++;
                                    if (runLog != null) runLog.write(line);
                                    if (g0) {
                                        String kl = line.endsWith("\r") ? line.substring(0, line.length() - 1) : line;
                                        if (G0Verdict.isKept(kl)) { if (g0Kept.size() < G0Verdict.MAX_KEPT) g0Kept.add(kl); else g0Overflow[0] = true; }
                                    }
                                    if (g2) {
                                        String kl = line.endsWith("\r") ? line.substring(0, line.length() - 1) : line;
                                        if (G2Verdict.isKept(kl)) { if (g2Kept.size() < G2Verdict.MAX_KEPT) g2Kept.add(kl); else g2Overflow[0] = true; }
                                    }
                                    if (g3) {
                                        String kl = line.endsWith("\r") ? line.substring(0, line.length() - 1) : line;
                                        if (G3Verdict.isKept(kl)) { if (g3Kept.size() < G3Verdict.MAX_KEPT) g3Kept.add(kl); else g3Overflow[0] = true; }
                                    }
                                    if (g4) {
                                        String kl = line.endsWith("\r") ? line.substring(0, line.length() - 1) : line;
                                        if (G4Verdict.isKept(kl)) { if (g4Kept.size() < G4Verdict.MAX_KEPT) g4Kept.add(kl); else g4Overflow[0] = true; }
                                    }
                                    if (g5) {
                                        String kl = line.endsWith("\r") ? line.substring(0, line.length() - 1) : line;
                                        if (G5Verdict.isKept(kl)) { if (g5Kept.size() < G5Verdict.MAX_KEPT) g5Kept.add(kl); else g5Overflow[0] = true; }
                                    }
                                    if (g6) {
                                        String kl = line.endsWith("\r") ? line.substring(0, line.length() - 1) : line;
                                        if (G6Verdict.isKept(kl)) { if (g6Kept.size() < G6Verdict.MAX_KEPT) g6Kept.add(kl); else g6Overflow[0] = true; }
                                    }
                                    if (!isTraceNoise(line)) {
                                        if (text.length() < 2_000_000) text.append(line).append('\n');
                                        else if (!textFull[0]) { textFull[0] = true; text.append("(요약용 보관 상한 2MB에 도달: 이후 줄은 화면 최근 줄과 로그 파일에만 있습니다)\n"); }
                                    }
                                    ring.addLast(line);
                                    if (ring.size() > 200) ring.removeFirst();
                                }
                                long now = System.currentTimeMillis();
                                if (now - lastUi >= 300 && uiPending.compareAndSet(false, true)) {
                                    lastUi = now;
                                    final String view;
                                    synchronized (text) { view = acc + (counts[0] > ring.size() ? "(진행 중: 전체 " + counts[0] + "줄 중 최근 " + ring.size() + "줄만 표시)\n" : "") + String.join("\n", ring) + "\n"; }
                                    runOnUiThread(() -> { output.setText(deviceInfo() + "\n" + view); uiPending.set(false); });
                                }
                            }
                        } catch (IOException ignored) {
                        }
                    });
                    reader.start();
                    double secs = 30;
                    try { if (cfg.containsKey("seconds")) secs = Double.parseDouble(cfg.get("seconds")); } catch (NumberFormatException ignored) { }
                    if (pf && secs < 150) secs = 150;
                    if ((g0 || g2 || g3) && secs < 260) secs = 260; // up to 60 s for the guest on the bus, 120 s for the run, 20 s after a cancel request
                    if (g4 && secs < 460) secs = 460; // G3's own budget plus recovery_enter_restore()'s <=30s wait and idevicerestore.c's own separate <=300s MODE_RESTORE wait
                    if (g5 && secs < 500) secs = 500; // G4's own budget plus the extra restored round-trips (the handshake, HardwareInfo, SavedDebugInfo) before reaching stop D
                    if (g6 && secs < 560) secs = 560; // must exceed vmrun.c's own 460s G6 wait cap by a safety margin, as G5's 500s floor exceeds its 400s cap
                    boolean done = p.waitFor((long) secs + 60, java.util.concurrent.TimeUnit.SECONDS);
                    boolean killConfirmed = true;
                    if (!done) { p.destroyForcibly(); if (g0 || g2 || g3 || g4 || g5 || g6) killConfirmed = p.waitFor(5, java.util.concurrent.TimeUnit.SECONDS); } // a kill request is not a confirmed end
                    reader.join((g0 || g2 || g3 || g4 || g5 || g6) ? 5000 : 2000);
                    final boolean readerUnfinished = reader.isAlive();
                    final int bodyStart;
                    synchronized (text) {
                        if (counts[0] > 400) {
                            acc.append("(출력 전체 ").append(counts[0]).append("줄 중 마지막 ").append(ring.size()).append("줄만 화면에 표시합니다.")
                               .append(runLog != null && runLog.ok() ? " 전체는 로그 파일에 있습니다.)\n" : " 전체 로그 파일은 저장되지 못했습니다.)\n").append(String.join("\n", ring)).append('\n');
                        } else {
                            acc.append(text);
                        }
                        bodyStart = acc.length();
                    }
                    if (!done) acc.append((g0 || g2 || g3 || g4 || g5 || g6) ? (g6 ? "G6" : g5 ? "G5" : g4 ? "G4" : g3 ? "G3" : g2 ? "G2" : "G0") + " FAILED: 제한 시간 초과로 프로세스 강제 종료를 요청했습니다(destroyForcibly). 프로세스 종료 확인: " + (killConfirmed ? "확인됨" : "5초 안에 확인하지 못함")
                                            + ". 복원 세션 및 자원 정리 완료 여부는 확인하지 못했습니다 — 통과가 아닙니다.\n" : "vmrun이 제한 시간 안에 끝나지 않아 강제 종료했습니다.\n");
                    else acc.append("vmrun 종료 코드: ").append(p.exitValue()).append(p.exitValue() > 128 ? " (128 초과: 시그널 종료일 수 있음, 확정 아님)" : "").append('\n');
                    if (installer && !dnload && !tss && !tssLpol && !pf && !g0 && !g2 && !g3 && !g4 && !g5 && !g6) { // the dnload probe does not read the DFU string, so there is nothing to compare
                        String want = cfg.containsKey("ecid") ? cfg.get("ecid") : "0";
                        try {
                            String w = String.format("%016X", Long.decode(want));
                            java.util.regex.Matcher mm = java.util.regex.Pattern.compile("ECID:([0-9A-Fa-f]{16})").matcher(text);
                            String got = mm.find() ? mm.group(1).toUpperCase() : null;
                            acc.append("DFU 문자열 ECID 확인: 설정 ").append(w).append(" / DFU ").append(got == null ? "(읽지 못함)" : got)
                               .append(w.equals(got) ? " → 일치 (ECID 전달만 확인, Apple 서명 수용은 별개)\n" : " → 불일치 또는 미확인\n");
                        } catch (NumberFormatException ex) {
                            acc.append("config.txt의 ecid 값을 해석하지 못했습니다: ").append(want).append('\n');
                        }
                    }
                    if (dnload) {
                        StringBuilder sum = new StringBuilder();
                        for (String ln : text.toString().split("\n")) if (ln.startsWith("dnload probe:")) sum.append(ln).append('\n');
                        acc.append(sum.length() > 0 ? "\n— 요약 (dnload probe 줄 전체) —\n" + sum : "\n— dnload probe 줄이 없습니다: 시험이 시작되지 못했습니다 —\n");
                    }
                    if (pf) {
                        StringBuilder sum = new StringBuilder();
                        for (String ln : text.toString().split("\n")) if (ln.startsWith("restore preflight")) sum.append(ln).append('\n');
                        acc.append(sum.length() > 0 ? "\n— 요약 (restore preflight 줄 전체) —\n" + sum : "\n— restore preflight 줄이 없습니다: 시험이 시작되지 못했습니다 —\n");
                    }
                    if (g0) {
                        StringBuilder sum = new StringBuilder();
                        for (String ln : text.toString().split("\n")) if (ln.startsWith("install g0") || ln.startsWith("vmrun RESULT") || ln.startsWith("install: final result")) sum.append(ln).append('\n');
                        acc.append(sum.length() > 0 ? "\n— 요약 (G0 줄 전체) —\n" + sum : "\n— G0 줄이 없습니다: 시험이 시작되지 못했습니다 —\n");
                        String kept;
                        synchronized (text) { kept = String.join("\n", g0Kept); }
                        G0Verdict.Result gv = G0Verdict.evaluate(kept, !done, done ? p.exitValue() : -1, g0Overflow[0], readerUnfinished);
                        String label = gv.kind == G0Verdict.Kind.PASS ? "통과 (g0_passed)" : gv.kind == G0Verdict.Kind.PARTIAL_PASS ? "부분 통과 (g0_passed_metadata_only)" : gv.kind == G0Verdict.Kind.FAILED ? "실패" : "판정 없음";
                        acc.append("G0 최종 판정: ").append(label).append(" — ").append(gv.text).append('\n');
                    }
                    if (g2) {
                        StringBuilder sum = new StringBuilder();
                        for (String ln : text.toString().split("\n")) if (ln.startsWith("install g2") || ln.startsWith("vmrun RESULT") || ln.startsWith("install: final result")) sum.append(ln).append('\n');
                        acc.append(sum.length() > 0 ? "\n— 요약 (G2 줄 전체) —\n" + sum : "\n— G2 줄이 없습니다: 시험이 시작되지 못했습니다 —\n");
                        String kept;
                        synchronized (text) { kept = String.join("\n", g2Kept); }
                        G2Verdict.Result gv = G2Verdict.evaluate(kept, !done, done ? p.exitValue() : -1, g2Overflow[0], readerUnfinished);
                        String label = gv.kind == G2Verdict.Kind.PASS ? "통과 (g2_passed)" : gv.kind == G2Verdict.Kind.PARTIAL_PASS ? "부분 통과 (g2_passed_metadata_only)" : gv.kind == G2Verdict.Kind.FAILED ? "실패" : "판정 없음";
                        acc.append("G2 최종 판정: ").append(label).append(" — ").append(gv.text).append(" (이것은 복원 성공을 뜻하지 않습니다)\n");
                    }
                    if (g3) {
                        StringBuilder sum = new StringBuilder();
                        for (String ln : text.toString().split("\n")) if (ln.startsWith("install g3") || ln.startsWith("vmrun RESULT") || ln.startsWith("install: final result")) sum.append(ln).append('\n');
                        acc.append(sum.length() > 0 ? "\n— 요약 (G3 줄 전체) —\n" + sum : "\n— G3 줄이 없습니다: 시험이 시작되지 못했습니다 —\n");
                        String kept;
                        synchronized (text) { kept = String.join("\n", g3Kept); }
                        G3Verdict.Result gv = G3Verdict.evaluate(kept, !done, done ? p.exitValue() : -1, g3Overflow[0], readerUnfinished);
                        String label = gv.kind == G3Verdict.Kind.PASS ? "통과 (g3_passed)" : gv.kind == G3Verdict.Kind.PARTIAL_PASS ? "부분 통과 (g3_passed_metadata_only)" : gv.kind == G3Verdict.Kind.FAILED ? "실패" : "판정 없음";
                        acc.append("G3 최종 판정: ").append(label).append(" — ").append(gv.text).append(" (이것은 복원 성공을 뜻하지 않습니다)\n");
                    }
                    if (g4) {
                        StringBuilder sum = new StringBuilder();
                        for (String ln : text.toString().split("\n")) if (ln.startsWith("install g4") || ln.startsWith("vmrun RESULT") || ln.startsWith("install: final result")) sum.append(ln).append('\n');
                        acc.append(sum.length() > 0 ? "\n— 요약 (G4 줄 전체) —\n" + sum : "\n— G4 줄이 없습니다: 시험이 시작되지 못했습니다 —\n");
                        String kept;
                        synchronized (text) { kept = String.join("\n", g4Kept); }
                        G4Verdict.Result gv = G4Verdict.evaluate(kept, !done, done ? p.exitValue() : -1, g4Overflow[0], readerUnfinished);
                        String label = gv.kind == G4Verdict.Kind.PASS ? "통과 (g4_passed)" : gv.kind == G4Verdict.Kind.PARTIAL_PASS ? "부분 통과 (g4_passed_metadata_only)" : gv.kind == G4Verdict.Kind.FAILED ? "실패" : "판정 없음";
                        acc.append("G4 최종 판정: ").append(label).append(" — ").append(gv.text).append(" (이것은 복원 성공을 뜻하지 않습니다)\n");
                    }
                    if (g5) {
                        StringBuilder sum = new StringBuilder();
                        for (String ln : text.toString().split("\n")) if (ln.startsWith("install g5") || ln.startsWith("vmrun RESULT") || ln.startsWith("install: final result")) sum.append(ln).append('\n');
                        acc.append(sum.length() > 0 ? "\n— 요약 (G5 줄 전체) —\n" + sum : "\n— G5 줄이 없습니다: 시험이 시작되지 못했습니다 —\n");
                        String kept;
                        synchronized (text) { kept = String.join("\n", g5Kept); }
                        G5Verdict.Result gv = G5Verdict.evaluate(kept, !done, done ? p.exitValue() : -1, g5Overflow[0], readerUnfinished);
                        String label = gv.kind == G5Verdict.Kind.PASS ? "통과 (g5_passed)" : gv.kind == G5Verdict.Kind.PARTIAL_PASS ? "부분 통과 (g5_passed_metadata_only)" : gv.kind == G5Verdict.Kind.FAILED ? "실패" : "판정 없음";
                        acc.append("G5 최종 판정: ").append(label).append(" — ").append(gv.text).append(" (이것은 복원 성공을 뜻하지 않습니다)\n");
                    }
                    if (g6) {
                        StringBuilder sum = new StringBuilder();
                        for (String ln : text.toString().split("\n")) if (ln.startsWith("install g6") || ln.startsWith("vmrun RESULT") || ln.startsWith("install: final result")) sum.append(ln).append('\n');
                        acc.append(sum.length() > 0 ? "\n— 요약 (G6 줄 전체) —\n" + sum : "\n— G6 줄이 없습니다: 시험이 시작되지 못했습니다 —\n");
                        String kept;
                        synchronized (text) { kept = String.join("\n", g6Kept); }
                        G6Verdict.Result gv = G6Verdict.evaluate(kept, !done, done ? p.exitValue() : -1, g6Overflow[0], readerUnfinished);
                        String label = gv.kind == G6Verdict.Kind.PASS ? "통과 (g6_passed)" : gv.kind == G6Verdict.Kind.PARTIAL_PASS ? "부분 통과 (g6_passed_metadata_only)" : gv.kind == G6Verdict.Kind.FAILED ? "실패" : "판정 없음";
                        acc.append("G6 최종 판정: ").append(label).append(" — ").append(gv.text).append(" (이것은 복원 성공을 뜻하지 않습니다)\n");
                    }
                    if (irecv) {
                        String all = text.toString();
                        int a = all.indexOf("irecv probe: ===== result =====");
                        int b = all.indexOf("irecv probe: done");
                        if (a >= 0) {
                            int e = b >= a ? all.indexOf('\n', b) : -1;
                            acc.append("\n— 요약 —\n").append(all, a, e > 0 ? e : all.length()).append('\n');
                        } else {
                            acc.append("\n— 요약 없음: 시험이 결과 표까지 가지 못했습니다(위 irecv probe 줄 참고) —\n");
                        }
                    }
                    acc.append("이 출력은 게스트가 부팅했다는 증거가 아닙니다. pc/el/esr 줄과 종료 사유를 확인하세요.\n");
                    if (runLog != null) {
                        runLog.write("--- 종료 요약 ---");
                        runLog.write(acc.substring(bodyStart));
                        String where = runLog.finish(counts[0]);
                        acc.append(where).append('\n');
                    }
                }
            } catch (Exception e) {
                acc.append("실행 오류: ").append(e).append('\n');
            }
            show(acc.toString());
            running = false;
            setButtons(true);
        }).start();
    }

    /** High-volume trace kinds printed by vmrun --log 3: kept out of the summary text (they still go to the log file and the last-200-lines view). */
    private static boolean isTraceNoise(String l) {
        return l.startsWith("mmio ") || l.startsWith("mrs ") || l.startsWith("msr ") || l.startsWith("tlbi") || l.startsWith("svc #")
                || l.startsWith("exception type") || l.startsWith("bdif ") || l.startsWith("    x");
    }

    /**
     * One run's full output through MediaStore (no permission, no dependency), written as it comes in and never truncated mid-run: the text is split, a
     * whole line at a time, across part001.log, part002.log, ... (20 MB each) under Download/HengeProbeLogs/vmrun_<mode>_<time>/, so a line is never cut
     * across two files. A 200 MB total cap (10 parts) stops a run that never ends from filling the disk; a note is written at that point, and the caller
     * keeps reading the process output either way. When the run ends, finish() closes the last part, reads all the parts back and writes them into a
     * single Download/HengeProbeLogs/vmrun_<mode>_<time>.zip (one file to pick, nothing to reassemble), then deletes the now-redundant parts. If zipping
     * itself fails, the parts are left in place (nothing lost) and finish() says so instead of naming the zip. At most the 5 newest vmrun_*.zip (and any
     * vmrun_*.log left over from this class's previous single-file version) in that folder are kept; nothing else is touched. Every failure only disables
     * the file: the run goes on.
     */
    private static final class RunLog {
        static final long PART_CAP = 20L * 1024 * 1024;   // one part file
        static final long TOTAL_CAP = 200L * 1024 * 1024; // the whole run, across every part (worst case 10 parts)
        static final String DIR = "Download/HengeProbeLogs/";
        String note;
        private final android.content.ContentResolver cr;
        private String runName; // "vmrun_<mode>_<time>", no extension -- also the zip's basename
        private String runDir;  // DIR + runName + "/", where the parts live until they are zipped
        private int partNo;
        private android.net.Uri partUri;
        private java.io.OutputStream os;
        private long partBytes, totalBytes;
        private final java.util.List<String> partNames = new java.util.ArrayList<>(); // in write order, for the zip
        private final java.util.List<android.net.Uri> partUris = new java.util.ArrayList<>(); // same order, same count -- the Uri insert() gave each part
        private boolean capped, failed;

        private RunLog(android.content.ContentResolver cr) { this.cr = cr; }

        boolean ok() { return partUri != null && !failed; }

        static RunLog open(Context c, String mode, String header) {
            RunLog r = new RunLog(c.getContentResolver());
            try {
                r.rotate();
            } catch (Exception e) {
                r.note = "이전 로그 정리 실패(시험은 계속): " + e;
            }
            r.runName = "vmrun_" + mode + "_" + new java.text.SimpleDateFormat("yyyyMMdd-HHmmss", java.util.Locale.US).format(new java.util.Date());
            r.runDir = DIR + r.runName + "/";
            try {
                r.openPart(1);
                r.write(header);
                r.note = (r.note == null ? "" : r.note + "\n") + "전체 로그 저장 위치: " + DIR + r.runName + ".zip (끝나면 표시됩니다; 그 전까지는 20MB씩 나눠 기록합니다)";
            } catch (Exception e) {
                r.failed = true;
                r.note = (r.note == null ? "" : r.note + "\n") + "로그 파일을 만들지 못했습니다(시험은 계속, 화면에는 최근 200줄): " + e;
            }
            return r;
        }

        /** Closes and publishes the current part (if any), then opens part n under runDir as the new current part. */
        private void openPart(int n) throws IOException {
            if (os != null) { os.close(); publish(partUri); }
            partNo = n;
            String name = String.format(java.util.Locale.US, "part%03d.log", n);
            android.content.ContentValues cv = new android.content.ContentValues();
            cv.put(android.provider.MediaStore.MediaColumns.DISPLAY_NAME, name);
            cv.put(android.provider.MediaStore.MediaColumns.MIME_TYPE, "text/plain");
            cv.put(android.provider.MediaStore.MediaColumns.RELATIVE_PATH, runDir);
            cv.put(android.provider.MediaStore.MediaColumns.IS_PENDING, 1);
            partUri = cr.insert(android.provider.MediaStore.Downloads.EXTERNAL_CONTENT_URI, cv);
            if (partUri == null) throw new IOException("insert returned null");
            os = new java.io.BufferedOutputStream(cr.openOutputStream(partUri), 65536);
            partBytes = 0;
            partNames.add(name);
            partUris.add(partUri); // held directly -- zipAndCleanup() must not re-find this by querying MediaStore later
        }

        private void publish(android.net.Uri u) {
            try {
                android.content.ContentValues cv = new android.content.ContentValues();
                cv.put(android.provider.MediaStore.MediaColumns.IS_PENDING, 0);
                cr.update(u, cv, null, null);
            } catch (Exception ignored) { /* best-effort: a part left pending is still readable by this app's own zip step below */ }
        }

        /** Keep the 4 newest vmrun_*.zip (or, from before this class zipped runs, vmrun_*.log) of this app directly under DIR, so with the new one there
         *  are 5. This does not see a run's own in-progress part*.log files (they live one level deeper, under DIR+runName+"/") -- those are cleaned up by
         *  zipAndCleanup() once the run ends; if zipping itself fails they are deliberately left behind instead of deleted, so rotation never touches them. */
        private void rotate() {
            android.os.Bundle q = new android.os.Bundle();
            q.putString(android.content.ContentResolver.QUERY_ARG_SQL_SELECTION, "relative_path=? AND (_display_name LIKE ? OR _display_name LIKE ?)");
            q.putStringArray(android.content.ContentResolver.QUERY_ARG_SQL_SELECTION_ARGS, new String[]{DIR, "vmrun_%.zip", "vmrun_%.log"});
            q.putString(android.content.ContentResolver.QUERY_ARG_SQL_SORT_ORDER, "date_added DESC, _id DESC");
            if (Build.VERSION.SDK_INT >= 31) q.putInt(android.provider.MediaStore.QUERY_ARG_MATCH_PENDING, android.provider.MediaStore.MATCH_INCLUDE);
            java.util.List<android.net.Uri> old = new java.util.ArrayList<>();
            try (android.database.Cursor cur = cr.query(android.provider.MediaStore.Downloads.EXTERNAL_CONTENT_URI, new String[]{android.provider.MediaStore.MediaColumns._ID}, q, null)) {
                int i = 0;
                while (cur != null && cur.moveToNext()) {
                    if (++i > 4) old.add(android.content.ContentUris.withAppendedId(android.provider.MediaStore.Downloads.EXTERNAL_CONTENT_URI, cur.getLong(0)));
                }
            }
            for (android.net.Uri u : old) cr.delete(u, null, null);
        }

        void write(String line) {
            if (failed) return;
            try {
                if (capped) return;
                byte[] b = (line + "\n").getBytes(StandardCharsets.UTF_8);
                if (totalBytes + b.length > TOTAL_CAP) {
                    capped = true;
                    byte[] n = "[로그 총 상한 200MB에 도달: 이후 줄은 기록하지 않았습니다]\n".getBytes(StandardCharsets.UTF_8);
                    os.write(n); partBytes += n.length; totalBytes += n.length;
                    return;
                }
                if (partBytes + b.length > PART_CAP) openPart(partNo + 1); // roll over whole lines only -- never splits one across parts
                os.write(b);
                partBytes += b.length;
                totalBytes += b.length;
            } catch (IOException e) {
                failed = true;
            }
        }

        /** Closes the last part, bundles every part of this run into one zip, and returns one line saying where the result is (or why not). */
        String finish(long lines) {
            if (partUri == null) return "전체 로그 파일: 저장되지 않음";
            try {
                if (os != null) os.close();
                publish(partUri);
            } catch (Exception e) {
                return "전체 로그 파일 마무리 실패: " + e;
            }
            String sizeNote = totalBytes + "바이트" + (capped ? ", 200MB 총 상한에서 잘림" : "") + (failed ? ", 기록 중 오류로 일부만 저장" : "");
            try {
                zipAndCleanup();
                return "전체 로그 파일: " + DIR + runName + ".zip (" + lines + "줄, " + sizeNote + ", part 파일 " + partNames.size() + "개를 하나로 묶음)";
            } catch (Exception e) {
                return "전체 로그: 하나로 묶지 못해 조각 그대로 둠(" + e + "): " + DIR + runName + "/ 안의 part*.log " + partNames.size() + "개 (" + lines + "줄, " + sizeNote + ")";
            }
        }

        /** Zips every part of this run into one DIR+runName+".zip", then deletes the now-redundant parts. Uses the Uri each part's own insert() returned
         *  (held in partUris, same order/count as partNames) rather than re-finding parts afterward by querying MediaStore -- an earlier version did that
         *  re-query and it could silently match nothing on a real device (no exception, just zero entries written), producing a "successful" empty zip. */
        private void zipAndCleanup() throws IOException {
            android.content.ContentValues cv = new android.content.ContentValues();
            cv.put(android.provider.MediaStore.MediaColumns.DISPLAY_NAME, runName + ".zip");
            cv.put(android.provider.MediaStore.MediaColumns.MIME_TYPE, "application/zip");
            cv.put(android.provider.MediaStore.MediaColumns.RELATIVE_PATH, DIR);
            cv.put(android.provider.MediaStore.MediaColumns.IS_PENDING, 1);
            android.net.Uri zipUri = cr.insert(android.provider.MediaStore.Downloads.EXTERNAL_CONTENT_URI, cv);
            if (zipUri == null) throw new IOException("zip insert returned null");
            int written = 0;
            try (java.util.zip.ZipOutputStream zos = new java.util.zip.ZipOutputStream(new java.io.BufferedOutputStream(cr.openOutputStream(zipUri), 65536))) {
                for (int i = 0; i < partNames.size(); i++) {
                    android.net.Uri u = partUris.get(i);
                    zos.putNextEntry(new java.util.zip.ZipEntry(partNames.get(i)));
                    try (java.io.InputStream in = cr.openInputStream(u)) {
                        if (in != null) {
                            byte[] buf = new byte[65536];
                            int n;
                            while ((n = in.read(buf)) > 0) zos.write(buf, 0, n);
                        }
                    }
                    zos.closeEntry();
                    written++;
                }
            }
            if (written == 0) throw new IOException("no parts were written into the zip (partNames was empty)");
            android.content.ContentValues done = new android.content.ContentValues();
            done.put(android.provider.MediaStore.MediaColumns.IS_PENDING, 0);
            cr.update(zipUri, done, null, null);
            for (android.net.Uri u : partUris) cr.delete(u, null, null); // the zip now holds everything they held; drop the loose parts
        }
    }

    /** Runs librestoreselftest.so (tests/test_restore_stack.c: the whole restore stack started the way the app starts it) three times, each with an IPSW that
     *  cannot be restored: a path that does not exist, 4 KB of random bytes, a zip without BuildManifest. Pass = exit 0, usbmuxd answered a ListDevices on the
     *  loopback socket, and the restore ended in a clean failure (RESTORE_RESULT=-1). No network, no device, no Apple server. */
    private void runRestoreSelftest() {
        if (running) return;
        running = true;
        setButtons(false);
        final String libDir = getApplicationInfo().nativeLibraryDir;
        new Thread(() -> {
            StringBuilder acc = new StringBuilder();
            try {
                File exe = new File(libDir, "librestoreselftest.so");
                if (!exe.exists()) {
                    acc.append("복원 도구 자체 시험 프로그램이 이 APK에 없습니다(빌드 실패).\n");
                } else {
                    File work = new File(getFilesDir(), "rs");
                    File w = new File(work, "w");
                    w.mkdirs();
                    File bad = new File(work, "bad.ipsw");
                    byte[] rnd = new byte[4096];
                    new java.security.SecureRandom().nextBytes(rnd);
                    try (java.io.FileOutputStream fo = new java.io.FileOutputStream(bad)) { fo.write(rnd); }
                    File nom = new File(work, "nomanifest.ipsw");
                    try (java.util.zip.ZipOutputStream zo = new java.util.zip.ZipOutputStream(new java.io.FileOutputStream(nom))) {
                        zo.putNextEntry(new java.util.zip.ZipEntry("readme.txt"));
                        zo.write("x".getBytes(StandardCharsets.UTF_8));
                        zo.closeEntry();
                    }
                    File[] inputs = {new File(work, "missing.ipsw"), bad, nom};
                    String[] names = {"없는 파일", "무작위 4KB", "BuildManifest 없는 zip"};
                    int passed = 0;
                    for (int i = 0; i < inputs.length; i++) {
                        ProcessBuilder pb = new ProcessBuilder(exe.getAbsolutePath(), inputs[i].getAbsolutePath(), w.getAbsolutePath()).directory(getFilesDir()).redirectErrorStream(true);
                        pb.environment().put("TMPDIR", getCacheDir().getAbsolutePath());
                        Process p = pb.start();
                        StringBuilder out = new StringBuilder();
                        Thread rd = new Thread(() -> {
                            try (java.io.BufferedReader br = new java.io.BufferedReader(new java.io.InputStreamReader(p.getInputStream()))) {
                                String line;
                                while ((line = br.readLine()) != null) synchronized (out) { out.append(line).append('\n'); }
                            } catch (IOException ignored) { }
                        });
                        rd.start();
                        boolean done = p.waitFor(90, java.util.concurrent.TimeUnit.SECONDS);
                        if (!done) p.destroyForcibly();
                        rd.join(2000);
                        String o;
                        synchronized (out) { o = out.toString(); }
                        int code = done ? p.exitValue() : -999;
                        boolean ok = done && code == 0 && o.contains("MUX_LISTENING=1") && o.contains("MUX_PROTOCOL_OK=1") && o.contains("RESTORE_RESULT=-1");
                        if (ok) passed++;
                        acc.append(ok ? "통과 " : "실패 ").append(names[i]).append(" (종료 코드 ").append(done ? String.valueOf(code) : "시간 초과").append(")\n");
                        for (String ln : o.split("\n")) if (ln.startsWith("MUX_") || ln.startsWith("RESTORE_RESULT") || ln.startsWith("hv_install_start")) acc.append("  ").append(ln).append('\n');
                        if (!ok) {
                            String[] lines = o.split("\n");
                            acc.append("  — 출력 끝부분 —\n");
                            for (int k = Math.max(0, lines.length - 15); k < lines.length; k++) acc.append("  ").append(lines[k]).append('\n');
                        }
                        show(acc.toString());
                    }
                    acc.append("\n결과: ").append(passed).append("/3 통과. 이것은 앱 안에서 복원 도구가 적재되고 스레드가 돌며 loopback usbmuxd가 응답하고 잘못된 IPSW에서 깔끔히 실패한다는 확인이며, 실제 복원 성공의 증거가 아닙니다.\n");
                }
            } catch (Exception e) {
                acc.append("실행 오류: ").append(e).append('\n');
            }
            show(acc.toString());
            running = false;
            setButtons(true);
        }).start();
    }

    /** Runs libcurltool.so (host/curl_mbedtls.c, the client that will serve the restore tools) against real servers and reports the
     *  three layers apart: CA store, TLS/certificate check, HTTP status. apple=true asks gs.apple.com once with a plain GET (no signing request). */
    private void runTlsCheck(final boolean apple) {
        if (running) return;
        running = true;
        setButtons(false);
        final String libDir = getApplicationInfo().nativeLibraryDir;
        new Thread(() -> {
            StringBuilder acc = new StringBuilder();
            acc.append("확인 중입니다… 단계마다 이 화면에 결과가 추가됩니다(최대 1~2분).\n");
            show(acc.toString());
            File exe = new File(libDir, "libcurltool.so");
            if (!exe.exists()) acc.append("libcurltool.so가 이 APK에 없습니다.\n");
            else {
                acc.append("1) CA 저장소\n").append(runTool(exe, "--ca"));
                show(acc.toString() + "\n(접속 확인 중…)\n");
                String[] urls = apple ? new String[] {"https://gs.apple.com/TSS/controller?action=2"}
                                      : new String[] {"https://example.com/", "https://www.apple.com/"};
                for (String u : urls) {
                    String o = runTool(exe, u, "--discard");
                    acc.append("\n2) ").append(u).append('\n').append(o);
                    show(acc.toString());
                    java.util.regex.Matcher m = java.util.regex.Pattern.compile("RC=(\\d+) HTTP=(\\d+) BYTES=(\\d+) ERR=(.*)").matcher(o);
                    boolean tlsDone = o.contains("TLS_VERIFIED=1");
                    if (m.find()) {
                        int rc = Integer.parseInt(m.group(1));
                        String tls = rc == 0 || rc == 56 || rc == 23 || rc == 52 ? "TLS/인증서 검증 통과"
                                : rc == 60 ? "인증서 검증 실패(거부됨)" : rc == 35 ? "TLS 핸드셰이크 실패" : rc == 77 ? "신뢰할 CA를 불러오지 못해 연결 안 함"
                                : rc == 6 || rc == 7 || rc == 28 ? "네트워크 연결 단계 실패(TLS 판정 불가)" : "기타 오류 " + rc;
                        if (tlsDone) tls = "TLS 핸드셰이크 완료 + 인증서·호스트 검증 통과" + (rc == 0 ? "" : " (이후 전송 오류 " + rc + ")");
                        acc.append("   → TLS: ").append(tls).append(" / HTTP: ").append(rc == 0 ? m.group(2) : "(응답 없음)").append('\n');
                    }
                }
                acc.append("\nHTTP 4xx/5xx여도 TLS가 통과면 연결·인증서 쪽은 정상입니다. 이 시험은 복원이나 서명 요청 성공이 아닙니다.\n");
            }
            show(acc.toString());
            running = false;
            setButtons(true);
        }).start();
    }

    private boolean tssMode;
    private boolean tssLpolMode;   // set by the TSS-chain (AP+LocalPolicy+RecoveryOS) button; read and cleared by runVmrun
    private boolean preflightStageA;
    private boolean usbNormalMode;   // set by the USB-on-normal-boot experiment button; read and cleared by runVmrun
    private boolean usbProbeMode;    // set by the USB-probe-on-normal-boot button (adds --usb-probe without entering installer); read and cleared by runVmrun
    private boolean verboseMode;     // set by the verbose boot button; read and cleared by runVmrun
    private boolean g0Mode;   // set by the G0 button; read and cleared by runVmrun
    private boolean g2Mode;   // set by the G2 button; read and cleared by runVmrun. Unlike G0, this build DOES contact Apple's real signing server.
    private boolean g3Mode;   // set by the G3 button; read and cleared by runVmrun. Like G2 it contacts Apple's real signing server, and additionally sends real firmware to the device (DFU->Recovery).
    private boolean g4Mode;   // set by the G4 button; read and cleared by runVmrun. Like G3 it contacts Apple's real signing server and sends real firmware; additionally it continues past Recovery entry into recovery_enter_restore() and confirms MODE_RESTORE, without ever writing to the virtual disk.
    private boolean g5Mode;   // set by the G5 button; read and cleared by runVmrun. Like G4 it contacts Apple's real signing server and sends real firmware; additionally it continues past MODE_RESTORE confirmation into restore_device() itself and confirms the restored handshake/HardwareInfo query, strictly before the host ever sends the restore-start command.
    private boolean g6Mode;   // set by the G6 button; read and cleared by runVmrun. Like G5 it contacts Apple's real signing server and sends real firmware and completes the restored handshake; additionally it continues into the Reverse Proxy attempt and the restore-options plist construction, strictly before restored_start_restore() is ever called.
    private boolean preflightMode;   // set by the preflight button; read and cleared by runVmrun

    /** The confirmation before anything leaves the phone: says exactly what is sent, once, and where. Cancel sends nothing. */
    private void confirmTssProbe() {
        if (running) return;
        new AlertDialog.Builder(this)
            .setTitle("Apple 서명 서버로 1회 전송합니다")
            .setMessage("대상: macOS Sequoia 15.6.1 (24G90), 가상 Mac(칩 0xFE00·보드 0x20)의 Customer Erase Install 구성\n\n"
                + "먼저 IPSW에서 BuildManifest만 Range 요청으로 읽습니다(최대 24회·4 MiB, 파일 저장 없음).\n\n"
                + "Apple(gs.apple.com, HTTPS·인증서 검증)로 나가는 정보:\n"
                + "• 이 가상 Mac의 ECID\n• ROM이 알려준 APNonce·SEPNonce\n• 해당 빌드 구성의 구성요소 해시\n• 이 폰의 IP 주소(접속 자체에 따름)\n\n"
                + "전송은 정확히 1회이며 자동 재시도가 없습니다. 받은 서명 값과 ECID·nonce는 저장하거나 화면에 표시하지 않습니다. "
                + "결과가 '서명 발급'이어도 복원 성공을 뜻하지 않습니다(복원에는 요청이 더 필요합니다).\n\n"
                + "IPSW 전체 다운로드, 펌웨어 전송, 복원은 하지 않습니다.")
            .setPositiveButton("전송", (d, w) -> { tssMode = true; runVmrun(true, false, false, 2); })
            .setNegativeButton("취소", null)
            .show();
    }

    /** The confirmation before anything leaves the phone: says exactly which of the (up to) three requests are sent, in order, and that the chain
        stops at the first one not accepted. Cancel sends nothing. */
    private void confirmTssLpolProbe() {
        if (running) return;
        new AlertDialog.Builder(this)
            .setTitle("Apple 서명 서버로 최대 3회 전송합니다 (AP → LocalPolicy → RecoveryOS)")
            .setMessage("대상: macOS Sequoia 15.6.1 (24G90), 가상 Mac(칩 0xFE00·보드 0x20)의 Customer Erase Install 구성\n\n"
                + "먼저 IPSW에서 BuildManifest만 Range 요청으로 읽습니다(최대 24회·4 MiB, 파일 저장 없음).\n\n"
                + "Apple(gs.apple.com, HTTPS·인증서 검증)로 나가는 정보, 순서대로:\n"
                + "1) AP(메인) 서명 요청 — 발급되어야만 다음 단계로 진행\n"
                + "2) LocalPolicy 요청 — AP 티켓 해시·고정된 빈 로컬 정책 파일 해시 포함, 받아들여져야만 다음 단계로 진행\n"
                + "3) RecoveryOS root ticket 요청\n\n"
                + "각 요청은 정확히 1회이며 자동 재시도가 없고, 받아들여지지 않은 첫 단계에서 즉시 멈춥니다. "
                + "이 가상 Mac의 ECID·ROM이 알려준 APNonce·SEPNonce·해당 빌드 구성의 구성요소 해시·이 폰의 IP 주소(접속 자체에 따름)가 매 요청에 함께 나갑니다. "
                + "받은 서명 값과 ECID·nonce는 저장하거나 화면에 표시하지 않습니다. 이 결과가 모두 '수락'이어도 복원 성공을 뜻하지 않습니다(펌웨어 전송·재연결·RecoveryOS 부팅은 이 시험 밖입니다).\n\n"
                + "IPSW 전체 다운로드, 펌웨어 전송, 복원은 하지 않습니다.")
            .setPositiveButton("전송", (d, w) -> { tssLpolMode = true; runVmrun(true, false, false, 2); })
            .setNegativeButton("취소", null)
            .show();
    }

    // ---- IPSW download (first stage: up to 256 MiB per run; the work is done by libipswdl.so, see IpswDownload) ----

    private File ipswDir() {
        File d = new File(getFilesDir(), "vm");
        d.mkdirs();
        return d;
    }

    /** WIFI = unmetered Wi-Fi; CELLULAR; OTHER = something else or metered; NONE; UNKNOWN = could not be determined. */
    private String networkKind() {
        try {
            ConnectivityManager cm = (ConnectivityManager) getSystemService(Context.CONNECTIVITY_SERVICE);
            Network n = cm.getActiveNetwork();
            NetworkCapabilities c = n == null ? null : cm.getNetworkCapabilities(n);
            if (c == null) return "NONE";
            if (c.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) && c.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_METERED)) return "WIFI";
            if (c.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR)) return "CELLULAR";
            return "OTHER";
        } catch (Throwable t) {
            return "UNKNOWN";
        }
    }

    private static String gib(long b) {
        return String.format(java.util.Locale.US, "%.2f GiB", b / 1073741824.0);
    }

    private static long field(String s, String key) {
        int i = s.indexOf(key + "=");
        if (i < 0) return Long.MIN_VALUE;
        int j = i + key.length() + 1, k = j;
        while (k < s.length() && (Character.isDigit(s.charAt(k)) || (k == j && s.charAt(k) == '-'))) k++;
        try { return Long.parseLong(s.substring(j, k)); } catch (NumberFormatException e) { return Long.MIN_VALUE; }
    }

    /** Reads the state first (no network), then asks. The program re-checks everything itself. */
    private void confirmIpswDownload() {
        if (running || dlDialogOpen || dlWatching) return;
        File exe = new File(getApplicationInfo().nativeLibraryDir, "libipswdl.so");
        if (!exe.exists()) { show("libipswdl.so가 이 APK에 없습니다(빌드 실패). 아무것도 받지 않았습니다.\n"); return; }
        dlDialogOpen = true;   // stays set from this tap until the dialog is gone: a second tap cannot open a second dialog, and the delete button waits
        new Thread(() -> {
            IpswDownload.Result st = new IpswDownload(exe, ipswDir()).status();
            final long committed = field(st.detail, "committed"), part = field(st.detail, "part"), fin = field(st.detail, "final");
            final boolean metaOk = st.detail.contains("meta=ok"), metaNone = st.detail.contains("meta=none");
            if (st.detail.contains("lock=held")) {   // a downloader of this file is already alive: do not start another, show what it is doing
                dlDialogOpen = false;
                watchRunningIpsw(exe);
                return;
            }
            if (fin > 0) { dlDialogOpen = false; runOnUiThread(() -> runIpswDownload(exe, 0, true, 1)); return; }   // a finished file: the program only verifies it, no network
            boolean fresh = metaNone && part <= 0;                                           // nothing on disk
            boolean consistent = metaOk && (part >= committed || committed == 0);            // the program cuts a longer .part, refuses a shorter one
            if (!fresh && !consistent) {
                dlDialogOpen = false;
                show("받던 파일의 상태를 확인하지 못해 시작하지 않았습니다(메타데이터 손상, .part 없음/짧음 등). 아무것도 보내지 않았습니다.\n" + st.detail
                        + "\n처음부터 받으려면 'IPSW 받던 파일 삭제'를 누르세요.\n");
                return;
            }
            final long have = fresh ? 0 : committed;
            runOnUiThread(() -> askIpswDownload(exe, have));
        }).start();
    }

    /**
     * A downloader process of this file is alive (started by an earlier tap, it outlives the screen). Nothing is started; every few seconds the state is read again
     * (no network) and shown: bytes, speed from the change, seconds since the metadata was written. It cannot stop that process from here (no way to reach it yet):
     * force-stopping the app does, and the download resumes later.
     */
    private void watchRunningIpsw(final File exe) {
        if (dlWatching) return;
        dlWatching = true;
        runOnUiThread(() -> getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON));
        final long t0 = System.currentTimeMillis();
        final String head = "이미 다른 곳에서 IPSW를 받고 있습니다. 새로 시작하지 않았습니다. (이 화면은 5초마다 상태만 읽습니다. 네트워크 요청은 하지 않습니다.)\n"
                + "이 화면에서는 그 다운로드를 멈출 수 없습니다. 멈추려면 설정 → 앱 → 이 앱 → 강제 종료를 누르세요(받은 부분은 남고 다시 이어받을 수 있습니다).\n\n";
        new Thread(() -> {
            long prev = -1, prevT = 0; double ema = 0;
            try {
                while (!isFinishing() && !isDestroyed()) {
                    IpswDownload.Result r = new IpswDownload(exe, ipswDir()).status();
                    long now = System.currentTimeMillis();
                    long com = field(r.detail, "committed"), age = field(r.detail, "meta_age"), fin = field(r.detail, "final");
                    boolean held = r.detail.contains("lock=held");
                    if (prev >= 0 && com > prev && now > prevT) {
                        double inst = (com - prev) / ((now - prevT) / 1000.0);
                        ema = ema == 0 ? inst : 0.7 * ema + 0.3 * inst;
                    }
                    if (com != prev) { prev = com; prevT = now; }
                    if (!held) {
                        show(fin > 0 ? "그 다운로드가 끝났습니다. 최종 파일이 있습니다(" + gib(fin) + "). 'IPSW 다운로드' 버튼을 누르면 SHA-256 검증만 다시 합니다.\n"
                                     : "그 다운로드 프로세스가 끝났습니다. 확정된 양: " + gib(Math.max(com, 0)) + " / 15.66 GiB. 'IPSW 다운로드' 버튼으로 이어받을 수 있습니다.\n" + r.detail + "\n");
                        return;
                    }
                    String eta = ema > 1 && com >= 0 ? hms((16814137790L - com) / ema) : "계산 중";
                    show(head + String.format(java.util.Locale.US, "확정된 양: %s / 15.66 GiB (%.2f%%)\n최근 속도(확정 단위 16 MiB로 계단식): %.1f MB/s   남은 시간: %s\n"
                            + "메타데이터 마지막 갱신: %d초 전 (몇 분째 그대로면 멈췄을 수 있습니다)\n지켜본 시간: %s\n\n%s\n",
                            gib(Math.max(com, 0)), 100.0 * Math.max(com, 0) / 16814137790L, ema / 1048576.0, eta, age, hms((now - t0) / 1000.0), r.detail));
                    try { Thread.sleep(5000); } catch (InterruptedException e) { return; }
                }
            } finally {
                dlWatching = false;
                runOnUiThread(() -> getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON));
            }
        }).start();
    }

    private void askIpswDownload(final File exe, final long have) {
        final long total = 16814137790L;
        long free;
        try { free = new StatFs(ipswDir().getAbsolutePath()).getAvailableBytes(); } catch (Throwable t) { free = -1; }
        String net = networkKind();
        boolean wifi = net.equals("WIFI");
        long remain = total - have;
        String netText = wifi ? "Wi-Fi(종량제 아님)입니다."
                : net.equals("CELLULAR") ? "모바일 데이터입니다. 이번 실행은 최대 " + gib(remain) + "의 데이터를 씁니다."
                : net.equals("NONE") ? "연결된 네트워크가 없습니다. 연결 후 다시 누르세요."
                : "Wi-Fi(종량제 아님)로 확인되지 않았습니다(" + net + "). 데이터 요금이 날 수 있습니다.";
        AlertDialog.Builder b = new AlertDialog.Builder(this)
            .setTitle("IPSW 전체를 끝까지 받습니다")
            .setMessage("대상: macOS Sequoia 15.6.1 (24G90) IPSW, 전체 16,814,137,790바이트(약 15.66 GiB)\n\n"
                + "지금까지 받은 양: " + gib(have) + " → 이번에 받을 양: 약 " + gib(remain) + "\n"
                + "네트워크 속도에 따라 수십 분 걸릴 수 있습니다. 받는 동안 화면이 꺼지지 않으니 앱을 앞에 두고 기다리세요(다른 앱으로 나가면 끊길 수 있습니다). 끊기면 자동으로 다시 연결하고, 안 되면 멈춘 곳에서 다시 이어받을 수 있습니다.\n\n"
                + "나가는 요청: Apple CDN(updates.cdn-apple.com, HTTPS·인증서 검증)에 Range 요청" + (have > 0 ? "(저장해 둔 ETag로 If-Range)" : "") + ". 이 폰의 IP 주소가 서버에 보입니다. ECID·서명 정보는 보내지 않습니다.\n\n"
                + "저장 위치: 앱 내부 저장소(files/vm). 사용 가능: " + (free < 0 ? "확인 못 함" : gib(free)) + "\n"
                + "네트워크: " + netText + "\n\n"
                + "전력·발열: 오래 화면을 켜 두므로 배터리가 줄고 폰이 뜨거워질 수 있습니다. 충전기를 연결하고, 많이 뜨거워지면 '다운로드 중단'을 누르세요.\n\n"
                + "무결성: 다 받은 뒤 SHA-256을 계산해 기대값(ipsw.me 한 곳에서만 확인한 값)과 같을 때만 최종 파일로 확정합니다. 다르면 파일이 손상된 것인지 기대값이 틀린 것인지 구분되지 않으며, 받은 파일은 남겨 둡니다.\n\n"
                + "서명(TSS)·복원·VM 실행은 하지 않습니다.")
            .setNegativeButton("취소", null)
            .setOnDismissListener(d -> dlDialogOpen = false);   // cancel, back, tap outside or start: the dialog is gone, the guard is released
        if (net.equals("NONE")) { b.show(); return; }
        // connection count: 1, 2, 4 or 8; 4 is preselected, the user can change it (the program lowers it by itself on 429/503)
        final android.widget.Spinner sp = new android.widget.Spinner(this);
        final String[] opts = {"연결 1개 (순차)", "연결 2개", "연결 4개 (기본)", "연결 8개"};
        final int[] vals = {1, 2, 4, 8};
        sp.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, opts));
        sp.setSelection(2);
        b.setView(sp);
        b.setPositiveButton(wifi ? "받기 시작" : "그래도 받기", (d, w) -> {
            int pos = sp.getSelectedItemPosition();
            runIpswDownload(exe, have, false, vals[pos >= 0 && pos < vals.length ? pos : 2]);
        });
        b.show();
    }

    private static String hms(double sec) {
        if (sec < 0 || Double.isNaN(sec) || Double.isInfinite(sec)) return "계산 중";
        long s = (long) sec;
        return s >= 3600 ? (s / 3600) + "시간 " + ((s % 3600) / 60) + "분" : s >= 60 ? (s / 60) + "분 " + (s % 60) + "초" : s + "초";
    }

    private void runIpswDownload(final File exe, final long have, final boolean verifyOnly, final int parallel) {
        if (running) return;
        running = true;
        setButtons(false);
        runOnUiThread(() -> {
            dlStopButton.setEnabled(true);
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);   // the screen stays on while the download runs
        });
        new Thread(() -> {
            final IpswDownload d = new IpswDownload(exe, ipswDir());
            d.setParallel(parallel);
            ipswDl = d;
            final StringBuilder log = new StringBuilder();
            final String head = verifyOnly ? "이미 받은 최종 파일을 검증하는 중… (SHA-256 계산, 네트워크 없음)\n" : "IPSW 다운로드 중 (화면 켜짐 유지, 앱을 앞에 두세요)…\n";
            show(head);
            final long t0 = System.currentTimeMillis();
            final long[] last = {t0, -1, -1};
            final double[] ema = {0};
            final long[] sp = {-1, 0, 0};   // last SPEED bytes/s, active connections, allowed connections
            final String[] shown = {""};
            IpswDownload.Result r = d.run(0, new IpswDownload.Listener() {
                @Override public void onProgress(long done, long total) {
                    long now = System.currentTimeMillis();
                    if (last[1] >= 0 && now > last[0]) {
                        double inst = (done - last[1]) / ((now - last[0]) / 1000.0);
                        ema[0] = ema[0] == 0 ? inst : 0.8 * ema[0] + 0.2 * inst;
                    }
                    last[0] = now; last[1] = done;
                    String eta = ema[0] > 1 ? hms((total - done) / ema[0]) : "계산 중";
                    // average = bytes received in this run / elapsed (resume start offset excluded); the program's PROGRESS is bytes received (parallel: not necessarily contiguous)
                    if (last[2] < 0) last[2] = done;
                    double avg = now > t0 ? (done - last[2]) / ((now - t0) / 1000.0) : 0;
                    String conn = sp[0] >= 0 ? String.format(java.util.Locale.US, "연결: 사용 중 %d / 허용 %d (선택 %d)\n순간 속도: %.1f MB/s\n", sp[1], sp[2], parallel, sp[0] / 1048576.0) : "";
                    String eta2 = avg > 1 ? hms((total - done) / avg) : "계산 중";
                    shown[0] = head + String.format(java.util.Locale.US, "받은 양(수신 기준, 확정 아님): %.2f GiB / 전체 %.2f GiB (%.2f%%)\n", done / 1073741824.0, total / 1073741824.0, 100.0 * done / total)
                            + conn + String.format(java.util.Locale.US, "평균 속도: %.1f MB/s   이동평균: %.1f MB/s\n남은 시간(평균 기준): %s (이동평균 기준: %s)\n경과: %s\n",
                            avg / 1048576.0, ema[0] / 1048576.0, eta2, eta, hms((now - t0) / 1000.0));
                    show(shown[0] + log);
                }
                @Override public void onLine(String line) {
                    if (line.startsWith("dl: SPEED ")) {   // "dl: SPEED <bytes/s> conns=<n> allowed=<n>"
                        try {
                            String[] f = line.substring(10).trim().split(" ");
                            sp[0] = Long.parseLong(f[0]);
                            for (int i = 1; i < f.length; i++) {
                                if (f[i].startsWith("conns=")) sp[1] = Long.parseLong(f[i].substring(6));
                                else if (f[i].startsWith("allowed=")) sp[2] = Long.parseLong(f[i].substring(8));
                            }
                        } catch (RuntimeException ignored) { }
                        return;
                    }
                    if (!line.startsWith("dl: PROGRESS")) log.append("   ").append(line).append('\n');   // THROTTLE (429/503 reductions), PARALLEL, TIME, retries stay in the log
                }
            });
            String verdict;
            switch (r.code) {
                case 0: verdict = "완료: 전체를 받았고 SHA-256이 기대값과 일치해 최종 파일로 확정했습니다."; break;
                case 8: verdict = "사용자가 중단했습니다. 받은 부분은 일관된 상태로 남아 있습니다. 다시 누르면 이어받습니다."; break;
                case 5: verdict = "네트워크 문제 등으로 재연결 한도를 넘겨 멈췄습니다(또는 저장 오류). 받은 부분은 일관된 상태로 남아 있습니다. 다시 누르면 이어받습니다."; break;
                case 4: verdict = "서버 응답을 신뢰할 수 없어 멈췄습니다(범위·크기·ETag 불일치 또는 오류 코드). 받은 부분은 지우지 않았습니다. 아래 사유를 확인하세요."; break;
                case 3: verdict = "디스크의 부분 파일/메타데이터가 서로 맞지 않아 자동 이어받기를 하지 않았습니다. 아무것도 보내지 않았습니다. '받던 파일 삭제' 후 처음부터 받을 수 있습니다."; break;
                case 6: verdict = "전체를 받았지만 SHA-256이 기대값과 다릅니다. 최종 파일로 확정하지 않았고 받은 파일은 남겼습니다. 계산된 값과 기대값이 아래 로그에 있습니다."; break;
                case 2: verdict = "시작하지 않았습니다(공간 부족, 다른 다운로드 실행 중, 인자 오류 등). 아무것도 보내지 않았습니다."; break;
                default: verdict = "프로그램을 실행하지 못했거나 결과를 알 수 없습니다."; break;
            }
            show("IPSW 다운로드 결과: 코드 " + r.code + "\n" + verdict + "\n사유: " + r.text + "\n경과: " + hms((System.currentTimeMillis() - t0) / 1000.0) + "\n\n" + log);
            ipswDl = null;
            running = false;
            setButtons(true);
            runOnUiThread(() -> {
                dlStopButton.setEnabled(false);
                getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            });
        }).start();
    }

    private void showIpswStatus() {
        if (running) return;
        File exe = new File(getApplicationInfo().nativeLibraryDir, "libipswdl.so");
        if (!exe.exists()) { show("libipswdl.so가 이 APK에 없습니다.\n"); return; }
        new Thread(() -> {
            IpswDownload.Result r = new IpswDownload(exe, ipswDir()).status();
            long free;
            try { free = new StatFs(ipswDir().getAbsolutePath()).getAvailableBytes(); } catch (Throwable t) { free = -1; }
            show("IPSW 다운로드 상태\n" + r.detail + "\n(final=최종 파일 크기, part=받는 중인 파일, committed=확정 바이트, 없으면 -1, lock=held는 지금 받는 프로세스가 살아 있음, meta_age=메타데이터를 마지막으로 쓴 지 몇 초)\n"
                    + (r.detail.contains("lock=held") ? "지금 다른 곳에서 받는 중입니다. 'IPSW 다운로드'를 누르면 진행을 보여 줍니다(새로 시작하지 않습니다).\n" : "")
                    + "사용 가능한 공간: " + (free < 0 ? "확인 못 함" : gib(free)) + "\n");
        }).start();
    }

    private void confirmIpswDelete() {
        if (running || dlDialogOpen) return;
        File exe = new File(getApplicationInfo().nativeLibraryDir, "libipswdl.so");
        if (!exe.exists()) { show("libipswdl.so가 이 APK에 없습니다.\n"); return; }
        new AlertDialog.Builder(this)
            .setTitle("받던 파일을 삭제합니다")
            .setMessage("받던 파일(.part)과 이어받기 정보(.meta)를 지웁니다. 지운 뒤에는 처음부터 다시 받아야 합니다(지금까지 받은 양이 사라집니다). 이미 확정된 최종 IPSW 파일은 이 버튼으로 지워지지 않습니다.")
            .setPositiveButton("삭제", (d, w) -> new Thread(() -> {
                IpswDownload.Result r = new IpswDownload(exe, ipswDir()).deletePartial();
                show("받던 파일 삭제: 코드 " + r.code + "\n" + r.text + "\n");
            }).start())
            .setNegativeButton("취소", null)
            .show();
    }

    /** Runs libbmprobe.so: the approved BuildManifest-only partial read (see tests/bm_probe.c for the fixed limits). */
    private void runBuildManifestProbe() {
        if (running) return;
        running = true;
        setButtons(false);
        final String libDir = getApplicationInfo().nativeLibraryDir;
        new Thread(() -> {
            StringBuilder acc = new StringBuilder("BuildManifest 부분 조회 중… (최대 1분)\n");
            show(acc.toString());
            File exe = new File(libDir, "libbmprobe.so");
            if (!exe.exists()) acc.append("libbmprobe.so가 이 APK에 없습니다.\n");
            else acc.append(runTool(exe));
            show(acc.toString());
            running = false;
            setButtons(true);
        }).start();
    }

    private String runTool(File exe, String... args) {
        try {
            java.util.List<String> cmd = new java.util.ArrayList<>();
            cmd.add(exe.getAbsolutePath());
            for (String a : args) cmd.add(a);
            Process p = new ProcessBuilder(cmd).directory(getFilesDir()).redirectErrorStream(true).start();
            StringBuilder o = new StringBuilder();
            final boolean[] killed = {false};
            Thread dog = new Thread(() -> { // the read below blocks until the tool exits, so the time limit has to live elsewhere
                try { Thread.sleep(60000); killed[0] = true; p.destroyForcibly(); } catch (InterruptedException ignored) { }
            });
            dog.setDaemon(true);
            dog.start();
            try (java.io.BufferedReader br = new java.io.BufferedReader(new java.io.InputStreamReader(p.getInputStream()))) {
                String line;
                while ((line = br.readLine()) != null) o.append("   ").append(line).append('\n');
            }
            dog.interrupt();
            p.waitFor();
            if (killed[0]) o.append("   (60초 안에 끝나지 않아 종료)\n");
            return o.toString();
        } catch (Exception e) {
            return "   실행 오류: " + e + "\n";
        }
    }

    private void copyResult() {
        ClipboardManager cm = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
        cm.setPrimaryClip(ClipData.newPlainText("henge-jit-probe", output.getText()));
        Toast.makeText(this, "복사했습니다", Toast.LENGTH_SHORT).show();
    }
}

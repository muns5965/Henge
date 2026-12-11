# ANDROID_FEATURES — B. Android 전체 기능 목록 (등록 우선, 판정은 읽은 만큼만)

범위: `android/app/src` 소스 98개(main/java 33, g7exec/java 58, cpp 8 등), 약 20,884행. 기준 커밋 087a229c(B-001~021은 2026-12-11에 다시 확인, 아래 1절).
"존재 확인" = 파일 상단 설명(주석)과 이름으로 기능이 있음을 확인. **함수 본문을 읽은 것은 "구현 감사" 열에 ○로만 표시**한다.
기기 열은 Y700 실행 20261211-001843-269와 원장에 기록된 이전 기기 실행으로 확인된 것만 채운다(1절 범례).

## 1. 기능 목록 (2026-12-11 재감사: 파일·행 수·시험 대응을 소스에서 다시 확인)

범례: ○ 있음/통과, 일부, ✕ 없음, — 해당 없음. **호스트 시험** = tests/java의 JVM 시험(tools/g7-exec-launcher-test.sh가 실행) 또는 tools/*-test.sh. **CI** = APK 워크플로(run 48671748641, versionCode 29719321)가 Java 시험과 컴파일을 통과했는지. **기기** = Y700 실행 20261211-001843-269(1280×720, Adreno 730 시스템 드라이버, Recovery 메뉴 도달, 정상 중지) 또는 원장에 기록된 이전 기기 실행에서 실제로 확인된 것만 ○. 근거 없는 칸은 "미확인"이다.

| ID | 기능 | 주요 파일(현재 행 수) | 존재 | 호스트 시험 | CI | 기기 |
|---|---|---|---|---|---|---|
| B-001 | 실행 화면(진단·설정·시작) | 실행 액티비티(2910), G7UiPolicy(66), G7BootDialogUi(86) | ○ | G7UiPolicyTest, 런처 시험 | ○ | ○ 사용 중(Y700 실행에서 설정·내보내기 사용) |
| B-002 | 클론 부팅 시작·명령행 구성 | G7CloneBoot(909), 실행 런처(571), G7StartRefusal(125) | ○ | G7CloneBootTest, G7StartRefusalTest, 런처 시험 | ○ | ○ Y700 실행이 이 경로로 시작됨 |
| B-003 | 부팅 모드(normal/recovery/auto) | G7BootMode(54), G7BootModePlan(77), G7RecoveryExp(332), G7RecoveryStages(83), host/ui_runner_vm_clone.c:598–601 | 일반만 연결 | G7NvramWriteTest(91–117행), G7RecoveryExpTest(148행), G7RecoveryStagesTest | ○ | 일반 부팅만 사용됨. **명시적 Recovery 선택은 구현 없음**(근거 변수 없음, 2절) |
| B-004 | 게스트 네트워크(slirp NAT) | G7NetStatus(59), G7NetState(105), G7NetProbe(148), host/net_slirp.c | ○ | G7NetStatusTest, G7NetProbeTest, tools/slirp-net-test.sh | ○(링크·정적 검사; 러너 실행은 기기) | **일부**: Y700 실행에서 slirp 붙임 성공(`state=ATTACH_OK`), 프레임 tx 5245 / rx 5617. DHCP·DNS·TCP·TLS 단계는 한 번만 기록돼 **미확인**(원장 425; 이후 단계 줄 추가, 기기 미시험) |
| B-005 | COW 복제본·관리 | G7Clone(390), G7CowClone(169), G7ClonePicker(93), G7CloneHistory(176), G7CloneProgress(73), G7Storage(472), G7 격리 클래스(222) | ○ | G7CloneTest, G7CowCloneTest, G7CloneHistoryTest, G7ExecStorageTest, 격리 시험(G7 격리 클래스), G7DiskUsageTest | ○ | ○ Y700 실행이 COW 복제본(clone-001, 출처 install-pair/done)으로 부팅 |
| B-006 | IPSW 다운로드·교체 | IpswDownload(112), G7IpswReplace(33), host/ipsw_dl.c | ○ | G7IpswReplaceTest, tests/test_ipsw_dl.py(원장 1249–1257), tools/ipswdl-test.sh. **IpswDownload.java 자체 시험 없음** | ○ | 이번 Y700 실행 자료에 없음. 원장 856행: 기기 동작은 당시 미검증, 이후 설치 쌍이 만들어졌으므로 일부 사용된 것으로 보이나 이 감사에서는 **미확인** |
| B-007 | ROM·ECID 준비·검증 | RomPrep(113), VmRomCheck(57), VmEcid(65) | ○ | VmRomCheckTest, VmEcidTest. **RomPrep 시험 없음** | ○ | ○ Y700 실행이 ROM·ECID로 부팅됨(부팅 성공이 간접 증거; ROM 해시 줄은 이 로그에서 찾지 못함) |
| B-008 | 설치 단계 실행(G0–G6 진단) | G0..G6Verdict, VmRunner*Launcher/Activity | ○ | G0VerdictTest, VmRunnerG4*Test, VmRunnerInstalledLauncherTest | ○ | 전체 설치 완료는 **미확인**(원장: 복원 단계별 부분 기록뿐) |
| B-009 | 화면 출력(SHM 프레임, 라이브 뷰, 확대/이동) | G7LiveView(134), G7LiveXform(67), G7FrameFile(130), G7ShmFrame(29), VmDisplayActivity(542), cpp/ui_jni.c, g7shm_jni.c | ○ | G7LiveXformTest, G7FrameFileTest. **LiveView·ShmFrame 시험 없음** | ○ | 1280×720 ○(중앙 배치, Recovery 메뉴 표시). 1920×1080은 (480,270) 어긋남 **미해결** |
| B-010 | 해상도 선택 | G7CloneBoot `displayModeArg`(248행, 명령 추가 807행) | ○ | G7CloneBootTest(218행) | ○ | 1280×720 ○, 1920×1080 일부 |
| B-011 | 입력(터치/마우스/USB 태블릿/키보드) | G7InputMap(171), `--usb-mode`, host/input_inject.c, devices/xhci.c | ○ | G7InputMapTest | ○ | ○ Y700 실행 종료 시 xhci 키보드 key_events=172 delivered=172 guest_consumed=yes, 태블릿 events=15 delivered=15 guest_consumed=yes |
| B-012 | 오디오 | host/audio_android.c(AAudio 출력, `HV_AAUDIO=1` 선택형), 기본은 스텁(무음) | ○ | tools/audio-android-test.sh(가짜 AAudio 대상 호스트 시험, 일반+ASan), 실제 소리 재생 시험 없음 | ○ 링크·컴파일 | **미검증**(기기에서 소리 확인 없음) |
| B-013 | 메모리·JIT 영역·서비스·종료 처리 | cpp/mem_jni.c, cpp/mt_jni.c, G7RunService(184), G7RestartPolicy(46), G7ExitInfo(81), G7ExitTrace(43) | ○ | G7RunServicePolicyTest, G7RestartPolicyTest, G7ExitInfoTest, G7ExitTraceTest, StopOnceTest | ○ | 종료는 ○(Y700 실행 `vm_stop_confirmed=1 disk_flush=ok quiesced=1`). 서비스 Stop 버튼·wake lock 변경은 **미확인** |
| B-014 | GPU 드라이버 선택(시스템/Turnip) | G7ExternalDriver(112), G7GpuIdentity(126), G7GpuCompat(110), G7GpuCompatBatch(49), VulkanProbe(18), cpp/vkprobe_jni.c | ○ | G7ExternalDriverTest, G7GpuIdentityTest, G7GpuCompatTest | ○ | 시스템 드라이버 ○(Adreno 730). Turnip 실행은 이번 실행에 없음 → **미확인** |
| B-015 | 파이프라인 재현·변형 배치 | G7PipeRepro(707), G7VariantBatch(121), G7VariantResult(64) | ○ | G7PipeReproTest, G7PipeReproDrawTest, G7PipeReproCapListTest, G7VariantResultTest | ○ | ○ Y700 실행에서 pipeline-matrix 실행·기록 |
| B-016 | 로그·진단·내보내기 | G7ExecDumpExport(452), G7LogExport(135), G7AirCaptureExport(113), G7CrashExport(104), G7CrashLog(80), G7ZipVerify(197), G7LogProvider(47), G7RunId(88), G7Progress(232), G7CloneMonitor(136) | ○ | G7ExecDumpExportTest, G7LogExportTest, G7AirCaptureExportTest, G7CrashExportTest, G7CrashLogTest, G7ZipVerifyTest, G7RunIdTest, G7ProgressTest, G7CloneMonitorTest | ○ | ○ Y700 실행의 내보내기 ZIP·로그·캡처가 사용됨 |
| B-017 | NVRAM·부팅환경 분석·기록 | G7NvramWrite(124), G7BootEnvCompare(336), G7BootEnvAuto(194), G7AuxCompare(156), G7NvramNameHints(25), G7DiskLayout(77) | ○ | G7NvramWriteTest, G7BootEnvCompareTest, G7BootEnvAutoTest, G7AuxCompareTest | ○ | 분석 도구, 이번 실행에서 사용 여부 **미확인** |
| B-018 | ROM 분석 도구(개발용) | AddrRefFinder(348), ConstFinder(301), RomBranchFinder(197), RomSlice(227) | ○ | AddrRefFinderTest, RomBranchFinderTest, RomSliceTest, RomSliceResultSlotTest. **ConstFinder 시험 없음** | ○ | — |
| B-019 | 빌드 정보·APK 표식 | G7BuildInfo(20), CI build-info.txt | ○ | G7BuildInfoTest | ○ | — |
| B-020 | 물리 키보드 | 실행 액티비티 `dispatchKeyEvent`(551–554행, 화면 안 대화상자 쪽), `G7InputMap.keyChord`, 좌우 보조키(04a3717a) | ○ | G7InputMapTest | ○ | 이번 Y700 실행의 키 172건이 화면 키보드·물리 키보드 중 어느 쪽인지 로그로 구분 **불가**. 물리 키보드 전용 시험은 미확인 |
| B-021 | 게임패드 | 선택지 B 구현(게임패드 → 게스트 키보드+포인터, 기본 꺼짐): `G7GamepadMap`, 입력 페이지 체크박스 | ○ | G7GamepadMapTest(JVM 로직만) | △ 안드로이드 연결은 CI 컴파일·실기 미확인 | 미확인 |

B-021: 아래 전수 검색(구현 전)과 결정 B는 `docs/audit/ANDROID_GAMEPAD_DESIGN.md` 1.3–1.5. 구현 전 2026-12-11 전수 검색으로 "다른 이름으로 구현돼 있을 가능성"을 배제했다(검색한 이름: gamepad, joystick, GAMEPAD, SOURCE_JOYSTICK, MotionEvent.AXIS). 구현 선택지와 비용은 `docs/audit/ANDROID_GAMEPAD_DESIGN.md`.

이번 재감사에서 확인한 시험 공백(구현은 있으나 전용 JVM 시험이 없는 것): IpswDownload, RomPrep, ConstFinder, G7LiveView, G7ShmFrame, G7NetState, G7ClonePicker. 이 클래스들은 컴파일(CI)과 기기 사용으로만 확인된다.

## 2. B-003/B-004 — Recovery 부팅과 네트워크 (이번에 소스로 확인한 사실)

1. 앱의 `G7BootMode`는 NORMAL만 확정(`CONFIRMED={true,false,false}`)이고, RECOVERY/AUTO는 시작 전에 거부한다. 거부 사유 문구에 "러너는 NVRAM을 쓰지 않으며, 이 옵션으로 Recovery를 고르는 변수는 확인된 변수가 없음"이 명시되어 있다. 러너도 `--boot-mode`로 normal 외를 거부한다(주석 기준, 러너 쪽 코드는 미확인).
2. 따라서 Recovery 화면은 `--boot-mode recovery`로 가는 경로가 아니라, 일반 부팅 중 iBoot/NVRAM 상태(`boot-command=recover` 등)에 따라 들어가는 경로이다. 즉 **"명시적 Recovery 부팅"은 현재 존재하지 않고, "일반 부팅 중 BaseSystem 진입"만 존재한다.** (G7RecoveryExp는 COW 복제본의 NVRAM을 고쳐 보는 실험이며 "Recovery 기능이 아님"이라고 스스로 명시.)
3. 게스트 네트워크는 `guestNet` 체크박스(기본 꺼짐, 마지막 선택 기억: `KEY_GUEST_NET`)로 선택되며, 켜면 `libg7cloneboot_net[_tu].so`가 쓰인다. 이 러너는 `-DHV_GUEST_NET`으로 빌드되어 `hv_runner_allow_guest_net()`이 `no_net=0`을 설정한다(host/runner_vm_core.c:164, ui_runner_vm_clone.c:690). 일반/Recovery 구분 없이 같은 러너이므로, **Recovery 화면의 네트워크도 이 토글 하나에 달려 있다.**
4. 네트워크 러너는 CI에서 "link + 정적 검사, **NOT run**"이다(android-g7lagfx.yml 155–199행). **정정(2026-12-11)**: 기기 실행 증거가 이후 생겼다. Y700 실행 20261211-001843-269는 `guest_net=ON`으로 slirp 붙임 성공(`g7-net-status: state=ATTACH_OK`)과 프레임 교환(tx 5245 / rx 5617)을 보였다. 다만 `g7-net-status`는 붙일 때 한 번만 찍혀 DHCP·DNS·TCP·TLS 단계는 이 실행으로는 알 수 없고, 매 상태 줄에 단계를 찍는 변경(원장 425, 2f886083)은 기기 미시험이다.
5. 결론(가설, 미확정): Recovery 네트워크가 안 되는 원인 후보는 (a) 토글이 꺼져 있음, (b) ~~net 러너 미검증~~ → 정정: Y700 실행에서 attach와 프레임 교환은 확인됨, 남은 것은 단계별 결과, (c) 게스트 단계(dhcp/dns/tcp/tls) 어딘가의 실패. 어느 것인지는 게스트 인터넷 ON + `g7-net-status:` 로그가 있어야 갈린다.

## 3. 공통 코드의 Android 수정에 따른 회귀

미조사. COMMON_PARITY의 충돌 22개 파일 중 host/{disk, dns_proxy, jit_region, net_slirp, vm}.c가 Android 계층과 겹치므로 우선 대상이다.

## 4. 최근 Android 작업 (원장 413–430) — 구현 / 호스트 시험 / CI / 기기 검증을 분리

범례: ○ 있음, — 해당 없음, ✕ 없음. "기기"는 사용자가 확인한 것만 ○. 마지막 기기 확인은 Y700 실행 20261211-001843-269(1280×720 Recovery 메뉴, 정상 중지)뿐이며 아래 새 항목은 그 이후 변경이라 기기 미검증이다. CI = 엔진 run 48671690151, APK run 48671748641(versionCode 29719321, 성공; Android 컴파일 확인).

| ID | 기능 | 구현(커밋/원장) | 호스트 시험 | CI | 기기 |
|---|---|---|---|---|---|
| B-022 | 알림 Stop + 서비스 수명주기 + wake lock | 7302716d / 424 | ✕(앱 계층, JVM 단위 시험 범위 별도) | ○ 컴파일 | ✕ |
| B-023 | 좌/우 보조키(Shift/Ctrl/Opt/Cmd) 구분 | 04a3717a / 423 | ○ 키 매핑 시험 | ○ | ✕ |
| B-024 | 블루투스/입력장치 제거 시 키 해제 | f2981b98 / 427 | ○ | ○ | ✕ |
| B-025 | 키 DOWN/UP 분리 | 8363bbf9 / 418 | ○ | ○ | ✕ |
| B-026 | 쓰기 되돌림 범위 선택 3(perf_wbd_v1에 저장됨, 427 정정) | 51dc3abe / 426 | 일부 | ○ | ✕ |
| B-027 | 상태줄 경과 시간 | dcf18bf5 / 428 | — | ○ | ✕ |
| B-028 | 변화 감지 캡처(32×18 휘도 격자, 500 ms, 40장/160 MiB) | 0e788e32 / 429 | 일부 | ○ | ✕ |
| B-029 | 네트워크 단계 상태줄 | 2f886083 / 425 | ○(net 시험 일부) | ○ | ✕ |
| B-030 | `HV_DISPLAY_MM` 옵션 | 99892e60 / 421 | ○ | ○ | ✕ |
| B-031 | 호스트 네트워크 분리(hv_net_detach, 중지 시) | 7e5c24dd / 419 | ○ tools/slirp-net-test.sh(변이 시험 포함) | ○ | ✕ |
| B-032 | DNS 프록시 수명(start/stop, 대기 상한 1500 ms) | 577bbf70 (이 브랜치, 미푸시) | ○ tools/dns-lifecycle-test.sh | 미실행 | ✕ |

B-001..B-021의 "구현 감사" 열은 기준 커밋 087a229c 때의 값이며, 이번 갱신에서 바뀐 것은 B-012(AAudio)와 B-021(미구현 표시)뿐이다. 나머지는 재감사하지 않았다.

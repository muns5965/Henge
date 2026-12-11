# ANDROID_FEATURES — B. Android 전체 기능 목록 (등록 우선, 판정은 읽은 만큼만)

범위: `android/app/src` 소스 98개(main/java 33, g7exec/java 58, cpp 8 등), 약 20,884행. 기준 커밋 087a229c.
"존재 확인" = 파일 상단 설명(주석)과 이름으로 기능이 있음을 확인. **함수 본문을 읽은 것은 "구현 감사" 열에 ○로만 표시**한다.
기기 검증 열은 사용자 시험으로만 채워지며 이번 라운드에서 새로 확보한 것은 없다.

## 1. 기능 목록

| ID | 기능 | 주요 파일(행 수) | 존재 | 구현 감사 | 기기 |
|---|---|---|---|---|---|
| B-001 | G7 실행 화면(진단·설정·시작) | G7 실행 액티비티(2880), G7UiPolicy(66), G7BootDialogUi(86) | ○ | 일부(게스트 인터넷 토글 저장/전달만) | 사용 중 |
| B-002 | 클론 부팅 실행기 시작·명령행 구성 | G7CloneBoot(898), G7 실행 런처(571), G7StartRefusal(125) | ○ | 일부(~755–810행) | 사용 중 |
| B-003 | 부팅 모드(normal/recovery/auto) | G7BootMode(54), G7BootModePlan(77), G7RecoveryExp(332), G7RecoveryStages(83) | ○ | ○ (아래 2절) | 미시험 |
| B-004 | 게스트 네트워크(slirp NAT) | G7NetStatus(59), G7NetState(105), G7NetProbe(148), host/net_slirp.c | ○ | 일부 | **미시험(CI "NOT run")** |
| B-005 | COW 복제본·복제본 관리 | G7Clone(390), G7CowClone(169), G7ClonePicker(93), G7CloneHistory(176), G7CloneProgress(73), G7Storage(472), G7 격리 클래스(222) | ○ | 미조사 | 일부 |
| B-006 | IPSW 다운로드·교체 | IpswDownload(112), G7IpswReplace(33), host/ipsw_dl.c | ○ | 미조사 | 일부 |
| B-007 | ROM/ECID 준비·검증 | RomPrep(113), VmRomCheck(57), VmEcid(65) | ○ | 미조사 | 일부 |
| B-008 | 설치 단계 실행(G0–G6 install 진단) | G0..G6Verdict, VmRunner*Launcher/Activity | ○ | 미조사 | 일부 |
| B-009 | 화면 출력(SHM 프레임, 라이브 뷰, 확대/이동) | G7LiveView(134), G7LiveXform(67), G7FrameFile(130), G7ShmFrame(29), VmDisplayActivity(542), cpp/ui_jni.c(474), g7shm_jni.c(89) | ○ | 미조사 | 부분(1920×1080 어긋남 미해결) |
| B-010 | 해상도 선택(디스플레이 모드) | G7CloneBoot `displayModeArg` | ○ | 미조사 | 부분 |
| B-011 | 입력(터치/마우스/USB 태블릿/키보드) | G7InputMap(131), G7CloneBoot `--usb-mode`, G7_INJECT_TAP | ○ | 미조사 | 부분 |
| B-012 | 오디오 | 기본은 스텁(무음). AAudio 출력은 `HV_AAUDIO=1` 선택형으로 추가됨(원장 416·417, `-laaudio` 링크) | ○ | ○ | AAudio는 CI 컴파일만, **기기 미검증**. 기본값은 여전히 무음 |
| B-013 | 메모리·JIT 영역·종료 처리 | cpp/mem_jni.c(636), cpp/mt_jni.c(586), G7RunService(161), G7RestartPolicy(46), G7ExitInfo(81), G7ExitTrace(43) | ○ | 미조사 | 일부 |
| B-014 | GPU 드라이버 선택(내장/외부 Turnip) | G7ExternalDriver(112), G7GpuIdentity(126), G7GpuCompat(110), G7GpuCompatBatch(49), VulkanProbe(18), cpp/vkprobe_jni.c(82) | ○ | 미조사 | 일부 |
| B-015 | 파이프라인 재현·변형 배치 | G7PipeRepro(707), G7VariantBatch(121), G7VariantResult(64) | ○ | 미조사 | 일부 |
| B-016 | 로그·진단·내보내기(ZIP, 크래시) | G7ExecDumpExport(452), G7LogExport(135), G7AirCaptureExport(113), G7CrashExport(104), G7CrashLog(80), G7ZipVerify(197), G7LogProvider(47), G7RunId(88), G7Progress(232), G7CloneMonitor(136) | ○ | 부분(환경 주입만) | 사용 중 |
| B-017 | NVRAM/부팅환경 분석·기록 | G7NvramWrite(124), G7BootEnvCompare(336), G7BootEnvAuto(194), G7AuxCompare(156), G7NvramNameHints(25), G7DiskLayout(77) | ○ | 미조사 | 일부 |
| B-018 | ROM 분석 도구(개발용) | AddrRefFinder(348), ConstFinder(301), RomBranchFinder(197), RomSlice(227) | ○ | 미조사 | — |
| B-019 | 빌드 정보·APK 표식 | G7BuildInfo(20), CI build-info.txt | ○ | ○(CI 쪽) | — |
| B-020 | 물리 키보드 | G7 실행 액티비티.dispatchKeyEvent(550–553행) + `G7InputMap.keyChord` | ○ | 일부(경로만) | 미시험 |
| B-021 | 게임패드 | 소스에서 찾지 못함 | 미확인 | — | 미구현 |

존재 "미확인"(B-021)은 해당 이름의 소스를 찾지 못했다는 뜻이며, 다른 이름으로 구현되어 있을 가능성은 배제하지 못했다(소스 전수 검색 전).

## 2. B-003/B-004 — Recovery 부팅과 네트워크 (이번에 소스로 확인한 사실)

1. 앱의 `G7BootMode`는 NORMAL만 확정(`CONFIRMED={true,false,false}`)이고, RECOVERY/AUTO는 시작 전에 거부한다. 거부 사유 문구에 "러너는 NVRAM을 쓰지 않으며, 이 옵션으로 Recovery를 고르는 변수는 확인된 변수가 없음"이 명시되어 있다. 러너도 `--boot-mode`로 normal 외를 거부한다(주석 기준, 러너 쪽 코드는 미확인).
2. 따라서 Recovery 화면은 `--boot-mode recovery`로 가는 경로가 아니라, 일반 부팅 중 iBoot/NVRAM 상태(`boot-command=recover` 등)에 따라 들어가는 경로이다. 즉 **"명시적 Recovery 부팅"은 현재 존재하지 않고, "일반 부팅 중 BaseSystem 진입"만 존재한다.** (G7RecoveryExp는 COW 복제본의 NVRAM을 고쳐 보는 실험이며 "Recovery 기능이 아님"이라고 스스로 명시.)
3. 게스트 네트워크는 `guestNet` 체크박스(기본 꺼짐, 마지막 선택 기억: `KEY_GUEST_NET`)로 선택되며, 켜면 `libg7cloneboot_net[_tu].so`가 쓰인다. 이 러너는 `-DHV_GUEST_NET`으로 빌드되어 `hv_runner_allow_guest_net()`이 `no_net=0`을 설정한다(host/runner_vm_core.c:164, ui_runner_vm_clone.c:690). 일반/Recovery 구분 없이 같은 러너이므로, **Recovery 화면의 네트워크도 이 토글 하나에 달려 있다.**
4. 네트워크 러너는 CI에서 "link + 정적 검사, **NOT run**"으로 기록되어 있다(android-g7lagfx.yml 155–199행). 즉 이 빌드가 기기에서 실제로 NIC·DHCP·DNS를 수행한 증거는 소스/CI에는 없다.
5. 결론(가설, 미확정): Recovery 네트워크가 안 되는 원인 후보는 (a) 토글이 꺼져 있음, (b) net 러너가 실제로는 아직 한 번도 검증되지 않음, (c) 게스트 단계(dhcp/dns/tcp/tls) 어딘가의 실패. 어느 것인지는 게스트 인터넷 ON + `g7-net-status:` 로그가 있어야 갈린다.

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

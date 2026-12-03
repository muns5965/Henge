# 개발 보고 고정 형식 및 전체 관리 항목 목록

## A. 보고 형식 (모든 개발 보고에 적용)
1. 이번 작업 결과 — 구현/변경, 분석 결과, 이전 보고 정정, 커밋·변경 파일
2. 검증 상태 — 구현 완료 / 호스트 시험 통과 / CI 빌드 성공 / APK 생성 / 실제 기기 검증 / 미검증을 각각 분리
3. 아직 하지 못한 것 — 계획했으나 미수행·중단·분석만 된 것·구현했으나 미검증·원인 불명 오류·기술 장애
4. 전체 남은 개발 작업 — 누적 목록(항목별 미착수/분석 중/구현 중/검증 중, 선행조건, 기기 시험 필요 여부, 우선순위). 실제 완료 기준을 충족하기 전에는 삭제·완료 표시 금지. 개수와 이전 보고 대비 변화 명시, followup-ledger 전 항목과 대조
5. 다음 작업 — 구현, 병렬 에이전트, 통합·회귀 계획
6. 사용자 기기 시험 — 필요 여부·목적·APK/빌드·설정·확인할 로그/화면·이전 시험 대비 변경. 불필요하면 "이번에는 기기 시험이 필요 없음"
말미 요약표: 전체 관리 항목 / 구현 및 검증 완료 / 구현 완료·검증 대기 / 부분 구현 / 분석·개발 진행 중 / 미착수 / 전체 남은 작업 / 이전 보고 대비 완료 / 신규 발견 작업.
원칙: 이전 작업을 새 성과로 보고하지 않는다. 기기 검증을 주장하지 않는다. 호스트 시험만 통과한 것은 "구현 완료·검증 대기".

## B. 관리 항목 (ledger 144 기준)
집계는 두 갈래로 따로 한다. 개발 관리 항목(M)은 기술 완성률에 넣지 않는다.

### M. 개발 관리 항목
| M1 | 보고 형식·관리 목록 저장소 반영(이 문서) | 완료 |

### T. 기술 개발 과제 42건 (매 보고에 42건의 이름과 상태를 모두 적는다)
기존 구현이 있는 항목은 "기존 구현 / 남은 세부 과제"를 구분한다. 완료 기준은 과제 성격별로 정한다(ledger 203): 호스트에서 증명되는 상한·진단·시험 과제는 호스트 시험+CI로 완료, GPU 출력 과제는 실제 기기 GPU, 부팅 기능은 VM 실행이 필요하다.
| # | 과제 | 상태 | 기존 구현 / 남은 세부 | 기기 시험 | 우선 |
|---|---|---|---|---|---|
| 1 | Turnip 장시간 컴파일·DEVICE_LOST 원인 | 부분 구현(학습형 격리: 호스트 시험만, ledger 204; 원인은 미확정) | 증상 기록·가설 약화(ledger 123–134) / 원인 미확정 | 필요 | P0 |
| 2 | Qualcomm -13 원인 | 분석 중 | 매트릭스·fbfetch 차이 분석; 1796011443753(A840 stock) 실패 3건 = Uber 2(fs A2Xghfc 255,588 B, raster_order ON) + attachment_clear_frag_lph 1(fs 444 B, raster_order OFF, color_write_masks 0 15 15 15, 포맷 97·97) — 별개 사례로 구분; 444 B 번들은 호스트 lavapipe에서 3회 모두 빌드 성공(재현 안 됨, 드라이버 특이) / 원인 미확정 | 필요 | P0 |
| 3 | barrier pipe-hold 120 s 상한 | 완료(호스트 기준, ledger 203) | 완료 기준=끝나지 않는 빌드에서도 면제가 상한 뒤 끝남: arm64-completion-unit 4d 일반·ASan·TSan 통과(12/3 재실행) / DEVICE_LOST와의 관계는 #1에서 다룸 | 불필요 | P0 |
| 4 | a64_pipe_wait_mask 해제 경로 시험 | 완료(호스트 기준, ledger 203) | 완료 기준=실패·취소·시간 초과·종료에서 대기 해제: async-bound·chan-hold·stall·async 단위시험 일반·ASan 통과, TSan 보고는 lavapipe 내부 스레드뿐(lagfx 프레임 없음) / 드라이버 내부 정체는 #1 | 불필요 | P0 |
| 5 | Poll 호출 1 ms 제한 | 완료(호스트 기준, ledger 203) | 완료 기준=호출 간격 1 ms 제한 동작: poll_limit 일반·TSAN + Qualcomm 300 s 실행에서 회귀 없음 / DEVICE_LOST에 대한 효과 분리는 #1에서 다룸 | 불필요 | P1 |
| 6 | Poll 시험 CI 편입 | 완료(호스트+CI 성공) | CI 스텝 추가, engine job에서 Poll 스텝 success 확인(e36e473·9e513e9 계열) | 불필요 | P1 |
| 7 | Poll 추가 시험(다른 타임스탬프·clock 실패) | 완료(호스트+CI 성공) | skew 결함 수정·clock 실패 fail-open·다른 타임스탬프 시험; CI에서 Poll 스텝이 같은 시험을 실행해 success | 불필요 | P2 |
| 8 | Render Replay 실입력 → pipeline-repro | 부분 구현(Android 캡처 선택 UI 추가) | 복원: draw 인자·viewport·scissor·정점/인덱스·버퍼·텍스처(mip 포함)·sampler·attachment 초기 내용·depth/stencil·bias / 미복원: push constant(캡처에 기록 없음)·blend constant·stencil 연산·storage image·layer/3D/압축·앞선 draw 결과 / UI는 CI 컴파일·기기 미확인 | 불필요 | P0 |
| 9 | Android 독립 Draw 실행 | 구현 완료·검증 대기(CI 컴파일 수정 반영 후 재확인 필요) | Draw·타임아웃 선택·판정 단계(ledger 138) / APK·기기 실행 미확인 | 필요 | P0 |
| 10 | UberShader 축소 변형(원인 분리 전용) | 구현 완료·호스트 시험 통과(기기 실행 대기) | v군 사다리 행 약 40개(콜리 스텁·스위치·루프 단위) lavapipe BUILT / Turnip·Qualcomm 미실행 | 불필요 | P1 |
| 11 | fbfetch 제거 변형(원인 분리 전용) | 구현 완료·호스트 시험 통과(기기 실행 대기) | w군 fetch 제거 행 7개(FBK·FBKD·FBKDL·FBS·FBSR 등) / 기기 미실행 | 불필요 | P1 |
| 12 | site 8 실패 단계·VkResult 로그 | 완료(호스트 기준, ledger 203) | 완료 기준=강제 실패에서 단계·VkResult·site 8 로그: arm64-mapped-unit fault injection(create/alloc/bind/init) 통과 / 이미지 뷰 실패 경로는 미포함(별도) | 불필요 | P1 |
| 13 | AUX NVRAM 읽기 전용 덤프 | 구현 완료·검증 대기(Python 도구 + 앱 메뉴 G7BootEnvCompare; ledger 211: 검토문 인용으로 a0a84ad의 네이티브 읽기 전용 내보내기가 실제 기기에서 clone-001·004의 NVRAM 뱅크 2개·Adler 정상으로 정상 종료 — 원본 ZIP은 제가 보지 못했고 Java 메뉴 G7BootEnvCompare 자체의 기기 실행은 없음 → 완료 처리 보류) | 읽기 전용; 합성 aux 시험 / 실제 003·004 aux 실행 미확인(형식이 다르면 "형식 미확인"으로 표시) | 필요(읽기 전용, VM 부팅 없음) | P1 |
| 14 | 003/004 부팅 환경·ROM 비교 | 분석 중(ledger 211: 001·004 실제 내보내기 비교는 검토문 인용으로 진전, 컨테이너 간 대조 결함(matches=none·basesystem=absent·System을 해시로 오인)을 도구에서 수정함 — 수정판 기기 확인 전 / P0 승격; ledger 178: 같은 APK 2429b9a에서 clone-001은 BaseSystem(cmdline 196)로 정상 진행·GPU swap 52, clone-003만 패닉 → 빌드 회귀보다 003 상태 쪽 근거 강화(NVRAM boot-volume 비교로 확정 필요); ledger 177: 003의 마지막 정상 실행 13:04(132da77, root 915·aux 10 쓰기) 직후 첫 실행부터 패닉, 동시에 빌드도 바뀌어 회귀 분리 불가; 12/1 14:43 clone-003 일반 부팅 재실행: cmdline_len=0인데도 약 2초에 같은 rootvp 패닉 → 003 패닉은 cmdline 차이가 아니라 003의 루트 디스크(원본 clone-001/in_progress에서 복제) 상태 쪽 증거가 강해짐, 확정은 아님; S26 3차 로그: 같은 APK 2429b9a에서 clone-004(origin install-pair/done, cmdline_len=0)는 패닉 없이 약 55초 애플 로고·약 155초 진행 막대까지 도달 → rootvp 패닉은 clone-003 상태(BaseSystem 루트 부팅, cmdline_len=196, origin in_progress) 쪽으로 좁혀짐; 003/004 부팅 환경 내보내기 비교 대기. 이전: S26 기기 로그 2차 확보: APK 2429b9a·clone-003도 약 1초 만에 같은 rootvp 패닉, GPU 0·입력 미도달 → 이 APK의 H4·입력·화면 이력과 무관한 부팅 초기 문제; 003 상태 대 코드 회귀는 같은 APK로 clone-004 실행 결과가 있어야 구분; 비교 메뉴 구현, 004 자료 필요) | cmdline/DT 차이 확인 / 004 ROM 해시 | 불필요 | P0 |
| 15 | Recovery 부팅 선택(별도 새 clone) | 부분 구현(R3로 Recovery 진입을 사용자가 기기에서 관찰·로그 부합, 정식 모드·Recovery 메뉴·R1/R2 분리 미검증)(ledger 212: R3 적용 뒤 clone-005 부팅에서 커널 인자가 인자 없음 → `-rootdmg-ramdisk root-dmg=…/67A17420…/boot/50C967CF…/arm64eBaseSystem.dmg`로 바뀐 것을 로그로 확인 — 부팅 경로 변경은 확인, 화면이 Recovery인지는 미확인; 대상 경로가 검토문의 System Recovery(3D3287DE…)와 다름) / 이전 ledger 211: 기본 R3(boot-command+recovery-boot-mode)로 준비, NVRAM 백업·되돌리기, 준비한 복제본을 부팅 창에서 미리 선택, 실행 자료 ZIP에 recovery_stages.txt; 실제 Recovery 진입·iBoot 반응은 미확인, G7BootMode 정식 모드는 계속 닫힘) / 이전: ledger 210: 읽기 전용 통합 진단 추가 — Recovery 대상 자동 대조, BaseSystem 데이터 읽기, Update 로그, NVRAM 후보 출력; 기기 미확인, 선택 기능 미완성 / ledger 207: 검토문이 읽은 001·004 실제 NVRAM 차이(001 boot-command=recover·recovery-boot-mode=iboot·iboot-failure-reason=0x65·boot-volume 없음, 004 boot-volume만 있음; 이 값은 인용이며 원본 내보내기는 저장소에 없음)를 근거로 시험 장치 구현: COW 복제본의 AUX NVRAM만 편집하는 R0~R5 단계. 실제 iBoot가 따르는지는 미확인, G7BootMode 정식 Recovery 모드는 계속 닫힘) | `G7RecoveryExp`(호스트 시험 17개) + 앱 버튼 "Recovery 선택 시험 준비" / 기기 부팅 시험 | 필요 | P0 |
| 16 | lavapipe 시험 계측·재개 | 완료(호스트, ledger 203) | 완료 기준=중단 후 이어하기: progress-unit 일반·ASan·TSan + 대형 FS(255,588 B) --reduce를 200 s에 SIGKILL 후 재실행 → 308행 중 258행 저널 재사용, 57.8 s에 종료 | 불필요 | P1 |
| 17 | repro 출력 판정 | 부분 구현 | 다중 attachment 판정·±1 허용 / clear-only 기준 | 불필요 | P2 |
| 18 | Compute 구간 | 부분 구현(12/1 로그 분석: 미지원 204건은 전부 segment type 1 compute이며 이 실행은 LAGFX_ARM64_COMPUTE 꺼짐이라 "기능이 꺼져 집계된 것"; 켠 실행의 결과가 필요; ledger 206: 미적용 레코드를 태그별로 세는 g7-gpu-compute-unsup 줄 추가, 레이아웃 미상 태그는 추측 구현 안 함) | 실험 옵션(기본 꺼짐)·legacy 변환기 문제 식별 / 기기 로그·주소 수정 통합 | 필요 | P0 |
| 19 | PVG 표면 publish | 부분 구현(ledger 213: 기기에서 1920×1080 PVG 면 1,589장이 게시되고 Recovery 화면이 보임 — 게시 경로 기기 확인; 남은 것: 10 fps 제한·지연 측정, 일반 부팅 화면 내용) / 이전 메모: 문서 완료·게시 경로 끝까지 구현 / docs/g7-surface-publish-status.md | 필요 | P2 |
| 20 | 422f mapped texture | 부분 구현(12/1 로그 분석: 미지원 160건은 모두 site 0, 4:2:2 '422f' 표면에 mtl_format 541을 요청한 경우이며 ms_plane_for가 541을 모름(알려진 값은 1·10 → 휘도, 30 → 색차); 541 = MTLPixelFormatRGB8_422_2P(공개 역공학 자료, 비공식)로 식별; 2평면 결합·반환값 의미는 미확정이라 R8/RG8로 임의 처리하지 않음) | planar422 구현(호스트) / plane offset 미확정·기기 미검증 | 필요 | P0 |
| 21 | S8·Y700 GPU 호환(다음 통합 APK 목표: 두 기기에서 Choose Startup Disk·Macintosh HD 표시, ledger 155) | 분석 중(요구 항목표·기기 체크리스트 완료) | lagfx 하드 요구는 dynamicRendering 하나; 730/725 stock 드라이버 1.1대로 불가 추정, Turnip 필요 / Y700이 725인지 730인지 미확인 / docs/g7-adreno7xx-compat.md | 필요 | P2 |
| 22 | 게스트 키보드·마우스 | 부분 구현(P0로 상향) | xHCI 키보드·virtio 마우스 존재, 버퍼 전달(마우스 11k·키보드 95) 로그; 게스트 소비 증거 카운터(xHCI guest_consumed, virtio 마우스 recycled·config_queries, 주기·종료 로그 줄) 추가 / 게스트 포인터 0,0·GPU 커서 op 0(이전 기기 로그). 새 APK의 마우스 이동·클릭·드래그 실기 확인 대기(ABC 메뉴는 자동 표시라 근거 아님). 호스트 시험 완료·기기 미확인: 절대좌표 직접 경로(USB 태블릿이 실제 있고 strict 꺼짐일 때만, 없으면 상대 폐루프), 드래그(down/up), 해제 우선 처리·큐 포화 안전. 업스트림 트랙패드(Magic Trackpad 2, 포트 2)는 미이식 | 필요 | P0 |
| 23 | 4K 지원 · 실시간 화면(H4 연동) | 부분 구현(23a 4K 동적 크기: 호스트 시험까지 / 23b 실시간 화면 H4: 구현 완료·CI 컴파일 통과(7bdceb4), 기기 검증 대기) | SHM을 해상도별 sparse 파일(최대 8192x4320)로 변경, 4K 31.6 MiB 통과, 검증 함수·시험 95건 / JNI(ui_jni.c)·runner 변경은 NDK 없이 미컴파일, 4K 기기 실행·락 시간(4K ~10 ms 추정) 미측정; H4: G7Exec 전체 화면이 기존 frame_shm을 JNI(g7shm_jni.c)로 읽음(러너 --shm-frame-ms 33, PID 검증, 대기 1장 제한, 파일 자동 복귀) / 실제 FPS·복사 시간·메모리 미측정, display_buf 4096 한도는 유지 | 필요 | 23b 실시간 화면 P0 / 23a 4K P3 |
| 24 | GPU sync guards 간헐 SIGSEGV | 부분 구현(방어 수정 있음 / 근본 원인 미확정 — 원인 해결이 완료 기준이므로 대기가 아닌 부분 구현으로 재분류, ledger 151) | shutdown에 제한 시간 wait-idle 추가+setvbuf; 수정 전 0/150·수정 후 0/40 크래시 = 비재현이라 가설 미증명 | 필요 | P1 |
| 25 | 공통 run_id | 완료(호스트 + 실제 기기 산출물 확인, ledger 148) | G7RunId + lagfx 로그 첫 줄 `g7-run-id:`; 1796011443753 실행에서 VM 로그·GPU 로그 첫 줄·ZIP export-info 모두 20261130-130403-753 일치(run_id_consistent=yes) / 남은 것 없음 | 불필요 | P2 |
| 26 | ZIP 내부 검증 | 완료(호스트 + 실제 기기 ZIP, ledger 148) | G7ZipVerify(CLI)+export-members.txt; 실제 기기 ZIP g7_export_20261130-130403-753에 프로젝트 검증기 실행: `ZIP OK: 153 members`, run_id 일치; 목록 152개의 크기·CRC 독립 대조 불일치 0 / 시간대 다른 PC 검증 결함 수정(Agent J) | 불필요 | P3 |
| 27 | async 컴파일 호스트 시험 모음 | 완료(호스트, ledger 203) | 완료 기준=시험 모음 통과: async 계열 5개 일반·ASan(누수 검사 제외)·TSan(lavapipe 내부 보고만) / LeakSanitizer 보고는 시험 하니스의 mk()가 프로토콜을 해제하지 않는 것(제품 해제 경로는 lifecycle.c) / mapped surface·Compute 활성 경로는 #18·#20 | 불필요 | P1 |
| 28 | 통합 APK CI 확인 | 완료(CI 성공) | 132da77 APK CI 성공(henge-g7-lagfx-test-apk 약 16.7 MB), IPA 성공 / 설치·기기 실행은 이 과제의 범위 밖(완료 기준: CI 성공) | 불필요 | P1 |
| 29 | Android 전용 코드 사전 컴파일 검사(APK 전체 빌드 이전) | 완료(호스트+CI 성공) | tools/check-g7exec-java.sh(STUB/FULL), check-android-jni-c.sh: 중복 정의 재현 시 실패 확인, 실제 android.jar(FULL) 컴파일은 g7exec·lagfx CI 성공(dded28c·8cecc37·7bdceb4), 70303d7에서 JNI 스텁 누락 1건을 실제로 잡아 수정 | 불필요 | P1 |
| 30 | IPSW 다운로더 동시성 시험 플레이키(CI engine, ACT=[0,9] > 8) | 완료(CI 5회 연속 + 로컬 10회, ledger 203) | 완료 기준=CI 연속 3회 이상: 시험 스텝이 실행된 최근 5회(cd274b6·30c6e6e·80a815e·71d5d70·cc357cf) 모두 success, 로컬 10회 모두 "FAILED: none"(로그 보존) | 불필요 | P1 |
| 31 | GPU 단계별 성공률 센서스(기존 로그 전수 분석: 생성·Draw·Submit·Fence·DEVICE_LOST·출력) | 완료(분석 산출물) | tools/gpu-census.py + docs/research/gpu-census*.md/tsv, 34런 / 쌍별 총 시도 수·180초 이후·Adreno 730/725 호스트 모델은 로그에서 알 수 없음 | 불필요 | P0 |
| 32 | MSAA Resolve | 구현 완료·검증 대기(lavapipe) | g7-msaa da772ee: 구현+lavapipe 시험(ledger 이전 항목) / 게스트 MS 캡처 없음(게스트 요청 미관측), 기기 미검증, DeviceInfo MSAASamples=4 변경 금지 | 필요 | P2 |
| 33 | AIR Atomic | 부분 구현 | 변환 매트릭스 evidence/2026-11-28/air-atomic-matrix.tsv(SUPPORTED_V / REFUSED 구분, 예: i64 반환 거부) / 거부 조합 구현·실사용 빈도 확인 필요 | 필요 | P2 |
| 34 | Gamma | 분석 중(ledger 214: 검토문 지적 반영 — LUT 읽기·체크섬 일치는 확인됨; 실제 Gamma 적용·화면 정확성 검증이 남음) | 근거 문서 oss-display-gamma.md(Gamma descriptor 근거) / 현재 구현 대조·누락 확인 중(Agent H) | 필요 | P2 |
| 35 | Blit·Fill·Copy | 부분 구현 | blit_decoder/blit_opcodes로 주요 연산 연결(M5 20%) / 미지원 opcode·mapped 복사 경계 목록 확인 중(Agent G) | 필요 | P2 |
| 36 | 초기 Apple 로고 (+ 부팅 단계별 화면 이력·시간 계측) | 분석 중(화면 이력 계측은 구현 완료·호스트 시험: 러너 --screen-history-dir, FRAME-STAMP·SCREEN-FIRST 로그, 로그 내보내기 포함, 기기 검증 대기; 화면 내용 자동 판별은 하지 않음) | 근거 oss-bootfb.md: 로고는 iBoot가 boot_args.Video 프레임버퍼에 그림(XNU/PVG 아님) / 우리 경로에서 안 보이는 이유 미확정(Agent H) | 필요 | P0 |
| 37 | VBL | 분석 중 | 근거 oss-display-events.md(이벤트 비트 0x8, 마스크 +0x104) / 구현 대조 중(Agent H) | 필요 | P2 |
| 38 | JIT(256 MB 유지) | 구현 완료·검증 대기 | g7-jit3: emit 실패 재시도 정책·카운터·exact-set 메모리 계산 / 기기 로그로 효과 미확인(Agent I가 부팅 구간 비교) | 필요 | P2 |
| 39 | RAM·Swap | 분석 중(ledger 214: P0로 상향 — 004 일반 부팅·005 Recovery 두 실행에서 RSS 2.75→1.1 GiB·swap 1.7~1.9 GiB·blocks/s 10~25배 하락 관측, 인과 미확정; 매핑별 `g7-mem-map:` 계측 추가, 기기 미확인) | 매핑별 계측 기기 실행 → 게스트 RAM·JIT·shmem·GPU 분리, 진단 끔 A/B | 필요 | P0 |
| 40 | GPU 실행 완료율(올바른 출력·이전 APK 대비) | 분석 중(Agent J; ledger 214: 실제 기기 Draw 성공률은 측정됨 — 이번 Recovery 실행도 submit 실패 0; 렌더링 정확성·여러 앱에서의 완료율은 미검증) | #31 센서스는 로그 분석 산출물로 완료; 판정 세분화(지연 성공/완료 미확인/hard timeout/DEVICE_LOST/출력 오류/정상) + sha별 비교표 + 올바른 출력 비율 | 불필요(로그 기반) | P0 |
| 41 | 플랫폼 호환 회귀 관리(Apple·Linux 기존 경로 보호) | 부분 구현(Agent R) | 기존: 파일 분류 감사(Henge 784·lagfx 780파일)·공통 엔진 기본 동작 변경 D1~D20 목록·`tools/platform-compat-gate.sh`·엔진 CI의 핵심 장치 시험 continue-on-error 3곳 제거; 남음: macOS/iOS 실행·arm64 엔진 시험은 CI·기기에서만 확인 가능, D2/D3/D9/D16/D18 소유자 판단, lagfx descriptor ABI 결정 | Apple 실행 확인 필요 | P1 |
| 42 | COW 차등 디스크(복제본 저장공간 절감·초기 상태 복귀) | 부분 구현(runner 생성·초기화 모드, Java 생성·초기화·삭제·부팅 목록·UI 연결, 기기 미검증) | `host/disk_cow.c`(포맷 v02, 수명주기 잠금, 지문, ENOSPC 시험) + **ledger 182: 쓰기 열기의 배타 flock 유지(raw 먼저/COW 먼저 양방향 보호), fd 기반 `hv_cow_open_fds`, `host/cow_clone.h`(COW 복제본 폴더 검증: aux·overlay·lock·cow_state.txt 5줄, 기준은 기존 `hv_clone_open`으로 검증·읽기 전용·폴더 잠금), runner `--cow-clone-dir`, `HvVmConfig.overlay_fds_valid`**. 호스트 시험: COW 91×3 + ENOSPC 8 + cow-clone 30×2. 미연결: Java(`G7Clone` COW 복제본 생성·초기화·AUX 복사, 기준 부팅·삭제 금지, UI), 부팅환경 내보내기 논리 읽기(현재 runner가 거부), 기기 측정 | 필요 | **P0** **ledger 183: runner `--cow-make/--cow-base/--cow-reset`(host/cow_clone.h `hv_cowclone_make`), `G7CowClone`(만들기·초기화·목록·검증), `G7Storage` 삭제의 COW 의존 확인(의존 COW가 있는 기준 삭제 거부, 표식 손상 시 fail-closed), 기준의 일반 부팅 차단, 부팅 목록에 COW 포함, UI 버튼. 부팅 환경 내보내기(COW)와 기기 실행은 미구현·미검증.** |

기술 과제 집계(ledger 216에서 갱신(집계는 tools/report-status.sh) · 영역 A~E 대응과 기기·드라이버 검증표는 `device-driver-matrix.md`): 42건 / 최종 완료 14(#3 #4 #5 #6 #7 #12 #16 #25 #26 #27 #28 #29 #30 #31) / 구현 완료·검증 대기 6(#9 #10 #11 #13 #32 #38) / 부분 구현 14(#1 #8 #15 #17 #18 #19 #20 #22 #23 #24 #33 #35 #41 #42) / 분석 중 8(#2 #14 #21 #34 #36 #37 #39 #40) / 남은 28. (ledger 218: 표 행과 이 줄이 달랐던 #10·#14를 행 기준으로 통일) 완료 기준은 과제 성격별(V1 소스·V2 단위·V3 통합·V4 CI·V5 기기 독립 GPU·V6 VM 실행): 진단·상한·시험 과제는 V2~V4로 완료, GPU 출력은 V5, 부팅 기능은 V6.

완료 기준: 기기 시험 불필요 과제는 호스트 시험+CI 성공 및 정해진 산출물이 있으면 완료 처리. 기기 필요 과제는 기기 검증 전에는 "구현 완료·검증 대기"까지만.


## C. 기존 핵심 개발 항목 20개 (상위 분류) — 40개 기술 과제는 아래 핵심 항목의 세부 과제
| # | 핵심 항목 | 세부 과제(기술 과제 번호) | 담당 에이전트 |
|---|---|---|---|
| 1 | UberShader | #1 #2 #3 #4 #9 #10 #11 #31 #40 | A·B·C |
| 2 | Qualcomm Tile·SIMD·Imageblock | #18 | G |
| 3 | Framebuffer Fetch | #8 #11 #17 | D |
| 4 | MSAA Resolve | #32 | G |
| 5 | AIR Atomic | #33 | G |
| 6 | Texture·Sampler | #8 #20 | D·G |
| 7 | Gamma | #34 | H |
| 8 | Blit·Fill·Copy | #35 | G |
| 9 | 기타 셰이더 변환 | #2 | B·G |
| 10 | macOS 부팅·NVRAM | #13 #14 #15 | E |
| 11 | 초기 Apple 로고 | #36 | H |
| 12 | VBL | #37 | H |
| 13 | PVG 검은 화면 | #19 #12 | H·C |
| 14 | 키보드·마우스 | #22 | I |
| 15 | JIT | #38 | I |
| 16 | Lock·Fence·Writeback | #3 #4 #5 #24 #27 | F |
| 17 | RAM·Swap | #39 | I |
| 18 | 화면 출력·4K | #23 | H |
| 19 | 실행 안정성 | #24 #25 #26 #29 #30 | F·J |
| 20 | Android APK | #28 #29 | 통합·J |

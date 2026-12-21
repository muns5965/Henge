# 원본(iOS/Apple Metal) 대 Android(lagfx Vulkan) — 부팅 정지 관련 미확인 항목 정리

상태: 읽기 전용 분석 문서. 제품 코드·기본값·CI·APK·push 변경 없음. 기기 실행 없음. 원본 기준 = 업스트림 포크점 17e9ed9d의 `devices/pvg_lite.c`·`devices/pvg_metal.m`(이 저장소 이력에서 `git show`로 읽음). Android 기준 = 이 브랜치 HEAD(362c0c87)와 libapplegfx-vulkan HEAD 7afb67c(읽기만).
표기: [확인]=이번에 소스에서 직접 읽음, [추정]=확인된 사실에서 끌어낸 해석, [미확인]=현재 자료로 판별 불가. 앱 쪽 옵션은 "(launcher)"로만 적는다.

## 0. 범위와 재사용한 기존 감사

조정자 지시에 따라 전면 재감사는 하지 않았다. 아래 기존 결과를 그대로 받아 쓰고, 그것들이 열어 둔 항목과 그 이후 바뀐 것만 다룬다.

- 원장 152/160(공통 엔진 호환 감사 D1~D74: SCTLR·CNTVOFF·HV_SWITCH_FLUSH 기본 OFF 모두 업스트림과 동일), 221(업스트림 대비 1차 감사), 234(GPU 구조 검토), 470(설치 경로 대 원본), 476(네트워크 대 원본: 결함 미발견), 564~567(원본 커밋 대조, `open-items-register.md` 관리대장), 649(REDEFINE/타임아웃 소스 감사).
- `completion-irq-analysis.md`(완료 통지 경로 12개 전부 호스트 쪽 정상, 게스트 IAR/EOIR 확인), `redefine-timeout-source-audit.md`, `gap-vcpu-busy-analysis.md`, `hello-freeze-log-analysis.md`, `oss-display-gamma.md`/`census.md`(게스트가 실제로 만지는 MMIO 레지스터 목록: 0x1014·0x1018·0x102c·0x100c·0x1034·0x1200·0x1220·0x122c만).
- 관리대장 B절이 이미 분류한 업스트림 후속 커밋(0fa98dbb VBLANK=등가 구현 있음·기본 OFF, d3e3659 해시 이식, 1f0c0c60/73a9315a, 623d9f11 등)은 다시 보지 않았다. 이 저장소 이력에는 포크점 이후 업스트림 커밋이 없어(원장 566: 같은 내용을 다른 형태로 가짐) 직접 읽지 못했다 [미확인].
- 포크점 이후 이 브랜치의 `core/`·`devices/` 변경 171개 중 12/16 이후는 전부 관찰용(INSTR-001/002, g7-pc-hist, 입력 로그) 또는 다운로드·입력 경로다(`git log --since=2026-12-16 -- core devices host`). GPU 명령 처리·완료·표시 이벤트 코드(`devices/pvg_lite.c`·`pvg_lagfx.c`)는 12/16 이후 변경 없음 [확인]. lagfx 쪽 12/16 이후 변경은 핀 갱신 기준 fe962cf→114d667→f758fb5→1773a7d(관찰 로그, ring 512, `LAGFX_DROP_TASK_OPERAND` 스위치)뿐이다 [확인: `git log` 핀 줄].

## 1. 열린 항목 표 (먼저)

각 칸: 원본(근거) / Android(근거) / 정지를 막을 수 있는 구체적 이유 / 가장 싼 가역 실험(코드·기본값 변경 없음, 기존 (launcher) 옵션 또는 기존 로그 읽기).

| ID | 항목 | 원본 | Android | 막을 수 있는 이유 | 가장 싼 실험 | 상태 |
|---|---|---|---|---|---|---|
| X1 | 표시 이벤트 VBL ON이 보낸 비트 | 업스트림 VBLANK은 기본 OFF(관리대장 B). 원본 Metal 경로는 +0x1014를 한 번도 세우지 않음(원본 pvg_lite.c `gfx_read`: 0x1014는 기록값 반환, 장치가 쓰는 곳 없음) | `pvg_lite.c:1731` 틱이 `en & 9u`(bit0·bit3)를 +0x100에 OR하고 원인 비트·IRQ를 보냄. 같은 파일 1597~1599 주석의 참고 구현 정의로 bit2=online, bit3=offline. 게스트 enable 단어는 전 런에서 0xc(bit2·bit3)이고 bit0은 한 번도 안 켬(관리대장 17, `completion-irq-analysis.md` P8). ON 런(170930-696)은 틱 36000개가 전부 bit3였고 swap 0, 18명령/638 s | [추정] 게스트가 요청하지도 않은 VBL이 아니라 "offline" 후보 비트를 매 16 ms 보냈다. ON이 OFF보다 나빴던 결과와 부합. 즉 "VBL ON = 0 swap"은 VBL 효과가 아니라 bit3 효과일 수 있어, 원본 동작(이벤트 없음)과의 비교 근거로 쓸 수 없다. bit2(online)를 enable 직후 한 번만 보내는 실험은 현재 `LAGFX_VBL_EXP` 값(`tick_none`, `bit3_once`, `swap_no_or2`, `bit3_on_enable`; `pvg_lite.c:1676`)에 없다 | 기존 옵션 `tick_none` + 표시 이벤트 ON: 틱은 아무것도 안 보내고 swap 원인 비트만 남아 "bit3 틱"과 "swap 원인 신호"를 분리한다(`pvg_lite.c:1743`). 이미 있는 (launcher) 체크박스만 사용. 이 조합을 실제로 돌린 기록은 못 찾음 | 비트 의미 [추정], 조합 미실행 [미확인] |
| X2 | 4096 B 초과 링 명령은 처리 없이 건너뜀 | `do_channel`은 길이 제한 없이 `malloc(hdr[1])` 복사 후 처리(`pvg_lite.c` 원본 615행). exec 한 건은 `12+8·nres+16·nbuf` 바이트이므로 nres가 ~500을 넘어도 원본은 실행 | `channel_compute_dispatcher.c:671~679`: a64이고 `length > LAGFX_COMPUTE_MAX_CMD_BYTES(4096)` 이면 경고만 남기고 명령을 건너뛴 채 stamp만 완료. 근거 상수 `state.h:39 LAGFX_MAX_RING_READ=4096`(scratch). 루트 링은 `channel_0_dispatcher.c:497~501`에서 같은 길이 초과 시 rp를 안 올리고 break(그 링 정지). exec의 sanity 한도는 따로 nres≤4096(`arm64_exec_decode.h:24`)이라 링 쪽 4096 B가 먼저 걸림 | [추정] 복잡한 합성 화면(자원 수백 개)에서 exec가 조용히 사라지면 그 프레임은 그려지지 않고 stamp만 완료되어 게스트는 정상으로 보임. 사라진 그리기가 "다음 화면이 안 나옴"과 같은 모양. 지금까지 이 건너뜀 경고를 센 기록은 없음(`grep "exceeds scratch" docs` 0건) | 이미 있는 lagfx 로그에서 `exceeds scratch`와 `g7-cmdfull ... len=`(4096 초과)만 검색. 새 실행 불필요 | 소스 [확인], 발생 여부 [미확인] |
| X3 | 루트 링 명령이 x86 번호로 실행됨 | `do_root`(원본 93~128행)는 0x38과 0x3a만 처리, 나머지는 stamp만 | `channel_0_dispatcher.c:142~370`: ARM64에서 0x20만 가드, 0x00 DEFINE_TASK2·0x01 DELETE_TASK·0x02 MAP_MEMORY2·0x26~0x2a·0x30·0x33 등은 x86 의미로 실행(`FIFO_OPCODE_MATRIX.md`는 ARM64 번호가 이 열거와 다르다고 명시) | [추정] 게스트가 ARM64 번호로 보낸 root 명령이 우연히 x86 핸들러와 같은 번호면 task 삭제·메모리 매핑 같은 부작용이 생긴다. 루트 명령은 런당 8개뿐(`irq_raised = compute_commands + 8`)이라 영향 범위는 작음. 8개가 무엇인지 이 문서에서 못 읽음 | 기존 로그의 `ch0 drain`/`g7-cmdfull`·diag cmd 줄에서 root op 8개 번호만 나열해 0x38·0x3a 외가 있는지 확인(로그 읽기) | [미확인] |
| X4 | GetDeviceInfo2 MSAA 값 | 원본은 키 0x01 = 4 고정(`pvg_lite.c` 원본 device_info) | `ops_misc.c:350`: 호스트가 정확히 그릴 수 있는 최대로 낮춤(바닥 1). 나머지 키는 표 동일(원본 표 그대로) | [추정] Adreno/Turnip이 4x를 못 주면 게스트가 받는 값이 달라져 렌더 경로 선택이 달라짐. 반대로 4면 동일 | 기존 로그에서 `CmdGetDeviceInfo2: MSAASamples lowered` 와 `msaa devinfo caps` 줄 검색 | [미확인] |
| X5 | 게스트 RAM·vCPU 기본값 | iOS 앱은 `Device.suggestedRAMGB` 4/6/8 GB(`ios/Henge/Hardware.swift:38~41`), vCPU 기본 4(`@AppStorage("henge.cpus") = 4`, `InstallView.swift:18`), Mac CLI 4096 MB·3 vCPU(`host/main.c:31,922`) | 클론 러너 기본 2048 MB·2 vCPU(`ui_runner_vm_clone.c:570`, `G7GuestRam.java:23`) | [추정] 2 GB는 원본이 권장하는 최소 이하. 공백 직전 구간에 큰 페이지 폴트 3~7만/10 s가 있음(`completion-irq-analysis.md` §0-4)이라 메모리 압박으로 게스트 서비스 시작이 느리거나 타임아웃될 수 있음. 원장 470에서 "인과 미증명"으로만 남음 | (launcher)의 RAM 선택 4096 MiB(기존 옵션, 기본값 변경 없음), vCPU는 그대로. 기기 총 메모리 요건은 앱이 거절 메시지로 검사. 4096 부팅 자체가 미검증이라 결과가 정지 해소가 아니라 "달라졌는가"만 본다 | 차이 [확인], 영향 [미확인] |
| X6 | 표시 크기·물리 mm | 원본 iOS는 기기 Retina 해상도를 모드로 전달(`henge-vm.c:154`), mm는 `set_size_mm` 호출자가 없어 400 mm 폭 기본 | Android 기본 1920×1080, mm는 환경 변수 `HV_DISPLAY_MM`(`ui_runner_vm_clone.c:717`)로만 바뀌는데 클론 러너는 `HV_*`를 지움 → 사실상 400 mm 고정 | 관리대장 8(게스트가 960×540 논리 화면으로 시작하는 이유 미해결)과 같은 항목. 밀도가 달라 게스트의 HiDPI 판단과 창 배치가 원본과 다를 수 있음. 정지 원인이라는 증거는 없음 | 기존 로그 `g7-display-mode: event=announce ... physical_mm=` 줄로 실제 전달값 확인(읽기만). 값을 바꾸는 시험은 하지 않음 | [미확인] |
| X7 | 장치 락 위 직렬화 vs 원본 단일 worker | 원본: 모든 채널 명령이 `hv_pvg_metal_submit`의 단일 직렬 큐에서 순서대로 처리, 비GPU 명령은 GPU가 쉬면 즉시 완료(`finishChannel`, 원본 pvg_metal.m 1857행) | Android: 도어벨을 친 vCPU 스레드가 exec 락 아래 직접 드레인, 미끝난 exec 뒤 명령은 링에 남기고(rp 미전진) 완료 큐·10 ms 틱·0x1018/0x100c 읽기가 재시도(`channel_compute_dispatcher.c:700~735`, `arm64_completion.c`) | 공백 중에는 held/pipe_wait/cq_pending가 전부 0(`completion-irq-analysis.md` §0-3)이라 공백의 원인이 아님 [확인]. "Get Started가 가끔만 됨" 같은 정지 직전 구간에서의 보류는 별개로 미관찰 | 기존 `g7-gpu-idle`·`g7-ring-state` 줄에서 정지 직전 held_chan_mask와 rp≠wp 채널 수 확인(읽기만) | 공백 [확인 아님-무관], 직전 [미확인] |
| X8 | 배리어 포기 후 소비자 데이터 | 원본: `submitted` 기준 대기, 20000회 후 통과(원본 `do_channel`의 barrier 루프) | lagfx도 같은 의미 이식(`arm64_completion.c:69,436,449~467`). 소비자 픽셀·버퍼 내용은 시험 없음(관리대장 3·22) | Language 이후 정지 로그에서 timeout 0건이라 원인 아님 [확인]. 새 정보 없음 | 로그의 `barrier_timeouts`만 확인 | 정책 미결 |
| X9 | 평면 번호·x420/420f·표면 공유 | 332f548 / 1f0c0c60·73a9315a / ce2b938 | 관리대장 1·2·6·9·19·B절 그대로 | 캡처 50건이 전부 평면 0이라 후보 아님(관리대장 19). x420/420f 전송 여부 미확인 | 새 로그의 record plane index 확인만 | 기존 상태 유지 |

## 2. 정지 관련 부분의 분류 (원본 동일 / Android 추가 / 원본 대체)

| 구분 | 내용 | 근거 |
|---|---|---|
| 원본과 동일(줄 단위 대조는 160·566에서 완료) | CPU/JIT/MMU 엔진, GIC, 타이머, vmapple 보드, virtio-blk/net/input/snd, PL011/PL031, SCTLR 비트·CNTVOFF 0 시작, HV_SWITCH_FLUSH 기본 OFF | 원장 160 |
| 원본과 동일(이번에 확인) | 표시 페이지 기록(`display_set_page`/`display_ack`/`display_swap`: +0x00..+0xfc0, +0x100 값 4 / OR 2, `pvg_lite.c:307~345,911~970` 대 원본 158~255행), Device Info 표(원본 `device_info[]` 그대로, MSAA 키만 X4), 0x20 task 캐시 버림·0x25 객체 제거·0x38·0x44·커서 op 4/5 무시, 배리어 의미(`submitted` 기준), MMIO 0x122c=1·0x1034 쓰기-읽기 | `channel_compute_dispatcher.c:116~165,201~287`, `ops_misc.c:298~340`, `doorbell.c:313~347` |
| Android 전용 추가 | `pvg_lagfx.c` 접착(락 순서·tick trylock·redrive worker·write-back 가드), VBL 실험 스위치와 진단(`pvg_vbldiag.h`), 완료 지연 큐, 디스크·네트워크·USB 호스트 계층, 러너의 RAM/vCPU 기본, 틱 폴링, WFI 단조 시계(588939da: 12/11, 160 이후지만 시계 종류만 바꾸는 변경이고 `g7-vtime` ratio 0.999999~1.000002로 별도 확인됨) | `pvg_lagfx.c:1~200`, 원장 649 |
| 원본을 대체한 구현(Metal → lagfx Vulkan) | 명령 실행 전체(`pvg_metal.m` 2600줄 → lagfx `src/protocol/arm64_*`, `air2spv`, `vulkan`). 원본은 게스트 메모리를 NoCopy 버퍼로 GPU가 직접 읽고 쓰지만(원본 pvg_metal.m 268, 893행) lagfx는 자원 거울(host_valid/guest_stale) + 정책별 write-back. 완료는 MTLCommandBuffer 핸들러 → fence 폴링 큐(`arm64_completion.c`). 화면은 CAMetalLayer → 프레임 펌프 | `memory-coherence-audit.md`, 원장 161·477 |

## 3. 이미 닫힌 것(재조사 안 함)

완료 stamp/IRQ 경로(P1~P12 전부, 게스트 IAR/EOIR 일치, 공백 중 호스트 대기 0), stamp 셀 단조(원본은 무조건 저장, lagfx는 max 규칙이나 5개 런 4156~7089건에서 cell==stamp, 감소 0), 가상 시간·WFI, VBL 기본 OFF(원본도 기본 OFF), MMIO 읽기 되돌림 차이(0x1040 이후는 0 반환, 게스트가 0x1200대를 읽지 않음: `census.md` M15), 네트워크, 공통 엔진 D1~D74.

## 4. 게스트 내부 진단을 우회 없이 얻을 수 있는 기존 호스트 신호 (제안만, 구현 안 함)

macOS 보안·초기 설정을 건드리지 않고, 호스트가 이미 보는 값만 쓴다.

1. virtio-blk 접근의 LBA 구간 히스토그램과 읽기/쓰기 비율(원장 649·`completion-irq-analysis.md` §10 제안): 정지 중 같은 구간 반복 읽기면 게스트 서비스가 재시도 중, 없으면 대기.
2. 게스트 네트워크 패킷 방향·목적지(slirp 카운터 `rx_qdrop`/`dns_q`/`tcp_rst`, 원장 476): Setup Assistant는 시작 시 Apple 서버(DNS·TLS)를 조회하므로 정지 직전·후 DNS 질의 이름 목록은 "어느 서비스가 살아 있나"를 보여 준다. 질의 이름만 기록하고 페이로드는 보지 않는다.
3. 시리얼/콘솔 출력: 부팅 로그는 iBoot 종료 표시로 끝나고 cmdline이 비어 있음(원장 627) → 신호 없음. 유일하게 유효한 값은 pvpanic/PSCI 정지 기록.
4. virtio-snd 재생 요청 유무: Setup Assistant 화면은 효과음을 내는 경우가 있어, 오디오 스트림 열림/데이터 도착 시각은 "해당 서비스가 그 단계에 도달함"의 단서(내용은 보지 않음).
5. 입력 장치 소비: `xfer_events`/`key_events`(관리대장 17)는 게스트가 입력 큐를 비우는지 보여 줌(WindowServer 생존의 간접 신호).
6. GIC 인터럽트 번호별 IAR 수와 마지막 접촉 시각(타이머·virtio·gfx·iosfc·USB), iosfc 도어벨 수(`pvg_lite.c:1566` 매퍼 처리 카운터는 아직 없음): 장치별 "마지막으로 게스트가 만진 시각"으로 공백 중 어떤 장치도 안 건드리는지 구분.
7. 공백 중 vCPU의 TTBR0/ASID PC 히스토그램(`g7-pc-hist`, 12/20 추가: 어느 주소 공간의 코드가 도는지, 커널/특정 프로세스 구분): 이미 있는 관찰용 줄.

## 5. 요약

- 이번 문서가 새로 확인한 소스 차이: X2(4096 B 초과 명령 건너뜀), X1(VBL ON 실험이 bit3만 보냈고 기존 실험 목록에 bit2 없음), X3(root 명령 x86 번호 실행 가능성), X4(MSAA 값 낮춤).
- 재조사로 새로 닫은 것 없음. 정지의 원인이라고 증명된 항목 없음.
- 모든 실험은 기존 (launcher) 옵션 또는 기존 로그 읽기이며 기본값은 바꾸지 않는다.

## 정정 (2026-12-21, 외부 검토 + 소스 재확인)
- X1: 원본이 쓰는 값 8은 bit 3이고(`git show 0fa98dbb`), 우리도 `en(0xc) & 9 = 8`로 같은 비트를 보낸다. bit 3을 "offline"으로 보는 해석은 추정이며 원본의 "refresh event" 설명과 충돌하므로 단정하지 않는다. 진짜 차이는 `display_cause`(+0x1014 원인 비트) 갱신 여부다. bit 2는 `display_set_page`에서 최초 1회 이미 기록된다(기존 VBL ON 로그에서 확인됨).
- `tick_none`은 주기 이벤트 억제이며 기존 APK에서 선택 가능하다(신규 개발 불필요). "bit 2 한 번 보내기"와 다른 실험이다.
- X2(4096 B 초과 명령): 기기 로그 7개 모두 "exceeds scratch" 0건 → P2. X4(MSAA): 7개 모두 advertised=4, 원본과 같음 → 후보에서 하향 (외부 검토가 로그 7개를 직접 검색; 제가 가진 export는 6개에서 0건).

# 입력 경로 비교: Apple(macOS/iPadOS) Henge vs Android 러너 (과제 #22, Agent I4, 2026-11-30)

범위: 저장소 소스만. 기기·게스트 실행은 하지 않았다. 표기: **PROVEN** = 소스에서 직접 확인(file:line), **INFERRED** = 소스에서 추론, **UNKNOWN** = 저장소에 증거 없음.
행 번호는 이 변경을 포함한 커밋 기준.

## 0. 결론 먼저
1. **게스트에 보이는 가상 장치는 Apple과 Android가 같은 코드다.** 키보드 = xHCI 가상 USB HID 키보드(`devices/xhci.c`, `hv_xhci_key_linux` :757), 마우스 = virtio-input REL 마우스(`devices/virtio_input.c`). Apple 앱(iOS `Trackpad.swift`/`Hardware.swift`, mac `pvg_mac.m`)도 Android 러너도 이 두 장치만 쓴다 (PROVEN: `host/vm.c:1050 hv_vm_key`, `:1060 move_now`).
2. 따라서 "Apple에서 되고 Android에서 안 되는" 차이는 **장치 응답/디스크립터가 아니라 호스트 쪽 호출 방식**(절대좌표 폐루프 vs 상대 이동, 호출 스레드, 이벤트 양)에 있다. 장치 응답(config space) 쪽에서 포인터 분류를 막을 만한 결함은 소스에서 찾지 못했다(§3).
3. 저장소에는 **Apple Virtualization.framework(VZ)의 포인팅 장치(VZMacTrackpad, VZUSBScreenCoordinatePointingDevice 등)에 대한 증거가 없다** (grep 결과 0건, `AppleVirtIOInput` 문자열은 `devices/virtio_input.c:43` 주석과 `.h:10` 주석뿐). VZ가 게스트에 어떤 장치를 주는지, 어떤 event code/ABS 범위를 쓰는지는 **UNKNOWN**. 이 문서는 VZ와의 비교를 하지 않는다.
4. "Apple에서 이 마우스가 동작함"의 증거: 코드 주석과 iOS 앱이 이 경로로 사용자 입력을 보낸다는 사실뿐(`ios/Henge/Trackpad.swift:86`, `Hardware.swift:214`). 게스트 WindowServer가 이 마우스로 커서를 움직였다는 로그/문서는 저장소에서 찾지 못함 — **UNKNOWN**(INFERRED: 휠 가속 수치 측정 주석 `Trackpad.swift` "measured: 8 units 4 px"가 있어 iOS 앱에서는 동작했던 것으로 보인다).

## 1. 차이표
| # | 항목 | Apple (macOS/iPadOS) | Android 러너 | 라벨 |
|---|---|---|---|---|
| 1 | 마우스 장치 | virtio-input device type 18, `hv_virtio_input_create(..., HV_VINPUT_MOUSE)` (`devices/vmapple.c:329-331`) | **동일 코드** | PROVEN |
| 2 | 키보드 장치 | xHCI HID 키보드 `hv_xhci_key_linux` (`devices/xhci.c:757`) ← `hv_vm_key` (`host/vm.c:1050`) | **동일** (`host/ui_runner_vm_clone.c:65` `.key = hv_vm_key`, 키는 shm CMD로 러너에 도달: `host/runner_vm_core.c:65`) | PROVEN |
| 3 | virtio 키보드(두 번째 장치) | 생성됨(vmapple.c:330) 이나 `hv_vm_key`는 사용 안 함 | 동일 | PROVEN |
| 4 | 마우스 이름/ID | "HengeVM Mouse", BUS_VIRTUAL(6), vendor 0x0627, product 2, version 1 (`virtio_input.c:33,42-49`) | 동일 | PROVEN |
| 5 | INPUT_PROP | 마우스 `INPUT_PROP_POINTER`(bit0) (`virtio_input.c:51-55`) | 동일 | PROVEN |
| 6 | EV_BITS | KEY: BTN_LEFT/RIGHT/MIDDLE, REL: X,Y,HWHEEL(6),WHEEL(8) (`:57-72`). ABS 없음, ABS_INFO 없음 | 동일 | PROVEN |
| 7 | config select 엣지 | select/subsel 1바이트 또는 2바이트 쓰기, 크기/데이터 영역 쓰기는 무시 (`config_write`). 호스트 시험 추가(§4) | 동일 | PROVEN |
| 8 | 이벤트 형식 | 8바이트 `{type u16, code u16, value u32}` (`poll`), 이동 = REL_X, REL_Y, SYN; 버튼 = KEY, SYN; 휠 = REL, SYN (`vm.c:1060-1120`) | 동일 | PROVEN |
| 9 | 이동 모델 | **상대(open loop)**: 손가락/트랙패드 델타를 그대로 `henge_vm_mouse_move` (`Trackpad.swift:71-86`, `Hardware.swift:222-232`, mac `pvg_mac.m:610-616`) | **절대→상대 폐루프**: 목표 위치를 두고 게스트 포인터 되돌림(`hv_vm_pointer`, `vm.c:1125`, 디스플레이 페이지 +0xe00)을 읽으며 감쇠 스텝 전송 (`host/touch_input.c`). 되돌림이 없으면 좌상단 홈 후 1:1 dead reckoning | PROVEN |
| 10 | 게스트 포인터 되돌림 사용 | iOS는 `henge_vm_pointer`를 SessionView/Autopilot에서만(자동화·표시용) (`SessionView.swift:413`, `Autopilot.swift:91`). 일반 사용자 입력은 되돌림 불필요 | 모든 터치 이동이 되돌림에 의존. 되돌림 값이 얼어 있으면 → stale → 재홈 반복(이번 변경 전) | PROVEN |
| 11 | 이벤트 양/속도 | 사람 손가락 이벤트율(≈60–120 Hz) × speed(2~3) | 폐루프 틱(10–20 ms)마다 스텝 가능, 되돌림이 계속 바뀌면 상한 없음(이번 변경 전). 이동 상한만 `HV_TOUCH_STEP_MAX 200` | PROVEN |
| 12 | 호출 스레드 | Apple: GCD 직렬 큐 `henge.pointer` (`vm.c` `pointer_post`), 휠은 호출자 스레드 | Android: 직렬 워커 스레드(동일 의미), 휠은 호출자 스레드. 러너는 shm 명령 소비 스레드 → `hv_vm_*` | PROVEN |
| 13 | SYN 묶음의 원자성 | 이동의 REL_X/REL_Y/SYN이 개별 lock으로 큐잉 → 휠(다른 스레드)이 사이에 끼어들 수 있었음 | 동일(공통 결함) → **이번에 수정**(§2 D21) | PROVEN |
| 14 | 큐 오버플로(4096) | 가장 오래된 단일 이벤트 폐기(SYN/버튼 에지 손실 가능) | 동일 → Android 러너만 **옵트인 수정**(D22) | PROVEN |
| 15 | 게스트 버퍼 미게시 중 이벤트 | 큐에 보관, 첫 버퍼 게시 후 한꺼번에 전달 (`poll`, `event_buf_empty`) | 동일. 폐루프가 그 사이 계속 전송하면 오래된 이동이 몰려서 전달됨 | PROVEN/INFERRED |
| 16 | 전달 타이밍 | CPU0 tick마다 `hv_virtio_input_poll`(키보드→마우스), 배치당 인터럽트 1회 (`vmapple.c:240-241`) | 동일 | PROVEN |
| 17 | 마우스 우클릭 | iOS: 버튼 1 → `button_now`: 우 Control 누름+왼쪽 클릭 (`vm.c:1084-1104`, 50 ms sleep) — 즉 Control-클릭으로 구현 | 동일 함수 | PROVEN |
| 18 | 키 코드 표 | Linux→HID `linux_to_hid[256]` (xhci.c:738). iOS는 `henge_vm_key(code)` 직접 (`Input.swift:146`) | Android keycode→Linux (`host/key_map_table.h`)→같은 표 | PROVEN |
| 19 | 입력 소비 증거 | 없음(앱이 보이는 화면으로 확인) | xHCI `guest_consumed`, virtio `recycled`, `INJECT` 로그 | PROVEN(Android만 계수기 있음) |
| 20 | VZ 포인팅 장치 비교 | — | — | **UNKNOWN**(저장소에 증거 없음) |
| 21 | AppleVirtIOInput의 EV_BITS 질의 순서/내용 | 알 수 없음(런 로그에 `select_seen` 출력 문서 없음: `grep select_seen docs` 0건) | `select_seen/ev_bits_types_asked` 계수는 INJECT 줄에 나오나 결과 로그가 저장소에 없음 | **UNKNOWN** |

## 2. 구현한 변경 (모두 호스트 시험, 기기 검증 아님)
| ID | 변경 | 범위 | Apple/Linux 기본 동작 |
|---|---|---|---|
| D21 | `hv_virtio_input_send_group()`: 한 번의 lock으로 REL_X/REL_Y/SYN(또는 KEY/SYN, REL_WHEEL/SYN) 묶음을 원자적으로 큐잉. `host/vm.c`의 `move_now`, `left_update`, 중간 버튼, `wheel`이 사용 | **공통 엔진(`devices/virtio_input.c`, `host/vm.c`)** — 모든 플랫폼에서 이동 REL과 SYN 사이에 다른 스레드의 이벤트가 끼는 결함 수정 | 한 스레드만 보낼 때 바이트 열 동일. 달라지는 것은 끼어들기 불가뿐 |
| D22 | `hv_virtio_input_set_coalesce()` (기본 OFF): 게스트가 아직 안 가져간 연속 이동 묶음을 합산 병합(축당 ±200 한도), 가득 차면 버튼/키 에지가 없는 묶음 단위로 폐기 | 장치 코드는 공통이지만 **기본 OFF**, `host/ui_runner_vm_clone.c`(Android 러너)만 켬 | macOS/iOS/Linux 기본 OFF — 시험으로 확인(OFF: 3 이동 = 6 이벤트, OFF 오버플로 = 기존대로 단일 이벤트 폐기) |
| T1 | `host/touch_input.c` **유한 open-loop + 속도 제한**: 정지 목표에 대한 폐루프 스텝이 `HV_TOUCH_LOOP_BUDGET`(40)을 넘기고 진척(목표까지 거리가 2 px 이상 줄어듦)이 없으면 `HV_TOUCH_OPEN_MS`(4 s, 재발 시 2배, 최대 32 s) 동안 되돌림을 무시하고 홈 최대 1회 + dead reckoning만; 끝나면 8스텝만 재시도; 확인된 도착이면 전부 초기화. 모든 이동은 토큰 버킷(100/s, burst 64) | Android 전용 파일(`host/touch_input.c`는 Apple 빌드에 없음) | 해당 없음 |
| 시험 | `tests/test_virtio_input_events.c` +28건(14→42)(config 응답, select 엣지, send_group, 병합/한도/오버플로/OFF 회귀, 상태 줄), `tests/test_touch_openloop.c` 신규 10건, `tools/g7-input-test.sh`에 등록 | 시험 전용 | — |

## 3. 장치 응답에서 "포인터로 안 보일" 만한 결함 검토 (결과: 소스상 결함 없음)
- 이름/serial/devids/props/EV_BITS 응답은 QEMU virtio-input 마우스와 같은 모양이다(상대 X/Y, 휠, 3 버튼, INPUT_PROP_POINTER). 이전에 없던 응답(EV_REL 누락, BTN_LEFT 누락 등)은 없다 — 이번 시험이 이를 못박는다(§4).
- config 크기 필드 0 응답(미지원 select/EV 타입/ABS)은 virtio 규격대로.
- 키보드 devids 주석(`virtio_input.c:43`): "AppleVirtIOInputKeyboard는 벤더를 항상 Apple(0x5ac)로 말한다"는 이전 실험 메모. `HV_KBD_PRODUCT`/`HV_INPUT_ORDER` 환경 변수는 실험용으로 남아 있다. 이들이 효과가 있었는지 기록은 없음(UNKNOWN).
- 확인 못 한 것: 실제 macOS 게스트 드라이버가 EV_SYN/EV_REP/EV_LED 질의에 어떻게 반응하는지(UNKNOWN). 이를 알려면 게스트 로그의 `ev_bits_types_asked`/`select_seen` 값이 필요하다(기기 런 로그).
- 그래서 "Android에서 커서가 안 움직임"의 원인 후보는 장치 응답이 아니라 (a) 게스트 쪽 HID 소비 여부(미확인), (b) 되돌림 값(디스플레이 페이지 +0xe00)이 게스트 커서와 무관할 가능성(폐루프가 되돌림에 의존), (c) 이벤트 폭주/순서다. (b)·(c)를 이번 T1/D22가 제한한다. (a)는 기기 로그 없이는 풀 수 없다.

## 4. 호스트 시험
`make test-xhci-keys`(xhci 27+virtio 입력), `make test-pointer-overlay`, `tools/g7-input-test.sh`(plain+ASan/UBSan), `tools/check-no-test-flags.sh`, `tools/g7-exec-launcher-test.sh`. 결과는 커밋 메시지·보고서 참고.

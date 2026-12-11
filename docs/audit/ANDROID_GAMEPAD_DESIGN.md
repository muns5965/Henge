# B-021 게임패드와 B-003 명시적 Recovery 부팅 — 평가와 설계 메모 (구현 없음)

작성 2026-12-11. 소스 읽기와 기존 문서만 사용했고 기기 자료는 요청하지 않았다. 구현은 하지 않았다: 둘 다 제품 결정이나 증거가 먼저 필요하다.

## 1. B-021 게임패드

### 1.1 지금 게스트가 받는 입력 [V: 소스, Y700 실행 로그]
- 포트 1: USB HID 키보드, 포트 2: USB HID 태블릿(QEMU usb-tablet 설명자). `devices/xhci.c`의 `hv_xhci_configure`가 `x->nports = tablet ? 2 : 1`로 포트 수를 정한다(1117행 부근). 기기 설명자·보고서 설명자·엔드포인트는 장치 표 두 칸(키보드, 태블릿)에 고정돼 있다(109–110행). Supported Protocol 능력은 포트 1만 USB 2.0으로 선언한다(702행 부근 주석).
- Y700 실행 20261211-001843-269의 종료 줄: 키보드 key_events=172 delivered=172 guest_consumed=yes, 태블릿 events=15 delivered=15 guest_consumed=yes. 게스트는 두 장치를 모두 구성했다.
- 앱 쪽 입력은 `G7InputMap`(키 이름 → 러너 `inject` 명령)과 `host/input_inject.c`뿐이며 MotionEvent 조이스틱 축·게임패드 키 코드를 다루는 코드는 없다(전수 검색, 이름: gamepad, joystick, SOURCE_JOYSTICK, MotionEvent.AXIS).
- 업스트림 비교 문서(THREE_WAY_CONFLICTS_2.md 19, 49–50행)는 포트 2에 Magic Trackpad 2를 쓰는 **설계 분기**를 기록한다. 그 문서·COMMON_PARITY에서 게임패드·소비자 제어(Consumer Control) HID 경로는 찾지 못했다.

### 1.2 구현하려면 필요한 것
1. xHCI: 포트 3(또는 그 이상)과 새 장치 종류(`HV_XHCI_DEV_GAMEPAD`), 장치/구성/보고서 설명자, 인터럽트 IN 엔드포인트, 보고서 큐(키보드·태블릿의 `thead/ttail`과 같은 구조), SET_IDLE/SET_PROTOCOL 처리, `hv_xhci_configure`의 `nports`와 `MaxPorts` 광고(게스트가 읽는 값) 확장.
2. 러너 `inject` 명령에 게임패드 축·버튼 전달(`host/input_inject.c`), 앱의 MotionEvent(AXIS_X/Y/Z/RZ/HAT, 버튼 KeyEvent)를 보고서 필드로 변환.
3. 호스트 시험: 설명자 구조 시험, 보고서 직렬화, 큐 포화·재동기화(태블릿 시험 `tests/`를 본뜸), 구성 해제 시 상태 초기화.
4. 게스트 쪽 가치: macOS가 표준 HID 게임패드 설명자를 GameController 프레임워크 장치로 노출하는지는 **이 저장소에서 확인된 바 없음** [N]. 설치와 Recovery 화면은 게임패드를 쓰지 않는다. 즉 현재 P0(설치·화면·성능) 어느 것도 게임패드에 의존하지 않는다.

### 1.3 선택지
| 선택 | 내용 | 비용 | 위험 |
|---|---|---|---|
| A. 보류 | 구현하지 않음. 상태표에 "미구현, 설치 목표와 무관"으로 둔다 | 0 | 없음 |
| B. 키보드·태블릿 변환 | 게임패드 입력을 기존 키(방향키/Enter/Esc)와 포인터 이동으로 앱 쪽에서 변환. xHCI 변경 없음 | 앱 Java 변환 + `G7InputMap` 시험, 작음 | 게스트가 보는 것은 키보드/태블릿뿐이라 진짜 게임패드가 아님. Recovery·설치 화면 조작에는 도움이 될 수 있음 |
| C. 새 USB HID 게임패드 장치 | 1.2의 전부 | xHCI 신규 장치 + 러너·앱 연결 + 시험, 큼. 포트 수 증가는 게스트가 읽는 MaxPorts를 바꾸므로 부팅 영향 시험 필요 | 포트·인터럽터 구성 변경이 부팅 안정성에 영향(원장의 xhci 인터럽터/포트 조사 참조) |

**결정(2026-12-11, GPT 확정): B.** C(새 USB HID 게임패드)는 지금 하지 않는다.

### 1.4 구현된 B (로컬 커밋, 기기 미검증)
앱 쪽 변환 클래스 `G7GamepadMap`(순수 Java)와 입력 페이지의 체크박스(**기본 꺼짐, 기억 안 함**). 게스트에는 게임패드가 생기지 않고, 여전히 키보드와 태블릿만 보인다.

| 입력 | 게스트로 가는 것 |
|---|---|
| 십자키(hat 축 또는 D-pad 키 코드) | 방향키 |
| 왼쪽 스틱 | 방향키(데드존 0.20, 누름 0.55 / 뗌 0.40 히스테리시스, 대각선은 키 두 개) |
| A, Start | Enter |
| B | Esc |
| X | Space |
| 오른쪽 스틱 | 포인터 이동(앱이 가진 가상 포인터의 절대 좌표, 데드존 0.15, 속도는 편향의 제곱, 최대 900 px/s, 40 ms·2 px 제한) |
| 오른쪽 스틱 누름 | 가상 포인터 위치 클릭 |

해제: 연결 해제, 창 포커스 상실, 앱 일시정지, 체크박스 끄기에서 눌린 것을 모두 뗀다(`keyup all`). 꺼져 있으면 아무것도 보내지 않는다.

### 1.5 한계
- 게스트 안의 게임패드가 아니다: 아날로그 값, 트리거, 진동(force feedback)은 전달되지 않는다. 게임패드를 직접 읽는 앱은 이것으로 동작하지 않는다.
- 포인터는 절대 좌표 명령만 있어 상대 이동이 아니다. 손가락/마우스가 마지막으로 둔 위치에서 이어서 움직인다.
- 단위 시험은 JVM 순수 로직(`G7GamepadMapTest`)만이다. 안드로이드 쪽 연결(MotionEvent 축 읽기, 일부 패드의 오른쪽 스틱 축 Z/RZ 대 RX/RY)은 CI 컴파일과 실제 패드로만 확인할 수 있고 아직 하지 못했다.

## 2. B-003 명시적 Recovery 부팅

- 앱·러너 모두 `--boot-mode`는 normal만 허용한다: `G7BootMode.CONFIRMED={true,false,false}`, 러너는 `host/ui_runner_vm_clone.c:598–601`에서 recovery/auto를 "UNCONFIRMED"로 거부한다. 시험: `G7NvramWriteTest`(91–117행), `G7RecoveryExpTest`(148행).
- Recovery/정상을 가르는 NVRAM 변수의 증거는 없다: `docs/research/recovery-boot-selection.md` 3.4·4절(공개 자료에서 `recovery-boot-mode`는 Apple silicon 목록에 없음, QEMU vmapple에도 관련 코드 없음). 원장 1396행도 선택자를 구현하지 않았다고 기록한다.
- Y700 실행은 일반 부팅(`--boot-mode normal`)에서 BaseSystem 경로로 Recovery 메뉴에 도달했다. 즉 사용자가 Recovery를 보는 데에는 명시적 모드가 필요하지 않았다.
- 결론: 근거 변수 없이 구현하면 추측이므로 **구현하지 않는다**. 필요한 자료는 (a) 게스트(iBoot)가 BaseSystem을 고르는 조건을 보여 주는 NVRAM 변수 목록·값의 전후 비교(읽기 전용 getenv 경로는 `--usb-mode 3`에 이미 있음), (b) 그 변수를 한 개씩 바꾼 새 복제본의 부팅 결과이다. 둘 다 기기 실행이 필요하다.

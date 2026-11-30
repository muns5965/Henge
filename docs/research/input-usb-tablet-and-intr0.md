# 실제 게스트 키보드/마우스(과제 #22): xHCI 인터럽터 0 매핑과 USB 태블릿 (F4, wave 10)

상태 구분: (a) 구현 / (b) 호스트 시험 / (c) 분석만 / (d) 기기 필요. 기기에서 확인된 것은 없다.

## 1. QEMU 근거 (hw/usb/hcd-xhci.c, hcd-xhci-pci.c, hw/vmapple/vmapple.c, hw/usb/dev-hid.c 의 master를 읽음)

* `xhci_event()`: `if (numintrs == 1 || (intr_mapping_supported && !intr_mapping_supported(xhci))) v = 0;` 즉 **조건이 맞으면 v를 무조건 0으로** 만든다. 게스트가 링 1·2를 제대로 설정했는지는 보지 않는다.
* `intr_mapping_supported`(= `xhci_pci_intr_mapping_conditional`) 는 `msix_enabled || msi_enabled`. vmapple 머신은 `conditional-intr-mapping=on`을 켜고 MSI(-X)가 없으므로(코드 주석: "macOS XHCI driver attempts to schedule events onto even rings 1 & 2 even when there is no MSI(-X) support") 모든 이벤트가 인터럽터 0으로 간다.
* QEMU는 이때도 HCSPARAMS1의 MaxIntrs를 줄이지 않는다(`numintrs = XHCI_MAXINTRS`=16 그대로 광고). `numintrs == 1`은 사용자가 intrs=1로 만든 별도 경우다. 따라서 "MaxIntrs=1을 광고"는 QEMU vmapple이 하는 일이 아니고, macOS가 그 값에서 링 0만 쓰는지는 증거가 없다. 코드 변경 없음(분석만). 광고를 1로 줄이는 안은 별도 실험 후보로만 남긴다.
* IMAN/IMOD/ERDP: QEMU는 IMAN IP/IE, ERDP의 EHB(이벤트 핸들러 사용 중)로 인터럽트 재발생을 억제하고 이벤트 링이 가득 차면 "ring full" 오류 이벤트를 쓴다. Henge `devices/xhci.c`는 EHB를 이벤트마다 세우지 않고 링 가득 참을 검사하지 않는다. 이번에 바꾸지 않았다(분석만; 키보드 이벤트가 소량이라 영향 가능성은 낮지만 증거 없음).
* vmapple 기본 입력: `usb-kbd` + `usb-tablet`. 태블릿은 `desc_tablet`: VID 0x0627 PID 0x0001, HID 인터페이스 class 3/subclass 0/protocol 0, EP1 IN 인터럽트 8바이트 간격 10, 리포트 디스크립터 74바이트(버튼 5개, X/Y 0..0x7fff 16비트 절대, 휠 8비트 상대), 리포트 6바이트.

## 2. 구현 (a)

* 리뷰 (a) 전역/카운터 미초기화: 전역은 이제 "기본값"일 뿐이고(`hv_xhci_set_force_intr0`, `hv_xhci_set_tablet`), `hv_xhci_create`가 컨트롤러로 복사한다. 상태와 카운터(`intr_remapped`, `intr_dropped`, 장치별 ep0 카운터, 태블릿 카운터)는 컨트롤러마다 있고 create에서 0으로 시작한다. 한 프로세스에서 VM을 다시 만들어도 이전 실행 값이 남지 않는다. `hv_xhci_intr_stats`는 컨트롤러를 인자로 받는다.
* 리뷰 (b) 모든 비0 대상을 강제: QEMU 의미론과 **같게** 유지했다(위 1절). 링 1·2가 설정돼 있어도 인터럽터 0으로 보낸다(시험: 링 1 설정 + 강제 ON -> 이벤트는 링 0, 링 1은 비어 있음; OFF -> 링 1). "설정 안 된 링만 보냄" 변형은 QEMU와 다르고 vmapple에서 macOS가 동작한다는 증거가 QEMU 동작에만 있어 넣지 않았다. MaxIntrs 광고는 4로 유지.
* 리뷰 (c) 런처: 체크박스 두 개(`xhci 이벤트를 인터럽터 0으로`, `USB 태블릿 포인터`) -> `G7CloneBoot.xhciIntrZero` / `usbTablet` -> `--xhci-intr-zero` / `--usb-tablet`. 기본 꺼짐, 기억 안 함. 실행 설정 줄 `g7-run-config`에 `xhci_intr_zero=on|off; usb_tablet=on|off`. 러너 옵션 목록 검사 스크립트 3개 갱신. 러너는 시작 때 요청값과 컨트롤러에서 읽은 실제값을 둘 다 찍는다.
* USB 태블릿: `devices/xhci.c`의 두 번째 루트 포트/두 번째 슬롯. 기본 꺼짐(`nports`=1이면 이전과 동일). 포인터 라우팅은 `host/vm.c`: 태블릿이 있으면 터치 폐루프가 보내는 상대 이동(dx,dy 픽셀)을 절대 위치로 적분(1픽셀 = 0x7fff/(폭-1), 폭/높이는 게스트가 받은 모드 `hv_pvg_lite_mode`)해서 태블릿으로만 보내고 virtio 마우스는 쓰지 않는다. 왼쪽/가운데 버튼, 세로 휠도 태블릿. 오른쪽 버튼은 기존 Control-클릭 그대로. 가로 휠은 태블릿 디스크립터에 축이 없어 버린다.
* 닫힌 루프가 태블릿에서도 수렴하는 이유(분석): 게스트 포인터가 우리가 보낸 절대 위치로 곧바로 가므로 `hv_vm_pointer`(표시 페이지 +0xe00)가 우리 적분 값을 따라가고, 루프의 오차가 0으로 간다. 시작 위치는 (0,0)이고 루프가 첫 이동으로 보정한다. 증명은 안 됨.

## 3. 호스트 시험 (b) — `make test-xhci-keys` (tests/test_xhci_keys.c), x86 gcc/clang, ASan+UBSan 통과
증명하는 것: 레지스터/명령/전송 링 경로를 거친 열거(Enable Slot, Address Device, Configure Endpoint, SET_CONFIGURATION), 두 장치의 서로 다른 디스크립터 바이트 단위 일치, HID 클래스 요청, 리포트 인코딩, 큐 가득 참 병합, 키보드와 태블릿 큐의 독립, 상태 줄 문구, 인터럽터 매핑 4가지 조합, 옵션이 컨트롤러별이라는 것.
증명하지 않는 것: macOS 드라이버가 태블릿을 열거하는지, 실제 게스트가 포인터를 움직이는지, `host/vm.c` 라우팅 실행(문법 검사만 함), 안드로이드 런처 화면(Java 시험은 명령행/설정 문자열까지).
시험 목록 요약: 디스크립터 구조(74바이트, 입력 비트 48 = 6바이트, X/Y 최대 0x7fff, 클래스/서브클래스), 기본 컨트롤러는 MaxPorts=1·포트 2 거부·태블릿 호출 무동작, 태블릿 ON은 MaxPorts=2·슬롯 1/2, GET_DESCRIPTOR(장치/설정/HID/리포트/문자열), SET/GET_PROTOCOL(0/1)·IDLE, 스톨 후 복구, 절대 이동·클램프, 버튼 비트 순서, 휠 클램프·병합 합산, move_rel 반올림·가장자리, 굶주림/병합/배수, 키보드/태블릿 도어벨 독립, 선택 화면 시퀀스(Tab, 방향키, Return) + 태블릿 클릭(이동 -> 왼쪽 누름 -> 뗌).

## 4. 다음 APK에서 기기 로그가 보여야 하는 줄 (d)

러너 stdout / 앱 로그(`ui_runner_vm_clone` 접두):

1. 시작: `input: requested xhci force-interrupter-0 ON (--xhci-intr-zero, default OFF), usb-tablet ON (--usb-tablet, default OFF)` (체크한 값; 안 체크하면 OFF).
2. 머신 생성 직후: `input: effective xhci force-interrupter-0 ON, root ports 2 (MaxPorts as the guest reads it), usb-tablet present on port 2 | keyboard: xHCI HID on port 1 | pointer fed to: the USB tablet (absolute reports; virtio-input mouse exists but is NOT fed)`. 태블릿 OFF면 `root ports 1`, `usb-tablet absent`, `pointer fed to: the virtio-input mouse (relative, as before)`. 줄 끝에 `MISMATCH between the flags and the controller`가 보이면 옵션이 컨트롤러에 안 닿은 것(버그).
3. 실행 설정: `g7-run-config: ...; usb_mode=N; xhci_intr_zero=on; usb_tablet=on; boot_mode=normal; ...`.
4. 주기/종료 상태 줄: `xhci-input: ... intr: force_intr0=1 remapped=R dropped_unset_ring=D`.
   * `force_intr0=0`에서 `dropped_unset_ring>0`: 게스트가 설정 안 한 링(1·2)을 가리켰고 이벤트가 버려졌다 -> "링 1·2 가설"의 직접 증거. 이때 `guest_consumed=no_buffer`/`kbd_events`가 같이 정체돼 있으면 일치.
   * `force_intr0=1`에서 `remapped>0`이고 `dropped_unset_ring=0`: 비0 대상 이벤트가 링 0으로 갔다. 이어서 `kbd_events`가 늘고 `guest_consumed=yes`가 되면 효과 후보(그래도 앱이 키에 반응했다는 뜻은 아님).
   * `remapped=0` 이고 `dropped=0`: 게스트가 처음부터 링 0만 썼다 -> 가설 기각.
5. 태블릿 켠 경우 같은 주기에 한 줄 더: `xhci-tablet: configured=1 slot=2 ep_in_running=1 protocol=1 idle=0 pos=X,Y buttons=B events=E reports_queued=.. coalesced=.. delivered=D pending=P in_doorbells=.. starved_polls=.. xfer_events=.. erdp_writes_after_first_tablet_event=.. guest_consumed=yes|no|no_buffer ep0: requests=.. get_dev_desc=.. get_cfg_desc=.. get_str_desc=.. get_report_desc=.. set_config=.. set_idle=.. set_protocol=.. get_report=.. other=.. stalled=..`.
   * `ep0 requests=0` 이고 `slot=0`: 게스트가 두 번째 포트를 열거하지 않았다(포트 2의 PORTSC를 읽는지는 `xhci-input`의 `kbd_slot`/`desc_types_asked`로 키보드 쪽과 비교). 이 경우 태블릿은 게스트에 보이지 않는다.
   * `get_report_desc>=1`, `set_config=1`, `configured=1`, `slot=2`, `ep_in_running=1`: 드라이버가 태블릿을 열거하고 IN 엔드포인트를 시작했다.
   * `events>0` 인데 `delivered=0`, `starved_polls>0`: 게스트가 IN 버퍼를 올리지 않음(키보드 `no_buffer`와 같은 증상).
   * `delivered>0` 이고 `guest_consumed=yes`: 게스트 xHCI 드라이버가 완료 이벤트를 읽었다. 포인터가 실제로 움직였다는 증거는 아래 6.
6. 포인터 이동 확인: `cursor:` 줄(`last page words ... x= y=`)이 태블릿 모드에서 우리가 보낸 위치(`pos` 를 디스플레이 해상도로 환산: x_px = X*(폭-1)/32767)와 거의 같아야 한다. `g7-input:` 줄에는 `pointer_device=usb-tablet (tablet reports delivered: N)`.
7. 키보드(Tab/방향키/Return) 효과는 `delivered`/`guest_consumed`로는 "드라이버가 읽음"까지만 증명되고 선택 화면 반응은 화면(프레임) 확인이 필요하다.

권장 기기 시험 순서(각 1회, 같은 복제본): (1) 둘 다 끔(기준선), (2) `--xhci-intr-zero`만, (3) `--usb-tablet`만, (4) 둘 다.

## 5. 열린 문제
* macOS가 이 컨트롤러(전속도 포트, bcdUSB 2.0)에서 태블릿을 받아들이는지 미검증. QEMU는 고속 포트(`desc_tablet2`)를 쓸 수 있다.
* 시작 위치 (0,0)에서 첫 이동이 화면 가장자리에서 시작한다. 게스트 포인터 피드백이 있으면 루프가 보정한다.
* `hv_pvg_lite_mode`가 실제 게스트 해상도와 다르면(모드 변경 후) 절대 위치 스케일이 어긋난다: 해상도가 바뀔 때의 동작은 시험 안 함.
* EHB/링 가득 참 처리 차이(1절)는 그대로.

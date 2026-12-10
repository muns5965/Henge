# Android 플랫폼 함수 단위 감사 (2026-12, Agent 2)

원칙: 원본 Henge에 있는가 → Android에 있는가 → Android 실행 경로에서 실제로 호출되는가 → 결과가 맞는가. 소스 판독 결과이며 기기 검증은 없다. 범위: 입력, 화면, 수명주기, 저장소, 오디오 도달성.

## 순위별 결함·격차
1. **[수정함] 오디오가 어떤 Android 러너에서도 호출되지 않았다.** `hv_runner_make_config`(host/runner_vm_core.c:155)와 `hv_g7_make_config`(host/runner_g7_core.c:16)가 `no_sound=1`로 두고, vm.c:875의 `hv_audio_attach`는 `!c->no_sound`일 때만 불린다. 클론 러너(host/ui_runner_vm_clone.c)는 이 값을 건드리지 않아서, 직전 라운드에 넣은 AAudio 백엔드(host/audio_android.c)와 `HV_AAUDIO=1`은 켜도 도달하지 않는 코드였다(단위 시험은 통과했지만 실행 경로가 끊김). 수정: 런처 옵션 "게스트 소리 출력"(g7exec 실행 화면 액티비티, 기본 꺼짐, 저장 안 함) → `G7CloneBoot.aaudio` → 러너 환경 `HV_AAUDIO=1` → ui_runner_vm_clone.c가 그때만 `cfg.no_sound=0`. 꺼져 있으면 동작 불변. 검증: g7-exec-launcher-test ALL PASS, check-g7exec-java/launcher-source OK, 러너 문법 검사 OK. **실기기 소리 출력과 NDK 링크는 미검증.** 설치 러너(ui_runner_vm_installed.c)와 vmrun 계열은 `no_sound=1` 그대로(옵션 범위 밖).
2. **게임패드: 없음.** android/·host/·devices/ 어디에도 gamepad/joystick/SOURCE_GAMEPAD 처리가 없다. 원본 Henge(Apple)에는 해당 경로가 없고 Android 추가 기능으로 정의되어야 한다(미구현 확인).
3. **물리 키보드는 "한 번 누름 = 러너 키 작업 1건(누름-40ms-뗌)"만 지원한다.** 실행 화면 액티비티의 dispatchKeyEvent(≈2533): 반복(repeat)은 전달하지 않고(`getRepeatCount()==0`), 누른 채 유지(길게 누름, 단독 Shift/Ctrl 유지)는 불가능하다. 모디파이어는 눌린 순간의 메타 상태로 "shift+ctrl+a" 조합만 만든다. 키 이름표(G7InputMap.keyNameForAndroid)에 없는 키: 숫자패드(KEYCODE 144~160), Insert, CapsLock, F13 이상, 미디어키. 러너 쪽 이름표(host/input_inject.c:16)에도 해당 이름이 없어, Java만 고쳐서는 되지 않는다(러너 이름표 + virtio/xhci 키 번호 필요).
4. **포인터 기본 경로는 상대 마우스(virtio-input) + 닫힌 루프다.** 절대 포인터(USB 태블릿)는 `--usb-tablet` 기본 꺼짐, "UNVERIFIED"(host/ui_runner_vm_clone.c:224, vm.c:1191 주석). 입력 정확도 과제(터치 위치 오차)의 구조적 원인 후보이며, 변환 코드(G7LiveXform, input_inject.c:315)는 스케일 식이 `x*(tw-1)/(dw-1)`로 일관되고 오프셋이 없다.
5. **매 입력 명령 앞에 `inject display W H`를 다시 보낸다**(실행 화면 액티비티의 liveSend ≈ 625): 이동 40ms 제한 안에서 명령 수가 2배. 결함은 아니고 낭비. 러너가 크기를 이미 알면 변경 때만 보내면 된다(작은 개선, 미수정).
6. **입력 경로가 research/g7-input "TEMPORARY" 도구로 남아 있다**(G7InputMap.java 머리 주석, "프리셋은 한 화면 전용"). 제품 입력으로 승격되지 않았다(프리셋 HD/Restart 좌표는 1920x1080 한 화면용).
7. **수명주기:** 포그라운드 서비스(specialUse) + WakeLock + FLAG_KEEP_SCREEN_ON으로 실행 중 VM을 유지하고, onPause에서 드래그를 놓는다(실행 화면 액티비티의 onPause). 앱이 프로세스 종료되면 러너도 끝난다. 원본의 `hv_vm_pause/continue`(메모리 내 일시정지), 링크 플랩, `hv_vm_destroy`는 fork에 없다(THREE_WAY_CONFLICTS.md). 격차만 기록, 구현 안 함.
8. **저장소/권한:** 매니페스트는 INTERNET, ACCESS_NETWORK_STATE(main), FOREGROUND_SERVICE(+SPECIAL_USE), WAKE_LOCK, POST_NOTIFICATIONS(g7exec)뿐. 파일은 앱 전용 폴더(getFilesDir, getExternalFilesDir)만 쓰므로 저장소 권한이 필요 없고 결함 아님. minSdk 30(memfd_create), targetSdk 34.

## 화면 경로와 (480,270) 이동
- 화면 변환(G7LiveXform: FIT_CENTER + 확대/이동, viewToGuest)과 입력 변환(input_inject.c)에는 480/270이나 반크기 오프셋을 만드는 곳이 없다. 호스트 화면 경로(frame_shm.c, display_buf.c)에도 가운데 정렬 식이 없다.
- 관찰: (480,270)은 1920×1080의 1/4이다. 960×540 영역을 1920×1080 한가운데에 놓았을 때의 오프셋과 정확히 같다. 즉 "게스트가 절반 크기(HiDPI 배율 2) 영역을 그리고 그 위치가 중앙으로 간다"는 가설이 크기상 맞는다. 이 가설은 Android 뷰/입력 변환이 아니라 게스트 모드·표면 정보나 lagfx 표시 경로(표면 크기와 viewport/scissor)에서 확인해야 한다. 검증은 기기 로그의 표면 크기와 viewport 값으로만 가능.

## 오디오 도달성 점검 결과
- `stubs_portable.c`는 모든 러너 빌드(g7-runner, ui-runner-vm-clone/installed, vmrun-install-g2/g4, devices-build)가 같은 파일로 컴파일하고, NDK clang은 `__ANDROID__`를 자동 정의하므로 AAudio 분기는 컴파일된다. 단 클론 러너의 게스트 네트워크 빌드는 `-DHV_STUBS_REAL_NET`으로 같은 파일을 `net_stubs_portable.o`로 컴파일한다(오디오 부분은 동일하게 포함됨).
- 막고 있던 것은 위 1번의 `no_sound`와, 환경 변수를 넣을 UI 경로가 없던 것이다(수정함).
- 아직 확인 못한 것: NDK 컴파일(헤더 없음, CI의 android-ndk가 처음 확인), 실제 소리, 이어폰 연결/해제.

## 키보드 입력 개선 (Agent 2b)
- 물리 키보드: ACTION_DOWN은 `inject keydown <이름>`, ACTION_UP은 `inject keyup <이름>`으로 보낸다. 누르고 있는 동안 게스트에 키가 눌린 상태로 남고 반복은 게스트가 한다(Android 반복은 전달하지 않음). 수정자 키(Shift/Ctrl/Alt/Cmd)와 CapsLock도 단독 키로 전달된다. keydown/keyup은 더 이상 실험 tap 모드가 필요 없다.
- 키 이름 추가: capslock, insert, kp0–kp9, kpslash/kpstar/kpminus/kpplus/kpenter/kpdot/kpequal, f13–f24, mute/volumedown/volumeup. 모두 devices/xhci.c의 Linux→HID 표에 있는 코드만 썼다(미디어 전송 키 163–166은 표에 없어 제외). Android에는 F13 이상 키 코드가 없어 Java 쪽 매핑은 numpad/insert/capslock까지다.
- 한계: 20초 동안 명령이 없으면 눌린 키를 놓는 보호 장치가 있어 한 키를 20초 이상 홀드하면 풀린다. 포커스를 잃어 UP을 못 받은 경우도 이 장치가 푼다. 게스트 쪽 실제 키 반복/수정자 동작은 기기에서 확인하지 못했다.
- 게임패드: 원본 Henge/virtio-input에도 게임패드 경로는 없다. 구현 없음(이 문서 1절과 동일).

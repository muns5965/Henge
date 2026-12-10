# COMMON_PARITY — A. 원본(Leviidev/Henge) 공통 기능 보존 여부

기준: 업스트림 main 7b557301 대비 이 fork의 트리 `git diff`. **중요: `git merge-base`가 비어 있어 두 이력은 공통 조상이 없고, 업스트림에는 fork에 없는 커밋이 446개 있다.** 따라서 diff의 'D(삭제)'는 '업스트림이 더 가진 것'일 수 있고, 'M'은 fork 수정과 업스트림 신규 변경이 섞여 있다. 수정(M)된 파일은 "원본 동작이 바뀌었을 수 있음"일 뿐, 회귀라는 뜻이 아니다.
판정은 **파일 수준 사실만** 기록한다. 기능 수준 판정(보존/변경/회귀)은 해당 함수를 읽은 뒤에만 적는다.

## 1. 측정된 변화

| 영역 | 업스트림 대비 | 비고 |
|---|---|---|
| core | 수정 다수(cpu.h, dispatch.c, exception.c, machine.c, memop.c, mmu.c, sysreg.c, translate.c 등) | 에뮬레이터 핵심. 어떤 수정인지 **미조사** |
| devices | 수정(aes, bdif, gicv3, metallib, pcie, pvg_lite, virtio*, vmapple, xhci 등) | 장치 모델. **미조사** |
| host | 수정(disk, dns_proxy, install, jit_region, main, net_slirp, usb_host, vm 등) + 추가 | **미조사** |
| ios/Henge | 수정 22 / 삭제 11 | iOS 앱. 삭제 11개의 의미 **미조사** |
| tl/ | 트리 diff상 48개 "삭제"(shim 19, tests 10, dmg 7, loader 5, tools 4 …) | **fork가 지운 것이 아님**: fork 이력에 tl/을 건드린 커밋이 없고, 업스트림에만 있는 커밋(80f897c7 dmg/APFS 읽기, 26dec033 Mach-O 로더)이 추가한 것. 즉 fork에 **아직 없는 업스트림 신기능** |
| third_party | idevicerestore 9, libimobiledevice 8, usbmuxd 4 수정 | 복구/USB 경로. 복구 화면 네트워크와 관련 가능, **미조사** |

## 2. 즉시 확인해야 할 위험 (읽지 않았으므로 판정 보류)

1. `tl/`(Translation layer, Mach-O 로더·dmg 읽기): fork에 없음. 업스트림 신기능을 가져오지 못한 상태. 가져올지는 별도 결정(Android host와의 충돌 범위 미조사).
2. `core/` 수정이 Android(리눅스 host) 지원 때문인지, 동작 변경인지 구분 필요. 분기가 `#ifdef __ANDROID__`/host 계층에 한정되면 공통 기능 보존으로 판정 가능.
3. iOS 앱 수정 22개: 원본 iOS 빌드(IPA)를 깨지 않는지. CI의 "Build Henge IPA" 워크플로 결과만 보았고 이 fork의 capture-window 브랜치에서 실행 여부는 **미확인**.

## 3. 판정 규칙 (이후 채울 때)

- 보존: 원본 함수와 동작이 같음을 소스+시험으로 확인.
- 변경(의도): 변경 사유 커밋과 시험이 있음.
- 회귀 의심: 시험이 없거나 원본 시험이 깨짐.
- 미조사: 위 어느 것도 아님.

현재 모든 항목은 **미조사**이며 이 문서에 보존 판정은 0건이다.

# upstream(Leviidev/Henge) 대비 변경 감사 — 1차 (2026-12-03, ledger 221)

기준: `git merge-base HEAD upstream/main` = 17e9ed9, 이후 1049 커밋. `git diff --name-status`로 측정한 값이며, 아래 분류는 **파일 단위 1차 분류**다(함수 단위 정밀 대조는 다음 단계).

## 규모

| 구분 | 파일 수 | 비고 |
|---|---|---|
| 새로 추가(A) | 776 | android/app 131, host 119, docs/research 61, tests/java 56, docs/gpu-research 18, ios 17, lzfse 11, .github 11, tests/gpu-validation 7, devices 7, core 3 외 |
| upstream 파일 수정(M) | 89 | 추가 7,724줄 / 삭제 777줄 (삭제가 적다 = 대부분 덧붙임) |
| upstream 파일 삭제(D) | 0 | |

수정 89개의 디렉터리: core 11, devices 22, host 13, tests 9, third_party 31, 루트 3(.gitignore·Makefile·README).

## 분류(① 공통 개선 ② Android 전용 ③ 개발·진단 선택 ④ 원본 실행 구조 영향)

| 영역 | 대표 파일(수정량) | 분류 | 근거 |
|---|---|---|---|
| 추가 파일 전부(776) | android/app, host/*(COW·g7·runner), docs, tests/java | ② ③ | upstream 파일을 바꾸지 않는 신규 파일. 원본 경로에 영향 없음 |
| third_party 31 | idevicerestore/restore.c(+331), tss.c(+244), libusbmuxd.c(+193/-74), img4.c(+113/-144) | ② | Android 전송 계층·복원. 원본 복원 방식 유지 여부는 함수 단위로 재대조 필요(img4.c 삭제 144줄은 **재확인 대상**) |
| devices/pvg_lite.c(+932/-35)·pvg_lite.h | 가상 GPU 호스트측 | ① ② | lagfx 연결. 삭제 35줄 확인 필요 |
| devices/xhci.c(+324/-60), virtio_usb.c, virtio_input.c | USB·입력 | ② | Android 입력 경로. 삭제 60줄(xhci) 확인 필요 |
| devices/virtio_blk.c(+105/-3) | 디스크 장치 | ③ | 워치독용 카운터·대기 시간 계측(`hv_vblk_diag`, `HV_WD_*`). 동작은 같고 종료(`stopping`) 경로만 추가 |
| core/dispatch.c(+242/-23) | JIT 디스패치 | ① ③ | `<mach/...>`를 `host/platform.h`로 대체(Apple에서는 platform.h가 같은 헤더를 들여옴), 통계·계측 추가. 통계용 `seen_va` 블록은 이동/축소 |
| core/exception.c(+102/-10) | PSCI | ① | CPU_OFF/시스템 정지 처리 보강(삭제 10줄은 같은 함수 재작성) |
| core/machine.[ch], cpu.h, translate.c | 기계 구조 | ① ③ | 필드·계측 추가 위주 |
| host/disk.c(+131/-10) | 디스크 열기 | ④ 후보 | 아래 1 |
| host/vm.c(+820/-42), install.c, main.c | VM 구성·설치 | ② ③ | 환경변수 기반 선택 기능 위주. 삭제 42줄 확인 필요 |

## ④(원본 실행 구조에 영향) 확정·후보

1. **host/disk.c — 쓰기 열기마다 배타 flock(`flock(LOCK_EX|LOCK_NB)`)**. 원본(Apple) 경로의 `hv_disk_open(readonly=0)`에도 적용된다. COW 기준 보호(쓰기 열기와 COW 열기가 양방향으로 충돌)를 위해 넣은 것이라 안전 기능이지만, **Apple 기기에서 같은 파일을 쓰기로 두 번 여는 기존 경로가 있으면 열기 실패가 새로 생긴다**. Apple 실기기 시험이 없어 아직 영향 없음을 확인하지 못했다. 처리 방침: COW 비사용 열기에는 잠금을 걸지 않는 방식(COW 관련 호출부가 명시적으로 요청할 때만 잠금)으로 바꾸는 것을 다음 작업에 둔다. 지금 바꾸지 않은 이유: 바꾸면 "COW 기준 디스크가 다른 곳에서 쓰기로 열리는 것"을 막던 보호가 사라지므로, 호출부별 확인과 시험을 같이 해야 한다.
2. **third_party/idevicerestore/src/img4.c (-144)·libusbmuxd.c (-74)**: 삭제량이 커서 원본 복원 방식이 바뀌었는지 함수 단위로 대조해야 한다(미실시).
3. **devices/xhci.c (-60)·host/vm.c (-42)·devices/pvg_lite.c (-35)**: 삭제 줄이 플랫폼 보호(`#if`) 안인지 대조 필요(미실시). `#ifdef` 보호 줄 수만 보면 core/dispatch.c 2, host/jit_region.c 7 등 대부분 보호 없이 공통 변경이다.

## 이미 확인된 원본 보호 사실

- 삭제 777줄 중 `F_NOCACHE`/`F_BARRIERFSYNC` 호출은 매크로(`HV_FD_NOCACHE`, `HV_FD_BARRIER_FSYNC`)로 바뀌었고, Apple에서는 같은 fcntl로 펼쳐진다(코드 확인).
- COW는 `host/disk_cow.[ch]`를 `disk.c`에 한 번역 단위로 넣는 방식이라 빌드 목록이 바뀌지 않는다. COW를 쓰지 않으면 `d->cow == NULL` 경로다.
- 이번 세션의 원본 설치 쌍 기준 COW(ledger 220)는 새 파일·Android 앱 코드와 `host/cow_*.h`만 바꾸며 upstream 파일을 건드리지 않는다.
- Apple 쪽 증거는 CI의 "Build Henge IPA" 성공(컴파일)뿐이다. **Apple 기기 실행 회귀는 이 환경에서 확인하지 못했다.**

## 다음 단계

1. 위 2·3의 삭제 줄을 함수 단위로 대조해 ①~④로 확정한다.
2. 1(flock)을 COW 요청 시에만 거는 구조로 바꾸는 안과 호출부 시험을 만든다.
3. 결과를 #41에 반영한다.

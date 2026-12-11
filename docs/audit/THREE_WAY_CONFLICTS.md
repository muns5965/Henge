# 충돌 22개 파일 3자 비교 (공통 조상 17e9ed9d / 상위 Henge 7b557301 / 현재 Android fork)

방법: `git diff 17e9ed9d 7b557301 -- <file>`(상위가 바꾼 것)과 `git diff 17e9ed9d cw -- <file>`(fork가 바꾼 것)을 함수·기호 단위로 대조하고, 상위 고유 기호가 fork에 있는지 `git grep`으로 확인했다. 상위를 통째로 병합하지 않는다. 이 문서는 소스 판독 결과이며 기기·호스트 시험을 하지 않았다.
진행(갱신): **22개 파일 모두 소스 판독으로 비교 완료**. 나머지 19개의 상세 표는 THREE_WAY_CONFLICTS_2.md에 있다(이 문서의 이전 문구 "3/22, 나머지 19개 미착수"는 낡았다).
분모: 감사 시점(fork cw 087a229c 대 상위 7b557301)에 `git merge-tree --write-tree`가 텍스트 충돌로 보고한 **파일 22개**. 파일 단위 분모이며 함수 단위·전체 완성도 척도가 아니다. 이 문서는 전체 완료율을 산정하지 않는다.
비교하지 않은 것: 7b557301 이후의 상위 커밋(상위 원격이 설정돼 있지 않아 가져오지 못함, origin만 있음), 충돌이 없었던 상위 전용 새 파일 중 host/snapshot.[ch](이름만 확인, 내용 미비교)·host/dt_fixup.[ch](조사 후 보류)·tests/test_{dns,vm,pvg}_lifecycle·docs/guest-shutdown.md.

## 파일별 상태 (근거: 이 문서 / THREE_WAY_CONFLICTS_2.md / 원장 414·416, 기기·호스트 시험 아님)
| # | 파일 | 비교 | 판정 | 이후 조치 |
|---|---|---|---|---|
| 1 | core/dispatch.c | 비교함 | 동등(finish_branch 보류, 단계 통계 진단 전용) | 없음 |
| 2 | core/machine.c | 비교함 | 동등(locks_initialized 낮은 우선순위, TLBI 탐침 macOS 전용) | 없음 |
| 3 | host/vm.c | 비교함 | 실제 격차: link_flap·destroy·pause/continue/resume 시계·disk_identity | 미이식(일시정지 설계와 묶임) |
| 4 | host/vm.h | 비교함 | vm.c와 동일 | 위와 같음 |
| 5 | Makefile | 비교함 | 이식 안 함(macOS/iOS 전용) | 없음 |
| 6 | README.md | 비교함 | 이식 안 함 | 없음 |
| 7 | core/cpu.h | 비교함 | 동등(HV_HALT_SAVE만 없음, 일시정지와 묶임) | 없음 |
| 8 | core/exception.c | 비교함 | 동등 | 없음 |
| 9 | core/machine.h | 비교함 | 진단 HV_PHASE_* 이식 안 함 | 없음 |
| 10 | devices/metallib.c | 비교함 | 이식 안 함(+519 AIR 재작성기, Apple 호스트 Metal 지향) | 없음 |
| 11 | devices/pvg_lite.c/.h | 비교함 | old_driver 격차 → 프로토콜 층 이식됨(원장 416). 상태 저장/복원/destroy 없음 | 일부 이식 |
| 12 | devices/virtio_blk.c/.h | 비교함 | 동등 | 없음 |
| 13 | devices/vmapple.c | 비교함 | 부분: hv_vmapple_destroy/avp_regs 없음 | 미이식 |
| 14 | devices/xhci.c/.h | 비교함 | 설계 차이(상위 포트2=Magic Trackpad 2, fork 포트2=USB HID 태블릿) | 보류(설계 선택) |
| 15 | host/disk.c | 비교함 | 동등 | 없음 |
| 16 | host/dns_proxy.c | 비교함 | 격차: start/stop 수명 | **이식함**(커밋 577bbf70, 대기 상한 1500 ms; 시험 tests/test_dns_lifecycle.c) |
| 17 | host/jit_region.c | 비교함 | finish2/finish_branch는 Apple 전용 | 보류 |
| 18 | host/net_slirp.c | 비교함 | 격차: hv_net_detach | 이식함(7e5c24dd), dns 수명 연결(577bbf70) |
| 19 | third_party/idevicerestore/src/recovery.c | 비교함 | fork가 앞섬 | 없음 |

(표는 .c/.h 쌍 3개(pvg_lite, virtio_blk, xhci)를 한 줄로 묶어 19줄이다. 쌍을 풀면 19+3=22개 파일이다.)


## core/dispatch.c (상위 +28/-4, fork +333/-32)
| 상위 변경 | fork 상태 | 판정 |
|---|---|---|
| 교차 페이지 연쇄를 페이지별 목록으로(xhead/slot_xnext, 플러시 때 xhead 초기화) | fork에 같은 구조가 독립적으로 구현됨(dispatch.c:57, 1003, machine.c:447·500) | 동등, 이식 없음 |
| `hv_jit_finish_branch`(DSB + IC IVAU 한 줄, B→B 패치용) | 없음. fork는 `hv_jit_finish`(Android는 `__builtin___clear_cache`) | 보류. Apple 전용 캐시 최적화이고 Linux/arm64에서 안전한지 근거가 없음. 이득 측정 전에는 가져오지 않음 |
| 단계 표지(HV_PHASE_TRANSLATE/HELPER/FLUSH)와 TLBI 대기 길이 통계 | 없음 | 진단 전용. 필요할 때만 선택 이식 |

## core/machine.c (상위 +99/-30, fork +115/-27)
| 상위 변경 | fork 상태 | 판정 |
|---|---|---|
| HV_SWITCH_FLUSH 기본값 해제(검사 중 오래된 사용자 항목 발견) | fork도 기본 해제, =2로만 켜짐(machine.c:35) | 동등 |
| `hv_machine_halt`(CPU별 wake_mu 아래에서 halted 게시, CPU_OFF 깨움) | fork에 같은 로직(machine.c:391, 인자형만 int) | 동등 |
| 잠금 선초기화 `locks_initialized`와 해제 시 destroy | 없음(초기화는 할당 뒤, destroy 없음) | 할당 실패 경로의 누수 수준. 제품 영향 없음, 낮은 우선순위 |
| TLBI 대기 탐침(mach thread_info) | 없음 | macOS 전용 진단. 가져오지 않음 |

## host/vm.c (상위 +325/-27, fork +910/-44)
상위에만 있는 공개 함수(fork에서 `git grep` 0건): `hv_vm_destroy`, `hv_vm_link_flap`, `hv_vm_disk_identity`, `hv_vm_pause`/`hv_vm_continue`/`hv_vm_finish_pause`/`hv_vm_paused`, `hv_vm_resume_counter`/`hv_vm_paused_counter`, `hv_vm_touch*`.
| 상위 기능 | Android 관련성 | 판정 |
|---|---|---|
| `hv_vm_link_flap`: 재개 1.5초 뒤 링크를 2초 내렸다 올려 게스트가 주소를 갱신하게 함 | Recovery/설치 네트워크의 재접속 동작과 직접 관련 가능 | 우선 검토 후보. 단 pause가 없는 현재 Android에는 호출 시점이 없음 |
| pause/continue/resume clock(저장 후 재개, 시계 보정) | 앱이 백그라운드로 가는 경우의 일시정지에 해당 | 설계 필요(저장 상태 형식). 별도 항목 |
| `hv_vm_destroy`(VM 정리 후 같은 프로세스에서 재생성) | "기기 재생성" 미해결 과제와 관련 | 우선 검토 후보 |
| `hv_vm_disk_identity` | 디스크 식별(저장 상태와 짝) | pause와 함께 |
| `hv_vm_touch*`(iOS 터치→xhci 포인터) | Android는 별도 입력 경로 | 해당 없음 |

## 결론
- dispatch.c, machine.c의 상위 정확성 변경은 fork에 이미 동등 구현이 있다. 상위 고유분은 진단과 Apple 전용 최적화다.
- vm.c에는 fork에 없는 실제 기능 격차가 있다: 링크 플랩, 종료/재생성(`hv_vm_destroy`), 일시정지/재개. 다음 단계는 Android 쪽 수명주기·재생성 경로와 대조해 필요한 것만 선택 이식하는 것이다.

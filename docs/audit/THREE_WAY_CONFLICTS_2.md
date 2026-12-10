# 충돌 22개 파일 3자 비교 2부: 나머지 19개 (공통 조상 17e9ed9d / 상위 Henge 7b557301 / 현재 Android fork cw)

방법은 `THREE_WAY_CONFLICTS.md`와 같다. `git diff 17e9ed9d 7b557301 -- <file>`(상위)과 `git diff 17e9ed9d cw -- <file>`(fork)를 함수·기호 단위로 대조하고, 상위 고유 기호가 fork에 있는지 `git grep`으로 확인했다. 소스 판독 결과이며 호스트·기기 시험은 하지 않았다. 상위를 통째로 병합하지 않는다.
변경 규모는 `상위 +추가/-삭제 / fork +추가/-삭제`이다. 1부(dispatch.c, machine.c, vm.c)와 합쳐 22/22 완료.

## 요약 (파일별 판정)
| 파일 | 상위 / fork | 판정 |
|---|---|---|
| Makefile | +84/-6 / +43/-0 | 상위 고유분은 macOS·iOS 빌드와 시험 대상(snapshot, dt_fixup, lifecycle 시험, tl/). Android 빌드는 다른 스크립트. 이식 없음 |
| README.md | +4/-3 / +61/-74 | 문서만. 이식 없음 |
| core/cpu.h | +15/-4 / +61/-4 | 동등. TCR/PAR/CNTVOFF 슬롯은 fork에 이미 있음(`HV_CPU_TCR_EL1`). `HvHaltReason`은 fork에 있고 `HV_HALT_SAVE`만 없음(pause와 함께) |
| core/exception.c | +12/-4 / +102/-10 | 동등. CPU_ON의 "정지 중이면 DENIED(-3)"가 fork에 있음 |
| core/machine.h | +23/-2 / +136/-7 | 상위 고유분은 `HV_PHASE_*`(진단)와 halt 시그니처. 진단 전용 |
| devices/metallib.c | +519/-38 / +8/-0 | **상위 대형 추가**(AIR 비트스트림 판독기로 triple·메타데이터 재작성). fork는 이식성 변경(sha256)만. Apple 호스트 Metal용 보정 성격 |
| devices/pvg_lite.c | +185/-16 / +1148/-36 | **실제 격차**: macOS 14 구형 드라이버 처리, 상태 저장 함수군 |
| devices/pvg_lite.h | +20/-0 / +134/-0 | 위와 같음(선언) |
| devices/virtio_blk.c / .h | +54/-2 +6 / +203/-7 +29 | 동등. stop/start/idle/destroy가 fork에 이미 있음 |
| devices/vmapple.c | +47/-6 / +40/-6 | 부분 동등(panic halt, cntvoff 있음). `hv_vmapple_destroy`와 `hv_vmapple_avp_regs`는 없음 |
| devices/xhci.c / .h | +460/-76 +55/-10 / +451/-62 +113/-8 | **설계 분기**: 상위는 포트 2에 Magic Trackpad 2, fork는 포트 2에 USB HID 태블릿 |
| host/disk.c | +1/-0 / +201/-12 | 동등. `d->fd = -1`이 fork에 있음 |
| host/dns_proxy.c | +56/-17 / +305/-4 | **격차**: 시작/정지 수명(`hv_dns_proxy_start/stop`) 없음 |
| host/jit_region.c | +32/-0 / +127/-9 | 상위 고유 `hv_jit_finish2`/`finish_branch`는 Apple 캐시 최적화. 1부와 같은 판정(보류) |
| host/net_slirp.c | +46/-6 / +47/-7 | **격차**: `hv_net_detach`(종료·재부착) 없음 |
| host/vm.h | +35/-1 / +181/-0 | 1부 vm.c 결론과 같음(선언만) |
| third_party/idevicerestore/src/recovery.c | +111/-0 / +118/-0 | 동등 이상. 같은 램디스크 스트리밍 구현에 fork는 미지원 시 버퍼 업로드로 되돌아가는 분기를 추가로 가짐 |

## 파일별 근거

### core/cpu.h, core/exception.c, core/machine.h
- cpu.h: 상위의 `tcr_el1/par_el1/cntvoff` 0x4e8~0x4f8 슬롯과 `_Static_assert`는 fork에도 있다(grep `HV_CPU_TCR_EL1` fork 2, 원장 411에서 이식). `halted`를 `_Atomic int`로 바꾼 것은 fork에 없고(fork는 `__atomic_*` 빌트인으로 접근) 동작 차이는 없다. `HV_HALT_SAVE`는 fork 열거형에 없다(`core/cpu.h:316`는 `HV_HALT_ENGINE`을 가짐): pause 구현 때 추가.
- exception.c: 상위 CPU_ON 중 정지 검사 → fork `exception.c`에 같은 `DENIED(-3)` 두 곳(원장 412에서 확인된 동등 구현).
- machine.h: 상위는 `HV_PHASE_RUN/TRANSLATE/HELPER/SYNC/FLUSH`(1부의 TLBI 대기 진단용)와 `hv_machine_halt(enum)`. 진단 전용, 이식하지 않는다.

### devices/pvg_lite.c / .h — 실제 격차 2건
1. **macOS 14 구형 GPU 드라이버 처리(C-013과 직결).** 상위는 `old_driver` 플래그를 추가했다. macOS 15부터 게스트가 보내는 명령 0x44(작업별 객체 목록)를 macOS 14 드라이버는 보내지 않아서, 객체 목록을 작업 오프셋 `0x4000`에서 12바이트 항목으로 직접 읽고(`OLD_DRIVER_OBJECTS`), 표면 설명도 0x200바이트 32개/페이지(신형은 0x400, 16개/페이지)로 읽는다. fork에는 `old_driver`·`OLD_DRIVER_OBJECTS`가 없고(`git grep` 0건) `hv_pvg_lite_task_objects`는 `task_objects[task]`만 돌려준다(`devices/pvg_lite.c:1070`). 따라서 macOS 14 게스트는 객체를 못 찾는다. 상위 주석은 "Sonoma 관찰, 탐침으로 확인"이라고 적었고 이 값들은 이 비교에서 독립 검증하지 않았다.
2. **장치 상태 저장/복원**: `hv_pvg_lite_state/set_state/quiesce/display_state/destroy`. fork에 없다. pause/Instant Resume을 만들 때 함께 필요하다. `hv_pvg_lite_destroy`는 VM 재생성(`hv_vm_destroy`)에도 필요하다.
- 진단·시험 보조(`HV_PVG_OPS`, `HV_PVG_VBLANK`, `hv_pvg_trace_on`)는 선택 사항이다. `ensure_metal`(지연 생성)은 Apple Metal 쪽이므로 Android에는 해당 없음.

### devices/metallib.c
상위는 AIR 비트스트림을 직접 파싱해(레코드·약어·VBR) 모듈의 target triple, 메타데이터 버전을 게스트 쪽 값으로 바꾸는 코드를 약 500줄 추가했다. fork의 metallib.c는 기존의 길이 같은 문자열 치환(`air64_vNN-apple-macosx` → `...ios17`, `metallib.c:12-28`)에 크립토 이식성 분기만 더한 상태다. 이 변환은 Apple 호스트의 Metal 컴파일러가 게스트 셰이더를 받아들이게 하는 보정이라 Android(lagfx의 AIR→SPIR-V) 경로에서는 직접 쓰이지 않는다. 확인할 것 하나: lagfx가 macOS 14 게스트가 보내는 AIR 버전/triple(예: v26 계열)을 거부하지 않는지(셰이더 담당 몫). 이식 보류.

### devices/virtio_blk.c / .h, host/disk.c
`hv_virtio_blk_stop/start/idle/destroy`와 `stopping`, `workers_started`가 fork에 모두 있다(devices/virtio_blk.[ch], host/vm.c). disk.c의 `d->fd = -1`도 fork에 있다. 재개발하지 않는다.

### devices/vmapple.c
- 동등: panic 정지는 `hv_machine_halt(b->m, HV_HALT_PANIC)`(`vmapple.c:63`), `b->m->cntvoff = hv_counter()`(`vmapple.c:379`).
- 없음: `hv_vmapple_destroy`(장치별 destroy·munmap·prefault 스레드 join)와 `hv_vmapple_avp_regs`(저장용), `prefault_started`/`prefault_thread` 보관. 같은 프로세스에서 VM을 다시 만들거나 저장할 때 필요하다. 지금처럼 VM마다 러너 프로세스를 새로 띄우는 경로에서는 영향이 없다.

### devices/xhci.c / .h — 설계 분기
- 상위: 포트 1 키보드, 포트 2 **Magic Trackpad 2**(10손가락 멀티터치 보고, `hv_xhci_touch/touch_frame/touch_button`). 게스트의 제스처 엔진(세 손가락 스와이프 등)이 실제 트랙패드로 인식한다.
- fork: 포트 1 키보드, 포트 2 **USB HID 태블릿**(절대 포인터), `force_intr0`(QEMU vmapple의 INTx 인터럽트 매핑), 컨트롤러별 옵션과 EP0 요청 계수.
- 둘 다 포트 2를 쓰므로 그대로 합칠 수 없다. 기능 격차(제스처)이지만 Android의 입력 정확성 과제와는 별개이므로, 입력 감사(Android 입력 전체 경로) 뒤에 필요 여부를 정한다. 이식 보류.

### host/net_slirp.c, host/dns_proxy.c — 수명 격차
상위는 `hv_net_detach`(스레드 join, libslirp 정리, 큐 해제, 파이프 닫기)와 `hv_dns_proxy_start/stop`(진행 중 조회가 끝날 때까지 기다리는 정지, 정지 중이면 응답 보내지 않음)을 추가했다. fork에는 두 함수 모두 없다(`git grep` 0건). 현재 구조(VM마다 러너 프로세스)에서는 프로세스 종료가 정리한다. `hv_vm_destroy`를 가져오는 경우에만 필요하고, 그때는 `hv_net_attach`가 이미 붙은 상태를 `if (machine) return -1`로 거절하는 부분도 같이 맞춰야 한다. 또 상위의 DNS 조회 대기 `poll(..., 최대 100ms)` 조각내기는 정지 응답성을 위한 것으로 정지 기능과 함께 가져온다. 별개로, fork의 `net_slirp.c`는 상태 기록(`hv_net_status_*`)과 `HV_NET_NO_FWD` 빌드를 가지며 이것이 Android의 네트워크 진단 줄의 근거다(상위에는 없음).

### host/jit_region.c
상위 `hv_jit_finish2`(두 구간 IC IVAU + 마지막 DSB/ISB)와 `hv_jit_finish_branch`는 `sys_icache_invalidate` 동작을 직접 재현한 Apple 전용 최적화다. fork는 Linux/Android에서 `__builtin___clear_cache`를 쓰고 Android 로그(`jit_diag`)를 추가했다. 1부와 같이 이득 측정 전에는 가져오지 않는다.

### third_party/idevicerestore/src/recovery.c
상위의 램디스크 스트리밍(`recovery_image_stream`, `read_archive_exact`, `copy_part`)은 fork에 같은 구현이 있고, 상위→fork 차이는 +10/-3뿐이다: `IRECV_E_UNSUPPORTED`일 때 버퍼 업로드로 되돌아가는 분기와, 업로드가 이미 시작된 뒤(`ret <= 0`)에는 재시도하지 않는 처리. fork가 앞서 있다.

### Makefile, README.md
Makefile 상위 추가는 `snapshot.o`, `dt_fixup.o`, `test_shutdown`, `test_dt_fixup`, `test_*_lifecycle`, 번역 계층 `tl/`(Mac 앱 실행용)이며 macOS/iOS 빌드 전용이다. Android 빌드는 `tools/*-build.sh`와 CMake를 쓴다. 단, `test_shutdown`은 fork의 `tests/test_shutdown.c`로 이미 존재한다(원장 412). README는 사용자용 안내 문서.

## 상위 전용 신규 파일 (충돌은 아니지만 위 격차의 근거)
`host/snapshot.[ch]`(fork에는 `snapshot.c`가 있으나 Android 진단 화면용으로 별개 이름 사용 여부는 미확인 → 40개 파일에 grep 일치, 내용 비교 안 함), `host/dt_fixup.[ch]`(디바이스 트리 신원 재작성, fork에 없음), `tests/test_{dns,vm,pvg}_lifecycle`, `docs/guest-shutdown.md`. `dt_fixup`은 이번 비교 범위 밖이며 별도 판정이 필요하다.

## 결론
- 동등 또는 fork가 앞섬: cpu.h, exception.c, virtio_blk, disk.c, recovery.c, jit_region.c(보류), Makefile, README, machine.h(진단).
- **실제 기능 격차**
  1. `pvg_lite.c`: macOS 14 구형 드라이버(객체 목록 0x4000, 0x200바이트 표면 설명) — C-013에 직결, 우선.
  2. `pvg_lite.c` 외 장치 수명/저장: `hv_pvg_lite_destroy/state`, `hv_vmapple_destroy`, `hv_net_detach`, `hv_dns_proxy_start/stop` — `hv_vm_destroy`·pause를 가져올 때 한 묶음.
  3. `xhci`: Magic Trackpad 2 멀티터치(제스처). 포트 2 충돌이므로 설계 선택 필요.
  4. `dt_fixup`(디바이스 트리 신원 재작성): 미판정.
- 다음 단계: (1)을 먼저 구현(lagfx 쪽 macOS 14 경로와 함께), (2)는 VM 재생성 설계와 묶어서 결정.

## 후속: macOS 14 구형 드라이버(old_driver) 프로토콜 계층 이식 (Agent 4b, devices/pvg_lite.c·.h)
- 이식: 루트(0x38)는 있고 객체 목록 명령(0x44)이 없는 작업은 구형 드라이버로 판정하고 객체 목록을 작업 오프셋 0x4000에서 읽는다(`hv_pvg_lite_task_objects`). 구형이면 표면 설명을 0x200바이트 × 페이지당 32개로 읽는다(`hv_pvg_lite_surface`, 새 `hv_pvg_lite_surface_size`). 새 드라이버(macOS 15)는 0x400 × 16 그대로이고 동작이 바뀌지 않는다. `lagfx_surface_hook`은 매퍼가 보장하는 크기(구형 0x200)만 복사한다.
- 미검증: 0x4000과 0x200×32는 상위 소스 주석("탐침으로 확인")의 값이며 실제 macOS 14 게스트로 확인하지 않았다.
- 이식하지 않음: 소비 쪽(상위 pvg_metal.m의 compact 설명 해석: 0x10 할당, 0x14/0x18 폭·높이<<8, 0x1c 행, 0x24 평면 수, 같은 id의 새 표면 교체). Android의 lagfx 표면 훅과 `hv_pvg_lite_live_surface_bgra`가 구형 설명을 해석하려면 별도 작업이 필요하다.
- 시험: tests/test_pvg.c `olddriver` 시나리오(`all`에 포함). 변이 3종(목록 오프셋, 페이지당 개수, 판정 조건)이 모두 검출됨.

## macOS 14 compact 표면 설명: henge 쪽 변환과 lagfx에 필요한 변경 (Agent 4c)
출처: 상위 Henge 7b557301 `devices/pvg_metal.m` newSurface(약 925~960행)와 make_iosurface(760~800행). 아래 필드 의미는 상위 주석의 프로빙 값이며 실제 macOS 14 게스트로 검증하지 않았다.

| compact 오프셋 | 의미 | macOS 15 레이아웃에서의 자리 |
|---|---|---|
| +0x00 / +0x04 | 페이지 목록 PFN\|1 / fourcc | 같음 |
| +0x10 | u32 할당 크기 | u64 +0x18 |
| +0x14 / +0x18 | u32 너비<<8 / 높이<<8 | u64 +0x20 / +0x28 (>>8) |
| +0x1c | u32 행 바이트 | u64 +0x30 |
| +0x20 | 픽셀당 바이트 | (사용 안 함) |
| +0x24 | 평면 수 | u8 +0x3e |
| (없음) | 첫 바이트 | u32 +0x60 = 0 |
| 평면 i: +0x40+0x40*i | +0x08 첫 가시 픽셀, +0x0c 오프셋, +0x10 크기, +0x14 너비<<8, +0x18 높이<<8, +0x1c 행, +0x20 원소 바이트 | 평면 블록 +0x80+0x80*i: +8 오프셋, +0x18 크기, +0x20/+0x28 너비/높이, +0x30 행, +0x38 원소 바이트(u16) |

**henge 쪽 구현**(이 커밋): `hv_pvg_lite_desc_from_compact`가 위 표대로 변환하고, `lagfx_surface_hook`이 `hv_pvg_lite_desc_is_compact`(+0x24가 1~4이고 +0x10이 0이 아님; macOS 15 레이아웃에서 +0x24는 u64 너비의 상위 절반이라 항상 0)일 때만 변환한다. macOS 15 경로는 변하지 않는다. 변환된 BGRA 1920x1080 표본(상위 주석의 값)을 lagfx의 실제 `lagfx_guest_surface_decode_any`에 넣어 1920x1080, 행 7680, 할당 8306688로 받아들여지는 것을 확인했다(저장소 밖 일회성 확인).

**lagfx에 필요한 변경(이 커밋에서는 하지 않음, 다른 에이전트가 lagfx를 수정 중):** macOS 14에서는 `0x44`가 오지 않으므로 lagfx의 `lagfx_task_entry_t.lists_set`이 false로 남고, 객체 표를 읽는 모든 곳이 실패한다.
- `src/protocol/arm64_objects.c:84`, `arm64_resources.c:1649`, `arm64_resources.c:2968`, `arm64_exec_decode.c:205`, `handlers/compute/info_replies.c:445`가 `t->lists_set && t->objects_addr`를 요구한다.
- 변경: 0x38로 정의됐고 0x44가 없는 작업에서 객체 표가 필요해지는 첫 시점에, `objects_addr = 0x4000`(작업 오프셋), `objects_len = 0`, `lists_set = true`로 두는 함수 하나(예: `lagfx_task_old_driver_lists(p, t)`)를 만들어 위 5곳이 `lists_set` 검사 앞에서 부르게 한다. 상위의 판정과 같은 시점(루트가 있고 목록이 없는 작업에서 목록이 요청될 때)이다.
- 같은 함수에서 `p->old_driver = true`를 두면 향후 `0x200바이트 × 32` 표면 표 처리나 `currentSurface` 대응(같은 id에 다른 설명이 오면 새 표면)에 쓸 수 있다.

**판정 시점 확인:** 상위와 fork의 `hv_pvg_lite_task_objects`는 같다(루트 있음 + 목록 없음이면 old_driver=1, 되돌리지 않음). 판정은 함수가 불릴 때 한 번 일어난다. 이 함수의 호출자는 `pvg_metal.m`(Apple 호스트)뿐이고 Android lagfx 경로에서는 불리지 않는다. 그래서 Android에서는 `old_driver` 플래그가 켜지지 않으며(0x38/0x44는 lagfx 안에서 처리됨) 위 변환을 플래그가 아닌 설명 내용으로 판정하게 했다. 0x44가 늦게 도착하는 macOS 15 게스트를 오판할 위험은 상위와 동일한 조건(루트 후 목록 요청 사이에 0x44가 없을 때)이고, 이 변환 경로는 그 플래그를 쓰지 않으므로 영향이 없다. lagfx 쪽 `lagfx_task_old_driver_lists`는 같은 오판 위험을 가지므로 목록이 요청되는 시점에만 판정하도록 해야 한다.

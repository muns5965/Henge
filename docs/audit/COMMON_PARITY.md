# COMMON_PARITY — A. 원본(Leviidev/Henge) 공통 기능 비교

조사 기준: fork `cw` 087a229c, 업스트림 `Leviidev/Henge` main 7b557301 (2026-11-15).

## 0. 이전 보고 정정 (중요)

이전 판은 "공통 조상 없음, 업스트림 전용 커밋 446개"라고 적었다. **원인은 얕은 복제(shallow clone)였다.**
`git rev-parse --is-shallow-repository`가 true였고 로컬에는 80커밋만 있었다. `git fetch --unshallow` 후:

| 항목 | 값 (git으로 측정) |
|---|---|
| 저장소 | shallow=false, 로컬 이력 1,669커밋 |
| 공통 조상 | **17e9ed9d (2026-11-09)** "DNS proxy steps aside after 8 unanswered lookups…" |
| 공통 조상 이후 fork 쪽 | 1,388커밋 |
| 공통 조상 이후 업스트림 전용 | **165커밋** (병합 15 포함, 2026-11-09 ~ 11-15) |
| `git cherry`: fork에 patch-id 동일하게 있는 업스트림 커밋 | 2 / 150 (병합 제외), 나머지 148은 동일 patch로는 없음 |
| 업스트림 전용 변경 파일(공통 조상 대비) | 153 파일, +28,944 / −868 |

따라서 `tl/` 48개 "삭제"는 fork가 지운 것이 아니라 공통 조상 이후 업스트림이 추가한 신기능이다(fork 이력에 tl/을 건드린 커밋 없음).
patch-id가 다르다는 것은 "fork에 같은 기능이 없다"가 아니라 "같은 diff가 아니다"라는 뜻이다. 같은 의도가 다른 형태로 이미 들어가 있을 수 있어 기능 단위 확인이 필요하다.

비교 기준은 둘로 나눈다: (1) 포팅 시작 당시 = 공통 조상 17e9ed9d, (2) 현재 최신 = 업스트림 7b557301.
이번에 확인된 것은 (2)의 **업스트림 전용 165커밋의 범주와 병합 충돌 범위**뿐이고, (1) 대비 fork의 회귀 판정은 아직 0건이다.

## 1. 업스트림 전용 165커밋의 범주 (변경 경로 기준, 이번에 측정)

| 범주 | 커밋 수(대략) | 비고 |
|---|---|---|
| ios/Henge 단독 | 32 (+ios와 다른 경로 동시 변경 다수) | iOS UI. Android 적용 불필요 가능 |
| tl/ 단독 | 31 (+ios,tl 11, ios,tests,tl 6) | "Mac apps without macOS": Mach-O 로더, dmg/APFS 읽기, Henge AppKit. 신기능 — 도입 타당성은 별도 |
| devices/ 단독 | 17 (+host/ios 혼합) | xhci(Magic Trackpad 2), pvg_metal/pvg_lite(macOS 13/14 GPU 드라이버 명령 0x37, x420 영상), virtio |
| host/ 단독 | 10 (+혼합) | Instant resume(RAM 압축 저장), restore ramdisk 스트리밍, 재시작/종료 |
| core/ 단독 | 5 (+혼합) | JIT: TCR_EL1/PAR_EL1/PAN 인라인 읽기, SCTLR_EL1 ITD/SED/CP15BEN(Monterey 부팅), CNTVOFF, chain/icache |
| 공통 영향 가능(core·devices·host·third_party 중 하나라도 건드림) | 51 | 아래 3절의 우선 조사 대상 |

## 2. 병합 충돌 범위 (`git merge-tree --write-tree HEAD upstream/main`)

텍스트 충돌 22개 파일: Makefile, README.md, core/{cpu.h, dispatch.c, exception.c, machine.c, machine.h}, devices/{metallib.c, pvg_lite.c, pvg_lite.h, virtio_blk.c, virtio_blk.h, vmapple.c, xhci.c, xhci.h}, host/{disk.c, dns_proxy.c, jit_region.c, net_slirp.c, vm.c, vm.h}, third_party/idevicerestore/src/recovery.c.
충돌 없이 합쳐지는 파일은 **텍스트상** 그렇다는 뜻이며 동작 호환을 보증하지 않는다.
이 22개는 fork의 Android 수정과 업스트림 수정이 겹치는 곳이라 공통 엔진 회귀 조사의 1순위다.

## 3. 우선 조사 대상 (소스 미조사 — 후보 목록일 뿐 판정 아님)

| 후보 | 이유 | 관련 영역 |
|---|---|---|
| f512e8d9 SCTLR_EL1 ITD/SED/CP15BEN | Monterey 부팅 정확성 | CPU 정확성 |
| 8bde8134, cf0b231c CNTVOFF | 가상 카운터가 0에서 시작 | 타이머/부팅 |
| c7f42798 TCR_EL1/PAR_EL1/PAN 인라인 | MRS 헬퍼 종료율 42–79K/s → 8K/s | JIT 성능 |
| a47f5e11, 71310221 chain/unchain | 체이닝 시 다른 CPU 대기 제거 | JIT 성능/정확성 |
| 6a73e934, 6aefa035 종료/재시작 | 게스트 종료 후 재시작 | 설치/실행 |
| c20420ac restore ramdisk 스트리밍 | IPSW 복원 | 복구/설치 |
| fc586676 xHCI 슬롯 ID 검사 | 범위 밖 인덱싱 수정 | 장치 안전성 |
| 623d9f11, 1f0c0c60, 73a9315a, ce2b938a | macOS 13/14 GPU 드라이버 명령/IOSurface | GPU 지원(C)과 직결 |
| 89aec21b 외 Instant resume | RAM 압축 저장/복원 | Android 적용 여부 별도 판단 |
| 4b1d59c0 iOS 17 bitcode 트리플 | metallib 경로 | GPU 변환 |

## 4. 판정 규칙과 현황

- 보존: 원본 함수와 동작이 같음을 소스+시험으로 확인.
- 변경(의도): 사유 커밋과 시험이 있음.
- 회귀 의심: 시험이 없거나 원본 시험이 깨짐.
- 미조사: 위 어느 것도 아님.

현재 보존/회귀 판정 **0건**. 이번 라운드에서 늘어난 것은 비교 기준의 정정, 165커밋의 범주 분류, 충돌 22개 파일 목록이다.

## 5. 우선 후보의 분류 결과 (3차 — 실제로 소스를 비교한 항목만)

분류: 이미 반영 / 동등 구현 / 이번에 반영 / 미반영·미조사. (방향 확정: 현재 Android fork를 유지하고 업스트림 개선을 선별 반영. 최신 원본 기반 재포팅 비교는 철회됨.)

| 업스트림 | 분류 | 근거 |
|---|---|---|
| fc586676 xHCI 슬롯 ID 범위 검사 | 이미 반영(동등) | fork `devices/xhci.c`에 `CC_SLOT_NOT_ENABLED`와 같은 이름·동작이 존재(532행) |
| f512e8d9 SCTLR_EL1 ITD/SED/CP15BEN | 이미 반영(동일) | `core/sysreg.c`·`core/machine.c`에 같은 강제 비트와 리셋값 0x30d00980. platform-compat-audit D70이 같은 결론 |
| 8bde8134 / cf0b231c CNTVOFF | 이미 반영(동일) | `HvCpu.cntvoff` 0x4f8, `m->cntvoff`, translate 인라인 |
| c7f42798 TCR_EL1/PAR_EL1/PAN 인라인 읽기 | **이번에 반영** (cd7d79b2 + 후속) | `core/cpu.h` 0x4e8/0x4f0, `core/translate.c`. fork는 이 두 슬롯을 `spare_4e8`로 비워 두고 있었음. 시험: test_exc p_sysregs 3건 추가. arm64 CI에서 test_jit/test_mem 등 기존 시험 통과(같은 실행에서), 새 시험은 첫 실행에서 harness 시드 오류로 실패 → 수정 후 재실행 필요 |
| 623d9f11 macOS 13 0x37 | **이번에 반영(lagfx)** | GPU_FEATURE_MATRIX 3차 |
| 6a73e934 / 6aefa035 종료·재시작, c20420ac ramdisk 스트리밍, a47f5e11·71310221 chain/unchain | 413에서 판정 완료 | 위 표와 원장 413 |
| 충돌 22개 중 core/dispatch.c, core/machine.c, host/vm.c 3자 비교 | 완료(원장 414) | `THREE_WAY_CONFLICTS.md`. vm.c의 링크 플랩·hv_vm_destroy·pause가 fork에 없음 |
| Instant resume(pause/continue) | 미이식(not implemented) | 러너가 VM당 1프로세스라 우선순위 낮음 |
| 나머지 충돌 19개 | 비교 완료 | THREE_WAY_CONFLICTS_2.md |
| DNS 프록시 start/stop 수명 | 이식함(ported) | 커밋 577bbf70, 호스트 시험, 기기 미검증 |

## 6. 상위 후보 기능별 판정 추가 (2026-12-10)
| 상위 커밋 | 내용 | 판정 | 근거 |
|---|---|---|---|
| 6a73e934 / 6aefa035 | 종료·재시작 코어 | fork에 동등 구현 | `hv_machine_halt`(CPU_OFF 대기 CPU 깨움, 종료 이유 보존), CPU_ON 대기 중단, `test_shutdown` CI 통과. 장치 쪽도 대조 완료: virtio_blk은 `hv_virtio_blk_stop`(제한 대기, 실패 시 detach)로 상위보다 견고, PVG는 `hv_pvg_lite_stop`·`hv_pvg_lagfx_destroy`(스레드가 남아 있으면 해제 대신 누수)로 동등 이상 |
| c20420ac | 복원 ramdisk를 IPSW에서 스트리밍 | fork에 이미 이식 | 22d527d6, `irecv_send_recovery_stream`, `img4_build_envelope` 존재 |
| 71310221 | 코드 변경 시 해당 페이지의 chain만 해제(페이지별 목록) | fork에 동등 구현 | 시험 cherry-pick에서 `xhead`/`slot_xnext` 페이지별 목록이 이미 있어 충돌만 발생, 버림 |
| a47f5e11 | chain 시 모든 CPU 대기 없이 icache 라인만 무효화 | 이식 보류 | 다른 CPU의 명령 갱신 보장을 줄이는 변경(`ic ivau`+`dsb`, ISB 없음). iOS에서의 이득 측정은 있으나 Android(Linux arm64)에서의 이득·안전성은 미측정 → 측정 가능한 시험(성능 비교 + 다중 CPU 코드 수정 시험)이 생길 때 재평가 |

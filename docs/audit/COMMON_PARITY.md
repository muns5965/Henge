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

## 7. 영역별 7단계 상태표 (2026-12-11, Agent 1)
근거는 이 저장소의 기존 감사 문서(THREE_WAY_CONFLICTS 1·2, LIFETIME_ANDROID, 위 5·6절, 원장)와 이번에 읽은 상위 7b557301의 `host/snapshot.[ch]`·`host/vm.c`뿐이다. 새 소스 감사는 하지 않았다. 호스트/CI 시험 기준이며 기기 검증은 아니다.
상태 7종: ① 보존(원본과 같음을 확인) ② 동등 구현(다른 형태로 같은 동작) ③ Android용 변경 ④ 이식함 ⑤ 불필요 ⑥ 미구현 ⑦ 미조사. 한 영역에 여러 상태가 섞이면 항목별로 나눠 적는다.

| 영역 | 항목 | 상태 | 근거 |
|---|---|---|---|
| CPU | SCTLR_EL1 ITD/SED/CP15BEN, CNTVOFF | ① 보존(동일) | 5절 |
| CPU | TCR_EL1/PAR_EL1/PAN 인라인 읽기 | ④ 이식함 | 5절 cd7d79b2 |
| CPU | exception.c, cpu.h(HV_HALT_SAVE 제외) | ② 동등 | THREE_WAY 7·8 |
| CPU | HV_HALT_SAVE | ⑥ 미구현 | 일시정지와 묶임(아래 PAUSE_RESUME_FEASIBILITY) |
| CPU | 단계 표지 HV_PHASE_*(진단) | ⑤ 불필요 | 진단 전용, THREE_WAY_2 |
| JIT | 페이지별 chain 해제 | ② 동등 | 6절 71310221 |
| JIT | a47f5e11 chain 시 icache 라인만 무효화, finish_branch | ⑥ 미구현(보류) | 6절, 측정 시험이 생길 때 재평가 |
| JIT | 인라인 읽기 외 최적화·정확성 전반 | ② 동등(fork가 상위를 포함) | 7.1절. translate.c·dispatch.c·cpu.h의 상위 고유분은 통계·진단·HV_HALT_SAVE뿐, 예외 하나(`hv_jit_finish2` 한 번에 마무리)는 성능 미세 최적화로 미이식 |
| MMU/TLB | TLBI 대기 탐침 | ⑤ 불필요 | macOS 전용 진단, THREE_WAY 1·2 |
| MMU/TLB | 번역·권한 비트 전체 검증 | ① 보존(소스 수준) | 7.1절. core/mmu.c는 상위와 1줄 차이(bionic `PAGE_MASK`), memop.c도 1줄. 실행 시험은 이 호스트에서 불가 |
| 시스템 레지스터 | SCTLR/TCR/PAR/CNTVOFF | ① ④ 위 CPU 행 | 5절 |
| 시스템 레지스터 | 그 외 sysreg 전체 대조 | ② 동등 | 7.1절. sysreg.c 차이 16줄 = 플랫폼 헤더, 통계 카운터, 검사 비율(1/32 대 1/128; 기본 꺼짐이라 작동 안 함) |
| 타이머 | CNTVOFF, 가상 카운터 | ① 보존 | 5절 |
| 타이머 | 일시정지 후 시계 보정(`hv_vm_resume_counter`) | ⑥ 미구현 | 일시정지 없음 |
| ROM/iBoot | 상위 대조 | ② 동등 | 7.1절. vmapple.c 상위 고유분은 destroy·avp_regs(별도 ⑥ 행)뿐, panic 정지는 fork가 래치로 더 자세함 |
| ROM/iBoot | dt_fixup(`host/dt_fixup.[ch]`) | ⑥ 미구현(보류) | THREE_WAY_2, 조사 후 보류 |
| IPSW 복원 | ramdisk 스트리밍(c20420ac) | ② 동등 | 6절 |
| IPSW 복원 | recovery.c | ③ Android용 변경(fork가 앞섬) | THREE_WAY 19 |
| IPSW 복원 | IPSW 내려받기·취소 | ③ Android용 변경 | INSTALL_PATH_REVIEW |
| 디스크 | host/disk.c, virtio_blk stop/start/idle/destroy | ② 동등 | THREE_WAY 12·15 |
| 디스크 | `hv_vm_disk_identity` | ⑥ 미구현 | 저장 상태와 짝, 일시정지와 묶임 |
| 네트워크 | slirp 종료 `hv_net_detach` | ④ 이식함 | 7e5c24dd |
| 네트워크 | DNS 프록시 start/stop | ④ 이식함 | 577bbf70. 세션 세대 번호 없음(아래 문서 4절) |
| 네트워크 | `hv_vm_link_flap` | ⑥ 미구현 | 재개 직후 호출용, 호출 시점 없음 |
| 네트워크 | Recovery 인터넷 | ⑦ 미조사(기기 결과 대기) | `net:` 줄 |
| USB/xHCI | 슬롯 ID 범위 검사 | ① 보존(동일) | 5절 |
| USB/xHCI | 포트 2 | ③ Android용 변경(HID 태블릿) vs 상위 Magic Trackpad 2 | THREE_WAY 14, 설계 선택으로 보류 |
| VirtIO | blk/net/snd 기본 동작 | ② 동등 | THREE_WAY 12, 7.1절. net은 링크 함수 위치만 다름(fork 쪽이 이미 변화 없으면 건너뜀), snd는 일시정지용 `hv_virtio_snd_resume`만 없음. 호스트 시험 virtio-net(일반+ASan/UBSan)·audio-android 통과 |
| VMAPPLE | panic 정지, cntvoff | ② 동등 | THREE_WAY_2 |
| VMAPPLE | `hv_vmapple_destroy`, `avp_regs` | ⑥ 미구현 | 프로세스 종료가 해제를 대신 |
| PVG(공통 층) | old_driver, 프로토콜 | ④ 이식함 | 원장 416 |
| PVG(공통 층) | `hv_pvg_lite_state/set_state/display_state/quiesce/destroy` | ⑥ 미구현 | 저장·복원용. 종료용은 `hv_pvg_lite_stop`로 ② |
| VM 수명 | 종료·재시작(6a73e934/6aefa035) | ② 동등 | 6절 |
| VM 수명 | `hv_vm_destroy`(같은 프로세스 재생성) | ⑤ 현 구조에서 불필요 | LIFETIME_ANDROID, 프로세스 1개 = VM 1개 |
| VM 수명 | `hv_vm_pause/continue/finish_pause` | ⑥ 미구현(필요성 별도 판단) | PAUSE_RESUME_FEASIBILITY |
| 스냅샷 | `host/snapshot.[ch]`(Instant Resume) | ⑥ 미구현 | 이번에 내용 비교함: PAUSE_RESUME_FEASIBILITY |
| macOS 13/14 | GPU 0x37, old_driver 프로토콜 | ④ 이식함 | 5절, 원장 416 |
| macOS 13/14 | 실제 화면 동작 | ⑦ 미조사(기기 결과 대기) | |
| macOS 13/14 | 부팅·설치 전반의 13/14 호환 | ⑦ 미조사 | |

집계(위 표 행 기준, 기준 분모 = 이 표의 행 수 39; 7.1절 재분류 반영, 이전 집계는 ① 4 · ② 7 · ⑦ 7): ① 보존 5 · ② 동등 10 · ③ Android용 변경 3 · ④ 이식함 5 · ⑤ 불필요 3 · ⑥ 미구현 10 · ⑦ 미조사 3 (한 행이 두 상태를 갖는 경우 앞 상태로 셈). 이 숫자는 완료율이 아니며 ⑦ 항목은 판정이 없다.

### 7.1 미조사·미구현 행의 판정 (2026-12-11, Agent 1, 상위 7b557301 대조)

방법: 상위 7b557301을 얕게 복제해 core/, devices/, host/의 같은 이름 파일을 줄 단위로 비교했다. 아래 "상위 고유분"은 상위에만 있는 줄이다. (a) 소스·호스트 시험으로 판정 가능 / (b) 제품 적용 필요 / (c) 기기 자료 필요.

**① 소스로 판정해 재분류한 행(⑦ → ①·②, 4행)**

| 대상 | 비교 결과 | 상태 |
|---|---|---|
| JIT 전반 | translate.c 상위 고유분 3줄(오류 반환값을 -1로 합침, `hv_jit_finish2`). dispatch.c 상위 고유분 56줄은 mach 헤더, 통계·단계 표지(진단), `hv_jit_finish_branch` 호출, `cpu->halted` 직접 읽기. `xhead` 초기화와 `slot_xnext` 연결은 fork에도 같은 줄로 있음. fork 고유분은 오류 이름, 시험 훅, chunk 부족 시 재시도 등. `hv_jit_finish2`는 hot·cold 두 부분의 캐시 마무리를 `dsb`/`isb` 한 쌍으로 묶는 성능 최적화이고 Android는 W^X 전환이 없어 이득이 작음 | ② (b) 불필요, (c) 측정 시 재평가 |
| MMU/TLB | mmu.c 1줄(`#undef PAGE_MASK`), memop.c 1줄(`hv_mmio_diag_pc`). 번역·권한 코드는 상위와 같음 | ① (실행 시험은 호스트가 x86이라 `enter.S` 때문에 엔진 빌드 불가, 확인 못 함) |
| 시스템 레지스터 | sysreg.c 상위 고유분 중 의미 있는 것은 `HV_SWITCH_FLUSH=2`의 검사 비율 1/128(fork 1/32). 이 노브는 fork도 2026-11-21부터 기본 꺼짐이라 기본 동작에서는 사용되지 않음 | ② |
| ROM/iBoot | vmapple.c 상위 고유분 93줄 = `hv_vmapple_destroy`, `avp_regs`, 해제 코드뿐. panic 정지는 fork가 sticky 래치로 확장 | ② |

**② VirtIO·GIC·PCIe 보충(표 행 변경 없음)**: virtio_net.c(18줄)는 링크 상태 함수가 양쪽에 모두 있음. virtio_snd.c(10줄)는 일시정지용 재개 함수만 없음. virtio.c, gicv3.c, pcie.c, virtio_blk.c, virtio_input.c, virtio_usb.c, bdif.c의 상위 고유분은 fork가 더 안전한 형태로 이미 가진 코드(잠금, 중복 head 처리)이거나 진단 전용이다. GIC의 EOImode와 DIR 처리 의미는 같음.

**③ ⑥ 미구현 10행의 (a)(b)(c)**

| 행 | (a) 소스·호스트로 판정 | (b) 제품 적용 | (c) 기기 자료 |
|---|---|---|---|
| HV_HALT_SAVE | 가능, 판정 끝 | 일시정지가 정해지면 | 불필요 |
| a47f5e11 chain 시 icache | 가능(의미 확인됨) | 측정 전까지 보류 | 필요(성능 측정) |
| `hv_vm_resume_counter` | 가능 | 일시정지와 묶임 | 불필요 |
| dt_fixup | 가능(상위 `test_dt_fixup`은 순수 C라 이식 가능). 상위 기능은 "이 Mac 정보" 창과 hw.model의 문자열만 바꾸는 외형용이고 호출처는 상위의 앱 쪽이라 이 저장소에는 연결 지점이 없음 | 필요 없음(기능 영향 없음) | 연결 지점 설계 시 필요 |
| `hv_vm_disk_identity` | 가능 | 저장 상태와 묶임 | 불필요 |
| `hv_vm_link_flap` | 가능 | 재개 직후 호출용, 호출 시점 없음 | 불필요 |
| `hv_vmapple_destroy`, `avp_regs` | 가능 | 같은 프로세스 재생성 때만 | 불필요 |
| `hv_pvg_lite_state` 등 | 가능, 단 lagfx 쪽 직렬화 API 없음이 선행 조건 | 저장·복원 때만 | 불필요 |
| `hv_vm_pause/continue/finish_pause` | 가능, PAUSE_RESUME_FEASIBILITY | 현 구조에서 근거 없음 | 불필요 |
| 스냅샷(Instant Resume) | 가능, 같은 문서 | 근거 없음 | 불필요 |

결론: 이번에 소스로 새로 드러난 결함은 없다. 제품 코드 변경은 하지 않았다. ⑥ 10행은 모두 일시정지·저장 또는 외형 기능과 묶여 있고, 정상 설치·실행 이후 재검토 대상이다. 남은 ⑦ 3행(Recovery 인터넷, macOS 13/14 실제 화면, 13/14 호환 전반)은 모두 기기 자료가 필요하다.

### 7.2 dispatch.c 전체 실행 경로와 xhci.c 상위 고유분 (2차)

표의 행 수(39)와 상태 집계는 그대로다(보존 5, 동등 10, Android 변경 3, 이식 5, 불필요 3, 미구현 10, 미조사 3). 이번 읽기는 같은 행의 근거를 보강하고 결함 하나를 찾았다.

**core/dispatch.c — 전체(1~1422행)를 읽음.** 대조는 상위와 다른 줄이 아니라 실행 경로 전체를 따라갔다.

| 경로 | 읽은 범위 | 결과 |
|---|---|---|
| 블록 비우기·정지·재개(`hv_flush_blocks`, `park`/`unpark`, `stop_the_world`) | 23~109, 1096~1134 | 상위와 같은 순서(모든 CPU 정지 → 비우기 → 재개). 추가는 `HV_JIT_RELEASE`(기본 꺼짐)와 진단뿐 |
| 번역 조회·게시·중복·가득 참(`lookup`) | 199~388 | 상위의 흐름에 방출 실패 판정(`emitfail`)과 `HV_LK_*` 결과가 더해짐. 실패를 한 번 재시도한 뒤 엔진 치명으로 전체 정지(`engine_fatal_stop`). 상위는 무한 재시도였음 |
| 체인(`chain`) | 982~1045 | 코드 쓰기는 `hv_jit_write`(4바이트는 원자적 저장, 쓰기 별칭), 마무리는 `hv_jit_finish` = `__builtin___clear_cache`(쓰기 후 DC CVAU·IC IVAU). 분기 → 분기 교체는 동시 실행이 허용되는 명령 쌍. 상위는 한 라인만 무효화하는 `finish_branch`(⑥ 행, 측정 대기) |
| SVC·ERET 빠른 재개, 헬퍼 | 447~577 | 상위와 같음 |
| WFE·WFI(`wfe`, `wait_for_interrupt`) | 398~441, 615~665 | 아래 결함 1건 |
| 2차 CPU 정지·재시작(`wait_while_off`, PSCI CPU_ON/OFF, `hv_machine_halt`) | 1074~1091, core/exception.c 235~270, core/machine.c 360~400 | `parked_off` 설정은 대상의 `wake_mu` 안, CPU_ON은 같은 잠금에서 리셋·`off=0`·신호를 하므로 놓치는 순서가 없음. 정지(halt)도 같은 잠금으로 확인 |
| 실행 루프(`run_loop`) | 1178~1422 | kicker·인터럽트·타이머·`pending_chain` 정리 순서가 상위와 같음. 예외 후 `pending_chain=NULL`은 체인이 벡터로 이어지지 않게 막는 것 |

W^X: Android는 memfd 이중 매핑(`rw_diff != 0`)이라 `pthread_jit_write_protect_np`는 쓰이지 않는다. 코드 읽기는 RX, 쓰기는 RW 별칭이고 둘이 같은 물리 페이지라 `clear_cache`(RX 주소)로 충분하다. 확인한 것은 소스 읽기이며 기기 실행이 아니다.

**결함 1건(수정함, 제품 커밋 ae2ef7b0).** `wait_for_interrupt`는 CPU의 WFI를 `pthread_cond_timedwait_relative_np`(Linux·Android에서는 `host/platform.h`의 대용 함수)로 기다린다. 대용 함수는 절대 기한을 `CLOCK_REALTIME`으로 만들고 기본(벽시계) 조건 변수에서 기다렸다. 이 CPU의 타이머가 도래할 때까지 아무도 이 조건 변수에 신호하지 않는다(1 ms kicker는 `exit_req`만 세운다). 그래서 대기 중에 벽시계가 뒤로 가면(네트워크 시간 동기화, 사용자 시계 변경) 그 CPU는 단계의 크기만큼 자고, 게스트 타이머가 그만큼 밀린다. 수정: 대용 함수를 `CLOCK_MONOTONIC`으로, `wake_cv`는 `hv_cond_init_relative`(`pthread_condattr_setclock`)로 만든다. Apple 경로는 그대로다. 시험 `tests/test_wait_clock.c`는 짝이 맞는지를 고정한다(짝이 어긋나면 대기가 즉시 끝나 실패. 확인함). 벽시계를 실제로 움직이는 시험은 호스트에서 할 수 없어 못 했다. 영향 크기는 기기에서 시계가 뒤로 간 횟수를 알 수 없어 미확인이며, 앞으로 가는 단계는 해가 없다.

**devices/xhci.c — 상위 고유분 블록별 판정.** 상위 고유분의 줄 수는 보고마다 다르게 센다(차이 줄 889). 의미 있는 블록은 둘이다.

| 블록 | 판정 |
|---|---|
| Magic Trackpad 2 장치(`tp_*`: 설명자, 센서 레지스터 `tp_register`/`tp_select`, 멀티터치 보고서 `tp_build_report`, 포트 2 고속) | ⑤ 불필요(설계 차이). fork는 같은 포트 2에 QEMU 방식 절대 좌표 태블릿(보고서 6바이트, 휠)을 둔다. 원장의 xhci 포트 2 항목과 같은 결정. 차이: 두 손가락 제스처와 힘 감지는 없음(휠로 스크롤은 됨). |
| 키보드 보고서 큐, 포트 수·ERDP 읽기 폭 | fork가 더 많은 것을 가짐(`kbd_resync`, 큐 가득 참 처리, 인터럽터 0 강제 옵션, 통계). 상위에 없는 것을 포팅할 일 없음 |
| 키 사용 코드 표 | 상위는 0x64(비미국 백슬래시), 0x46(PrintScreen), 0x49(Insert)를 0으로 둠. fork는 값을 가짐. fork가 상위를 포함 |

호스트 시험: `make test-xhci-keys`(키 큐·가득 참·입력 이벤트) 통과. 태블릿 쪽 시험(`make test-input-inject`)은 이번에 돌리지 않았다.

**읽지 않은 것·미검증:** `core/dispatch.c`의 통계 출력(749~975행)은 진단이라 정확성 확인에서 뺐다. `metallib.c` 519줄은 GPU 범위. `xhci.c`의 fork 고유 코드(키보드 재동기화·태블릿 큐)의 정확성은 읽지 않았고 기존 시험에 맡긴다. ARM64 빌드가 없어(샌드박스 x86) 엔진 실행은 호스트 JIT 시험(`tests/test_jit_host.sh test_jit_chain`, 96 확인 0 실패)에서 `machine.c`의 새 초기화까지만 돌렸다.

### 7.3 xHCI 입력 큐(fork 고유 코드) 점검 — 결함 없음

읽은 범위: `devices/xhci.c`의 `run_ep_in`/`run_tab_in`(388~445), 명령 처리 중 슬롯 비활성화·끝점 구성·끝점 중지/재설정·장치 재설정(470~620), `reset()`(655~675), 키보드 큐(844~935: 추가, 가득 참 처리, 재동기화, 전체 해제), 태블릿 큐(978~1095: 병합, 휠 이월, 재동기화, 절대·상대 이동, 버튼, 휠), `linux_to_hid` 표. 시험: `make test-xhci-keys`, `make test-input-inject` 통과(이 환경은 x86, ARM64 전용 파일은 빌드하지 않음).

확인한 점과 결론:
- 큐 인덱스는 32비트 부호 없는 수이고 크기 256이 2의 거듭제곱이라 감김에 안전하다. 가득 참 처리는 이전 보고와 같은 상태, 중복 보고, 전이 보고를 구분해 전이는 덮어쓰지 않고, 거절되면 `*_resync_pending`이 세워져 다음 전달에서 원하는 상태 하나를 보낸다. 거절된 개별 누름은 다시 보내지 않으므로(문서화된 설계) 느린 게스트에서 짧은 누름이 사라질 수 있다.
- 전체 해제(`hv_xhci_key_release_all`)는 미전달 보고를 버리고 게스트가 마지막으로 받은 상태에 눌린 키가 있을 때만 0 보고 하나를 보낸다. 주입기의 `keyup all`은 키를 하나씩 놓는 경로이고, 이 함수는 탭 모드 중단에서 쓰인다. 마우스 버튼은 별도 경로(주입기가 `mouse_button(0,0)`)로 놓인다.
- 호스트 컨트롤러 재설정은 상태·큐·보류 플래그를 모두 비운다. 슬롯 비활성화, 장치 재설정, 포트 재설정, 끝점 중지는 큐를 비우지 않는다. 재열거 후 게스트는 호스트의 원하는 상태와 같은 보고를 받으므로 유령 키는 생기지 않는다(호스트에서 누르고 있는 키는 실제로 눌린 상태).
- 키보드와 태블릿은 별도 끝점·별도 큐라 둘 사이의 순서 보장은 없고, 이는 실제 USB 장치와 같다.
- 짧은 전송: 게스트가 8바이트(태블릿 6바이트)보다 작은 버퍼를 올리면 앞부분만 쓰이고 보고는 소비된다. 게스트 쪽 HID 드라이버는 이런 버퍼를 올리지 않는다. 관찰된 사례 없음, 변경 없음.
- 키 표: 눈에 띄는 키(방향키, 편집 키, 키패드, 모디파이어, 기능 키)의 값이 USB HID 사용 코드와 일치한다. Linux 127(KEY_COMPOSE)은 0으로 비어 있다(HID 0x65 Application에 해당). macOS 게스트에서 쓰이지 않아 변경하지 않는다.
- 7번째 동시 누름은 무시되고(롤오버 오류 0x01은 보내지 않음) 같은 보고가 한 번 더 큐에 들어간다. 6개 이상을 동시에 누르는 입력(게임패드 방향·확인·취소·스페이스 조합 포함)에서는 문제가 없다.

미검증: 느린 게스트(macOS 초기 부팅·Recovery)에서의 실제 큐 점유율, 게임패드 입력이 실기에서 만드는 보고 빈도. 둘 다 통계줄(`xhci-input`, `xhci-tablet`의 `refused`, `coalesced`, `starved_polls`)로 실기에서 볼 수 있다. 확정된 결함이 없어 제품 코드는 바꾸지 않았다.

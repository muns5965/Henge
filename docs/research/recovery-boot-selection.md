# 정상 부팅 / Recovery 부팅 선택 설계 (clone-003 대 clone-004 비교 포함)

작성 범위: 저장소·원장·문서에 있는 사실만 사용. VM 부팅 없음, 기기 파일(clone/restore) 접근 없음. 표기: [V] 코드/원장에서 직접 확인, [I] 추정, [N] 모름.
`docs/research/evidence/`에는 NVRAM·부팅 로그 내보내기가 없다(air/asan/full-suite 자료뿐) — 아래 003/004 수치는 모두 `followup-ledger.md` 기록에서 인용.

## 1. NVRAM 읽기 전용 덤프 도구 (#13, 구현·호스트 시험 완료)

- `tools/g7-nvram-dump.py IMAGE [--hidden 16384] [--start 0xa00000] [--end 0xb00000] [--raw] [--json]` — 이미지를 `rb`로만 열고, 쓰기 가능 호출이 없음(시험이 소스를 검사하고 sha256·mtime·파일 수 불변을 확인).
- 시험: `tools/g7-nvram-dump-test.sh` (합성 aux 픽스처, 임시 폴더는 종료 시 삭제). 정상 2개 파티션(세대 5/6, active 선택), `--raw`, `--json`, Adler 불일치, 빈 영역, big-endian 폴백 표시, 없는 파일, 0xFF 이스케이프, 0444 파일 불변을 확인.
- 오프셋: 로그의 `aux_off=0xa00000`은 게스트에 보이는 오프셋이다. 파일 오프셋 = 16384(숨은 메타데이터, `host/disk.h:7`, `G7AuxCompare.DATA_OFFSET`) + 0xa00000 = 0xa04000 [V].
- 형식(공개 `apple-nvram` crate v1v2.rs 문서 기준, 이 게스트가 그 형식이라는 점은 [I]): 파티션 = CHRP 헤더 16 B(서명 0x5a, 체크섬, u16 LE 크기(16 B 단위), 이름 12 B `nvram`) + Adler-32(LE, +16) + 세대(LE, +20) + 0 패딩 + 섹션 2개(`common`/`system`, 각 CHRP 헤더 + `name=value\0` 항목). 원장 135 I 분석의 `5a820200 'nvram'`·`70380020`(system)은 이 서명(0x5a/0x70)과 CHRP 체크섬이 맞는다: 이름 `nvram`/서명 0x5a/크기 2 → 체크섬 0x82, 이름 `system`/서명 0x70/크기 0x2000(또는 0x0020) → 0x38 (계산으로 확인; 체크섬은 바이트 합이라 크기의 바이트 순서는 구분하지 못한다).
- 모르는 것 [N]: (a) system 섹션 크기의 바이트 순서/실제 값(0x2000 단위면 128 KiB로 crate의 64 KiB 파티션 간격과 맞지 않음 — 실제 이미지로만 확정), (b) 이 가상 머신에서 두 번째 파티션이 +0x10000에 있는지, (c) 값 인코딩. 도구는 헤더에서 크기를 읽고 Adler/체크섬이 안 맞으면 `PROBLEM`으로 출력할 뿐 가정하지 않는다. 변수 이름은 아무것도 가정하지 않고 있는 그대로 출력한다.
- 실제 기기 사용 경로(문서만, 미실행): Android 앱 데이터 안의 `files/.../clones/clone-NNN/macos_aux.img`(경로: `G7Clone.java:128,264`)에서 영역만 잘라 호스트로 가져온다. 예(경로는 기기에서 확인 필요): `adb exec-out run-as <패키지> dd if=<clone 폴더>/macos_aux.img bs=16384 skip=641 count=64 > region.bin` (641 = 0xa04000/0x4000, 64×16 KiB = 1 MiB), 이후 `python3 tools/g7-nvram-dump.py region.bin --raw`. `dd`는 읽기 전용이지만 toybox dd의 옵션 지원은 기기별 [N]. JVM 쪽 구현(`G7AuxCompare` 확장)은 하지 않았다: 앱의 기존 "AUX 비교"가 이미 ASCII 문자열을 추출하나 레코드 형식은 해석하지 않는다(`G7AuxCompare.java` 주석) — 이 도구의 파서를 Java로 옮기는 것은 형식이 실제 이미지로 확인된 뒤가 적절하다.

## 2. clone-003 대 clone-004 (#14, 파일·원장만)

| 항목 | clone-003 | clone-004 | 출처 |
|---|---|---|---|
| 부팅 인자 | `cmdline_len=196`, `rp0=file:///3D3287DE-…/boot/E019…/usr/standalone/firmware/arm64eBaseSystem.dmg` | `cmdline_len=0`, 빈 인자 (001도 0) | 원장 113, 135 I; `tests/java/G7CloneHistoryTest.java:18-19`(실제 11-29 로그 줄) |
| deviceTreeLength | 556016 | 557200 (DT 주소도 다름: 003 0xfffffe001ba80000, 004 0xfffffe00173f0000) | 같은 테스트 18-19행 |
| iBoot 시작 시 aux 쓰기 | NVRAM 영역(aux_off=0xa00000, 512 KiB, 머리 `5a820200 'nvram'`) 한 번 더 쓰기(n=84, t=95 ms) | 그 쓰기 없음 | 원장 113 |
| NVRAM `system` 첫 항목 | `boop-storage-non…`(뒤는 잘림 [N]) | `auto-boot=true` (001도 동일) | 원장 135 I 분석 |
| aux 읽기/쓰기 횟수 | 읽기 460–461 / 쓰기 9 | 읽기 149 / 쓰기 2 | 원장 107 |
| iBoot 로그 | `Local boot, Board 0x20 (vma2ap)`, `recovery mode` 문구 0건 | 같음 | 원장 107 |
| ROM 해시 | `fd4973e42e60…5f91`, 214904 B (원장 1139행) | 모름 — 004 실행의 ROM 해시 줄 없음 | 원장 |
| GPT | ISC 500 MiB + APFS Container + APFS-Recovery(5368668160 B) 존재 | 자료 없음 | 원장 123 |
| manifest | `run_clone_origin=clone-001`, `source_state=in_progress` | 복제 출처 install-pair, source_state done/in_progress 기록 둘 (테스트 픽스처 값이며 실제 기기 값은 [N]) | 원장 123, 테스트 24행 |
| LocalPolicy/boot policy | 자료 없음 | 자료 없음 | 원장 135 I |

확인된 사실: 두 복제본은 호스트 입력이 같고 갈라지는 곳은 iBoot 단계(커널 인자 + NVRAM 쓰기)다 [V, 원장]. 003은 BaseSystem.dmg 루트로 부팅한다. 모르는 것: BaseSystem 루트가 Recovery 환경인지(원장 113: 그렇게 보이나 확정 못 함), 003이 이 경로를 고른 조건이 NVRAM(`boop-storage-non…`로 보이는 변수)인지 LocalPolicy인지 복원 중단 상태 계승인지, 004의 ROM·GPT. 003의 첫 항목 이름은 `boop-storage-non`까지만 알려져 있어 전체 이름과 값을 추정하지 않는다. 위 내용은 `tools/g7-nvram-dump.py`를 두 복제본의 실제 aux에 한 번씩 실행하면(읽기 전용, VM 부팅 없음) 확정할 수 있다 — 사용자 기기에서만 가능하므로 미실시.

## 3. 한 번의 복원에서 정상/Recovery 부팅을 고르는 설계 (#15, 문서만)

### 3.1 현재 코드가 실제로 하는 것 [V]
- `host/usb_host.c:285-303` `autoboot_fix`: Recovery 프롬프트의 USB 제어 전송으로 `getenv auto-boot` → `setenv auto-boot true` → `getenv` → `saveenv`(고정 순서, PID 0x1280–0x1283만). NVRAM을 게스트(iBoot)의 쓰기 경로로 바꾸는 방식이라 저장소 형식을 몰라도 된다. 호출 조건: `g_setenv_enabled`(`usb_host.c:277,322`).
- `G7CloneBoot.java:505`: `usbMode == USB_AUTOBOOT_FIX`는 `clone-001`에서만 허용(`direct || cloneDir == null || !"clone-001".equals(...)`이면 시작 거부). 즉 현재 auto-boot 설정은 clone-001 한정이다.
- `host/g7_nvram.h` `g7nv_preseed`(315행): 호스트가 aux에서 `3VVN` v3 저장소를 찾아 항목을 추가. 없으면 `NO valid v3 "3VVN" store ... NOTHING WRITTEN`(337행). 원장 135 I 분석: 이 게스트의 NVRAM은 `5a820200 'nvram'`이라 항상 쓰지 못한다 [V 로그 근거]. 가드(`g7nv_preseed_guarded`, 461행)는 백업·검증·clone-NNN 한정이다.
- 호스트에 정상/Recovery 선택 코드는 없다(원장 135). 복원 엔진은 항상 `FLAG_ERASE`(`host/install.c:138`)이고 RecoveryOS를 함께 설치한다(원장 114: `InstallRecoveryOS=1` 등). 복원 후 부팅 대상을 정하는 옵션은 도구에서 못 찾았다.

### 3.2 선택 후보 (우선순위)
1. 새 별도 복제본에서만 `autoboot_fix`와 같은 "게스트 자신이 쓰게 하는" 방식 — iBoot Recovery 프롬프트(USB getenv/setenv)로 변수를 바꾸고 `saveenv`. 형식 해석 불필요. 단 어떤 변수가 Recovery/정상을 가르는지 증거가 없다 [N]. 후보로 원장 107이 `recovery-boot-mode`를 언급하나 이 저장소에 근거 없음 — 변수 이름은 추측하지 않는다. 먼저 읽기 전용 `getenv` 모드(USB 모드 3, `G7CloneBoot.java:460`)로 003 쪽에서 어떤 변수가 있는지 확인하는 단계가 필요하다.
2. 호스트가 `5a820200` 형식 파티션을 직접 쓰기(`g7nv_preseed`의 CHRP 버전). 형식이 맞다는 것이 실제 이미지로 확인되기 전에는 구현하지 않는다: 쓰기에는 Adler-32 재계산, 세대 증가, 두 번째 파티션 갱신 규칙이 필요하고(crate 문서 기준, 이 게스트에서는 [N]), 틀리면 NVRAM이 버려진다. 이번에 구현하지 않은 이유: 형식이 "명확히 이해됨"에 이르지 못했다(서명·체크섬은 일치하나 섹션 크기·파티션 배치·변수명 모두 실제 데이터 없음).
3. 복원 전 단계 선택(Erase/Update, RecoveryOS 전용)은 호출 경로에 없다(원장 114) — 새 기능이므로 별도 판단.

### 3.3 안전 규칙(설계 요구)
- 새 복제본 전용: `clone-001`의 현재 제한(`G7CloneBoot.java:505`)을 복사하지 말고, 새 복제본임을 `clone_origins.txt`(출처 clone-001, 부팅 이력 없음)로 확인한 뒤에만 허용. 기존 clone-003/004와 원본은 건드리지 않는다.
- 쓰기 전 `g7nv_preseed_guarded`와 같은 백업·재독·복구 틀을 재사용(O_EXCL 백업, 쓰기 실패 시 복원, 실패하면 시작 금지).
- 단계: ① 새 복제본 생성(VM 미부팅) ② `g7-nvram-dump.py`로 기준 덤프 저장 ③ 읽기 전용 getenv 부팅으로 변수 목록 확인 ④ 한 변수만 바꾸는 시험, 변경 후 덤프 비교 ⑤ 기기 부팅으로 효과 확인(사용자 기기). 이 설계의 효과는 모두 기기 검증 전이다.

### 3.4 아직 모르는 것
- Recovery/정상을 가르는 NVRAM 변수의 이름과 값(003의 `boop-storage-non…`의 정체 포함). 003의 BaseSystem 루트가 복원 중단의 결과인지 설정의 결과인지.
- 실제 이미지에서의 파티션 배치(+0x10000 여부)·섹션 크기 바이트 순서·값 이스케이프.
- 004의 ROM 해시·GPT·LocalPolicy.

## 4. 공개 자료로 확인한 사실 (웹 조사, 2026-11-30; 추측은 [N]/[I]로 표시)

| 항목 | 확인된 내용 | 출처 | 이 프로젝트에서의 의미 |
|---|---|---|---|
| Virtualization.framework의 Recovery 부팅 | macOS 13+의 `VZMacOSVirtualMachineStartOptions.startUpFromMacOSRecovery`가 정식 방법이라고 Apple 엔지니어가 답함. NVRAM 변수·iBoot 동작은 언급 없음 | https://developer.apple.com/forums/thread/709453 | 호스트(VZ) API 플래그이며 어떤 NVRAM 변수로 구현되는지는 [N]. Henge는 VZ가 아니라 자체 호스트라 같은 플래그가 없다 |
| Apple silicon 부팅 모드 | boot mode ID: 0 macOS, 1 1TR(one true recoveryOS), 2 일반 recoveryOS, 3 kcOS, 4 restoreOS. Stage 1이 NVRAM `boot-volume`(형식 `<GPT 파티션 타입 UUID>:<GPT 파티션 UUID>:<볼륨 그룹 UUID>`)으로 부팅 대상을 고름. `update-volume`/`upgrade-boot-volume`도 있는 것으로 보임 | https://asahilinux.org/docs/fw/boot/ | 이 문서는 `auto-boot`, `boot-command`, `recovery-boot-mode`를 다루지 않는다. 모드가 어떻게 고르는지 설명 없음 |
| Apple silicon NVRAM 변수 | `auto-boot`("자동 부팅 여부, 바꾸면 일부 모델에서 부팅 실패 가능"), `boot-volume`, `boot-breadcrumbs`, `boot-picker-bringup-reason`, `upgrade-boot-volume`, `bootdelay`, `boot-note`. `recovery-boot-mode`는 목록에 없음. `boot-args`는 M1에서 효과 없다는 저자 언급 | https://eclecticlight.co/2024/07/30/nvram-in-apple-silicon-macs/ | `auto-boot`는 이 저장소 코드(`usb_host.c` autoboot_fix)가 이미 쓰는 변수와 일치 |
| `recovery-boot-mode=unused` | Mojave에서 재부팅 시 Recovery로 가게 한다는 글, Monterey+OpenCore에서 `(iokit/common) not permitted` 오류, Big Sur 이후 안 된다는 글 | https://talk.tidbits.com/t/how-to-reboot-to-recovery-from-the-command-line/10943 , https://forums.macrumors.com/threads/error-setting-variable-recovery-boot-mode-iokit-common-not-permitted.2331175 | Intel 시기 macOS 글뿐. Apple silicon/vmapple 게스트에서 동작한다는 증거 없음 -> 연결하지 않음 |
| 사용자 방식의 Recovery 진입 | 전원 길게 누르기(Startup Options), 연속 두 번 누르기(Fallback Recovery) 등 하드웨어 동작. NVRAM 변수 언급 없음 | https://eclecticlight.co/2022/06/29/startup-and-recovery-modes-on-m1-and-m2-macs/ | 가상 머신에는 전원 버튼 제스처가 없다 |
| 보관 로그의 003 | 커널 인자 `rp0=file:///.../arm64eBaseSystem.dmg`(196 B)로 부팅, 004/001은 빈 인자 | 원장 113/135 I, `G7CloneHistoryTest` | 003은 게스트(iBoot)가 만든 인자이고 호스트 입력은 같았다. 호스트가 이 인자를 직접 줄 수 있다는 증거 없음 [N] |

미확인으로 남은 것(조사로도 못 찾음): vmapple/Henge 게스트에서 iBoot가 BaseSystem(Recovery) 경로를 고르는 조건, `boot-command`와 `recovery-boot-mode`의 Apple silicon 동작, QEMU `apple-silicon` 포크 등에서 Recovery 선택을 NVRAM으로 구현했는지(이번 조사에서 근거 문서를 찾지 못함). 따라서 Recovery/자동 선택은 코드에서 `미확정`으로 비활성이다.

## 5. 구현된 것 (호스트 시험 완료, 기기 검증 전)

- 부팅 모드 선택 구조: `G7BootMode`(일반 / Recovery / 자동). 시작 대화상자에 "부팅 모드" 목록과 상태 문구 추가. 확인된 것은 `일반`뿐이고 나머지는 "미확정 - 사용 불가"로 표시, 선택하고 시작하면 어떤 프로세스도 시작하기 전에 이유와 함께 거부한다. 러너에는 `--boot-mode normal`이 전달되고(`ui_runner_vm_clone`), 러너도 `recovery`/`auto`를 "미확정"으로 거부한다(종료 코드 2). 확인된 변수가 생기면 `G7BootMode.CONFIRMED`와 쓰기 한 곳만 추가하면 된다. 그때를 위해 `refuse()`는 이미 새 복제본(출처 기록 있음, 부팅 로그 없음)·원본 직접 부팅 금지를 요구한다(시험은 가상의 확인 표로 검증). 쓰기 동의 체크는 기존 "복제본 디스크·AUX 쓰기 동의"를 그대로 쓴다.
- NVRAM 쓰기(복사본 전용): `tools/g7-nvram-edit.py`(Python)와 `G7NvramWrite`(Java). 규칙: 활성 파티션만 해석, 섹션 크기·헤더 유지, 바뀌지 않은 항목은 원래 바이트 그대로, 세대 +1, Adler-32 재계산, 다른 유효 파티션이 있으면 그쪽에 쓰고(뱅크 전환) 없으면 제자리, 값 이스케이프(0x00/0xFF 반복), 섹션에 안 들어가면 거부. 원본 이미지는 열기만 하고(O_EXCL/CREATE_NEW 새 파일에만 쓴다) 이미 있는 파일에는 쓰는 진입점이 없다. 뱅크 전환·세대 규칙은 공개 crate 기준 [I]이며 실제 이미지로 확인된 바 없다. 앱 코드는 `G7NvramWrite`를 호출하지 않는다(소스 검사로 강제).
- 비교 보고서 보강: `G7BootEnvCompare` 보고서에 "[Recovery 선택 후보]" 단락 추가 — 두 복제본의 활성 NVRAM에서 값이 다르거나 한쪽에만 있는 변수 목록, 공개 자료에 이름이 있는 변수에는 "의미 미확인" 태그(`G7NvramNameHints`). NVRAM 차이가 없으면 "다른 곳(커널 인자, 디스크, LocalPolicy)일 수 있음(미확인)"이라고 적는다. 기존 보고서에는 차이 목록은 있었으나 후보 요약은 없었다.

## 6. 기기 시험 절차 (사용자 기기, 아직 하지 않음)

1. (읽기 전용, VM 부팅 없음) 앱의 "복제본 부팅 환경 비교"로 clone-003 대 clone-004 보고서를 저장하고 "[Recovery 선택 후보]" 단락을 확인한다. 형식이 "미확인"이면 `adb exec-out run-as <패키지> dd ... skip=641 count=64`로 영역을 뽑아 `tools/g7-nvram-dump.py --raw`로 본다(3.1 참조). 확인할 것: 파티션 헤더 `5a820200`, 파티션 두 개 여부(+0x10000), 섹션 크기 바이트 순서, 003의 `boop-storage-non…` 전체 이름과 값.
2. 후보 변수가 나오면 새 복제본을 하나 만든다(부팅하지 않음). 그 복제본의 aux 영역 덤프를 기준으로 저장한다.
3. 호스트에서 003과 같은 값으로 바꾼 사본을 `g7-nvram-edit.py`로 만들고(원본 복제본 파일은 건드리지 않음), 그 사본을 새 복제본 폴더에 넣어 부팅하는 단계는 변수 확정 후 별도 판단이다. 이 빌드에서는 앱이 쓰기를 하지 않는다.
4. 대화상자에서 "Recovery 부팅"을 골라 시작하면 "확인된 변수·옵션이 없어 시작하지 않았습니다"가 나오고 아무것도 시작되지 않는 것을 확인한다(거부 동작 확인).

## 7. 독립 출처 분석 (#15 P0, 원장 202) — 구현 후보와 장애물

조사 결과 vma2 게스트의 Recovery 선택자를 확정한 공개 자료는 **없다**. 아래는 후보이며 모두 미검증이다.

| # | 후보 | 근거(출처·한계) | 구현 방식(새 복제본 전용) | 필요한 증거 |
|---|---|---|---|---|
| A | NVRAM `boot-command` / `one-time-boot-command` 값 | 복원 로그 체크포인트 `set_one_time_boot_command`, `set_boot_command`, `cleanup_boot_command`(원장 199)는 복원기가 이 단계를 쓴다는 사실뿐, 값은 로그에 없음. vma2 iBoot 로그에는 "aborting autoboot due to remote boot/tethered restore" 후 명령 프롬프트가 보임(원장 176 이후 자료). orchard-ios의 `recover`/`0x65` 주장은 미검증 | 값 확인 후 `G7NvramWrite`(복사본 전용)로 한 변수만 변경 | 001·003·004 `val=` 출력, 복원 직후 새 복제본 before/after |
| B | iBoot 프롬프트 + USB getenv/setenv/saveenv (`autoboot_fix`, usb_host.c) | 이미 코드에 있음(clone-001 한정). 게스트가 형식을 알아서 쓰므로 `3VVN`/CHRP 형식 불일치 문제가 없음 | 새 복제본에서 읽기(getenv) 먼저, 쓰기는 한 변수씩 | 프롬프트가 일반 부팅에서 도달 가능한지 기기 시험 |
| C | 부팅 실패 후 Startup Disk(부팅 선택기) 경유 | UTM issue 3904의 우회법: 부팅 불가 디스크를 첫 순서로 두고 재시작→강제 종료→원래 순서로 재시작→인증 취소→"Startup Disk"→종료하면 Recovery 도구에 도달. NVRAM·boot-args·시작 옵션 언급 없음, 작성자도 이유 미설명(macOS 12, Virtualization.framework) | 호스트 구현 없음(게스트 상태 의존). 003의 rootvp 패닉 후 상태와 연관 여부는 가설 | 003 export와 정상 복제본 비교 |
| D | Virtualization.framework `startUpFromMacOSRecovery` | 존재는 Apple 포럼 등에서 확인, 내부 방식 공개 자료 없음. QEMU vmapple 쪽 구현 근거도 못 찾음 | 불가(비공개) | 없음 — 역공학 필요, 현재 범위 밖 |
| E | 가상 전원 버튼/부팅 모드 하드웨어 신호 | Apple 문서의 Recovery 진입은 전원 버튼 길게/두 번 누르기(실기). vma2 가상 하드웨어에 해당 신호가 있다는 근거 없음 | 불가(근거 없음) | PVG/AppleVirtIO 쪽 신호 탐색(별도) |
| F | Preboot/LocalPolicy/`boot-volume` 대상 변경 | Asahi 문서: boot-volume이 부팅 볼륨을 고르고 boot mode ID(0 macOS, 1 1TR, 2 recoveryOS …)가 있으나 vma2 적용 미확인 | A와 같은 쓰기 경로 + 정책 해시 문제 가능 | export의 boot-volume 값과 Recovery 볼륨 UUID 대조 |
| G | Intel식 `recovery-boot-mode=unused` | Intel/EFI 시기 글만. Big Sur+ 이후 불가 보고도 있음 | 연결하지 않음 | — |

`G7BootModePlan`과의 비교: 계획의 Recovery 단계(오프라인 실험용)는 A·F와 같은 변수군을 가정하며, 실제 확인된 것은 없다. G7BootMode는 normal만 유지한다.

남은 기술 장애물: (1) 이 게스트의 NVRAM이 CHRP `nvram` 형식이라 `g7nv_preseed`(`3VVN`)가 안 맞음 — 쓰기는 `G7NvramWrite`/게스트 경유만 가능, 실제 이미지로 미검증; (2) 값은 기기 export 전에는 알 수 없음; (3) 003의 복제본 출처가 in_progress라 비교 기준이 불확실; (4) 쓰기 후 복구는 새 복제본 폐기로만 보장; (5) D·E는 근거 없음.

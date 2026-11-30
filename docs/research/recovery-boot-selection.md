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

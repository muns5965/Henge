# 정상 / Recovery 부팅 선택: 증거 정리와 안전한 다음 단계 (에이전트 E2, 항목 10 / #13 #14 #15)

표기: [PROVEN] 파일·줄을 직접 인용할 수 있음, [INFERRED] 증거에서 추정, [UNKNOWN] 모름. VM 부팅·기기 접근 없음. 보관 로그(`/mnt/user-data/uploads/*g7_cboot_*.txt` 35개 중 `g7-nvram:` 줄이 있는 것)와 저장소만 사용했다. 내보내기 zip 13개를 `unzip -l`로 확인했으나 NVRAM·aux 덤프 파일은 없다(코드는 실행하지 않음). 앞선 문서 `recovery-boot-selection.md`는 건드리지 않고, 이 문서가 새 증거로 그 문서의 불확실했던 부분 일부를 고친다(4절).

## 0. 결론

Recovery를 고르는 메커니즘(변수 이름·값)은 **증명되지 않았다**. 따라서 Recovery/자동 부팅은 켜지 않았다(`G7BootMode.CONFIRMED`는 그대로 `{true,false,false}`). 대신 다음 기기 로그 한 번으로 결정할 수 있게 하는 읽기 전용 수단을 만들었다: 기본 꺼짐 `--nvram-capture`(NVRAM 변수 이름·길이 기록)와 `g7-nvram-edit.py --plan`(복사본에 쓸 내용 보고서). 둘 다 어떤 부팅 설정도 바꾸지 않는다.

## 1. PROVEN (로그 인용)

1. **aux NVRAM은 CHRP `nvram` 형식, 은행 2개.** 로그 줄 `g7-nvram: n=454 t=97823ms W aux_off=0xa00000 len=32768 rc=0 head32=5a8202006e7672616d00000000000000aac9fb2c11000000...`(`b5cb47df-g7_cboot_1795954472564.txt`, clone-004 첫 부팅): 바이트 0 = 0x5a, 1 = 체크섬 0x82, 2-3 = `0200`, 4-15 = `nvram`, 16-19 = `aac9fb2c`, 20-23 = `11000000`(리틀엔디언 11 = 세대 0x11). 같은 로그의 앞선 쓰기 `n=139 ... W aux_off=0xa80000 len=32768 ... head32=5a8202006e7672616d000000000000002ad9626910000000...`는 세대 0x10이다. 즉 이 게스트의 NVRAM 은행은 `0xa00000`과 `0xa80000`(512 KiB 간격)이고, 쓸 때마다 세대가 오르며 은행을 번갈아 쓴다(세대 0x10 → 0x11이 다른 은행). 앞 문서의 "+0x10000 간격" 추정은 틀렸다.
2. **system 섹션은 은행 시작 + 0x60000, 헤더 `70380020 'system'`.** `W aux_off=0xa60000 len=32768 rc=0 head32=7038002073797374656d0000000000006175746f2d626f6f743d747275650062`(같은 파일 n=460) 와 `W aux_off=0xae0000 ... 같은 head32`: `70 38 00 20` + `system`, 그 뒤 첫 항목 바이트 `61 75 74 6f 2d 62 6f 6f 74 3d 74 72 75 65 00 62` = 문자열 `auto-boot=true` + NUL + `b`. 헤더 체크섬 0x38은 CHRP 합 규칙과 일치(시험 `tests/test_g7_nvram.c`가 이 실제 바이트로 확인). 크기 필드를 리틀엔디언으로 읽으면 0x2000단위 x 16 B = 128 KiB = 0xa60000부터 은행 끝(0xa80000)까지 정확히 맞는다 [PROVEN 형상 + 산술; "크기가 LE"라는 해석은 이 일치로 뒷받침되는 [INFERRED]].
3. **clone-003 계열과 001/004 계열의 system 섹션 첫 항목이 다르다.** `head32=7038002073797374656d000000000000626f6f702d73746f726167652d6e6f6e` = 첫 항목 글자 `boop-storage-non`(뒤 잘림)은 clone-003(`cmdline_len=196`)인 `7ad1f707-…1795925723032`, `a762814e-…1795845677474`, `f63244c2-…1795916675996` 세 로그에서만 나온다. `auto-boot=true\0b…`는 clone-001·clone-004(`cmdline_len=0`)인 `13416a2e`, `79651b66`, `b5cb47df`, `cce5d9e5`, `612bb32d`, `9cee645c`에서만 나온다(로그별 grep). 이름 글자는 로그 그대로이며 추측으로 고치지 않는다.
4. **세대 수는 clone-003이 훨씬 높고 부팅마다 +2.** clone-003 로그의 `W aux_off=0xa00000` 헤더 세대: 0x45, 0x47, 0x49, 0x4b, 0x51, 0x53, 0x55, 0x57, 0x59, 0x5b, 0x5d, 0x5f, 0x61, 0x63(보관된 로그 순; 중간 값은 로그 없음). clone-001: 0x11, 0x13, 0x15, 0x17, 0x19, 0x1b, 0x1d. clone-004 첫 부팅 0x10 → 0x11. 즉 003의 aux 이력은 001의 단순 복사 상태가 아니다.
5. **NVRAM 쓰기 자체는 003만의 특징이 아니다.** clone-001 로그(`cmdline_len=0`)에도 `W aux_off=0xa00000`가 있다(위 세대 목록). 반면 clone-004의 이후 부팅(`be7bd83e-…1795955018766`, 요약 `aux_reads=149 aux_writes=2`)에는 NVRAM 쓰기가 없다. 앞 문서의 "003은 쓰기가 한 번 더"를 "NVRAM 쓰기가 있으면 Recovery 경로"로 읽으면 안 된다.
6. **커널 인자.** `g7-boot-fb: boot_args tail ... deviceTreeLength=556016 cmdline_len=196 ... cmdline=" rp0=file:///3D3287DE-…/boot/E019807B…/usr/standalone/firmware/arm64eBaseSystem.dmg"`(003, `0c343ac8-…1795969353071`) 대 `deviceTreeLength=557200 cmdline_len=0 cmdline=""`(004). 호스트 입력은 같다(원장 113). 장치 트리 크기도 다르다(1184 B).
7. **iBoot 직렬 로그는 해시 형태라 의미를 못 읽는다.** 두 로그의 `BUILD_TAG: iBoot-11881.140.96`와 `Local boot, Board 0x20 (vma2ap)`는 동일하고, 줄은 `99180f7bfe1a22b:804` 같은 `<해시>:<길이>` 형태다. 003에는 `b4edc794469:704`, `f7bfe1a22b:804`가 더 있고 004에는 `d48c592ce4f38c:4988`, `e62f453327738a:264`가 더 있다(두 로그 차이). 해시의 의미는 알 수 없다.
8. **호스트는 부팅 선택 코드가 없다.** `host/`에서 `recovery`·`boot-policy`·`boot-args`·`boot-command` 검색 결과: `host/g7_nvram.h`의 관측용 이름표와 `host/usb_host.c`의 `autoboot_fix`(auto-boot만)뿐. `host/g7_nvram.h`의 `g7nv_system_names`(공개 xnu `gNVRAMSystemList` 복사본, [I])에는 `base-system-path`, `root-live-fs`, `boot-image`가 있으나 이 이미지에서 설정돼 있다는 증거는 없다.

## 2. INFERRED

- 003의 `rp0=...arm64eBaseSystem.dmg`는 iBoot가 만든 인자이고(호스트가 만들지 않음), 003 aux의 NVRAM system 섹션 내용(1.3의 첫 항목 차이)과 같은 쪽에서 갈라졌다. 즉 선택 정보는 **aux 안(NVRAM 또는 LocalPolicy 등 aux의 다른 영역)**에 있을 가능성이 높다. NVRAM이라고 단정할 근거는 없다.
- 003의 system 섹션은 한 번 다시 만들어진 흔적(첫 항목이 `auto-boot`가 아님)이다. 복원 중단 이력이 계승되었을 가능성(원장 119: manifest `source_state=in_progress`)과 설정의 결과일 가능성을 로그만으로 가르지 못한다.
- 공개 자료(`recovery-boot-selection.md` 4절): `recovery-boot-mode`는 Intel 시기 변수다. Apple silicon의 부팅 모드는 boot-policy/LocalPolicy와 `boot-volume` 계열로 정해진다는 서술은 있으나 이 게스트에서의 동작은 근거 없음.

## 3. UNKNOWN

- Recovery(BaseSystem 루트)를 고르게 하는 변수의 이름·값, 또는 그것이 NVRAM이 아닌 곳(LocalPolicy, ECID 묶인 boot-policy)인지.
- 003 system 섹션의 전체 변수 목록과 값(로그는 head32만 남겼다).
- common 섹션의 크기·시작(0xa00020부터라고 가정하면 은행 0x60000 앞까지 약 384 KiB이나 헤더 바이트가 로그에 없다).
- 004 이후 부팅의 NVRAM이 쓰이지 않는 이유, 003이 `rp0`를 얻는 조건, ROM 해시/GPT(004).

## 4. 앞 문서(recovery-boot-selection.md)에서 고쳐지는 점

| 앞 문서 | 새 증거 |
|---|---|
| 두 번째 파티션이 +0x10000에 있는지 [N] | 은행은 +0x80000(0xa00000 / 0xa80000) |
| system 섹션 크기 바이트 순서 [N] | LE 0x2000단위 = 128 KiB가 은행 끝과 일치(추정, 4항 산술) |
| 003 첫 항목 `boop-storage-non…` 출처 원장 | 로그 3개의 head32로 직접 확인(1.3) |
| 003만 NVRAM을 더 쓴다 | 001에도 쓰기 있음, 004 이후 부팅만 없음(1.5) |
| `tools/g7-nvram-dump.py` 기본 영역 0xa00000~0xb00000 | 그대로 두 은행을 모두 덮는다(16 B 걸음으로 `nvram` 헤더 탐색) |

## 5. 구현한 것 (호스트 시험 완료, 기기 미검증)

- **`--nvram-capture`(러너, 기본 꺼짐)**: `host/g7_nvram.h`의 `g7nv_chrp_scan`. 게스트가 aux 디스크로 읽고 쓰는 요청 바이트에서 CHRP `nvram` 파티션 헤더(세대·Adler 검증)와 섹션 항목을 읽어 `g7-nvram: n=.. t=..ms chrp W|R var section=<common|system> name=<이름> len=<디코드 길이> raw=<원시 길이> fnv=<값 해시> aux_off=0x..` 줄로 남긴다. 값 글자는 `auto-boot`, `boot-volume`, `boot-args`, `boot-command`, `one-time-boot-command` 5개 이름에만 최대 32 B 출력하고 나머지는 해시만. 은행 중간에서 시작하는 요청(로그에서 보이는 0xa60000 system 섹션 단독 쓰기)은 `chrp W section-only` 줄로 처리한다. 줄 300개 한도(`G7NV_CAP_LINES`), 같은 내용은 중복 제거, 끝에 `g7-nvram: chrp-summary ... names(...)` 한 줄. 요청에 일부만 들어 있으면 `cut_off_by_request_end`를 쓰고 Adler는 `not_checked`로 적는다. 관측만 하며 요청을 바꾸지 않는다. 기존 로그 ON/OFF(`G7_NVRAM_LOG`)와 독립이라 로그를 꺼도 캡처 줄만 나온다. 한계: "R 줄 = 게스트가 읽은 바이트 안에 있던 변수"이지 "게스트가 그 변수를 요청했다"가 아니다.
- **런처**: 부팅 시작 대화상자 체크박스 "NVRAM 변수 이름·길이 캡처"(기본 꺼짐, 기억 안 함) -> `G7CloneBoot.nvramCapture` -> 명령줄 `--nvram-capture`. 부팅 모드 스피너(`G7BootMode`)는 그대로 기본 `일반 부팅`이고 Recovery/자동은 계속 거부된다. 허용 옵션 목록 3개(`check-runner-vm-clone-{safe,turnip-safe,lagfx-safe}.sh`) 갱신.
- **`tools/g7-nvram-edit.py --plan`**: 복사본에 무엇이 쓰이는지 읽기 전용 보고(`ADD/CHANGE/DELETE/same`, 변수 이름·길이, 은행 전환·세대, 섹션 사용 바이트, 달라지는 바이트 수). 값은 출력하지 않고 파일을 만들지 않는다. `--plan`과 `--out`은 둘 중 하나만 허용.
- **`G7BootEnvCompare` 보고서**: "[Recovery 선택 후보]" 단락 끝에 다음 기기 실행에서 확보할 정확한 로그 줄 안내 추가.
- **하지 않은 것**: `G7NvramWrite`를 앱에서 호출하는 것, Recovery/자동 활성화, 변수 쓰기. 소스 검사(`check-g7exec-launcher-source.sh`)가 앱의 `G7NvramWrite` 호출 금지를 계속 강제한다. Java 쪽 `--plan` 대응물은 만들지 않았다(Python 전용).

## 6. 메커니즘을 확정할 다음 기기 로그

두 복제본(clone-003과 한 번도 BaseSystem으로 간 적 없는 clone-004 또는 새 복제본)을 각각 일반 부팅 1회, `NVRAM 변수 이름·길이 캡처`를 켜고 실행한 뒤 내보낸 `g7_cboot_*.txt`에서:

1. `g7-nvram: ... chrp W partition aux_off=0xa.0000 ... generation=.. adler=ok(...)` 줄: 파티션이 통째로(512 KiB 한 번 쓰기, 003처럼) 들어오면 Adler 검증까지 된다. `adler=MISMATCH` 또는 `sections_parsed=` 가 2 미만이면 이 파서의 레이아웃 가정이 틀린 것이다(이 경우 가정을 고쳐야 하고 쓰기는 더 먼 일이 된다).
2. `chrp W var section=system name=...` 줄 전부와 `chrp-summary ... names(...)`: 003에만 있고 004에 없는 이름, 또는 003에서 `fnv`가 부팅마다 바뀌는 이름이 선택 후보다. `boop-storage-non…`의 전체 이름이 여기서 처음 나온다.
3. 같은 로그의 `g7-boot-fb: boot_args tail ... cmdline=`: rp0 유무와 짝지어 읽는다.
4. 값이 필요한 변수가 나오면 그 복제본 aux의 NVRAM 영역을 읽기 전용으로 잘라 `tools/g7-nvram-dump.py --raw`로 값을 본다(`recovery-boot-selection.md` 1절 절차). 그 다음에야 한 변수만 바꾼 **새 복제본의 복사본**으로 시험하는 판단(`g7-nvram-edit.py --plan` 먼저)이 가능하다.

이 중 1-3이 한 번 나오면 "NVRAM 변수로 정해지는가"가 가려진다: 003과 004의 변수 이름·해시가 갈리면 NVRAM 후보 확정 단계로, 갈리지 않으면 NVRAM이 아니라 LocalPolicy 등 다른 영역이다([INFERRED]; 이 판단 자체가 기기 로그를 기다린다).

## 7. 미검증

기기 실행 없음. 호스트 시험은 합성 픽스처와 실제 로그에서 옮긴 헤더 바이트(체크섬)에 한정된다. 실제 이미지의 common 섹션 배치와 값 이스케이프, `--nvram-capture` 의 기기 출력, 은행 전환 규칙은 모두 미검증이다. 이 환경에서 러너 바이너리를 만들지는 않았고(문법 검사만 함), 러너 안전 검사 스크립트의 바이너리 부분은 실행하지 못했다(허용 옵션 목록은 소스 기준으로 일치 확인).

## 8. BootModeProvider 구조와 공개 자료 대조 (에이전트 E3, 항목 10 / #13 #14 #15)

### 8.1 공개 자료로 증명된 것 / 추정 / 모름 (2026-11-30 조회)
- [PROVEN, 인용] Apple Platform Security, LocalPolicy: 1TR(paired One True recoveryOS)은 "물리 전원 버튼 단일 길게 누르기"로 시작하고, 일반 recoveryOS는 "NVRAM 또는 물리 전원 버튼 두 번 길게 누르기"로 시작할 수 있다고 쓰여 있다. NVRAM이 recoveryOS 진입 트리거가 될 수 있다는 서술은 있으나 변수 이름·값·Apple silicon VM(vma2ap)에서의 동작은 없다. https://support.apple.com/guide/security/secc745a0845/web (WebFetch 요약 기준; 문장 그대로의 원문 대조는 하지 않음)
- [PROVEN, 인용] Apple 개발자 포럼: macOS 13+ `startUpFromMacOSRecovery`(VZMacOSVirtualMachineStartOptions)가 가상 머신의 Recovery 진입 정식 방법. 구현 방식(NVRAM인지 호스트 프레임워크 내부 상태인지)은 언급 없음. https://developer.apple.com/forums/thread/709453
- [PROVEN, 인용] QEMU `vmapple` 문서는 aux 이미지(첫 0x4000 바이트 메타데이터 제거)와 AVPBooter 구동만 다루고 Recovery·NVRAM 선택은 다루지 않으며, 설치된 macOS 12 VM만 지원한다고 한다. https://www.qemu.org/docs/master/system/arm/vmapple.html
- [PROVEN] Asahi 부팅 문서: boot mode 0 macOS / 1 1TR / 2 recoveryOS / 3 kcOS / 4 restoreOS, 부팅 대상은 NVRAM `boot-volume`. https://asahilinux.org/docs/fw/boot/ ; 변수 `auto-boot`, `boot-volume` 등은 https://eclecticlight.co/2024/07/30/nvram-in-apple-silicon-macs/ . `recovery-boot-mode`는 Intel 시기 글만 있음(tidbits/macrumors 링크는 4절).
- [INFERRED] 선택은 (a) NVRAM(위 Apple 문장), (b) LocalPolicy/boot-policy, (c) 호스트 프레임워크 상태 중 하나이며, 003의 `rp0=` 인자와 NVRAM 첫 항목 차이(1절 3항)는 (a)를 가리키지만 단정할 수 없다. [UNKNOWN] 변수 이름·값.
- 따라서 Recovery 변수를 만들어내지 않았다. Recovery/자동은 계속 `CONFIRMED=false`(런처 거부)이다.

### 8.2 구현: 확인되지 않은 변수에 의존하지 않는 구조 (호스트 시험 완료, 기기 미검증)
- `G7BootModePlan`(Java, 순수 데이터) / `boot_mode_plan()`(Python `tools/g7-nvram-edit.py --boot-mode`): 모드마다 NVRAM 편집 단계 목록 또는 `UNSUPPORTED`+없는 자료 이름. `normal` = 변경 없음(CONFIRMED-NOOP), `recovery` = 없는 자료 "iBoot가 recoveryOS를 고르는 변수/LocalPolicy 필드"(`--nvram-capture` 로그 필요), `auto` = 없는 자료 "recovery 선택자 + 판단 규칙". `recovery`에 한해 `--candidate`로 공개 자료 기반 오프라인 실험 후보 3개: `intel-recovery-boot-mode`(recovery-boot-mode=unused, Intel 전용 증거), `autoboot-off`(auto-boot=false, recovery 선택이 아님), `boot-volume`(값은 `--candidate-value`, 이 복제본의 Recovery 볼륨 UUID 필요). 후보는 "EXPERIMENTAL-UNCONFIRMED"로 표시되고 어떤 효과도 주장하지 않는다. Java와 Python이 출력하는 plan 텍스트는 시험이 바이트 단위로 비교한다.
- NVRAM 편집기 연산(추가/변경/삭제, Adler-32, 세대 +1, 은행 전환, 값 이스케이프)은 E2 이전부터 `g7-nvram-edit.py`와 `G7NvramWrite`에 있었고 Python=Java 바이트 동일 시험이 있다. 이번에 추가: `--plan --diff`(정확한 바이트 범위, 구역 오프셋 + guest aux 오프셋 + old/new 16바이트 hex, 8바이트 이내 간격 병합)와 Java `G7NvramWrite.diffLines`(동일 텍스트, 교차 시험). `--out`은 O_EXCL 새 복사본에만 쓰고 `--plan`은 아무것도 만들지 않는다. clone-003/004 같은 실제 파일은 건드리지 않는다.
- 런처: `G7BootMode.refuse`의 거부 문구에 없는 자료가 붙는다(예: "없는 자료: NVRAM variable ..."). `G7BootModePlan`은 파일 쓰기와 `G7NvramWrite` 호출이 없음을 소스 검사(`check-g7exec-launcher-source.sh`)가 강제한다.
- 사용 예(오프라인, 복사본만): `python3 tools/g7-nvram-edit.py copy.img --plan --diff --boot-mode recovery --candidate intel-recovery-boot-mode`

## 9. 읽기 전용 부팅 환경 내보내기 (에이전트 E4)
두 복제본의 GPT·APFS·Preboot/Recovery·LocalPolicy·NVRAM을 한 번에 읽어 비교하는 수단을 추가했다(`--boot-env-export`, `tools/g7-bootenv-compare.py`). 6절의 로그 요구에 더해 이 내보내기가 필요한 이유와 결정 표는 `docs/research/boot-env-export.md` 3절. Recovery/자동은 여전히 미확정.


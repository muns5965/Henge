# 게스트 RAM 경로 · 게스트 내부 진단 · 캡처 프리셋 3 분석 (읽기 전용)

작성: agent L (2026-12-20). 제품·시험 코드, 빌드, CI, APK, push 변경 없음. 이 문서 하나만 추가한다.
대상 APK: henge `2544c245`, libapplegfx-vulkan `55de6f14`(CI 고정값, `.github/workflows/android-g7lagfx.yml` 62·289행). 최근 런: `20261220-004042-329`(이하 R1, 로그 `g7_cboot_1797694842329.txt` / `g7_lagfx_1797694842329.txt`, 기기 `samsung SM-S948N`, SoC `QTI SM8850`, clone-005).
소스 기준: henge는 `cw`(= `06b2804f`), lagfx는 `git show 55de6f14:<경로>`로 고정 커밋 내용을 읽었다. 앱 쪽 Java 파일은 `android/app/src/g7exec/java/dev/muns/hengeprobe/`이며, 시작 대화상자 구현 파일은 아래에서 "시작 대화상자 파일"로만 적는다.
읽지 않은 것: Reims-vGPU, apple-silicon-anyos, Hamachi, iDroid, Simbox, metal2vulkan 구현. 이 문서의 어떤 내용도 그 소스에서 가져오지 않았다.

표기: **[확인]** = 소스·로그·파일에서 직접 읽음, **[추정]** = 확인된 사실로부터의 추론이나 일반 지식(검증 안 됨), **[미확인]** = 자료에 없음.

---

## 0. 요약

1. 현재 APK(`2544c245`)에는 게스트 RAM 선택이 **이미 있다**(2048 기본 / 3072 / 4096 MiB, 복제본별로 기억, 커밋 `84cf8795`는 `2544c245`의 조상). 앱 UI를 바꿀 필요가 없다. 선택값은 `guest_ram_mb.txt` → `--ram-mb N` → `hv_vmapple_create`의 `hv_machine_add_ram`으로 이어진다. [확인]
2. **R1 기기 조건에서는 3072·4096이 앱 자체 검사에 걸려 시작되지 않을 가능성이 높다.** 검사 기준은 사용 가능 메모리 ≥ RAM + JIT 256 + 예비 1024 MiB(3072는 4352, 4096은 5376). R1 시작 시점 `MemAvailable`은 2620 MiB였다. 시험하려면 다른 앱을 닫아야 한다. [확인(기준·수치) / 추정(ActivityManager 값이 MemAvailable과 비슷하다는 점)]
3. **2048에서 이미 메모리 압박이 크다.** R1: 프로세스 rss 최고 2836 MiB(30 s 부근), 프로세스 swap 최대 1768 MiB, 시스템 `swapfree` 최저 813 MiB(`swaptotal` 12287 MiB), `majflt` 543,299(291 s). 이 기기에서 RAM을 키우면 스왑 고갈·강제 종료 위험이 커진다. [확인]
4. **R1에서 `g7-diag:` 줄의 `pswpin/pswpout/pgmajfault/psi/swaps`는 30줄 전부 `?`였다**(`/proc/vmstat`, `/proc/pressure/memory`, `/proc/swaps`를 못 읽음). 스왑 지표로 쓸 수 있는 것은 `g7-mem:`의 `swap=`·`swapfree=`·`available=`, `g7-jit:`의 `swap=`·`majflt=`, `g7-diag-thr:`의 `maj=`이다. 리뷰어가 말한 "g7-diag 메모리·스왑 줄"은 이 기기에서는 값이 비어 있다. [확인]
5. IPSW의 최소 메모리 값은 소스·문서에서 읽는 코드가 없다. [미확인] 경험적 하한은 "2048 MiB로 Language 화면까지 도달"뿐이다. [확인]
6. 시리얼 로그가 0.750 s에서 끝나는 이유: iBootStage2가 스스로 `End of iBootStage2 serial output.`을 찍고 콘솔을 닫는다. 그 뒤 커널은 `serial=` 부트 인자가 없으면 PL011에 쓰지 않는데, R1의 `cmdline_len=0`이다. 또 `g7-serial: summary` 줄은 앱의 2 MiB 로그 상한 뒤라 파일에 남지 않았다. [확인]
7. **캡처 프리셋 3에는 "셰이더·파이프라인 저장"이 필요하다(외부 검토자가 맞고 기존 OFF 안내는 틀렸다).** 이 체크가 꺼져 있으면 앱은 `LAGFX_ARM64_DUMP*` 변수를 하나도 설정하지 않는다. [확인]

---

## 1. 과제 1: 게스트 RAM 경로

### 1-a. 값이 흐르는 경로 [확인]

| 단계 | 위치 | 내용 |
|---|---|---|
| 대화상자 항목 | 시작 대화상자 파일 1132~1149행 | "게스트 RAM" 스피너. 항목은 `G7GuestRam.CHOICES`(`G7GuestRam.java` 24행) = 2048(기본) / 3072(기기 검증 전) / 4096(실험). 항목 옆 안내문(`ramNote`)이 기기 전체·사용 가능 메모리와 수락 여부를 보여 준다 |
| 자동 계산 | 없음 | 값은 사용자가 고르거나, 아무것도 안 고르면 2048이다. 기기 메모리로 값을 정하는 코드는 없고 **거부만** 한다(`G7GuestRam.refusal`, 60~71행) |
| 저장 | 시작 대화상자 파일 1314~1316행 → `G7GuestRam.save`(110행) | 시작 버튼을 누르면 선택한 복제본 이름 키로 `guest_ram_mb.txt`(`vm_ecid.txt` 옆)에 `이름=MiB`를 원자적으로 기록. 2048은 "항목 없음"으로 저장. 저장 실패 시 시작하지 않음 |
| 읽기 | `G7CloneBoot.java` 820행 `G7GuestRam.load(priv, keyFor(cloneDir, direct))` | 시작할 때마다 다시 읽는다(재시작도 같은 값). 직접 부팅은 키 `@original` |
| 거부 검사 | `G7CloneBoot.java` 821행 → `G7GuestRam.refusal` | 3072/4096만 검사(2048은 검사 안 함). 총 메모리 < 7000 / 10500 MiB, 사용 가능 < RAM + JIT + 1024 MiB(Turnip이면 +256), 메모리를 못 읽음 중 하나면 VM·로그 생성 전에 거부 |
| 명령줄 | `G7CloneBoot.java` 855행 `G7GuestRam.runnerArgs(ram)` | `--ram-mb N` (유효하지 않으면 2048). 뒤에 `--cpus --disk-vectored --jit-mb`가 이어짐(시험 `G7CloneBootTest`/`G7GuestRamTest`가 그 순서를 고정) |
| 러너 인자 | `host/ui_runner_vm_clone.c` 570행(기본 2048), 597행(`--ram-mb` 파싱) | `long ram_mb = 2048` |
| 설정 구조 | 같은 파일 702행 `hv_runner_make_config(..., ram_mb, cpus, jit_mb)` → `host/runner_vm_core.c` 150~154행 | `c->ram_mb = ram_mb` |
| 범위 검사 | `host/ui_runner_vm_clone.c` 157행 | 64~4096 MiB 밖이면 `RAM size out of range`로 거부 |
| VM 생성 | `host/vm.c` 935행 `hv_vmapple_create(..., (c->ram_mb ? c->ram_mb : 2048) << 20, ...)` | 바이트로 변환 |
| 메모리 영역 등록 | `devices/vmapple.c` 312행 `mmap(MAP_PRIVATE\|MAP_ANON)`, 318행 `hv_machine_add_ram(m, VMAPPLE_MEM, ram_size, b->ram, 0)` | 게스트 물리 0x70000000부터 한 덩어리 |
| 게스트에 알림 | `devices/vmapple.c` 330·332행 (`avp_regs_create`의 ctrr 끝 = `VMAPPLE_MEM + ram_size`, `HvCfgParams.ram_size`) | 게스트가 보는 RAM 크기가 함께 바뀜 |

주의: 과제 문구의 "hv_vm 메모리 영역"은 이 코드에서 Hypervisor.framework의 `hv_vm_map`이 아니다. 게스트 CPU는 Henge 자체 JIT이며 `hv_vm_map`은 참조 구현 `host/hvf_ref.c` 58행에만 있다(`docs/research/guest-ram-and-metal-memory-sharing.md` 0절과 같은 결론). 등록 함수는 `hv_machine_add_ram`이다. [확인]

게스트가 실제로 받은 RAM의 증거: R1 로그 `g7-boot-fb: boot_args ... memSize=0x7eb38000 ... ram_size=0x80000000`(= 2048 MiB 영역, 커널이 쓰는 메모리 약 2027 MiB), 설정 줄 `ram_mb=2048`. [확인] 3072/4096에서는 같은 줄의 `ram_size=`와 설정 줄 `ram_mb=`가 바뀌는지로 적용 여부를 로그만으로 판정할 수 있다. [추정: 아직 실행 기록 없음]

복원(DFU/restore) 단계는 이 값을 읽지 않고 항상 2048이다(대화상자 안내문, `docs/research/guest-ram-setting.md` 표). [확인]

### 1-b. UI가 RAM을 바꿀 수 있는가

[확인] 예. 현재 APK의 시작 대화상자에서 복제본마다 2048/3072/4096을 고른다. 기본값으로 되돌리기(`reset`)는 2048로 돌린다. 그러므로 "바꾸려면 필요한 최소 변경 범위"는 **없다**(변경 0).

참고용(요청 시에만 필요한 확장; diff 없이 위치만):
- 2048~4096 사이의 다른 값(예 2560, 3584) 허용: `G7GuestRam.java` 24행 `CHOICES`와 `validMb`, 대화상자 라벨 루프(시작 대화상자 파일 1133~1134행), `tests/java/G7GuestRamTest.java`. 러너는 64~4096의 임의 정수를 받는다(16 KiB 배수가 안전하다는 점은 [미확인]).
- 4096 초과: `host/ui_runner_vm_clone.c` 157행, `host/runner_vm_core.c` 176행 외 3개 러너(`ui_runner_vm_g4.c` 120행, `ui_runner_vm_installed.c` 91행, `g7_preflight.c` 277행), `G7GuestRam.RUNNER_MAX_MB`. 4096 MiB는 이미 4 GiB 경계를 넘는 배치(0x70000000 + 4 GiB = 0x170000000)이며 `guest-ram-setting.md`는 코드상 문제를 찾지 못했다고 적었다. 이 값들을 넘는 시험은 기기 근거가 없다. [미확인]
- 거부 기준 완화(예비 1024 MiB 등): `G7GuestRam.java` 33·35행 상수. 휴리스틱이며 기기에서 측정된 값이 아니다(11행 주석, `guest-ram-setting.md`).

### 1-c. IPSW 최소 메모리

- [확인] 이 저장소에서 BuildManifest를 읽는 코드(`host/restore_preflight.c` 110행 `Info/DeviceClass`, `host/tss_probe_core.c`)는 DeviceClass·Variant·RestoreBehavior·구성요소 존재만 본다. 메모리 크기 필드를 읽거나 출력하는 곳은 없다(`MinimumSystemMemory`·`memsize` 계열 문자열 검색 결과 0건).
- [미확인] BuildManifest.plist 안에 최소 메모리 필드가 있는지는 이 저장소의 어떤 문서·로그에도 없다. Apple 복원 이미지가 Virtualization.framework에 알리는 최소 메모리 값이 BuildManifest에서 오는지도 모른다.
- [추정, 외부 일반 지식, 검증 안 됨] Apple의 가상화 예제는 보통 4 GiB급 값을 쓰는 것으로 기억한다. 이 값은 Apple 프레임워크의 권고값이지 이 프로젝트의 호스트 구현이 요구하는 값이 아니다.
- [확인] `g7_preflight.c` 277행은 G7(설치 경로) 설정에 2048~4096을 요구하고, 시험 `test_g7_runner.c` 108행은 512 MiB를 "installer 최소 미달"로 거부시킨다. 2048이라는 하한은 코드 작성자의 선택이지 IPSW에서 읽은 값이 아니다.
- 따라서 IPSW 최소치는 이미지를 직접 열어 보지 않고는 확정할 수 없다. 읽기 전용으로 확인하려면, 이미 있는 `host/remote_zip.h`/`tests/bm_probe.c` 방식(HTTP Range로 BuildManifest.plist만 읽기)으로 plist 전체 키를 출력해 보는 별도 조사가 필요하다(이 작업에서는 실행하지 않았다).

### 1-d. R1에서 본 현재 메모리 사용(2048, JIT 256) [확인]

| 지표 | 값 | 줄 |
|---|---|---|
| 시작 시 `MemAvailable` | 2620 MiB | `g7-mem: t=0s` |
| 시작 시 `swapfree` / `swaptotal` | 2189 / 12287 MiB | 같은 줄 |
| rss 최고 | 2836 MiB | `peak=`(30 s 부근 rss 2447) |
| 프로세스 swap 최대 | 1768 MiB(291 s 종료 시 1533) | `g7-mem:` 30개 표본 중 최대 |
| `MemAvailable` 최저 | 1098 MiB | 같은 표본 |
| 시스템 `swapfree` 최저 | 813 MiB | 같은 표본 |
| `majflt` | 543,299 (291 s) | `g7-jit: t=291s` |
| `g7-diag:` 스왑·PSI 필드 | 30줄 모두 `?` | `/proc/vmstat` 등 읽기 실패(원인은 [추정] 앱 권한) |

게스트가 RAM을 거의 다 만지는 시점은 첫 30 s이다(`g7-mem-1s: t=1s rss=1014MiB`, `g7-mem: t=30s anon=1903MiB`).

### 1-e. 2048 vs 3072 vs 4096 비교 시험 설계 (제안, 실행하지 않음)

목적: "RAM이 늘면 Language 이후의 GPU 명령 공백·검정 화면이 달라지는가"를 본다. RAM 부족이 원인이라는 증거는 현재 없다. [미확인] 이 시험은 RAM 가설을 배제하거나 남기기 위한 것이다.

변수 통제:
- 복제본 상태가 부팅마다 바뀔 수 있으므로(macOS가 Data 볼륨에 쓴다) 같은 복제본을 반복하면 상태가 달라진다. 비교는 "같은 단계(Language 도달 → 방향키 1회)까지"로 한정한다. 복제본 복사 여부는 사용자가 정한다(이 작업은 복제본·ROM·복원 데이터를 건드리지 않는다).
- RAM만 바꾼다. 같은 프리셋, JIT 256, vCPU 2, Vulkan 드라이버, 실행 시간(예 300 s)을 고정한다.
- 각 런 전에 다른 앱을 닫고, 시작 직후 `g7-mem t=0`의 `available`·`swapfree`를 기록한다. 3072는 시작 시 `available` ≥ 4352 MiB(Turnip이면 4608)이어야 앱이 허용한다. 4096은 5376 MiB.
- 순서: 2048 → 3072 → 2048(기준선 반복, 드리프트 확인) → 4096(가장 위험, 마지막). 4096은 3072가 안전하게 끝난 뒤에만.
- 한 번에 하나: 캡처 프리셋 3 등 무거운 캡처와 RAM 변경을 같은 런에 겹치지 않는다(캡처 버퍼가 호스트 메모리를 최대 수백 MiB 쓴다. `capture` 예산 768 MiB / named 384 MiB).

측정 지표(전부 이미 로그에 있음):
| 지표 | 줄 | 판정 |
|---|---|---|
| 적용 확인 | 설정 줄 `ram_mb=`, `g7-boot-fb: ... ram_size=`/`memSize=` | 값이 의도대로 바뀜 |
| 프로세스 메모리 | `g7-mem:` `rss`/`peak`/`anon`/`swap` | 증가량 |
| 시스템 여유 | `g7-mem:` `available`/`swapfree`/`memfree`/`inactive_file` | 최저값(`swapfree` 최저 < 500 MiB면 위험 신호) |
| 첫 30 s 급증 | `g7-mem-1s:` | 스왑 폭풍 여부 |
| 페이지 폴트 | `g7-jit:` `majflt=(+n)`, `g7-diag-thr:` `maj=` | 증가율 비교 |
| 스왑·PSI 줄 | `g7-diag:` | 이 기기에서는 `?`(1-d). 값이 나오면 `pswpin/pswpout/psi_some_avg10/swaps=` 사용 |
| 게스트 부하 | `stats` 블록(WFI %, 컨텍스트 전환), `wd:` virtio-blk 읽기 | 읽기 급증이 줄면 게스트 쪽 메모리 압박 가설을 지지 |
| 증상 | `g7-gap:` `gap_ms`, `FRAME-STAMP`/`BLACKWATCH`, Language 도달 시각 | RAM별 변화 |
| 종료 | `g7-cboot-exit`/verdict, 앱 종료 정보(`G7ExitInfo`) | 강제 종료(LMK) 여부 |

중단 기준(제안): `swapfree` < 400 MiB 또는 `available` < 500 MiB가 지속, 앱이 응답하지 않음, 호스트 UI 정지. 앱 거부 메시지가 나오면 우회하지 않는다.
위험: 시스템 스왑이 이미 10 GiB 가까이 쓰이고 있어(`swapfree` 2189/12287 MiB) 3072·4096에서는 스왑 고갈로 기기 전체가 느려지거나 앱이 종료될 수 있다. [추정] 이 기기에서 4096은 성공 기대보다 위험이 크다.

---

## 2. 과제 2: 게스트 내부 진단

### 2-a. 시리얼 로그가 0.750 s에서 끝나는 이유 [확인 + 추정]

소스(`host/ui_runner_vm_clone.c` 823~828행): PL011의 `output` 콜백을 `g7serial_byte`로 바꿔, 게스트가 UART로 보낸 바이트를 줄 단위로 `g7-serial: t=+S.SSSs <text>`로 찍는다(`host/g7_serial.h`, 줄 240바이트, 20000줄 상한). 게스트에 아무것도 보내지 않는다(읽기 전용). 안내문도 "boot-args가 요청할 때만(예 `serial=3`) 게스트가 출력"이라고 적는다. [확인]

R1 로그: `g7-serial:` 줄은 +0.123 s `iBootStage1 for vma2`(BUILD_TAG `iBoot-11881.140.96`)부터 +0.525 s `iBootStage2 for vma2`를 거쳐 +0.750 s `======== End of iBootStage2 serial output. ========`에서 끝난다. 대부분은 `<해시>:<길이>` 형식 줄이다(iBoot 릴리스 빌드의 압축 로그, [추정]). [확인]

이유 해석:
1. [확인] 마지막 줄은 iBoot 자신이 찍은 종료 표시다. 부팅 콘솔 소유권이 커널로 넘어간 뒤 UART 출력은 없다.
2. [확인] R1의 `g7-boot-fb: boot_args tail ... cmdline_len=0 ... cmdline=""`(206행, t=2.0 s 근처에 읽음). 커널 명령줄이 비어 있다. 즉 `serial=`도 `-v`도 없다.
3. [추정] XNU는 `serial` 부트 인자가 있어야 시리얼 콘솔을 쓴다. 그래서 커널·launchd·WindowServer·Setup Assistant는 이 UART에 아무것도 보내지 않는다(외부 일반 지식, 이 게스트에서 검증 안 됨). `cmdline_len=0`의 오프셋 해석(boot_args 108)은 XNU rev-2 레이아웃 기준이며, Recovery 런에서 실제 `rp0=` 문자열이 그 위치에서 읽힌 적이 있어 비어 있지 않은 경우엔 맞는다(`docs/research/guest-log-access.md` 2.1절). [추정]
4. [확인] 종료 줄 `g7-serial: summary bytes=... lines=...`는 R1 로그에 **없다**. `g7_serial.h` 53행이 만드는 이 줄은 러너 종료 때(`g7serial_finish`, `ui_runner_vm_clone.c` 1052행) 찍히는데, 앱의 로그 계층은 2 MiB 상한 뒤에 `periodicLine()` 접두사 목록의 줄만 쓰고(`G7CloneBoot.java` 142~153행), 이 목록에 `g7-serial`이 없다. R1은 5350행에서 `g7-log-capped`가 걸렸다. 그러므로 "시리얼 바이트 수 요약"은 상한을 넘기는 런에서는 항상 사라진다.
5. [확인] 상한 전에 찍힌 `g7-serial:` 줄은 모두 +0.75 s 이전이라 파일에 있다. 그 뒤에 게스트가 UART로 보낸 것이 있었다면 상한 전(5349줄)에도 찍혔을 것이다. 따라서 "커널 이후 UART 출력 없음"은 R1에서 줄 단위로 확인되고, 요약 줄만 빠졌다.

### 2-b. 호스트에서 게스트 내부 로그를 읽는 방법: 이미 있는 것 / 새로 필요한 것

이미 소스에 있는 읽기 전용 관측 [확인]:

| 방법 | 위치 | 얻는 것 | 한계 |
|---|---|---|---|
| UART 로그 `g7-serial:` | `host/g7_serial.h`, 러너 823행 | 펌웨어(iBoot) 출력 | 커널은 `serial=` 없이는 침묵(2-a) |
| boot_args 읽기 `g7-boot-fb:` | `host/vm.c`(boot_args RAM 스캔), `host/g7_fbprobe.h` | 커널 명령줄 `cmdline=`, 메모리 크기, 부팅 프레임버퍼 | 값 읽기뿐. R1은 `cmdline_len=0` |
| pvpanic 커널 패닉 | `devices/vmapple.c` 27~64행 | 패닉 시 RAM에서 `panic(cpu ` 문자열을 찾아 최대 6000자 출력 | 커널 패닉만. 사용자 영역 오류 없음 |
| 화면 기록 | `--screen-history-*`, `--frame-capture-dir`, `FRAME-STAMP`, `BLACKWATCH`, 첫 boot_args 프레임 PNG | 게스트 화면(Language 등)과 시각 | 화면에 그려진 것만. `-v` 텍스트가 안 나옴(boot-args 없음) |
| 호스트 카운터 | `stats`, `wd:`, `g7-wfi:`, `g7-pc-hist:`, `g7-vtime:`, `hengevm: cpu N pc sample`, `g7-gap:`, `g7-gpu-*`, `g7-net-status:`, xHCI 입력 카운터 | 게스트가 바쁜지, 어디서 GPU 명령이 끊겼는지, 입력이 도착했는지 | "왜"는 안 보임. 커널 PC는 심볼 없음 |
| 부팅 환경 내보내기 `--boot-env-export`/`--boot-env-auto` | `host/g7_bootenv.h` | 복제본 디스크·AUX를 `O_RDONLY`로 읽어 GPT, APFS 컨테이너·볼륨 목록, NVRAM 변수 이름·길이·해시 | System/Data/User/VM 볼륨의 디렉터리·파일은 읽지 않음(헤더 주석). 복호화·압축 해제 없음. 실제 이미지 대조는 미검증(주석) |
| NVRAM 관찰 `--nvram-capture` | `host/g7_nvram.h` | AUX 읽기·쓰기에서 변수 이름 | 기본 OFF(R1은 OFF). 값은 안 읽음 |

새로 필요한 것(어느 것도 이 작업에서 만들지 않음; 읽기 전용 관찰 범위만 기술):
- **커널·launchd·WindowServer·Setup Assistant 텍스트를 UART나 화면으로 내보내기**: 부트 인자(`-v serial=3` 등)가 커널에 도달해야 한다. 앱에 "진단용 복제본"(`G7DiagClone`) 경로가 코드로 있으나, 복사본의 NVRAM에 `boot-args`를 **쓰는** 기능이다. 이 작업의 제약(읽기 전용 관찰만, 기존 clone·복원 데이터 수정 금지)에 해당하지 않으므로 제안하지 않는다. 사용자가 별도로 결정할 사안이다. 또한 iBoot가 `boot-args`를 커널에 넘기는지 자체가 이 가상 보드에서 증명되지 않았다(`guest-log-access.md` 2.3절). [미확인]
- **복제본 APFS의 Data 볼륨에서 통합 로그(`/var/db/diagnostics`)나 크래시 리포트를 호스트가 읽기**: `g7_bootenv.h`에 Data 볼륨 파일을 읽는 코드가 없고, 읽으려면 APFS 파일 B-tree·압축·암호화 해석과 `tracev3` 파서가 새로 필요하다. Data 볼륨 암호화 키가 호스트에서 얻어지는지는 알 수 없다(보통은 보안 하드웨어에 묶임). [추정] 정지한 사본에 한정하더라도 비용이 크고 성공 근거가 없다.
- **게스트가 호스트로 보내는 통로**: 가상 콘솔·vsock·공유 폴더·virtio-rng 장치가 없다(`devices/` 목록, `guest-log-access.md` 1절). 게스트에 무엇을 설치해야 하는 방식은 범위 밖이다.
- **게스트 안 도구(Recovery의 터미널 등)**: 호스트 쪽 새 코드가 아니라 사용자가 게스트 안에서 하는 조작이다. Setup Assistant 단계에는 해당 없음. [추정]
- **로그 보강(앱 로그 계층, 읽기 전용)**: `g7-serial:` 접두사를 `periodicLine()`에 추가하면 요약 줄이 상한 뒤에도 남는다(2-a-4). 이것은 제품 코드 변경이므로 이 작업에서는 하지 않고 후보로만 적는다.

---

## 3. 과제 3: 캡처 프리셋 3

### 3-a. 프리셋 3이 켜는 환경변수 [확인]

프리셋 3 = `G7CloneBoot.capturePassPreset == 3`("캡처: 작업 재정의(0x38→0x44) 뒤 명령 공백 직후 구간 (패스 8개·Swap 3회, 최대 768 MiB)", `G7CloneBoot.java` 262~266행). 환경 구성은 같은 파일 402~449행에서 한다.

바깥 조건(모두 만족해야 프리셋 3 변수가 설정됨):
1. `gpuDumpDir != null`(= 시작 대화상자의 "셰이더·파이프라인 저장" 체크). 아니면 `GPU data dump off`로 끝나고 아래 변수는 하나도 설정되지 않는다(402행).
2. `captureData && gpuExec`(= "Render Replay 캡처" 체크와 "GPU 실제 실행" 체크; `gpuExec`가 꺼져 있으면 무시됨, 417행).

조건을 만족하면 설정되는 변수:

| 변수 | 값 | 출처(`G7CloneBoot.java`) | 설명 |
|---|---|---|---|
| `LAGFX_ARM64_DUMP` | `1` | 408행 | 덤프 기능 켬(없으면 lagfx가 캡처를 하지 않음: `arm64_dump.c` 40~43행, `arm64_capture.c` 27~30행 `capture_enabled`가 `DUMP`와 `DUMP_DATA` 둘 다 요구) |
| `LAGFX_ARM64_DUMP_DIR` | `<files>/g7_gpudump/run-<id>` | 409행 | 저장 폴더(런마다 새 폴더) |
| `LAGFX_ARM64_DUMP_DATA` | `1` | 417행 | Render Replay 캡처 |
| `LAGFX_RES_HISTORY`, `LAGFX_RES_HISTORY_WATCH_SIG`, `G7_MARGIN_PROBE`, `LAGFX_ARM64_DUMP_PASS` | `1`, `97:800x600,44:800x600`, `1`, `p36,p48,p53` | 419행 | Render Replay 체크가 켜지면 항상 붙는 진단. 프리셋 3에서는 `LAGFX_ARM64_DUMP_PASS`의 p36/p48/p53이 **효과가 없다**(아래) |
| `LAGFX_ARM64_DUMP_COMPOSITE` | `--mode` 값 | 423행 | 기본 1920x1080이면 설정 안 됨 |
| **`LAGFX_ARM64_DUMP_DATA_ON_GAP`** | **`1`** | 436행 | gap 캡처 모드 |
| `LAGFX_ARM64_DUMP_PASS_BYTES` | `402653184`(384 MiB) | 436행 | named 패스 예산 |
| `LAGFX_ARM64_DUMP_DATA_MAX_TOTAL` | `805306368`(768 MiB) | 437행 | 총 한도 |
| `LAGFX_ARM64_DUMP_DATA_MAX_EXEC` | 256 MiB | 437행 | exec당 |
| `LAGFX_ARM64_DUMP_SMALL_RESERVE` | 64 MiB | 437행 | |
| `LAGFX_ARM64_DUMP_EXEC_KEY_RESERVE` | 32 MiB | 437행 | |
| `LAGFX_CAPTURE_ASYNC*` | (비동기 체크를 켰을 때만) | 425~429행 | 기본 OFF. 켜면 exec당 큐 384 MiB, 큐 768 MiB |

설정되지 않는 것: `LAGFX_ARM64_DUMP_DATA_PASSES`(1·2번 프리셋용), `..._DATA_DRAWS`(draw 시작 선택, 프리셋 3에서는 무시되고 로그에 `capture_draw_from IGNORED`), `LAGFX_GAPDIAG*`·`LAGFX_GAPCAP_GAP_MS`(앱이 건드리지 않음 → 라이브러리 기본 사용). 환경 정리(328행)는 이전 값이 남지 않게 지운다.

라이브러리 쪽 동작(`55de6f14`) [확인]:
- 무장 조건(`src/protocol/gap_diag.c` 110~118행): 명령 공백이 `LAGFX_GAPCAP_GAP_MS`(기본 = 공백 임계값 `LAGFX_GAP_DEFAULT_MS` 20000 ms, `gap_diag.h` 28행) 이상이고, 공백 직전 마지막 명령이 op 0x44이며 op 0x38이 그보다 10 s 이내이고, 이번 런에서 무장 횟수가 2회 미만(`LAGFX_GAPCAP_MAX_EVENTS` 2). 무장되면 `g7-gap-capture: ARMED event=n/2 ...`가 찍힌다. 아니면 `not armed ... ctx=0|1`.
- 무장 후 첫 패스부터 패스 8개(`LAGFX_GAPCAP_PASSES`) 또는 swap 3회(`LAGFX_GAPCAP_SWAPS`)까지만 캡처하고 `g7-gap-capture: CLOSED after 3 swaps, N passes taken`을 찍는다.
- 이 모드에서는 gap 창 밖의 모든 패스를 캡처하지 않는다(`arm64_capture.c` 859~864행 `on_gap_mode` 분기가 named 패스 선택·합성·포커스 분기보다 앞서 `return false`). **프리셋 3은 이전 구간(p36/p48/p53 등)을 대체하며 추가하지 않는다.** 끝 합성 덤프(`DUMP_FINAL`)만 앞 단계(`fin_decide`)에서 별도로 동작한다. [확인]
- R1에서는 프리셋이 꺼져 있었다(`g7-gpu-options`에 `capture_on_gap` 없음, `render_replay=ON`만). 그 런의 lagfx 로그에는 `g7-gap-capture: ARMED event=1/2 gap_ms=30211 ... op 0x38 0 ms before the gap`과 `CLOSED after 3 swaps, 0 passes taken`이 있다(50049·50317행). 무장은 됐고 패스 선택이 꺼져 있어 0이다(`input-log-cap-and-gap-capture-analysis.md`와 일치). [확인]

### 3-b. "셰이더·파이프라인 저장"이 프리셋 3에 필요한가

판정: **필요하다. 외부 검토자(ON)가 맞고 기존 우리 안내(OFF)는 틀렸다.** [확인]

근거:
1. `G7CloneBoot.java` 401~402행: `dd = gpuDumpDir; if (dd == null) note.append("GPU data dump off"); else { ... }`. 프리셋 3 변수(`DUMP_DATA_ON_GAP` 등)와 `LAGFX_ARM64_DUMP`, `LAGFX_ARM64_DUMP_DIR`는 전부 `else` 안에서만 설정된다.
2. `gpuDumpDir`는 `gd.isChecked()`일 때만 만들어진다(시작 대화상자 파일 1347행).
3. 라이브러리도 `LAGFX_ARM64_DUMP=1`과 `LAGFX_ARM64_DUMP_DATA=1`이 둘 다 있어야 캡처한다(`arm64_capture.c` 27~30행).
4. 대화상자 자체 문구도 같다: Render Replay 체크가 "GPU 실제 실행과 셰이더·파이프라인 저장도 켜야 합니다"를 표시한다(1280행). 체크가 모자라면 로그에 `render_replay=REQUESTED BUT NOT ACTIVE`가 남는다(449행).
5. R1은 이 체크를 켠 런이었다(`GPU data dump ON, folder ... run-20261220-004042-329`).

부작용: "셰이더·파이프라인 저장"은 셰이더·파이프라인 데이터도 저장하므로 저장 용량과 약간의 시간이 든다. 프리셋 3의 데이터 예산(총 768 MiB, named 384 MiB)은 별도다. [추정: 저장 시간 영향은 이 작업에서 측정하지 않음]

### 3-c. 첫 draw 정점 버퍼가 저장되는 조건과 로그 [확인]

저장 조건(lagfx `arm64_capture.c`):
1. 패스가 창 안에 있어 named로 선택됨(`wanted_focus_impl`의 on-gap 분기 = `take_pass`가 true). 창 밖 패스는 캡처되지 않는다.
2. 패스에 기록된 draw가 1개 이상이다(`pass_close`: `if (!q->ndraw) return`).
3. draw에 정점 버퍼 객체가 있어 스냅샷이 잡힌다(`d->vb_snap = use_obj(c, d->in.vb, M_BUF, ...)`, 1162행).
4. 스냅샷 크기 `want = min(길이 − 오프셋, max_obj 32 MiB)`가 named 예산 안이다(`snap_take` 993행: `C.named_snap + want <= named_bytes_max()`, 프리셋 3의 384 MiB). 예산이 남아 있으면 exec당 한도(256 MiB)를 넘어도 named는 허용된다(994~998행 `nx`).
5. 파일 쓰기(`put_blob`) 시 `C.named_bytes + bytes <= named_bytes_max()`이고 쓰기 성공(`write_unique`). 같은 내용은 한 번만 쓰고 같은 blob id를 쓴다(dedup). 조건이 안 맞으면 blob 0(= 저장 안 됨, `index.txt`의 `cap_buf ... blob=0`).
6. 버퍼가 32 MiB를 넘으면 앞부분만 저장된다(`drop_obj` 증가, 라이브러리 `cap_buf`의 `len` < `length`).
7. 비동기 쓰기를 켜면 기록이 늦어지고 큐가 차면 그 exec의 캡처가 버려질 수 있다(`LAGFX_CAPTURE_ASYNC`; 기본 OFF에서는 동기).

로그 출력 시점과 위치:
- `g7-pass-focus: run=... exec= pass= predicted= process_pass= draws= att_slot= ref= gen= vkfmt= WxH pre_blob= post_blob= vtx_buf_blobs=ok/total buffer_bind_blobs=ok/total named_bytes= named_draws=`(`arm64_capture.c` 1393~1395행)는 named 패스의 exec가 파일로 쓰여질 때(캡처 쓰기 단계, 동기 모드에서는 그 exec 직후) **어태치먼트 한 개당 한 줄** 나온다. 그러므로 첫 gap 패스는 보통 gap이 끝나고 첫 패스(R1의 exec 766)가 쓰여질 때 나온다. [확인(소스) / 추정(정확한 지연 시간)]
  - `pre_blob`/`post_blob`: 어태치먼트의 draw 전·후 이미지 blob id. 0이면 저장 안 됨(`post_blob=0`은 R1의 p36에서 이미 관찰: 한 패스에서 후 이미지가 없었음).
  - `vtx_buf_blobs=ok/total`: 이 패스의 draw들 중 정점 버퍼 스냅샷이 있는 개수(total)와 그중 blob이 실제 쓰인 개수(ok). 첫 draw의 정점 버퍼가 저장됐는지는 `ok == total`이고 total ≥ 1이면 확인되며, 어느 draw의 것인지는 `index.txt`의 `cap_draw`/`cap_buf` 줄로 이어 본다.
  - `buffer_bind_blobs=ok/total`: 정점 버퍼·일반 버퍼 바인딩의 같은 비율.
  - `named_bytes`: named 예산 누적 사용량(384 MiB 한도와 비교).
  - 같은 패스를 `g7-pass-focus-mismatch`가 비교한다(예측 id와 실제 id가 다르면 경고).
- `g7-gap-capture: ARMED / CLOSED after 3 swaps, N passes taken`, `g7-gap:`, `g7-gap-swap:`: gap 진단 줄. R1에서 `ARMED`·`CLOSED`는 lagfx 로그(`g7_lagfx_*.txt`)에 있었고, `g7-gap:`은 VM 로그(`g7_cboot_*.txt`)와 lagfx 로그 둘 다에 있었다.
- `g7-pass-focus*`, `cap_*` 줄은 lagfx 로그와 `g7_gpudump/run-<id>/index.txt`, `cap_*.bin`에 있다. VM 로그(`g7_cboot`)의 `periodicLine()` 목록에는 `g7-pass-focus`가 없으니 VM 로그 상한 뒤에는 거기에 나타나지 않는다. lagfx 로그는 별도 파일이며 R1에서 5 MB까지 있었다. [확인]
- 정점 값(색 등)은 `cap_buf`가 가리키는 `cap_<hash>.bin`을 별도로 디코드해야 안다. 로그 줄은 저장 여부와 크기만 알려 준다.

주의: `N passes taken`이 0이면 창 안 패스가 없거나(앱 선택 누락) 선택됐지만 draw가 없다는 뜻이고, 프리셋 3을 고르지 않으면 `take_pass`를 부르는 곳이 없어 구조적으로 0이다.

### 3-d. 사용자가 시작 대화상자에서 누를 순서 (한국어, 간결)

1. 복제본을 고른다. 게스트 RAM은 **2048(기본) 그대로** 둔다(원인 변수를 하나로 유지).
2. "GPU 실제 실행"이 켜져 있는지 확인한다(기본 켜짐).
3. "개발자 고급 모드"를 켜고 "GPU 고급" 그룹을 연다.
4. **"셰이더·파이프라인 저장"을 켠다.**
5. **"Render Replay 캡처"를 켠다.** 아래에 "현재: 켜짐 - draw별 버퍼·텍스처·어태치먼트 저장…"이 보이면 적용 조건이 맞은 것이다("적용되지 않음"이면 3·4번이 빠진 것).
6. 같은 그룹의 캡처 스피너에서 **"캡처: 작업 재정의(0x38→0x44) 뒤 명령 공백 직후 구간 (패스 8개·Swap 3회, 최대 768 MiB)"**를 고른다(네 번째 항목, 기억되지 않으므로 시작할 때마다 다시 고른다). "캡처 구간(draw부터)"은 무시되므로 기본(처음부터) 그대로 둔다. "캡처 비동기 기록"은 끈 채로 둔다.
7. 동의 체크 후 "부팅 시작". 시작 직후 VM 로그 머리말 `g7-gpu-options`에 `capture_on_gap=ON (LAGFX_ARM64_DUMP_DATA_ON_GAP=1 ...)`이 있어야 한다(없으면 중단하고 다시 설정).
8. Language 화면에서 지난 시험과 같은 순서로 진행해 공백을 재현한다(공백 20 s 이상, 직전 명령 0x44). 공백이 끝난 뒤 첫 몇 초에 캡처가 일어난다.
9. 시험 후 확인할 줄: lagfx 로그의 `g7-gap-capture: ARMED` → `CLOSED after 3 swaps, N passes taken`(N ≥ 1), `g7-pass-focus:`의 `vtx_buf_blobs`·`pre_blob`.

---

## 4. 확인/추정/미확인 요약

| 항목 | 상태 |
|---|---|
| 앱 UI가 RAM(2048/3072/4096)을 복제본별로 바꿈, `--ram-mb`로 전달 | 확인 |
| 값이 `hv_machine_add_ram`(게스트 물리 0x70000000)으로 등록 | 확인 |
| 3072/4096이 실제로 부팅·설치되는지, 그 때 앱이 살아 있는지 | 미확인(기기 시험 없음) |
| R1 조건(시작 `MemAvailable` 2620 MiB)에서 3072가 앱 검사에 걸림 | 확인(기준과 수치) / 추정(ActivityManager 값과의 동일성) |
| IPSW 최소 메모리 | 미확인 |
| `g7-diag:` 스왑·PSI 필드가 이 기기에서 `?` | 확인 |
| 시리얼이 iBootStage2 종료 줄에서 끝나고 `cmdline_len=0` | 확인 |
| 커널이 `serial=` 없이는 UART에 쓰지 않음 | 추정 |
| `g7-serial: summary`가 로그 상한 때문에 누락 | 확인 |
| Data 볼륨 로그를 호스트에서 읽을 수 있는지 | 미확인(코드 없음, 키 문제는 추정) |
| 프리셋 3의 환경변수 목록과 "셰이더·파이프라인 저장" 필요 | 확인 |
| 프리셋 3 적용 시 첫 gap 패스의 정점 버퍼가 실제로 저장되는지 | 추정(`R1` 기록의 비슷한 패스는 `vtx_buf_blobs=1/1`이었으나 gap 패스는 아직 기록 없음) |

---

## 5. 이번에 읽은 주요 근거

- 앱: `G7GuestRam.java`, `G7CloneBoot.java`(262~266, 328, 402~449, 820~855행), 시작 대화상자 파일(1132~1149, 1223~1290, 1305~1347행), 커밋 `84cf8795`.
- 러너: `host/ui_runner_vm_clone.c`(157, 570, 597, 702, 804, 823~828, 1052행), `host/runner_vm_core.c`(150~176행), `host/vm.c`(935행), `devices/vmapple.c`(272~350행), `host/g7_serial.h`, `host/g7_mem.h`, `host/g7_diag.h`, `host/g7_bootenv.h`.
- lagfx(`55de6f14`): `src/protocol/gap_diag.{c,h}`, `src/protocol/arm64_capture.c`(27~30, 315, 678~700, 859~864, 983~1000, 1150~1165, 1296~1395행), `src/protocol/arm64_dump.c`.
- 로그: R1 `g7_cboot_1797694842329.txt`, `g7_lagfx_1797694842329.txt`.
- 기존 문서(이 저장소): `guest-ram-setting.md`, `guest-ram-and-metal-memory-sharing.md`, `guest-log-access.md`, `input-log-cap-and-gap-capture-analysis.md`.

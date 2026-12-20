# 입력 로그 상한(2 MiB)과 gap 캡처 "0 passes taken" 분석 (읽기 전용)

작성: agent I (2026-12-20). 제품 코드·빌드·CI·APK 변경 없음. 이 문서 하나만 추가한다.
대상 런: 004042-329(이하 R1), 231411-578(R2), 224230-623-2(R3). 세 런 모두 henge `2544c245`, libapplegfx-vulkan `55de6f14`.
소스는 위 두 커밋 기준으로 판독했다(henge는 현재 `cw` 헤드와 같은 내용이며, G7CloneBoot.java는 `2544c245` 이후 변경 없음을 `git diff --stat`로 확인).

표기: **[확인]** = 로그·파일·소스에서 직접 읽은 사실, **[추정]** = 확인된 사실로부터의 추론, **[미확인]** = 자료에 없어 알 수 없음.

---

## 요약

1. 일반 줄 상한은 앱의 VM 로그 계층(`G7CloneBoot.java`의 `Run.put`)이 정한다. 상한 이후에도 남는 것은 `always` 줄과 `periodicLine()` 접두사 목록의 줄(최대 +6 MiB)뿐이다. 이 목록에 **`status xhci-input:` / `final xhci-input:` / `status input:`가 없어서** 상한 뒤에는 키 이벤트 카운터가 30초마다 출력되는데도 파일에 남지 않았다. [확인]
2. 상한 이전 2 MiB 중 입력 기록(INJECT, INJECT-CMD, 그리고 INJECT마다 따라 찍히는 xhci-input, xhci-tablet)이 R1 77.5%, R2 68.9%를 썼다. 입력 로그가 스스로 상한을 소진한 구조다. [확인]
3. R1의 키 이벤트: 상한 직전 104건(= 52회 탭, Down 50 / Up 1 / Right 1), 검정 시작 시점 스냅샷 112건. 그 사이 8건(4회 탭)의 키 코드는 유실. 검정 이후 입력 건수는 복원 불가. [확인 + 미확인]
4. "0 passes taken"의 직접 원인은 **세 런 모두 gap 캡처 모드(`LAGFX_ARM64_DUMP_DATA_ON_GAP=1`, 캡처 프리셋 3)가 꺼져 있었기 때문**이다. 이 모드가 꺼져 있으면 `lagfx_gap_capture_take_pass()`를 부르는 곳이 없어 0이 구조적으로 나온다. [확인]
5. "exec_cap"은 창을 닫는 조건이 아니라 첫 발생 사유가 고정(sticky)되는 라벨이고 blob 단위 건너뛰기다. R1에서 처음 찍힌 것은 exec 116이며, exec 373 이후에도 draw 기록은 111 → 466개까지 늘었다. [확인]
6. gap 직후 첫 패스(exec 766)의 정점 색은 기존 로그·cap 파일만으로는 알 수 없다. 같은 파이프라인 구조의 앞선 cap draw에서 색은 정점 속성 0(float4 @0)임을 디코드로 확인했고, 이 런에서 캡처된 전체 화면 SimpleColor draw의 색은 모두 (0,0,0,1) 또는 (0,0,0,0)이었다. gap 직후 표면은 합성 뒤 (0,0,0,1)이다. 정점 색은 RGB=0까지는 [추정], alpha는 [미확인]. [확인 + 추정 + 미확인]

---

## 1. 과제 1: 입력 로그 유실

### 1-a. 상한을 정하는 곳과 상한 뒤에 남는 것

[확인] 소스: `android/app/src/g7exec/java/dev/muns/hengeprobe/G7CloneBoot.java` (VM 로그 계층. 러너 `host/`가 아니다. 러너는 stdout으로 줄을 제한 없이 내보내고, 앱의 읽기 스레드 `watch()`가 줄마다 `run.put(line + "\n", false)`를 호출한다: 931행).

| 항목 | 위치 | 내용 |
|---|---|---|
| 일반 줄 상한 | 137행 `MAX_LOG_BYTES = 2 MiB` | 파일에 쓴 누적 바이트 `written`이 이 값을 넘기면 일반 줄을 버린다 |
| 주기 줄 추가 한도 | 139행 `PERIODIC_EXTRA_BYTES = 6 MiB` | 상한 이후 `periodicLine()`이 참인 줄만 최대 +6 MiB |
| 판정 | 142~153행 `periodicLine()` | 접두사 목록(아래) |
| 집행 | 692~707행 `Run.put(text, always)`, 702~704행 | `!always && written + b.length > MAX_LOG_BYTES`이면 `periodicLine`이 거짓이거나 +6 MiB를 넘길 때 `return`. 첫 차단 때 `g7-log-capped:` 한 줄(704행) |
| 읽기 쪽 | 553행 | UI용 tail은 `MAX_LOG_BYTES + 8192`만 읽음(내보내기와 무관) |

상한 뒤에도 쓰이는 줄:
- `always == true`로 호출되는 줄: `g7-service:`(`note()`), `g7-ui-stall:`, `g7-stage:`, 머리말 줄(`g7-cboot-start`, `g7-gpu-options`, `g7-run-config`, …), `g7-cboot-exit` / `g7-cboot-verdict`.
- `periodicLine()` 접두사: `hengevm: lagfx: GPU device LOST`, `wd: `, `wd-cpu:`, `g7-jit`, `g7-mem`, `g7-diag`, `g7-lock`, `stats`, `g7-wfi:`, `g7-pc-hist:`, `g7-vtime:`, `ui_runner_vm_clone BLACKWATCH`(BLACKWATCH-CTX 포함), `FRAME-STAMP`, `hengevm: display-policy:`, `ui_runner_vm_clone status display-policy:`, `final display-policy:`, `g7-gpu-display:`, `g7-gap-final:`, `g7-gap: `, `gfx-ch:`, `g7-gpu-sync:`, `g7-ring-state:`, `g7-net-status:`, `status net:`, `VERDICT:`, `RESULT:`.

상한 뒤에 사라지는 입력 관련 줄: `ui_runner_vm_clone INJECT`(INJECT:, INJECT-CMD:, INJECT: INPUT-POS 모두), `xhci-input:`, `xhci-tablet:`, `g7-input:`, 그리고 30초 주기 `status`/`final`의 `input:` / `xhci-input:` / `xhci-tablet:` / `virtio-input-*` 줄.

핵심 관찰 [확인]: 러너의 `status_line("status")`(`host/ui_runner_vm_clone.c` 255~300행, 앱이 30초마다 `status`를 보냄, 970행)와 종료 시 `status_line("final")`(1070행)은 키 카운터(`input: ... kbd reports delivered N`, `xhci-input: key_events=...`)를 매번 출력한다. 그런데 `periodicLine()`은 이 접두사 중 `status net:`과 `status display-policy:`만 통과시킨다. 그래서 R1에서 109.5 s 이후 7번의 30초 status와 마지막 final이 있었는데 키 카운터는 한 줄도 남지 않았다. 남은 입력 카운터는 `BLACKWATCH-CTX`(접두사가 `BLACKWATCH`로 시작해 통과) 한 번뿐이다.

### 1-b. 용량을 가장 많이 쓴 줄(상위 10개 접두사, 세 런)

집계 대상은 `g7-log-capped` 줄 앞까지(= 상한 이전 구간. R3는 상한 미도달이라 파일 전체). 접두사는 첫 토큰, `ui_runner_vm_clone`이면 둘째 토큰까지. 바이트는 줄바꿈 포함 UTF-8.

#### R1 004042-329 (상한 이전 2,097,139 B, 5,349줄. 상한 걸림, 5350행)

| 순위 | 접두사 | 바이트 | 비율 | 줄 수 | 평균 B/줄 |
|---|---|---:|---:|---:|---:|
| 1 | `ui_runner_vm_clone xhci-input` | 620,726 | 29.6% | 946 | 656 |
| 2 | `ui_runner_vm_clone xhci-tablet` | 522,654 | 24.9% | 946 | 552 |
| 3 | `ui_runner_vm_clone INJECT` | 421,331 | 20.1% | 946 | 445 |
| 4 | `ui_runner_vm_clone INJECT-CMD` | 61,530 | 2.9% | 330 | 186 |
| 5 | `hengevm` | 44,895 | 2.1% | 227 | 197 |
| 6 | (공백으로 시작하는 stats 이어지는 줄) | 44,177 | 2.1% | 484 | 91 |
| 7 | `g7-pvg-gamma` | 40,511 | 1.9% | 126 | 321 |
| 8 | `g7-margin-probe` | 36,272 | 1.7% | 75 | 483 |
| 9 | `g7-draw` | 23,270 | 1.1% | 128 | 181 |
| 10 | `g7-boot-fb` | 15,311 | 0.7% | 48 | 318 |

#### R2 231411-578 (상한 이전 2,097,132 B, 5,713줄. 상한 걸림, 5714행)

| 순위 | 접두사 | 바이트 | 비율 | 줄 수 | 평균 B/줄 |
|---|---|---:|---:|---:|---:|
| 1 | `ui_runner_vm_clone xhci-input` | 535,600 | 25.5% | 814 | 657 |
| 2 | `ui_runner_vm_clone xhci-tablet` | 448,425 | 21.4% | 814 | 550 |
| 3 | `ui_runner_vm_clone INJECT` | 371,752 | 17.7% | 814 | 456 |
| 4 | `ui_runner_vm_clone INJECT-CMD` | 88,245 | 4.2% | 491 | 179 |
| 5 | `g7-pvg-gamma` | 49,313 | 2.4% | 163 | 302 |
| 6 | (공백으로 시작하는 stats 이어지는 줄) | 43,916 | 2.1% | 473 | 92 |
| 7 | `hengevm` | 43,844 | 2.1% | 217 | 202 |
| 8 | `g7-margin-probe` | 40,132 | 1.9% | 83 | 483 |
| 9 | `g7-draw` | 23,230 | 1.1% | 128 | 181 |
| 10 | `ui_runner_vm_clone status` | 23,217 | 1.1% | 66 | 351 |

#### R3 224230-623-2 (파일 전체 1,144,427 B, 4,460줄. 상한 미도달)

| 순위 | 접두사 | 바이트 | 비율 | 줄 수 | 평균 B/줄 |
|---|---|---:|---:|---:|---:|
| 1 | (공백으로 시작하는 stats 이어지는 줄) | 93,499 | 8.2% | 1,001 | 93 |
| 2 | `ui_runner_vm_clone xhci-input` | 70,842 | 6.2% | 108 | 655 |
| 3 | `ui_runner_vm_clone xhci-tablet` | 59,000 | 5.2% | 108 | 546 |
| 4 | `g7-pvg-gamma` | 49,242 | 4.3% | 163 | 302 |
| 5 | `ui_runner_vm_clone INJECT` | 47,550 | 4.2% | 108 | 440 |
| 6 | `hengevm` | 45,809 | 4.0% | 233 | 196 |
| 7 | `g7-margin-probe` | 42,159 | 3.7% | 87 | 484 |
| 8 | `ui_runner_vm_clone status` | 38,669 | 3.4% | 110 | 351 |
| 9 | `wd` | 33,630 | 2.9% | 376 | 89 |
| 10 | `g7-gpu-pipe` | 31,514 | 2.8% | 28 | 1,125 |

입력 계열(`INJECT*` + `xhci-input:` + `xhci-tablet:`) 합계 [확인]: R1 1,626,241 B(77.5%, 3,168줄), R2 1,444,022 B(68.9%, 2,933줄), R3 182,366 B(15.9%, 351줄).

읽을 점 [확인]:
- `xhci-input`, `xhci-tablet` 줄은 INJECT 한 줄마다 러너의 `inj_log()`(`host/ui_runner_vm_clone.c` 188~200행)가 뒤따라 찍는다. 그래서 세 계열의 줄 수가 같다(R1 946/946/946).
- `xhci-tablet` 줄은 포인터 이벤트가 없는 동안 내용이 같다(R1 상한 직전까지 `events=291` 고정). 키 입력에 쓸모가 있는 것은 `xhci-input`의 `key_events` / `kbd_events`와 INJECT 줄 자체의 `kbd reports delivered-to-guest-buffer N pending M`이다.
- R2에서는 포인터(tablet) 이동·클릭이 INJECT의 대부분이고 키는 0건(`key_events=0` 전 구간)이다. 즉 R2의 상한 소진은 마우스 이동이 만들었다. R2의 마지막 INJECT 줄 시각은 `t_ms=124495`, 상한은 약 180~182 s(앞뒤 FRAME-STAMP 179,882 / 181,874 ms)에 걸렸다. 그 뒤의 입력은 R2에서도 알 수 없다. [확인 + 미확인]

### 1-c. 입력(INJECT / INPUT-POS)을 별도 상한으로 남기는 읽기 전용 변경안 (diff 없음)

대상은 `G7CloneBoot.java` 한 곳이다. 러너·게스트·GPU 경로는 건드리지 않으며 파일에 쓰는 줄의 선택만 바뀌므로 제품 동작은 같다.

1. **주기 접두사 확장(가장 작고 효과가 큰 변경).** `periodicLine()`에 `status input:`, `status xhci-input:`, `status xhci-tablet:`, `final input:`, `final xhci-input:`, `final xhci-tablet:`(필요하면 `status virtio-input-`)를 추가한다. 비용은 30초당 약 2.3 KB(R1 상한 이전 status 줄의 평균 길이: input 114 + xhci-input 663 + xhci-tablet 556 + virtio-input-mouse 461 + virtio-input-keyboard 464 B), 즉 초당 약 75 B. 900초 런에서도 약 68 KB로 6 MiB 주기 예산에 비해 무시할 수 있다. R1에 이 변경이 있었다면 120~300 s의 `key_events` 시계열(30초 간격)과 종료 시 최종 값이 남았을 것이다.
2. **입력 전용 예산 추가.** `MAX_LOG_BYTES` / `PERIODIC_EXTRA_BYTES` 옆에 `INPUT_EXTRA_BYTES`(예: 1 MiB)와 별도 카운터 `inputWritten`을 둔다. `put()`의 702행 분기에서 `periodicLine`이 거짓이어도 `inputLine(text)`(접두사 `ui_runner_vm_clone INJECT`[INJECT:, INJECT-CMD:, INJECT: INPUT-POS 포함], `ui_runner_vm_clone g7-input:`)가 참이고 `inputWritten + b.length <= INPUT_EXTRA_BYTES`이면 쓰고 `inputWritten`만 늘린다(`written`은 늘리지 않아 주기 예산에 영향을 주지 않음). 처음 넘칠 때 `g7-log-input-capped:` 한 줄을 한 번만 남긴다(704행의 `capNoted`와 같은 방식, 별도 플래그).
3. **키와 포인터를 분리.** 포인터 이동이 R1 INJECT 계열의 대부분이다(첫 키 69.7 s 이전에 989줄, 첫 키 이후 상한까지는 287줄). 같은 예산에 두면 마우스 이동이 키 기록을 다시 밀어낸다. 그래서 `inputLine`을 둘로 나눈다: 키(`INJECT: key `, `INJECT-CMD: 'key`, `INJECT: queued: key`, `INJECT: start: key`, `INJECT: up`/`release`)는 256 KiB 별도 예산, 나머지(이동·클릭·INPUT-POS)는 768 KiB 예산. 키 한 번(down+up)은 INJECT 4줄(queued, start, key down code, key up code)과 INJECT-CMD 1줄 ≈ 2 KB이므로 256 KiB면 약 130회 탭(R1은 상한까지 52회였다). 부족하면 값을 키우기보다 아래 4번을 쓴다.
4. **INJECT 뒤 xhci 줄은 입력 예산에 넣지 않는다.** INJECT 줄이 이미 `kbd reports delivered-to-guest-buffer N pending M`을 담고 있고, 키 카운터는 1번의 30초 주기 줄로 남는다. xhci-input/xhci-tablet(1.2 KB/INJECT)을 입력 예산에 넣으면 예산의 약 70%가 중복 정보가 된다. (더 근본적인 절약은 `host/ui_runner_vm_clone.c:198~200`이 이전 줄과 같은 내용의 xhci 줄을 생략하는 것이지만, 이는 러너 출력 변경이므로 이번 제안에서는 선택 사항으로만 적는다.)
5. **시험.** `tests/java/G7CloneBootTest.java` 50~58행 방식으로 (i) 상한 뒤 키 INJECT 줄이 입력 예산으로 기록된다, (ii) 입력 예산 소진이 주기 예산을 줄이지 않는다, (iii) `g7-log-input-capped`가 한 번만 나온다, (iv) 새 접두사가 `periodicLine`에서 참이다를 호스트 JVM 시험으로 검증한다. 기기 검증은 필요하지만 이번에 하지 않았다. [미확인]
6. **총 파일 크기.** 최대 2 + 6 + 1 = 9 MiB로 늘어난다. 내보내기·공유 경로가 8 MiB 이하를 가정하는지는 확인하지 않았다. [미확인]

### 1-d. R1에서 상한 이후 입력 건수 복원

#### 읽을 수 있는 자료
- 상한 전 `xhci-input:`(INJECT마다) 946줄. `key_events`, `kbd_events`, `delivered`, `pending`.
- 상한 후 입력 카운터는 `BLACKWATCH-CTX`의 `input:` / `xhci-input:` 각 한 줄뿐(black-begin, `t_ms=111024`). `g7-input:` 줄은 첫 INJECT 때 한 번(884행)이며 시계열이 아니다.
- RESULT의 `ignored input lines 0`은 러너가 무시한 stdin 줄 수이므로 전달 건수가 아니다.

#### 시계열 [확인] (러너 `t_ms`; INJECT 줄 끝의 `t_ms`와 FRAME-STAMP, BLACKWATCH의 `t_ms`는 같은 시계)

| 시각 | key_events (= kbd_events) | 출처 |
|---|---:|---|
| 첫 INJECT 직후 | 0 | 193행 |
| 69.7 s | 1~2 (첫 키 `Down`=code 108) | 4006~4009행 |
| 89.2~89.8 s | **56** | 4792행, stall-begin의 `BLACKWATCH-CTX` 4804행 (`t_ms=89814`) |
| 94.5 s | (code 103 `Up` 한 번) | 4943~4946행 |
| 102.3 s | (code 106 `Right` 한 번) | 5136~5139행 |
| 109.275 s | 마지막으로 기록된 키 업(code 108) | 5344행 |
| 약 109.3 s | **104** (reports_queued=104, delivered=104, pending=0) | 5345, 5348행. 이어서 `INJECT: queued: key down` 한 줄이 기록됨(5347행) |
| 109.518 s | 마지막 INJECT 계열 줄의 시각 | 계산 |
| 상한 | 5350행. 첫 주기 줄 `g7-mem t=110s` 앞 | |
| 111.024 s | **112** (reports_queued=112, delivered=112, pending=0, coalesced=0, refused=0, resync=0, `guest_consumed=yes`) | black-begin의 `BLACKWATCH-CTX`, 5392행 |

#### 의미
- 상한 이전 기록된 키는 정확히 52회 탭(down 52 + up 52 = 104)이며 코드는 Down(108) 50회, Up(103) 1회, Right(106) 1회다. 로그에 `Return`(28)·`Shift`(42) 코드는 없다. [확인]
- **56**은 stall-begin(89.8 s) 시점의 중간값이다(28회 탭). "56건을 모두 처리"가 아니라, 그 뒤 stall 구간(89.8~107.0 s)에도 24회 탭이 더 들어갔다. 이 구간에서도 `delivered == kbd_events`였다(게스트 xHCI가 보고를 가져갔다는 뜻이며 앱이 처리했다는 증거는 아님). [확인]
- **104 → 112**: 상한 직전 마지막 기록과 black-begin 스냅샷 사이(약 109.3 → 111.0 s)에 8건이 더 있었다. 보고는 항상 down/up 쌍으로 만들어지고 `pending=0`, 값이 짝수이므로 4회 탭이 완결된 것으로 본다. 이 4회의 키 코드는 유실이라 Return/Shift/방향키 구분이 안 된다. 직전 기록의 `INJECT: queued: key down`(5347행)은 이 중 첫 번째 명령이 큐에 들어간 것이다. [확인(건수) + 추정(4회 탭, 쌍 구조) + 미확인(코드)]
- 호스트 쪽 전달 실패는 없었다: 112 시점에 `refused=0`, `coalesced=0`, `resync=0`, `pending=0`. 따라서 상한은 "로그를 지웠을 뿐" 전달을 막지 않았다. [확인]
- **111.024 s 이후 입력(검정 뒤 사용자가 누른 방향키 등)**: 카운터가 파일에 없다. 하한은 112(이미 반영됨), 상한은 알 수 없다. 사용자 진술(여러 번 누름)을 로그로 확인할 수 없다. 검정 이후 Return/Shift가 있었는지도 확인할 수 없다. [미확인]
- 포인터: 상한 전 INPUT-POS 346줄, `xhci-tablet` `events=291` 고정. 상한 이후 포인터 이벤트 수는 알 수 없다(마지막 `BLACKWATCH-CTX xhci-tablet`도 `events=291`, 111.0 s까지는 포인터 이벤트 증가 없음). [확인 + 미확인]

---

## 2. 과제 2: gap 캡처 "CLOSED after 3 swaps, 0 passes taken"

로그(R1 lagfx): `ARMED event=1/2 gap_ms=30211` → `CLOSED after 3 swaps, 0 passes taken`. R2(30186 ms), R3(30177 ms)도 같은 결과.

### 2-a. 창이 닫힌 조건 [확인]

소스: `libapplegfx-vulkan` `src/protocol/gap_diag.c`, `gap_diag.h`.

- 무장(110~119행): 간격이 임계값(20000 ms) 이상이고, 간격 직전 명령이 op 0x44이며 op 0x38이 10 s 이내에 있었을 때만 `g_cap_swaps = 3`, `g_cap_passes = 8`로 설정(`LAGFX_GAPCAP_SWAPS=3`, `LAGFX_GAPCAP_PASSES=8`, `gap_diag.h` 34~36행). R1: `prev(ch=2 op=0x0044 n=5 at +75129ms)`, op 0x38이 0 ms 전이므로 무장.
- 닫힘(153~158행): **패스가 아니라 디스플레이 swap 명령 수**로 닫는다. `is_swap`(compute 소스, ch 4, op 0x08)마다 `g_cap_swaps`를 1 줄이고 0이 되는 순간 `CLOSED` 한 줄과 `g_cap_passes = 0`.
- R1에서 센 swap: #35(`+105458 ms`), #36(`+105470 ms`), #37(`+130830 ms`). #37이 두 번째 gap(24.588 s) 뒤 첫 swap이므로 창은 벽시계로 약 25.5 s 열려 있었고, 그 사이 통과한 렌더 패스는 exec 766, 768, 769 세 개다(lagfx 50060, 50104, 50290행 `translate_render_begin`; `CLOSED`는 50317행, exec 770의 패스 50326행 앞). 8 패스 예산은 남아 있었다. [확인]
- `CLOSED`의 "0 passes taken"은 `g_cap_taken`(167행에서만 증가). 증가시키는 함수 `lagfx_gap_capture_take_pass()`(163~170행)의 호출처는 소스 전체에서 **한 곳**이다: `arm64_capture.c` 861행, `on_gap_mode()`가 참인 분기 안.

### 2-b. 왜 첫 draw의 정점·텍스처를 못 담았는가 [확인]

원인은 세 겹이다. 위에서부터 직접 원인이다.

1. **gap 캡처 모드가 꺼져 있었다(직접 원인).**
   - `arm64_capture.c` 842행 `on_gap_mode()`는 환경변수 `LAGFX_ARM64_DUMP_DATA_ON_GAP=1`일 때만 참. 855~866행 `wanted_focus_impl`이 이 분기에서만 `take_pass()`를 부른다.
   - 앱은 캡처 프리셋 3("캡처: 작업 재정의(0x38→0x44) 뒤 명령 공백 직후 구간", `G7CloneBoot.java` 262~266, 435~438행)을 골랐을 때만 이 변수를 설정하고 `g7-gpu-options`에 `capture_on_gap=ON (...)`을 적는다. R1의 `g7-gpu-options`(cboot 3행)에는 `render_replay=ON (LAGFX_ARM64_DUMP_DATA=1, library caps: 256 draws / 128 MiB)`만 있고 `capture_on_gap` / `capture_pass_window` / `capture_composite`가 모두 없다. R2·R3도 같다. 따라서 세 런 모두 프리셋 0(일반 캡처)이었다.
   - 결과: gap은 `ARMED`(로그만 하는 진단)로 무장되지만 소비자가 없어 `0 passes taken`이 된다. 고장이 아니라 설정이다.
2. **일반 캡처 경로에서도 gap 직후 패스는 예산 소진으로 거절됐다.**
   - 일반 draw 예산 `LAGFX_ARM64_DUMP_DATA_MAX_DRAWS=256`(`max_draws()`, 469행; `cap_window_cfg max_draws=256`)은 exec 549(패스 138)에서 소진됐다. `dump/index.txt`의 cap_draw 466개를 분류하면 일반 256 + focus(800x600) 102 + named(합성) 108이고, 256번째 일반 draw가 exec 549다.
   - gap 직후 패스는 모두 1920x1080(합성 크기)라서 `composite_decide`(820행)가 판단하는데, 합성 예산 16(`LAGFX_ARM64_DUMP_COMPOSITE_PASSES`)이 이미 소진(`selected=16`)이라 `comp_drop_budget++`(828행)된다. 로그의 `g7-capture-composite ... dropped_budget`이 gap 직후 exec마다 1씩 늘었다: exec 766에서 28, 768에서 29, 769에서 30, 770에서 31, 771에서 32(lagfx 50077, 50122, 50298, 50332, 50365행). 즉 gap 직후 모든 합성 크기 패스가 예산 부족으로 거절됐다.
   - 거절된 draw에는 `cap_coord_lite` 한 줄만 남는다(`index.txt` seq=1087: `exec=766 pass=356 rt_ref=9 pipe=14`, 뷰포트·시저 값만 있고 정점·색·텍스처 필드가 없다).
3. **"exec_cap" / "exec 373"은 창이 닫힌 것이 아니다.**
   - `stop_reason`은 `set_stop()`(362행)이 compare-and-swap으로 **처음 발생한 사유만** 기록하는 값이다. R1에서 처음 `exec_cap`이 찍힌 것은 exec 116(lagfx 9776행)이고, exec 373(28331행)은 그 값이 이어서 찍힌 한 줄일 뿐이다.
   - `exec_cap`의 의미(`snap_take()` 984~1000행): 한 exec의 blob 합이 `max_exec`(67,108,864 B)를 넘을 때 **그 blob만** 건너뛴다. 로그의 `scope=per_blob_skip`이 이를 말한다(`stop_scope()` 353행). draw 기록은 이어진다.
   - 증거: exec 373에서 `draws[recorded=111]`, exec 738에서 466. gap 직전 마지막 기록은 exec 738이고, 이후에는 위 2번의 예산 때문에 늘지 않았다.

**프리셋 3이었다면** [추정]: 무장 시점(lagfx 50049행)이 exec 766의 `translate_render_begin`(50060행)보다 앞이므로 첫 패스가 창 안이다. 창 안 패스는 exec 766, 768, 769 세 개(`passes_taken=3` 예상)이며 named 예산(프리셋이 384 MiB로 올림)에 들어간다. 1920x1080 RGBA16F 표면은 한 장 16.6 MB(`max_obj` 32 MiB 이내)이고 패스당 attachment 2개 × pre/post = 4장 약 66 MB라 3패스에 약 200 MB로 384 MiB 안이다.

### 2-c. gap 직후 첫 패스의 draw 입력을 얻는 최소 읽기 전용 방법

gap 직후 첫 패스의 정체 [확인, lagfx 50060~50081행]: exec 766, 대상 `0xb400007c1f106b00` 1920x1080, attachment 2개. slot 0 ref=9(mapping 2, RGBA16F, load=clear, clear=(0,0,0,0), store=1), slot 1 ref=10(dont-care). draw 1개: `translate_render_draw: v=6 i=1`, `prim=3`, 뷰포트·시저 미설정(전체), 파이프라인 ref=14(`vertex_attrs=[fmt31@0/buf0 fmt29@16/buf0] stride=32`, 프래그먼트 `SimpleColorFragment`, `blend=0`). 이어서 exec 768에서 같은 ref 9에 load로 `UberCompositeFragment` draw(`blend=1`)가 올라간다.

**방법 A (소스 변경 없음).** 캡처 프리셋 3을 선택해 다시 시험한다(= `LAGFX_ARM64_DUMP_DATA_ON_GAP=1`, 이미 구현·시험됨: `tests/gap-diag-unit.c` 135~172행). 그러면 `wanted_focus_impl`의 gap 분기가 패스를 named 예산으로 잡고, 기존 cap 기록이 다음을 만든다(형식은 `arm64_capture.h` 76~90행 참조):
- 정점 버퍼 6개 정점: `cap_draw`(`vtx_attrs`, `vtx_off`, `vtx_stride`, `count`, `first_vertex`)와 `cap_buf`/`cap_blob`(정점 버퍼 내용).
- 바인딩된 텍스처/출력 표면: `cap_bind`, `cap_img`(`ref`, `gen`, `vkfmt`, `mtlfmt`, `w`, `h`, `use=pre/post/tex`), `cap_att`(slot, ref, load, clear).
- 해시: `cap_blob ... hash=`(pre/post 이미지).
  - **draw 직후 해시**: exec 766의 패스에는 draw가 정확히 1개(`g7-gap-draw k=1` 뒤 곧 `translate_render_end`)라서 pre/post 중 post가 draw 직후와 같다.
  - **clear 직후 해시**: pre 이미지는 패스 시작 전(클리어 이전) 상태다. 이 패스의 클리어값은 (0,0,0,0), 형식 RGBA16F이므로 clear 직후 이미지는 전부 0바이트 16,588,800 B로 계산할 수 있어 별도 스냅샷이 필요 없다(`lagfx_a64_hash64`로 오프라인 계산). [추정: 계산값이며 장치에서 읽은 값 아님]
- 정점 디코드 방법(같은 파이프라인 구조인 R1의 cap draw n=0으로 검증 [확인]): `vtx_attrs=31:0,29:16`, `stride=32`는 `Float4`(MTLVertexFormat 31) @0 = **색 rgba**, `Float2`(29) @16 = **위치(픽셀 좌표)**, 나머지 8 B는 패딩이다. `cap_a5a888882617abde.bin`의 draw n=0(960x24 대상) 정점 6개는 색 (0,0,0,0) 6개와 위치 (0,0),(0,24),(960,0),(960,0),(0,24),(960,24)로 읽혔고, VS 두 번째 버퍼(`cap_bind ... stage=vs idx=1`)는 (2/960, -2/24, ..., -1, 1) 형태의 좌표 변환 상수였다.

한계: 프리셋 3은 사용자가 시작 대화상자에서 고르는 시험 설정이며, gap이 `0x38 → 0x44 → 20 s 이상 공백` 조건으로 무장될 때만 작동한다(세 런 모두 무장은 됨).

**방법 B (코드 변경이 필요하다면: 캡처 예산과 무관한 가벼운 읽기 전용 줄).** gap 진단 창(`LAGFX_GAP_WINDOW_DRAWS=4`)의 draw 줄이 이미 있으므로 같은 창에 입력 줄을 하나 더 두는 설계다.
- 파일·함수: `src/protocol/arm64_exec_run.c`의 `draw_cmd_inner()`(2462행~) 안, `vb_range_diag(r, &d, index_start, ib, isz)` 호출(2516행) 바로 옆. 여기에는 `d`(count, first_vertex, indexed)와 `r->pipe->src.desc`(`vtx_stride`, `pso_attr_fmt[]`, `pso_attr_off[]`, `pso_attr_buf[]`), 그리고 `r->vb[slot].b->map`(호스트에 올라간 guest 레이아웃 복사본, `arm64_resources.h` 116행)이 모두 있다. `bind_for_draw()`의 `lagfx_gap_note_draw` 호출(2206행)은 `d`를 받지 않으므로 정점을 읽기엔 부적합하다.
- 새 함수(`gap_diag.c`에 `lagfx_gap_note_draw_inputs`)는 창이 열려 있을 때(`g_win_draws` 한 번의 relaxed load) 한해, `map`이 있고 `off + (first_vertex+i)*stride + 32 <= length`이면 최대 6개 정점의 속성(포맷 31이면 4 float, 29이면 2 float)을 16진수와 함께 한 줄로 쓴다. GPU 읽기·제출·펜스·패스 분할 없음(NaN 속성 모드의 `tile_suspend` 같은 것은 쓰지 않는다. 그건 패스를 쪼개므로 읽기 전용이 아니다).
- 같은 줄에 `cap_fill`(2569행~)이 이미 모으는 값(`r->rts[0]`의 ref·format·크기, `r->ftex[]` 바인딩의 ref·gen·format·크기, 샘플러 ref)을 그대로 적는다.
- 주의: `map`은 같은 exec 안에서 GPU가 쓴 버퍼면 최신이 아닐 수 있다(`gw_epoch` 주석, `arm64_resources.h` 103행). 줄에 `gpu_dirty` / `gw_epoch` 상태를 같이 적어 신뢰도를 구분한다. 이번 gap 직후 정점 버퍼는 BLIT(exec 767)보다 앞의 exec 766에서 쓰이므로 해당 없음 [추정].
- 해시: 위 방식은 CPU만 읽으므로 "clear 직후/draw 직후" 해시는 만들 수 없다. 이 둘은 방법 A(패스 pre/post 스냅샷)에서만 얻는다.

권장은 **방법 A**이다. 코드 변경 없이 필요한 항목 대부분(정점·색, 텍스처/표면 ref·크기·포맷, pre/post 해시)이 이미 한 형식으로 나온다. 방법 B는 gap 모드 선택을 잊는 경우를 보완하는 보조책이다.

### 2-d. `px0=0000,0000,0000,3c00` 줄의 시점 [확인]

해당 줄은 R1 cboot 5287행: `g7-margin-probe: path=live frame=633 swap=35 mapping=2 ... a0=0 r_sat=11 ... px0=(0,0):0000,0000,0000,3c00 px1..px7 동일`(8개 표본 모두 같은 값).

- 생성 위치: `devices/pvg_lite.c`의 `margin_probe_log("live", ...)`(801행). 호스트가 화면 갱신을 위해 `hv_pvg_lite_live_surface_bgra()`(749행~)에서 **guest 메모리에 있는 마지막 swap 표면(`p->last_mapping`)을 읽은 직후**, RGhA → BGRA 변환(알파 255 강제) **직전**의 원시 값이다. `HV_MARGIN_PROBE`/`G7_MARGIN_PROBE=1`(앱이 `render_replay`와 함께 설정)로 켜진다. 값 `3c00`은 half-float 1.0이다.
- 이 값이 말하는 시점: swap #35(mapping 2) 처리 뒤, 즉 **gap 직후 exec 766(clear + SimpleColor draw)과 exec 768(UberComposite draw)이 모두 끝나고 write-back된 뒤의 표시 표면**이다. 근거: lagfx 로그에서 exec 768의 `translate_render_end`와 write-back(`g7-gpu-display written_back`, 앱 옵션 `write-back experiment ON, immediate`)이 swap #35 처리(`g7-gap-swap k=1 swap=#35 ... at=+105458ms`)보다 앞이고, 이 줄의 `swap=35`는 읽는 순간의 `p->swaps`다. 따라서 **합성 후** 값이다.
- **CLEAR 후나 draw 후 값이 아니다**: 클리어(0,0,0,0)만의 상태라면 alpha가 0(`0000`)이어야 하지만 읽은 값의 alpha는 1.0이고, 표면 전체에서 `a0=0`(alpha 0인 화소가 없음)이다. 단, 이 줄만으로 SimpleColor draw 단계와 합성 단계의 기여를 나눌 수는 없다.
- 같은 지점의 보조 증거: swap #36의 표시 프레임 `g7_frame_pvg_surface_chg_08_v0107109_p0071818_s36_m2_1920x1080.png`는 모든 화소 alpha 255이고 RGB가 0이 아닌 화소는 76개뿐이며 위치는 (9,8)~(19,24) 한 구석이다.
- 이후 프레임은 같은 통계라서 로그가 안 찍는다: `margin_probe_log`는 64프레임 이후 통계가 변하거나 256프레임마다만 출력한다(`pvg_lite.c` 727~745행). 그 256프레임 줄은 5350행 상한에서 사라질 수 있다(`g7-margin-probe`는 주기 접두사가 아님).

---

## 3. 과제 3: 기존 로그·cap 파일만으로 gap 직후 SimpleColor draw의 정점 색

결론: **정점 색의 값은 알 수 없다(미확인).** 이유와 얻을 수 있는 제약은 아래.

### 불가능한 이유 [확인]
1. 이 draw는 어떤 cap 기록에도 정점 데이터가 없다. `dump/index.txt`의 `cap_draw`는 466개이며 마지막이 exec 738이다. gap 직후 draw는 `cap_coord_lite`(seq=1087, exec 766, pass 356, rt_ref=9, pipe=14)에만 있고, 이 줄에는 뷰포트·시저·대상 크기만 있다.
2. lagfx 로그에는 이 draw의 정점 값이 없다. 있는 것은 패스 설정(`clear=(0,0,0,0)`), 파이프라인 상태(`blend=0`, `wm=0xf`, `attr_fmts=[31@0,29@16]`, `stride=32`)와 `v=6 i=1`뿐이다.
3. 재번호 때문에 이전 blob에 대응시킬 수 없다. gap 직전 op 0x38(작업 재정의)로 ref 번호가 다시 매겨졌다(post-gap PSO는 ref=14, 앞선 같은 모양의 PSO는 ref=13). 정점 버퍼의 ref·내용 해시가 로그에 없어 앞선 cap blob과 같은 데이터인지 확인할 방법이 없다.

### 확인된 제약과 앞선 표본
- 색은 정점 속성 0(Float4 @0, rgba)이다. [확인: R1 cap draw n=0의 정점 디코드, 2-c 참고]
- 이 런에서 정점 색을 디코드할 수 있었던 SimpleColor 계열 draw(`vtx_attrs=31:0,29:16`, stride 32) 43개 중 blob이 있는 28개는 모든 정점이 같은 색이었고, 전체 화면 1920x1080 대상인 11개는 (0,0,0,1) 8개(pipe 78), (0,0,0,0) 3개(pipe 13)였다. [확인] 그 외 크기(960x24, 1920x24, 1920x48, 800x600)도 (0,0,0,0) 또는 (0,0,0,1)이었다. 다른 색은 없다.
- gap 직후 표시 표면(합성 후, swap #35)은 표본 8곳이 (0,0,0,1.0), 전체에 alpha 0 화소 없음(`a0=0`), 이후 swap #36 프레임은 76화소를 빼고 모두 검정. [확인]

### 추정 [추정]
- RGB는 0으로 보는 것이 자연스럽다. SimpleColor는 `blend=0`이라 draw 영역을 정점 색으로 덮어쓰고, 그 위의 UberComposite가 검정이 아닌 내용을 거의 그리지 않았다(표시 프레임이 구석 76화소를 빼고 검정). 이 런의 다른 모든 SimpleColor 전체 화면 draw도 RGB=0이다.
- alpha는 0인지 1인지 가를 수 없다. (0,0,0,0)을 덮으면 그 위의 합성이 alpha를 채웠어야 하고, (0,0,0,1)이면 그대로 남는다. 두 경우 모두 합성 후 (0,0,0,1)이 나올 수 있다. 이 런에서 전체 화면 SimpleColor에 두 값이 모두 쓰였으므로(8 대 3) 확률로도 가르기 어렵다.

따라서 값을 확정하려면 2-c의 방법 A(프리셋 3)로 한 번 더 시험해야 한다.

---

## 4. 확인/추정/미확인 요약

| 항목 | 구분 |
|---|---|
| 일반 줄 상한 2 MiB는 `G7CloneBoot.java`(137, 702~704행)가 정함. 상한 뒤 `periodicLine()` 줄만 +6 MiB | 확인 |
| `status xhci-input` / `final xhci-input` / `status input`은 `periodicLine()`에 없어 상한 뒤 유실 | 확인 |
| 상한 전 2 MiB 중 입력 계열 비율: R1 77.5%, R2 68.9%, R3 15.9% | 확인 |
| R1 상한 시각 약 109.5 s, 상한 직전 key_events=104(52회 탭: Down 50, Up 1, Right 1) | 확인 |
| 56은 stall-begin(89.8 s) 중간값. 112는 black-begin(111.0 s) 스냅샷 | 확인 |
| 104→112 사이 8건이 4회 탭의 down/up 쌍이라는 해석 | 추정 |
| 그 4회 탭의 키 코드, 111.0 s 이후 입력 건수·종류, 검정 뒤 Return/Shift 여부 | 미확인 |
| 별도 입력 예산 + 주기 접두사 확장안(동작·파일 크기 영향 시험) | 미검증(제안) |
| "0 passes taken" = 세 런 모두 gap 캡처 모드 미사용(프리셋 0) | 확인 |
| gap 직후 패스 거절 = 일반 draw 256 소진(exec 549) + 합성 예산 16 소진(dropped_budget 28→32) | 확인 |
| `exec_cap`은 blob 단위 건너뛰기이며 첫 사유 고정 값(첫 발생 exec 116). exec 373에서 창이 닫히지 않음 | 확인 |
| `CLOSED`는 swap #35/#36/#37 세 개를 센 결과(두 번째 gap을 가로지름) | 확인 |
| 프리셋 3이었다면 exec 766/768/769 세 패스가 잡혔을 것 | 추정 |
| `px0=0000,0000,0000,3c00`(5287행)은 swap #35 시점 표시 표면(합성 후) | 확인 |
| gap 직후 SimpleColor 정점 색의 값 | 미확인 |
| 그 색의 RGB = 0 | 추정 |
| 그 색의 alpha | 미확인 |
| 같은 파이프라인 구조에서 색 = 속성 0(Float4 @0), 위치 = Float2 @16 | 확인 |

---

## 5. 제안(승인 전 적용 안 함)

1. `G7CloneBoot.java`: `periodicLine()` 접두사 6~7개 추가(1-c 1번). 호스트 JVM 시험만으로 검증 가능.
2. `G7CloneBoot.java`: 입력 전용 예산(키 256 KiB / 포인터 768 KiB)과 `g7-log-input-capped` 표지(1-c 2~3번).
3. 다음 기기 시험은 같은 APK에서 캡처 프리셋 3을 고르고 Language 이후 gap을 재현한다. 그러면 2-c 방법 A의 항목이 한 번에 나온다.
4. (선택) 방법 B의 `draw_cmd_inner` 읽기 전용 줄. 3번으로 충분하면 필요 없다.

## 6. 방법

- 세 export zip과 대응하는 `g7_cboot_*` / `g7_lagfx_*` 텍스트를 각각 새 빈 디렉터리에 풀고(`python3 -I`), 접두사 집계·키 시계열·cap blob 디코드를 `python3 -I` 스크립트로 수행했다(임시 디렉터리 `/tmp/agentI`, 작업 후 삭제).
- libapplegfx-vulkan은 `git archive 55de6f14`로 별도 디렉터리에 풀어 읽었다. 외부 프로젝트 소스는 열람하지 않았다.
- 기기 검증 없음. 위 [확인]은 업로드된 로그·dump·소스에 대한 판독이다.

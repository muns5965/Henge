# REDEFINE 후 30 s 공백: 소스 전수 조사와 stamp·slot 규칙 검증 (분석 전용)

상태: 분석 전용. 제품 코드·push·CI·APK 변경 없음. 기기에서 새로 실행한 것 없음. 임시 스크립트는 /tmp/agentAG 에만 둠(stampchk.py, pair.py, slotscan.py, pairs.py, post.py).
표기: [확인]=로그·소스에서 직접 읽거나 계산, [추정]=확인된 사실에서의 해석, [미확인]=현 자료로 판별 불가.
소스(읽기만, 모두 이 프로젝트 자체 저장소): libapplegfx-vulkan HEAD f758fb5, Henge HEAD 2c17c1e1(host/, devices/, core/, android/ 포함). 외부 프로젝트 소스는 읽지 않았다. 코드 주석이 인용하는 외부 기준 파일(../mos 등)도 읽지 않았다.
로그: 194146(Henge 1e86471c, lagfx 114d667), 150709, 그리고 같은 PC의 기존 export 14개 런(025725, 004042, 224230, 12/8·12/13~12/20 런). 런 빌드와 HEAD의 차이: stamp.c·doorbell.c·arm64_completion.c는 동일, redef_obs.c(관찰 전용 링·census)는 HEAD에만 있다.
launcher 쪽 옵션·Java 부분은 "(launcher)"로만 적는다.

## 0. 핵심 결론 (10줄)

1. [확인] 호스트(Henge+lagfx) 전체에서 "REDEFINE(0x38/0x44)을 기점으로 시작하는 타이머·대기·상태 전이"는 없다. 0x38 처리는 root PFN 덮어쓰기뿐이고 0x44는 목록 주소 기록뿐이다. 30 s에 해당하는 상수는 호스트에 3개 있으나(exec 펜스 hard limit 30000 ms, swap 복사 hard limit 30000 ms, 레거시 draw 펜스 30 s) 셋 다 "미완료 GPU 작업의 나이"가 기점이고, 공백 중 미완료는 0이며 발동 흔적(`cq_hard_timeouts`, GPU FAULT 줄)은 전 런 0이다.
2. [확인] 공백은 11개 런에서 30,137~30,277 ms(폭 140 ms, 평균 30,214, 표준편차 41 ms)다. 24 MHz 틱 환산 30 s(720,000,000 = 0x2AEA5400)와 ns·ms 변형 상수는 Henge·lagfx 코드에 0건이다. 호스트 발 타이머라면 있어야 할 10 ms/100 ms 격자도 없다. 게스트 발이라는 근거는 "호스트에 기점·발동 흔적이 없고, 공백 끝 명령이 게스트가 발행한 ch1 0x43 exec"라는 것이지, 게스트 안의 30 s 타이머를 직접 본 것은 아니다 [추정].
3. [확인] stamp 셀은 task 주소공간에 있지 않다. 주소는 (BAR 0x1030에 쓴 ring_base_pfn << 14) + 채널번호×4(194146: 0x78e10000 + ch×4)이고 부팅 때 한 번만 정해진다. REDEFINE의 root 변경은 stamp 주소에 영향이 없다. 세대·소유권 개념은 없고 규칙은 "채널별 단조 증가, 게스트 판정은 >= target"뿐이다.
4. [확인] 5개 런(194146, 150709, 025725, 004042, 224230)에서 stamp_cell 기록 4,156~7,089건 전부 `cell == 명령 stamp`, 채널별 +0x100 단조, 읽기·쓰기 실패 줄 0, `cur != 이전 next` 불연속 0이다. REDEFINE 직후 첫 stamp(ch3 0x45600, ch2 0x83500)도 같은 ms에 정상 기록됐다. 호스트 stamp 경로의 결함 가설은 로그로 반증된다.
5. [확인] 0x20 operand는 REDEFINE되는 task id와 19/19 일치한다(15개 런, REDEFINE 대상 task 2, 4, 7; 직전 0x20 operand도 각각 2, 4, 7). 구현의 `tid = slot >> 1`을 따르면 직전 drop 대상은 task 1, 2, 3이 되어 0/19이다. 구현의 >>1 출처는 Henge 원본 pvg_metal.m의 같은 줄이고(설계 문서 없음), 같은 파일 안에서 0x25·exec·0x44는 task id 직접, 0x38과 0x20만 >>1이다.
6. [확인] 구현 기준 drop 대상 task 1은 부팅 후 exec·draw·remove가 한 번도 없는 task라 drop_task=0이다(최종 정리 2명령 전까지 전 런). [추정] operand가 task id(slot 단위가 아님)이면 정리 순서(task 2 객체 제거 -> unmap -> task 2 캐시 drop -> task 2 재정의, 마지막은 task 3 객체 제거 -> task 3, 4 drop)는 정상적인 주소공간 teardown/재생성으로 읽힌다. 구현 해석(task 1 drop)은 이 순서와 맞지 않는다. 판별은 HEAD의 g7-task-drop census 한 번으로 가능하다.
7. [확인] REDEFINE 처리에서 호스트가 게스트에 돌려주는 것은 일반 명령과 같은 stamp 셀+pending 비트+IRQ뿐이고 응답 페이로드는 없다(Henge 원본 pvg_lite도 0x38/0x44에서 응답 없음). 성공 런(025725)과 실패 런(004042, 150709, 194146)의 호스트 응답 차이는 로그에 없다. 차이는 전부 게스트 명령열(S2 발생 여부·시각, gap 2 길이)에 있다.
8. [확인, 신규] 194146은 S2가 S1 시작 후 약 1.2~1.8 s에 나온 뒤 0x22 unmap 12개로 끝나고 102 s 침묵한 런이다(기존 v2 표에 없던 데이터점). S2 지연 분포는 0.08~123 s가 되어 "S2가 빠르면 성공"은 더 약해진다.
9. 공백 발생 원인과 공백 이후 복구 실패는 독립 문제다. 공백은 호스트에 근거 있는 수정 후보가 없다. 복구 쪽에서 근거 있는 호스트 후보는 0x20 operand 해석 하나뿐이며, 효과는 (a) 옛 root 객체가 남는 것을 없애는 정리 문제에 한정되고 (b) 공백·검정 화면 해결을 기대할 근거는 없다.
10. 폴백·강제·VBL 주입·해제 차단·30 s 보정·타임아웃 임의 변경은 어느 항목에도 제안하지 않았다.

## 1. 30 s 관련 코드 전수 조사

### 1.1 방법과 범위

- 패턴: `30000`, `30000000`, `30 * 1000`, `30_000`, `30s`, `30 s`, `30ull/30LL`, `1000000000 * 30`, `0x7530`, `0x1c9c380`, `0x6fc23ac00`(30e9), `720000000`/`0x2aea5400`(24 MHz 틱), `NSEC_PER_SEC * 30`, `3e10`, `timeout`, `deadline`, `watchdog`, `hard_ns`, `HARD_TIMEOUT`, `_ms`/`_ns` 환경 변수 기본값.
- 대상: libapplegfx-vulkan/src·include 전체, Henge host/·devices/·core/·android/app/src 전체(.c .h .m .S .java).
- 한계 [미확인]: 환경 변수로만 지정되는 값은 코드 기본값만 봤다. 문자열 안의 한국어 설명·주석은 일부만 훑었다. 빌드에 포함되지 않은 코드의 도달 여부는 호출 관계(grep)로만 판정했다.

### 1.2 "30 s에 해당하는 상수와 사용처"

| # | 상수 | 위치 | 기점·용도 | REDEFINE 기점? | 공백 중 작동 가능? | 로그 증거 | 판정 |
|---|---|---|---|---|---|---|---|
| 1 | `LAGFX_A64CQ_DEFAULT_HARD_MS 30000ull` (`LAGFX_GPU_HARD_TIMEOUT_MS`로 변경 가능, 0=끔) | lagfx src/protocol/arm64_completion.c:53, 72~77, 229; arm64_completion.h:27, 145 | exec 펜스가 큐 머리에서 미완료인 시간(`c->t_head`, entry_ready 첫 미완 시점)이 30 s 이상이면 GPU FAULT로 실패 완료 | 아니오(미완료 exec/swap 복사의 나이) | 아니오: 공백 중 `cq_pending=0`, `held_exec_mask=0` | `cq_hard_timeouts=0`, `fault=0`, "GPU FAULT"/"hard timeout" 줄 0 (lagfx 로그 전 런), 발동했다면 이후 새 exec가 거부돼 공백 뒤 정상 exec(ch1 0x43 n=684)가 맞지 않음 | 불일치 |
| 2 | `sw_hard_ms` 기본 30000 | lagfx arm64_resources.c:2834~2838, 2856~2860 | 디스플레이 swap 복사 펜스 나이 (`m->sw_t0`) | 아니오 | 아니오(swap 복사 보류 없음) | "display-swap copy fence did not signal within" 0줄 | 불일치 |
| 3 | `30ull*1000*1000*1000` ns (`LAGFX_DRAW_FENCE_MS`) | lagfx src/vulkan/draw_record.c:327~340 | 레거시 draw 경로의 vkWaitForFences 상한 | 아니오 | 아니오: 호출자 draw_emit.c는 arm64의 0x20/0x43 경로(arm64_exec_*)가 아닌 x86식 exec 경로 | arm64 런의 draw는 `g7-draw`/arm64_exec_run 경로 | 해당 없음 |
| 4 | `RB_GAP_NS 30000000000ull` | lagfx src/vulkan/gpu_readback.c:16, gpu_readback.h:24 | LAGFX_GPU_READBACK=1일 때 마지막 표본 후 30 s면 후보를 표본에 추가 | 아니오 | 아니오(진단 표본 간격) | 194146은 readback 미사용 | 해당 없음 |
| 5 | 공백 판정 문턱 20000 ms, gapwatch 최소 10000/주기 2000 ms | redef_obs.c:70, gapwatch.h:23~24 | 관찰 줄을 찍는 기준(30 s가 아님) | 문턱 기점은 "마지막 명령" | 관찰 전용 | `g7-gap threshold 20000 ms` | 30 s 아님 |
| 6 | `HOLD_WINDOW_NS 10 s` | lagfx arm64_hold.c:15 | 요약 창 | 아니오 | 아니오 | - | 불일치 |
| 7 | `LAGFX_PIPE_DEFER_MS` 기본 120000, `LAGFX_PIPE_JOIN_MS` 40000 | lagfx arm64_exec_run.c:783~787, 1116 | 파이프 비동기 컴파일 지연 상한 | 아니오 | 아니오 | 194146 `g7-pipe-mode: pipe_async=0` (비동기 꺼짐) | 불일치 |
| 8 | `LAGFX_GPU_WAIT_MS` 기본 2000, 장벽 재시도 20000회(시간 아닌 횟수) | arm64_resources.c:317, 2679; Henge pvg_lite.c:1535~1541 | exec 펜스 한 번의 대기 상한, 장벽 대기 포기 횟수 | 아니오 | 아니오 | `barrier_timeouts=0`, `vk_wait_timeouts=0` | 불일치 |
| 9 | 표시 이벤트 60 Hz VBL 틱(주기 타이머) | Henge pvg_lite.c:1597~1620, display_events_tick(1711) | 게스트의 enable word bit0가 켜졌을 때만 | 아니오(주기, 기점 없음) | 해당 없음 | `run_display_events=OFF`, `run_vbl_exp=off`: 전 런 꺼짐 | 불일치 |
| 10 | 네트워크 30 s: `CONNECT_TIMEOUT_MS 30000`, `IDLE_MAX_NS 30 s`, `TCP_IDLE_MS 30000` | Henge host/curl_mbedtls.c:43, 333; host/dns_proxy.c:418; host/curl_last.h:51 | 게스트 네트워크 연결 타임아웃 | 아니오 | GPU 명령과 무관 | - | 해당 없음 |
| 11 | 진단 출력 30 s: g7_phase.h 출력 간격, g7_mem 1초 줄(루프 시작 후 첫 30 s), g7_watch 30 s 줄 | Henge host/g7_phase.h:51, ui_runner_vm_clone.c:918, 996, g7_watch.h:4 | 로그 출력 주기 | 아니오 | 게스트에 영향 없음 | - | 해당 없음 |
| 12 | (launcher) 쪽 Java: 상태줄 30 s, 재시작 대기 {2, 8, 30 s}, 중지 락 30 s, 네트워크 샘플 30 s, 읽기 타임아웃 30 s, 줄 수 상한 30000(시간 아님) | android/app/src 의 launcher·RomPrep 클래스(STATUS_EVERY_MS, G7RestartPolicy 등) | 앱 쪽 상태 보고·재시작 정책 | 아니오 | 엔진과 무관 | - | 해당 없음 |
| 13 | `usleep(30000)`·`sleep_ns(30 ms)`(= 30 ms) | Henge host/main.c:241, 260, 264; android cpp/mt_jni.c:367 | 키 입력 간격 등 | 단위가 ms | - | - | 단위 불일치 |
| 14 | 24 MHz 틱 환산 30 s = 720,000,000 = 0x2AEA5400, 30 s의 ns = 0x6FC23AC00, 30,000,000(= 0x1C9C380) | 전 소스 grep | - | - | - | **0건** | 해당 상수 없음 |
| 15 | WFI 1회 수면 상한 10 ms | Henge core/dispatch.c wait_for_interrupt, core/idlediag.h:13 | 엔진이 게스트 타이머를 놓치지 않도록 하는 상한 | 아니오 | 가상 시간은 정상(`g7-vtime ratio` 0.999999~1.000002) | WFI `no_timer=0` | 불일치 |

- [확인] 표의 1·2만 "30000 ms"이고 둘 다 기점이 미완료 GPU 작업이다. REDEFINE(0x38/0x44) 처리에는 이 값을 읽는 코드도, 시간을 기록하는 코드도 없다.
- [확인] 0x38 처리(channel_0_dispatcher.c `lagfx_define_host_task`)가 하는 일: task 항목 조회·생성, `entry->root_page_pfn = 새 root`, 로그. 같은 호출 안의 `lagfx_robs_redefine`(census·링 덤프 시동), `lagfx_diag_gapwatch_redef`는 관찰 전용이고 시간 대기·상태 전이를 만들지 않는다(둘 다 기본 꺼짐 또는 로그 전용). 0x44(`lagfx_define_task_lists`)는 목록 주소·길이 4개를 기록하고 `lists_set=true`로 바꿀 뿐이다.
- [확인] 호스트의 "상태 전이" 후보도 REDEFINE와 무관하다: 채널 hold(`LAGFX_PIPE_CHAN_HOLD`, `pipe_wait_mask`)는 파이프 비동기 컴파일이 켜져 있을 때만이며 194146은 꺼짐, 공백 중 `held_chan_mask=0x0 pipe_wait_mask=0`.
- [확인] 공백 중 호스트 상태(194146, g7-gpu-idle): `held_chan_mask=0x0 held_exec_mask=0x0 drain_depth=0 stamp_pending=0x0 display_cause_pending=0x0`, 링 ch1~4 rp==wp, `cq_pending=0`. 호스트가 쥐고 있는 미완료가 없다.

### 1.3 공백 길이(30,137~30,277 ms)와의 대조

| 런 | gap 1 (ms) | 직전 0x20 → 0x38 (ms) |
|---|---|---|
| 1797443845013 (025725) | 30,137 | 1,287 |
| 1797687750623 (224230) | 30,177 | 547 |
| 1797746829824 (150709) | 30,190 | 1,046 |
| 1797290000898 | 30,197 | 1,299 |
| 1797407586273 | 30,197 | 614 |
| 1797168149739 | 30,201 | 1,331 |
| 1797694842329 (004042) | 30,211 | 1,268 |
| 1797172031557 | 30,245 | 1,121 |
| 1797158991803 | 30,247 | 1,262 |
| 1797763306904 (194146) | 30,276 | 1,276 |
| 1797123021273 | 30,277 | 1,245 |

- [확인] n=11, 최소 30,137, 최대 30,277, 폭 140 ms, 평균 30,214.1 ms, 표준편차 41.0 ms. 기점은 0x44 처리 시각(0x38보다 3 ms 뒤), 끝은 첫 ch1 0x43 exec의 호스트 처리 시각이다.
- [확인] 호스트 코드 상수 30,000 ms와의 차이는 +137~+277 ms(+0.46~0.92 %)다. 상수 1·2가 만든 값이라면 "30,000 + 폴링 주기"에 모여야 하는데 폭이 140 ms다. 그런데 이 상수들은 애초에 발동하지 않았다(1.2 표).
- [확인] 기점 비교: `gap1 + (0x20 → 0x38 간격)`의 범위는 828 ms(30,724~31,552)로 gap1 단독 폭 140 ms보다 크다. 즉 공백의 끝은 0x20이 아니라 0x38/0x44에 더 가깝게 맞는다. 마지막 swap을 기점으로 하면 간격이 31.3~32.4 s로 폭 1.1 s라 더 나쁘다(기존 문서 확인값). gap1과 0x20→0x38 간격의 상관계수는 0.29(약함).
- [확인] 10 ms·100 ms 격자 검사: 끝 두 자리 모음에 규칙이 없다(mod 100 = 1, 11, 37, 45, 47, 76, 77, 77, 90, 97, 97). 끝 한 자리가 7인 값이 6개지만(우연 확률 약 0.3 %) 나머지 5개는 아니어서 격자로 볼 수 없다 [미확인: 의미 없는 우연일 가능성이 큼].
- [확인] 호스트 부하와 무관: 공백 동안 vCPU 사용률 37~97 %, 페이지 폴트 20배 차이, WFI 비율 6~50 %의 런들에서도 길이가 같다(기존 gap-vcpu-busy-analysis.md 4절). 가상 시간은 정상.
- [추정] "호스트 발 타이머라면 왜 전 런에서 140 ms 폭인가"의 답: 호스트 발이 아니다. 호스트에는 기점이 REDEFINE인 타이머가 없고, 같은 길이를 호스트 코드로 재현하는 상수도 없다. 140 ms 폭은 (REDEFINE 시점과 게스트 타이머 시작 사건의 간격) + (타이머 만료 후 첫 GPU 명령까지의 게스트 지터)로 설명 가능한 크기다.
- [확인] 게스트 발이라는 직접 근거: (1) 호스트는 0x38·0x44를 같은 ms에 완료하고 게스트 CPU가 같은 ms에 IAR·EOIR했다(194146 `last_pend=last_iar=last_eoir=+60838ms`, 기존 completion-irq-analysis.md 0절 2항). (2) 공백 끝 명령은 게스트 도어벨(ch1)이 일으킨 0x43이며 호스트가 만들 수 없다. (3) 공백 중 게스트의 gfx MMIO 접근 0회(`mmio_reads/writes` 6213/4187 고정)이므로 게스트는 호스트에 아무것도 묻지 않았다. 게스트 안의 어느 대기인지는 [미확인].
- [확인] gap 2는 24.6 s(004042), 32.0 s(224230), 95.3 s(025725), 102.1 s(194146), 105.0 s(150709)로 일정하지 않다. 30 s 고정 대기는 gap 1에만 해당한다.

## 2. REDEFINE 전후 완료 stamp 규칙

### 2.1 stamp 셀의 위치·주소 변환

| 항목 | 내용 | 근거 |
|---|---|---|
| 셀 위치 | 장치 FIFO 버퍼의 제어 영역(링 앞부분). 채널 n의 셀 = 기준 + n×4. "slot"은 채널 번호(stamp slot)이고 0x38/0x20의 task slot과는 다른 이름공간 | stamp.c:21~41, Henge pvg_lite.c 머리 주석 "stamp[channel] is at +4*channel", gapwatch.h:29 |
| 주소 | `lagfx_pfn_to_gpa(ring_base_pfn) + slot*4`, 쉬프트는 ring_page_shift(194146은 14) | state.h:806~822, stamp.c:41 |
| 확정 시점 | BAR 0x1030 쓰기 1회. 4개 런 모두 `doorbell: write off=0x1030`이 1줄이다(194146: ring_base_pfn=0x1e384 → 0x78e10000 = 0x1e384<<14) | 로그 77행 등 |
| 어느 task에 속하나 | 어느 task에도 속하지 않는다. task의 root PFN을 쓰지 않는다. 쓰기 경로는 `read_memory/write_memory` 콜백 → Henge `hv_phys_ptr(gpa)`로 물리 주소를 직접 사용한다 | pvg_lagfx.c:194~257 |
| 게스트 VA→PA 변환 | stamp 경로에는 없다. VA→PA 변환(`lagfx_arm64_task_translate`)은 task의 "현재" root를 읽어 매번 새로 걸으며(캐시 없음), exec 디코드·info 응답·표면 write-back에만 쓰인다 | arm64_exec_decode.c:30~80 |
| 쓰기 방식 | 4바이트 정렬 release store(앞선 표면 write-back이 게스트 vCPU에 먼저 보이도록) | pvg_lagfx.c:236~257 |
| 값 규칙 | `next = max(target, cur+1)`, 최소 1, 감소 없음(0 기록 금지). 게스트 판정은 `>= target`(wait가 stamp 이상이면 해제) | stamp.c:54, CLAUDE.md 30~31 |
| 세대/초기화/소유권 | 없음. 초기값 0("미기록"), 채널별 독립 카운터, 0x38·0x44·0x20 등 어떤 명령도 셀을 리셋하지 않는다. REDEFINE에서 셀을 건드리는 코드는 없다 | stamp.c, channel_0_dispatcher.c |

[확인] 코드 비고: stamp.c의 머리 주석과 기존 문서는 "ring_base_pfn << 12"라고 쓰지만 실제 계산은 ring_page_shift(14)다. 로그 값(0x1e384<<14 = 0x78e10000)이 14 쪽이 맞음을 보인다. 주석만 낡았고 동작 문제는 아니다.

### 2.2 로그 교차 확인

| 검사 | 194146 | 150709 | 025725 | 004042 | 224230 |
|---|---|---|---|---|---|
| stamp_cell 기록 수 | 4,156 | 4,795 | 7,089 | 5,662 | 4,929 |
| `cell == 이어지는 complete_stamp의 stamp`가 아닌 쌍 | 0 | 0 | 0 | 0 | - |
| 같은 slot에서 `cur != 직전 next` | 0 | 0 | 0 | 0 | 0 |
| 감소·정체(`next <= cur`) | 0 | 0 | 0 | 0 | 0 |
| 채널별 증가폭 | 모두 +0x100 | 모두 +0x100 | 모두 +0x100 | 모두 +0x100 | 모두 +0x100 |
| "stamp_cell… write/read failed", "no write_memory" 줄 | 0 | 0 | 0 | 0 | 0 |

- [확인] 게스트가 셀을 쓴 흔적이 없다(`cur`가 항상 호스트의 직전 값). 게스트가 발행하는 명령 stamp도 채널별로 +0x100씩 빠짐없이 증가한다(`cell == stamp`가 전수 성립하므로 건너뛴 stamp가 없다).
- [확인] REDEFINE 직후 처음 쓴 stamp(194146): ch3 0x00045600(0x38) `283904 -> 284160`, ch2 0x00083500(0x44) `537600 -> 537856`. 모두 직전 값 + 0x100이고 새 root와 무관한 주소(같은 0x78e10000 페이지)에 쓰였다. 공백 뒤 첫 exec(ch1 stamp 0x00021300)도 `135680 -> 135936`으로 정상.
- [확인] REDEFINE 시점에 root가 바뀌어도 영향을 받는 경로의 카운터는 정상이다: `root_wb_refused=0`, `lookup_root_refused=0`, `mirror_root_changed=1`, `a64_objects_recreated=2`, `g7-gpu-info failed=0`, `wbd_violations=0` (194146, 최종).
- [확인] 무관한 선행 흔적 1건: 194146·150709의 cboot 로그에 "gpa 0x1e388000 len 32: no RAM there"와 "gpa 0x1ffea000 len 32: no RAM there"가 각 2줄 있다. 부팅 직후 한 번이고 stamp 주소(0x78e10000)나 REDEFINE 시점이 아니다. 0x1ffea는 ring_shared_page_pfn이라 pfn<<12로 읽은 초기 탐색으로 보이나 [추정] 호출 지점은 확인하지 않았다.
- [추정] 게스트가 stamp를 읽는 곳: 게스트 커널 확장이 BAR 0x1030으로 알려 준 FIFO 버퍼 페이지의 제어 영역 셀을 자기 가상 주소로 읽고, 명령 stamp 이상이 되면 대기를 푼다(stamp.c 주석의 waitForStamp). 그 읽기는 호스트에서 보이지 않는다. 호스트 쪽에서 볼 수 있는 간접 증거는 IRQ 후 게스트의 0x1018 읽기(3,102회, IAR의 약 85 %)와 `stamp_pending=0x0`이다(기존 completion-irq-analysis.md).
- [확인] 아직 못 본 것: 공백 중 셀의 "게스트가 읽는 값". HEAD의 gapwatch(`LAGFX_GAPWATCH=1`, (launcher)의 "30초 공백 관찰")가 공백 동안 2 s마다 채널별 셀을 읽어 `(=last_stamp)` 여부를 찍는다. 이 시험은 아직 실행되지 않았다.

## 3. slot → task 변환 규칙

### 3.1 소스에서 확인되는 번호 체계

| 명령 | 인자 | 변환 | 위치 |
|---|---|---|---|
| 0x38 CmdDefineHostTask | `slot_index` | `task = slot_index >> 1` | lagfx channel_0_dispatcher.c:66~77, Henge pvg_lite.c:245~248(root 채널), 1280~1284(compute 채널) |
| 0x44 | `args[0] = task` | task id 직접 | pvg_lite.c:1286~1292 |
| 0x25 remove-object | `{task, ref}` | task id 직접 | Henge pvg_metal.m:2455~2460 |
| 0x43/0x45 exec | `{task, nres, nbuf}` | task id 직접 | pvg_metal.m 같은 곳 |
| 0x20 drop-task-cache | `args[0]` | `>> 1` (구현) | lagfx channel_compute_dispatcher.c:116~131, pvg_metal.m:2467~2469 |

- [확인] 구현의 `slot>>1`은 Henge 원본 pvg_metal.m의 `[r->tasks removeObjectForKey:@(args[0] >> 1)]`를 옮긴 것이다(코드 주석이 pvg_metal.m을 인용). 원본에서 `r->tasks`는 task id를 키로 쓰는 딕셔너리이므로(0x25는 `r->tasks[@(args[0])]`) 같은 딕셔너리를 0x25는 직접, 0x20은 >>1로 접근한다. 설계 문서·프로토콜 문서에 0x20 operand 의미를 정의한 곳은 없다. 기존 gap-after-redefine-2026-12.md도 "[untested]"로 남겼다.
- [확인] 0x38의 slot_index = 2×task는 로그로 확정된다: 같은 정의 직후의 0x44가 task id를 직접 싣는다(0x38 slot 2 → 0x44 task 1, 4 → 2, 6 → 3, 8 → 4; 12/8 런은 10 → 5, 12 → 6, 14 → 7까지). task 0만 root 채널에서 slot_index=1로 정의된다(flags 워드도 0x4로 다름).
- [미확인] "한 task에 slot 두 개(task×2 + 0|1)"의 의미. 0x38에서는 짝수 slot만 보이고(task 0의 1 제외), 0x20에서는 2, 3, 4, 7처럼 홀수가 나온다. 두 slot이 한 task에 대응하는 이유를 설명하는 소스·문서는 없다.

### 3.2 로그 패턴 (15개 런, REDEFINE 19건, `pairs.py`)

0x20 operand와 직후 REDEFINE되는 task:

| 구분 | 런 | REDEFINE task | 직전 0x20 operand | 0x20 → 0x38 간격 |
|---|---|---|---|---|
| 12/13~12/20 | 194146, 150709, 025725, 004042, 224230, 1797123021273, 1797158991803, 1797168149739, 1797172031557, 1797290000898, 1797407586273, 1797308361619 | 2 | 2 | 0.55~1.33 s |
| 12/8, 12/13 | 1797097304876 | 4, 7 | 4, 7 | 28.6 s, 17.3 s |
| 12/8, 12/13 | 1796976769138 | 4 | 4 | 87.6 s |
| 12/8 | 1796728842381 | 4, 7, 7, 7 | 4, 7, 7, 7 | 147.6, 41.8, 145.6, 96.6 s |

- [확인] REDEFINE 19건 전부에서 직전 0x20 operand = REDEFINE되는 task id다(관측값 2, 4, 7 세 종류). 구현 해석(>>1)이면 같은 19건의 drop 대상은 task 1, 2, 3(또는 4→2, 7→3)이라 REDEFINE 대상과 한 번도 겹치지 않는다(0/19). 대상이 floor(T/2)여야 하는 이유가 없으므로 [추정] 게스트의 0x20 operand는 slot 단위(2×task)가 아니라 task id 단위일 가능성이 높다. 단 직접 증명은 아니다(구현이 어느 쪽이든 게스트는 같은 값을 보낸다).
- [확인] 194146/150709 최종 정리 5명령: `0x25 task 3 ref 0xb` → `0x22` ×2 → `0x20 operand 3` → `0x20 operand 4`. operand를 task id로 읽으면 "task 3 객체 제거 → task 3 drop → task 4 drop"이고, 구현 해석이면 "task 3 객체 제거 → task 1 drop → task 2 drop"이다. 직전 remove 대상(task 3)과 첫 drop operand(3)의 일치는 앞 해석 쪽이 자연스럽다 [추정].
- [확인] 구현 해석에서 drop 대상 task 1은 0x44만 받은 뒤 exec·draw·remove가 한 번도 없다. 그 drop의 해제 건수(`obj_rel.drop_task`)는 최종 정리 직전까지 확인한 런(194146 등)에서 0이다. 게스트가 한 번도 쓰지 않은 task의 캐시를 task 2 REDEFINE 12개 런에서 매번 정리 요청한다는 읽기보다, 직후 REDEFINE될 task 2의 캐시를 정리한다는 읽기가 맞아 보인다 [추정].
- [확인] 구현 해석과 모순되지 않는 증거도 있다: 최종 정리 후 `obj_table live=0`, `drop_task=18`(194146)은 구현이 operand 4를 task 2로 풀어 task 2의 객체 18개를 비웠기 때문이다. 이것은 구현이 자기 규칙을 적용한 결과이지 게스트 의도의 증거가 아니다. 구분해서 읽어야 한다.

### 3.3 매핑이 틀렸다면 로그에 나타나야 할 모순 (반증 조건)

| 가설 | 로그에 나와야 할 것 | 실제 |
|---|---|---|
| H_sh: operand = slot (task = operand>>1) | drop 대상 task(1, 2, 3)가 직전까지 쓰이던 task이거나 해제 객체가 있어야 함. REDEFINE 대상(2, 4, 7)과의 수치 일치는 우연이어야 함 | task 1은 비활동 task(drop_task=0 반복). REDEFINE 대상과 operand 일치 19/19(>>1 대상과는 0/19). 지지하기 어려움 |
| H_id: operand = task id | drop 대상이 직전 teardown·직후 REDEFINE되는 task. 구현이 비운 task 1의 해제 건수 0이 반복됨 | 일치(19/19, task 3 remove → drop 3) |
| 판별 시험 | HEAD 빌드의 `g7-task-drop: slot=S task=T entry_live=… released_by_this_0x20[mirror=… render=… compute_kernels=…] live_before/after[…]` | 아직 실행 안 됨 (LAGFX_TASK_CENSUS 계열, redef_obs.c:443~) |

- [확인] 이 문서 시점의 로그(194146)는 114d667 빌드라 g7-task-drop 줄이 없다. 판별은 HEAD 빌드 런 1회로 가능하다: H_id가 맞다면 `slot=2 task=1`의 `entry_live=1 released=0 live_before=0`이 매 런 반복되고, 같은 런에서 REDEFINE 직전 task 2의 live mirror 객체는 이 drop에서 해제되지 않고 REDEFINE 후 `rebuilt`로 나타난다(194146: `replaced=1`, `mirror_root_changed=1`이 그 흔적).
- [확인] "task 2 객체 제거 후 task 1 캐시 drop"이 정상 주소공간 전환인가: H_id에서는 정상이다(teardown 후 같은 task의 캐시를 비우고 새 root로 재정의). H_sh에서는 task 1 drop이 앞뒤 사건과 연결되지 않는다. 호스트 쪽 영향은 어느 쪽이든 공백 중 없다(0x20은 0x38 약 1.0~1.3 s 전, 호스트는 공백 중 아무것도 하지 않는다).
- [확인] 구현 영향 범위: 0x20이 하는 일은 `active_objects.count=0`과 `lagfx_a64_exec_drop_task(tid)`(그 task의 mirror 객체·컴퓨트 커널·렌더 객체 해제)뿐이다. 잘못된 task를 비워도 객체는 다음 사용 때 게스트 메모리에서 다시 만들어지므로 화면 오류 원인으로는 약하다.

## 4. REDEFINE 이후 게스트의 기대와 호스트의 실제 응답

### 4.1 호스트가 돌려주는 것

| 명령 | 호스트 처리 | 게스트에 돌려주는 값 | 근거 |
|---|---|---|---|
| ch3 0x38 (task 2, 새 root 0x330b7) | root PFN 덮어쓰기, REDEFINED 로그 | stamp 셀 기록 + pending 비트 + IRQ(SPI 49). 응답 페이로드 없음 | stamp.c:70~101, Henge pvg_lite.c channel_command(0x38은 기록만 하고 return) |
| ch2 0x44 (task 2, 같은 목록) | 목록 주소·길이 기록 | 위와 같음 | channel_0_dispatcher.c:108~128 |
| 두 명령 모두 | 같은 ms 안에 완료 | 게스트 CPU가 같은 ms에 IAR·EOIR(194146 `last_iar=last_eoir=+60838ms`), 0x1018·0x1014 읽기 +2회, `stamp_pending=0x0` | completion-irq-analysis.md 0절 |

- [확인] "응답값"에는 상태 레지스터·세대 값이 없다. 0x38/0x44는 stamp 완료 외에 게스트가 기다릴 응답이 프로토콜상 정의돼 있지 않다 [추정: 코드·로그 어디에도 응답 필드가 없음].
- [확인] 호스트 응답의 런 간 차이는 없다. REDEFINE 처리 코드가 같고, 모든 런에서 0x38/0x44가 같은 ms에 완료됐고, cq 카운터·stamp 경로 카운터가 모두 정상이다.

### 4.2 성공 런과 실패 런의 REDEFINE 직후 명령열 (호스트 가시)

| 항목 | 025725 (복구) | 004042 (실패, 해체 없음) | 224230 (진행, 해체 없음) | 150709 (실패, 해체) | 194146 (실패, 해체) |
|---|---|---|---|---|---|
| gap 1 (REDEFINE → S1) | 30,137 ms → ch1 0x43 n=2196 | 30,211 → n=766 | 30,177 → n=1248 | 30,190 → n=1173 | 30,276 → n=684 (+91.052 s) |
| S1 (3 exec + 화면 제출 2 + 객체 제거 2) | 있음 | 있음 | 있음 | 있음 | 있음 (blit 17x23: `CopyFromBufferToTexture`, ref 9/10/14/21 사용) |
| S2 (ref 1 새 mapping + pipe 14/21/27 계열) | S1 시작 후 약 2.6 s | 약 25.4 s | 약 32.9 s | 없음(309 s까지) | **약 1.2~1.8 s (lagfx 시계, mapping 2 → 3)** |
| S2 직후 | gap 2 95,266 ms 끝에서 ch1 0x43 n=2202, 800x600 새 텍스처 | S2 후 침묵, gap 2 24,588 ms 이후 이 S2가 끝 | gap 2 32,041 ms 끝이 S2(ch1 0x43 n=1251) | gap 2 104,956 ms 뒤 해체 5명령 | S2 + `0x22` unmap 12개(+93.2~93.8 s) 후 102,121 ms 침묵 → 해체 5명령(+195.9 s) |
| 호스트 stamp 응답 | 정상·연속 | 정상·연속 | 정상·연속 | 정상·연속 | 정상·연속 |

- [확인] 025725와 실패 런들의 S1은 호스트에서 구분되지 않는다(같은 pipe 14/21, 같은 blit, 같은 제거 ref). 갈리는 것은 S2의 유무·시각과, 025725에서만 gap 2 끝(약 95 s)이 새 800x600 콘텐츠 exec이고 나머지는 해체 또는 침묵이라는 점이다(S1/S2 상세와 rebuilt·해체열 분석은 redefine-recovery-divergence-v2.md, cleanup-precursor-analysis.md).
- [확인] 194146 추가 사실(이 문서에서 새로 확인): S2는 S1 시작 후 1.2~1.8 s에 나왔으므로(swap #43 +92.281 s, #45 +92.839 s, #46 +92.909 s 사이; S2 첫 exec의 `arm64-dump mapped task=2 ref=1 mapping=3`가 swap #44 직후), "S2가 빨리 나오면 성공"이라는 읽기는 성립하지 않는다(S2 지연 0.08, 0.97, 약 1.2~1.8, 2.6, 9.5, 18.3, 25.4, 32.9, 약 123 s; 025725만 이후 콘텐츠가 재개).
- [확인] 호스트에서 025725와 실패 런을 가르는 신호: 025725만 `obj_rel.replaced=3`(rebuilt ref 17, 81, 138), 그러나 165306·222846·232711도 rebuilt 1건이 있고 S1 이후 렌더가 진행돼 생긴 것이라 v2 3.2절이 "복구 조건 아님"으로 정리했다. 0x25 removed 값은 구조상 항상 0이다.
- [미확인] 게스트가 REDEFINE 후 기대하는 것 중 호스트가 주지 않은 것. 로그에는 호스트 거부·실패·오류가 없고(`unknown_commands=0`, `submit_failed=0`, `device_lost=0`), 응답이 정의된 명령은 모두 응답됐다(`g7-gpu-info replied=306 noreply=0`).

## 5. 수정 후보와 반증 시험 (공백과 복구 실패는 독립 문제)

### 5.1 문제 A: 공백(30 s)의 발생 원인

- 호스트 쪽 수정 후보: **없음**. 근거가 없다. 호스트에는 기점이 REDEFINE인 타이머가 없고(1절), 공백 중 호스트는 미완료를 쥐고 있지 않으며(1.2절 마지막), stamp·IRQ 경로는 결함이 반증됐다(2절).
- 반증 가능한 시험(관찰 전용, 새 코드 없음):
  1. `LAGFX_GAPWATCH=1` ((launcher)의 "30초 공백 관찰"). 예측: 공백 중 모든 표본이 `cell=...(=last_stamp)`, `pend=0x0`, `last_mmio age_ms`가 공백 길이만큼 증가. 하나라도 `(!=last_stamp)`이면 "호스트 stamp 경로 정상"이 반증된다. 이 예측이 맞으면 호스트 원인 후보는 소거된다.
  2. 호스트 부하가 다른 같은 흐름의 런들(이미 11개)에서 공백이 30.1~30.3 s로 같다는 사실로 "호스트 지연이 공백을 만든다"는 반증이 이미 성립한다. 추가 시험 불필요.
  3. 기존에 제안된 T1(vCPU 문맥) 계열은 게스트 쪽 사건 규명용이며 이 문서에서 새 근거를 얻지 못했다.
- 제외(요구에 따라 제안하지 않음): 30 s 보정, hard limit 값 변경, VBL 주입, 폴백, 강제 진행.

### 5.2 문제 B: 공백 이후 복구 실패

- 호스트 가시 차이가 없다(4절). 따라서 "호스트가 복구를 막는다"는 근거는 없다.
- 근거 있는 호스트 후보는 한 개다.
  - 후보 B1: 0x20 operand 해석 정정. 근거: operand = REDEFINE task id가 19/19(3.2절). 전제: HEAD의 g7-task-drop census 런 1회로 `slot=2 task=1`의 `entry_live=1 released=0 live_before=0`이 반복되는지 확인한 뒤에만 고려한다.
  - 반증 시험: (a) census에서 task 1에 해제 객체가 있으면(`released>0`) H_sh 쪽이 지지되어 후보 철회. (b) 후보 적용 후 같은 흐름에서 REDEFINE 직전 0x20이 task 2 mirror 객체를 해제하고(`released_by_this_0x20[mirror>0]`), REDEFINE 뒤 `replaced=0`, `mirror_root_changed=0`이어야 한다.
  - 기대 효과 평가: 공백·검정 화면의 해결을 기대할 근거는 없다. 이 정정은 옛 root 객체가 mirror에 남는 정리 문제(194146의 `replaced=1`)에 한정되고, rebuilt가 복구 조건이 아님은 이미 확인됐다(v2 3.2절). 효과 없음이 결과로 나와도 후보는 반증되지 않는다(공백은 게스트 발이므로). 따라서 "정합성 정정"으로만 분류한다.
- 후보로 쓰지 않는 것(근거 없음): stamp 규칙 변경(2절에서 결함 없음), root 변환 변경(REDEFINE 뒤 새 root 변환 정상, `root_wb_refused=0`), 타임아웃·hard limit 값 조정, 해체 5명령의 처리 변경(해체는 호스트 보류 때문이 아님: ring 비어 있음, pending 0).
- 기존 문서의 보류 항목은 그대로다: 해체열이 게스트 종료 동작인지(081320은 해체 뒤에도 S2가 나옴), S2를 일으키는 게스트 사건, 150709·232711·194951에서 S2가 관측창 안에 없는 이유 [미확인].

## 6. 한계

- 모든 "게스트 발" 서술은 호스트 로그에서의 소거와 단일 호스트 관측에 근거한다. 게스트 내부 타이머의 존재는 직접 보이지 않는다.
- 0x20 operand 의미(H_id)는 상관(19/19)에 근거한 추정이며 호스트 로그만으로는 확정되지 않는다. HEAD 빌드의 census가 첫 직접 증거다.
- 194146의 S2 시각(1.2~1.8 s)은 lagfx 시계로 swap 줄 사이에서 구간 추정한 값이다. S2 첫 exec 줄에 시각이 없다. mono 시계로 정밀화하려면 export의 dump/index.txt가 필요하다(194146 export에 있는지 이번에 확인하지 않았다).
- 12/8·12/13 런(1796728842381, 1797097304876, 1796976769138)은 다른 흐름(task 4, 7 REDEFINE, REDEFINE 뒤 ≥20 s 공백 없음)이라 공백 길이 표에서 제외했다. 0x20 operand 비교에만 사용했다.
- 환경 변수로 바뀌는 기본값은 이번 런들의 `g7-run-config`/로그 줄로 확인한 항목만(pipe_async=0, display_events=OFF, vbl_exp=off) 단정했다.

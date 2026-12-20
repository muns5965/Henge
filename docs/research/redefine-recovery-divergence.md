> **정정됨**: 이 문서의 일부 결론(해체열 7개, gap 2 끝에서 갈림, 복구 런 전용 rebuilt)은 오류였다. redefine-recovery-divergence-v2.md 를 따를 것.

# 검정 이후 새 화면 명령 미발생 — 분기점 분석 (호스트 전용, 원인 단정 없음)

표기: [확인]=로그·인덱스에서 직접 확인, [추정]=확인된 사실로부터의 해석, [미확인]=현 데이터로 판별 불가.
대상: 성공 run 20261217-025725-013(lagfx 1797443845013), 실패 run 20261220-004042-329, 20261220-150709-824. 보조: 224230, 165306, 222846, 231411, 081320, 232711 등.

## 0. 데이터 한계
- [확인] "diag cmd" 줄은 표본(약 4800개 중 약 528개). gap 구간의 "compute: 0x.." 줄만 명령별 기록.
- [확인] 정점 데이터가 없다. SimpleColor draw가 무엇을 그렸는지(검정 quad 여부)는 단정 불가. CLEAR 명령과 셰이더 종류만 확인 가능.
- [확인] g7-gap-draw의 "viewport 0x0"은 기존 문서상 로그 표기 아티팩트.
- [추정] 셰이더 이름은 pso ref를 시간순 매핑한 것이며 ref 재사용 때문에 근사.
- [미확인] 클론 디스크 상태 이력(run_clone_origin 기록 없음).

## 1. 첫 REDEFINE 이후 시간 정렬표

| 항목 | 025725 (성공) | 004042 (실패) | 150709 (실패) |
|---|---|---|---|
| REDEFINE(task2) | +58.457 s (0x241f0→0x3764a) | +75.129 s (0x3823c→0x33233) | +74.634 s (0x30288→0x2809a) |
| 직전 drop-task-cache slot=2 | 있음 | 있음 | +73.588 s |
| gap 1 | 30,137 ms | 30,211 ms | 30,190 ms |
| gap 1 종료 | ch1 0x43 n=2196, +88.595 s | ch1 0x43 n=766, +105.340 s | ch1 0x43 n=1173, +104.825 s |
| gap 1~2 사이 | S1 후 약 2.6 s 뒤 S2 (swap #150~153, exec 2196/2198~2201) | S1 (swap #35/#36, exec 766/768) | S1만 (swap #216/#217, exec 1173/1175) |
| gap 2 | 95,266 ms | 24,588 ms | 104,956 ms |
| gap 2 종료 | ch1 0x43 n=2202, +186.659 s | ch1 0x43 n=769, +130.809 s | ch2 0x25 n=1369, +210.675 s |
| gap 2 이후 | 새 렌더 재개(아래 2절), swap #154~157 | S2(exec 769~771, swap #37/#38) 후 무명령, VM 종료(299 s)까지 | 7명령 해체열 후 침묵 |
| 마지막 명령 | 이후 gap 3(296.8 s)·gap 4(216 s)로 이어짐 | 0x25 remove ref 0x18 (+130.867 s) | drop-task-cache slot=4 (+210.693 s) |

공통 패턴 [확인]: gap 1 직후 S1/S2 명령열은 세 run에서 동일하다.
- S1: SimpleColor 패스(rt_ref 9, clear 0,0,0,0, 1920x1080, draw v=6, pipe 14) → Uber(pipe 21) → 0x25 remove ref 0xa → swap, op 0x0a, swap → 0x25 remove ref 1.
- S2: SimpleColor+Uber(rt_ref 1) → 0x25 remove 0xa → swap → SimpleColor(rt 9) → SimpleTexture(pipe 27/149, v=24) → 0x25 remove 0xa, 0x22, swap → 0x25 remove 0x18, 0x22.
- gap 1 이후 콘텐츠 합성 draw는 세 run 모두 0건.

gap 2 종료 서명 [확인, 9개 run 중]:
- 7명령 해체열(ch2 0x25 task=3 ref=0xb 제거 → ch3 0x22 unmap x2 → ch3 0x20 drop-task-cache slot=3 → slot=4): 150709, 165306, 222846, 231411, 081320, 232711.
- ch1 0x43 재개: 025725(95.3 s), 004042(24.6 s), 224230(32.0 s, S2 후 침묵).
- REDEFINE에서 장기 gap 종료까지: 150709 136.0 s, 165306 136.3 s, 231411 135.8 s, 081320 135.7 s, 232711 128.0 s, 025725 128.2 s, 222846 123.4 s. [추정] 게스트 측 데드라인은 성패와 무관하게 비슷하고, 그 시점에 무엇을 내보내느냐가 갈린다.
- exec20(drop-task-cache) 총수: 025725·004042·224230 =1, 150709·081320 =3. task 3 ref 0xb는 어느 run에서도 해체열 이전에 제거되지 않는다. 추가로 223732도 exec20=1·해체열 없음, 오래된 194951은 해체열 있음(3).

## 2. 성공 run의 재시작 지점
- [확인] 025725 gap 2(95,266 ms) 종료 명령은 ch1 0x43 n=2202. 직전 명령열은 S2 말미(0x25 remove 0x18 → 0x22).
- [확인] exec 2202가 첫 콘텐츠 합성 패스: pass 1779, rt_ref 24, 800x600, load dont-care, 약 32 draw(SimpleColor pipe 29, TimgA2S1Xhfcu_IsrcM0 pipe 32, VfxXgh+A2Xghfc pipe 38, TimgA2Xhfc_IsrcN3Oc3mtc4nlnlnl pipe 46 등). g7-focus-stat상 task=2.
- [확인] 이후 exec 2203~2213에서 그림자 블러, ShadowComposite, 802x602 패스. swap #154~157은 +188.160/188.565/188.804/189.073 s(매핑 2,1,2,1), gap 종료 후 1.5~2.4 s.
- [확인] cboot BLACKWATCH: 검정 94.15~189.87 s, 종료 시 nonblack_ppm 230128(800x600 창 ≈ 23.1%). 즉 800x600 창이 검정 배경 위에 나타남.
- [확인] 재시작 후 렌더가 REDEFINE 이전에 만든 객체를 사용: "rebuilt: object built under root_pfn=old" 이벤트(ref 17, 81, 138; old 0x241f0, task root 0x3764a). obj_rel replaced=3. 004042·150709는 replaced=0, rebuilt 이벤트 없음.
- [추정] 성공 run에서는 REDEFINE 이전 객체가 새 루트에서도 살아 있었다. 이것이 원인인지는 [미확인].

## 3. 실패 run 마지막 명령열과 객체 수명
150709 (+210675 부근) [확인]:
1. ch2 0x25 remove-object task=3 ref=0xb (+210.675)
2. ch3 0x22 unmap x2 (+210.678)
3. ch3 0x20 drop-task-cache slot=3 (task 1로 로그), slot=4 (task 2로 로그) (+210.693)
이후 침묵. 호스트는 ring rp==wp, pending=0, held_chan_mask=0, gpu_faulted=0, holds_total=0, irq_raised=명령 수(4795). 따라서 draw 부재는 호스트 보류 때문이 아님 [확인]. 게스트 타이머(g7-wfi)는 계속 발화하므로 정지 상태도 아님 [확인]. slot→task 매핑(slot/2)은 [추정].

객체 수명 [확인]:
| | task 1 remove | task 2 remove | task 3 remove | obj_table | 비고 |
|---|---|---|---|---|---|
| 150709 | 0 | 450 (REDEFINE 전 448, gap 사이 2) | 919 (전 918 + 해체열 1) | live 17→22(gap2)→0 (created 1384/destroyed 1384) | drop_task=21, replaced=0 |
| 025725 | - | 557(전)+5(gap 사이)+16(gap 2 후) | 1224 | live 12→18→66 (created 1860) | drop_task=0, replaced=3 |
| 004042 | - | 466(전)+2+3 | 1224 | live 6→11→13 | replaced=0 |
- task별 생성 수는 로그에 없다 [미확인].
- 004042는 gap 2 이후 S2까지 진행한 뒤 무명령. 025725와 달리 후속 0x22 unmap 없이 0x25 remove 0x18에서 끝남 [확인].
- drop_task 객체 파괴 수: 165306 19, 222846 19, 231411 23, 150709 21, 025725/004042/224230 0 [확인]. 해체열이 있으면 drop_task가 크다.

게스트 CPU (gap 2 중) [확인]: 025725 약 10~18%, 150709 20→10% 후 해체 뒤 약 3%, 004042 53~65% 활성. 입력 INJECT: 025725 857줄, 004042 946, 150709 4줄(입력 없음), 231411 814(해체됨). 입력량은 성패를 가르지 않는다 [확인].

## 4. 셰이더 종류 비교 (콘텐츠 합성 draw 유무 기준)
| 시점 | 150709 | 025725 | 004042 |
|---|---|---|---|
| gap 1 직전 마지막 렌더 | exec 1172: pipe 103 Tc3xA2Xhfcu_Isrc(scissor 692,450,132,180)+pipe 92 TimgA2Xhfcu_Isrc, 콘텐츠 합성 있음 (draw 2) | exec 2195: pipe 109 Tc3xA2Xhfcu_Isrc + pipe 96 TimgA2Xhfcu_Isrc, 있음 | exec 762/764: 다수 Timg/A2Xhfcu, 이후 exec 765 SimpleTexture |
| gap 1 직후 | exec 1173 SimpleColor(pipe 14, rt_ref 9), exec 1175 Uber(pipe 21): 없음 | 동일 패턴: 없음 | 동일: 없음 |
| gap 2 직후 | 해당 없음(해체) | exec 2202: 있음(약 32 draw, 800x600) | exec 769~771 S2: 없음(SimpleColor/SimpleTexture) |
| 검정 프레임 해시 | 6ef8c7495ffbadef (88 ppm, 커서) | 9b83c7da8cb49fbb (0 ppm) | 9b83c7da8cb49fbb (0 ppm) |
- [확인] 224230: exec 1244~1247 콘텐츠 합성 → 1248 SimpleColor, 1250 Uber (같은 전환).
- [확인] gap 1 직전에는 콘텐츠 합성, 직후에는 draw 수와 무관하게 SimpleColor/Uber/SimpleTexture뿐. draw 수(2 vs 6)가 아니라 콘텐츠 합성 유무가 갈린다.

## 5. 최초 분기 후보
| # | 후보 | 상태 |
|---|---|---|
| A | gap 1 직후 콘텐츠 합성 draw가 사라지는 지점: REDEFINE 직후 게스트가 내는 draw가 모든 run에서 동일(S1/S2 6 draw=3 프레임). 이 단계에서는 성패 차이 없음 | 확인(공통), 원인은 미확인 |
| B | gap 2 종료 시점에 해체열을 내느냐(150709 등 6개 run) ch1 0x43을 재개하느냐(025725, 004042, 224230). REDEFINE 후 경과 시간은 거의 같음 | 확인(서명), 이유는 미확인 |
| C | 재개 후 새 콘텐츠 패스가 나오느냐: 025725만 exec 2202에서 나옴. 004042는 S2 후 무명령 | 확인 |
| D | 성공 run에서만 REDEFINE 이전 객체 재사용(replaced=3, rebuilt 3건) | 확인(차이), 인과는 추정 |
| E | task 3 ref 0xb와 slot 3/4의 수명: 해체열에서 처음 제거됨. 게스트 측 해당 객체/프로세스 생애주기와 연관 가능성 | 추정(프로세스 종료로 단정 불가) |
| F | 빌드 차이: 025725는 Henge 633c6e1b/lagfx fe962cf0, 12/20 run은 2544c245/55de6f14. gpu-options 플래그는 동일 | 확인(차이), 영향 미확인 |
| G | 입력·호스트 상태 | 입력량은 비판별, 호스트 보류 없음 — 후보 아님(확인) |

## 6. 다음 APK 로그 제안 (설계만, 구현 아님)
1. 첫 REDEFINE 이후 모든 명령을 표본 없이 기록(op, ch, slot→task, stamp), gap 시작/종료/VM 종료 시 최근 N개 명령 링 덤프.
2. task별 객체 census(생성/제거/live, ref·type 목록)를 REDEFINE, gap 시작/종료, 해체열 시점에 기록. drop-task-cache의 파괴 수를 slot/task별로 분리.
3. gap 중 게스트 vCPU의 TTBR0/ASID → task root_pfn 히스토그램(게스트 어느 주소공간이 실행 중인지).
4. 채널별 IRQ·stamp-cell 확인 지연.
5. ch4 디스플레이 명령(0x04/0x09/0x0c)과 호스트 응답 기록.
6. 클론 디스크 상태 해시를 시작 시 기록.
7. gap 이후 패스의 정점·상수 필수 캡처 예산(최신 빌드의 gap 캡처 예약 활용 여부 확인).

---
## 보고 형식 (6단계)
**이번 작업 결과**: 위 1~6절. 호스트 로그 분석만 수행.
**검증 상태**: 구현/호스트 테스트/CI/기기 검증 모두 해당 없음(분석 전용). 기존 기기 로그 근거.
**아직 하지 못한 것**: 분기 원인 규명, 정점 데이터 기반 SimpleColor 내용 확인, task별 생성 수.
**전체 남은 개발 작업**: (제품 상태는 이 분석 범위 밖, 코디네이터 원장 참조.)
**다음 작업**: 6절 로그 항목 설계 검토.
**사용자 기기 시험**: 이번 분석은 불필요. 로그 보강 APK 이후 필요.

# 입력 큐 정책 개선: 작업별 로그, 절대 경로 동결 판정, 큐 가득 참 병합, 오래된 클릭 폐기

대상 코드: host/input_inject.c / host/input_inject.h, 앱 G7CloneBoot.java(거부 파싱). 근거 분석: docs/research/input-queue-latency-analysis.md (런 20261220-194146-904).
표기: [확인] = 이 변경의 호스트 시험(tests/test_input_inject.c)과 JVM 시험으로 확인 / [추정] = 로그 분석에서 이어진 해석 / [미확인] = 기기에서 아직 검증되지 않음.

범위 밖(이 문서가 주장하지 않는 것): 입력 지연은 Hello 정지(GPU 명령 공백)의 원인이 아니다(분석 문서 3.4). 이 변경은 입력 경로의 정체와 거부 표시만 다룬다. 입력 개선이 부팅 장애를 고친다는 주장은 하지 않는다.

## 1. 바뀐 것 요약

| 항목 | 기본값 | 끄는 방법 | 정상 게스트에서 동작 변화 |
|---|---|---|---|
| A. 작업별 로그 (`INJECT: JOB ...` 한 줄, 요약 `JOBSUM`) | 켜짐(줄 상한 600) | `G7_INJECT_JOBLOG_MAX=0` | 없음(로그 줄만 추가) |
| B. 앱: `refused:` 파싱 | 항상 | (앱 코드) | 없음(표시만) |
| C1. 절대 경로 동결 판정 | 켜짐, 5회 | `G7_INJECT_ABS_FREEZE=0` | 없음(피드백이 목표에 맞거나 움직이는 한 발동하지 않음) |
| C2. 큐 가득 참 시 오래된 이동 폐기 | 켜짐 | `G7_INJECT_QUEUE_MERGE=0` | 없음(큐가 가득 차야 발동) |
| C3. 오래된 클릭 폐기(stale) | 꺼짐(0) | `G7_INJECT_STALE_MS=<ms>`로 켬 | 없음(꺼져 있음) |

환경변수는 `HV_` 접두를 먼저 보고 없으면 `G7_` 접두를 본다(클론 러너가 HV_* 를 지우므로 기기에서는 G7_ 를 쓴다). 숫자가 아닌 값·빈 값은 기본값 유지.

## 2. 작업별 입력 로그 (요구 A)

형식(한 줄, 러너가 기존 INJECT 줄처럼 `ui_runner_vm_clone INJECT: ` 접두와 카운터를 붙임):

```
JOB id=7 kind=click q_ms=72703 start_ms=74548 down_ms=77158 up_ms=77218 wait_ms=1845 resends=6 end=frozen depth=2 fb=1471,342 target=975,989
```

- `q_ms` 큐 등록 시각, `start_ms` 처리 시작, `down_ms` 첫 버튼 DOWN, `up_ms` 마지막 UP, `wait_ms`=start-q, `resends` 위치 보고 재전송 횟수, `depth` 등록 시 앞서 있던 작업 수(실행 중 포함), `fb` 마지막 게스트 포인터 피드백(없으면 none), `target` 요청 좌표. 시각은 호출자 시계(러너는 ms)이고 -1은 일어나지 않음.
- `end`: `exact`(피드백이 목표와 일치) / `timeout`(2.5 s 기한까지 불일치) / `frozen`(동결 판정) / `dropped`(병합·폐기·중단된 대기 작업) / `refused`(큐 가득 참 등으로 거부) / `stale`(대기 시간 초과로 실행 안 함). 추가 값: `unverified`(신뢰할 피드백이 없어 판정 불가), `strict-skipped`(strict 모드 무클릭), `aborted`(실행 중 abort), `done`(키 등 검증할 것이 없는 작업).
- 폭주 방지: 상세 줄은 실행당 최대 `G7_INJECT_JOBLOG_MAX`(기본 600)줄, 그중 이동은 1/4까지. 깨끗한 이동(exact, 재전송 0)과 병합된 이동은 줄 없이 세기만 하고 64건마다 `JOBSUM exact=.. timeout=.. frozen=.. dropped=.. refused=.. stale=.. | merged_moves=.. dropped_moves=.. frozen_jobs=.. stale_dropped=.. refused_full=..` 한 줄을 쓴다. 상한에 닿으면 `JOB-LOG: N detailed job lines written` 한 줄.
- cboot 2 MiB 상한 [확인-소스]: 앱 G7CloneBoot.put() 은 상한(MAX_LOG_BYTES) 이후 일반 줄을 버리지만 `ui_runner_vm_clone INJECT` 로 시작하는 줄은 입력 예산(키 256 KiB, 포인터 768 KiB)에 따로 기록한다. JOB/JOBSUM 줄은 이 접두라서 일반 줄로 사라지지 않는다. 키 작업의 JOB 줄(kind=key/keydown/keyup)은 키 예산으로 분류하도록 `inputKeyLine`을 고쳤다(시험 있음). 입력 예산 최대 합계(9 MiB)는 변하지 않는다. 예산 크기 대비 JOB 줄(약 200바이트)은 상한 600줄이면 약 120 KB.
- 기기 1개 런(20 클릭 + 400 이동) 기준 예상: 클릭 20줄 + 비정상 이동 일부 + JOBSUM 약 6줄. [추정]

## 3. 절대 경로 동결 판정 (요구 C1)

문제 [확인-소스]: `hv_touch` 의 동결 판정(HV_TOUCH_STALE_STEPS)은 상대 폐루프 `hv_touch_tick` 안에서만 돌고, 절대(태블릿) 작업 중에는 호출되지 않아 `FROZEN` 줄이 0건이었다.

규칙:
1. 절대 작업(click/down/move)이 위치 보고 후 설정 대기(20,40,80,160,320 ms 백오프)가 지날 때마다 피드백을 본다. 신뢰할 수 있는(confirmed) 피드백이 목표에서 6 px 넘게 떨어져 있고, 직전 확인과 정확히 같은 좌표이면 동결 관측을 1 올린다. 좌표가 한 번이라도 달라지면 1로 되돌린다(느리지만 살아 있는 게스트는 확인 사이에 포인터를 움직이므로 동결이 아니다).
2. 연속 `HV_INJECT_ABS_FREEZE_N`(5)회 같은 좌표이면 동결. 백오프 합계로 약 0.62 s. 이때 피드백 대기를 중단하고 버튼 DOWN/UP을 보내며 `guest pointer feedback FROZEN at X,Y over N position reports` 와 `end=frozen` 을 기록한다. 이동 작업은 `move_done_FROZEN` 으로 끝낸다.
3. 동결 좌표는 기억한다. 그 좌표에서 피드백이 움직이지 않는 동안 뒤 작업은 `HV_INJECT_ABS_FROZEN_REPEAT`(2)회 확인(재전송 1회, 약 60 ms)만으로 동결을 판정한다. 피드백이 다른 좌표로 바뀌면 기억을 지운다. 이 기억이 있어야 동결 구간에서 작업당 비용이 2.6 s에서 약 60 ms로 내려가 큐가 포화되지 않는다.
4. strict 모드는 그대로다: 동결이어도 클릭하지 않고(`strict-skipped`) 위치 보고 재전송 규칙도 그대로.
5. 게스트가 보낸 보고서 순서는 FIFO로 보존된다: 버튼 DOWN은 항상 위치 보고 뒤에 나가므로, 게스트가 회복하면 위치 → 버튼 순서로 처리된다. 즉 동결 판정으로 일찍 보낸 클릭은 "위치 보고를 보내지 않고" 누르는 것이 아니다. 단, 게스트가 정지한 동안 그 위치로 포인터가 갈지, 버튼이 어느 화면에 닿을지는 [미확인].

위험: 일시적으로 0.6 s 이상 같은 값을 유지하다가 되살아나는 게스트(기존 문서의 "a stalled device lock can take seconds")에서, 이전에는 최대 2.5 s까지 기다렸다가 맞는 위치에서 눌렀을 클릭이 0.62 s에 나간다. 위치 보고가 먼저 큐에 있으므로 게스트가 회복하면 위치 반영 후 버튼이 처리되지만, 이 순서 의존은 기기에서 확인되지 않았다. 문제가 있으면 `G7_INJECT_ABS_FREEZE=0` 으로 원래 동작.

## 4. 큐 가득 참 병합 (요구 C2)

- 큐(16칸)가 가득 찬 상태에서 새 입력(click/key/down/up/move)이 오면, 대기 중인 가장 오래된 `move` 하나를 제거하고(뒤 작업이 한 칸씩 당겨져 나머지 순서 유지) 새 입력을 받는다. 클릭·키·down·up 은 절대 제거하지 않는다. 클릭은 DOWN→UP 이 하나의 작업이므로 중간에서 끊길 수 없다. 사용자가 명시한 `down`…`up` 쌍도 그대로다(`up` 은 기존대로 가득 차도 거부되지 않음).
- 큐가 클릭·키로만 가득 차 있으면 새 클릭·키는 기존대로 거부(`refused: queue full`, JOB 줄 `end=refused`)한다. 새 `move` 는 거부하지 않고 즉시 버린다(`dropped`, 응답은 accepted 이지만 "accepted, then dropped at once" 문구). 이동은 뒤따르는 클릭이 자기 위치를 싣기 때문에 잃어도 의미가 같다.
- 이미 있던 병합 두 가지(진행 중 이동 retarget, 큐 꼬리 이동 교체)는 그대로이며 이제 `merged_moves` 로 센다.
- `G7_INJECT_QUEUE_MERGE=0` 이면 이전처럼 가득 참 = 전체 거부.

## 5. 오래된 클릭 폐기 (요구 C3): 구현했으나 기본 꺼짐

- `G7_INJECT_STALE_MS=<ms>`(기본 0=끔). 켜면, 큐에서 이 시간보다 오래 기다린 클릭/더블클릭은 실행하지 않고 `STALE: ...` 줄과 `JOB ... end=stale` 로 기록한다. 앱은 이 JOB 줄을 `입력 거부됨`으로 표시한다(REJECTED/refused 와 같은 경로). 키·down·up·이동에는 적용하지 않는다(down/up 쌍을 깨지 않기 위함).
- 기본값을 0으로 둔 이유: (a) 정당하게 느린 게스트에서 사용자가 누른 클릭을 잃을 수 있고, 어느 임계값이 맞는지 데이터가 없다. 런 194146 에서 실제 접수→DOWN 지연은 4.5~19.3 s 였고 그 지연의 대부분은 이 변경(C1, C2)으로 줄어들 것으로 추정되지만 [추정] 기기에서 확인되지 않았다. (b) 임계 10 s 를 기본으로 하면 런 194146 의 클릭 3,4번(13.4 s, 18.9 s)은 폐기됐겠지만 그 둘은 이미 정지한 게스트로 갔다. 반대로 게스트가 되살아나는 순간 오래된 클릭이 쏟아지는 위험(분석 문서 3.4 (b))은 실재한다.
- 권장: C1/C2 의 기기 결과를 본 뒤 `G7_INJECT_STALE_MS=10000` 을 기기 시험으로 켜서 판단. 이 값은 시험값이지 검증된 값이 아니다.

## 6. 앱 거부 표시 (요구 B)

`G7CloneBoot.rejectedInject(line)`: `INJECT-CMD: '...' -> REJECTED` 또는 `-> refused(: ...)`(queue full, machine not running, 문법 거부 포함), 그리고 `INJECT: JOB ... kind=click|key|down ... end=stale` 를 같은 경로로 `Run.injectRejected` 에 넣고 `injectRejectedCount` 를 올린다. 화면((launcher)의 입력 주기 갱신)은 기존 문구 "입력 거부됨(게스트에 전달되지 않음...)" 에 이번 실행 누적 건수를 붙인다(0.5 s 폴링에서 한 줄만 보이므로 건수로 누락을 막는다). "queued" 응답과 이동 stale 등은 거부로 보지 않는다. 화면 코드의 "클릭 x,y" 라벨 자체는 이 변경에서 건드리지 않았다(라벨은 러너 응답과 무관하게 찍히므로, 거부 표시가 별도 줄로 나온다). [미확인: 라벨 옆에 거부를 붙이는 UI 개선은 하지 않았다.]

## 7. 시험으로 확인한 것

- 기존 호스트 시험 전부 통과. 단 "영원히 불일치" 시험 2건과 "키·이동 교차로 큐 포화" 시험 1건은 옛 동작을 고정하므로 해당 시험에서만 `hv_inject_set_policy` 로 정책을 끄고 같은 단언을 유지했다(정책 변경이 의도한 차이).
- 새 시험: 정상 게스트와 "재전송 2회 후 응답하는 느린 게스트"에서 정책 켬/끔의 이벤트 순서·시각이 문자열 단위로 동일 / 동결 피드백에서 탭 10건이 거부 0건·순서 보존·약 1.5 s 에 배출(정책 끔: 2건 거부, 8건만 전달) / 피드백이 계속 달라지는 느린 게스트는 동결 아님 / 정확히 5회째에 동결 / 동결 기억 해제 / strict 불변 / 큐 가득 참 병합 켬·끔 / DOWN~UP 쌍 보존 / 클릭만 찬 큐에서 클릭 거부·이동 폐기 / stale 켬·끔 / 로그 상한·JOBSUM / refused·aborted·dropped JOB 줄.
- JVM: 거부 파싱(REJECTED, refused: queue full, machine not running, queued 비거부, stale JOB, exact/frozen/refused JOB 비거부, 이동 비거부)과 JOB 줄의 입력 예산 분류.

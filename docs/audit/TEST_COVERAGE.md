# TEST_COVERAGE — lagfx 호스트 시험 분류 (meson, /tmp/e-build 마지막 실행)

결과: 전체 359 = OK 331 / EXPECTEDFAIL 22 / SKIP 6 / FAIL 0. (testlog.json에서 직접 집계)

## 1. 기대실패 22개 — 전부 "변이(mutation) 민감도" 시험

제품 기능 실패가 아니다. 시험이 고의로 망가뜨린 구현을 잡아내는지 확인하는 `should_fail` 행이다.
(주의: `meson introspect --tests`는 should_fail을 0으로 보고했으나, 테스트 로그는 22개를 EXPECTEDFAIL로 기록했다. meson.build의 `should_fail : true` 줄(2229, 2247, 3897, 3901, 3917, 3932, 3945 부근)은 변수/루프로 생성되어 introspect 단순 집계와 맞지 않을 수 있다. 원인 확인은 미완.)

| 제품 기능 | 변이 시험 수 | 이름(요약) |
|---|---|---|
| AIR→SPIR-V struct-return helper | 8 | unit MUTATION 1–4, lavapipe MUTATION 1–4 |
| AIR→SPIR-V GEP chain | 4 | unit 1, lavapipe 1·2·3 |
| 제품 표 모듈 u3/u1/u8/u4/d32 참조 구현 | 9 | IGNORE_PREVIOUS, U1_NOSPLAT, U8_NOCLAMP, U3_NOVCOL, U4_SWAP, U4_NOFW, D32_NOSQ, D32_NOSWZ, NO_SAT |
| staging 메모리 타입 | 1 | MUTATION 1 |

## 2. 건너뜀 6개 — 환경 의존, 제품 결함 아님

| 시험 | 건너뜀 조건 | 의미 |
|---|---|---|
| shader translate (unit) | 입력 샘플 부재 | 확인되지 않음 |
| air2spv struct-return REAL path_cubic_vert | `LAGFX_REAL_PATH_CUBIC_AIR` 미설정 | 실제 캡처 AIR 경로 미검증 |
| air2spv gep chains REAL A2Xghfc | `LAGFX_UBER_AIR` 미설정 | 실제 uber 셰이더 미검증 |
| uber shader offline translation | `LAGFX_UBER_AIR` 미설정 | 같음 |
| air2spv DCE module builds a pipeline | `LAGFX_DCE_SAMPLE` 미설정 | 같음 |
| pipefail bundles replay | `LAGFX_PIPEFAIL_CHECK_DIR` 미설정 | PSO 33 불일치 재현 경로 |

공통 의미: 건너뜀 5개는 **실제 캡처된 AIR/SPV 입력이 있어야** 도는 시험이라, 실기 셰이더에 대한 호스트 보증이 비어 있다. 입력 샘플 확보가 후속 과제.

## 3. 통과 331개의 기능별 분포 (이름 키워드 기반 — 정밀 분류 아님)

키워드 일치 순으로 먼저 걸린 분류에 넣은 거친 집계. 손으로 검토한 분류가 아니다.

| 분류 | 개수 |
|---|---|
| async/pipeline/PSO/quarantine/retry(키워드 'pipe' 과포함 가능) | 165 |
| air2spv/shader/spv/uber/dce/gep | 89 |
| 기타(미분류) | 49 |
| arm64 exec/dispatch/handler | 16 |
| format/sampler/capability | 11 |
| staging/memory/vk device | 7 |
| write-back/dirty/audit | 7 |
| draw/render/viewport | 6 |
| capture/replay/coord | 6 |
| texture/blit/resolve/depth | 3 |

위 숫자는 **전체 359개**(OK+기대실패+건너뜀) 기준이다. 정밀 분류 전까지 비율 해석에 쓰지 않는다.

## 4. 이번 세션에서 추가/수정한 시험

| 시험 | 내용 | 변이 확인 |
|---|---|---|
| wb-dirty-unit | blit dirty 행 범위, 303 image→image 혼합, 모드 0/1/2 바이트 동일 | 303 변이가 wb-dirty-unit.c:576에서 실패 확인 |
| wb-audit-unit | blit 기대값을 전체 면에서 밴드로 변경 | — |
| arm64-capture-unit | Pass/Pipeline 병합 키 필요성(같은 pass 두 pipeline, 다른 pass) | 병합 키 제거 시 실패 |

## 5. 비어 있는 시험 영역 (읽은 범위 내에서 확인된 것만)

- 실제 장치(Adreno/Mali)에서 −13이 나는 경로의 호스트 재현: 없음.
- 장치 재생성(device recreation): 코드상 경로가 없다고 판단했으나 최종 확인 미완.
- staging 읽기 속도의 기기 측정: READBENCH 기기 실행 전.

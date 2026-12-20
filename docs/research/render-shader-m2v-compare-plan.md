# 렌더링 셰이더 비교 계획: lagfx 변환기 vs metal2vulkan (SimpleColor 첫 실험 결과 포함)

작성: 2026-12-20. 대상 캡처: `g7_export_20261220-004042-329.zip`(run `20261220-004042-329`, henge `2544c245`, lagfx `55de6f14`).
도구 커밋(lagfx 저장소, 브랜치 `agentN-m2v-render`): `2e3eefc` (tools/m2v-exec/ 3개 파일). 제품 소스 변경 없음, push·CI·APK 없음.

범위와 라이선스: metal2vulkan은 README·docs/API.md·CLI `--help`·생성된 SPIR-V·`--emit-meta` JSON만 읽었고, 구현 소스는 열람하지 않았습니다. 코드 복사·이식·링크는 없고 제품 APK에도 포함되지 않습니다. CLI는 기존 격리 빌드(`/tmp/m2v-target`, 이전 문서 기준 커밋 `44bce65f`, stable 1.97 + `--ignore-rust-version`)를 그대로 썼습니다. 실행 장치는 lavapipe(llvmpipe, Vulkan 1.4)뿐이며 S26 Adreno 결과가 아닙니다.

## 1. 현재 하니스의 입력과 metal2vulkan CLI의 렌더 함수 지원

### 1.1 기존 하니스 `tools/m2v-exec/m2v_vs_lagfx.c` (커밋 a8a6fe0, afd827d, b30c41e, 7e013cc, 4b689c8)
- 입력은 SPIR-V 두 개(lagfx 변환본, m2v 변환본)뿐입니다. AIR 라이브러리 blob과 함수명은 하니스가 받지 않고, SPIR-V를 만들기 전 단계(변환 실행)에서 사람이 넣었습니다.
- 바인딩 데이터는 하니스 코드에 고정돼 있습니다(VTMTS 정수 커널 전용): 소스 R32_UINT 이미지, 목적지 RGBA32_UINT 이미지, 버퍼 B0/B1(좌표 계수·범위), 로컬 크기 32x32.
- 컴퓨트 파이프라인만 만듭니다. 렌더 패스, 프레임버퍼, 정점 입력, 뷰포트, 블렌드는 없습니다. 따라서 렌더링 비교에는 그대로 쓸 수 없고 확장이 필요합니다.

### 1.2 metal2vulkan CLI의 렌더 함수 변환 (공개 `--help`/README 기준, 실제 실행 확인)
- README와 `--help`: 렌더 파이프라인은 `--function <정점> --fragment <프래그먼트>`로 컴파일하며 스테이지별 모듈(`out.vert.spv`, `out.frag.spv`)을 씁니다. `--color-format I:FORMAT`, `--vertex-descriptor FILE`, `--emit-meta`가 있습니다. 라이브러리 입력은 **하나**(metallib/AIR/ll)입니다.
- 캡처의 lib blob은 함수 하나짜리 MTLB입니다(정점 함수 lib와 프래그먼트 lib가 별개 파일). 그래서 두 blob을 한 컨테이너로 합치는 도구가 필요했고 `tools/m2v-exec/mtlb_merge.py`로 작성했습니다(헤더/함수표/비트코드 오프셋은 캡처 blob과 `tests/fixtures/default.metallib`에서 확인한 배치대로 재구성, 함수별 HASH·MDSZ·비트코드는 원본 그대로, 리플렉션 영역은 제외). CLI는 이 컨테이너를 받아들였습니다.
- 실제 변환 결과(`--profile gate-lavapipe-x86_64.json`): `air.vertexFetchFunction` + `SimpleColorFragment`는 `PASS`, spirv-val vulkan1.2/1.4 통과. `air.vertexFetchFunction` + `UberCompositeFragment`도 `PASS`(변환만 확인, 실행은 안 함).
- `air.vertexFetchFunction`은 stage-in 없이 정점 버퍼를 포인터로 직접 읽는 함수(AIR에서 확인: 버퍼 슬롯 0 = 정점 데이터, 슬롯 1 = `mvp_matrix`, `vertex_id`로 stride 32 인덱싱)라서 빈 vertex descriptor(`{"layouts":{},"attributes":{}}`)로 변환됩니다. lagfx는 같은 함수를 고정 기능 정점 입력(location 0 float4@0, location 1 float2@16)으로 처리하므로 **두 변환기의 정점 가져오기 경로가 서로 다릅니다.** 비교 가치가 여기에 있습니다.
- m2v 쪽 호출 규약(문서 API.md "SlotGuestBase/SlotBounds/ZeroAddress"와 생성 SPIR-V·meta에서 확인): 디스크립터 세트 없음(세트 0 비어 있음), 정점 스테이지 푸시 56바이트 = {+0 슬롯0 기준주소(버퍼 주소+바인드 오프셋-2^31), +8 슬롯1 기준주소, +16 ZeroAddress, +48 슬롯0 경계 uvec2(바인드 오프셋 앞 바이트, 버퍼 길이)}. 프래그먼트 푸시 없음. 필요 기능: bufferDeviceAddress, shaderInt64.
- Uber 계열 프래그먼트는 meta상 세트 1(식별 ID 배열 7개 바인딩)과 프래그먼트 푸시 44바이트(텍스처 ID, 샘플러 ID)가 추가로 필요합니다.

## 2. 캡처에 있는 것과 없는 것

zip 구성: `dump/`(cap_*.bin 239개 238,457,389바이트, lib_*.bin 64개 527,712바이트, pso_*.bin 78개 21,832바이트, pipefail_* 3개 디렉터리, spv_*.spv 2개, PNG 프레임 20여 개, index.txt, res_history.txt, run-info.txt), `logs/`(g7_lagfx 5.0MB, g7_cboot 2.3MB).

| 항목 | 있음/없음 | 근거 |
|---|---|---|
| `air.vertexFetchFunction` lib | 있음 (정점 함수 lib 15개 기록, 파일 11종, 각 3.9~5.5KB, 단독 MTLB) | index.txt `fn` 줄, `lib_4f70917c11a358e9.bin`(4804, SimpleColor용, stride 32), `lib_080b1e2a7d8f2570.bin`(4848, Uber용, stride 24) |
| `SimpleColorFragment` lib | 있음 | `lib_b32c82ce75a7dca3.bin` 3800바이트 |
| `UberCompositeFragment` lib | 있음 | `lib_a2cf8265420e7293.bin` 5484바이트, `lib_dbf86d79a2b5a838.bin` 5500바이트 |
| swap #34~36 gap 직후 draw의 lib | 해시로 동일 lib가 있음 | lagfx 로그 `arm64-dump fn ... hash=4f70917c11a358e9`(정점)+`b32c82ce75a7dca3`(SimpleColor, pipe_ref=14), `080b1e2a7d8f2570`+`a2cf8265420e7293`(Uber, pipe_ref=21). 같은 해시 파일이 dump/에 있음 |
| lagfx가 만든 SPIR-V | 있음 | cap blob `cap_2b016358819de4ce.bin`(정점 1236B), `cap_f1ab3b298df32a9a.bin`(프래그먼트 364B) = lagfx 로그 `air2spv: dce 1616->1236`, `652->364`와 일치 |
| 정점 버퍼·상수 버퍼 데이터 (gap 이전 draw) | 466 draw 중 SimpleColor 43개 중 28개 있음 | 나머지 15개(draw 251, 721, 735~738, 751~755, 828~831)는 예산 초과로 blob 없음(`cap_buf blob=0`, 로그 `dropped_blobs=335`). 추출기가 "캡처 안 됨"으로 거부함 |
| gap(+75~105s) 직후 draw의 정점/상수 버퍼 | **없음** | 캡처 창이 `stop_reason=exec_cap`(exec 738, 약 +71.6s)에서 끝나 마지막 `cap_draw`의 mono가 +71.6s. gap 직후 draw(`g7-gap-draw k=1,2`)는 로그 줄만 있고 cap_draw 기록이 없음 |
| gap 직후 draw의 viewport/scissor | 로그에 0x0으로 기록 | `g7-gap-draw: viewport=(0,0,0x0 z 0..1) scissor=(0,0,0x0) ... never set by the guest in this encoder`. 이전 draw는 viewport 설정됨(예: 0,0,1920,1080). 셰이더 비교로는 못 가름 |
| Uber draw의 텍스처/샘플러/버퍼 | 일부 있음 | draw 10, 38, 202(stride 24, attrs 29@0 29@8 28@16 = gap의 pipe 21과 같은 모양): 정점버퍼 blob, 슬롯 버퍼, 텍스처 이미지 blob(예: 1x1, 34x46 fmt 44), 샘플러 기록 있음 |
| swap #34~36 시점 합성 draw의 draw/바인딩 | 없음 (위와 같음) | 이 zip에는 swap 3, 4, 7, 16, 18, 23, 26, 34 이전 시점의 draw만 있음 |

SimpleColor draw 43개 중 추출 가능 28개의 분류: RGBA16F 1920x1080에 색 (0,0,0,1)인 draw 8개(25, 52, 59, 85, 157, 158, 627, 628), BGRA8 1920x48에 (0,0,0,1) 2개(8, 9), 1920x24에 (0,0,0,1) 2개(200, 201), 그리고 색 (0,0,0,0)인 draw 16개(960x24, 800x600, 1920x1080 BGRA8 등). 전체 화면 (0,0,0,1) 8개는 요청서의 "8개"와 일치합니다.

## 3. 첫 비교 실험 (SimpleColor) 설계와 실행 결과

설계: 같은 라이브러리 두 개(정점 fetch + SimpleColor)로 lagfx SPIR-V(캡처된 실물)와 m2v SPIR-V(CLI 생성)를 만들고, 같은 캡처 입력(정점 버퍼 전체 blob, 상수 버퍼 blob, 대상 크기·포맷, draw 6정점)으로 lavapipe에서 각각 그려 픽셀을 비교합니다. 두 파이프라인의 고정 기능 상태는 동일합니다(삼각형 목록, 컬링 없음, 블렌드 없음, 쓰기 마스크 RGBA, viewport (0,H,W,-H), 이는 lagfx가 `cap_draw_coord vk_vp`에 기록하는 Y 반전). 대상은 센티널 색 (0.25,0.5,0.75,0.5)으로 지워 "그려지지 않음"과 "검정으로 그려짐"을 구분합니다. 기대값은 코드와 별개인 CPU 모델(정점 위치 = col0*x+col1*y+col3, 픽셀 중심 판정, half/unorm 변환)로 계산합니다.

산출물(모두 `tools/m2v-exec/`): `m2v_render_case.py`(draw 하나를 case 디렉터리로 추출하고 CLI 실행), `mtlb_merge.py`, `m2v_render_vs_lagfx.c`(`gcc -O1 ... -lvulkan -lm`).

결과 (lavapipe, 검증 레이어 미사용):
- 추출 가능한 SimpleColor draw 28개 전부 `lagfx == m2v == CPU 모델` (픽셀 단위 일치, 불일치 0). 포맷 RGBA16F 8개, BGRA8 20개. RGBA16F 1920x1080 draw 25는 2,073,600픽셀 전부 (0,0,0,1)로 세 쪽 일치, draw 627은 사각형 (537,221)-(1383,867) 546,516픽셀 커버리지가 모델과 정확히 일치.
- 색 통과 확인(입력을 하니스에서 (0.25,0.5,0.75,1)로 바꿔 양쪽 같은 입력): draw 25, 627에서 세 쪽 일치. 즉 이 비교는 검정만 일치시키는 것이 아닙니다.
- 음성 대조 2종, 각각 draw 25와 627에서 실행: (a) lagfx 쪽만 색 변경 → 예측 차이 픽셀 수 2,073,600 / 546,516 = 실제, (b) m2v 쪽만 슬롯0 경계를 {0,0}으로 → 모든 정점 읽기가 ZeroAddress로 가 아무것도 그려지지 않음, 예측 차이 = 실제. 둘 다 PASS이며, 하니스가 색 누락과 정점 읽기 실패를 가려낼 수 있음을 보입니다.
- 실행 건수: 정상 28, 색 override 2, 음성 대조 4, 합계 34회, 실패·건너뜀: 추출 거부 15(blob 없음). 변이 검사는 위 음성 대조가 그 역할을 하며, 소스 변이는 하지 않았습니다.
- 알려진 차이(오류 아님): lagfx 정점 셰이더는 location 0에 위치 복사본, location 1에 색을 내고, m2v는 location 0에 색만 냅니다. 각 쌍은 자기 짝 프래그먼트와 연결돼 있어 결과에 영향이 없습니다.

## 4. 이 비교가 답하는 것과 답하지 못하는 것

답하는 것
- 같은 AIR, 같은 입력일 때 SimpleColor 정점·프래그먼트 변환과 바인딩(정점 오프셋 0/16, stride 32, mvp 열 순서, 색 전달)이 독립 구현 둘에서 같은 픽셀을 낸다는 것(lavapipe에서). 정점 가져오기 경로가 달라도(고정 기능 입력 vs 포인터 읽기) 일치.
- 전체 화면 (0,0,0,1) draw의 올바른 출력은 전체 검정(알파 1)이라는 것. 즉 "SimpleColor가 검정을 내는 것" 자체는 변환 오류의 증거가 아닙니다. gap 직후 첫 draw(pass k=1, clear 후 SimpleColor)가 검정을 낸다면, 입력이 위 8개와 같은 모양일 때는 정상 결과일 수 있습니다.
- 1/4 크기 문제에 대해: 이 draw 모양의 변환·바인딩은 원인 후보에서 약해집니다(추정).

답하지 못하는 것
- Apple의 정상 출력과 같다는 확정(두 변환기 모두 Metal이 아님). 일치는 "두 구현이 같은 오류를 내지 않았다"까지만 말합니다.
- gap 직후 draw의 실제 정점 색·좌표(그 캡처가 없음). 정점 색 입력이 문제인 경우, 변환기 비교는 같은 입력에 같은 검정을 내므로 가려내지 못합니다. 이는 게스트 입력/공통 경로 쪽 조사 대상입니다.
- viewport/scissor 0x0(게스트가 설정하지 않음)의 처리: 고정 기능 상태이지 셰이더가 아님. 이 비교의 범위 밖.
- Uber 합성(텍스처 샘플링, 샘플러, 블렌드), swap #3·#4·#7의 1/4 축소 draw, swap #34·#36의 합성 draw: 이 하니스는 해당 셰이더를 실행하지 않았습니다(Uber는 CLI 변환 PASS까지만 확인).
- S26 Adreno 드라이버 동작: lavapipe 결과.

## 5. 다음 단계 제안 (구현 범위 밖, 구현 시 별도 승인)
1. Uber(draw 10/38/202, gap의 pipe 21과 같은 모양): 하니스에 세트 1 식별 ID 배열, 텍스처·샘플러 ID 푸시(+56, +64), 프래그먼트 푸시, 캡처된 텍스처 blob 업로드 추가. 입력은 캡처에 있음. 샘플러 ID 규약은 docs/RESOURCE-ID.md로 확인 필요.
2. 1/4 축소 draw(swap #3·#4·#7): 해당 시점 draw를 이번 zip의 `cap_draw`에서 대응시킬 수 있는지 먼저 확인(swap 번호와 draw 번호의 연결은 index에 직접 기록돼 있지 않아 시간(`cap_draw_coord mono_ms`)과 프레임 PNG 이름으로 추정해야 함).
3. gap 직후 draw의 정점 버퍼는 다음 기기 시험에서 캡처 범위를 gap 이후로 잡아야 확보됩니다(이번 export의 캡처는 exec 상한에서 멈춤).

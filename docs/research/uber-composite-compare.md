> **정정(2026-12-20, 외부 검토 반영)**: (1) "13개 시나리오 모두 동일"은 부정확하다. 정확히는 12건에서 lagfx==metal2vulkan이 비트 동일, 1건(ctl-m2v-decoy-tex)은 metal2vulkan에 일부러 다른 텍스처를 준 시험이라 불일치(1,564 px)가 예상대로 나온 것이며, 13건 모두 예상 결과를 충족했다. (2) 민감도 시험은 원래 결과와 무관하게 통과하도록 되어 있었다(ok = 1). lagfx bae51f7에서 판정 기준을 고쳤다: lagfx==m2v 불일치 시 실패, NEAREST는 모델과 정확히 일치해야 통과, LINEAR는 모델과 2/255 이내(관측 최대 1.74/255); 허용치를 0.001로 줄인 변이 시험에서 실패함을 확인. (3) 식별자: a2cf8265는 PSO 해시가 아니라 UberCompositeFragment **라이브러리** 해시이며, 이 draw의 PSO 해시는 f9097d67이다(원장 640의 표기 정정). (4) 입력 추출기(m2v_uber_case.py)는 단일 레벨 BGRA8 텍스처만 받는다(vkfmt 44, layers 1, mips 1). RGBA16F 입력 지원은 후속 과제이며, 새 APK 캡처로 RGBA16F 입력을 얻어도 현재 도구로는 그대로 비교할 수 없다. (5) 초기 swap 3·4·7(부팅 초반 1/4 화면 구간)과 REDEFINE 이후 gap 직후 예약 캡처는 시점이 서로 다르다: gap 예약 캡처는 swap 3·4·7을 포착하지 않는다. (6) 하니스는 색상 attachment 1개만 사용(실제 PSO는 2개), 배경색은 시험용 지정, 실제 입력 텍스처는 34x46 px(전체 화면의 약 0.075%)이므로 실제 전체 화면 콘텐츠 합성·검정 직후 SimpleColor/Uber·Language 창 합성·REDEFINE 이후 객체 연결은 미확인이다. (7) 재현 정보: metal2vulkan 0.2.0, 바이너리 sha256=fb266b7cff92065b6a48aa65fc085283812fc567be5d73f1ba585e2681ea243c(run_uber_compare.sh가 실행마다 출력). 이 비교는 변환 오류 후보를 좁힌 것이며 제품 결함을 고친 것이 아니다.

# UberCompositeFragment draw 실행 비교 (lagfx SPIR-V / metal2vulkan SPIR-V / CPU 모델, lavapipe)
범위: 호스트(lavapipe = llvmpipe LLVM 20.1.2). Adreno/Apple 결과와 무관, Apple 실제 출력과의 일치는 주장하지 않음.
표기: 확인 = 이번 실행에서 직접 측정, 추정 = 해석, 미확인 = 자료/시험 없음.

## 입력 (모두 캡처 실데이터, 실행 20261220-150709-824, draw n=22, pass 12, PSO f9097d67…)
- 정점 cap_7c4ce369…(off 192, stride 24, 6정점 quad (12,12)-(46,58), uv 0..1), 상수 cap_fd5fd77e…(VS 행렬 off 64 = ortho 2/1920,-2/1080,-1,+1 / FS 인자 off 128), 텍스처 cap_a1dddfb3…(34x46 BGRA8, 행 136B), 샘플러 nearest/nearest·clamp-to-edge(VkSamplerAddressMode 2)·mip 없음.
- 블렌드: dump 기록값(VkBlendFactor 1/7/0 = ONE / ONE_MINUS_SRC_ALPHA / ADD, 색·알파 동일), write mask 15, 타깃 RGBA16F 1920x1080.
- 단순화(구체적): PSO의 두 번째 색 첨부(color_fmts=97,97)는 그리지 않음(FS 출력이 location 0 하나이고 m2v 변환도 --color-format 0 하나). 클리어 색은 하네스 입력(0,0,0,0 / 0.25,0.5,0.75,0.5)이며 캡처 값이 아님(타깃 선행 내용은 캡처에 없음).

## 방법
- lagfx측: dump의 vs_spv/fs_spv blob(= 장치 APK의 lagfx가 이 PSO에서 만든 SPIR-V, set0 binding VS 0 / FS 이미지 16·상수 17·샘플러 18/19, 정점 입력 binding0 stride24 loc0 R32G32@0, loc1 R32G32@8, loc2 R32@16). 제품 레이아웃과 동일하게 descriptor 구성.
- HEAD(fix-strip-restart 075782d) lagfx로 같은 라이브러리를 재변환(examples/dump-translate): VS SPIR-V는 장치 캡처와 바이트 동일, FS SPIR-V는 binding 번호(0..3 대 16..19)만 다르고 나머지 disassembly 동일 [확인]. 즉 현재 변환기 = 장치 시점 변환기(이 셰이더 한정). 실행은 장치 캡처본(binding 16..19)으로 함. (임시 /tmp/u-build 빌드는 삭제함.)
- metal2vulkan측: CLI(/tmp/m2v-target/release/metal2vulkan, 독립 CLI)에 동일한 두 라이브러리(vertexFetch 080b1e2a + UberCompositeFragment a2cf8265)를 mtlb_merge로 합쳐 `--function air.vertexFetchFunction --fragment UberCompositeFragment --color-format 0:RGBA16Float --profile lavapipe.json` 로 변환. verified PASS, spirv-val 1.2/1.4 PASS. 생성 SPIR-V는 agentX 산출물(/tmp/agentX/uber/m2v.*.spv)과 바이트 동일 [확인].
- m2v ABI(생성 SPIR-V + --emit-meta JSON에서 읽음): 정점 입력 없음, push VS 0=slot0 base(주소-2^31)/8=slot1(상수) base/16=ZeroAddress/48=slot0 bounds{before,len}; FS push 56=texture word{배열 index, Metal format<<16}/64=sampler word{index,flags 0}/96=tail 0; set0 빈 레이아웃, set1 binding0=SAMPLED_IMAGE[65536], binding2=SAMPLER[4000] (update-after-bind|unused-while-pending|partially-bound). 텍스처는 index 5, decoy 텍스처 index 6, 샘플러 index 3.
- 같은 고정 기능 상태(삼각형 리스트, cull 없음, 블렌드, viewport (0,H,W,-H), scissor=타깃)로 두 파이프라인 실행. validation layer 오류 0건 [확인] (초기 실행에서 shaderSampledImageArrayDynamicIndexing 미활성 지적을 받아 수정함).
- CPU 모델(직접 구현, 두 SPIR-V와 독립): 정점 변환 (col1*y+col0*x)+col3 → viewport → 1/256 서브픽셀 스냅 → top-left 규칙 래스터 → uv 보간 → NEAREST/LINEAR clamp 샘플 → clamp(a,0,1) → 블렌드 src + dst*(1-a) → half 저장.

## 결과 (비교 단위: RGBA16F half 비트 패턴, 4채널 중 하나라도 다르면 불일치 픽셀)
실행: `tools/m2v-exec/run_uber_compare.sh <dump> 22 <work> <cli> <profile>` → 13 시나리오, 실패 0.

| 시나리오 | 구분 | 덮은 px | 0<α<1 px | lagfx≠m2v | lagfx≠모델 | m2v≠모델 |
|---|---|---|---|---|---|---|
| base-clear0 (투명 배경) | 재현 | 1564 | 517 | 0 | 0 | 0 |
| base-clear1 (0.25,0.5,0.75,0.5 배경: dst 항 검증) | 재현 | 1564 | 517 | 0 | 0 | 0 |

- 덮은 px 1564 = 34x46 정확히 (기하 일치, 대각선 위 중심 px(20,23) top-left 규칙 포함) [확인]. 최대 차이 0 (비트 동일) [확인].
- 알파·블렌드 경로: base-clear1에서 0<α<1 517 px가 dst*(1-α) 항을 거침. 블렌드를 끈 control(ctl-noblend) 대비 1197 px가 변함(lagfx/m2v/모델 모두 1197) → 블렌드(ONE/ONE_MINUS_SRC_ALPHA)가 실제로 적용됨 [확인].

음성 대조(각 항목: 입력 하나만 변경, 기준 base-clear1과 비교한 변경 px — lagfx / m2v / 모델):
- ctl-texel-poke (텍셀 (10,10) 1개 변경): 1 / 1 / 1 (세 결과 서로 일치)
- ctl-tex-invert (텍스처 바이트 전체 반전): 1564 / 1564 / 1564
- ctl-const-shift (VS 행렬 평행이동 +30,+10 px): 1768 / 1768 / 1768
- ctl-noblend: 1197 / 1197 / 1197
- ctl-m2v-decoy-tex (m2v의 텍스처 index만 decoy 단색으로): lagfx 0 변화, m2v 1564 변화, 모델(decoy)과 일치, 예측 lagfx≠m2v 1564 px = 실제 1564 → PASS (m2v 경로가 push의 texture index를 실제로 읽음을 증명)
- ctl-alpha-outside01 (입력 변경: RGBA16F 텍스처, α = -0.5..1.5): α 클램프 대상 828 px, 0<α<1 736 px; 세 결과 일치(0 불일치), 기준 대비 1564 px 변경. clamp가 빠졌을 때와 구분되는 시험(클램프 대상 px 828) [확인]
- 모델 변이 확인: 모델 저장을 round-to-nearest-even로 바꾸면(UC_RNE=1) repro가 실패(525 px, 1 half-ulp) → 시험이 실패할 수 있음 [확인].

민감도 시험 (입력 변경: 정점/필터만 변경, "재현"이 아님. 같은 셰이더·같은 텍스처, 배경 clear1):
| 시나리오 | 덮은 px | lagfx≠m2v | 모델 대비 |
|---|---|---|---|
| quad 0..960x0..540 NEAREST | 518400 | 0 | 0 불일치 |
| quad 0..1920x0..1080 NEAREST | 2073600 | 0 | 0 불일치 |
| quad 0..960x0..540 LINEAR | 518400 | 0 | 248647 px, 최대 0.00635 (1.62/255) |
| quad 0..1920x0..1080 LINEAR | 2073600 | 0 | 992322 px, 최대 0.00684 (1.74/255) |
| 원래 quad(34x46) LINEAR | 1564 | 0 | 0 |
- NEAREST vs LINEAR(lagfx 하드웨어 결과): 960x540에서 208265 px 상이(최대 165.9/255, 2/255 초과 136834 px), 1920x1080에서 831643 px 상이(최대 163.9/255, 2/255 초과 549877 px). 즉 샘플러 필터가 확대 시 결과를 크게 바꾸며(NEAREST는 블록, LINEAR는 보간), 원래 1:1 quad의 LINEAR는 모델(텍셀 중심 샘플 = 텍셀값)과 비트 일치하므로 필터 영향이 없을 것으로 추정(NEAREST 하드웨어 결과와의 직접 비교는 하지 않음) [추정].
- lagfx와 m2v는 13개 시나리오 중 12건에서 비트 동일(나머지 1건 ctl-m2v-decoy-tex는 metal2vulkan에 일부러 다른 텍스처를 준 시험이라 불일치가 예상 결과). LINEAR에서 모델과의 불일치(≤1.74/255)는 lavapipe 이중선형 보간의 내부 정밀도 차이로 추정(모델은 double 정밀 가중치; 가중치를 1/256로 양자화해도 일치하지 않아 원인 확정 못 함 [미확인]). 두 SPIR-V 경로의 차이는 아님.
- 모델 보정 사실: lavapipe의 RGBA16F 저장은 float→half를 round-to-zero(절삭)로 수행하는 것으로 관측(모델을 절삭으로 했을 때 repro/NEAREST 전부 0 불일치). 이는 호스트 드라이버 특성이며 모델은 이 관측으로 보정됨(완전 독립 아님, 이 점은 한계로 명시).

## 확인 / 추정 / 미확인
확인: (1) lavapipe에서 lagfx SPIR-V와 m2v SPIR-V가 draw 22 입력으로 픽셀 단위 비트 동일(최대 차이 0), 두 개 배경 모두. (2) 둘 다 CPU 모델과 비트 동일(절삭 저장 모델 기준). (3) 텍스처/상수/블렌드/m2v texture index 변조 시 세 결과가 모델 예측대로 변함(음성 대조 모두 informative). (4) α 클램프·부분알파 블렌드 경로 실행됨. (5) 확대 draw에서 NEAREST/LINEAR 차이 수치. (6) HEAD lagfx 재변환 SPIR-V = 장치 시점 SPIR-V(binding 번호 제외).
추정: LINEAR 모델 불일치 원인(lavapipe 보간 정밀도); 샘플러 address mode가 이 입력에서는 결과에 영향이 없음(uv가 0..1 안, 1:1 및 비정수배 확대에서 경계 텍셀 중심만 샘플).
미확인/불가:
- Apple/Adreno 실제 출력과의 일치: 불가(Apple 기준 데이터 없음, 장치 Adreno 시험은 호스트 범위 밖).
- swap 3/4/7 실제 합성 draw의 정점·상수·텍스처: 이 실행에서 캡처 없음(agentX 보고: 캡처가 exec 399에서 종료, cap_coord_lite만). 민감도 시험은 정점만 바꾼 대리 입력이며 실제 합성 draw의 재현이 아님. 필요 데이터: 신 APK의 gap-capture/필수데이터 예약으로 swap 합성 draw의 정점·상수·텍스처(실제 해상도·포맷·샘플러) 캡처 + 같은 draw의 첨부 초기 내용. [정정: swap 3/4/7은 부팅 초반 구간이며, gap 직후 예약 캡처(REDEFINE 이후 명령 공백 직후)는 이 구간을 얻지 못한다. 시점이 다르다. 또 현재 입력 추출기는 BGRA8 단일 레벨만 받는다.]
- 텍스처 포맷은 BGRA8만 실제 캡처값. 실제 합성 draw의 소스가 RGBA16F(swap 216/217 등)나 비정규화 샘플러일 경우의 경로는 α 클램프 시험(RGBA16F 입력) 외에 시험하지 않음(m2v flags 비트 0 = 비정규화 좌표 경로, 미시험).
- 두 번째 색 첨부(color_fmts 97,97)와 dump에 없는 타깃 선행 내용.
- metal2vulkan 커밋 44bce65f 일치 여부: 로컬 체크아웃(/tmp/m2v-build)이 git 저장소가 아니라 확인 불가 [미확인]. 이미 빌드된 CLI를 그대로 사용했고 CHANGELOG상 0.2.0.

## 정책 준수 메모
- metal2vulkan: CLI 실행·--emit-meta·생성 SPIR-V 분석에 더해 docs/API.md의 identity domain/push 절을 grep 발췌로 열람함(이전 하니스도 같은 공개 문서를 근거로 삼음). 소스 코드(crates/ 등)는 열지 않았고 복사·포팅·링크 없음. 리포지토리에 GPL/LGPL 라이선스 파일이 있음을 확인했을 뿐 해당 파일 내용은 보지 않음.
- 제품 코드(src/) 변경 없음, push/CI/APK 없음. 임시물은 /tmp/agentU2만 사용(<2 MB), /tmp/u-build 삭제 완료.
- 커밋: worktree /home/claude/wt-lagfx-U, 브랜치 agentU-uber-compare, 4cd633e (tools/m2v-exec/m2v_uber_case.py, m2v_uber_compare.c, run_uber_compare.sh).

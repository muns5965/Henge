# GPU_FEATURE_MATRIX — C. Metal → PVG → Vulkan (2026-12-11 갱신)

이 문서는 완성도(%)를 계산하지 않는다. 분모(조사 대상 목록)가 고정되지 않았기 때문이다.
각 줄은 네 칸을 따로 적는다: **구현**(소스에 있음) / **호스트 시험**(lavapipe·단위) / **CI**(엔진 워크플로 통과) / **기기**(Android 실기에서 확인).
"기기" 칸이 비어 있거나 "미확인"이면 실기에서 확인된 것이 없다는 뜻이다. 근거는 lagfx 커밋·파일, Henge ledger 번호로 적는다.

기준 계층(원본 → 현재):

1. 원본 Henge Metal 호스트: `devices/pvg_metal.m` (기록 레이아웃의 정답).
2. 원본 MattJackson lagfx: x86 프로토콜 핸들러만 있고 ARM64 exec 경로 없음.
3. 현재 ARM64 lagfx: `src/protocol/arm64_*`, `src/air2spv`, `src/vulkan`.
4. 실제 Android Vulkan 실행: Y700 / Adreno 730 (기기 칸).

세부 표: 안쪽 태그는 lagfx `docs/agx-tag-correspondence.md`, 바깥 FIFO는 `FIFO_OPCODE_MATRIX.md`. 이 문서는 요약이며 태그별 판정을 복사하지 않는다.

## 1. 렌더 태그 (type 0)

| 항목 | 구현 | 호스트 시험 | CI | 기기 | 비고 |
|---|---|---|---|---|---|
| 기본 draw/state 태그 (대응표의 "implemented" 41개 기준 시점) | 있음 | 있음(exec-run, draw-lavapipe 등) | 통과(엔진 run 48671690151) | 일부(Y700 per-tag 결과에 나온 태그: 1,3,7,26,110,111,112,114,116,117,125,126,130,157,161,162) | 위 나열 외 태그는 기기 실행 기록이 없다 |
| 109/124 래스터 확장 | opt-in `LAGFX_RASTER_EXT=1` | 있음 | 통과 | 미확인 | 기본 꺼짐 |
| 118/131 | 부분(entry 0만 적용) | 있음 | 통과 | 미확인 | 나머지 entry 미적용 |
| **165 / 166 vertex stride** | **부분(lagfx `289a3c4`, 아직 통합 전)**: stride 기록·로그·draw 시점 비교, 실제 draw는 파이프라인 stride 유지 | 있음(exec-run-unit, 변이 확인 1건) | 통합 전이라 해당 없음 | **미확인**: 게스트가 `supportsDynamicAttributeStride`를 광고받지 않아 어떤 Y700 실행에도 165/166이 나타난 적 없음 | 동적 stride 적용에는 capability 광고 + `VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE`/`vkCmdBindVertexBuffers2` 파이프라인 + PSO stride 디코더의 동적 표식 인식이 필요(문서화만, 미구현) |
| 154 viewport/RT array index offset | 미구현 | — | — | — | multiview/array layer + AIR `amplification_id` 매핑 필요. 정답 레이아웃은 pvg_metal.m에 있으나 Vulkan 대응 설계 없음 |
| 테셀레이션 12–15, 18, 19, 122, 123 | 미구현 | — | — | — | 미착수. 원본이 적용하는 태그 |
| tile 바인드 156/158/159/160/163 | 있음(원본 Apple은 건너뜀) | 있음 | 통과 | 미확인 | |

## 2. 컴퓨트 태그 (type 1)

| 항목 | 구현 | 호스트 시험 | CI | 기기 | 비고 |
|---|---|---|---|---|---|
| 기본 dispatch/bind | 있음 | 있음 | 통과 | 미확인 | |
| 216 imageblock | 의도적 거부(ledger 420) | 거부 경로 시험 | 통과 | 미확인 | imageblock 실제 메모리 없음 |
| 209 setStageInRegion (MTLRegion 48 B) / 205 / 210 / 217 / 218 | 미적용, stage-in 커널 미변환이라 taint 유지 | taint 시험 | 통과 | — | 205/217/218은 정답 레이아웃 근거 없음 |

## 3. Blit / 리소스 / 정보

| 항목 | 구현 | 호스트 시험 | CI | 기기 | 비고 |
|---|---|---|---|---|---|
| Blit 태그 | 있음 | blit 시험, 모드 0/1/2 바이트 동일 | 통과 | 미확인 | 목록은 agx-tag-correspondence.md |
| 리소스 관리/IOSurface | 있음 | 있음 | 통과 | 미확인 | |
| gpuResourceID 466–468 | 발급만 있고 소비처 없음 | 있음 | 통과 | — | ArgumentBuffersTier 1, 인자 버퍼 변환 없음(ledger 423/424) |

## 4. 셰이더 (AIR → SPIR-V)

| 항목 | 구현 | 호스트 시험 | CI | 기기 | 비고 |
|---|---|---|---|---|---|
| SIMD shuffle/reduction/scan/broadcast | 있음 | 있음 | 통과 | 미확인 | |
| active-lane ballot/all/any/is_first/active_threads_mask/broadcast_first, quad_all/any | 없음 | — | — | — | |
| 인자 버퍼 | 없음 | — | — | — | |
| imageblock | 없음(컴퓨트에서 거부) | — | — | — | |

## 5. 파이프라인 / Vulkan 실행

| 항목 | 구현 | 호스트 시험 | CI | 기기 | 비고 |
|---|---|---|---|---|---|
| async 파이프라인 결과 소비 | 있음 | quarantine/transient/DEVICE_LOST | 통과 | Qualcomm −13 재현 있음 | DEVICE_LOST는 sticky, 장치 재생성 경로 없음 |
| A2Xghfc −13 변형 5 (SSA 승격) | `3b20eaa`, 기본 ON(`LAGFX_PIPE_FALLBACK_SSA=0`으로 끔) | lavapipe 시험 | 통과 | **미확인(Adreno 효과 미검증)** | FS a08c83bf 286,428 B |
| PSO 33 불일치 | 원인 미확정 | — | — | 미확인 | |

## 6. 쓰기 되돌림 / 화면

| 항목 | 구현 | 호스트 시험 | CI | 기기 | 비고 |
|---|---|---|---|---|---|
| WB_DIRTY 0/1/2 | 있음 | wb-dirty-unit, wb-audit-unit | 통과 | Y700: 모드 1 절감 0%(scissor 합집합이 전체 행을 덮음, 실제 변경 행 13.4%) | 기본 0 |
| WB_DIRTY_DIFF (`60ce679`) | opt-in, 기본 꺼짐, 앱 선택지 3 | 있음 | 통과 | 미확인 | 모드 1 필요, G1과 병용 불가 |
| G1 | opt-in 기본 꺼짐 | 있음 | 통과 | 미확인 | 기기 결과 전 추가 보강 없음 |
| Display swap가 in-flight exec를 기다리지 않음 | 설계상 간극(arm64_resources.c:2625) | — | — | 결함 미확정 | 로고 재등장 조사는 `g7-gpu-image` 추적 실행 대기 |
| 1920×1080 (480,270) 어긋남 | 원인 미확정 | 재현 불가 | — | A/B(HV_DISPLAY_MM) 대기 | 보정·HiDPI 해제·크기 변경 금지 |

## 7. 확인되지 않은 것

- 안쪽 태그 중 "기기에서 한 번도 나타나지 않은 태그"의 실제 동작.
- aux attachment NaN, n03/n14 1 LSB, MTXSCAN, Deferred Draw: 이번 갱신에서 새로 읽지 않음.
- 업스트림 변경(1f0c0c60, 73a9315a, ce2b938a)의 lagfx 쪽 대응: 미조사.
- 이전 판의 "G1 미구현", "안쪽 대응표 미작성" 서술은 폐기한다(G1은 opt-in 구현, 안쪽 대응표는 lagfx `docs/agx-tag-correspondence.md`).

# GPU_FEATURE_MATRIX — C. Metal → PVG → Vulkan

lagfx: src 304 파일 / 96,462행. 업스트림(MattJackson) 대비 src/vulkan 86, src/protocol 69, src/air2spv 29, src/handlers 14, src/translate 9, src/dispatchers 8 파일이 변경/추가.
이번에 읽은 경로만 판정한다. 나머지 Metal 기능은 "미조사".

| 단계 | 기능 | 구현 위치 | 소스 감사 | 호스트 시험 | 기기 | 알려진 한계 |
|---|---|---|---|---|---|---|
| 캡처 | coordinate-lite 기록, Pass/RT/Pipeline 병합 키 | `arm64_capture*.c/.h`, exec_run cap_lite | 읽음 | arm64-capture-unit(변이 확인) | 1920×1080 실행 필요 | `LAGFX_ARM64_DUMP_COORD_MAX` 8000 초과분은 기록되지 않고 first_dropped로만 표시 |
| 실행 | async 파이프라인 결과 소비(READY/FAILED/PENDING/REFUSED) | `arm64_exec_run.c` ~1007–1090 | 읽음, 결함 없음 | quarantine/transient/DEVICE_LOST 시험 | Qualcomm −13 재현 필요 | DEVICE_LOST는 sticky, 장치 재생성 경로 없음(최종 확인 미완). `LAGFX_PIPE_RETRY=1`은 opt-in |
| 쓰기 되돌림 | 전체 복사 vs 변경 행 복사(`LAGFX_WB_DIRTY` 0/1/2) | `arm64_resources.c` | 읽음+수정 | wb-dirty-unit, wb-audit-unit (모드 간 바이트 동일) | Y700 시험 필요 | 기본값 0(전체 복사). 1은 실제 밴드 복사 |
| 쓰기 되돌림 | blit 목적지 dirty 행 한정 | `ms_mark_blit_dst`, `buf_tex_copy`, `blit_303` | 읽음+수정 | 모드 0/1/2 동일 | 미측정 | 호스트 합성 부하에서 복사량 100%→73.3%→61.6% |
| 쓰기 되돌림 | 세대(G1) 중복 복사 제거 | 미구현 | — | — | — | `clean_sync`/`stale_no_tracked_write` 우선 설계 예정 |
| 쓰기 되돌림 | 감사 해시(WB Audit) | `lagfx_wba_hash`, stage_map | 읽음 | wb-audit-unit | Y700 보고: 78회/887 MiB, 약 190 MB/s | 해시가 측정 병목일 수 있음, 제품 성능 비교 시 끄기 |
| 쓰기 되돌림 | staging 읽기 측정 | `wb_readbench` | 읽음+추가 | 호스트 소형면 | 기기 미실행 | staging은 이미 DEVICE_LOCAL\|HOST_VISIBLE\|COHERENT\|CACHED. 느림 원인 미확정 |
| 변환 | AIR→SPIR-V | `src/air2spv` | 미조사 | 89개 키워드 일치 시험 중 대부분 | — | 실제 캡처 AIR 시험 5개가 건너뜀 |
| 장치 | 포맷/샘플러/capability | `src/vulkan` | 미조사 | 11개(키워드) | — | — |
| 화면 | 1920×1080에서 (480,270) 어긋남 | 미확정 | 미조사 | 재현 불가 | **원인 미확정** | 480/270 보정·HiDPI 강제 해제·크기 변경 금지 |

## 확인되지 않은 것

- PSO 33 불일치, Qualcomm −13, aux attachment NaN, n03/n14 1 LSB, MTXSCAN, Deferred Draw: 이번 감사에서 읽지 않음.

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

---

# 추가 (2차): 명령 계층별 대응표 — FIFO 오페코드 층

기준: lagfx `src/protocol/opcodes.h`(열거 51개 오페코드), `src/dispatchers/channel_0_dispatcher.c`(채널 0 case 35개), Henge `devices/pvg_lite.c` `do_root()`.
이 층은 GPU 명령 전체의 **바깥 층**(채널/태스크/메모리/IOSurface/디스플레이)이다. 안쪽(AGX 명령 버퍼의 draw/compute/blit 태그)은 `arm64_exec_decode.c`·`arm64_draw_decode.c`가 맡으며 이번에는 **대응표를 만들지 못했다.**

## 방법과 한계

채널 0 case를 정규식으로 "핸들러 호출 / 로그만 남김(TODO 포함)"으로 1차 분류한 값이다(휴리스틱). 분류가 헬퍼 호출을 놓칠 수 있어 아래는 "후보"이며, 확인한 항목에만 근거를 적었다.

## 1. 확인된 사실

1. **ARM64 모드의 루트 디코더는 기준 구현(Henge `pvg_lite.c do_root`)과 같게 0x38과 0x3a만 처리**하고 나머지는 건너뛰며 stamp는 완료시킨다(pvg_lite.c:243, 248 / lagfx channel_0_dispatcher.c:173 주석). 따라서 채널 0에서 "로그만 남김"인 오페코드 다수는 **기준 구현과 동일한 동작**이지 lagfx의 누락이 아니다. (이것은 x86 프로토콜 경로의 TODO와 구분해야 한다.)
2. 채널 0 case 35개 중 핸들러가 호출되는 것: DEFINE_TASK2, DELETE_TASK, MAP_MEMORY2, UNMAP_MEMORY, GET_DEVICE_INFO, GET_DEVICE_INFO_2, NOP, DEBUG, EXEC_INDIRECT2, IOSURFACE_CREATE/LOOKUP/UPDATE/UNMAP, DELETE_IOSURFACE_BACKING, SYNCHRONIZE_RESOURCES(0x42) — 15개. 나머지 20개는 로그만 남기는 후보(DEFINE_CHILD_CHANNEL, SET_RESOURCE_HEAP, DEFINE/DELETE_CHILD_FIFO, INVALIDATE/DISCARD/DELETE_RESOURCE(0x06–0x08), REPLACE_PHYSICAL(0x09), GET_COMPUTE_INFO, DELAY, EXEC_INDIRECT3(0x21), SYNCHRONIZE_DISCARD(0x23), HEAP_TEX_SIZE_ALIGN(0x80), RESET_RASTERIZATION_RATE(0x81), DELETE_SHARED_TEX_BACK(0x82), FREE_VIRTUAL_CHANNEL, NEW_USER_CLIENT, VCHAN_REPLACE_PHYSICAL, EXEC_INDIRECT_EXT_41, DEFINE_HOST_TASK). 0x08, 0x09는 소스에서 로그만 남김을 직접 확인했다.
3. **명시적 미구현 표시 3곳**(`LAGFX_HANDLER_ERR_NOT_IMPLEMENTED`):
   - `handlers/util/util.c:22` `lagfx_util_device_info` — 호출하는 곳이 없다(grep 0건). 실제 CmdGetDeviceInfo2는 `protocol/ops_misc.c:213`에 구현됨. **죽은 코드**로 보이며 기능 누락은 아님.
   - `handlers/sync/sync.c:40` CmdSynchronizeResources — "cache flush not implemented yet". 채널 0이 0x42에서 이 핸들러를 호출한다(channel_0_dispatcher.c:318). ARM64 모드에서도 이 경로가 쓰이는지, 쓰인다면 쓰기 되돌림(write-back)이 그 역할을 대신하는지는 **미확인**. 가시성/일관성 결함 후보.
   - `handlers/compute/exec_cmdbuf.c:498` — ARM64 모드에서는 일부러 거부(레거시 4 KiB 워커 우회). 의도된 동작.
4. 채널 compute/display 디스패처에도 TODO가 1개씩 있다(내용 미확인).

## 2. 후보 결함 / 확인 과제

| ID | 내용 | 상태 |
|---|---|---|
| C-010 | 0x42 SynchronizeResources "cache flush not implemented" — ARM64 경로에서 도달하는가, write-back과의 관계 | 미확인 |
| C-011 | `lagfx_util_device_info` 죽은 코드 정리 여부 | 확인됨(호출 없음), 조치 미정 |
| C-012 | 0x08 DELETE_RESOURCE / 0x09 REPLACE_PHYSICAL을 기준 구현이 어떻게 처리하는지(둘 다 root에서 skip이면 동일) | 기준 구현 쪽 확인 필요 |
| C-013 | 업스트림 623d9f11(macOS 13 명령 0x37→0x43 재생, 24바이트 리소스 엔트리), 1f0c0c60(macOS 14 오브젝트 리스트 0x4000, 0x200 surface), 73a9315a/ce2b938a(x420/420f 영상 surface, 텍스처 시작 위치) 가 fork의 `pvg_lite.c`에 반영되었는가 | 미조사. 충돌 파일(pvg_lite.c/h)이므로 먼저 볼 것 |
| C-014 | 안쪽 AGX 태그 층의 Metal 대응표 | **미작성** |

## 3. 3단 대응표 상태

| 단계 | 상태 |
|---|---|
| ① 원본 Henge Metal(`pvg_metal.m` 2,610행, `pvg_lite.c` 1,850행) 지원 명령 | 바깥 층만 확인, 안쪽 미작성 |
| ② 원본 MattJackson lagfx 대비 | 트리 차이 규모만 측정(1,167 파일). 기능 대응 미작성 |
| ③ 현재 ARM64 lagfx | 바깥 층 위 1·2·3항, 안쪽 미작성 |
| ④ 실제 Android GPU 실행 | 미조사 |

## 정정 및 갱신 (3차)

- 2차의 "로그만 남기는 후보 20개" 목록은 정규식 오분류를 포함했다(0x30, 0x33, 0x38은 처리됨). 정정본은 FIFO_OPCODE_MATRIX.md.
- C-013 진행: 업스트림 623d9f11(macOS 13 0x37→0x43)은 Henge의 Metal 백엔드(pvg_metal.m)의 변경이며, lagfx ARM64 경로에는 대응이 없었다(0x37 거부·집계만). **lagfx b54e1d3에서 0x37을 0x43으로 재포장**하도록 구현했다. 호스트 시험: arm64-exec-integ-unit이 같은 render+blit 체인을 0x37로 보내 동일 이미지를 확인(0x37 재포장 비활성 변이는 384행 assertion에서 실패). 한계: 실제 macOS 13 게스트에서의 확인은 없다.
- C-013 나머지: 1f0c0c60(macOS 14: 오브젝트 리스트 task offset 0x4000, 0x200바이트 surface 설명, surface 재시도/재생성), 73a9315a/ce2b938a(x420/420f 영상 surface, 텍스처 시작 위치)는 pvg_metal.m 변경이며 lagfx 쪽 대응 미조사. 텍스처 type 3을 type 2로 만드는 부분(623d9f11 후반)도 lagfx의 객체 생성에서 확인하지 않았다.

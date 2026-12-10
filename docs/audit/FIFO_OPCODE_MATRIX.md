# FIFO_OPCODE_MATRIX — lagfx 열거 오페코드별 처리 (x86 프로토콜 번호 체계)

기준: lagfx b54e1d3. 열거 `opcodes.h` 55개 값(별칭 제외). 각 채널 디스패처의 case 본문을 주석 제거 후 자동 분류했다("calls X" = 해당 함수 호출, "inline state"는 분류기가 판단하지 못한 본문 — 아래에서 직접 읽어 확인한 항목만 "로그만"으로 표기). `—` = 해당 채널에 case 없음.

주의: ARM64 모드의 실제 명령 번호는 이 열거와 다르다(0x43/0x44/0x45 등은 열거에 없고 compute 디스패처가 번호로 직접 처리). 표 아래 "표 밖" 두 줄 참조. 기준 구현(Henge)의 채널 명령은 0x38/0x44/0x43/0x45와 표시 1·2·8, Metal 백엔드가 있으면 `hv_pvg_metal_submit`이 나머지를 처리하는데, 그 쪽 명령 목록은 **아직 읽지 않았다**.

| 번호 | 이름 | ch0 | compute | display | 비고 |
|---|---|---|---|---|---|
| 0x00 | DEFINE_TASK2 | calls lagfx_task_define_task2 | — | — |  |
| 0x01 | DELETE_TASK | calls lagfx_task_delete_task | — | — |  |
| 0x02 | MAP_MEMORY2 | calls lagfx_memory_map_memory2 | — | — |  |
| 0x03 | UNMAP_MEMORY | calls lagfx_memory_unmap_memory | — | — |  |
| 0x04 | DEFINE_CHILD_FIFO | (분류 불확실) | — | — |  |
| 0x05 | DELETE_CHILD_FIFO | (분류 불확실) | — | — |  |
| 0x06 | INVALIDATE_RESOURCES | (분류 불확실) | — | — |  |
| 0x07 | DISCARD_RESOURCES | (분류 불확실) | — | — |  |
| 0x08 | DELETE_RESOURCE | (분류 불확실) | — | — | 로그만(기준 구현 root도 skip) |
| 0x09 | REPLACE_PHYSICAL | (분류 불확실) | — | — | 로그만(기준 구현 root도 skip) |
| 0x0a | GET_DEVICE_INFO | calls lagfx_op_get_device_info | — | — |  |
| 0x0b | GET_COMPUTE_INFO | (분류 불확실) | — | — |  |
| 0x0c | DELAY | (분류 불확실) | — | — |  |
| 0x0d | DEBUG | calls lagfx_op_debug | — | — |  |
| 0x0e | NOP | calls lagfx_util_nop | — | — |  |
| 0x10 | DISPLAY_ACK | — | — | calls lagfx_display_ack |  |
| 0x11 | DISPLAY_SET_PROPERTIES | — | — | (분류 불확실) |  |
| 0x12 | DISPLAY_SWAP_MAPPING | — | — | calls lagfx_display_swap_mapping |  |
| 0x13 | DISPLAY_CURSOR_SHOW | — | — | calls lagfx_display_cursor_show |  |
| 0x14 | DISPLAY_CURSOR_GLYPH | — | — | calls lagfx_display_cursor_glyph |  |
| 0x15 | DISPLAY_TRANSACTION2_DEP | — | — | log-only |  |
| 0x16 | DISPLAY_TRANSACTION3 | — | — | calls snprintf |  |
| 0x17 | DISPLAY_SET_SHARED_PAGE | — | — | (분류 불확실) |  |
| 0x18 | DISPLAY_SLEEP_STATE | — | — | (분류 불확실) |  |
| 0x19 | DISPLAY_COMPOSITOR_PARAMS | — | — | (분류 불확실) |  |
| 0x1a | DISPLAY_SET_ICC_PROFILE | — | — | (분류 불확실) |  |
| 0x1e | DISPLAY_EXT_1E | — | — | (분류 불확실) |  |
| 0x20 | EXEC_INDIRECT2 | calls lagfx_compute_exec_cmdbuf,lagfx_xg_reject [arm64분기] | calls display_command,lagfx_a64_display_count [arm64분기] | — | ARM64: ch0 거부(LAGFX_XG_REJ_ROOT_20), compute는 display_command로 넘김. 기준 구현과 동일 취지(주석) |
| 0x21 | EXEC_INDIRECT3 | (분류 불확실) | — | — |  |
| 0x22 | UNMAP_MEMORY_IMMEDIATE | — | (분류 불확실) | — |  |
| 0x23 | SYNCHRONIZE_DISCARD | (분류 불확실) | — | — |  |
| 0x24 | SET_OBJECT_LIST | — | (분류 불확실) | — |  |
| 0x25 | SET_OBJECT_PLACEMENT | — | calls lagfx_a64_res_enabled,lagfx_a64_res_forget [arm64분기] | — |  |
| 0x26 | DELETE_IOSURFACE_BACKING | calls lagfx_iosurface_delete_backing2 | — | — |  |
| 0x27 | IOSURFACE_CREATE | calls lagfx_iosurface_create_backing2 | — | — |  |
| 0x28 | IOSURFACE_LOOKUP | calls lagfx_iosurface_lookup | calls lagfx_iosurface_lookup | — |  |
| 0x29 | IOSURFACE_UPDATE | calls lagfx_iosurface_import_mach_port | — | — |  |
| 0x2a | IOSURFACE_UNMAP | calls lagfx_iosurface_unmap | — | — |  |
| 0x30 | DEFINE_CHILD_CHANNEL | calls lagfx_le32,lagfx_protocol_alloc_fifo_slot | — | — |  |
| 0x31 | FREE_VIRTUAL_CHANNEL | (분류 불확실) | — | — |  |
| 0x33 | SET_RESOURCE_HEAP | calls lagfx_le32,lagfx_protocol_find_task | — | — |  |
| 0x34 | CHANNEL_EVENT_34 | — | log-only | — |  |
| 0x35 | CHANNEL_EVENT_35 | — | log-only | — |  |
| 0x36 | CHANNEL_EVENT_36 | — | (분류 불확실) | — |  |
| 0x37 | CHANNEL_EVENT_37 | — | calls lagfx_compute_exec_cmdbuf,lagfx_xg_reject [arm64분기] | — | ARM64: lagfx b54e1d3부터 macOS 13의 0x37은 0x43으로 재포장(업스트림 623d9f11 대응). x86 모드는 레거시 워커 |
| 0x38 | DEFINE_HOST_TASK | calls lagfx_define_host_task | calls lagfx_define_host_task,lagfx_define_task_lists | — | ch0·compute 모두 처리(task root). ARM64 루트에서 기준 구현도 처리 |
| 0x39 | MAP_MEMORY_IMMEDIATE | — | calls lagfx_le32,lagfx_le64 | — |  |
| 0x3a | GET_DEVICE_INFO_2 | calls lagfx_op_get_device_info_2 | — | — | GET_DEVICE_INFO_2 처리(ops_misc.c). 기준 구현 루트도 처리 |
| 0x3b | NEW_USER_CLIENT | (분류 불확실) | — | — |  |
| 0x3c | UNKNOWN_3C | — | — | — |  |
| 0x41 | EXEC_INDIRECT_EXT_41 | (분류 불확실) | — | — |  |
| 0x42 | SYNCHRONIZE_RESOURCES | calls lagfx_sync_synchronize_resources | — | — | sync.c: "cache flush not implemented" — ARM64 도달/가시성은 C-010 미확인 |
| 0x80 | HEAP_TEX_SIZE_ALIGN | (분류 불확실) | — | — |  |
| 0x81 | RESET_RASTERIZATION_RATE | (분류 불확실) | — | — |  |
| 0x82 | DELETE_SHARED_TEX_BACK | (분류 불확실) | — | — |  |

표 밖(번호로 직접 처리): 0x43/0x45 ARM64 exec, 0x44 task 객체/배치 목록, 0x34/0x35/0x3e 동기화/무효화(홀드 조건에 등장), display 1·2·8(Apple 기준 구현이 처리).

확정된 로그만 처리(직접 읽음): ch0의 0x04, 0x06, 0x08, 0x09, 0x0b(TODO), 0x0c, 0x31, 0x3b, 0x41, 0x80(TODO), 0x81. 나머지 "(분류 불확실)"는 개별 확인 전까지 미판정.

**이전 문서(GPU_FEATURE_MATRIX 2차) 정정**: 로그만 후보 20개 중 DEFINE_CHILD_CHANNEL(0x30), SET_RESOURCE_HEAP(0x33), DEFINE_HOST_TASK(0x38)은 실제로 처리 코드가 있다(정규식 오분류).

# SOURCE_COVERAGE — 감사 범위 (분모 고정 전, 완료율 없음)

작성일 2026-12-10. 이 문서는 "무엇이 존재하고, 그중 이번 감사에서 실제로 읽은 것이 무엇인가"만 적는다.
완료율은 분모(감사 대상 함수/기능 목록)가 확정되기 전이므로 **계산하지 않는다**.

## 1. 분모 후보 (파일·행 수, 측정값)

| 저장소 | 영역 | 파일 수(.c/.h/.m/.mm/.java/.S/.cpp) | 행 수 |
|---|---|---|---|
| henge | core | 25 | 9,355 |
| henge | host | 152 | 30,803 |
| henge | devices | 52 | 13,483 |
| henge | ios | 17 | 2,039 |
| henge | android/app | 98 | 20,884 |
| henge | tests | 236 | 34,877 |
| henge | tools | 202 (대부분 스크립트) | 947 (C/Java만) |
| henge | third_party | mbedtls 265, libzip 146, libimobiledevice 126, libplist 57, idevicerestore 41, glue 26, usbmuxd 16, lzfse 9, libtatsu 5 | 미측정 |
| lagfx | src | 304 | 96,462 |
| lagfx | tests | 359 | 79,074 |
| lagfx | examples / include | 22 / 3 | 4,345 / 797 |

third_party는 외부 코드이므로 "수정분(업스트림 대비 M)"만 감사 대상 후보로 둔다. 전체를 분모에 넣지 않는다.

## 2. 업스트림 대비 변경 규모 (트리 diff, 측정값)

주의: 아래 수치는 'fork가 바꾼 양'이 아니라 '두 트리의 차이'다. 삭제(D) 75건에는 업스트림이 공통 조상(17e9ed9d, 2026-11-09) 이후 추가한 파일(tl/ 48건 등)이 포함된다. (이전 판의 "merge-base 없음, 446커밋"은 얕은 복제 때문이었고 COMMON_PARITY 0절에서 정정했다. 실제 업스트림 전용은 165커밋.)

- henge: 업스트림 `Leviidev/Henge` main = 7b557301. fork 대비 1,223 파일 변경(추가 1,016 / 수정 132 / 삭제 75), +122,981 / −28,933.
  이 중 build-netprobe/obj 108개는 빌드 산출물이므로 코드 분모에서 제외해야 한다(제외 기준은 미확정).
- henge host/core/devices: 207 파일(추가 140 / 수정 63 / 삭제 4), +30,902 / −4,255.
- lagfx: 업스트림 `MattJackson/libapplegfx-vulkan` main = 7574eac0. 1,167 파일 변경(추가 1,071 / 수정 96), +185,291 / −1,768.
  tests/fixtures가 525개이므로 코드 분모와 데이터 분모를 분리해야 한다.

## 3. 실제로 읽은 범위 (이번 세션 전체, 솔직한 목록)

"읽음" = 함수 본문을 열어 동작을 추적함. "실행" = 호스트 시험으로 확인함. 나머지는 모두 **미조사**.

| 영역 | 파일/함수 | 상태 | 근거 |
|---|---|---|---|
| lagfx 쓰기 되돌림 | `arm64_resources.c` ms_record_down/ms_mark_rows/ms_mark_all/ms_mark_blit_dst/buf_tex_copy/blit_303/wb_readbench | 읽음+수정+실행 | 커밋 20877be, 1fff7e3, e3706eb(로컬) · wb-dirty-unit, wb-audit-unit |
| lagfx 좌표 기록 | `arm64_capture.c`/`arm64_capture_rec.h`/`arm64_exec_run.c` cap_lite | 읽음+수정+실행 | 9caa9e4 · arm64-capture-unit |
| lagfx 비동기 파이프라인 | `pipeline_async.c`, `arm64_exec_run.c` 약 1007–1090행 소비 경로 | 읽음(결함 없음), 수정 없음 | 기존 quarantine/transient/DEVICE_LOST 시험 |
| henge 네트워크 | `net_status.h`, `G7NetStatus.java`, runner 선택(guestNet) | 부분 읽음 | 복구 화면 실패 단계 미확정 |
| henge CI | android-g7lagfx.yml LAGFX_SHA 고정, build-info.txt | 읽음 | CI 로그 |
| 나머지 | core 전체, host 대부분, devices 전체, ios 전체, android/app 대부분, lagfx src/vulkan·air2spv·translate·handlers·dispatchers | **미조사** | — |

즉 lagfx src 96k행 중 읽은 것은 위 표의 쓰기 되돌림·좌표·비동기 경로뿐이고, henge 쪽은 네트워크·CI 일부뿐이다.
따라서 "전수 감사"는 아직 **시작 단계**이며, 이 문서가 그 사실의 기준선이다.

## 4. 검증 층 분리

| 층 | 의미 | 현재 확보 |
|---|---|---|
| 소스 감사 | 코드를 읽고 판정 | 위 3절 범위 |
| 호스트 | meson 359개(기준선) → 365개(원장 430) | 기준선 OK 331 / 기대실패 22 / 건너뜀 6 / 실패 0; 현재 OK 337 / 22 / 6 / 0 |
| CI | Actions 빌드·APK | 엔진 run 48671690151, APK run 48671748641 성공(원장 430). 산출물 직접 다운로드는 프록시 차단 |
| 기기 | Y700 / S23 / S26 | 사용자 시험 필요, 이번 감사에서 새로 확보한 것 없음 |
| 시각 | 화면 결과 | 없음 (1920×1080 어긋남 원인 미확정) |

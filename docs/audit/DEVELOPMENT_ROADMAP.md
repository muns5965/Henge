# DEVELOPMENT_ROADMAP

제품 개발은 감사와 병행한다. 상태는 사실 기준(미착수 / 진행 / 호스트 검증 / 기기 대기).

## 제품 개발 (식별자는 최상위 영역 A/B/C/INT/DEV 기준)

| # | 항목 | 상태 | 다음 단계 |
|---|---|---|---|
| C-001 | 쓰기 되돌림 blit dirty 행 한정 | 호스트 검증 완료, 기기 대기 | Y700에서 `WB_DIRTY=1` 실행, 복사 바이트 비교 |
| C-002 | G1 세대 중복 복사 제거 (`clean_sync`/`stale_no_tracked_write` 우선) | 미착수 | 안전 시험(비추적 쓰기, alias, Ref 재사용, CPU 쓰기, GPU 실패, 장치 재생성) 먼저 |
| C-003 | `tex_written`/`load_not_load` 한정 | 미착수 | 안전한 경우만, 바이트 기준 선택 |
| C-004 | READBENCH ON/OFF 결과 동일성, ≥1 MiB 실경로 | 진행(소형면만) | 큰 면 합성 시험 |
| C-005 | RT Ref ≡ Pass 키 소스 확인 | 미착수 | exec 경계, Task, RT 세대, specialization pipeline 추적 |
| B-001 | 복구 화면 네트워크 | 소스 추적 1차, 결함 미발견 | 기기에서 게스트 인터넷 ON 실행 |
| C-006 | async VkResult 소비 경로 | 읽기 완료, 결함 없음 | 오류 주입 시험 추가, −13 맹목 재시도 금지 |
| DEV-001 | APK inner SHA/signer, capture-window CI | 일부 | 자동 검증 스텝 |
| INT-001 | 1920×1080 (480,270) 어긋남 | 원인 미확정 | 기기 1회 실행(아래) |

## 갱신 2026-12-11 (원장 430 기준)

- C-001은 WB_DIRTY_DIFF(lagfx 60ce679)와 SSA variant 5(3b20eaa)로 이어졌고 기기 결과 전에는 확장하지 않는다(G1도 동일).
- INT-001((480,270))은 임의 보정 없이 조사 중이며 원인 미확정. B-001 복구 화면 네트워크는 순서 로그(net 단계 상태줄)가 추가되었으나 기기 미검증.
- 기기 자료 없이 진행 가능한 항목(공통 엔진, A): 충돌 22개 비교 완료(THREE_WAY_CONFLICTS), DNS 수명 이식 완료(577bbf70). 남은 후보: vm 파괴/재생성(hv_vm_destroy, 같은 프로세스 재생성), 일시정지/재개(미이식), hv_vmapple_destroy — 모두 설계 규모가 커서 별도 결정 필요.
- 기기 자료가 필요한 항목: B-022..B-031 전부의 기기 검증, 오디오(AAudio) 실출력, 변화 감지 캡처 예산, WB_DIRTY_DIFF/SSA 5 효과.
- 상위 7b557301 이후 커밋은 상위 원격이 없어 확인하지 못했다(미조사).

## 감사 (이 문서군)

| 항목 | 상태 |
|---|---|
| SOURCE_COVERAGE / TEST_COVERAGE | 작성됨(기준선) |
| COMMON_PARITY | 파일 수준만. `tl/`은 fork의 삭제가 아니라 업스트림 신기능 미반영으로 확인 |
| ANDROID_FEATURES | 표 골격. 읽은 범위 한정 |
| GPU_FEATURE_MATRIX | 읽은 경로 한정 |
| INTEGRATION_MATRIX | 골격 |
| 분모 확정 | 미완 — 완료율은 그 뒤에만 |

그래픽 비중 수치는 근거가 없어 삭제했다.

## 감사 우선순위 제안

1. 업스트림 전용 165커밋(공통 조상 17e9ed9d 이후) 중 fork에 필요한 것 분류(tl/ Mach-O 로더·dmg 읽기 포함), 충돌 22개 파일부터 파일 단위 비교(cherry-pick 일괄 적용 금지)
2. `core/` 수정 diff 분류(Android 전용 vs 동작 변경)
3. lagfx 건너뜀 5개용 실제 AIR 샘플 확보
4. android/app 입력·오디오·USB 소스 읽기

## 기기 시험 (한 번)

APK Henge 9547fe1c, 1920×1080, async capture ON, Render Replay ON, draw diag ON, GPU Dump ON, WB Audit ON, "GPU 되쓰기 범위" = 1, Pipeline async compile OFF, 복구 화면 네트워크를 보려면 게스트 인터넷 ON. 끝나면 "실행 자료 내보내기". 제품 성능 비교용 실행은 감사/Replay/Dump를 끄고 따로 한다.

# 브랜치 통합 현황 (2026-12-10, 전수 비교)

주 개발 브랜치: Henge `research/capture-window`, lagfx `research/exec-key-reserve`. APK도 이 조합(`android-g7lagfx.yml`의 `LAGFX_SHA` 핀)으로 빌드한다. 삭제·강제 푸시는 하지 않는다.

방법: 모든 원격 브랜치(Henge 33, lagfx 73)에 대해 `git rev-list --count <주 브랜치>..<브랜치>`로 주 브랜치에 없는 커밋 수를 계산했다(두 저장소 모두 unshallow 후).

## 결과
| 저장소 | 브랜치 | 주 브랜치에 없는 커밋 | 판정 |
|---|---|---|---|
| lagfx | research/android-memory-correctness | 7 (커서 오류 복구, 모의 시험) | **병합함** (9909d35): 현재의 제한 대기/장치 상실 처리와 충돌을 해결해 통합, 모의 시험을 meson에 등록 |
| lagfx | 나머지 72개 | 0 | 이미 통합됨 |
| Henge | research/g7-unified | 3 (README 갱신, 핀, 원장 410) | README는 내용이 이미 동일, 핀은 구버전이라 불필요, 원장 410은 주 브랜치에 별도 410이 있어 이중 번호가 되므로 반영하지 않음 → 사실상 통합됨 |
| Henge | main | 2 (README 문서) | 원본 기준 보존용, 반영 대상 아님 |
| Henge | research/gpt-vulkan-render-test | 62 | 제품 코드가 아닌 GPT 시험 하네스(워크플로 2개, tests/gpu-android-gpt/*: AIR 코퍼스, 단위 시험 빌더, 시험용 Activity). 병합하지 않고 보존. 6건 건너뜀 시험의 AIR 입력 확보(DEV-?)에 쓸 수 있는지 추후 확인 |
| Henge | 나머지 29개 | 0 | 이미 통합됨 |

## 주의
- "통합됨"은 커밋 이력이 포함된다는 뜻이며, 이후 되돌림/재작성으로 기능이 바뀌었는지는 별도 확인이 필요하다.
- 임시 기능 브랜치는 검증 후 주 브랜치에 병합하고, 목적 없이 통합 브랜치를 새로 만들지 않는다.

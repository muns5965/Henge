# 공통 개발 원칙 (모든 에이전트·작업자 공통)

Henge Android는 별개의 가상화 엔진이 아니라, 기존 Henge(Leviidev/Henge) 공통 엔진에 Android 지원을 더하는 작업이다.

1. 새 기능을 만들기 전에 업스트림 최신 main에 같은 기능이 있는지 먼저 확인한다(`git fetch https://github.com/Leviidev/Henge main:refs/remotes/leviidev/main`, 참조만 추가, 기록 변경 없음).
2. 있으면 재사용한다. 독자 재구현은 업스트림에 없거나 재사용이 불가능할 때만, 그 이유를 적고 한다.
3. 플랫폼 차이(Android 입력 수신, 화면 표시, 파일·메모리 관리, Vulkan 백엔드)만 어댑터·별도 백엔드로 분리한다.
4. 공통 엔진의 결함은 공통 영역에서, Android 전용 결함은 Android 영역에서 고친다.
5. 업스트림 전체를 덮어쓰지 않는다. 입력, xHCI, 오디오, 네트워크 등 영역별로 동등성을 비교하고 선별 반영한다.
6. 결과 보고에 다음을 구분한다: 업스트림 재사용 코드 / 업스트림에서 가져온 신규 기능 / Android 전용 구현 / 독자 신규 구현과 그 필요성.
7. 업스트림 분류 기준: 그대로 재사용 가능 / 일부 수정 후 재사용 / Android 전용 대체 필요 / 기존 Android 구현과 충돌 / 현재 범위 밖.
8. 양쪽 플랫폼(기존 Apple 경로, Android) 회귀를 함께 확인한다.

현황 비교: `docs/research/upstream-input-comparison.md`.

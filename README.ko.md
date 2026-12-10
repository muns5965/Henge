# Henge — Android / ARM64

[English](README.md) · [한국어](README.ko.md) · [원본 Henge](https://github.com/Leviidev/Henge) · [기존 iOS README](https://github.com/muns5965/Henge/blob/17e9ed9de5dd2aead31468c55ad4af0cd8df7a9b/README.md)

**개발 현황: 2026년 12월 10일 — 실험적 Android 포팅이며, 완성된 macOS 에뮬레이터가 아닙니다.**

Henge는 원본 Henge의 ARM64 CPU/JIT/MMU 및 가상 장치를 Android용으로 확장하여 macOS 게스트를 실행하는 프로젝트입니다. QEMU 기반 재작성이 아닙니다. Android 그래픽 백엔드는 [libapplegfx-vulkan](https://github.com/muns5965/libapplegfx-vulkan)을 통해 게스트 PVG 명령을 Vulkan으로 변환·실행합니다.

## 다운로드 및 소스

- [Android 시험용 APK (ZIP 아티팩트)](https://github.com/muns5965/Henge/actions/runs/48446796739/artifacts/16354383749) — Henge `edf37283`, lagfx `1fff7e3`.
- [Android CI 성공 기록](https://github.com/muns5965/Henge/actions/runs/48446796739) — 확인 당시 아티팩트 유효, 2027년 1월 9일 만료 예정. GitHub 로그인이 필요할 수 있으며 ZIP에서 APK를 추출하여 설치합니다.
- [Android 개발 브랜치](https://github.com/muns5965/Henge/tree/research/g7-unified) · [capture-window 브랜치](https://github.com/muns5965/Henge/tree/research/capture-window) · [Android 빌드 워크플로](https://github.com/muns5965/Henge/tree/research/g7-unified/.github/workflows).
- 기본 main 브랜치는 원본 엔진 기준 소스를 유지하며 Android 소스는 research 브랜치에 있습니다. 빌드 성공은 실기기 동작 성공과 다릅니다.

## 현재 구현 현황

| 영역 | 상태 및 근거 |
| --- | --- |
| ARM64 에뮬레이션 | JIT/MMU, VMAPPLE 장치, Android 실행기 구현 |
| IPSW 복원 | S26 Ultra에서 복원 완료 보고(clone-004/005) |
| Recovery | 복구 화면 및 Vulkan 실제 렌더링 확인; S23 Ultra 설치 화면 진입 보고, 인터넷 연결 요구 미해결 |
| 일반 macOS 데스크톱 | 안정적인 일반 부팅 및 전체 대화형 설치 완료는 현재 근거로 확정되지 않음 |
| 그래픽 | PVG 재생, AIR→SPIR-V, Vulkan 렌더링, 특수화 셰이더 구현; 화면 정확성 미완 |
| 드라이버 | 시스템 Vulkan 및 선택형 Mesa Turnip/libadrenotools; 기기별 동작 차이 있음 |
| 저장소 | COW 복제본 동작 확인; 별도 AUX/overlay 및 원본 보존 |
| 입력 | 상대 마우스, USB 태블릿, 키보드, 실시간 화면 조작 구현; 포인터 정확도와 최신 경로 실기기 검증 필요 |
| 네트워크 | libslirp/DNS 경로 개발 중; Recovery/BaseSystem 연결 미해결 |
| 오디오 | Android 동작 성공 미확인 |
| KVM/AVF | 연구 대상이며 Android 가속 백엔드 구현 완료 아님 |

## 기기별 확인 현황

| 기기 | 관측·보고된 결과 | 남은 문제 |
| --- | --- | --- |
| Galaxy S26 Ultra | IPSW 복원, Recovery, 게스트 렌더링 | 일반 데스크톱, 픽셀 정확도, 최신 APK 미검증 |
| Galaxy S23 Ultra | Recovery/설치 화면 진입 보고 | 설치 네트워크 요구, 렌더링 오류 |
| Lenovo Legion Y700 (TB320FC / Adreno 730) | 실제 렌더링 및 1920×1080 / 1280×720 진단 실행 | 1920×1080 창 위치 이동, Write-back 비용 |
| Galaxy Tab S8 | 이전 성공 사례 보고 | 현재 빌드의 동일 조건 검증 필요 |

서로 다른 빌드와 설정에서 얻은 결과이며, 호환성 인증이나 최소 하드웨어 사양을 의미하지 않습니다.

## 설치 및 시험

1. ARM64 Android 기기에 시험용 APK를 설치합니다. IPSW, VM 디스크, overlay용 충분한 저장공간을 확보하고 기존 VM 데이터는 보존합니다.
2. Henge JIT Probe에서 지원 IPSW를 준비합니다(문서상 복원 대상은 macOS Sequoia 15.6.1).
3. ROM/DFU 준비 기능을 실행하고 필요한 경우 Apple ROM 다운로드를 허용합니다. 복원 전 ROM 및 VM ECID 준비 여부를 확인합니다.
4. 별도 런처 Henge G7 실행에서 신규 복원용 G7-EXEC를 선택합니다. 준비 상태와 복원 동의 내용을 확인한 뒤 시작합니다. G7-PRE는 읽기 전용이며 ROM/ECID를 생성하지 않습니다.
5. 복원 완료 후 지원되는 Clone Boot/Direct Boot를 사용합니다. 기존 기준 디스크를 보존하고 실험은 새 COW 복제본에서 수행합니다. 오류 진단만을 위해 기존 VM을 삭제하거나 재생성하지 않습니다.
6. 오류 보고에는 기기, Android 버전, APK 커밋, Vulkan 드라이버, 해상도, 옵션 및 동일 실행의 ZIP을 포함합니다. 성능 측정 시 감사·Replay·GPU Dump를 끄고 동일 조건으로 비교합니다.

[상세 한글 복원 안내](https://github.com/muns5965/Henge/blob/research/g7-unified/docs/android-g7-restore-guide-ko.md) · [Android 포팅 문서](https://github.com/muns5965/Henge/blob/research/g7-unified/docs/android-port-notes.md)

## GPU 및 성능 현황

- 12월 4일 S26 실행: Draw 16,354건 중 16,226건 처리(99.22%), GPU 제출 실패 0건. 단일 실행의 명령 처리율이며 Metal 호환성이나 픽셀 정확도가 아닙니다.
- 12월 10일 Y700 보고: 1920×1080에서 창 위치 이동 재현, 1280×720에서는 중앙 유지. 원인은 미확정이며 해상도 하향은 우회책이지 근본 해결이 아닙니다.
- 특수화 셰이더 변형 슬롯 및 캐시 처리 개선. Qualcomm Vulkan UNKNOWN(-13), PSO 불일치, Pipeline 수명 및 오류 소비 경로는 조사 중입니다.
- 선택형 비동기 캡처, 초기 프레임 저장, coordinate-lite 기록, 동일 실행 PNG/index ZIP 내보내기 구현. 최신 실기기 동작과 비용은 미검증입니다.
- Write-back Dirty 모드 1은 무작위 호스트 시험에서 기존 복사량의 73%를 기록했습니다(27% 절감). 기본 모드는 0이며 실기기 효과와 안전성은 미확인입니다.
- 최신 READBENCH는 staging/RAM 복사 및 해시 속도를 측정합니다(감사 ON 실행에서 조건을 충족하는 처음 6회). 진단 기능이며 성능 개선 자체는 아닙니다. staging 병목은 가설이며 Generation/Dirty 개선은 미구현입니다.
- 최신 보고 호스트 시험: 331건 통과, 예상 실패 22건, 건너뜀 6건, 예상 외 실패 0건. Java 검사 통과. 최신 APK의 실기기 검증은 미실시입니다.

## 개발 계획

| 우선 과제 | 개발 내용 |
| --- | --- |
| 정확성 | 1920×1080 좌표, 셰이더/Pipeline 실패, 리소스 수명, device 재생성 및 비동기 오류 전달 |
| 설치 | Recovery 네트워크, 안정적 일반 부팅 및 실제 macOS 설치 완료 |
| 성능 | Write-back/readback 대역폭, 안전한 generation 기반 복사 생략, 장치 잠금, 캡처·JIT 비용 |
| 검증 | 병합 키 독립 Mutation, 동일 조건 기기 비교, 예상 실패 분류 및 sanitizer 시험 |

## 아키텍처 및 소스 출처

`macOS guest → Henge ARM64/JIT/MMU + VMAPPLE → PVG bridge → libapplegfx-vulkan → Vulkan driver → Android display`

원본 Henge 엔진과 Apple Metal 백엔드의 출처는 Leviidev 및 기여자입니다. Android 실행기/UI, 입력, PVG 통합은 해당 엔진의 확장이며 Vulkan 백엔드는 MattJackson/libapplegfx-vulkan을 확장합니다. Qualcomm Vulkan은 외부 런타임이며 Mesa Turnip과 libadrenotools는 선택형 구성입니다. SnapMetal, SnapAdreno, air2ir3, HyperWin은 연구 참고 자료이며 확인된 코드 의존성이 아닙니다. 파일·함수 단위 출처 전수 검증은 미완료입니다.

[개발 원장(409까지)](https://github.com/muns5965/Henge/blob/edf3728316517d801747889e95e68b6173362235/docs/research/followup-ledger.md) · [아키텍처](https://github.com/muns5965/Henge/blob/research/g7-unified/docs/architecture.md) · [기존 GPU 처리 현황 자료](https://github.com/muns5965/libapplegfx-vulkan/blob/b081343/docs/g7-gpu-coverage-census.md)

## 라이선스

[GPL-2.0-or-later](LICENSE) — 원본 Henge 및 기여자. 외부 구성 요소는 각 라이선스를 따릅니다. [라이선스 안내](https://github.com/muns5965/Henge/blob/research/g7-unified/docs/licensing.md)를 참조하십시오. macOS와 부팅 ROM은 Apple의 권리 대상이며 Henge에 포함하여 배포하지 않습니다. Apple에서 취득해야 합니다.

코드 구현, 호스트 시험, CI, 실기기 실행 및 화면 정확도는 별개의 검증 단계입니다. 영문과 한글 문서를 함께 갱신합니다.

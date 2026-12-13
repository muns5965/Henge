# iPad 참조 시험을 Swift Playgrounds로 실행하기 (PC, 개발자 계정, 사이드로더 없이)

**먼저 분명히 해 둘 것**

- Swift Playgrounds에서 실제로 열리고 실행되는지는 **확인하지 못했습니다.** 이 패키지를 만든 환경에는 iPad도 Swift Playgrounds도 없습니다.
- CI가 하는 검증은 "같은 소스가 iOS SDK로 컴파일되는가"뿐입니다. `Package.swift`의 형식은 제가 알고 있는 Swift Playgrounds 앱 패키지 형식대로 쓴 것이라, **처음 열어 본 뒤 고쳐야 할 수 있습니다.**
- 가장 큰 위험: 이 패키지는 C 소스(시험의 계산 핵심, `Core/*.c`)를 C 대상으로 포함합니다. Swift Playgrounds가 C 대상을 빌드하는지 확인하지 못했습니다(미확인). 열기 또는 빌드 단계에서 거부되면 아래 "열리지 않을 때"대로 오류 문구를 캡처해 보내 주세요. 그 경우 C를 Swift로 옮기는 별도 작업이 필요합니다.
- 기존 IPA 경로(사이드로더용)는 그대로 있고 바뀌지 않았습니다. 이 방법이 안 되면 IPA를 쓰면 됩니다.

## 포함 범위 (IPA와 비교)

| 항목 | IPA | Swift Playgrounds 패키지 |
|---|---|---|
| 스모크 시험 (계산 1 + 그리기 1) | 있음 | 있음 |
| 1단계 USB 통신 시험 | 있음 | **없음** (Henge 트리의 virtio, USB 호스트 소스와 헤더 경로가 필요해서 패키지에서 뺐음) |
| Metal 기본 시험 | 있음 | 있음 |
| 2단계 (실패 번들 ZIP 가져오기, 고정 셰이더 목록 실행, 결과 ZIP) | 있음 | 가져오기와 결과 ZIP은 있음. **고정 셰이더 목록(5개)은 빠짐**: 라이선스 검토 중이라 패키지에 넣지 않았고, 결과에 "stock shaders omitted in this package: licence review pending"으로 건너뜀 표시 |
| 3단계 (265개 항목, 결과 ZIP) | 있음 | 있음 (같은 소스, 같은 C 파일, 3단계용 셰이더 5개만 포함) |

3단계 265개 항목은 다시 쓰지 않았고, IPA와 같은 파일을 복사해 만듭니다. 생성 스크립트 시험이 C 소스, 헤더, 셰이더가 IPA 쪽과 바이트 단위로 같은지 확인합니다. Swift 파일은 맨 앞에 `import RefTestC` 한 줄만 더해집니다.

## 순서

1. **내려받기.** iPad의 Safari에서 GitHub의 이 저장소, Actions 탭, "Build Henge Reference Test Swift Playgrounds package" 실행 기록을 엽니다. 맨 아래 Artifacts의 `HengeRefTest-swiftpm-...`를 누르면 zip이 내려받아집니다(GitHub 로그인 필요).
2. **압축 풀기.** 파일 앱의 "다운로드"에서 그 zip을 누릅니다. 안에 `HengeRefTest.swiftpm.zip`이 한 번 더 들어 있으니 그것도 한 번 눌러 풉니다. `RefTest.swiftpm` 폴더가 생깁니다. 아이콘이 일반 폴더가 아니라 앱 패키지 모양이어야 합니다.
3. **Swift Playgrounds에서 열기.** `RefTest.swiftpm`을 길게 눌러 "공유" 또는 "다음으로 열기"에서 Swift Playgrounds를 고르거나, Swift Playgrounds 안에서 "파일 열기"로 선택합니다. 필요한 버전은 Swift Playgrounds 4.x이고 iPadOS 16 이상입니다(패키지 최소 iOS 16.0으로 지정). 정확히 어느 4.x부터인지는 미확인입니다.
4. **허용.** "신뢰할 수 있는 앱인가" 같은 확인이 나오면 허용합니다. 앱 실행은 Playgrounds의 실행(재생) 버튼으로 합니다. 첫 빌드는 시간이 걸릴 수 있습니다.
5. **스모크 시험.** 화면 맨 위 "스모크 시험 실행" 버튼을 누릅니다. 계산 1줄, 그리기 1줄이 PASS로 나와야 하고 마지막 줄이 "스모크 시험 통과"여야 합니다. 이 단계에서 FAIL이거나 아무것도 안 나오면 3단계를 돌리지 말고 화면을 캡처해 보내 주세요.
6. **3단계 실행.** "3단계 실행" 버튼을 누르고 끝날 때까지 앱을 앞에 둡니다. 끝나면 "3단계 결과 ZIP 내보내기"가 나타납니다.
7. **내보내기.** 그 링크를 눌러 공유 시트에서 "파일에 저장"을 고르고 파일 앱에 저장합니다. 이어서 아래 "결과 텍스트 공유"로 로그 텍스트도 저장합니다.
8. (선택) 2단계: "번들 ZIP 가져오기"로 안드로이드에서 만든 g7_aircap 계열 ZIP을 고르고 "Metal로 실행"을 누른 뒤 "결과 ZIP 내보내기".

## 보내 줄 것

- 3단계 결과 ZIP(`henge-reftest3-숫자.zip`)과 로그 텍스트
- 스모크 시험 화면 캡처 (통과해도 보내 주세요)
- 2단계를 했다면 그 결과 ZIP

## 열리지 않거나 빌드가 실패할 때

- 오류 문구가 보이는 화면을 **그대로 캡처**해서 보내 주세요. 문구 한 줄이 원인(C 대상 미지원, 매니페스트 형식, 최소 버전 등)을 가리킵니다.
- 패키지 안 `Package.swift`의 맨 위 주석에 "미확인"이라고 적혀 있습니다. 첫 실제 열기 결과에 따라 생성 스크립트(`tools/make-reftest-swiftpm.sh`)를 고친 뒤 CI에서 새 zip을 받습니다.
- 파일 앱에서 폴더가 앱 패키지로 인식되지 않으면 zip을 풀 때 이름이 바뀌지 않았는지(`RefTest.swiftpm`) 확인합니다.

## 알려진 한계

- Swift Playgrounds 실행은 미확인이고, CI는 컴파일만 검사합니다(스텁으로 `Bundle.module`을 대신해 컴파일). 리소스(3단계 셰이더 `s3_*.metal.txt`)가 실제 앱에서 `Bundle.module`로 찾아지는지는 미확인이며, 코드는 `Bundle.module`을 먼저, 없으면 `Bundle.main`을 찾습니다. 못 찾으면 셰이더가 "missing ...metal.txt"로 기록됩니다.
- 파일 앱의 "이 iPad의 앱 폴더"에 결과가 자동으로 보이는 설정(파일 공유 키)은 기본으로 넣지 않았습니다. 내보내기는 공유 시트로 합니다. 생성 스크립트에 `REFTEST_SPM_INFOPLIST=1`을 주면 그 키를 넣는 Info.plist 옵션이 켜지지만, 이것도 Playgrounds에서 받아들이는지 미확인입니다.
- 화면 첫 로그 문장에는 USB 시험 설명이 남아 있지만 이 패키지에는 USB 버튼이 없습니다.
- Swift Playgrounds는 앱이 백그라운드로 가면 멈출 수 있습니다. 3단계 실행 중에는 화면을 켜 두세요.
- 한 번에 받는 zip은 두 겹입니다(GitHub 아티팩트 zip 안에 `HengeRefTest.swiftpm.zip`).

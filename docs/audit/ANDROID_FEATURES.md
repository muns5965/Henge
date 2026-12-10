# ANDROID_FEATURES — B. Android 추가/변경 기능

측정: 업스트림에 없는 `android/app` 파일 148개 추가(diff), 현재 android/app 소스 98개 / 20,884행, tests/java 65개 추가.
아래 표의 "근거"는 이번 세션에서 읽거나 실행한 것만이다.

| 기능 | 위치 | 소스 감사 | 호스트 | CI | 기기 | 비고 |
|---|---|---|---|---|---|---|
| G7 clone 부팅 환경변수 구성 (WB_AUDIT/READBENCH 주입·제거) | `G7CloneBoot.java` ~278행 | 읽음 | `G7CloneBootTest` 통과 | APK 9547fe1c 빌드 | 미시험 | 검증된 값만 환경에 넣음 |
| 게스트 네트워크 상태 표시 | `G7NetStatus.java` ← `g7-net-status:` | 부분 읽음 | 일부 | — | 미시험 | 단계(dhcp/dns/tcp/tls) 판독 |
| net runner 선택 (`guestNet`, 기본 false) | runner 선택 코드 | 읽음 | slirp-net-test는 libslirp 없어 건너뜀 | — | 미시험 | `--boot-mode recovery`는 runner가 거부 |
| 실행 자료 내보내기 | 앱 UI | 미조사 | — | — | 사용자 사용 | 진단 로그 수집 경로 |
| capture-window / early-frame 진단 | lagfx cap_lite + 앱 설정 | 읽음(lagfx 쪽) | arm64-capture-unit | 통과 | 일부(584bd197 실행) | 앱 쪽 UI는 미조사 |
| S23 설치·clone 호환 | 설치/clone 코드 | 미조사 | — | — | 사용자 확인 필요 | 금지 사항: 깨뜨리지 말 것 |
| APK 서명/내부 SHA | CI build-info.txt | 읽음 | — | 기록됨 | — | inner SHA/signer 검증 자동화(F)는 미완 |

## 한계

- 앱의 입력(터치/키보드/마우스) 정확도, 오디오, USB, 저장소/디스크 이미지 처리 등 Android 고유 기능은 **소스를 읽지 않았다**. 행을 만들지 않은 이유는 존재 확인 전에 판정을 적지 않기 위해서다.
- 98개 소스 중 이번에 연 파일은 위 표의 2~3개뿐이다.

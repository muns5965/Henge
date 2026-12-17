# 미결 사항 관리대장 (issue register)

이 파일은 `tools/render-issue-register.py`가 `docs/research/issues.json`(원본)과 `open-items-register.md`(기존 행, OIR-n으로 가져옴)에서 만든다. **직접 고치지 말고 issues.json을 고친 뒤 다시 만든다.** `followup-ledger.md`는 작업 이력으로 유지한다.

규칙: 문서 작성만으로 완료 처리하지 않는다. 구현·호스트·CI·APK·기기 검증을 따로 적는다. 현재 상태는 항상 최신으로 갱신하고, 지난 해결 시도는 각 항목의 이력에 남긴다. 작업 시작 전 이 장부를 읽고, 끝날 때 갱신한다. 담당: 에이전트를 실행하고 있지 않으므로 모두 총괄(단일).

## 집계

| 상태 | 정리된 항목(issues.json) | 기존 행 중 별도 항목으로 남는 것(OIR) | 합계(중복 제거) |
|---|---|---|---|
| ⚪ 미판정 | 0 | 22 | 22 |
| 🔴 미착수 | 14 | 0 | 14 |
| 🔵 분석중 | 5 | 2 | 7 |
| 🟡 개발중 | 0 | 0 | 0 |
| 🟠 검증대기 | 2 | 1 | 3 |
| 🟣 부분해결 | 0 | 1 | 1 |
| ⚫ 보류 | 2 | 0 | 2 |
| 🟢 완료 | 0 | 0 | 0 |
| 🔄 재발 | 0 | 0 | 0 |
| 합계 | 23 | 26 | 49 |

기존 OIR 36행 중 14행은 정리된 항목에 대응(중복 제거), 22행은 아직 사람이 판정하지 않아 미판정으로 남는다.

기존 행은 문자열로 상태를 추정하지 않는다. 사람이 판정한 것만 상태를 가지고, 나머지는 미판정(⚪)이다.

## 정리된 항목

| ID | 문제 | 상태 | 우선 | 담당 | 구현 | 호스트 | CI | APK | 기기 | 다음 작업 |
|---|---|---|---|---|---|---|---|---|---|---|
| BOOT-001 | 약 30초·95초 게스트 명령 공백 (task 2 REDEFINE 직후) | 🔵 분석중 | P0 | 총괄 | - | - | - | - | N | 스왑·major fault 시점 대조, 네트워크 ON/OFF, 진단 캡처 OFF 비교(강제 단축·주입 금지) |
| BOOT-002 | Language 이후 초기 설정 진행·데스크톱 진입 | 🔴 미착수 | P0 | 총괄 | - | - | - | - | N | 진행을 막는 최초 조건 조사 |
| DISP-001 | 좌상단 800×600(또는 960×540)만 표시 | 🔵 분석중 | P0 | 총괄 | - | - | - | - | N | - |
| GPU-001 | 우측·하단 초록 L 테두리 | 🔵 분석중 | P0 | 총괄 | Y | Y | N | N | N | GPU-003로 실제 디스패치 8·9 재현 후 수정 APK 1회 빌드, 기기 확인 |
| GPU-002 | 컴퓨트 커널 캐시 정합성 (task, ref 재사용) | 🟠 검증대기 | P0 | 총괄 | Y | Y | N | N | N | in-flight 상태 교체 시험(GPU-009), 라이브러리 해시 비용(GPU-005), APK 1회 빌드 |
| GPU-003 | S26 디스패치 8·9 ccap 재현 | 🔴 미착수 | P0 | 총괄 | N | N | - | - | - | YCbCr/정수 커널 출력 비교, 0xFF00FF00 소멸, 캐시 선택 전후, 연속 디스패치 배리어 |
| GPU-004 | fmt 53 뷰 타입 ↔ 최종 셰이더 수치 타입 대조 | 🔴 미착수 | P0 | 총괄 | N | N | - | - | - | 541→float YCbCr, 53+uint→R32_UINT, 53+float→별도 검사, 불명→기록·거부(강제 금지) |
| GPU-009 | 기록·in-flight 중 커널 교체 시 지연 해제 검증 | 🔴 미착수 | P0 | 총괄 | N | N | - | - | - | busy 상태에서 교체하는 시험, task drop 중 할당 실패(구현·호스트 시험 완료: dead 슬롯) |
| GPU-011 | task drop 중 보류 목록 할당 실패 시 논리적 무효화 | 🟠 검증대기 | P0 | 총괄 | Y | Y | N | N | - | CI, APK |
| INPUT-001 | 클릭 좌표 불일치 (게스트 포인터 4,4 고정) | 🔵 분석중 | P0 | 총괄 | - | - | - | - | N | DOWN/UP·게스트 처리 순서 추적 |
| DL-001 | IPSW 다운로드: 요청마다 Connection: close | 🔵 분석중 | P1 | 총괄 | N | N | - | - | N | 단계별 시간 계측(수신/쓰기/SHA-256/fsync/TLS), 연결 재사용, 조각 크기·동기화 간격 비교 |
| DL-002 | 기존 IPSW 파일 직접 가져오기 | 🔴 미착수 | P1 | 총괄 | N | N | - | - | N | 기존 기능 여부 조사, 무결성 검증·무복사 |
| GPU-005 | 라이브러리 해시 비용 측정 및 기본값 결정 | 🔴 미착수 | P1 | 총괄 | N | N | - | - | - | 측정 후 LAGFX_KCACHE_VERIFY_LIB 기본값 확정(현재 ON) |
| GPU-006 | 버튼 주변 검은 네모, 흐릿한 라이선스 푸터 | 🔴 미착수 | P1 | 총괄 | N | N | - | - | - | 참조 화면과 대조 |
| GPU-007 | 파이프라인 생성 실패 -13 (6건) | 🔴 미착수 | P1 | 총괄 | N | N | - | - | - | 실패 파이프라인 식별 |
| GPU-010 | 실제 3840×2160, 541→123→53→123 연쇄, 배리어 소비자 일관성 | 🔴 미착수 | P1 | 총괄 | N | N | - | - | - | 독립 커널 비교 포함 |
| PERF-001 | 메모리 스왑 과다 (최대 RSS 2,798MiB, 스왑 2,199MiB, major fault 611,092) | 🔴 미착수 | P1 | 총괄 | - | - | - | - | N | 할당 경로 확인, RAM 크기 비교 |
| TEST-002 | 0x38 REDEFINE 시험: 두 개의 유효한 주소 공간에서 다른 커널 선택 | 🔴 미착수 | P1 | 총괄 | N | N | - | - | - | 정상 객체 표·다른 라이브러리를 가진 두 번째 루트 구성 |
| PERF-002 | JIT 캐시 256MB, 전체 초기화 6회 | 🔴 미착수 | P2 | 총괄 | - | - | - | - | N | 256/384/512MB 비교 |
| PERF-003 | GPU 전송량 약 15.94GB, wbd_saved=0 | 🔴 미착수 | P2 | 총괄 | - | - | - | - | N | 중복 업로드/회수 조사 |
| TEST-001 | 간헐 assert tests/arm64-mapped-unit.c:1095 | 🔴 미착수 | P2 | 총괄 | - | - | - | - | - | A/B 비교 |
| VERIF-001 | metal2vulkan 독립 비교(YCbCr/정수), 보류 중 제품 전환 | ⚫ 보류 | P2 | 총괄 | - | - | - | - | - | 승인 범위 내 비교 용도만 |
| PERF-004 | VM 상태 저장·빠른 재개 | ⚫ 보류 | P3 | 총괄 | - | - | - | - | - | 데스크톱 진입 안정화 후 |

## 항목별 상세

### GPU-001 — 우측·하단 초록 L 테두리

| 항목 | 내용 |
|---|---|
| 진행 상태 | 분석중 |
| 우선순위 | P0 |
| 발생 조건 | Hello 화면 우측 128열·하단 56행(S26) |
| 증상 | 해당 영역이 초록(0xFF00FF00 계열) |
| 확정된 것 | 없음 |
| 추정 원인 | 커널 캐시가 이전 YCbCr 커널을 재사용해 정수 커널(fmt 53 소비)이 실행되지 않음(S26 204회 전부 YCbCr, 정수 0회) |
| 선행 작업 | GPU-002, GPU-003 |
| 다음 작업 | GPU-003로 실제 디스패치 8·9 재현 후 수정 APK 1회 빌드, 기기 확인 |
| 완료 기준 | 기기에서 정상 색상·경계 + 정수 커널 실행 로그 + 0xFF00FF00 영역 소멸 |

해결 시도 이력

| 차수 | 시도 | 결과 | 후속 판단 |
|---|---|---|---|
| 1 | fmt 541 RAW 적용 | 기기 미해결 | 다른 원인 조사 |
| 2 | raw-half 구현 | 보류 | 소비 커널 불일치 |
| 3 | 정수 read 번역 수정 | 호스트 통과 | 기기에서 정수 커널 0회 실행 |
| 4 | fmt 53 R32_UINT 뷰 | 기기 미해결 | 커널 미선택이 선행 원인일 수 있음 |
| 5 | 커널 캐시 수정(4633b97, 74676cf) | 호스트 통과 | 기기 검증 대기, 인과 미확정 |

### GPU-002 — 컴퓨트 커널 캐시 정합성 (task, ref 재사용)

| 항목 | 내용 |
|---|---|
| 진행 상태 | 검증대기 |
| 우선순위 | P0 |
| 발생 조건 | 가이스트가 같은 object ref를 파이프라인→텍스처→파이프라인으로 재사용 |
| 증상 | 캐시가 낡은 커널 반환 |
| 확정된 것 | 호스트에서 재현·수정 확인 (함수 ref 재작성, 파이프라인 항목 재작성, 동일 주소·크기 라이브러리 변경) |
| 추정 원인 | S26 실제 증상과의 인과는 미확정 |
| 선행 작업 | - |
| 다음 작업 | in-flight 상태 교체 시험(GPU-009), 라이브러리 해시 비용(GPU-005), APK 1회 빌드 |
| 완료 기준 | 기기에서 정수 커널 실행 확인 |

해결 시도 이력

| 차수 | 시도 | 결과 | 후속 판단 |
|---|---|---|---|
| 1 | 관찰용 스탬프(관찰만) | 기존 결함 재현 | 수정 승인 |
| 2 | 재해석·세대 번호·지연 해제·task drop (4633b97) | 호스트 434 통과 | 검토에서 이중 해제·보류 목록 누수·스탬프 실패 처리 지적 |
| 3 | 거부 슬롯 비우기, 보류 목록 선확보, 읽기 실패=검증불가, 카운터 분리, 8슬롯·0x20/0x38·할당 실패·정수 출력 시험 (74676cf) | 호스트 434 통과, ASan/UBSan 오류 0 | in-flight 시험·CI·기기 남음 |

### GPU-003 — S26 디스패치 8·9 ccap 재현

| 항목 | 내용 |
|---|---|
| 진행 상태 | 미착수 |
| 우선순위 | P0 |
| 발생 조건 | ccap 172개 bin 확보 |
| 증상 | - |
| 확정된 것 | - |
| 추정 원인 | - |
| 선행 작업 | - |
| 다음 작업 | YCbCr/정수 커널 출력 비교, 0xFF00FF00 소멸, 캐시 선택 전후, 연속 디스패치 배리어 |
| 완료 기준 | 최초 초록 디스패치와 입력·연산·출력 조건 특정, 수정 전후 픽셀 차이 수치화 |

### GPU-004 — fmt 53 뷰 타입 ↔ 최종 셰이더 수치 타입 대조

| 항목 | 내용 |
|---|---|
| 진행 상태 | 미착수 |
| 우선순위 | P0 |
| 발생 조건 | - |
| 증상 | - |
| 확정된 것 | - |
| 추정 원인 | fmt 53을 읽는 셰이더가 uint가 아닐 가능성 |
| 선행 작업 | - |
| 다음 작업 | 541→float YCbCr, 53+uint→R32_UINT, 53+float→별도 검사, 불명→기록·거부(강제 금지) |
| 완료 기준 | 타입 불일치 시 거부+진단 로그, 시험 |

### GPU-005 — 라이브러리 해시 비용 측정 및 기본값 결정

| 항목 | 내용 |
|---|---|
| 진행 상태 | 미착수 |
| 우선순위 | P1 |
| 발생 조건 | 14KB × 204 디스패치 |
| 증상 | - |
| 확정된 것 | - |
| 추정 원인 | - |
| 선행 작업 | - |
| 다음 작업 | 측정 후 LAGFX_KCACHE_VERIFY_LIB 기본값 확정(현재 ON) |
| 완료 기준 | 측정값 기록 |

### GPU-006 — 버튼 주변 검은 네모, 흐릿한 라이선스 푸터

| 항목 | 내용 |
|---|---|
| 진행 상태 | 미착수 |
| 우선순위 | P1 |
| 발생 조건 | Language 화면 |
| 증상 | - |
| 확정된 것 | - |
| 추정 원인 | 알파·합성(UberCompositeFragment) 가능성, 실제 macOS 디자인 여부 미확인 |
| 선행 작업 | - |
| 다음 작업 | 참조 화면과 대조 |
| 완료 기준 | 원인 판정 |

### GPU-007 — 파이프라인 생성 실패 -13 (6건)

| 항목 | 내용 |
|---|---|
| 진행 상태 | 미착수 |
| 우선순위 | P1 |
| 발생 조건 | S26 run 025725-013 |
| 증상 | - |
| 확정된 것 | - |
| 추정 원인 | - |
| 선행 작업 | - |
| 다음 작업 | 실패 파이프라인 식별 |
| 완료 기준 | 원인 판정 |

### GPU-009 — 기록·in-flight 중 커널 교체 시 지연 해제 검증

| 항목 | 내용 |
|---|---|
| 진행 상태 | 미착수 |
| 우선순위 | P0 |
| 발생 조건 | - |
| 증상 | - |
| 확정된 것 | 설계상 flush는 res_busy가 아닐 때만 해제 |
| 추정 원인 | - |
| 선행 작업 | GPU-002 |
| 다음 작업 | busy 상태에서 교체하는 시험, task drop 중 할당 실패(구현·호스트 시험 완료: dead 슬롯) |
| 완료 기준 | 시험 통과, 검증 계층 오류 0 |

### GPU-010 — 실제 3840×2160, 541→123→53→123 연쇄, 배리어 소비자 일관성

| 항목 | 내용 |
|---|---|
| 진행 상태 | 미착수 |
| 우선순위 | P1 |
| 발생 조건 | - |
| 증상 | - |
| 확정된 것 | - |
| 추정 원인 | - |
| 선행 작업 | GPU-003 |
| 다음 작업 | 독립 커널 비교 포함 |
| 완료 기준 | 시험 통과 |

### BOOT-001 — 약 30초·95초 게스트 명령 공백 (task 2 REDEFINE 직후)

| 항목 | 내용 |
|---|---|
| 진행 상태 | 분석중 |
| 우선순위 | P0 |
| 발생 조건 | S26/S23 부팅 중 주 그래픽 task 재정의 후 |
| 증상 | 검은 화면, 명령 없음 |
| 확정된 것 | 공백 길이·시점은 로그로 확인 |
| 추정 원인 | 게스트 서비스 대기/타임아웃/스왑 지연 — 미확정 |
| 선행 작업 | - |
| 다음 작업 | 스왑·major fault 시점 대조, 네트워크 ON/OFF, 진단 캡처 OFF 비교(강제 단축·주입 금지) |
| 완료 기준 | 원인 특정 |

해결 시도 이력

| 차수 | 시도 | 결과 | 후속 판단 |
|---|---|---|---|
| 1 | 로그 분석(문서) | 원인 미확정 | 추가 계측 필요 |

### BOOT-002 — Language 이후 초기 설정 진행·데스크톱 진입

| 항목 | 내용 |
|---|---|
| 진행 상태 | 미착수 |
| 우선순위 | P0 |
| 발생 조건 | - |
| 증상 | Language까지만 도달 |
| 확정된 것 | - |
| 추정 원인 | - |
| 선행 작업 | INPUT-001 |
| 다음 작업 | 진행을 막는 최초 조건 조사 |
| 완료 기준 | 데스크톱 진입 |

### INPUT-001 — 클릭 좌표 불일치 (게스트 포인터 4,4 고정)

| 항목 | 내용 |
|---|---|
| 진행 상태 | 분석중 |
| 우선순위 | P0 |
| 발생 조건 | S26 Language 화면 |
| 증상 | Get Started 클릭 후 반응 없음 |
| 확정된 것 | feedback=confirmed여도 목표 도달을 뜻하지 않음 |
| 추정 원인 | 좌표 변환/해상도 불일치 |
| 선행 작업 | - |
| 다음 작업 | DOWN/UP·게스트 처리 순서 추적 |
| 완료 기준 | 버튼 위치·전달 좌표·게스트 포인터·반응 일관 |

### DISP-001 — 좌상단 800×600(또는 960×540)만 표시

| 항목 | 내용 |
|---|---|
| 진행 상태 | 분석중 |
| 우선순위 | P0 |
| 발생 조건 | - |
| 증상 | 화면의 일부만 표시 |
| 확정된 것 | - |
| 추정 원인 | OIR-8 참조 |
| 선행 작업 | - |
| 다음 작업 | - |
| 완료 기준 | - |

### PERF-001 — 메모리 스왑 과다 (최대 RSS 2,798MiB, 스왑 2,199MiB, major fault 611,092)

| 항목 | 내용 |
|---|---|
| 진행 상태 | 미착수 |
| 우선순위 | P1 |
| 발생 조건 | S26 140초 시점 |
| 증상 | - |
| 확정된 것 | - |
| 추정 원인 | 2GiB 익명 영역(게스트 RAM 가능성) |
| 선행 작업 | - |
| 다음 작업 | 할당 경로 확인, RAM 크기 비교 |
| 완료 기준 | 측정 기반 결정 |

### PERF-002 — JIT 캐시 256MB, 전체 초기화 6회

| 항목 | 내용 |
|---|---|
| 진행 상태 | 미착수 |
| 우선순위 | P2 |
| 발생 조건 | - |
| 증상 | - |
| 확정된 것 | - |
| 추정 원인 | 125초 공백을 설명하기 어려움 |
| 선행 작업 | - |
| 다음 작업 | 256/384/512MB 비교 |
| 완료 기준 | 효과 입증 |

### PERF-003 — GPU 전송량 약 15.94GB, wbd_saved=0

| 항목 | 내용 |
|---|---|
| 진행 상태 | 미착수 |
| 우선순위 | P2 |
| 발생 조건 | - |
| 증상 | - |
| 확정된 것 | - |
| 추정 원인 | - |
| 선행 작업 | - |
| 다음 작업 | 중복 업로드/회수 조사 |
| 완료 기준 | 정확성 유지 하 감소 |

### PERF-004 — VM 상태 저장·빠른 재개

| 항목 | 내용 |
|---|---|
| 진행 상태 | 보류 |
| 우선순위 | P3 |
| 발생 조건 | - |
| 증상 | - |
| 확정된 것 | - |
| 추정 원인 | - |
| 선행 작업 | BOOT-002 |
| 다음 작업 | 데스크톱 진입 안정화 후 |
| 완료 기준 | - |

### DL-001 — IPSW 다운로드: 요청마다 Connection: close

| 항목 | 내용 |
|---|---|
| 진행 상태 | 분석중 |
| 우선순위 | P1 |
| 발생 조건 | 약 16.81GB, 32MiB 조각 |
| 증상 | - |
| 확정된 것 | 소스 확인: host/curl_mbedtls.c:849 'Connection: close', host/ipsw_dl.c:186 commit_every 16MiB, ipsw_dl.c:653 p->allowed-- |
| 추정 원인 | 연결·TLS 반복 비용이 병목일 가능성 — 실측 없음 |
| 선행 작업 | - |
| 다음 작업 | 단계별 시간 계측(수신/쓰기/SHA-256/fsync/TLS), 연결 재사용, 조각 크기·동기화 간격 비교 |
| 완료 기준 | 실측 개선이 입증된 변경만 적용 |

### DL-002 — 기존 IPSW 파일 직접 가져오기

| 항목 | 내용 |
|---|---|
| 진행 상태 | 미착수 |
| 우선순위 | P1 |
| 발생 조건 | - |
| 증상 | - |
| 확정된 것 | - |
| 추정 원인 | - |
| 선행 작업 | - |
| 다음 작업 | 기존 기능 여부 조사, 무결성 검증·무복사 |
| 완료 기준 | - |

### VERIF-001 — metal2vulkan 독립 비교(YCbCr/정수), 보류 중 제품 전환

| 항목 | 내용 |
|---|---|
| 진행 상태 | 보류 |
| 우선순위 | P2 |
| 발생 조건 | - |
| 증상 | - |
| 확정된 것 | - |
| 추정 원인 | - |
| 선행 작업 | - |
| 다음 작업 | 승인 범위 내 비교 용도만 |
| 완료 기준 | - |

### TEST-001 — 간헐 assert tests/arm64-mapped-unit.c:1095

| 항목 | 내용 |
|---|---|
| 진행 상태 | 미착수 |
| 우선순위 | P2 |
| 발생 조건 | - |
| 증상 | - |
| 확정된 것 | - |
| 추정 원인 | OIR-33 |
| 선행 작업 | - |
| 다음 작업 | A/B 비교 |
| 완료 기준 | 원인 판정 |

### GPU-011 — task drop 중 보류 목록 할당 실패 시 논리적 무효화

| 항목 | 내용 |
|---|---|
| 진행 상태 | 검증대기 |
| 우선순위 | P0 |
| 발생 조건 | 0x20 중 메모리 부족 |
| 증상 | - |
| 확정된 것 | dead 슬롯: 모든 조회에서 즉시 제외, 파이프라인은 flush에서 해제 (호스트 시험 M) |
| 추정 원인 | - |
| 선행 작업 | - |
| 다음 작업 | CI, APK |
| 완료 기준 | 기기 영향 없음 확인 |

해결 시도 이력

| 차수 | 시도 | 결과 | 후속 판단 |
|---|---|---|---|
| 1 | dead 슬롯 도입 | 호스트 통과, ASan/LSan 0 | - |

### TEST-002 — 0x38 REDEFINE 시험: 두 개의 유효한 주소 공간에서 다른 커널 선택

| 항목 | 내용 |
|---|---|
| 진행 상태 | 미착수 |
| 우선순위 | P1 |
| 발생 조건 | - |
| 증상 | - |
| 확정된 것 | 현재 시험 J는 비매핑 루트로 '거부'만 확인 |
| 추정 원인 | - |
| 선행 작업 | - |
| 다음 작업 | 정상 객체 표·다른 라이브러리를 가진 두 번째 루트 구성 |
| 완료 기준 | 다른 루트에서 다른 커널 실행 확인 |

## 기존 행 (open-items-register.md 가져옴)

| ID | 항목 | 현재 판정 | 대응 항목 | 원문 상태 / 비고 |
|---|---|---|---|---|
| OIR-1 | 422f plane structure + per-plane change tracking | ⚪ 미판정 | - | 부분 반영  |
| OIR-2 | Guest-named plane number vs plane actually used | ⚪ 미판정 | - | 구현 후 미연결 (selection) / log added  |
| OIR-3 | Barrier wait given up, consumer reads unfinished data | ⚪ 미판정 | GPU-010 | 근거 없는 보류 (policy decision never recorded)  |
| OIR-4 | Render-target width / height / array length (+0x238/+0x240/+0x230) ignored | ⚪ 미판정 | - | 근거 있는 보류 (no Apple oracle, host test cannot show correctness)  |
| OIR-5 | Tile render 0xa3 render-target array index | ⚪ 미판정 | - | 근거 있는 보류  |
| OIR-6 | Surface shared between mappings of the same guest memory | ⚪ 미판정 | - | 결정 대기 / 원본 수정 누락 (Apple path)  |
| OIR-7 | First visible pixel of a plane | ⚪ 미판정 | - | 부분 반영  |
| OIR-8 | 960x540 logical screen at the start | ⚪ 미판정 | DISP-001 | 미해결 (진단 완료 일부)  |
| OIR-9 | YCbCr sample zero (green) | ⚪ 미판정 | GPU-001 | 부분 반영  |
| OIR-10 | Apple host surface-change hash sampled 8 of 64 bytes | ⚪ 미판정 | - | 정상 반영 (Apple), Android n/a  |
| OIR-11 | Guest cursor image command | ⚪ 미판정 | - | 결정 대기 (adopt or not)  |
| OIR-12 | Depth/stencil mip / array / plane | ⚪ 미판정 | - | 근거 있는 보류  |
| OIR-13 | Depth bias slope non-zero | ⚪ 미판정 | - | 근거 있는 보류  |
| OIR-14 | Odd firstInstance / divisor combinations | ⚪ 미판정 | - | 부분 반영  |
| OIR-15 | Restore service not started -> warn and continue | ⚪ 미판정 | - | 결정 대기  |
| OIR-16 | FP16 rounding Metal vs Vulkan | ⚪ 미판정 | - | 근거 있는 보류  |
| OIR-17 | Guest display-event mask vs delivered events (P0 data) | ⚪ 미판정 | - | bit3) at +45.6 ms; display_events=OFF, ticks 0, +0x1014 read 6265 times, never n  |
| OIR-18 | S23 test metallib = S26 real metallib | ⚪ 미판정 | - | 정상 (확인 완료)  |
| OIR-19 | Guest plane number in the existing capture | ⚪ 미판정 | - | 근거 있는 보류 (row 2)  |
| OIR-20 | tex_ref chain reading (C1) | ⚪ 미판정 | - | 진단 완료 (정정)  |
| OIR-21 | VBL OFF/ON comparison on device | ⚪ 미판정 | BOOT-001 | not run on device  |
| OIR-22 | Barrier consumer data consistency | ⚪ 미판정 | GPU-010 | order verified / data UNVERIFIED  |
| OIR-23 | g7-pass-rtfields identifiers | ⚪ 미판정 | - | host verified / not in APK  |
| OIR-24 | Ledger scanner coverage | ⚪ 미판정 | - | tool improved / classification pending  |
| OIR-25 | Green L geometry | ⚪ 미판정 | GPU-001 | diagnosed (host)  |
| OIR-26 | Second stage (fmt 53 R32Uint read as half) | ⚪ 미판정 | GPU-001 | open / not implemented  |
| OIR-27 | New-run export (114334-293) | ⚪ 미판정 | - | missing input  |
| OIR-28 | metal2vulkan A/B comparison (lagfx vs metal2vulkan vs Apple) | 🟣 부분해결 | VERIF-001 | not run / blocked on approval 정수 커널 독립 비교 완료 (검토 482bd8dc), 제품 전환은 보류 |
| OIR-29 | T2 raw bits of the mapped 123 view | ⚪ 미판정 | - | R<<16  |
| OIR-30 | General boundary extents (test-made) | ⚪ 미판정 | - | host verified (small) / matrix not run  |
| OIR-31 | fmt 53 per-binding raw-half view | ⚪ 미판정 | GPU-001 | host verified / APK building / device not run  |
| OIR-32 | air.read_texture_2d integer variant emitted as float fetch (fmt 53 consumer kernel) | 🟠 검증대기 | GPU-001 | open 구현·호스트 검증 완료, 기기 미검증 (검토 482bd8dc) |
| OIR-33 | flaky assert tests/arm64-mapped-unit.c:1095 (hook 12 untracked fence) | 🔵 분석중 | TEST-001 | open 부하 조건 재현 완료 (검토 482bd8dc), 원인 판정 미완 |
| OIR-34 | integer sampled textures: mixed float/int modules and integer sample_texture_2d | ⚪ 미판정 | GPU-001 | open  |
| OIR-35 | VTMTSScaleAndOffset layout + pixel-level e2e for the integer consumer | ⚪ 미판정 | GPU-010 | not started  |
| OIR-36 | 28+12+11 디스패치 가설(512 타일 분할 ↔ 초록 L 하단·우측 띠) | 🔵 분석중 | GPU-003 | 갱신(582): 누적 로그 5개 시점의 디스패치·그룹 수가 정수 해를 가짐(16그룹 16개·8그룹 28개)·총 5600그룹 일치 — 단 하나의  실제 캡처 분석 진행 (검토 482bd8dc) |

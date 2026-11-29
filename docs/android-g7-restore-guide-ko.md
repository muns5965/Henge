# Android Henge G7 신규 기기 설치·복원 절차

기록일: 2026-11-29. 실제 Lenovo TB320FC(Android 15) 화면, APK 빌드 28697982 (`d0327e2`), 그리고 research/g7-integ-apk의 MainActivity.java를 기준으로 정리했다. 신규 기기에서 ROM·ECID가 없어 복원 시작이 차단되는 상황을 반복해서 잘못 안내하지 않기 위한 문서다.

## 신규 설치 순서

1. **Henge JIT Probe** 메인 화면에서 IPSW 다운로드를 실행한다. 기존 IPSW가 정상 크기로 인식되면 다시 받지 않는다. 확인된 대상은 macOS 15.6.1 (24G90), UniversalMac_15.6.1_24G90_Restore.ipsw, 16,814,137,790 bytes.
2. 메인 화면에서 **ROM 설치기(DFU) 부팅 시험 (VM 고유 ECID, 30초)** 버튼을 찾는다. IPSW 다운로드 메뉴보다 위쪽에 있는 준비 기능이다. 소스의 installerButton이 runVmrun(true)를 호출한다.
3. ROM이 없으면 **ROM 다운로드 확인 → 다운로드 허용**을 선택한다. 앱은 Apple CDN에서 약 840KB의 Range 요청으로 AVPBooter를 받아 크기·SHA-256을 확인한다. 정상 로컬 ROM이 있으면 재사용한다.
4. 준비 시험이 끝날 때까지 앱을 유지한다. 결과에서 ROM 정상 및 ECID 생성/기존 ECID 읽기 여부를 확인한다. runVmrun의 installer 경로는 별도 config.txt ECID 지정이 없는 경우 VmEcid.loadOrCreate(priv)를 호출한다. 기존 ECID를 불필요하게 변경하지 않는다. 이 시험 자체는 전체 IPSW 복원이 아니다. 기존 VM이 있는 기기에서 준비 시험을 반복하기 전 파일 상태를 확인한다.
5. Android 앱 목록의 별도 런처 **Henge G7 실행**을 연다.
6. **[G7-EXEC] G7 실제 복원 실행 (별도 빌드)** 화면에서 입력 패널이 펼쳐져 있으면 **입력 패널 접기**를 누른 뒤 아래로 스크롤한다.
7. ROM 정상, vm_ecid.txt 유효, IPSW 있음·크기 일치, libg7runner.so 포함, 시작 스위치 켜짐을 확인한다.
8. 신규 설치임을 확인하고 설치 디스크·AUX 생성, 저장소 쓰기, Apple 서버 요청을 포함하는 실제 복원 실행 동의 상자를 체크한 후 **시작**을 누른다. 시작 시 IPSW SHA-256 검사가 수행된다. 화면을 켜고 앱을 전면에 유지한다.
9. 복원 로그와 g7_state.txt 상태를 확인한다. 미완료 in_progress는 성공이 아니며 자동 재개·삭제·덮어쓰기를 하지 않는다는 화면 안내를 따른다. 복원 완료 후에는 지원되는 Clone Boot/Direct Boot를 사용하며 불필요하게 재복원하지 않는다.

## 메뉴 혼동 방지

| 메뉴 | 역할 |
|---|---|
| ROM 설치기(DFU) 부팅 시험 | ROM 준비 및 기본 설정에서 ECID 생성/읽기 |
| G7-PRE | 읽기 전용 사전검사. ROM/ECID 생성 안 함 |
| A-INST | 설치 디스크 부팅 준비 상태 확인. ROM/ECID 생성 안 함 |
| G7-EXEC | 실제 복원. ECID 생성 안 함 |

ROM 검색 위치: 앱 외부 파일 영역 vm/rom.bin 또는 앱 내부 파일 영역 vm/AVPBooter.vmapple2.bin. ECID는 앱 내부 VM 영역 vm_ecid.txt. 준비 시험에서 오류가 나면 결과를 먼저 확인한다. 앱 데이터 삭제나 IPSW 재다운로드를 기본 해결책으로 삼지 않는다.

## 확인 범위와 장애 구분

- 실기기 화면에서 ROM 다운로드 동의 팝업과 G7-EXEC 진입을 확인했다. 해당 기기의 ROM 검증 성공, ECID 생성 성공, 실제 복원 완료는 이 기록 시점에 확인되지 않았다.
- 정확한 준비 버튼 명칭 및 기본 ECID 생성 경로는 [MainActivity.java](../android/app/src/main/java/dev/muns/hengeprobe/MainActivity.java)에서 확인했다.
- G7-PRE의 libg7probe.so MISSING, A-INST의 libuirunnervmi.so 미포함/START_ENABLED=false는 관찰된 빌드 상태이며 그 자체가 G7-EXEC 복원 실패 원인이라고 단정하지 않는다.
- ROM·ECID 누락은 복원 시작 전 차단 원인이다. CPU/GPU 호환성 문제와 구별한다.
- 과거 ApplicationExitInfo의 EXCESSIVE_RESOURCE_USAGE는 현재 복원 결과가 아니다. 복원 중 종료가 발생하면 해당 실행의 기록을 별도로 확인한다.
- 새 APK에서 메뉴가 변경되면 이 문서와 실제 소스를 함께 갱신한다.

# INTEGRATION_MATRIX — 구성요소 간 통합

각 칸은 소스 / 호스트 / CI / 기기 / 시각 중 **실제로 확인된 층**만 ○로 표시한다. 빈 칸은 미확인이다.

| 통합 경로 | 소스 | 호스트 | CI | 기기 | 시각 | 메모 |
|---|---|---|---|---|---|---|
| Henge APK ↔ lagfx (LAGFX_SHA 고정) | ○ | | ○ | | | 워크플로가 lagfx를 해당 SHA로 체크아웃하고 HEAD 일치를 단언. (갱신 2026-12-11) 현재 핀 3b20eaa(SSA variant 5), 직전 핀에 WB_DIRTY_DIFF 60ce679 포함. APK run 48671748641 성공(Henge e92c7dda / lagfx 3b20eaa) |
| 앱 설정(WB 감사/READBENCH) → 게스트 환경변수 | ○ | ○ | ○ | | | `G7CloneBoot` 시험. 기기 반영은 export 로그로 확인 필요 |
| 게스트 → pvg_lite → lagfx exec → Vulkan | 일부 | 일부 | | 일부 | | 전체 경로 감사 미완 |
| lagfx 진단 → 실행 자료 내보내기 → 사용자 | ○ | | | 일부 | | 사용자가 내보낸 로그로만 기기 정보 확보 |
| 복구 화면 ↔ 게스트 네트워크 | 일부 | | | | | 실패 단계 미확정. 게스트 인터넷 ON으로 한 번 시험하면 단계가 좁혀짐(제안) |
| 아티팩트 ↔ 서명/SHA | | | 일부 | | | 아티팩트 다운로드는 프록시 차단 → CI 로그 build-info만 확인 |
| iOS IPA 빌드 | | | 일부 | | | capture-window 브랜치 Android 워크플로 실행 여부 미확인 |

## 통합 결함 후보 (확정 아님)

1. lagfx 로컬 커밋(e3706eb)이 핀에 없다 → 시험은 있으나 APK는 그 변경을 모른다(시험 전용 커밋이라 제품 영향은 없음).
2. 13개 `tools/check-*.sh`는 아티팩트가 필요해 이번에 실행하지 못했다.

## 부록. Recovery/게스트 네트워크 소스 추적 (2026-12-10)
`G7 실행 액티비티`의 "게스트 인터넷" 체크(`KEY_GUEST_NET`, 기본 꺼짐) → `G7CloneBoot.guestNet` 한 번 읽기 → net 러너(`libg7cloneboot_net[_tu].so`, 없으면 시작 거부) → 런너가 `HV_GUEST_NET` 블록 안에서만 `hv_runner_allow_guest_net`(no_net=0) 호출 → `host/vm.c`: virtio-net은 항상 생성, `no_net=0`일 때만 `hv_net_attach`, 성공/실패와 이유를 `hv_net_status` 줄로 로그에 기록. 호스트 libslirp 통합 시험(DHCP·DNS·TCP NAT)은 통과. 실제 Apple 서버 TCP/443과 게스트 내부 TLS는 기기 시험 대상이며, 로그의 net status 줄과 게스트 도달 여부로 판정한다.

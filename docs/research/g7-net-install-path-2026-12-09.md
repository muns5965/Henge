# G2 네트워크 / Recovery 인터넷 / 설치 후 부팅 지속성 / 신규 디스크 시험 경로 (2026-12-09)

범위: 저장소(HEAD 2b06cf8)의 소스와 x86 호스트 시험만. 기기·실제 인터넷·실제 Apple 서버 접속 없음. 표기: [V] 코드·시험으로 확인, [I] 추정, [N] 모름.
libslirp는 이 호스트에 4.7.0(Ubuntu 패키지, `/tmp`에 풀어 사용)만 있어 이 시험은 4.7.0 기준이다. CI의 Android 빌드는 4.9.1(`tools/android-slirp-deps-build.sh`)이라 4.9.x에서의 동작은 [N].

## 1. 현황 표 (분류: 구현 완료 / 부분 / 미구현 / 결함)

"링크 업"과 "인터넷", "DNS 응답"과 "HTTPS/TLS 성공"은 서로 다른 사실이다. 호스트가 볼 수 있는 것은 virtio-net 경계의 프레임뿐이고 `host/net_status.h`가 이를 단계별로만 말한다(`tls=server_hello`까지, "완료"는 주장하지 않음).

| 항목 | 분류 | 증거 (파일:함수) | 비고 |
|---|---|---|---|
| virtio-net 장치(MAC, TX/RX 큐, 12바이트 헤더) | 구현 완료 | `devices/virtio_net.c:notify`, `hv_virtio_net_receive`; 이번에 신규 `tests/test_virtio_net.c` 14개 통과(ASan/UBSan) | GSO/체크섬 오프로드 미협상(F_MAC, F_STATUS만) -> 게스트는 1514바이트 이하 프레임만 보냄 [V] |
| 링크 상태 | 부분 | `virtio_net.c:hv_virtio_net_create`가 status=1(LINK_UP) 고정. `no_net`이어도, attach가 실패해도 게스트는 "링크 업"을 본다 | 신규 `hv_virtio_net_set_link()`(config 바이트 + config-change 신호, 시험 통과). 호출하는 곳은 아직 없음(아래 3절 제안 hunk) |
| `no_net` 설정 | 구현 완료(의도대로) | `host/vm.c:835-845`: `no_net`이면 상태 OFF(reason `no_net_in_config`), attach 안 함, `transmit==NULL`이라 게스트가 보낸 프레임은 소비 후 폐기(`test_virtio_net` "no backend" 통과) | 게스트에는 장치가 보이고 링크 업이지만 DHCP는 영원히 응답 없음 |
| 모든 러너가 `no_net` 강제 | 구현 완료 | `host/runner_vm_core.c:158`(`hv_runner_make_config`), `:164 hv_runner_allow_guest_net`, 네트워크 러너만 `ui_runner_vm_clone.c:143` `if (c->no_net) BAD(...)` | 빌드 분리: `tools/ui-runner-vm-clone-build.sh` NET_PREFIX, `check-runner-vm-clone-lagfx-net-safe.sh` |
| libslirp NAT(`hv_net_attach`) | 구현 완료(x86 호스트 시험) | `host/net_slirp.c:hv_net_attach`; `tools/slirp-net-test.sh` 실행 결과: 순수 libslirp 29개, 실제 `net_slirp.c` attach 52개, 상태 분류 24개 통과, 변이 12종 모두 검출 | Android 쪽은 CI 빌드(링크+정적검사)만, 기기 실행 없음 [V: `.github/workflows/android-g7lagfx.yml`] |
| DHCP | 구현 완료(호스트) | libslirp가 서빙. 시험: OFFER/ACK, yiaddr 10.0.2.15, 라우터 10.0.2.2, DNS 10.0.2.3, 임대 >= 1 h, 갱신 시 같은 임대 (`tests/test_slirp_attach.c`) | Recovery 게스트의 실제 DHCP 동작은 [N] |
| DNS(UDP, A/AAAA) | 구현 완료(호스트) | `host/dns_proxy.c`(Apple은 DNSServiceQueryRecord, Android/Linux는 `-DHV_DNS_GAI` getaddrinfo). 시험: `tools/dns-gai-test.sh`, attach 시험의 프록시 경로 | 기본 켜짐(`core/machine.c:37,84`) |
| DNS 기타 형식 | 부분 | GAI 백엔드는 A/AAAA 외 모든 형식(HTTPS/SVCB 65, TXT 등)에 빈 NOERROR | 클라이언트가 A/AAAA로 폴백하는지는 [I]. CNAME 체인은 getaddrinfo가 주지 않아 평면 A만 반환 |
| DNS over TCP/53 | 결함(Android) | `dns_proxy.c:hv_dns_proxy_take`는 `ip[9] != 17`이면 return 0(UDP 전용). UDP 응답이 잘리면(`dns[2] \|= 0x02` TC) 클라이언트는 TCP/53으로 재시도하는데, 그 경로는 libslirp가 `/etc/resolv.conf`로 처리 -> Android에는 없음 | 평소 응답은 512B/EDNS 한도 이내라 드묾. 미해결 [I: 영향 작음] |
| TCP 포워딩(NAT) | 구현 완료(호스트) | 시험: 10.0.2.2:443 -> 로컬 리스너(평문 TCP 대역) SYN-ACK, 양방향 데이터, FIN, 리스너 종료 후 RST, 재접속 | 실제 Apple 호스트 접속은 시험 불가(SKIPPED로 표시) |
| 게스트가 호스트 loopback에 닿음 | 결함(보안) -> 이번에 수정 | libslirp 기본값에서 10.0.2.2는 호스트의 127.0.0.1. Android 러너(`HV_NET_NO_FWD` 빌드)에서도 게스트가 폰의 loopback 서비스에 접속 가능했음 | `cfg.disable_host_loopback = true`를 `HV_NET_NO_FWD` 빌드에만 적용(아래 2절). 변이 시험 포함 |
| 호스트 포트 포워드/공유 폴더 경로 | 구현 완료(네트워크 러너에는 없음) | `net_slirp.c`의 `#ifndef HV_NET_NO_FWD` 블록, 정적 검사가 강제 | NO_FWD 빌드에서 10.0.2.4:80이 SYN-ACK를 주지 않음을 시험으로 확인 |
| 상태 보고(`g7-net-status:`) | 구현 완료 | `host/net_status.h`, `net_slirp.c:hv_net_status_line_get`; `vm.c`가 시작 시 한 줄 출력 | `evidence=`는 ATTACH_OK일 때만 값, "internet"이라는 단어는 출력하지 않음 [V: test_net_status] |
| 게스트 시계(TLS 인증서 시간 검사) | 구현 완료(추정) | `devices/pl031.c:now()` = 호스트 `time(NULL)` + offset; `vmapple.c`가 PL031로 응답 | AvpRtc NVRAM 오프셋을 게스트가 얹을 수 있음 [I]. 인증서 신뢰 저장소는 게스트(BaseSystem) 쪽 [N] |
| IPv6 | 미구현(의도) | `cfg.in6_enabled` 미설정(드리프트 검사가 금지) | IPv4만 |
| Android 빌드 | 부분 | libslirp+glib 정적 크로스 빌드와 별도 러너(`libg7cloneboot_net*.so`)는 CI에서 링크·정적검사까지. 기기 실행 없음 | `docs/research/g7-guest-network-design.md`의 5단계 중 1~3 구현, 4(사용자 설정 "Guest internet")·5(기기 로그) 미구현/미실시 |

## 2. 이번에 고친 것 (호스트에서 증명)

1. `host/net_slirp.c`(+14줄 주석 포함 5줄): `#ifdef HV_NET_NO_FWD`에서만 `cfg.disable_host_loopback = true`. 근거: Android 러너가 폰의 127.0.0.0/8(다른 앱의 로컬 서버, adbd 등)을 게스트에 열어 주던 것을 닫는다. 다른 빌드(Mac/iOS 디버그 포워드)는 그대로.
   - 시험: `tests/test_slirp_attach.c`를 `-DHV_NET_NO_FWD -DG7ATT_NOLOOP`로 한 번 더 빌드(`tools/slirp-net-test.sh`가 수행): 호스트 loopback에 리스너가 있어도 10.0.2.2:443은 SYN-ACK가 없고 리스너는 연결을 못 받음, 10.0.2.4:80 공유 경로 없음, 상태 `share_route=not_asked`, DHCP/DNS는 그대로 통과(41개). 가드를 지운 변이는 2개 검사가 실패해 검출됨. 기본(Mac) 빌드 52개도 그대로 통과.
   - 알려진 동작: libslirp 4.7.0은 막은 연결에 RST를 주지 않고 조용히 버린다(게스트 connect가 타임아웃). 4.9.1은 [N].
   - `tools/slirp-net-test.sh`의 드리프트 검사가 `disable_host_loopback`을 일괄 금지하던 것을 "HV_NET_NO_FWD 안에서만 허용"으로 바꿈.
2. `host/disk.c:disk_flush_impl`: COW 디스크는 `HV_FLUSH=1`이어도 `hv_cow_flush`를 건너뛰지 않는다. 결함 설명: COW의 비트맵은 flush 때에만 파일에 써진다(`disk_cow.c:hv_cow_flush`, `hv_cow_close`는 쓰지 않음). `HV_FLUSH=1`(디버그 노브, 문서가 "쓰지 말 것"이라 한 것)이 켜져 있으면 정지 시점 flush(`vm.c:hv_vm_flush_disks`)도 SKIPPED가 되어, 모든 쓰기가 성공으로 보고된 뒤에도 다음 시작에서 게스트 쓰기가 전부 사라진다(설치 손실). 시험: `tests/test_disk_cow.c`에 "HV_FLUSH=1 case" 추가 — 수정 전 2개 FAIL, 수정 후 94개 전부 통과(plain/ASan+UBSan/TSan). 비-COW 디스크는 변경 없음(`test_disk_stats`의 knob=1 시험 통과).
3. 신규 `devices/virtio_net.c:hv_virtio_net_set_link()` + `tests/test_virtio_net.c` + `tools/virtio-net-test.sh` (기본 동작은 변경 없음, 호출처 없음).
4. 신규 `tools/fresh-disk-sandbox.sh`, `tools/fresh-disk-sandbox-test.sh`(4절).

## 3. 다른 담당 영역에 대한 제안 hunk (적용하지 않음)

(a) `host/vm.c`(타 담당) — 네트워크가 실제로 없으면 링크를 내려 "링크 업이지만 인터넷 없음"의 오해를 줄이는 선택 사항. 게스트에서 보이는 하드웨어 상태가 바뀌므로 기본 동작으로 하지 말고 환경변수/설정 뒤에 둘 것:
```
수정 위치: host/vm.c, 835-845행 블록 끝(hv_net_status_line_get 직전)
수정 코드: if (board.net && !net_on && getenv("HV_NET_LINK_DOWN_IF_OFF")) hv_virtio_net_set_link(board.net, 0);
검증 코드: no_net=1 실행 로그에 g7-net-status: state=OFF, 게스트 Recovery에서 네트워크 항목이 "케이블 없음"류로 보이는지(기기)
예상 결과: DHCP를 기다리지 않고 즉시 "연결 안 됨" 표시. 호스트 시험 범위는 set_link 자체(통과)까지
```
(b) `android/app/build.gradle` — 신규 설치 시험을 기존 설치와 완전히 분리하는 가장 확실한 방법은 별도 앱 데이터다: 예) `applicationIdSuffix '.fresh'`인 빌드 변형. 기존 앱(`dev.muns.hengeprobe`)의 비공개 데이터(`vm/`, `clones/`)는 다른 앱 ID가 접근할 수 없다. 현재 `applicationId`는 하나뿐이다.

## 4. Recovery 인터넷 / IPSW 복원 경로: 필요한 것과 현재 제공

두 경로는 다르다.
- 경로 A, 호스트 구동 복원(idevicerestore 계열, G4~G7): 호스트가 TSS(gs.apple.com)와 IPSW 다운로드를 한다. 네트워크는 게스트가 아니라 호스트 프로세스의 것이며 `host/net_guard.c`가 기본 거부 + 허용 목록으로 통제한다(`tools/netguard-test.sh` 통과). 게스트 NAT와 무관.
- 경로 B, 게스트 Recovery GUI(S23 사진의 "설치하려면 인터넷 연결 필요"): 게스트가 직접 인터넷을 쓴다. 아래 표.

| 게스트가 필요한 것 | 에뮬레이터 제공 | 상태 / 간극 |
|---|---|---|
| 링크 | 항상 업 | 구현. 단 "업"은 증거가 아님 |
| DHCP(주소, 라우터, DNS) | libslirp | 호스트 시험 통과. 기기 로그 없음 |
| DNS A/AAAA | dns_proxy(GAI) | 호스트 시험 통과. HTTPS RR은 빈 응답, TCP/53 없음 |
| TCP/443 to Apple(*.apple.com, mesu, swscan, gs, updates 등 정확한 목록 [N]) | libslirp 호스트 소켓 NAT | 구조상 가능. 호스트 시험은 로컬 대역으로만. 실제 서버 접속 증거 없음 |
| TLS 검증(인증서 체인, 시간) | 시계: PL031=호스트 시각. 체인: 게스트 내장 신뢰 저장소 | 호스트가 할 일 없음. 실패하면 게스트 시계/AvpRtc 또는 Recovery 신뢰 저장소 문제 [N] |
| NTP(UDP/123) 등 UDP | libslirp UDP NAT | 구조상 가능, 시험 없음 |
| 설치 개인화(TSS, VM의 ECID/ApNonce 서명) | 없음(게스트가 gs.apple.com에 직접 요청) | [N] 최대 불확실: Henge의 가상 ECID/seed 정체성으로 Apple이 서명해 주는지, vma2 Recovery 설치기가 이를 수행하는지 증거 없음. 인터넷 연결 자체와 별개의 장벽일 수 있다 |
| Android에서의 실행 | 네트워크 러너 별도 빌드 | CI 링크만. 사용자 설정 "Guest internet"과 기기 실행 미구현/미실시 |

구체 간극 목록: (1) 기기에서 DHCP~TCP 단계가 한 번도 관측되지 않음, (2) TCP/53 DNS, (3) HTTPS RR 빈 응답이 Apple 클라이언트에서 문제없는지, (4) 개인화 경로, (5) Android DNS가 VPN/모바일 데이터 전환에 따르는지(bionic getaddrinfo [I]), (6) 전력/데이터 사용 고지.

## 5. AUX / NVRAM / APFS 부팅 선택과 재부팅 지속성

[V] 호스트에는 부팅 대상 선택 코드가 없다(`recovery-boot-selection.md` 3.1, `boot-mode-nvram-evidence.md`). 정상/Recovery 선택은 게스트 iBoot가 NVRAM(aux 이미지 안), LocalPolicy, 디스크의 Preboot/APFS로 정한다. 따라서 호스트의 책임은 "재부팅 사이에 같은 디스크·aux·정체성을 그대로 보존"이다.

재부팅 사이에 유지되어야 하는 것:
1. 디스크 이미지 전체(APFS 컨테이너, Recovery 볼륨 포함)와 aux 이미지 전체(NVRAM 두 은행 0xa00000/0xa80000 + 기타 부팅 데이터). aux의 숨은 앞 16384바이트(`host/disk.h`)도 같은 파일에 있음.
2. 같은 ECID와 seed(`vm_ecid.txt`; 정체성이 바뀌면 LocalPolicy/개인화 불일치 -> 부팅 거부 가능 [I]), 같은 ROM, 같은 aux 오프셋.
3. 정지 시점의 flush: SYSTEM_RESET 후 러너는 `hv_vm_quiesce()==0`일 때만 `hv_vm_flush_disks`(disk, aux 둘 다)를 한다(`vm.c:1019-1021`). 정지가 확인되지 않으면 flush를 건너뛰고 프로세스를 재시작하지 않는다는 계약이 이미 있다.
4. COW 클론일 때는 위 2절의 결함이 핵심이었다: 비트맵은 flush 때만 영속되므로 aux(NVRAM)와 디스크의 COW 쓰기 모두 flush 없이는 사라진다. NVRAM 쓰기는 게스트가 aux 디스크에 쓰는 것뿐이고 별도 NVRAM 경로는 없다(`g7_nvram.h`는 관측 훅).

COW/flush 정확성(호스트 시험, 이미 있던 것 + 이번 추가): 비트맵은 데이터 fsync 뒤에 기록(`disk_cow.c:hv_cow_flush`), flush 없이 닫으면 미flush 블록은 base로 읽힘(크래시 시험), SIGKILL 시험(flush된 쓰기 보존, 찢김 없음), base 변경 시 ESTALE, 오버레이 이중 열기 거부(flock), 읽기 전용 base 강제, ENOSPC 시험. 이번에 `HV_FLUSH=1` 시험 추가. 이 결과는 `tools/disk-cow-test.sh`(plain/ASan/TSan 94개), `cow-clone-test.sh`(72), `disk-stats-test.sh`, `disk-policy-test.sh`, `disk-vec-test.sh` 모두 통과.
미확인 [N]: 비-COW 설치 디스크 경로(raw `macos_disk.img`, `hv_disk_open`)의 정지 flush가 실제 설치 마지막에 호출되는지는 러너 코드(타 담당)와 기기 로그로 확인해야 한다. 이 호스트 시험은 `hv_disk_flush`가 `fsync`를 호출하고 실패를 보고하는 것까지만 증명한다.
관측된 불안정 1건: `tests/test_disk_cow.c` 8번(읽기/쓰기 경합)이 CPU를 다른 시험과 나눠 쓰던 한 번의 실행에서 FAIL했고, 이후 같은 시험을 단독 6회, CPU 부하 속 25회 실행해 재현되지 않았다. 원인 미규명(시험 자체의 타이밍 가정 또는 읽기 경로의 드문 경합 둘 다 가능). 추적하려면 이 시험을 부하 속에서 수백 회 반복해야 한다.

## 6. 기존 설치를 건드리지 않는 신규 디스크 시험 경로

호스트(x86) 도구: `tools/fresh-disk-sandbox.sh`
```
tools/fresh-disk-sandbox.sh init <새 폴더> [--disk-gb N] [--aux-mb N] --protect <기존 vm 폴더> [--protect ...] [--full]
tools/fresh-disk-sandbox.sh verify <새 폴더>
```
- 새 폴더가 이미 있거나, 경로에 symlink가 끼거나, 보호 경로의 안/위에 있거나, 보호 경로가 없으면 거부(종료 2, 아무것도 만들지 않음). 이미지는 noclobber로 만들고 0o700 폴더. aux는 전부 0(기존 aux를 복사하지 않음).
- 보호 경로는 stat/dd/sha256sum으로 읽기만 하고 크기, mtime(ns), inode, 모드, 샘플 해시(`--full`이면 전체 해시)를 매니페스트에 기록. `verify`는 설치 후 이를 다시 계산해 UNCHANGED/CHANGED로 보고.
- 시험 `tools/fresh-disk-sandbox-test.sh`: 24개 통과(초기화 후 가짜 설치본이 해시·mtime·모드까지 동일, 거부 7종, 변이 7종 + inode 교체 + `--full`의 비샘플 블록 변경 모두 검출). 한계: 샘플 방식은 크기·mtime·샘플 블록이 모두 같은 변경을 놓친다(`--full`로 해결).

기기 절차(전부 사용자 기기, 아직 하지 않음):
1. 기존 설치 보호: 가장 안전한 것은 별도 앱 ID 빌드(3절 (b) 제안)로 앱 데이터를 분리하는 것이다. 그것이 없고 기존 앱 데이터에서 수행해야 하면 기존 앱의 "격리/아카이브"(`G7Isolation`)는 파일을 옮기므로 쓰지 말고, 시작 전 기존 `macos_disk.img`/`macos_aux.img`/`g7_state.txt`의 크기·mtime·sha256을 기록(경로는 기기에서 확인 [N], 예: `adb exec-out run-as dev.muns.hengeprobe sha256sum <vm 폴더>/...`)하고 끝난 뒤 같은 값인지 비교한다. 이 비교를 자동으로 해 주는 것이 위 `fresh-disk-sandbox.sh`의 `--protect`/`verify`(기기에서 쓰려면 bash/coreutils가 있는 환경에서 실행해야 하며 toybox 호환은 [N]).
2. 신규 디스크 정책: `host/disk_policy.c`(128 GiB 스파스, 기존 파일 보호)와 설치 계획 문서(`docs/android-install-integration-design.md` 3절)를 따른다. 호스트 시험으로는 위 sandbox 스크립트의 방식(2~8 GiB 스파스)까지만 확인.
3. 신규 설치 실행 전: 네트워크 러너 빌드와 설정이 있어야 경로 B를 시험할 수 있다(미구현 4번 항목). 없으면 경로 A(호스트 구동 복원)만 가능.
4. 설치 중/후 수집할 로그(이미 러너가 내는 줄 중심):
   - `g7-net-status:` 줄(`state=`, `dhcp=`, `dns=`, `tcp=`, `tls=`, `evidence=`, `dns_q/ok`, `tcp_syn/synack/rst`, `tls_ch/sh`, `share_route`) — Recovery 화면 진입 직후, 30 s 후, 설치 중 3시점
   - `HV_NET_LOG=1` 환경에서 프레임별 로그 `net tx/rx ipv4 a.b.c.d:p -> ...` (첫 DHCP/DNS/SYN 확인용; 환경변수 사용 가능 여부 [N])
   - 정지 시: `disk_counters_line`의 flush 상태(`ok`/`FAILED`/`skipped`)와 aux 쓰기 수, 종료 사유(`SYSTEM_RESET` = restart)
   - 재시작 직전/직후 `tools/g7-nvram-dump.py`로 aux의 NVRAM 은행 세대 증가와 `auto-boot` 항목 비교(읽기 전용)
   - 호스트 시각과 게스트가 본 시각(Recovery 화면의 시계 또는 로그)
   - 각 단계가 실패한 위치를 가르는 판독표: dhcp=none -> 장치/링크/드라이버 문제; dhcp=ack, dns=none -> 게스트 DNS 미시도; dns=failed -> 호스트 해석 실패(폰 네트워크); dns=answered, tcp=none -> 게스트가 연결 시도 안 함(시계/TLS/캡티브 등 선행 조건); tcp=syn only -> NAT 막힘(Wi-Fi/방화벽); tcp=established, tls=client_hello only -> 서버가 응답 안 함; tls=alert -> 인증서/시간/프로토콜.

## 7. 호스트 시험 결과 요약 (이번 실행)

| 시험 | 결과 |
|---|---|
| `SLIRP_PREFIX=<libslirp 4.7.0> tools/slirp-net-test.sh` | 통과(29 + 24 + 52 + 41 개, 변이 모두 검출; threadcheck 변이는 "0 failing checks"로 종료 코드만 비영 — 기존 현상, 원인 미조사) |
| `tools/virtio-net-test.sh` | 통과(plain, ASan/UBSan) |
| `tools/disk-cow-test.sh` | 통과(94개 x 3). 수정 전 HV_FLUSH 시험 2개 FAIL을 확인한 뒤 수정 |
| `tools/fresh-disk-sandbox-test.sh` | 통과 |
| `dns-gai-test`, `netguard-test`, `cow-clone-test`, `cow-base-ro-test`, `disk-policy/stats/vec`, `g7-nvram*` | 통과(기존, 변경 없음) |
| 실행 안 함 | `tools/g7-net-test.sh`(복원 스택 전체 빌드 필요), 모든 Android/기기 항목 |

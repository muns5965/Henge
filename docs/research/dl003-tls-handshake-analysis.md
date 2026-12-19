# DL-003 분석: 병렬 TLS 핸드셰이크 간헐 실패 (mbedtls 3.6.2, PSA 전역 상태 경합)

작성: 에이전트 E (2026-12-19). 기준: 브랜치 cw 009c81db. 제품 코드·mbedtls 설정은 변경하지 않았고, 모든 실험은 /tmp 아래 사본에서 했다(끝난 뒤 삭제). 수정안은 제안일 뿐이며 적용 전 승인이 필요하다.

## 1. 결론 요약

| 구분 | 내용 |
|---|---|
| 확인됨 | 원인은 keep-alive가 아니라 **둘 이상의 스레드가 동시에 TLS 핸드셰이크를 시작할 때** mbedtls의 PSA 전역 상태(키 슬롯 표, 전역 RNG)를 잠금 없이 쓰는 경합이다. mbedtls 설정에 `MBEDTLS_THREADING_C`가 꺼져 있고 `MBEDTLS_PSA_CRYPTO_C`는 켜져 있다 |
| 확인됨 | 단일 스레드는 0 실패, 2 스레드 이상 동시 시작은 수 % ~ 15 % 실패. 같은 소스에 `MBEDTLS_THREADING_C`+`MBEDTLS_THREADING_PTHREAD`만 켠 사본은 실패 0 |
| 확인됨 | **keep-alive 꺼진 병렬(par2/par4 ka0)도 실패한다.** 레지스터의 "ka0 0/25"는 표본이 작아 못 본 것으로 보인다(아래 5절). 현재 기본값(parallel=1)은 영향이 없으나, 앱에서 병렬 2/4/8을 고르면 keep-alive와 무관하게 해당된다 |
| 확인됨 | TLS 1.2로 서버를 고정해도 실패한다. 클라이언트가 ClientHello에 TLS 1.3 key_share를 만들려고 PSA 키를 생성하기 때문이다. 클라이언트 최대 버전을 1.2로 낮추면 실패 0 |
| 추정 | keep-alive가 비율을 높이는 이유(24 % 대 15 %)는 검증하지 못했다. 가설은 6절 |
| 미확인 | 기기(Android/iOS) 재현, 다른 호출자(복원 도구 등 다중 스레드 HTTPS)의 영향, 실제 Apple CDN 서버에서의 비율 |

## 2. 사용 중인 mbedtls와 설정

- 버전 3.6.2 (`third_party/mbedtls/include/mbedtls/build_info.h:37`), 설정 파일은 `third_party/mbedtls/include/mbedtls/mbedtls_config.h`이며 `host/curl_mbedtls.c`는 별도 설정을 주지 않고 이 헤더를 그대로 쓴다. 빌드는 `tools/curltool-build.sh`가 `third_party/mbedtls/library/*.c` 전부를 `-O2 -w`로 컴파일한다.

| 설정 | 상태 |
|---|---|
| MBEDTLS_THREADING_C (3630행), MBEDTLS_THREADING_PTHREAD (2111행), MBEDTLS_THREADING_ALT | 모두 주석 처리(꺼짐) |
| MBEDTLS_PSA_CRYPTO_C (3225행) | 켜짐 (3.6에서 TLS 1.3은 PSA 필수) |
| MBEDTLS_USE_PSA_CRYPTO | 꺼짐 (TLS 1.2 레거시 경로는 PSA를 덜 쓰나, ClientHello의 TLS 1.3 key_share는 PSA로 만든다) |
| MBEDTLS_SSL_PROTO_TLS1_2 / TLS1_3 | 둘 다 켜짐 |
| MBEDTLS_SSL_SESSION_TICKETS | 켜짐. 단 이 클라이언트는 세션 캐시/티켓 재개를 쓰지 않는다(재사용은 연결 객체 자체를 유지) |
| MBEDTLS_ENTROPY_C, CTR_DRBG_C | 켜짐 (연결마다 별도 인스턴스) |

`psa/` 소스에는 이미 `mbedtls_mutex_lock(&mbedtls_threading_psa_globaldata_mutex)` 호출이 있으나(`psa_crypto.c:128-145`), THREADING_C가 꺼져 있으면 빈 매크로가 된다.

## 3. 스레드 간 공유 객체 (소스 기준)

| 객체 | 위치 | 공유 여부 | 보호 |
|---|---|---|---|
| ssl_context, ssl_config, ctr_drbg, entropy | `host/curl_mbedtls.c` Conn 구조체(221-225행), `conn_open` 537-554행 | 연결(Conn)마다 따로 생성. 스레드 간 공유 아님 | 해당 없음 |
| ca_chain (시스템 CA) | 158-160행, `load_cas` | 전 스레드 공유, 로드 후 읽기 전용 | `ca_mu` (로드 구간만) |
| psa_crypto_init() | 171행 (`load_cas` 안, 첫 호출 1회) | 프로세스 전역 | `ca_mu` 안이라 초기화 자체는 안전 |
| **PSA 전역 데이터: 키 슬롯 표, 전역 RNG(ctr_drbg)** | mbedtls `psa_crypto.c`, `psa_crypto_slot_management.c` | **전 스레드 공유**. 핸드셰이크의 key_share 생성/키 import/삭제와 ssl_free가 모두 사용 | **없음 (THREADING_C 꺼짐)** |
| 암호 스위트 목록 `supported_ciphersuites` + `supported_init` | `ssl_ciphersuites.c:1804, 1820-1835` (첫 `mbedtls_ssl_config_defaults`에서 지연 초기화) | 전역 | 없음. 같은 값을 쓰는 지연 초기화라 실해는 작아 보이나 정식 데이터 레이스 |
| 타원곡선 디버그 카운터 `mul_count` | `ecp.c:1062` | 전역 | 없음, 무해(통계용) |
| 연결 풀 (keep-alive) | `g_idle` 은 `__thread`(337행) | **스레드마다 1개, 공유 없음** | 필요 없음 |
| 진단 버퍼 `tls_diag`, `g_last`, `tls_done` | `__thread` | 스레드 전용 | 해당 없음 |
| 세션 캐시/티켓 저장소 | 없음 | 해당 없음 | 해당 없음 |
| 다운로드 풀 `Pool` (`host/ipsw_dl.c` 624행~) | 청크 상태 | 공유 | `p->mu` (mbedtls와 무관) |

정리: 사용자 코드가 mbedtls 객체를 스레드 간에 공유하는 곳은 없다. 공유되는 것은 **라이브러리 내부 전역 상태(PSA)** 이고, 풀 락 구간 밖 접근 문제가 아니라 라이브러리 수준 문제다.

## 4. 재현 방법과 장비

모두 /tmp/agentE에서만 수행. `tools/curltool-build.sh`와 같은 방식(전체 mbedtls 소스 + `host/curl_mbedtls.c`, `-DHV_ALLOW_CA_ENV`)으로 사본을 컴파일했다.

1. 최소 하니스(hs.c, 약 20줄): T개 스레드가 배리어로 동시에 시작해 로컬 HTTPS 서버(Python ssl, 자체서명 인증서, 20 KB 응답)에 R번씩 `curl_easy_perform`. `hv_curl_set_keepalive`로 ka 0/1 지정, 실패 시 `tls_rc` 출력. 서버 3종: 자동 협상, TLS 1.2 고정, TLS 1.3 고정(티켓 0).
2. 실제 도구: `tools/ipswdl-keepalive-test.sh`와 같은 시험 빌드의 `ipsw_dl`을 Range 지원 로컬 HTTPS 서버(3 MiB, 청크 256 KiB)에 대해 반복 실행하고 로그에서 "handshake" 실패 줄이 있는 실행 수를 집계.
3. 변형 사본: (가) `-DMBEDTLS_THREADING_C -DMBEDTLS_THREADING_PTHREAD`를 라이브러리와 curl_mbedtls.c 전체에 적용, (나) `mbedtls_ssl_conf_max_tls_version(TLS1.2)`를 conn_open에 추가, (다) gcc `-fsanitize=thread` (clang용 tsan 런타임은 이 환경에 없어 gcc 사용).

## 5. 측정 결과

하니스 "콜드 시작" = 프로세스를 새로 띄워 2 스레드가 동시에 첫 핸드셰이크 (실패한 프로세스 수 / 전체).

| 조건 | 결과 |
|---|---|
| 기준 사본, 1 스레드 | 0 / 150 |
| 기준 사본, 2 스레드 | 5/150, 6/150, 1/300, 13/300, 9/600 (매번 달라 대략 1~4 %) |
| 기준 사본, 서버 TLS 1.2 고정 | 6~7 / 300 (여전히 실패) |
| 기준 사본, 서버 TLS 1.3 고정 | 6~8 / 300 |
| THREADING 켠 사본 | **0 / 600** |
| 클라이언트 최대 TLS 1.2 사본 | **0 / 600** |
| 정상 상태(스레드 4, 150회 x 6, 핸드셰이크가 서로 어긋남) 기준 사본 ka0 / ka1 | 0 / 3600, 1 / 3600 (거의 안 나옴) |
| 같은 조건 THREADING 사본, TLS 1.2 클라이언트 사본 | 모두 0 / 3600 |

실제 `ipsw_dl` (3 MiB, 실행 100회, 핸드셰이크 실패 로그가 있는 실행 수):

| 도구 | par | ka | 실패 실행 |
|---|---|---|---|
| 기준 | 1 | 1 | 0 |
| 기준 | 2 | 0 | **15** |
| 기준 | 2 | 1 | **24** |
| 기준 | 4 | 0 | **15** |
| THREADING 사본 | 2 | 0 | 0 |
| THREADING 사본 | 2 | 1 | 0 |

(모든 실행이 재시도로 최종 성공, 종료 코드 0. 레지스터의 "ka0 0/25"와 다른 이유는 표본 크기와, 재시도에 가려 로그를 보지 않으면 드러나지 않기 때문으로 추정한다. 시험 서버·청크 크기가 달라 절대 비율은 비교할 수 없다.)

실패 코드: `-0x1`(GENERIC_ERROR, 가장 많음), `-0x6E`/`-0x6E00`(CORRUPTION_DETECTED가 "This is a bug in the library", HANDSHAKE_FAILURE). 레지스터에 적힌 -0x6E와 일치한다.

ThreadSanitizer (기준 사본, 2 스레드): PSA 관련 경합이 보고된다 — `psa_allocate_volatile_key_slot`(`psa_crypto_slot_management.c:506/514/528`), `psa_start_key_creation`(`psa_crypto.c:1808/1811`), `psa_generate_key_custom`, 전역 RNG `ctr_drbg_random_with_add`(`ctr_drbg.c:632/689`), `aes_setkey_enc`. 여기에 무해한 `mul_count`와 암호 스위트 지연 초기화가 더해진다. THREADING 켠 사본에서는 PSA·ctr_drbg 경합이 모두 사라지고 `mul_count`와 암호 스위트 지연 초기화만 남는다. 두 슬롯이 같은 키 슬롯을 받거나 전역 RNG 상태가 섞이면 PSA가 CORRUPTION_DETECTED/GENERIC_ERROR를 돌려주고 mbedtls가 이를 핸드셰이크 오류로 전달하는 흐름과 일치한다(TSAN 위치와 오류 코드의 대응은 정황이며, 슬롯 충돌 순간 자체를 직접 잡지는 않았다).

## 6. 왜 keep-alive에서 더 잘 보이는가 (가설)

판별된 것은 "keep-alive 고유가 아니다"까지다. 비율 차이(par2 ka1 24 % 대 ka0 15 %)는 다음 가설이며 미검증이다.

1. 경합은 "서로 다른 스레드의 핸드셰이크가 겹치는" 순간에만 난다. 시작 시점에 모든 작업 스레드가 동시에 새 연결을 연다. ka0은 청크마다 다시 연결하므로 이후 핸드셰이크도 겹칠 수 있고, ka1은 시작 직후 한 번 겹친 뒤 재사용한다. 이 단순 모델로는 ka0이 더 높아야 하는데 측정은 반대다. 그래서 단순 설명은 맞지 않는다.
2. 그 밖의 후보: ka1은 `idle_drop`/`conn_free`에서 `ssl_free`(PSA 키 삭제)가 다른 스레드의 새 핸드셰이크(키 생성)와 겹칠 수 있다, 스레드 종료 시 풀 정리가 다른 스레드의 핸드셰이크와 겹친다, ka1 모드에서 재시도·재연결 시점이 더 몰린다. 확인하려면 연결 종료 시각과 핸드셰이크 시작 시각을 로그로 대조해야 한다.
3. 세션 재개/티켓은 이 클라이언트가 쓰지 않으므로(위 3절) 후보에서 제외한다. 풀 락 구간 밖 공유 객체 접근도 없다(풀은 스레드별).

## 7. 수정 제안 (diff 없음, 적용 전 승인 필요)

### 제안 A (권장): mbedtls 스레딩 지원 켜기

- 수정 위치: `third_party/mbedtls/include/mbedtls/mbedtls_config.h`의 `MBEDTLS_THREADING_PTHREAD`(2111행)와 `MBEDTLS_THREADING_C`(3630행) 주석 해제. 이 헤더를 쓰는 모든 빌드(안드로이드 apk/g7 CI 워크플로, tools 아래 각 빌드 스크립트, iOS)가 같은 설정을 받는지 확인한다. 한 곳이라도 객체 파일을 이전 설정으로 재사용하면 구조체 크기가 어긋나므로 전체를 다시 빌드해야 한다.
- 수정 코드: 위 두 줄 외에 코드 변경 없음(실험에서 코드 변경 없이 0 실패). 안드로이드는 bionic에 pthread가 내장되어 추가 링크 옵션이 필요 없을 가능성이 높으나 미확인.
- 검증 코드: 이 문서 4절의 하니스를 콜드 시작 600회 + `ipsw_dl` par2/par4 x ka0/ka1 각 100회(로그 "handshake" 집계)로 돌려 0 실패 확인. TSAN 빌드로 PSA/ctr_drbg 경합 소멸 확인. 시험 `tests/test_ipsw_keepalive.py`의 RECONNECT 제외 규칙 제거 후 12회 이상 반복.
- 예상 결과: handshake 실패 0, 남는 TSAN 지적은 `mul_count`와 암호 스위트 지연 초기화뿐(실해 작음; 필요하면 프로세스 시작 시 `mbedtls_ssl_list_ciphersuites()`를 한 번 호출해 지연 초기화를 단일 스레드에서 끝낼 수 있음, 미검증).

### 제안 B (대안, 설정을 못 바꿀 때): 클라이언트 TLS 1.2 상한

- 수정 위치: `host/curl_mbedtls.c` `conn_open`의 `mbedtls_ssl_conf_rng` 직후에 `mbedtls_ssl_conf_max_tls_version(&c->conf, MBEDTLS_SSL_VERSION_TLS1_2)`.
- 검증 코드: 위와 동일. 실험에서 0 실패.
- 예상 결과와 단점: 실패는 사라지나 TLS 1.3을 포기한다(Apple 서버 호환·성능 영향 미확인). PSA가 TLS 1.2 경로의 다른 곳에서 쓰이는지 모두 확인한 것은 아니며, 이 경로는 증상을 피할 뿐 라이브러리의 스레드 안전성을 고치지 않는다.

### 제안 C: 핸드셰이크 전역 직렬화 (비권장)

`mbedtls_ssl_handshake` 호출만 전역 뮤텍스로 감싸는 방안. TLS 1.3의 레코드 키는 PSA 키라서 `ssl_read/write`와 `ssl_free`도 PSA를 건드리므로 핸드셰이크만 잠가서는 불충분할 수 있고(미검증), 병렬 효율을 해친다. 시험하지 않았다.

### 영향 평가

- keep-alive 기본 OFF 경로: 제안 A는 코드 변경이 없고 잠금이 PSA 호출마다 걸리는 비용만 늘며, 1 스레드·ka0 경로의 동작은 같다. 실험 사본에서 par1 ka1과 par2/par4가 모두 정상 완료되었다.
- 다운로드 기본 동작(parallel=1): 기능 변화 없음. 잠금 오버헤드는 핸드셰이크 수가 적은 IPSW 다운로드에서 무시할 수준으로 예상(처리량은 측정하지 않았다).
- 제안 B는 TLS 버전이 바뀌므로 기본 경로에도 영향이 있다.
- 주의: DL-003의 전제("기본 경로는 영향 없음")는 parallel=1일 때만 맞다. 앱 UI(`IpswDownload.java:33`)는 병렬 2/4/8을 선택할 수 있고 ka0이어도 실패한다. 또한 복원·TSS 등 다른 코드가 여러 스레드에서 `curl_mbedtls`를 동시에 쓰는지는 이번에 조사하지 못했다(미확인).

## 8. 남은 일

- 제안 A 승인 후 적용, 전체 재빌드, 위 검증 실행(CI·기기 검증은 별도).
- 기기에서 par2 ka0/ka1의 `g7-ipsw-http` curl_code·tls_rc 비율 확인.
- keep-alive가 비율을 높이는 이유(6절 가설 2) 확인.
- 레지스터 DL-003의 "ka0 0/25" 서술과 "발생 조건"을 이 결과로 정정.

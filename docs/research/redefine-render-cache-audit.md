# REDEFINE(CmdDefineHostTask 재정의)가 렌더 경로의 캐시·객체에 미치는 영향 전수 검토 (소스 판독만)

상태: 소스 판독 + 기존 기기 로그 대조. 빌드·실행·기기 시험 없음. 코드 변경 없음(제안은 시험 설계 문서뿐).
검토 대상: libapplegfx-vulkan `55de6f1`(기기 런 004042-329를 만든 빌드)과 현재 HEAD `2ce3bd7`. 두 커밋 사이의 `src/` 차이는 `arm64_resources.c` 한 곳(시험 전용 `lagfx_a64_test_force_busy` 제거)뿐이라, 아래 행 번호는 HEAD 기준이며 55de6f1에도 그대로 해당한다(`git diff 55de6f1 HEAD -- src`로 확인).
로그 근거: 런 `20261220-004042-329`(`g7_lagfx_1797694842329.txt`, `export-info.txt`의 `run_libapplegfx_vulkan_commit=55de6f14`). 보조: lagfx `docs/gap-after-redefine-2026-12.md`, `docs/black-frame-after-gap-2026-12.md`.
표기: [소스] 소스에서 읽음, [로그] 로그 줄/수치, [추정] 소스·로그로부터의 추론, [미확인] 근거 없음. 판정 열은 확인/추정/미확인.
외부 프로젝트 소스는 열람하지 않았다. 소스 주석에 인용된 참조 동작(0x20의 의미 등)은 lagfx 코드 주석에 적힌 그대로만 옮긴다.

## 0. 요약

1. REDEFINE 처리 함수(`lagfx_define_host_task`)는 `entry->root_page_pfn` 한 필드만 바꾼다. 객체 테이블·mirror·캐시를 즉시 비우는 코드는 없고, 모든 무효화는 다음 사용 시점의 지연(lazy) 검사에 맡겨져 있다.
2. 지연 검사는 두 계열이다. (a) 주소 공간 지문이 키에 들어 있는 곳: render 객체 테이블(`arm64_objects.c`의 `node.root_pfn`), mirror 객체(`arm64_resources.c`의 `obj.root_pfn`, cc00acd), compute 커널 캐시(`kernel_dep_stamp`이 `root_page_pfn`·`objects_addr`를 포함). (b) 검사가 없는 곳: `obj_find`/`lagfx_a64_res_lookup`을 쓰는 읽기 전용 조회 경로(렌더 패스 중 텍스처 바인딩, tile 바인딩, 0x34/0x35 동기화), 렌더 파이프라인 객체의 함수 ref·라이브러리 변경 감지.
3. 이번 기기 런에서는 mirror 쪽 root-change 재생성이 한 번도 실행되지 않았다(`obj_rel[replaced=0]`, "built under root_pfn" 경고 0줄). 게스트가 REDEFINE 직전에 0x25로 객체 약 230개를 지웠고 남은 live는 6개였다. 따라서 이 런의 검정 프레임을 mirror의 낡은 객체 재사용으로 설명할 증거는 없다. 단 render 객체 테이블의 재생성 횟수(`recreated`)는 어디에도 출력되지 않아 미확인이다.
4. 렌더 경로에서 소스상 확인된 결함 후보는 둘이다. (A) 낡은 root로 만든 mirror 객체를 root 검사 없이 돌려주는 `lagfx_a64_res_lookup` 호출처. (B) 렌더 파이프라인 객체가 파이프라인 payload 해시만 보고 함수 ref·라이브러리 바이트는 보지 않는 점(compute는 이미 stamp로 고쳤다). 둘 다 이번 런에서 발생했다는 근거는 없다.

## 1. REDEFINE 처리와 "kept: ..." 로그의 의미

### 1.1 처리 함수가 하는 일 [소스]
`src/dispatchers/channel_0_dispatcher.c`, `lagfx_define_host_task`(root 채널과 compute 채널 공용):

| 행 | 동작 |
|---|---|
| 74–76 | `slot_index`, `root_page_pfn = payload[12..15]` 읽고 `task_id = slot_index >> 1` |
| 81–90 | 이미 있는 task면 그 엔트리를 쓴다(새 슬롯 할당 안 함) |
| 91 | `redefined = entry->live && entry->root_page_pfn != 0` |
| 92–97 | redefined면 gapwatch 훅(기본 OFF, 관측 전용)과 "REDEFINED ... (kept: ...)" 로그 1줄 |
| 98 | `entry->root_page_pfn = root_page_pfn` — 실제로 쓰는 값은 이것 하나 |
| 99–101 | gapwatch after 훅, "root_page_pfn=..." 로그. `true` 반환(스탬프는 호출자가 완료) |

즉 REDEFINE에서 `lagfx_a64_exec_drop_task`, `lagfx_a64_res_drop_task`, `lagfx_a64_objects_drop_task`, 커널 캐시 drop, `lagfx_state_ids_drop_task`는 호출되지 않는다. 호출되는 곳은 CmdDeleteTask(`handlers/task/task.c:113-120`)와 compute 채널 0x20(`channel_compute_dispatcher.c:122-127`, 인자 `slot>>1`의 task의 `active_objects.count=0` + `lagfx_a64_exec_drop_task`)뿐이다.

### 1.2 "kept: lists_set=1 objects=0x4000 placement=0x104000 active_objects=0" [소스+로그]
- 이 필드들은 "REDEFINE가 건드리지 않고 남겨 둔 값"이라는 뜻이다(주석 93행: "diagnostics only ... nothing else about it is reset here").
- `lists_set=1`: task가 compute 0x44(`lagfx_define_task_lists`, 같은 파일 106–127행)로 객체/배치 목록 주소를 등록했다는 플래그. 이 런에서는 첫 define(로그 207행) 직후 진짜 0x44가 왔다(215행: `objects=0x4000 len=0xc000 placement=0x104000 len=0x10000`). `lists_fallback`(macOS 14용 추정 주소 `LAGFX_OLD_DRIVER_OBJECTS=0x4000`, `state.h:394-405`)은 이 경우 켜지지 않았다. `0x4000`이 fallback 상수와 같은 것은 실제 게스트 배치가 같아서 생긴 일치로 읽힌다.
- `objects=0x4000`: 게스트 task VA 공간 안에서 12바이트 엔트리 표(`{type|size<<8, addr_lo, addr_hi}`)가 시작하는 가상주소. `len=0xc000`이면 4096 ref. 표 자체는 게스트 메모리에 있고 호스트는 그 VA와 길이만 저장한다. 호스트는 매번 `task->root_page_pfn`으로 VA를 번역해서 읽는다.
- `placement=0x104000`: 배치 목록의 VA(길이 0x10000). arm64 실행 경로는 읽지 않고 로그·진단에만 쓴다(`grep placement_addr`로 확인: 대입과 로그뿐).
- `active_objects=0`: 비-ARM64(레거시) 경로의 0x25가 등록하는 objectId 집합의 개수. ARM64에서는 0x25가 "제거" 의미이고(`channel_compute_dispatcher.c:210-232`) 등록 코드(`register_active_object`, 271행)는 비-ARM64 분기에만 있으므로 항상 0이다. 0x20이 0으로 초기화하는 필드이기도 하다. REDEFINE 판단에 쓸모 있는 정보는 아니다.
- REDEFINE 직후 같은 ms에 같은 값의 0x44가 다시 온다([로그] 989–990행: `objects=0x4000 ... placement=0x104000`, gap 시작 +75129ms). 따라서 0x38과 0x44 사이에 목록 주소가 낡은 채 쓰일 틈은 이 런에서는 실제로 없었다(그 사이 exec 채널 ch1은 조용했다).
- 새 root에서 같은 VA로 표를 읽으면 "표 엔트리 12바이트가 이전과 바이트 단위로 같은" 일이 흔하다(고정된 프로세스 배치. `gap-after-redefine` H2 근거). 그래서 "{task, ref, 엔트리}"만 키로 쓰는 캐시는 REDEFINE를 구분하지 못한다. cc00acd 이후 root_pfn이 키에 들어간 이유가 이것이다.

### 1.3 이번 런의 REDEFINE 주변 사건 순서 [로그]
- +73860ms ch3 `0x20 drop-task-cache slot=2 task=1 live=1` → +75128ms ch3 `0x38 slot_index=4`(task 2) `old_root_pfn=0x3823c new_root_pfn=0x33233` → +75129ms ch2 `0x44 task=2` → +105340ms ch1 `0x43` 재개(`g7-gap gap_ms=30211`).
- 0x20은 task 1(`slot>>1`)의 캐시를 지웠고 task 2는 지우지 않았다. `lagfx_a64_exec_drop_task`의 결과도 `obj_rel[drop_task=0]`이라 task 1의 mirror 객체는 애초에 없었다. 0x20의 인자가 정말 `slot>>1`인지는 `gap-after-redefine` §2가 이미 미검증으로 적었고 이번 런도 그것을 풀어 주지 않는다. 만약 게스트가 task 2의 캐시를 지우려던 것이라면 즉시 무효화는 일어나지 않았고 전적으로 아래의 지연 검사에 의존했다는 뜻이다.
- REDEFINE 직전 task 2에 대한 0x25(remove-object) 폭주가 있었다(로그 49003–49856행 부근). `g7-gpu-pipe`의 `obj_table` 변화: 46377행 `live=104 destroyed=1452` → 49930행 `live=6 destroyed=1684`(`forget_0x25` 동일 증가). 즉 REDEFINE 시점에 mirror에 남은 객체는 6개.
- REDEFINE 이후 마지막 줄(51016행)까지 `obj_rel[replaced=0 forget_0x25=1688 drop_task=0]`. `replaced`는 root 변경 재생성(`arm64_resources.c:1857-1863`)과 엔트리 변경 교체 양쪽에서 증가하는 카운터라, 0이면 둘 다 한 번도 없었다는 뜻이다. "arm64 res: task=.. rebuilt: object built under root_pfn" 경고(`root_note`, 8줄 상한)도 로그에 0줄이다. [로그 확인]

## 2. 캐시·객체별 표

열: (a) 키, (b) REDEFINE 시 무효화(행 인용), (c) 같은 task·ref로 주소공간만 바뀌면 낡은 내용을 쓸 수 있는 경로, (d) 판정.

### 2.1 render 객체 테이블: 파이프라인·샘플러·depth-stencil 객체와 그 하위 캐시

| 항목 | (a) 키 | (b) 무효화 | (c) 낡은 사용 경로 | (d) |
|---|---|---|---|---|
| render 객체 테이블 노드 `lagfx_a64_objects` | `{task, ref}` + 엔트리 12바이트 + `root_pfn`(`arm64_objects.c:11-17`) | 즉시 무효화 없음. `lagfx_a64_objects_get`이 `memcmp(entry)`와 `n->root_pfn == task->root_page_pfn`을 모두 만족할 때만 hit(115행). 불일치면 `release` 후 재생성(116-122행), `n->root_pfn` 갱신(127행). `get`은 모든 사용처가 거치는 단일 진입점(`get_kind`, `exec_run.c:603-606`) | 같은 root·같은 엔트리·같은 VA 아래 payload 바이트만 바뀌는 경우(§2.1b). root가 바뀌는 REDEFINE 자체는 막힘 | 확인(root 키 존재). 실제 root-change 재생성 횟수: 미확인(`lagfx_a64_objects_stats`의 `recreated`는 어느 로그 줄에도 출력되지 않음, `exec_run.c:704-711`은 live/created/destroyed 합만 반환) |
| 파이프라인 객체의 VkPipeline 변형 캐시 `pp->cache[64]`, 조각 셰이더 변형 `fv[48]`, ibr 변형 | 파이프라인 객체 내부(`a64_pipe_t`), 객체와 수명 동일 | 객체가 교체되면 `destroy_obj_now`가 VkPipeline·ShaderModule·ibr을 해제(`exec_run.c:455-464`, 비동기 컴파일 중이면 zombie 보관 후 해제). 별도 REDEFINE 훅 없음 | 객체가 안 바뀌면 캐시된 빌드 실패(`cache_put(..., VK_NULL_HANDLE)`)도 유지됨. 주소공간과 무관한 정책 | 확인 |
| 런타임 특수화 SPIR-V 캐시 `spec_rt` | `ctx` + 마스크 적용 config 바이트(`spec_rt.h:1-12`). 포인터 보유 없음, 전역 24항목 | 불필요(내용 키). 같은 내용이면 어느 주소공간에서도 같은 SPIR-V | 없음. config는 mirror 버퍼의 `o->map`에서 읽고 `host_valid && !gpu_dirty`일 때만 사용(`exec_run.c:1687-1691`) | 확인(내용 키). `ctx` 구성요소 자체는 읽지 않음 → 미확인 |
| 파이프라인 객체의 최신성 검사 `pipeline_current` | `blob_hash` = 파이프라인 payload 바이트 해시 | setRenderPipelineState 시점마다 payload를 다시 읽어 해시가 다르면 `lagfx_a64_objects_invalidate`로 새 generation(`exec_run.c:841-851`, 호출 2079행) | payload 해시만 본다. payload가 가리키는 함수 ref의 엔트리, 함수 payload, 라이브러리 바이트 변화는 보지 않는다. compute는 이 부분을 `kernel_dep_stamp`로 고쳤고(`arm64_compute.c:339-366`, 회귀 시험 `tests/arm64-compute-kcache-refreuse-unit.c`), render에는 대응물이 없다 | 소스상 검사 부재: 확인. 실제 발생: 미확인(§2.1b) |
| 샘플러·depth-stencil 객체 | 같은 노드(`get_kind(..., K_SAMP / K_DSS)`, `exec_run.c:2928, 2937, 3042`) | 위와 같음 | payload 최신성 검사 없음(엔트리가 같고 root가 같으면 재사용). payload를 제자리에서 다시 쓰는 게스트라면 낡음. 샘플러 하위 VkSampler는 상태 워드 내용 키(`arm64_sampler.c`, `sampler_cache`) | 추정(소스상 검사 없음, 그런 게스트 동작은 관측 없음) |
| 0x25 remove-object | `lagfx_a64_res_forget`(mirror만) | `channel_compute_dispatcher.c:219`는 mirror(`m->objs`)만 비운다. render 객체 테이블 노드는 0x25로 지워지지 않는다 | 노드가 오래 남아 `live`가 늘어나는 것(누수성)이지 낡은 사용은 아님(다음 `get`이 엔트리·root로 재검증) | 확인 |

2.1b (render 파이프라인 객체의 함수 ref 변화). 이 부분은 compute 결함의 render판이 존재하는지에 대한 직접 답이다. 소스상 render 쪽 검사는 `blob_hash` 하나뿐이라 "파이프라인 payload는 그대로이고 그것이 가리키는 함수 ref의 엔트리/라이브러리가 바뀌는" 게스트 동작에서는 낡은 파이프라인이 쓰인다. 근거 사례는 compute에서 관측된 ref 재사용(S26 런: 같은 ref가 파이프라인→텍스처→파이프라인)과, 이번 런 로그에서 compute 커널 캐시가 task=3에서 `kcache-stale`을 여러 번 보고한 것(2324, 2840, 3007, 3169, 3327행)이다. render 쪽에서 같은 일이 일어났다는 로그 증거는 없다(`pipe_replaced=0`은 payload 해시 불일치가 없었다는 뜻일 뿐이며 함수 ref 변화는 이 카운터에 안 잡힌다). 판정: 추정(compute 사례의 유추 + 소스상 검사 부재).

### 2.2 mirror 객체(정점/인덱스/uniform 버퍼, 텍스처, 렌더 타깃)

| 항목 | (a) 키 | (b) 무효화 | (c) 낡은 사용 경로 | (d) |
|---|---|---|---|---|
| mirror 객체 테이블 `m->objs[]` | `{task, ref}` 선형 탐색 + `entry[3]` + `root_pfn`(cc00acd). `gen=++m->st.created`(1913행)로 객체마다 고유 | `obj_resolve`가 `objs[slot]->root_pfn != t->root_page_pfn`이면 `obj_release`(BUSY면 dead 목록으로 지연) 후 슬롯을 비워 새로 만든다(`arm64_resources.c:1857-1863`, 호출 전 엔트리 읽기 1851-1853행). `obj_make`가 `o->root_pfn`을 기록(1660행). 같은 pfn으로의 재정의는 감지하지 않음(주석 명시) | (i) `obj_resolve`를 거치지 않는 조회: 아래 2.4 참조. (ii) 같은 pfn 재정의(§4, 로그 근거 있음) | (b) 확인. (c-i) 확인(소스) |
| 버퍼 내용(정점/인덱스/uniform) | 객체 `map`(호스트 사본) | exec마다 listed 버퍼는 `host_valid=false`로 되돌려(`guest_stale`이 아닐 때, 2038행) 게스트 페이지에서 다시 읽는다 → 게스트 VA를 매번 현재 root로 번역. payload 헤더 `{len, vpage}`는 exec당 한 번 다시 읽어 vpage가 바뀌면 제자리 재지정(1867-1880행) | 새 root로 객체가 재생성되면 내용도 새 root에서 다시 읽힘. GPU가 쓴(`guest_stale`/`gpu_dirty`) 낡은 객체의 바이트는 `guest_download`가 root 불일치 시 쓰기를 거부(703행, `root_wb_refused`)하므로 새 주소공간을 오염시키지 않음 | 확인 |
| unlisted 버퍼 재읽기 | 객체 `rd_epoch` | `lagfx_a64_res_object`(1922-1948행)가 `obj_resolve`로 객체를 얻은 뒤 exec당 한 번 재읽기 | `res_object`는 `obj_resolve`를 거치므로 root 검사를 통과함 | 확인 |
| gather 복사본 `gc[32]` | `(gen, wgen, off, range)`, exec 수명(`exec_run.c:193, 785, 1283`) | exec마다 `ngc=0` 초기화 | gen이 객체 교체 시 달라짐. exec를 넘지 않음 | 확인 |
| 0x34/0x35/0x3e 처리(`lagfx_a64_resource_cmd`, `lagfx_a64_res_sync_to_guest`) | `obj_find(task, ref)` | root 검사 없음(2763-2770행 루프, 3530행) | 0x34는 낡은 객체의 stale/valid 플래그를 바꾸고, 0x35/0x3e의 GPU→게스트 동기화는 낡은 객체를 선택할 수 있으나 쓰기 직전 `guest_download`가 root를 비교해 거부(703행). mapped(ms) 객체는 게스트 서술자 기준이라 root와 무관 | 확인(쓰기는 막힘). 플래그 변경만 낡은 객체에 닿고 그 객체는 다음 resolve에서 폐기 |
| 선형 텍스처 backing(`lin_backing`) | `obj_resolve(o->lin_buf)` 또는 `obj_find` | create=true 경로는 resolve(root 검사), create=false 경로는 find(검사 없음) | `lagfx_a64_res_linear_fresh`가 create=false를 쓴다(3571-3577행). 그 결과는 fresh 판정에만 쓰이고 낡은 backing이면 `lin_seen == b->wgen` 불일치로 pull 쪽으로 기운다 | 추정(구조상 안전해 보이나 시험 없음) |

### 2.3 텍스처·이미지 뷰·디스크립터

| 항목 | (a) 키 | (b) 무효화 | (c) 낡은 사용 경로 | (d) |
|---|---|---|---|---|
| 일반 텍스처 VkImage/VkImageView(mirror 객체 내부) | 객체와 수명 동일(`o->img`, 뷰는 필요 시 `texview`) | 객체 교체 시 `obj_free_m`로 해제(BUSY면 dead 지연 `obj_release`, 617-640행). 뷰를 쓰는 레거시 프레임버퍼 캐시는 뷰 파괴 전에 비움(`arm64_resources.c:499-` 주석) | 2.2와 같음 | 확인 |
| 텍스처 업로드 시점 | `host_valid` | 새 객체는 `host_valid=false`로 시작 → 첫 사용 때 게스트에서 읽음. flag 1(게스트가 씀)일 때도 다시 읽음(2036행, 1925-1930행) | 새 root에서는 항상 새 객체이므로 낡은 이미지 내용을 쓰지 않음 | 확인 |
| 디스크립터 셋 | exec 로컬 `last_ds`/`last_ds_key`: 파이프라인 gen, 바인딩마다 객체 gen·offset·`dbuf` 포인터(`exec_run.c:1393-1496`). `begin`마다 `last_ds=NULL`(784행) | 교체된 객체는 gen이 달라 키가 달라짐(주석 1381-1382행) | exec를 넘는 디스크립터 캐시 없음 | 확인 |
| 렌더 패스 중 텍스처 바인딩(`lagfx_a64_res_lookup`) | `obj_find({task, ref})` | root 검사 없음 | 아래 2.4 | 확인(소스) |

### 2.4 읽기 전용 조회(`lagfx_a64_res_lookup`)의 root 검사 부재 — 이 점검에서 찾은 핵심 후보 A

소스 사실:
- `lagfx_a64_res_lookup`(`arm64_resources.c:3441-3446`)은 `obj_find`만 호출한다(2061-2064행: `{task, ref}`만 비교, `root_pfn`·엔트리 비교 없음).
- 호출처: 조각/정점 텍스처 바인딩(`arm64_exec_run.c:2923`), 렌더 패스 prescan의 `ext_tex_prepared` 계수(3102행), tile 텍스처 바인딩(`arm64_tile.c:306`), 덤프(`arm64_capture.c:832, 848, 890`, 진단용).
- 2923행 주석: "only textures the mirror already holds (the exec's resource list): creating + uploading one now would record copies inside the pass". 즉 이 경로는 "이번 exec의 resource list나 prescan이 이미 `obj_resolve`로 갱신해 두었을 것"이라는 전제 위에서 낡은 객체를 걸러내지 않는다.
- prescan(`prescan_pass_textures`, 3089-3107행)이 패스 시작 전에 `lagfx_a64_res_prepare_sampled`→`res_object`→`obj_resolve`를 호출하므로 같은 세그먼트 안의 바인딩은 보호된다. 그러나 3087행 주석: "a pass that continues into a later segment binds its textures there, after the pass opened (those stay as before)" — 패스가 다음 세그먼트로 이어지면 그 세그먼트의 바인딩은 prescan 대상이 아니다. 또한 resource list에 없고 prescan에도 안 잡힌 ref는 `obj_resolve`가 한 번도 안 불린다.
- REDEFINE 뒤에 한 번도 `obj_resolve`되지 않은 ref는 `m->objs`에 옛 root로 만든 객체가 그대로 남아 있다(지연 검사이므로). 그 ref에 대한 `lookup`은 옛 객체(옛 주소공간의 이미지)를 돌려준다.

판정: (소스 경로 존재) 확인. (이번 런에서 실제로 닿았는지) 미확인. 이번 런에서는 `replaced=0`이므로 `obj_resolve` 경유의 재사용은 없었고 lookup 경유 재사용은 카운터가 없어 알 수 없다. REDEFINE 시점의 live mirror 객체가 6개뿐이었다는 점은 위험 표면이 작았음을 말하지만 없었음을 말하지는 않는다.
영향 추정: 낡은 객체는 옛 root의 텍스처 내용을 가진 VkImage이므로 샘플링하면 낡은 내용(대개 검정 또는 이전 프레임)이 합성된다. mapped(msurf) 텍스처는 서술자 기준이라 해당 없음.

### 2.5 mapped surface와 mirror (cc00acd 포함)

| 항목 | (a) 키 | (b) 무효화 | (c) 낡은 사용 경로 | (d) |
|---|---|---|---|---|
| mapped surface `msurf_t`(type 11, 디스플레이 표면) | `(mapping id, w, h, fourcc, plane)`(`arm64_resources.c:1599`). 서술자는 셸 콜백 `get_surface_desc(mapping)`에서 오고 task root와 무관(`ms_desc_m`, 951-962행). 게스트 페이지 목록은 `id_pl/id_alloc/id_hash` 등으로 지문화(1165, 1182행, `ms_ident`) | REDEFINE가 건드리지 않음. msurf는 마지막 객체가 해제되면 `msurf_unref`가 해제(483-)하고, 객체가 `refs>0`로 남아 있으면 새 객체가 그것을 공유(1645행 `refs++`, `mapped_shared`) | 공유된 msurf의 `host_valid/guest_stale/owed/dall`이 REDEFINE를 넘어 유지된다. 설계상 정상(표면은 디스플레이 메모리). 새 객체가 `o_stale`로 보면 `ms_pull`을 건너뛴다(1928행, 2043행). 게스트가 같은 mapping id·같은 기하로 페이지를 다시 매핑하면 `ms_finish_down`의 지문 비교(1464-1480행)로만 감지하고, pull은 `!host_valid`일 때만 | 확인(root 무관). 같은 id·기하 재매핑 감지의 완전성은 미확인(REDEFINE 고유 문제 아님) |
| 이번 런의 mapping 2 | — | 로그 50051행 `arm64 mapped texture: mapping 2 surface 1920x1080 ... format 115`는 msurf 생성 분기(`!ms`)에서만 찍히는 줄이다 | 이전의 mapping 2는 3840x2160/format 123(1427행) 등 다른 기하라 키가 달라 공유되지 않았다. 즉 갭 이후 첫 렌더 타깃은 새 표면(`host_valid=false`)에서 시작 | 확인(로그) |
| mirror 루트 수정 cc00acd | 객체의 `root_pfn` | 위 2.2. `guest_download` 거부(703행), 시험 `tests/arm64-root-redefine-lavapipe.c`, `-tex-lavapipe.c`(T1–T7, mirror/cache 2종 백엔드, 모두 PASS 기록) | 시험 데이터는 "옛/새 주소공간의 표·헤더 VA가 같고 데이터 페이지만 다름"으로 실제 REDEFINE 형태와 같다. 단 `lookup` 경로, 파이프라인 함수 ref, 같은 pfn은 시험하지 않음 | 확인 |

### 2.6 객체 ref/generation, VA 변환 결과, 기타

| 항목 | (a) 키 | (b) 무효화 | (c) 낡은 사용 경로 | (d) |
|---|---|---|---|---|
| 객체 generation | mirror `o->gen=++m->st.created`(1913행), render `gen=++r->gen_ctr`(`exec_run.c:585`) | 재생성할 때마다 증가. gen을 포함하는 모든 캐시 키(디스크립터 키, gather 키)가 따라 바뀜 | gen은 "만들 때마다 새 값"이라 root 변경이 재생성으로 이어지기만 하면 안전. 재생성이 안 일어나는 경로(2.4, 2.1b)에서는 gen이 그대로 | 확인 |
| GPU VA→GPA 번역 결과 캐시 | 없음. `lagfx_arm64_task_translate`(`arm64_exec_decode.c:31-55`)는 호출마다 `task->root_page_pfn`에서 루트 헤더(top, depth)를 읽고 페이지 테이블을 처음부터 걷는다. `task_read/write`도 호출마다 번역 | 해당 없음 | 번역 결과가 캐시되지 않으므로 root 변경이나 같은 root 안의 L1/L0 재배치 모두 다음 읽기에서 바로 반영(§4의 `g7-pvg-gamma` 줄은 같은 root에서 L1[0]이 `0x24d0d→0x2cddf→0x2e0b6→0x2097a`로 바뀌는 것을 보임). 낡음은 "번역"이 아니라 "번역 결과로 읽은 내용을 담은 객체"에서만 발생 | 확인(소스) |
| compute 커널 캐시 `kcache[8]`, `pcache[16]` | `(task, ref)` + 의존 stamp(엔트리·payload·descriptor·함수 ref 엔트리·payload·라이브러리 바이트 + `root_page_pfn` + `objects_addr`, `arm64_compute.c:343-366`) | `kernel_get`이 매 사용 시 stamp를 다시 계산해 다르면 슬롯을 비우고 재해결(369-380행). 0x20은 `lagfx_a64_cmp_drop_task`(`arm64_compute.c:236`) | 이미 수정됨(TEST-002 d7eae3c: 0x38로 두 주소공간 사이를 오갈 때 각 공간의 커널을 선택, root 불변 시 유지). 주의: 같은 파일 165행의 `kcache_t` 주석은 "dep: diagnostic only, never used for the lookup"인데 373행은 lookup에 쓴다. 주석이 낡았다(동작 문제 아님) | 확인 |
| gpuResourceID 핸들 `state_ids` | `{task, ref, 엔트리 스냅샷}`(`state_ids.c:12-`), root 키 없음 | CmdDeleteTask에서만 drop(`task.c:113`). 0x20·REDEFINE에서는 유지 | 새 root에서 같은 엔트리 바이트면 `LAGFX_SID_OK`. 하지만 핸들은 `(task, ref)` 이름일 뿐이고 이후 객체 `get`이 root를 재검증하므로 낡은 내용을 직접 쓰지는 않음 | 확인(낮은 위험) |
| 레거시 task 필드(`pending_pipeline.cached_pipeline`, `bindings`, `render_pass_desc`, `pending_draw`)와 `resource_registry` | task 엔트리 내부, `(ref, task_id)` | REDEFINE 미처리 | ARM64 모드에서는 0x20이 exec로 가지 않고(`channel_0_dispatcher.c:176-`, `channel_compute_dispatcher.c:114-135`) arm64 코드가 `lagfx_resource_*`를 호출하지 않음. 모든 레거시 opcode가 ARM64에서 도달 불가한지는 전수 확인하지 않음 | 추정 |
| 진단용 메모(`m->fail[128]`, `spec_cfg_note`, gapwatch 등) | `(task, ref, entry)` 등 | 해당 없음 | 동작에 영향 없음. 실패 메모는 root 키가 없지만 생성은 exec마다 재시도(`obj_resolve` 주석) | 확인 |

## 3. 렌더 경로의 compute형 결함 여부: 결론

| 후보 | 내용 | 소스상 존재 | 이번 런에서 발생 | 판정 |
|---|---|---|---|---|
| A | `lagfx_a64_res_lookup`/`obj_find`에 root·엔트리 검사 없음(2923행, tile 306행). REDEFINE 뒤 `obj_resolve`되지 않은 ref는 옛 root 객체를 돌려줄 수 있음 | 있음(확인) | 미확인(카운터 없음, REDEFINE 시점 live 6개) | 소스 확인 / 발생 미확인 |
| B | render 파이프라인 객체 최신성은 `blob_hash`뿐. 함수 ref 엔트리·payload·라이브러리 변화 미감지(compute는 stamp로 해결) | 있음(확인) | 미확인(`pipe_replaced=0`은 payload 변화만 반영) | 소스 확인 / 발생 추정 |
| C | 샘플러·depth-stencil 객체 payload 최신성 검사 없음 | 있음(확인) | 미확인 | 추정 |
| D | 같은 `root_pfn`으로의 재정의, 또는 같은 root 안에서 페이지 테이블이 재배치된 뒤 엔트리가 같은 객체 재사용 | 있음(주석에 명시) | 미확인 | 추정(§4) |
| E | REDEFINE로 인한 mirror 객체·write-back 오염 | cc00acd로 차단됨 | 이번 런에서 발동 0회(`replaced=0`, 경고 0줄) | 확인 |
| F | VA 변환 캐시 | 없음 | 해당 없음 | 확인 |

주의: "발생 미확인"은 결함이 없다는 뜻이 아니다. 이 런의 검정 프레임(갭 재개 후 mapping 2에 clear(0,0,0,0) → SimpleColor 6정점 → 커서 17x23 → UberComposite)은 `docs/black-frame-after-gap-2026-12.md` 결론대로 "게스트가 요청한 내용과 일치"하는 모양이다. 이번 감사는 호스트 캐시가 그 요청을 바꿨다는 증거를 찾지 못했다. 그렇다고 후보 A·B가 배제된 것은 아니며, 이를 판별하려면 §5의 관측 카운터가 필요하다.

## 4. 같은 `root_pfn`인데 주소공간 내용이 바뀌는 경우(후보 D의 로그 근거)

`g7-pvg-gamma: walk swap#N task=2 root_pfn=0x3823c root_gpa=0xe08f0000 {top=0x39f3d depth=2}` 줄에서 `root_pfn`은 swap#1, #2, #3, #4, #8, #16, #32 모두 `0x3823c`로 같지만 `L1[0x0]`은 `0x24d0d`(swap#1–#2) → `0x2cddf`(#3–#4) → `0x2e0b6`(#8–#16) → `0x2097a`(#32)로 바뀐다. va=0x114000의 `L0[0x45]`는 swap#1에서 매핑되고 swap#2부터 UNMAPPED이다. 즉 게스트는 같은 root 아래에서 하위 페이지 테이블을 다시 할당하고 매핑을 바꾼다(정상적인 map/unmap).
- 호스트 쪽 영향: VA→GPA 번역은 캐시가 없으므로 영향 없음(§2.6). 버퍼는 exec마다 다시 읽으므로 영향 없음(§2.2). 낡을 수 있는 것은 "업로드를 한 번만 하고 `host_valid`로 유지하는" 텍스처 계열과 render 객체 payload다. 이들은 게스트가 flag 1(게스트가 씀)을 주거나 엔트리·payload가 바뀔 때만 갱신된다. 이것은 REDEFINE 고유 문제가 아니라 mirror 일관성 모델(플래그 기반)의 일반 전제이며, `root_pfn` 키가 못 막는다는 점만 기록한다.
- 같은 pfn으로 REDEFINE가 오는 경우(주석: "Redefining to the SAME pfn is not noticed")는 위 내용의 극단적 형태이고, 이번 런의 REDEFINE는 pfn이 달랐으므로(`0x3823c→0x33233`) 해당하지 않는다.

## 5. 호스트 단위 시험 설계 제안(코드 없음, 입력·기대·실제만)

공통 틀: `tests/arm64-root-redefine-lavapipe.c`와 같은 하네스(가짜 게스트 RAM에 주소공간 A·B를 만들고 표·헤더 VA는 같게, 데이터 페이지만 다르게(A=0xAA, B=0xBB). 실제 핸들러 `lagfx_define_host_task`(0x38)와 `lagfx_define_task_lists`(0x44) 사용, 0x20은 `active_objects.count=0 + lagfx_a64_exec_drop_task(slot>>1)`로 재현). lavapipe 전용. 결함이 확인된 시험은 기존 규칙대로 EXPECTEDFAIL로 표기(실패 단언 출력, exit 0, UNEXPECTEDPASS이면 exit 1).

### UT-A: lookup 경로가 옛 root의 mirror 객체를 돌려주는가(후보 A)
- 입력: (1) task 2를 root A로 정의하고 0x44. 텍스처 ref R(type 2, 같은 VA의 표 엔트리)을 resource list에 넣은 exec 1회로 `obj_resolve`가 만들게 한다(데이터는 A의 0xAA). (2) 0x38로 task 2를 root B로 재정의 + 0x44, 0x20 없음(또는 `slot=2`로 task 1만). (3) R을 resource list에 넣지 않고 `lagfx_a64_res_lookup(p, 2, R)` 호출(렌더 패스 중 바인딩 경로와 동일).
- 기대: NULL 이거나 `o->root_pfn == PFN_ROOT(B)`인 새 객체(`o->gen`이 (1)과 다름).
- 실제(소스 판독 예상): (1)과 같은 객체 포인터·같은 `gen`·`root_pfn == PFN_ROOT(A)`. 단언: `o == NULL || o->root_pfn == B`가 거짓. 수정 방향의 선택(조회 시 root 비교로 NULL 처리 vs resolve 호출)은 시험 단계가 아니라 별도 결정이며 이 문서는 제안하지 않는다.
- 변형: tile 바인딩(`arm64_tile.c:306`)도 같은 API라 같은 결과. 같은 시험에 `lagfx_a64_res_sync_to_guest`를 이어 호출해 낡은 객체의 write-back이 `root_wb_refused`로 막히는지(PASS 기대)를 함께 확인.

### UT-B: render 파이프라인 객체가 함수 ref 변화를 놓치는가(후보 B)
- 입력: 가짜 파이프라인 해석기(`lagfx_a64_exec_set_pipeline_resolver`)로 생성 횟수·`gen`을 기록. 파이프라인 payload P(함수 ref F를 가리킴)와 함수 엔트리 F→라이브러리 L1을 만든다. 시나리오: (1) setRenderPipelineState로 P 사용 → 객체 gen g1. (2) 같은 VA의 함수 엔트리 F를 다른 라이브러리 L2를 가리키게 다시 쓴다(P 바이트·파이프라인 엔트리 불변). (3) 다시 setRenderPipelineState. 대조군: (4) L2 대신 L1 바이트 한 개만 바꾼 경우, (5) P 바이트를 바꾼 경우(이 경우는 현재도 교체되는 것이 기대).
- 기대: (2)(4)에서 새 gen으로 교체(compute 시험 `arm64-compute-kcache-refreuse-unit.c`의 단계 B·G와 동치). (5)는 교체.
- 실제(예상): (2)(4)는 gen 불변, 해석기 호출 횟수 불변(낡은 파이프라인 유지), (5)만 교체. `pipe_replaced` 카운터가 (5)에서만 증가.
- 비고: render 해석기가 라이브러리 바이트를 읽는 경로(`arm64_pipeline.c`)에 따라 가짜 해석기가 이를 재현하는 방법이 달라진다. 구현자는 실제 해석기(`lagfx_a64_pipeline_resolve`)와 작은 합성 metallib를 쓰는 편이 정확하다.

### UT-C: 같은 pfn 재정의와 같은 root 안 페이지 테이블 재배치(후보 D)
- 입력: root A 아래에서 텍스처 ref R을 만들고 `host_valid`로 둔다. 그 뒤 (i) 0x38로 같은 pfn을 다시 정의하되 하위 페이지 테이블 L0이 가리키는 데이터 페이지를 B의 것으로 바꾼다(엔트리·표·헤더 바이트 불변). (ii) 같은 시나리오를 exec 사이에 flag 1 없이/있이 두 번.
- 기대: 설계 문서가 정할 일. 현재 주석은 "not noticed"라고 하므로 이 시험은 현재 동작을 고정하는 특성 시험(characterization, EXPECTEDFAIL 아님)으로 두고, 버퍼는 매 exec 새 바이트(PASS), 텍스처는 flag 1 없으면 이전 바이트라는 현재 동작을 기록하는 것이 목적이다. 이 시험은 "이것이 실제 게스트에서 문제인가"를 정하지 않는다.

### UT-D(관측 전용 카운터 검증, 동작 변경 없음)
- 입력: UT-A·UT-B 시나리오에서 root 변경 재생성, lookup이 `root_pfn != task root`인 객체를 돌려준 횟수, render 객체 테이블 `recreated`를 읽는 공개 통계 API 호출.
- 기대: 기존 카운터가 실제로 증가하는지만 확인. 새 값을 노출해야 한다면 `g7-gpu-pipe`/`g7-gpu-run` 줄에 `a64_objects.recreated`, mirror `root_changed`, `root_wb_refused`를 추가하는 것(현재 미출력)을 별도 변경으로 제안한다. 이것은 로그 항목 추가일 뿐 폴백·슬롯 한도·마스크·클램프·색 치환·크기 보정·Timeline Semaphore와 무관하다.

## 6. 이번 런 로그만으로 더 알 수 있는 것과 없는 것

- 알 수 있음: mirror root-change 재생성 0회(`obj_rel[replaced]`), 관련 경고 0줄, REDEFINE 시점 mirror live 6개, 새 mapping 2 표면이 갭 뒤에 새로 만들어짐(50051행), compute 커널 캐시는 이 런에서 task=3의 `kcache-stale`만 보고(REDEFINE 대상 task 2의 stale 보고 없음, 로그에서 task=2 줄 없음).
- 알 수 없음: render 객체 테이블의 root-change 재생성 횟수, lookup 경로가 옛 객체를 돌려준 횟수, 함수 ref 변화 여부. 갭 이후 `g7-gpu-pipe resolved` 69→72, `samplers` 6→8은 새 객체 생성이 있었음을 보이지만 새 ref인지 root 변경으로 인한 재생성인지 구분되지 않는다.
- 0x20의 `slot>>1` 해석은 여전히 미검증이다(§1.3).

## 7. 검증 상태와 한계

- 소스 판독만 했다(빌드·시험 실행 없음). 인용 행은 HEAD `2ce3bd7` 기준. 기기 런 로그는 1개(`004042-329`)만 대조했다.
- 기존 시험 `tests/arm64-root-redefine-lavapipe.c`, `-tex-lavapipe.c`, `arm64-compute-kcache-refreuse-unit.c`가 무엇을 고정하는지는 헤더 주석과 시험명으로 확인했고 이번에 다시 돌리지 않았다.
- 새 폴백, 슬롯 한도 증가, 마스크 완화, 클램프, 색 치환, 강제 크기 보정, Timeline Semaphore는 제안하지 않았다.

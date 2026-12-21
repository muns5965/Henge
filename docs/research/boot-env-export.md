# 부팅 환경 읽기 전용 내보내기와 비교 (에이전트 E4, 항목 10 / #13 #14 #15)

표기: [구현] 코드가 있음, [호스트시험] 합성 픽스처로 시험함, [분석] 문서·논리만, [기기] 실제 기기에서만 확인 가능. 기기 실행 없음. 실제 macOS 이미지는 이 호스트에 없다(clone-003/004는 사용자 휴대폰).

## 0. 결론

- Recovery/자동 부팅을 고르는 **구체적 선택자는 증명되지 않았다**. 그래서 `G7BootMode.CONFIRMED`는 `{true,false,false}` 그대로이고 Recovery/자동은 계속 거부된다(코드 변경 없음). 선택자 구현은 하지 않았다.
- 대신 "무엇이 두 복제본을 가르는지"를 **기기 한 번 실행으로 확정**할 수 있는 읽기 전용 수단을 만들었다: 러너 `--boot-env-export`(기본 꺼짐) + 런처 체크박스 + 비교기 `tools/g7-bootenv-compare.py`.
- 공개 자료로 확인한 것(2026-11-30, WebFetch 요약, 짧은 구절만): Asahi `fw/nvram`은 `boot-volume`("Default boot volume"), `boot-command`(예 `fsboot`), `auto-boot`, `boot-info-payload`를 나열하되 어느 것도 recovery 선택이라 하지 않고 `recovery-boot-mode`는 없다. Asahi `fw/boot`는 boot mode 0~4와 `boot-volume` 형식(`<GPT 타입 UUID>:<GPT 파티션 UUID>:<볼륨 그룹 UUID>`)을 쓰고 "모드 결정 방식"은 쓰지 않으며, LocalPolicy 경로를 `/<볼륨 그룹 UUID>/LocalPolicy/<해시>.img4`로 쓰고 `hrlp`/`ronh`/`rpnh` 필드를 recovery 관련으로 언급하되 어느 것이 부팅 모드를 고른다고는 쓰지 않는다. NyanSatan/Virtual-iBoot-Fun README는 NVRAM이 aux에 있다고 하고 DFU 강제 `-f`(첫 부팅만)를 언급하나 부팅 대상 선택 방식은 쓰지 않는다. `5ky9uy/orchard-ios`는 README에서 "boot-command=recover", "iboot-failure-reason", "0x65"를 **찾지 못했다**(Recovery로 끝나는 업데이트 실패 경고 문단만 있음; 다른 파일은 보지 못함). `git.ajattix.org/.../TECHNICAL.md`는 접근 권한 요청이 응답되지 않아 **읽지 못했다**. 따라서 orchard-ios의 `boot-command=recover` / `iboot-failure-reason=0x65` 주장은 **여전히 미검증**이다.

## 1. 내보내기가 하는 일 [구현][호스트시험]

러너 옵션 `--boot-env-export`(문자·대시만, 기본 꺼짐). `hv_clone_open`이 검사해 연 **O_RDONLY** 설명자(`cl.disk_fd`, `cl.aux_fd`)로만 읽고, 머신·shm·게스트를 만들기 전에 끝난다(`hv_runner_make_config`보다 앞). `--direct`와 함께 쓰면 러너·런처 모두 거부(복제본 전용). 출력은 stdout의 `g7-bootenv:` 줄이며, 이는 런처가 `CREATE_NEW`로 만든 새 실행 로그에 들어간다. 러너 소스는 파일을 만들 수 없으므로(`check-runner-vm-clone-safe.sh`의 "쓰기 경로 없음") 별도 파일을 만들지 않았다 — **그 실행 로그가 내보내기 파일이다**. 비교기는 로그에서 `g7-bootenv:` 줄만 골라 읽는다(한 파일에 여러 번 있으면 마지막, `--index-a/b`로 선택).

구현은 `host/g7_bootenv.h`(헤더 전용, 쓰기·생성·삭제 호출 없음; 소스 검사가 강제), 새 의존성 없음. 출력 줄 종류:

| 줄 | 내용 |
|---|---|
| `run` | ROM 이름·sha256·바이트, `ecid_tag`(ECID의 SHA-256 앞 8바이트 태그, ECID 아님), `ecid_tag_match`, 디스크/aux 크기 |
| `gpt`, `gpt-part` | GPT 헤더 CRC·항목 CRC, 파티션마다 타입 GUID·GUID·이름·LBA 범위·바이트·속성 (섹터 512/4096 자동) |
| `apfs-container` | 컨테이너 UUID, 블록 크기·수, xid, 볼륨 수, 출처(`checkpoint`=가장 최신 체크포인트 슈퍼블록, `block0`) |
| `apfs-volume` | 이름, UUID, 역할 비트(`role=0x..`와 이름), 볼륨 그룹 UUID, fs_flags/features, 파일·디렉터리·스냅샷 수 |
| `apfs-dir` | System/Data/User/VM 역할이 아닌 볼륨(Preboot, Recovery, ISC 등)의 디렉터리 항목 이름·종류·크기(깊이 10, 볼륨당 4000줄; 최상위·`boot/<해시>`·`BaseSystem.dmg`는 한도와 무관하게 출력) |
| `localpolicy` | 이름이 `LocalPolicy`인 모든 디렉터리 안 파일: 이름, 크기, **sha256**(저장된 바이트, 복호화 없음, 1 MiB 초과는 생략), `ecid_bytes_inside`(파일 안에 DER INTEGER로 이 머신의 ECID가 있는가: yes/no, ECID 값은 출력 안 함) |
| `nvram-bank`, `nvram-sect`, `nvram-var` | aux 게스트 오프셋 0x800000~0xC00000 안의 모든 CHRP `nvram` 파티션(로그로 증명된 은행 0xa00000/0xa80000 포함): 세대, Adler-32 일치, 구역별 변수 **이름·디코드 길이·원시 길이·FNV** |
| `nvram-raw` | **system 구역의 원시 바이트**(머리글+사용 부분, 128바이트/줄 16진수, 전체 ≤ 1 MiB) |
| `aux-probe` | aux에 GPT가 없을 때 4 KiB 정렬 NXSB 탐색(64 MiB까지) 결과 |
| `end` | 줄 수, 읽은 바이트(≤512 MiB), 한도 도달 여부, 체크섬 불일치·읽기 실패 수 |

ECID는 어떤 줄에도 출력하지 않는다(시험이 16진·10진 모두 없음을 확인). 한도: B-트리 노드 20000개/걸음, 줄 24000개.

사용(기기): 부팅 시작 대화상자의 "부팅 환경 내보내기" 체크(기본 꺼짐, 기억 안 함) → 복제본 선택 → 시작. 머신 없이 수 초 안에 끝나며 로그에 `ui_runner_vm_clone RESULT: OK, boot environment exported (no machine was started)`와 `g7-bootenv: end ...`가 남는다. (기존 "복제본 쓰기 동의" 체크는 시작 게이트 공통이라 여전히 요구되나, 이 실행은 아무것도 쓰지 않는다.) clone-003과 clone-004 각각 한 번씩 실행해 로그를 내보낸 뒤:
`python3 -I tools/g7-bootenv-compare.py <003 로그> <004 로그> [--rp0 <003 부팅 로그 또는 rp0=file:///... 문자열>]`

## 2. 비교기가 출력하는 것 [구현][호스트시험]

태그별 차이: `ROM`, `ECID`, `GPT`, `APFS-CONTAINER`, `APFS-VOLUME`, `BOOT-VOLUME-UUID`(Preboot 최상위 디렉터리 대 볼륨 그룹 UUID, NVRAM `boot-volume`을 원시 바이트에서 복원해 GPT 파티션·그룹 UUID와 대조), `NSIH`(`/<UUID>/boot/<해시>` 디렉터리), `BASESYSTEM`(`*BaseSystem.dmg` 경로·크기), `RP0`(부팅 로그의 `rp0=file://` 경로가 목록에 정확히 있는지, 같은 UUID 아래 다른 해시 디렉터리), `LOCALPOLICY`(이름·크기·sha256·ECID 포함 여부), `NVRAM-VARS`(이름 집합, 활성 은행=Adler 일치 중 최고 세대), `NVRAM-VALUES`(같은 이름의 길이·FNV·디코드 값; 감시 변수 `auto-boot, boot-volume, boot-command, one-time-boot-command, boot-args, update-volume, upgrade-boot-volume, recovery-boot-mode, base-system-path, root-live-fs, boot-image`), `NVRAM-RAW`(바이트 차이 수·첫 위치). `--fail-on-diff`는 차이가 있으면 종료 코드 1.

## 3. 선택자를 정하는 필드 (분석; 가설이며 결과가 아님)

내보내기는 "iBoot이 무엇을 읽는가"를 말하지 못한다. 두 복제본의 **차이**가 후보를 좁힌다. 003(rp0 있음)과 004(rp0 없음, 원장 113)에 대해:

| 비교기 결과 | 뜻하는 가설 | 다음 단계 |
|---|---|---|
| `NVRAM-VARS` 또는 `NVRAM-VALUES`에서 003에만 있거나 값이 다른 변수(특히 `boot-volume`·`boot-command`·`update-volume`·`base-system-path`·`root-live-fs`·`boot-image`, 그리고 원장 135 I의 `boop-storage-non…`의 전체 이름) | NVRAM 변수가 선택자 후보. 003 쪽 이름·값이 후보 | 값은 `nvram-raw`에서 읽는다. 새 복제본의 **복사본**에서 한 변수만 바꾸는 시험(`g7-nvram-edit.py --plan` 먼저)을 사용자 판단으로 |
| `BOOT-VOLUME-UUID`: 003의 `boot-volume`이 Recovery 파티션·다른 그룹을 가리킴 | `boot-volume`이 대상 볼륨을 고른다(Asahi 문서의 형식과 일치할 때만) | 위와 같음 |
| NVRAM 이름·값이 같고 `NSIH`/`BASESYSTEM`/`RP0`만 다름 | NVRAM이 아니라 볼륨 내용(Preboot의 BaseSystem 제공 여부)이 갈림 | 선택자 구현 불가, 복원/설치 절차 쪽 문제로 재분류 |
| `LOCALPOLICY` 이름·sha256 다름 (NVRAM은 같음) | LocalPolicy/boot policy가 후보. `ecid_bytes_inside=no`인 쪽은 이 머신 ECID용이 아님 | 정책은 SEP 서명이라 호스트가 쓸 수 없음 → 선택자 불가로 분류 |
| 모든 태그에서 차이 없음 | 이 내보내기가 읽는 범위 밖(aux의 비-CHRP 영역, 런타임 상태) | 추측하지 않고 그렇게 보고 |
| 두 `end` 줄에 `bad_checksums>0`, `gpt ... BAD`, `adler=MISMATCH`, `status=unresolved` | 파서 가정(형식)이 이 게스트와 다름 | 파서를 고치기 전에는 어떤 결론도 금지 |

이 중 어느 것도 현재 증거로는 확정되지 않았으므로 Recovery/자동은 기본 거부 그대로다. `--boot-mode recovery`는 러너에서도 여전히 거부된다.

## 4. 시험 [호스트시험] 및 증명하지 못하는 것

- `tools/g7-bootenv-fixture.py`가 합성 이미지를 만든다: GPT(512 B 섹터) + APFS 컨테이너 3개(ISC형: LocalPolicy 파일 / 메인: System·Data·Preboot(색인 노드 + 잎 노드 2개) / Recovery) + aux(CHRP 은행 2개, 세대 0x11/0x10, Adler 계산, 이스케이프 값) 와 변형 B(BaseSystem 없음·다른 nsih·다른 LocalPolicy·다른 NVRAM 변수·aux 안 컨테이너). CHRP 머리글 체크섬 규칙은 생성 시 실제 로그 바이트(`70 38 00 20 'system'`, `5a 82 02 00 'nvram'`)로 확인한다.
- `tools/g7-bootenv-test.sh <새 작업 폴더>`: ① 픽스처 생성 ② `tests/test_g7_bootenv.c` 빌드(ASAN/UBSAN 가능하면 사용) ③ 실행: 내보내기 A/B, 입력 파일 sha256·mtime 불변, ECID 값 미출력, 줄 종류·개수, 0 채움/8바이트/없는 ROM 입력, **손상 복사본 60개**(GPT·APFS 블록·NVRAM에 무작위 바이트)에서 충돌·무한 반복 없음 ④ Python이 `expected.json`(hashlib/zlib으로 계산)과 내보내기 값을 대조(ROM sha256, GPT, 컨테이너·볼륨 UUID·역할·그룹, BaseSystem 유무·크기, LocalPolicy sha256·ECID 플래그, NVRAM 세대·Adler·은행 sha256·변수 이름·system 구역 sha256·원시 바이트 왕복·boot-volume 복원) ⑤ 비교기 A 대 B가 심은 차이(NSIH, BASESYSTEM, RP0, LOCALPOLICY, NVRAM, aux 컨테이너)만 보고하고 A 대 A는 차이 0, `--fail-on-diff` 종료 코드.
- **증명하지 못하는 것**: 파서와 생성기가 같은 사람의 기억에 의존한 같은 형식 이해를 공유한다(APFS Fletcher-64, B-트리 노드 배치, `j_inode_val`/dstream xfield, `apfs_superblock` 오프셋, 역할 비트, GPT는 공개 명세 기억). 시험 통과는 "C 코드가 이 생성기가 쓴 것을 읽는다"이지 "실제 macOS 이미지를 읽는다"가 아니다. 실제 이미지에서 `bad_checksums`, `status=unresolved`, `truncated=yes`가 나오면 가정이 틀린 것이다. 미지원: 비연속 체크포인트 디스크립터 영역(block0 사용), 스냅샷, 봉인 볼륨 무결성 메타, decmpfs 압축·인라인 xattr 파일, 암호화 파일 내용(저장된 바이트를 해시하고 `crypto=nonzero` 표시), 대형 Data 볼륨 순회(역할로 건너뜀). ISC 타입 GUID는 이름을 붙이지 않는다(기억 불확실). Recovery 파티션 타입 GUID 이름 표시는 [I].
- 러너 자체(`ui_runner_vm_clone`)는 이 x86 호스트에서 링크할 수 없다(arm64 엔진). `-Wall -Wextra` 구문·경고 검사와 소스 규칙 검사만 했다. 안드로이드 실행 화면(UI)은 컴파일하지 못했다(SDK 없음; CI가 한다).

## 5. 정직한 상태표

| 항목 | 상태 |
|---|---|
| `--boot-env-export` 러너 분기, `host/g7_bootenv.h` | 구현, 호스트 시험(합성), 기기 미검증, 러너 링크 미검증 |
| 런처 체크박스 + `G7CloneBoot.bootEnvExport` (복제본 전용, 명령줄 1회) | 구현, JVM 시험(`G7CloneBootTest`: 기본 꺼짐, 켜면 1회, 로그 표기, 직접 부팅 거부), 앱 컴파일은 CI |
| 비교기, 픽스처 생성기, 시험 스크립트 | 구현, 호스트 시험 |
| Recovery/자동 선택자 | **미구현·거부 유지**(증거 없음) |
| orchard-ios의 `boot-command=recover`, `0x65` | 미검증(README에서 찾지 못함, 다른 파일·TECHNICAL.md는 못 읽음) |

## 6. 추가: LocalPolicy 필드 해독과 Data 볼륨 표적 진단 (read-only, 같은 `--boot-env-export` 실행에 자동 포함)

Why: the clone-006 run showed NVRAM `boot-args="-v serial=3"` but a kernel command line of `-v` only. Apple's LocalPolicy documentation says, in paraphrase, that when `sip3` is present and true iBoot stops applying its built-in allow list to the `boot-args` variable. So the question "does this policy carry sip3, and what else" and the question "does the Data volume hold a macOS-side log that says how far the guest got" can both be answered by ONE export run. No new UI option: the existing export checkbox prints the new lines. Nothing is written, decrypted or mounted; only `pread()` on the descriptors that were opened `O_RDONLY`.

### 6.1 `localpolicy-fields` (decoded on the device)

One line per file in every `LocalPolicy` directory found (the normal-boot policy and each `*.recovery.*` policy), right after that file's existing `localpolicy ...` line:

`localpolicy-fields part=<disk/aux tag> vol=<n> idx=<n> file=normal|recovery|index size=<bytes> parse=ok|fail(<reason>) sip0=.. sip1=.. sip2=.. sip3=true|false|absent smb0=..smb4=.. lobo=.. hrlp=.. coih=present|absent auxi=.. auxp=.. auxr=.. auxu=present|absent keys=<comma list of 4CC names>`

- `file=normal` is a `.img4` whose name has no `.recovery.`; `file=recovery` has it; `file=index` is anything else. `idx` is the order inside the directory (two recovery files differ by `size`).
- Values are printed only for `sip0..sip3`, `smb0..smb4`, `lobo`, `hrlp` (booleans as `true/false`, integers as decimal below 10 and `0x..` above; `sip3`/`smb*` given as the integer 0/1 are shown as `false/true`). `coih` and `aux*` are presence only. `keys=` lists every 4CC property name that was seen (names only, at most 64, then `,...`). Raw bytes, ECID, vuid and digest values are never printed.
- Decoder: bounded DER walk (depth <= 12, at most 20000 elements, every length checked against its parent, no allocation beyond the file, files > 1 MiB are not read). Accepts a bare IM4M, IMG4, or IM4P + IM4M; a property is a private-class element whose tag number is the 4CC (or a SEQUENCE of an IA5String 4CC and a value); an OCTET STRING that holds exactly one SEQUENCE is looked into. `parse=fail(reason)` reasons: `empty`, `not-der`, `truncated`, `length-overflow`, `indefinite-length`, `depth`, `too-many-elements`, `bad-tag`, `no-image4-magic`, `encrypted`, `unreadable`. Whatever was found before the failure is still printed.
- Limits: the tag encoding is from memory of the public Image4 format and is verified only against synthetic DER built by the test, not against a real LocalPolicy of this guest. A `fail(...)` on the device therefore means "the decoder's picture of the format is wrong or the file is damaged", not "sip3 is off". `sip3=absent` with `parse=ok` is the meaningful negative.

### 6.2 `data-diag-*` (Data volume, role 0x40, targeted lookup only)

The Data volume used to be skipped (`listed=no(...)`); it now prints `listed=no(data-role-targeted-diag-only)` and a targeted run. It is NOT enumerated: its file-system index is built like for other volumes, then fixed paths are resolved by directory-record lookup from the root:

| Group | Paths |
|---|---|
| listed (depth 2) | `/Library/Logs/DiagnosticReports`, `/private/var/log` |
| names + sizes + counts (depth 3) | `/private/var/db/diagnostics` (+ `data-diag-count ... tracev3_files= tracev3_size=`) |
| counts and total size only | `/private/var/db/uuidtext` |
| listed (depth 1) | `/Library/Logs` |
| existence + size + mtime/ctime | `/private/var/db/.AppleSetupDone`, `.RunLanguageChooserToo`, `.SetupRegComplete`, `/private/var/log/DiagnosticMessages`, `/private/var/db/ConfigurationProfiles` (existence only) |

Line formats (every line starts with `g7-bootenv: `):

- `data-diag-begin part= vol= name= fs_flags= volume_unencrypted_flag=yes|no(...) volume_xid= container_xid= xid_match= snapshots= cksum= mode=targeted-paths-only read_only=yes`
- `data-diag-limit part= vol= reason=...` for every reason the tree could not be fully used (superblock/node checksum bad, container xid mismatch, read failures, index truncated, I/O budget, empty tree, volume omap or fs root unresolved). The run continues; the rest of the export is never aborted. If the tree cannot be walked at all the Data section ends with `data-diag-end ... status=not-walked`.
- `data-diag-path path="..." status=missing` or `status=present kind=d|f|l size= mtime_ns= ctime_ns= mode=0..`
- `data-diag-count path="..." files= dirs= total_size= tracev3_files= tracev3_size= counted_all=yes|no(cut)`
- `data-diag-file path="..." kind=f|d|l size= uncompressed= mtime_ns= ctime_ns= mode=0.. crypto=zero|nonzero|n/a decmpfs=<type or 0> read=ok|skipped(<reason>) pclass=<protection class>[ stored_sha256_64k=<hex>]`
  - `read=` reasons: `encrypted`, `decmpfs_type=N` (no decompressor in this exporter: nothing is decoded), `not-selected`, `binary-asl`, `binary`, `no-extents`, `text-budget`, `read-failed`, `no-inode`, `directory`, `symlink`.
  - For a file with a non-zero crypto id only the sha256 of the first 64 KiB of the STORED (still encrypted) bytes is printed (at most for the selected files plus 300 others); nothing is decrypted.
- `data-diag-text` / `data-diag-textsum`: lossless text of selected files; format, escaping and verification in section 7 (this replaces the earlier 400-character cut with `.` for non-printable bytes).
- `data-diag-summary files_seen= encrypted= plain= text_lines= bytes_read= textsum_files= full_hash_bytes=` (`files_seen` counts the regular-file lines that were printed; `plain` = crypto id 0 with extents).
- `data-diag-end lines= cap_hit=yes|no dropped_lines= per_path_cap= per_path_cap_hits= entries_collected= entries_dropped= line_budget= priority_reserve= text_lines= text_cap_hit= text_bytes= text_budget= text_budget_hit= per_file_text_cap=`

Selection and priority: highlighted names (case-insensitive substring: WindowServer, Setup Assistant / SetupAssistant, loginwindow, watchdog, JetsamEvent, panic, kernel, `.ips`, `.crash`, `.diag`, `.spin`, `.hang`, `.stackshot`) are printed FIRST, in that keyword order, from a separate priority reserve (so the line cap never drops them), and are read as text. Plain-text logs directly under `/private/var/log` (`*.log`, `*.log.N`; `*.asl` is size only) are read after them. Budgets: `G7BE_DATA_LINES` 3000 lines (+1500 priority reserve), 700 ordinary entry lines per listed path (so one 5000-entry directory cannot starve the others), 12000 text lines, 192 KiB per file, 2 MiB of text in all. These are separate from `G7BE_DIR_LINES` and the shared 24000-line cap, which the Data lines do not consume (the `end` line adds them to its `lines=`).

Read-only guarantee: the new code only calls `g7be_file_range()` (a `pread()` on the existing `O_RDONLY` descriptors) and `fputs`/`vfprintf` to the output stream. `tools/check-g7exec-launcher-source.sh` greps the whole header for write/create/delete/network calls and for any `open()` that is not `O_RDONLY`, and checks that the Data volume is never enumerated from its root; the host test repeats the write-call scan over the header.

### 6.3 What the Data-volume lines can and cannot prove

- Can: whether `.AppleSetupDone` / `.SetupRegComplete` exist (the guest reached the end of Setup Assistant or not), their times, whether `DiagnosticReports`, `/private/var/log`, `diagnostics` hold anything and how new it is, and, ONLY for files whose extents have crypto id 0, their text.
- Cannot: whether this guest's Data volume is encrypted is UNKNOWN until the run. Apple silicon normally encrypts file data per file, so `crypto=nonzero` for most files is the likely result; then only names, sizes, times and stored-byte hashes appear and no log text. `volume_unencrypted_flag=yes` (bit 0 of `fs_flags`) would be the first sign of the better case. The crypto-id reading (0 = not encrypted) is from memory of the APFS reference and is not checked against a real image; metadata (names, sizes, times) is not encrypted and is shown either way.
- Cannot: a missing path is only "missing" when `data-diag-limit` shows no `index-truncated` / checksum / read problem. Logs of the latest boot may not be flushed to the disk yet when the clone is exported; an old export says nothing about a boot that was killed. The unified log (`tracev3`) is binary and is not decoded, only counted.
- Verified: host test on synthetic data only (hand-built index plus a file-backed device); nothing of this was run on a device.

### 6.4 Export-only runs never touch the NVRAM

When the export checkbox is on, the start behaves as an export-only run whatever the boot-mode choices say: the dialog's choice is forced to "NVRAM as it is" (no backup, no Recovery edit, no clear), the opt-in pre-seed marker is left alone, and a usb mode that edits the NVRAM (E) is reduced to 0 for that run. `G7CloneBootTest` checks each boot-mode value (normal starts once with the export flag; Recovery and auto are refused before anything runs) and each dialog choice. The runner leaves before it creates a machine, so its own NVRAM pre-seed code is not reached either.

## 7. Lossless Data-volume text extraction and its reassembly [구현][호스트시험]

Why: a real run cut every extracted line to 400 characters and replaced non-printable bytes by `.`. Three macOS crash reports (`WindowServer-*.ips`, 40-45 KB, JSON whose `"threads"` array is ONE very long line) therefore lost their call-stack frames, and what was left could not be checked. The text lines are now lossless and every file carries an integrity line. Same export, same checkbox, same read-only descriptors (`pread()` only); no new option.

### 7.1 Text lines

For files read as text (highlighted names and `/private/var/log/*.log`), every source line (also an empty one) becomes one or more output lines:

- one part (source line <= 360 bytes): `g7-bootenv: data-diag-text file=<short> n=<line> :: <escaped line>` (head lines `n=<line>`, tail lines `n=t<line>`; same layout as before);
- longer: `g7-bootenv: data-diag-text file=<short> n=<line> part=<i>/<N> :: <escaped chunk>`, each chunk at most 360 RAW bytes (`N = ceil(bytes/360)`), all parts of a source line are written together and a line is written whole or not at all.
- `<short>` is the quoted basename (`"` and `\` escaped, other bytes outside 0x20..0x7e as `\xNN`).

Escape (reversible, byte level): `\` for byte 0x5C; `\xHH` (lowercase hex) for every byte below 0x20 (TAB and CR included) and from 0x7F up; every other byte stands for itself. The `\n` of the source is the line structure itself (a line never contains it). One more byte is escaped so that no content line can ever be taken for a log line of the exporter: the `:` that follows the text `g7-bootenv` is written `\x3a` (also when the text is split across two parts). Content always follows the ` :: ` marker, so a text line can neither start a `g7-bootenv:` line nor contain `g7-bootenv: `. An escaped chunk is at most 4 x 360 = 1440 characters.

Behaviour change against the earlier format: a line of printable ASCII up to 360 bytes is byte-identical to before; a TAB was a space and is now `\x09`; CR was dropped and is now `\x0d`; other non-printable or >= 0x7F bytes were `.` and are now `\xHH`; `g7-bootenv:` in a log line was written `g7-bootenv;` and is now `g7-bootenv\x3a`; empty lines were skipped and now are lines (`n=<k> :: ` with nothing after the marker); lines over 360 bytes were cut at 400 characters and are now split.

Files larger than the per-file cap (192 KiB) still show head (96 KiB) + a marker line `n=- :: [<omitted> stored bytes not shown (head .. + tail .. of ..)]` + tail (96 KiB, from the first line start inside the tail, `n=t..`). The head's last line may end in the middle of a source line.

### 7.2 Integrity line after each extracted file

`g7-bootenv: data-diag-textsum file=<short> path=<quoted full path> size=<bytes of the file> bytes_emitted=<source bytes covered by the emitted parts, line breaks included> lines=<source lines emitted> complete=yes|no(head+tail)|no(head)|no(budget) sha256=<hex> parts_total=<output text lines of this file, markers excluded> final_newline=yes|no|n/a`

- `sha256` is over ALL stored bytes of the file read from the volume (no decryption, no decompression), also when only head+tail are shown. A complete file is hashed from the bytes already read; a larger one is read once more piece by piece (64 KiB buffer). Those reads count in `bytes_read` and in the shared 512 MiB read budget; the summary line prints `full_hash_bytes=`. Bounds: a file over 32 MiB, or more than 128 MiB of such hashing in one run, prints `sha256=skipped(file-larger-than-33554432)` / `skipped(hash-budget-134217728)`; a read failure prints `sha256=unavailable(read-failed)`. The reassembly tool then reports UNVERIFIED instead of PASS.
- `complete=yes`: the whole file was shown, `bytes_emitted == size`, and `final_newline` says whether the last line ended with LF (so the file is `join(lines, LF)` plus a final LF when `yes`). `no(head+tail)`: file over 192 KiB. `no(head)`: same, the tail could not be read. `no(budget)`: the 2 MiB text-byte budget or the 12000 text-line budget stopped the file (whole source lines only; a later file can have `lines=0 bytes_emitted=0`). `final_newline=n/a` whenever `complete` is not `yes`.
- The text-line budget (12000 lines, 192 KiB per file, 2 MiB in all) is unchanged; every output part counts as a line. A pathological single 10 MB line is bounded by the same caps (96 KiB of head = 274 parts, nothing from the tail because it holds no line start). The textsum line itself is never dropped (counted in `text_lines`, listed in `textsum_files=` of the summary line).
- No textsum for files that were not read as text: encrypted, decmpfs, `.asl`, binary, not selected, read failed, empty (size 0), or skipped for the text budget (`read=skipped(...)`).

### 7.3 Reassembly and verification

`python3 -I tools/g7-diag-reassemble.py <cboot log> <out dir>` (the out folder must be empty or new; nothing is overwritten). It reads the `data-diag-text` / `data-diag-textsum` lines of the log (other log text is ignored; a prefix before `g7-bootenv:` is tolerated), un-escapes, joins the parts of each line, joins lines with LF, and writes each complete file under a safe name derived from the short name (a name with a path separator, empty or dot name is replaced by `rejected-name-N` with a note; a repeated name gets `.2`, `.3`). Per file it prints:

- `PASS`: size, line count, part count, byte count and sha256 all equal the textsum;
- `FAIL`: anything disagrees, a part or line is missing, a part appears twice, an escape is invalid, or the log ends before the textsum;
- `UNVERIFIED`: complete, but the sha256 was not computed on the device;
- `INCOMPLETE`: `complete=no(...)`: the recovered head/tail is written as `<name>.partial-head` / `<name>.partial-tail`, the tool says it cannot be verified as the whole file and prints the sha256 of the whole file for comparison with a copy.

For `*.ips` files (complete, or the recovered head) it prints the faulting thread's frames when the JSON parses: line 1 is the small JSON header, the rest is one JSON object; the thread with `"triggered": true` (else `faultingThread`, else the first) with, per frame, index, image name (`usedImages[imageIndex]`), `imageOffset`, `symbol+symbolLocation`; missing keys are tolerated. A report that was only partly shown does not parse and the tool says so. Exit code 0 = no FAIL, 1 = a FAIL, 2 = usage / nothing found. The tool only reads the log as bytes and with regular expressions: nothing from it is executed, imported or used as a path.

### 7.4 Verification status and limits

- [호스트시험] `tools/g7-bootenv-test.sh <empty scratch dir>`: the C exporter on synthetic Data-volume fixtures (40 KB single-line JSON-like file with bytes > 0x7F, backslash, CR and TAB; lines of exactly 359/360/361/720/721/1080 bytes and an empty line; a 300 KiB file (head+tail); a 10 MB single line; no trailing newline; empty lines; text that imitates `g7-bootenv:` and a textsum; the 2 MiB and 12000-line budgets). The exported log is reassembled by the Python tool and compared byte for byte with the fixture files, and the sha256 of every textsum is compared with `hashlib` / the one-shot C hash. The Python tool has its own unit test (`tests/test_g7_diag_reassemble.py`, synthetic log text, damaged logs).
- [기기] not run on a device. Unknown until a run: whether the real `.ips` files are readable here (a `crypto=nonzero` file is still only hashed over its first 64 KiB, never shown), and whether the `.ips` text matches the layout assumed by the frame printer (written from memory of the format).
- Not covered: files over 192 KiB are only partly shown (head+tail); decmpfs-compressed files are not decoded; the hash is over stored bytes, which equals the file content only for uncompressed, unencrypted files.

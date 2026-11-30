# 부팅 구간·JIT·RAM/Swap·입력·기기 호환 (Agent I, 2026-11-30; 기존 로그 분석 + 호스트 시험, 기기 검증 아님)

도구: `tools/g7-boot-timeline.py`(부팅 구간·JIT·메모리, 결과 `docs/research/g7-boot-timeline.tsv` 34런), `tools/gpu_exec_verdict.py`(실행 판정, 결과 `docs/research/gpu-exec-verdicts.tsv`).
재현: `python3 -I tools/g7-boot-timeline.py --census docs/research/gpu-census-runs.tsv --tsv out.tsv <로그 폴더>`.

## 1. 부팅 구간 (한 런 = cboot 로그 1개, GPU ON 런만)
- 해상도 한계: `g7-gpu:` 창이 10 s(후반 5~10 s) 단위라 첫 MMIO는 모든 런에서 "10 s 이내"(하한 불명). 첫 swap은 `g7-pvg-swap t=+ms`로 ms 정밀. 첫 exec(exec43_45>0)는 창 끝 시각(상한).
- Uber 첫 draw 시각은 census의 `uber_draw_first_ms`(draw-diag 시작 기준 = 머신 생성 근처로 [추정]).
| GPU / 드라이버 | 런 수 | 첫 swap(s) | 첫 exec 창(s) | Uber 첫 draw(s) | flush/180 s |
|---|---|---|---|---|---|
| Adreno 840(S26급), system / turnip-a8xx | 16 | 13.0~41.9 (대부분 13~20) | 20~55 | 0.5~136.9 | 4~8 |
| Adreno 730(S8급), system·turnip | 12 | 58.6~116.0 | 50~120 | 34.4(turnip 1건), 0.8, 67.7 | 3~8 |
| 칩 id 0x7030002 ("Turnip 725") | 3 | 57.8~69.7 | 30~70 | 25.1, 32.0 | 6~8 |
- 이전 APK 대비: 같은 기기·같은 드라이버 안에서 APK(henge sha) 순서에 따른 단조 추세는 없다. 840: 55ab9defc 13.1 → 7ca5d83da 14.2 s 사이를 오가며 13~42 s, 730: 00fcd762d 58.7 / aab87f454 61~73 / eb2074900 65 / 09342f59c 94.5 / cc8cde5ad 116. 즉 "이전 APK보다 느려졌다/빨라졌다"를 이 표로 주장할 수 없다.
- 통제 불가 요인(로그에 기록 안 됨 또는 런마다 다름): 기기·SoC 열/배터리 상태, 클론(001/003/004), 드라이버(system/turnip/a8xx), GPU ON/OFF·write-back·pipe_async·spv_ssa 옵션, 런 길이(177~898 s), 게스트 상태(복제본이 이미 부팅됐던 횟수), 백그라운드 앱. 730 런의 `g7-vkdev` 모델과 export 기기 모델의 연결이 있는 것은 SM-S948N(Adreno 840) 9건뿐.
- 큰 차이는 기기 계열 간(840 대 730/725 ≈ 4~5배)이지 APK 간이 아니다.

## 2. JIT (256 MB 유지)
- 31런 모두 flush 원인 = 코드 영역 가득 참(`req_region` = flushes), `req_table`/`req_emitfail`/`emit_fail` = 0. flush는 180 s당 3~8회(첫 flush는 대부분 10 s 이내), 장기 런(~900 s)은 8회. flush마다 dropped_blocks ≈ 0.88 M(총 2.6~7.1 M).
- 재번역 비용: `first_s`(첫 번역) 0.7~3.9 s, `retrans_s` 0.7~5.1 s. 180 s 런에서 번역 총 시간은 수 초 수준(`stats`의 "translated … 4% of time"와 일치). [I] JIT 재번역이 부팅 병목의 주원인이라는 근거는 이 로그에 없다. 영역 사용량이 flush 직전에도 256 MB 미만으로 찍히는 이유(`used_mb` 147~183)는 미확인(표 항목 정의 확인 필요).
- 병목 후보로 남는 것: 부분 퇴출 없는 전체 flush 후 재번역(영향은 위 수치로 작음), 대신 `slow mem`/MMIO 경로와 vCPU idle 비율(`wfi`)은 이 분석 범위 밖.

## 3. RAM / Swap
- 로그의 `g7-mem`: rss(peak 2.2~4.7 GiB, 게스트 RAM 2 GiB 설정), swap, available, swapfree. `g7-diag`의 pswpin/pswpout/PSI는 **전 런에서 `?`** (수집 안 됨 = 없음). 메이저 폴트는 `g7-jit majflt`로만: 840 11만~70만, 730 17만~62만, 0x7030002 기기 7.1만~7.3만.
- 840(S26급): swap 최대 0.7~2.1 GiB, available 최저 0.9~1.7 GiB. 730(S8급): swap 0.2~1.3 GiB, available 1.0~1.4 GiB. 0x7030002 기기: swap 0, available 4.0~4.7 GiB(RAM 여유가 큼).
- 판단: 840·730 기기는 부팅 중 swap 사용과 available 1 GiB대로 메모리 압박이 있다(RSS 피크 > 게스트 RAM). 그러나 0x7030002 기기는 swap 0·여유 4 GiB인데도 첫 swap이 57~70 s로 730과 같아, 부팅 시간 차이를 swap으로 설명할 수 없다(CPU 속도·기기 차이가 더 큰 후보 [I]). swap이 느림의 원인이라고 말할 근거 부족: PSI/pswpin이 없어 stall 시간을 못 잼.
- 후속: `g7-diag`가 `?`인 이유(권한/파일 접근 SELinux 가능성)를 코드에서 확인하면 stall 측정 가능 — 이번엔 미조사.

## 4. 입력 (과제 #22)
- 코드 경로 재추적: Android 키 → hv_xhci_key_linux → hv_xhci_key → 보고서 큐 → hv_xhci_poll/run_ep_in(게스트가 올린 전송 TRB에 8바이트 기록 + 전송 이벤트). 게스트 소비의 가장 강한 호스트측 증거는 "게스트가 이벤트 링 ERDP를 갱신했다"(xHCI 드라이버가 완료 이벤트를 읽음)이다.
- 추가한 카운터(`devices/xhci.h/.c`): key_events, reports_queued, in_doorbells(IN 엔드포인트 도어벨), starved_polls(게스트가 TRB를 안 올려 보고서가 남은 횟수), kbd_events(IN 전송 이벤트), erdp_writes, erdp_at_first_kbd. `hv_xhci_input_status()`가 한 줄 `xhci-input: … guest_consumed=yes|no|no_buffer`를 만들고, 런너(`ui_runner_vm_clone.c`)의 `INJECT:` 로그 직후마다 출력한다(NDK 불필요한 호스트 파일이며 `-fsyntax-only` 통과, 링크 빌드는 안 함).
- 판정 의미: yes = 첫 키 보고서 완료 이벤트 뒤에 게스트가 ERDP를 썼다(이벤트 읽음). no = 보고서는 버퍼에 들어갔으나 이후 읽음 미확인. no_buffer = 게스트가 버퍼를 안 올림. **어느 값도 응용 프로그램이 키에 반응했음을 증명하지 않는다.**
- 호스트 시험: `tests/test_xhci_keys.c` 21 → 27건(ASan+UBSan 포함 통과): 버퍼 없음→starved/no_buffer, 도어벨 계수, ERDP 쓰기 전 `no`, 후 `yes`, 키 이전 ERDP 쓰기는 불산입, 작은 버퍼 안전 절단. `tests/test_virtio_input_events.c`(마우스) 8건 및 `tools/g7-input-test.sh` 통과. 마우스는 virtio-input이며 delivered/pending/dropped/short_writes 카운터가 이미 INJECT 줄에 나온다(소비 확인 카운터는 virtio에 ERDP 같은 신호가 없어 불가).

## 5. S8/Y700 (과제 #21): lagfx `docs/g7-adreno7xx-compat.md` §6, 앱 `G7GpuIdentity`
- 칩 id 증거와 도구는 위 문서 참조. 요약: "Turnip 725" 로그는 device=0x7030002, S8급 730 로그는 0x7030001. Y700이 725인지 730인지는 어느 기기의 로그인지 기록이 없어 **여전히 미확인**; 새 export-info.txt에 chip id·마케팅 이름·API·확장 목록이 한 번에 남는다.

## 6. 실행 판정 (검토자 지시: 최종 실패 세분화)
- `tools/gpu_exec_verdict.py`: 정상 성공 / 지연 성공 / 완료 미확인 / hard timeout / DEVICE_LOST / FAILED_OTHER / 출력 오류(휴리스틱) / NO_GPU_EXEC. `exec not finished` 한 줄만으로 최종 실패로 분류하지 않는다. 지연 성공은 이후 g7-gpu-run·g7-gpu-sync 표본이 drain(submit_pending=0, cq_pending=0, submit_failed 불변)을 보일 때만.
- **seq↔fence 연결은 로그에 없어 불가**: `g7-gpu-pending: seq=` 줄은 실패/정체한 exec에서만 출력되고, 나중에 완료됐다는 기록이 없다. 결과에 `link="none…"`을 명시. 에피소드는 pipe_ref(Uber 포함 여부)까지만 연결.
- 핵심 지표: `exec_completion_pct` = (submits − submit_pending) / (submits + submit_failed), 마지막 g7-gpu-run 기준(생성 성공이 아닌 실행 완료율). 로그 32개: 정상 성공 10, 출력 오류(<1% 비검정, 휴리스틱) 6, 완료 미확인 3(1795881659672, 1795927374590, 1795954472565=clone-004), HARD_TIMEOUT 1(1795951220809), DEVICE_LOST 10, NO_GPU_EXEC 2. Uber exec이 에피소드에 든 7런은 DEVICE_LOST 5·HARD_TIMEOUT 1·완료 미확인 1.
- 핵심 20개 연결: #1 UberShader=uber_verdict, #3 FB fetch=episodes[].fetch_refs, #13 PVG 검은 화면=OUTPUT_ERROR(휴리스틱), #16 Lock·Fence=episode_counts, #19 실행 안정성=exec_completion_pct·completed_before_first_fault(첫 오류 직전 g7-gpu-run 표본까지의 하한).

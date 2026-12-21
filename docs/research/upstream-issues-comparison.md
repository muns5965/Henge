# 업스트림(Leviidev/Henge, iOS) 공개 이슈와 우리 Android 증상 비교

작성: 2026-12-21, 브랜치 agentAL. 읽기 전용 조사 문서이며 소스·동작은 바꾸지 않았다. 구현·CI·APK·기기 시험은 하지 않았다.

## 0. 표기와 방법

- [확인] 이슈·PR 페이지 본문 또는 이 저장소의 소스·커밋을 직접 읽었다.
- [추정] 읽은 사실에서 이끌어낸 해석이다. 증거가 아니다.
- [미확인] 읽지 못했거나 확인할 수단이 없다.
- 이슈 페이지는 WebFetch(작은 모델의 요약 응답)로 읽었다. 문장은 요약이고 원문 인용이 아니다. 일부 응답에는 "stored copy"(저장된 사본, 읽은 시각이 표시됨)라는 표시가 붙어 있어, 그 시각 이후의 댓글은 못 봤을 수 있다. 따라서 "댓글 없음"은 "저장 시점까지 없음"이다.
- 업스트림 소스 코드는 웹에서 읽지 않았다(다른 프로젝트 소스 열람 금지). 업스트림 소스는 이 저장소 clone에 들어 있는 업스트림 커밋(`git show`)만 읽었다.
- 이 clone이 가진 업스트림 커밋은 2026-11-10 전후까지다. 아래 이슈 중 다수(#164는 11-13, #194는 11-15, #255는 그 이후)는 clone 이후에 열렸으므로, 그 사이에 업스트림이 무엇을 바꿨는지는 [미확인]이다.
- 용어: "우리 증상"은 호출자가 준 사실과 `docs/research/hello-freeze-log-analysis.md`·`redefine-timeout-source-audit.md`에서 읽은 것이다.

## 1. 우리 증상 (비교 기준)

- [확인] macOS 게스트가 Hello, Get Started, Language까지 도달한 뒤 검은 화면이 된다. 본 런 기준 draw 853건, Hello 화면은 실제로 그려졌다.
- [확인] task 2 REDEFINE(op 0x38) 약 30 s 뒤부터 게스트가 GPU 명령을 보내지 않는다. 11개 런에서 공백은 30,137~30,277 ms였다(`redefine-timeout-source-audit.md`). 약 100 s 공백이 뒤따르고 이후 teardown된다는 점은 호출자가 준 사실이며 이 문서에서 다시 확인하지 않았다.
- [확인] 공백이 끝난 뒤 게스트가 처음 내는 프레임은 (0,0,0,0) CLEAR와 전체 크기 사각형 하나, 커서 크기 이미지로 이루어진 검은 프레임이다(`hello-freeze-log-analysis.md` 2절).
- [확인] 우리 쪽 디스플레이 이벤트(VBL) 실험을 켠 런은 꺼진 런보다 나빴다. 호출자가 준 사실로는 VBL 켬에서 638 s 동안 swap 0건이다. 같은 APK의 꺼짐/켬 비교에서 cq_ok는 10 s에 4 대 4, 20 s에 88 대 6으로 10~20 s 구간에서 갈렸다(같은 문서 3절).

## 2. 이슈별 비교표

읽기 결과 요약: #44, #164, #194, #120은 읽었다. #255, #158, #43은 속도 제한으로 본문을 못 읽었다(제목만 검색 결과에서 확인). 추가로 #70과 PR #94를 읽었다.

| 이슈 | 확인한 것 | 모르는 것 | 우리와의 유사성 | 후속 |
|---|---|---|---|---|
| #44 | [확인] 제목 "iPad13,16 (iPad Air 5, iPadOS 17.0): Apple logo during boot, then black screen — 0 draws, guest Metal library rejected". 작성 Lannister0902, 2026-11-08, 열림, 라벨 없음. Henge 0.2.0(100), 커밋 f9c12c9, TrollStore+JIT, 게스트 macOS 15.6.1 4096 MB. 애플 로고 이후 검정, 15분 대기해도 그대로. 소리 재생, 포인터 보이고 움직임, 게스트 CPU 1만~30만 blocks/s. Metal 오류 1건 "This library format is not supported on this platform (or was built with an old version of the tools)". 모든 표본에서 draw 0(2000 exec, 20000 exec, 총 76k exec). 해석 안 되는 argument-buffer 참조 252건("ref 10 buffer 11 ... no object"). 첨부 henge-log-ipad13-16-17.0.zip(240 KB). 댓글은 작성자의 첨부 1건뿐. | 첨부 로그 내용은 읽지 못했다. 이슈 자체는 닫히지 않은 상태로 보인다(페이지 상 "open"). | 낮음. 원인이 Metal 라이브러리 거부이고 draw 0건이다. 우리는 draw 853건이고 Hello가 그려진다. 공통점은 "검은 화면"이라는 표현뿐이다. | 해결: [확인] PR #94(BlackStar-95, 2026-11-10 열림, 2026-11-11 Leviidev가 병합, "Fixes #44")가 iOS 17에서 비트코드의 TRIPLE 레코드를 다시 쓰고 rehash해 "Target OS is incompatible"를 없앴다. M2 iPad(iPadOS 17.0)에서 draw 확인. 우리 쪽 후속 없음. 커밋 0c22efa5(11-08)가 앞 단계(라이브러리 재라벨)다. |
| #43 | [확인] 제목만(검색 결과): "iPad Air 5, iOS 17.0, with TrollStore + JIT". 본문은 못 읽었다. | 증상, 로그, 댓글, 해결 여부 전부 [미확인]. 같은 기기(iPad Air 5, iOS 17.0)의 #44와 같은 원인일 것이라는 것은 [추정]일 뿐이다. | 판단 불가. | 나중에 한 번 더 읽기 시도. 읽지 못했다고 보고한다. |
| #158 | [미확인] 제목도 확인 못 했다(검색에서 나오지 않음). 본문 읽기 2회 모두 속도 제한. | 전부. | 판단 불가. | 위와 같다. |
| #164 | [확인] 제목 "iPad measurements: TLB lookups are 35% of translated-code time; HV_GROUPS ~11% faster; HV_PVG_VBLANK cuts display freezes from 5/6 to 1/6". 작성 Gohro, 2026-11-13, 열림, 해결·연결 PR 없음, 댓글 없음(보임). iPad mini(iPad19,1), iPadOS 27.2.1, 12 GB, 개발 서명. Henge 0.3(커밋 9aa4b6d)+PR #112, 게스트 macOS 15.6.1, CPU 4, RAM 4 GB. "freeze"의 정의: `[perf]`의 GPU frames/10s가 라운드 도중 0으로 떨어져 그대로 유지됨, 화면 갱신이 멈추고 페이지 FPS 카운터도 멈춤. 시험 부하는 로컬 canvas에 프레임당 fillRect 12,000개. 한 라운드는 Mac 부팅 후 80 s 대기, 15 s 간격 스냅 6장. 결과: HV_PVG_VBLANK=0은 6라운드 중 5회 freeze, =1은 6라운드 중 1회 freeze(그 1회는 HV_GROUPS=1 라운드). 작성자의 결론은 "something else can still stall the display under load" 정도이고 원인 설명은 없다. 개발자(Leviidev) 답변은 보이지 않는다. | freeze 시각, 회복 여부, 게스트가 계속 도는지, 로그 원문은 본문에 없다(작성자가 요청 시 제공한다고만 함). 라운드 수가 6이라 통계적 의미는 약하다. HV_HZ나 macOS 설정은 언급 없음. | 부분적. 같은 업스트림 기능(HV_PVG_VBLANK)이 "화면 갱신 정지"에 관련됨을 시사한다. 단 방향이 반대다. 업스트림 보고에서는 켜면 덜 얼고, 우리는 켜면 더 나빴다. 또 업스트림 freeze는 canvas 부하 중이고 우리는 Setup Assistant(Hello) 정지이며, 우리 정지는 GPU 명령 자체가 멈추는 쪽이다. | 11절 후보 1·2. 작성자에게 freeze 시점 로그 확인을 부탁할 수 있으나 외부 소통은 사용자 결정 사항이다. |
| #194 | [확인] 제목 "Wallpaper is missing". 작성 TYXH2024, 2026-11-15, 열림, 유지보수자 답변 없음. iPadOS 18.3.2, iPad Air M3, "Husk 0.3", macOS 13. "선택된 버튼과 배경화면 등 많은 요소가 빠지거나 이상하게 표시됨". 첨부 henge.log, henge-native.log, 스크린샷 2장. 댓글 3건: FourSpider49가 같은 문제를 보고(셋업 중 배경화면이 없다가 데스크톱에서는 보임, 시스템 아이콘 일부 없음, iPad A16, Ventura), clyecao가 비슷한 문제와 배경화면 설정 중 가끔 앱 강제종료를 보고, FourSpider49가 설정에서 배경화면을 한 번 지정하면 된다고 안내. | 첨부 내용. 원인 불명. 해결 없음. | 낮음~중간. 셋업 단계에서 그림이 빠지는 점은 우리 "green 테두리/검은 프레임" 계열과 겹칠 수 있으나 정지(freeze)가 아니다. | 참고만. |
| #120 | [확인] 제목 "Significant performance decrease and graphical issues on version 0.3". 작성 ignite00, 2026-11-12, 열림. iPad Air M4 8 GB, macOS 15.6.1. 0.3이 0.2보다 느림(Geekbench 1130/1960 대 968/1788). "배경화면이 로드되지 않고 정지 이미지에서도 검은 화면". 댓글: hazerbvisor(Contributor)는 macOS 27.2에서는 랙 없음, oliverames는 코드 캐시가 차면 전체 flush와 재번역이 일어나고(PR #186이 오래된 부분만 제거하도록 바꿈), 열 스로틀링도 원인일 수 있다며 HV_STATS=10 로그를 요청. 해결 없음. | 배경화면 검정이 무엇 때문인지, 작성자 답변 여부. | 낮음. 성능 보고이고 검은 배경화면은 부수적이다. | 참고만. |
| #255 | [확인] 제목만(검색 결과): "Black screen on iphone 15 pro max". 본문 읽기 3회 모두 속도 제한으로 실패했다. | 증상 세부, 로그, macOS 버전, 댓글, 해결 여부 전부 [미확인]. | 판단 불가. 제목상 "검은 화면"이지만 draw가 0건인지 정지인지 모른다. | 읽기 가능해지면 최우선으로 읽기. |
| #70 (추가) | [확인] 제목 "iPad (A16, 6 GB RAM, iPadOS 27.2): 2 GB guest gets jetsam-killed during Setup Assistant, 1 GB guest hangs at Apple logo". 작성 Wenmilqz, 2026-11-10, 열림. 2 GB 게스트는 Setup Assistant에서 언어를 고른 직후 앱이 홈 화면으로 튕김(작성자는 jetsam 추정), 1 GB는 애플 로고에서 40분 이상 정지. 유지보수자가 2026-11-11에 커밋 2595e10("6 GB devices: a 512 MB code cache ...", 제목이 잘림)을 연결. | 그 커밋이 고쳤는지는 페이지에 없다. | 낮음. 우리는 앱이 죽지 않고 정지한다(메모리 압박이 아니라 게스트 침묵). 다만 "언어 선택 직후" 시점이 같다. | 참고만. |

- [확인] 확인한 이슈 중 "Get Started", "Language"에서 멈추는 정지 증상, VBLANK 관련 정지, REDEFINE 또는 0x20을 언급한 것은 없다(읽은 범위 한정). 읽지 못한 #255, #43, #158은 제외한다.
- [미확인] #164 외에 HV_PVG_VBLANK를 언급한 이슈·PR이 더 있는지는 검색으로 찾지 못했다. 웹 검색 결과 요약에는 본문이 포함되지 않아 전수 검색은 못 했다.

## 3. 업스트림의 HV_PVG_VBLANK 기본값과 우리 Android의 차이

### 3.1 업스트림 (커밋 0fa98dbb, Leviidev, 2026-11-11)

- [확인] 커밋 메시지: "Display refresh events (HV_PVG_VBLANK=1, off until checked on a phone): macOS asks for event 8 and a dynamic wallpaper stops updating without it; devstate shows the display page and each channel". 즉 기본 꺼짐이고 "폰에서 확인될 때까지 끔"이라고 적혀 있다.
- [확인] 동작: 환경변수 `HV_PVG_VBLANK`가 0이 아니면 켜진다(`getenv && atoi`). 주기는 `HV_HZ`(없으면 60 Hz), 호스트 카운터 24 MHz 기준. 디스플레이 페이지가 있고 게스트가 쓰는 마스크 `+0x104`에 비트 8이 있을 때만, `+0x100`에 비트 8을 OR하고 카운터를 올리고 GFX IRQ를 건다. 이 경로에서 MMIO `+0x1014`(디스플레이 원인 비트)는 건드리지 않는다.
- [확인] 이 커밋 객체는 이 clone에 있으나 우리 브랜치 어디에서도 도달되지 않는다(`git branch -a --contains`가 비어 있음). 우리 쪽은 같은 아이디어를 다른 이름·다른 코드로 가졌다(아래).
- [확인] 이후 업스트림이 기본값을 바꿨는지는 clone에 없다. #164(11-13)가 "HV_PVG_VBLANK=0/1"을 환경변수로 비교하므로 11-13에도 기본값 0이었거나 작성자가 명시 설정했다고 읽을 수 있다. 확정은 [미확인].

### 3.2 우리 포크

- [확인] 이름이 다르다. `HV_PVG_VBLANK` 문자열은 소스에 없고 `HV_PVG_DISPLAY_EVENTS`(기본 꺼짐)를 쓴다. 러너가 `HV_*` 환경변수를 모두 지우므로, 앱의 시작 대화상자 체크박스 값을 러너가 `hv_pvg_lite_set_display_events`로 넘긴다(`devices/pvg_lite.c`, 커밋 5d74b2d5·e5195142).
- [확인] 켰을 때의 차이:
  - 게스트의 enable 워드(`+0x104`)에서 켜진 비트 중 {bit0, bit3}에 대해 각각 틱을 보낸다(`en & 9`). 업스트림은 bit3(값 8)만이다.
  - 틱은 약 16.67 ms 고정 간격(60 Hz)이다. 페이지에 알리는 주사율은 `HV_HZ`를 따르지만 틱 간격은 HV_HZ를 따르지 않는 것으로 읽힌다(소스 확인 범위: 1735~1750행).
  - 틱마다, 그리고 swap마다 디스플레이 원인 비트(`+0x1014`의 bit0)를 세워 ISR이 읽게 한다. 업스트림 0fa98dbb는 `+0x1014`를 건드리지 않는다.
  - 게스트 enable 워드 변화를 켬/끔과 관계없이 로그한다. 이 게스트는 실행 내내 0xC(bit2, bit3)를 켠다.
- [확인] 우리 소스 주석(2026-11-26)은 공개 pvg-vulkan 참조 문서가 bit0=VBL, bit1=transaction/present 완료, bit2=online, bit3=offline이라고 한다고 적고 있다. 반면 업스트림 0fa98dbb는 bit3(값 8)를 "refresh"로 쓴다. [확인] 두 해석이 다르다. [추정] 만약 bit3이 실제로 offline이라면, bit3 틱을 보내는 모든 변형(업스트림식 포함)은 게스트에 "디스플레이가 사라졌다"는 신호를 60 Hz로 보내는 셈이다. 이것이 우리 VBL 켬 런이 더 나빴던 이유일 수 있으나 증거는 없다. 업스트림 #164는 반대 결과를 보고했으므로, bit3이 offline이라는 가정과도 모순될 수 있다.
- [확인] 우리 안드로이드 런에서 VBL(디스플레이 이벤트) 켬은 꺼짐보다 나빴다(1절). 이 비교는 같은 APK, 같은 옵션에서 디스플레이 이벤트만 다르다는 것이 `hello-freeze-log-analysis.md`에서 확인되었다. 다만 켬 런의 10~20 s 정지와 꺼짐 런의 55.7 s 침묵이 같은 원인인지는 같은 문서가 [미확인]으로 둔다.

### 3.3 Android와 iOS의 구조 차이 (읽은 범위)

- [확인] iOS(Apple 호스트 경로)는 pvg_metal.m이 Metal로 GPU 명령을 재생하고 swap을 별도 스레드에서 표시한다(커밋 2c490d58, 2026-11-05: "GPU work no longer holds up the guest: doorbells answered at once, buffers complete asynchronously, the display presents on its own thread").
- [확인] Android는 같은 `pvg_lite.c` 디바이스를 쓰되 GPU 재생과 swap 표시를 Vulkan 경로(러너 쪽 라이브러리)가 맡는다. 호스트의 swap 완료·VBL 신호 순서가 iOS와 같은지 확인한 자료는 이 문서 범위에 없다 [미확인].
- [확인] 업스트림의 "핫플러그"(커밋 d345bdc5 Dan Urbanek, 210190ac·5fce0c20 Manh Hung Nguyen, 모두 2026-11-06)는 외부 모니터를 꽂고 뺄 때 iOS 호스트의 레이어를 넘기는 처리이고, 게스트에 online/offline 이벤트를 보내는 변경이 아니다. `pvg_lite.c` 변경은 레이어 보관과 Metal 생성 순서(락·원자 게시)뿐이다.

## 4. op 0x20(`args[0] >> 1`) 이력

- [확인] `git log -S'removeObjectForKey:@(args[0] >> 1)'`가 찾는 처음 커밋은 8872fc84(Leviidev, 2026-11-04 18:57 -0500, "Metal replay of the guest's GPU commands: the lock screen draws without ParavirtualizedGraphics; app shows the Mac's screen")다. 메시지에 0x20에 대한 설명은 없다. 이 커밋이 `devices/pvg_metal.m`을 새로 만들면서 `else if (op == 0x20 && n >= 4) { [r->tasks removeObjectForKey:@(args[0] >> 1)]; }`를 넣었다.
- [확인] 같은 커밋이 `devices/pvg_lite.c`에도 `if (args[0] >> 1 < 512) p->task_root[args[0] >> 1] = args[3];`를 넣었는데 이것은 op 0x38(CmdDefineHostTask)용이고 0x20과는 다른 줄이다. 두 곳 모두 이 커밋이 처음이다.
- [확인] `git log -L`로 0x20 줄을 추적하면 이후 이 줄의 내용을 바꾼 커밋은 없다(8872fc84 이후 14965547, f5af635c, 1f1fd26f는 줄을 이동시킨 변경이다). 우리 포크의 첫 언급은 문서 커밋 c23a54ac(2026-12-21)뿐이다.
- [확인] clone에 있는 업스트림 커밋 안에서는 0x20의 operand 의미를 정의하거나 고친 것이 없다. 11-10 이후 업스트림 변경은 [미확인].
- [확인] `redefine-timeout-source-audit.md`의 실측: 15개 런에서 0x20 operand는 직후 REDEFINE되는 task id와 19/19 일치(task 2, 4, 7). 구현의 `>>1`을 따르면 지운 task가 1, 2, 3이 되어 0/19가 된다. [정정 12-21: 이 19/19는 가용 로그 17개 한정이며, 외부 검토가 제시한 12월 16일 런(#1062 operand 2 → #1063 operand 5 → #1065 task 2 REDEFINE)은 operand 5>>1=2가 맞아 현 구현과 일치하므로 직접 해석이 확정된 것이 아니다(BOOT-004 참고, 원본도 >>1이며 root 변경 호스트 시험에서 픽셀 동일).] 같은 파일에서 0x25, exec, 0x44는 task id를 직접 쓰고 0x38과 0x20만 `>>1`이다.
- [추정] 업스트림의 `>>1`은 0x38의 slot_index=2×task에서 가져온 관성일 가능성이 있다. operand가 task id라면 구현은 틀린 task(예: task 2 대신 task 1)의 캐시를 지운다. 이 문서는 틀렸다고 단정하지 않는다. Apple 호스트 경로에서 이 잘못된 drop이 실제 정지를 일으키는지는 모른다.
- [확인] 해당 감사 문서의 결론: 0x20 해석은 복구 쪽에서 근거 있는 호스트 후보 하나이지만 효과는 옛 root 객체 정리 정도로 한정되고 공백·검정 화면 해결을 기대할 근거는 없다.

## 5. 업스트림 커밋 중 VBL·표시 완료·핫플러그·display 이벤트 관련 (clone 내 확인)

| 커밋 | 작성자·날짜 | 내용(제목 기준) | 우리와의 관계 |
|---|---|---|---|
| 43dd42a1 | Leviidev 11-04 | Graphics device: display state page, device info, swap bookkeeping | 디스플레이 페이지(+0x100/+0x104 등)의 시작 |
| 2c490d58 | Leviidev 11-05 | display presents on its own thread, 비동기 완료 | iOS 경로의 swap 표시 방식 |
| d345bdc5 | Dan Urbanek 11-06 | Metal display handoff and hotplug recovery safe | 호스트 레이어 교체만 |
| 210190ac, 5fce0c20 | Manh Hung Nguyen 11-06 | 외부 모니터 분리 처리 | 호스트 UI만 |
| 7fb10f9b, 35d3f6cb | Adam Lovatt 11-07 | 120 Hz 모드 `HV_HZ`, 감마 덤프 | 우리 페이지의 hz 값에 반영됨 |
| c77f3f8f | Leviidev 11-08 | 30 Hz refresh option, 움직이는 배경화면 줄이는 "lighter" 명령 | 배경화면 정지 보고(#120, #194)와 같은 계열 |
| 0fa98dbb | Leviidev 11-11 | HV_PVG_VBLANK(위 3.1) | 우리 DISPLAY_EVENTS의 원형 |

- [확인] "hot-plug"를 게스트에 알리는 업스트림 커밋은 clone에 없다. 우리 소스 주석에는 bit2/bit3(online/offline)를 한 번도 보내지 않는다고 되어 있다. 이 게스트가 0xC를 켠다는 점을 합치면, 게스트는 online/offline 이벤트를 기다리는 상태일 수 있다 [추정].

## 6. 우리와 업스트림의 구체적이고 시험 가능한 차이 (구현하지 않음)

번호는 우선순위가 아니라 식별용이다. 각 항목은 시험 설계 수준이며, 우리 정책상 비트 강제 주입이나 기본값 변경은 제안하지 않는다.

1. 업스트림식 VBL과의 정확한 대응 시험 [추정 기반 가설]. 우리 켬 경로는 bit0·bit3 틱+원인 비트(+0x1014)+swap마다 원인 비트로 업스트림보다 많은 것을 보낸다. 시험: 기존 실험 스위치(`tick_none`, `bit3_once`, `swap_no_or2`, `bit3_on_enable`)와 겹치지 않는 "업스트림 동일" 모드 하나, 즉 bit3만 `+0x100`에 OR하고 IRQ만 걸고 `+0x1014`는 건드리지 않는 변형을 정의해 켬/끔 3 런 비교. 기존 모드와의 중복 여부는 장부로 확인해야 한다 [미확인].
2. bit3의 의미 충돌. 업스트림은 8=refresh, 우리가 읽은 공개 참조 문서(우리 주석에 요약)는 bit3=offline, bit0=VBL. 시험: 게스트가 0xC를 켠 상태에서 bit0만 보내는 런과 bit3만 보내는 런을 비교(이미 부분적으로 있음: 로그의 bit0·bit3 카운터). 결과가 틱 종류에 따라 갈리는지 본다.
3. 0x20 operand 해석(task id 직접 vs `>>1`). 시험은 감사 문서가 제안한 HEAD의 `g7-task-drop` census 한 번으로 operand 분포를 확인하고, 필요하면 "task id 직접" 변형을 호스트 시험으로만 확인한다. 정지 해소는 기대 근거가 없다고 이미 적혀 있다.
4. 공백 시작 시점의 게스트 상태. 모든 런에서 공백은 REDEFINE 직후이고 길이가 30.2 s로 고정된 것이 문제다. 공개 이슈에는 같은 패턴이 없다(읽은 범위). 시험: REDEFINE 이후 게스트가 읽는 MMIO·디스플레이 페이지 필드(+0xfa9, +0xfbc, +0xfc0, +0xf98)의 스냅샷을 공백 시작 전후로 남기는 진단(읽기 전용). 업스트림 `devstate` 출력이 같은 필드를 덤프하므로(0fa98dbb) 형식을 맞추면 비교가 쉽다.
5. Android 쪽 swap 완료 신호. iOS는 swap 완료(+0x100 bit1)를 `display_swap()`이 OR한다. 우리는 Vulkan 경로가 표시 완료를 알리는 시점이 다를 수 있다. 시험: 게스트 swap 요청부터 `+0x100` bit1 설정까지 지연의 분포를 로그로 비교(이미 있는 `g7-vbl` 계열 로그로 가능한지 확인 필요).
6. #164 재현 조건과의 비교. 업스트림 보고는 canvas 부하 + 80 s 대기 + 15 s 간격 스냅이다. 우리가 같은 방식(Setup 이후 데스크톱 상태에서 고정 부하)으로 "GPU frames/10s가 0이 되는 시점"을 재면, 우리 정지가 Setup Assistant에 한정된 것인지 일반 정지인지 구분할 수 있다. 우리는 아직 데스크톱에 도달하지 못해 현 상태로는 시험 불가 [미확인].
7. 메모리 압박 가설 배제. #70은 같은 "언어 선택 직후" 시점에서 앱이 죽는다. 우리는 앱이 살아 있다. 게스트 RAM 설정을 올린 런이 있다면 공백 길이가 변하는지 보는 것은 값싼 대조군이다. 이미 한 시험이 있는지는 장부 확인 필요 [미확인].
8. #43, #158, #255 본문을 읽은 뒤 증상이 "정지 후 검정"인지 "draw 0건"인지 분류. 분류가 "정지 후 검정"이면 업스트림에도 같은 현상이 있다는 첫 증거가 된다.

## 7. 읽지 못한 것 (명시)

- #255: 제목만 확인. 본문 읽기 3회 실패(속도 제한).
- #43: 제목만 확인. 본문 읽기 2회 실패.
- #158: 제목도 모름. 본문 읽기 2회 실패.
- #44의 첨부 로그, #194의 로그·스크린샷, #164의 원본 로그는 페이지에 내용이 없어 읽지 못했다.
- 업스트림 11-10 이후의 코드·커밋, 이슈에 연결된 후속 PR 전체. 이슈 목록 전체 검색은 하지 않았다.
- 속도 제한은 가져오기 서비스의 한도이고 사이트가 거부한 것이 아니다.

## 8. 요약 판단

- [확인] 읽은 이슈 중 우리와 같은 "Hello 이후 정지, 30 s 침묵 후 검은 프레임"을 보고한 것은 없다. 가장 가까운 것은 #164(VBLANK 유무로 화면 갱신 정지 빈도가 달라짐)이지만 방향이 반대이고 부하 조건이 다르다.
- [확인] #44의 "검은 화면"은 Metal 라이브러리 거부 문제였고 PR #94로 해결되었다. 우리와 무관하다.
- [추정] 업스트림 이슈에서 우리 문제의 직접 해법은 찾지 못했다. 가장 값싼 다음 단계는 6절 1·2번의 VBL 의미(bit0 대 bit3, 원인 비트 유무) 정리와, 읽지 못한 3개 이슈의 재시도다.

## 정정 (2026-12-21, 외부 검토 + 소스 재확인)
- [확인] 업스트림 커밋 0fa98dbb는 마스크(+0x104)의 `& 8`을 검사하고 +0x100에 **값 8**(= bit 3)을 OR한 뒤 IRQ만 pend한다. 위 본문과 보고의 "bit 8"은 값 8과의 혼동이며 틀렸다. 커밋 메시지는 이를 "event 8"(디스플레이 refresh)이라 부른다.
- [확인] 우리 틱은 `en & 9`이고 게스트가 0xc를 켜므로 실제로 보내는 값도 8(bit 3)이다. 즉 보내는 비트는 원본과 같다. 실제 차이는 우리가 틱·swap에서 +0x1014 원인 비트(`display_cause`)도 갱신한다는 점이다(원본은 안 함).
- [정정] bit 3을 "offline"으로 보는 해석은 우리 포크 주석(참고 구현 요약)의 추정이며, 원본 개발자는 8을 refresh 이벤트로 설명한다. 둘이 충돌하므로 offline으로 단정하지 않는다. "VBL ON = 0 swap이 offline 신호 때문"이라는 추정은 근거가 약해졌고, 우선 의심할 차이는 +0x1014 갱신 경로다.

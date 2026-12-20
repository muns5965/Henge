# Uber 합성 / mapping 1→2 객체 수명 분석 (실행 20261220-150709-824, 구 APK lagfx 55de6f14)
표기: 확인 = 로그/덤프에 직접 있음, 추정 = 해석, 미확인 = 자료 없음. 어느 항목도 원인으로 단정하지 않음.
시계: lagfx t = mono_ms - 393067520 (exec 1173 = +104825 ms). cboot 실행시각 ~= lagfx t + 1.27 s.

## 1. 객체 수명 (mapping 1->2, 12->2->3->2)
- [확인] swap 1~2 mapping 4, swap 3부터 4(짝)/1(홀) 이중 버퍼. REDEFINE 전 mapping 2는 960x24(ref 26, +19.4s), 1920x1080 BGRA(ref 81, +40.3s)였음.
- [확인] REDEFINE: +73.588s op 0x20 drop-task-cache slot=2(task=1), +74.634s CmdDefineHostTask task 2 REDEFINED root 0x30288 -> 0x2809a, 이어서 op 0x44. 직전 task 2에 op 0x25 remove-object 59~67건(모두 live=1 removed=0). 이후 30190 ms 공백.
- [확인] mirror 객체 카운터 obj_rel[replaced=0 forget_0x25=1361 drop_task=0]: 실행 내내 root 변경에 의한 재구성/교체 경로는 한 번도 타지 않음. [추정] 게스트가 0x25로 먼저 객체를 지워 stale 객체가 남지 않은 것으로 읽힘(구 APK는 stale[...] 카운터가 없어 직접 증명 불가).
- [확인] 재개 후 exec 1173(pass 667) / 1175(pass 668): 렌더 타깃 host 객체 0xb400006e01e6e6e0 (신규; 공백 전 디스플레이 타깃은 0xb400006e01ee31c0, 0xb400006e01ed6a30). 파이프라인 ref 14/21은 신규(g7-pipe-built gen 62/63, SPIR-V 해시는 이전 것과 동일). ref 14/21은 REDEFINE 전에는 파이프라인이 아니었음(상수/정점 버퍼). 즉 공백 전 객체를 재사용한 증거 없음.
- [확인] "arm64 mapped texture: mapping 2 surface 1920x1080"은 새 msurf 생성 경로에서만 출력 -> mapping 2는 새로 만들어짐. swap 216/217은 RGBA16F(0x52476841) 1920x1080, "first for this (mapping,size,format)".
- [확인] 재개 후 draw는 +2뿐(SimpleColor black quad + Uber 커서). 일반 프레임에 있던 콘텐츠 합성 draw(TimgA2Xhfcu_Isrc)가 없음. swap 217의 비검정 58 px = 커서. 게스트가 제출한 명령이 그것뿐이라는 뜻일 뿐 게스트측 이유는 [미확인].
- [미확인] probe_swap_image/display_owner는 같은 mapping id의 가장 이른 객체를 고르는 구조(잠재 stale 선택점)이나, swap 216은 2의 거듭제곱 probe가 아니라 이 로그에서 발현 증거 없음.
- 수정 A/B 영향: A(res_lookup root 검사)는 읽기전용 조회, B(pipeline 의존성 스탬프)는 파이프라인 재사용 검증. exec 1173/1175의 자원은 전부 신규 ref/신규 바인딩이고 파이프라인도 첫 사용이라 이 경로 결과를 바꿀 근거는 [추정]상 약함. 단 신 APK 로그에서 stale 카운터로 확인해야 함 [미확인].
- 다른 실행 교차표(REDEFINE 직전 mapping -> 재개 후 첫 swap mapping): bf991ea4 12->2,2,3,2 / 544d52b5 1->2 / 55439217 11->1 / 5ee18606 12->1,1,2 / 77b7bde5 10->1,1,2 / 8828b6ed,ef796310 4->1, 이후 2 / b49ad466 1->2 / db548a60 4->1 / dd0dc709 1->2 / 1fda8764 10->1,1,2 / 이번 1->2. 거의 모두 다른 mapping으로 이동([확인]).
- [참고] g7-gap-draw는 vp/sc 0x0 "게스트가 설정 안 함", cap_coord_lite는 exec 1173/1175 guest_vp_set=1 vp=0,0,1920,1080. 불일치, 해석 [미확인](표집 시점 차이 가능성 [추정]).

## 2. exec 1173/1175 입력 복원 가능성과 Uber 비교
복원 불가(캡처가 exec 399에서 종료, 1173 이후는 cap_coord_lite만):
- SimpleColor clear/quad 정점 색, 커서 17x23 텍스처(ref 18, 업로드 원본 ref 17 BLIT 0x12c), Uber VS 상수·정점 버퍼.
복원 가능한 대리 자료(같은 PSO 형태, 공백 전 캡처): Uber draw n=22 (exec 14, pass 12, rt ref 1).
- 정점: cap_7c4ce3698d089746.bin off 192, stride 24, 6정점 (x,y px,u,v,1.0,pad), quad (12,12)-(46,58) uv 0..1. VS 상수 cap_fd5fd77e336f9c8e.bin off 64 = ortho(2/1920,-2/1080,-1,+1). FS 인자 12B(전부 미사용).
- 텍스처: img 59 / ref 76, 34x46 BGRA8, cap_a1dddfb3b691f733.bin(행 136B). 샘플러: nearest/nearest, addr 2, mip 없음.
- 셰이더 a2cf8265는 out=tex.sample(uv); out.a=clamp(out.a,0,1) 뿐, 블렌드 1/7/0(premultiplied source-over)은 고정 기능. 필요 자료는 모두 있음.
metal2vulkan(허용 범위: CLI와 --emit-meta, 생성 SPIR-V만 사용)으로 vertexFetch(080b1e2a)+UberCompositeFragment(a2cf8265) 변환: verified PASS, spirv-val 1.2/1.4 PASS (/tmp/agentX/uber/m2v.*).
ABI(메타+SPIR-V): VS push 56B(slot0 base+0, slot1 base+8, ZeroAddress+16, bounds+48), FS push [56,44](texture word@56 = uvec2(index, 상위16bit Metal format), sampler word@64, tail@96), set1 binding0 SAMPLED_IMAGE[65536], binding2 SAMPLER[4000] (update-after-bind/partially bound).
- 하네스(m2v_uber_vs_lagfx.c) 확장: 설계만 완료, 코드 작성과 lavapipe 실행은 이번에 하지 못함(미실시). 필요 구현: 34x46 업로드, RGBA16F 타깃, src ONE/dst ONE_MINUS_SRC_ALPHA 블렌드, lagfx set0(이미지16/상수17/샘플러18) 대 m2v set1 runtime array + descriptor-indexing, CPU 기준 모델.
- 따라서 Apple 실출력과의 일치는 주장하지 않음; 가능해도 lagfx SPIR-V 대 m2v SPIR-V 대 CPU 모델 비교까지임.
- 필요 데이터: 공백 구간(exec 1173~1175)의 필수 데이터 캡처(HEAD의 gap-capture 예약/essential budget 커밋이 있으므로 신 APK 로그로 가능, [추정]).

## 3. 1/4 화면과 전체 화면 복귀 비교
- [확인] cap_coord_lite: rt 960x540, guest_vp=0,0,960,540는 exec 576~580(mono 393130896~912 = lagfx +63.38 s, 실행시각 ~64.65 s)에서만 나타남; scissor는 0,0,960,540 후 79x53, 81x55 등으로 증가. 그 외는 rt 1920x1080 vp 0,0,1920,1080.
- [확인] 프레임: chg_00 실행 66.33 s swap 118 mapping 4, 1/4 화면(518223 px, bbox 0..959x0..539, Get Started 좌상단). chg_01 실행 74.01 s swap 204 mapping 4, 전체 화면(2073460 px, 동일 패널이 하단 중앙).
- [확인] swap 누적: +60 s 67, +70 s 174.  1/4에서 전체로의 복귀 사이 swap 118 -> 204 구간, 복귀 직후 +74.634 s REDEFINE.
- [확인] 이 실행의 swap 1~4 이미지는 커서만(299 px)/0 px이며 1/4 화면 아님. "swap 3~7 초기 1/4 화면"은 이 실행에서 확인 안 됨. 초기 정점 0..960x0..540은 exec 576 이전/이후 정점 캡처가 없어 [미확인](캡처가 exec 399까지, 정점 비교는 불가).
- [미확인] 1/4->전체 전환 정확한 swap 번호와 정점 변화(전환 draw 정점 미캡처).

## 부록
산출물: /tmp/agentX/{lagfx.txt,tl.py,idx.py,idx2.py,uber/}. src/ 변경 없음, push/CI/APK 없음.

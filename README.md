# 장백비록: 낙향 무관과 청운도사 (Chronicle of Mount Jangbaek)

C++17과 `raylib`(+ `nlohmann/json`)으로 제작된 **조선시대 장백산(백두산) 자락 갑산부 운흥촌 배경의 클라이언트 온리(Client-Only) 2D 탑뷰 타일맵 솔로 RPG**입니다.  
모든 게임 스펙·문자열·맵·UI 레이아웃·스킬·스토리 시나리오·아트 리소스를 외부 데이터 파일에서 동적으로 읽어 구동되는 완전 데이터 드리븐 구조로 설계되었습니다.

### 빠른 시작 (Windows + Visual Studio 2022)
```powershell
# Release 빌드 및 자동 검증(스모크 테스트)
powershell -ExecutionPolicy Bypass -File build.ps1 -SmokeTest

# Release 빌드 및 게임 실행
powershell -ExecutionPolicy Bypass -File build.ps1 -Run

# 배포용(Shipping) 빌드 + 에셋 무손실 압축(assets.pak) · 데이터 암호화(data.pak) · 세이브 암호화 + 원격 패치 URL 주입
powershell -ExecutionPolicy Bypass -File build.ps1 -Shipping -ClientVersion "0.1.0" -ManifestUrl "https://.../manifest.json"

# Read-Only 무설치 핫패치 & 차분 에셋 팩 + manifest.json 생성 및 로컬 HTTP E2E 검증
python tools/pack_release.py --patch-out dist/patch_upload --base-snapshot dist/base_snapshot.json --base-url "https://..." --client-version 0.1.0 --data-patch-version 0.1.0-d2 --assets-patch-version 0.1.0-a1
python tools/test_patch_e2e.py

# 이미 빌드된 실행 파일 직접 실행
.\build\Release\JangbaekRPG.exe

# 기획자용 통합 툴 (데스크톱 UI / CLI)
powershell -ExecutionPolicy Bypass -File launch_designer_tool.ps1
python tools/designer_tool.py validate --json
```

---

## 1. 코드 (프로그래밍)

### 1.1 기술 스택 및 빌드 구성
* **언어 / 표준**: C++17 (MSVC x64, `/utf-8` UTF-8 소스 인코딩 강제)
* **렌더링 · 입력 · 윈도우**: `raylib 5.5` (CMake `FetchContent` 자동 연동)
* **JSON 파싱**: `nlohmann/json 3.11.3` (단일/헤더 온리)
* **빌드 시스템**: [CMakeLists.txt](CMakeLists.txt) + [build.ps1](build.ps1) (`SyncRuntimeAssets ALL` 타겟이 매 빌드마다 `data/`와 `assets/`를 실행 파일 경로로 클린 미러링하며, 개발 워크스페이스 내 실행 시 `GameManager::ResolveProjectBasePath()`가 루트 리소스를 우선 참조)

### 1.2 핵심 아키텍처: 싱글톤 통합 Manager + 추상 `IManager`
이 프로젝트는 **Singleton + Facade 패턴**을 결합한 단일 진입점 구조를 채택합니다.  
[src/main.cpp](src/main.cpp)는 오직 `GameManager::Get().Run()`만 호출하며, 모든 기능 모듈은 공통 추상 인터페이스 [IManager](src/core/IManager.h)를 구현해 [GameManager](src/core/GameManager.h) 내부에서 일관된 생명주기(`Init → Update → Render → Shutdown`)로 제어됩니다.  
상세 순서 계약·데이터-코드-툴 영향 매트릭스·기능 확장 절차는 [코드 아키텍처 가이드](docs/code/architecture.md)를 참조하세요.

```mermaid
flowchart TD
    Main["main.cpp"] --> GM["GameManager (Singleton / Facade)"]
    GM -->|"1. Init (순차) / Shutdown (역순)"| IM["IManager (Abstract Interface)"]
    IM --> DM["DataManager (JSON 스펙 & strings.json)"]
    IM --> RM["ResourceManager (art_mapping.txt & 동적 TTF 폰트)"]
    IM --> AuM["AudioManager (data/audio.json · 무지연 동적 BGM 분기 & SFX 보이스 풀)"]
    IM --> InM["InputManager (커스텀 키 매핑 · saves/keybindings.json)"]
    IM --> MM["MapManager (TXT 타일맵 · 특수 타일 · 8방향 A*)"]
    IM --> EcoM["EconomyManager (골드 · 인벤토리 · 장비 · 대장간 강화)"]
    IM --> QM["QuestManager (전투·대화·채집·전달 퀘스트 상태 머신)"]
    IM --> EM["EntityManager (플레이어 8방 · NPC 6종 역할 · 몬스터 · 보스 AI)"]
    IM --> CM["CombatManager (검격 · 투사체 · 예고 장판 · 상태이상)"]
    IM --> SkM["SkillManager (조합형 Effect 레지스트리 · 코스트 · 3~10슬롯)"]
    IM --> SM["SaveManager (JSON 세이브 · Memento 스냅샷 · Atomic Write)"]
    IM --> UIM["UIManager (로비 · NPC 서비스창 · 스킬북 · 스탯창 · 설정 · 종료 모달)"]
```

* **초기화 순서 보장**: `Data → Resource → Audio → Input → Map → Economy → Quest → Entity → Combat → Skill → Save → UI` 순서로 초기화하고 종료 시 역순으로 해제하여, 다중 싱글톤 사용 시 발생하는 초기화 순서 꼬임(Static Initialization Order Fiasco)과 순환 참조를 방지합니다.
* **책임 분리(SRP)**: 각 매니저는 자신의 도메인 데이터와 로직만 소유하며, 상호 참조가 필요할 때만 `GameManager::Get()`을 통해 안전하게 접근합니다.

### 1.3 주요 시스템 구현 방식

1. **100% 데이터 드리븐 로딩 & 자동 한글 폰트 글리프 수집**
   * [DataManager](src/managers/DataManager.cpp)가 `data/*.json`(플레이어·아이템·스킬·몬스터·보스·NPC·퀘스트·맵·타일·UI 레이아웃·문자열 테이블 290개)을 파싱하고, HUD(`hud.hp_label`/`hud.mp_label`/`hud.exp_label`/`hud.atk_def_fmt`/`hud.gold_fmt`/`hud.level_fmt`)·보스바·액션바·인벤토리·퀘스트 일지·NPC 머리 위 마커까지 C++ 소스 내 하드코딩 문자열 없이 `GetText(key)` / `FormatText(key, args)`로 동적 제공합니다.
   * [ResourceManager](src/managers/ResourceManager.cpp)는 오직 [data/art_mapping.txt](data/art_mapping.txt)(`ArtID ↔ RelativePath`)만 읽어 `std::unordered_map<int, Texture2D>`에 `TEXTURE_FILTER_POINT`로 캐싱합니다.
   * `LoadUIFont()`는 `data/strings.json`의 UI 볼드 폰트 후보(`NotoSansKR-Bold.ttf` → `NanumGothicBold.ttf` → `malgunbd.ttf` → `malgun.ttf`, 36px)와 **도술 한자/한글 전용 명조·붓글씨 `.ttf` 폰트 후보(`dosul_candidates`: `KoPubBatangBold.ttf` → `H2MJRE.TTF` → `HANBatang.ttf` → `malgunbd.ttf`, 48px — `GetFontDefault()` 폴백 차단 및 실글리프 래스터 검증)**에 모든 로드된 JSON 파일의 고유 UTF-8 코드포인트를 **자동 추출**해 `LoadFontEx` + 트릴리니어 필터 + 드롭 섀도우로 선명하게 렌더링하며, `DrawTextKRWrapped`(UTF-8 한글 자동 줄바꿈) 및 `DrawTextKRFit`(자동 축소·말줄임 `...`)으로 모든 UI 패널·버튼의 텍스트 범위 이탈을 방지합니다.
2. **8방향 이동 · 충돌 슬라이딩 · 방향별 애니메이션 · 도술 시전 & 동적 원형 결계진**
   * [Types.h](src/core/Types.h)의 `Direction8`(`0:S, 1:SW, 2:W, 3:NW, 4:N, 5:NE, 6:E, 7:SE`)과 정규화 벡터($1/\sqrt{2}$)로 8방향 동일 속도를 구현했습니다.
   * [EntityManager](src/managers/EntityManager.cpp)의 `MoveEntityWithCollision()`은 X축과 Y축 충돌을 분리 검사해 벽면을 부드럽게 슬라이딩하며, Y좌표 기준 정렬(Y-Sorting)로 탑뷰 원근감을 유지합니다.
   * **HD-2D 고해상도 스프라이트 분리 렌더링 · 3단 공격 모션 · 도술 시전(107) & 캐릭터 뒤 동적 원형 도술 결계진**: `Types.h`/`DataManager`/`EntityManager`에서 텍스처 원본 셀 크기(`frame_width/height`, `frame_size`)와 월드 표시 크기(`render_width/height`, `render_size`)를 분리해 카메라 2배 줌(`zoom=2.0f`)에서 1:1 픽셀 밀도의 **96×96 플레이어(월드 48×48)**, **80×80 NPC·몬스터(월드 40×40)**, **160×160 보스(월드 80×80)** HD-2D 스프라이트를 지원합니다. 기본 공격은 **3단 콤보 시트(`103 순수 동작` → `105 검기 포함` → `106 발도 검기`)**를 연속 순환하며, 도술 계열(`school: dosul`) 시전 시 **`AnimState::DosulCast`(`107 player_dosul.png`, 무기 소켓 숨김)**과 함께 **`data/skills.json`의 `cast_glyph`(임의의 한자·한글)·`cast_halo_color`·`cast_glyph_color`·`cast_halo_duration`를 읽어 캐릭터 등 뒤에 회전 팔괘 수묵·금박 원형 결계진 + 동적 발광 글자(`火`/`護`/`縮`/`炎`/`雷`/`血`/`神` 등)를 실시간 렌더링**합니다. [ResourceManager](src/managers/ResourceManager.cpp)의 GLSL 330 **HSV 색상대역 방어구 팔레트 스왑 셰이더**와 **`data/weapon_sockets.json` 기반 시트별 8방향×4프레임 수동 무기 손 소켓**(기획자 툴 탭 8에서 좌/우클릭으로 직접 편집 가능) 및 [CombatManager](src/managers/CombatManager.cpp)의 **무기별 검기 색상 연동**도 함께 지원합니다.
3. **오픈월드 대응 타일맵 엔진 · 경계 제한 8방향 A\* · 경량 `SpatialGrid` AOI · 워프 이름표 & 선택적 상호작용 출입**
   * [MapManager](src/managers/MapManager.cpp) & [EntityManager](src/managers/EntityManager.cpp) **통합 맵 오브젝트/프롭 & 조건부 워프 봉쇄**: 카메라 프러스텀 컬링 + **`16×16` 타일 청크 `RenderTexture2D` 지연 캐싱(LRU 36청크 상한)** + `LoadMap()` 시 1회 베이크되는 **단일 드로우콜 로컬 윈도우 미니맵 텍스처** + **`data/maps.json`의 심리스 `regions[]` 구역 볼륨**(실시간 구역 배너·안전지대·`ambientTint` 부드러운 색감 보간) + **근접 워프 이름표(`WarpSpec::label`), 선택적 `interact_only` 출입 분리, 경보·퀘스트 조건부 포탈 봉쇄(`block_on_alert_event`/`block_until_quest_completed`/`block_toast_key`, `[봉쇄됨]` 붉은 결계 표식 및 진입 차단 — 한양 포두 대장 발각 시 포천행 포탈 봉쇄 → 격파 시 자동 해제)** + **통합 맵 오브젝트/프롭(`MapInteractableSpec`, `props` Art ID `701~799`, 비정방형 `render_w/h` · 점화 전환 `lit_art_id` · 밑둥 원형 충돌 `collision_radius` · Y-Sorting 원근 렌더링으로 돌탑·석등·화로·봉화대 등 대형 오브젝트 입체 배치)**을 구현했습니다.
   * `MapManager::FindPath`: 정수 비용(직교 `10`, 대각선 `14`)과 Octile 휴리스틱 기반 8방향 A\*에 **세대 스탬프(Generation-Stamped) 무할당 버퍼 재사용 + 로컬 탐색 경계(`±24` 타일) 및 노드 상한(`600`)**을 적용해 대형 맵에서도 `<0.1ms`로 동작합니다.
   * [SpatialGrid](src/core/SpatialGrid.h) & [EntityManager](src/managers/EntityManager.cpp): `16×16` 타일(`512px`) 균일 격자 AOI로 **활성 버블(`768px`) 내 AI Wake / 원거리 Sleep**, 카메라 프러스텀 엔티티 컬링, `CombatManager`·`SkillManager`·NPC 상호작용 인접 섹터 공간 쿼리(`O(K)`)를 제공합니다.
4. **전투 · 조합형 무술/도술 스킬 · 비전투/전투 퀘스트 · 6종 NPC 역할 · 저장 & 자동 검증**
   * [CombatManager](src/managers/CombatManager.cpp): 8방향 전방 부채꼴 검격, 무적 대시, 넉백, 아군/적군 투사체(`on_hit` 체이닝) 및 예고 장판(`on_explode` 체이닝), 보호막 피해 흡수, 기절(스턴) CC, 보스 2페이즈 패턴 처리.
   * [SkillManager](src/managers/SkillManager.cpp): **Data-Driven Composite + Atomic Effect Registry 패턴**으로 **13종 공용 원자 효과**(`disguise` 둔갑 변신 · **`thunder_rite_strike` 구천뇌법: 범위 타겟팅 전류 연쇄 & 피해 균등 분배[단일 극대화] · 선업 비례 추가 피해 · 성취 단계별 1→2→4줄기 연쇄 낙뢰 · 극성 전류 보호막+버프 · 0.1초 수묵 역광 플래시** 포함)를 조합해 [data/skills.json](data/skills.json)에서 신규 무술/도술/경공을 제작하며, 도술 한자 진언은 [data/dosul_chants.json](data/dosul_chants.json)으로 분리 관리해 전용 48px 도술 붓글씨 아틀라스 경량화와 실글리프 사전 검증을 자동화합니다. **`school`(`martial`/`dosul`)**, **`kind`(`active`/`passive`/`gyeonggong`)**, **전용 경공 슬롯(`F`)**, **확장 장착 슬롯(3~10칸)**, **복합 다중 코스트(`costs[]`: 내공 `mp` · 기력 `energy` · 생명력 `hp` · 시전 `cast` 다중 동시 적용 및 원자적 검증/차감 · 시전 중 `AnimState::Meditate` 성취 단계별 가부좌 108/109/110 자동 전환 · `AnimState::ThunderRite` 존상/뇌국결 4프레임 동기화 & 3단 부두/부신/부각 뇌부 · 회전/세로쓰기 한자 진언 · 절차적 기운 응집 FX & 머리 위 시전 바 · 기절 피격 시 시전·스킬 즉시 취소 `cast_cancel_on_stun`)**, **소모품 스킬 발동(`ItemSpec::useSkillId` → `CastSkillFromItem`, 예: `둔갑술 부적` → `둔갑술` · 변신 대상 이동속도 계승 및 고정 사물 느린 지정 속도 · 포졸 시야 은신)**에 더해 **성취 단계(`1성~12성(대성), 극성`) · 숙련도 백분율(`0~100%`) · 액티브→기반 패시브(`base_passive_id`) 동시 숙련 성장(패시브는 느리게 상승)**, **NPC 없는 시스템 성취 돌파 의뢰**, **청운 심상 공간(`map_mindscape`) RL 대응 거울 자아(`MirrorSelfEntity`: 현재 주인공 스펙·스킬 100% 미러링 + 30차원 `MirrorSelfObservation` + 8종 `MirrorSelfActionId` + `SetMirrorRLPolicy` 훅 + 학습 횟수/ELO 단계별 연전 보너스)**, **무공 극성(플레이어 도술 봉인 vs 도술 쓰는 거울 자아)** · **도술 극성(선업+악업 >= 100 업 시스템 & 선택지 서브 퀘스트)**을 통합 지원합니다.
   * [QuestManager](src/managers/QuestManager.cpp): 기존 처치(`kill`)·대화(`talk`)·채집(`gather`)·전달(`deliver`) 외에 **잠입 분기(`stealth`: 미발각 은밀 돌파 OR 대장 발각 전파 시 전투 승리 분기)**, **텍스트 추리/순서 퍼즐(`puzzle`: 축석령 돌탑·이항복 〈철령 높은 봉에〉 등불·벽사 북·설산 화로·봉화대)**, **하이브리드 호위(`escort`: 이동 추종 → 거점 방어)**, **단서 조사(`clue`)**까지 8종 목표와 **목표별 개별 아이템 선물(`reward_item_id/count`)**, **별도 완료 보고 NPC(`turnin_npc_id`) & 목표 달성 즉시 자동 완료(`auto_complete`, 흥인지문 돌파 시 즉시 완료 → 포천 2장 연계)**, **월드 트리거 플래그(`on_accept_world_flag`/`on_complete_world_flag`/`_world_flags` 세이브 연동)**를 데이터 드리븐으로 통합 지원합니다.
   * **몬스터 성향(아키타입)·레벨·치명타/회피 전투 · 선제성 상태 머신(`Passive`/`Aggressive`) · 네임드 처치 영구 기록(`is_named`) · 병사 시야/연쇄 경보 전파 & RL MDP 대응 원자 액션 보스 행동트리** ([EntityManager](src/managers/EntityManager.cpp), [CombatManager](src/managers/CombatManager.cpp), [data/monsters.json](data/monsters.json), [data/bosses.json](data/bosses.json)): 모든 몬스터는 `level`, **5대 스탯 아키타입(`bruiser` 전사형 · `agile` 민첩형 · `mystic` 술사형 · `tank` 방벽형 · `balanced` 균형형)**, 4대 스탯(`stat_str/agi/int/luk`), **치명타율(`crit_chance`, 1.45배)·회피율(`evasion`)**을 가지며 각 지역 맵의 `expected_level`(`Lv 1~24`)에 맞춰 기획자 툴로 평균 스펙을 자동 조율할 수 있습니다. 또한 기본 성향(`default_aggressive: true/false`)과 전환 트리거(`aggro_trigger_flag`, 예: `"hanyang_curfew_alert"` 경계령)로 `Passive`/`Aggressive` 상태를 분리하고, **`is_named: true`** 네임드 적은 세이브(`world.defeated_named_monsters`)에 영구 기록 및 소급 클리어(`SyncRetroactiveNamedKills`)됩니다. 보스 AI는 **24차원 정규화 상태 벡터(`BossObservation`)** + **8종 이산 원자 액션(`BossActionId 0..7` = MDP Action Space)** + **데이터 드리븐 행동트리(`behavior_tree`, `boss-bt` CLI)** 및 외부 강화학습 정책 훅(`SetBossRLPolicy`)으로 구축되었습니다.
   * [EconomyManager](src/managers/EconomyManager.cpp) / [EntityManager](src/managers/EntityManager.cpp) / [UIManager](src/managers/UIManager.cpp): **6종 NPC 역할**(`quest`, `shop`, `healer`, **`blacksmith`(무기/방어구 `+0~+5` 연마 강화 + 무구 상점)**, **`innkeeper`(전통 음식 버프 + 휴식 + 인라인 의뢰/일반 대화 버튼)**, **`dosa`(기본 스탯 초기화 + 도술 보호막 축복)**)을 전용 서비스/상점 UI와 **`[의뢰 대화하기 (!)]`/`[대화하기]` 전환 버튼**으로 통합 제공하며, **화자 이름·초상화 자동 전환 멀티턴 대화 시퀀서(`dialogue_*_turns[]` / `talk_turns[]` + `[다음 ▶]`) · NPC 대화 질문 허브(`talk_prompt`) 및 턴별 대답 분기 선택지(`choices[].reply_turns[]`, 마우스 클릭·숫자키 `1~4`)**, **조선 한지 & 수묵화 두루마리 테마 UI**(수묵 산수화 로비 배경·두루마리 축봉 패널·창살 모서리 장식·주홍 낙관 배지·붓터치 게이지·대동여지도풍 미니맵·**한반도 전체 지도 오버레이(`M` / 미니맵 클릭: 한반도 실루엣·백두대간·5대 강 위에 전체 필드 지형 썸네일·경흥대로 워프 노선·현재 위치·의뢰 마커 및 선택 필드 전체 확대도 제공)**·스크롤 퀘스트 일지(`진행 중`/`완료됨` 2탭 분리 — 미수락·미진행 지역 의뢰 노출 차단 및 전체 지도 동일 적용))를 구현했습니다.
   * [SaveManager](src/managers/SaveManager.cpp): **Memento / Snapshot 패턴**으로 캐릭터 이름·스탯·자원·장비·대장간 강화 단계·퀘스트 진행·확장 스킬 슬롯·소비 아이템 퀵슬롯 4칸을 동적 다중 슬롯 JSON(`saves/slot1~N.json`, `SaveSlotSummary` 메타 조회 지원)으로 `.tmp → .bak → rename` **원자적 저장**합니다. 로비에서 **이어하기(또는 `C`)** 선택 시 슬롯 수와 무관하게 항상 전체 슬롯 선택 목록(스크롤 버튼·휠 지원)을 열어 원하는 기록을 골라 불러올 수 있으며, 창 닫기(`X`) / `ESC` 시 **통합 시스템 메뉴(`exit_panel`: 상단 유틸 UI 바로가기[능력치·비급서·행낭·의뢰·전체 지도 — 클릭 시 시스템 메뉴를 유지한 채 새 창을 상위에 중첩 표시] + [저장/불러오기 슬롯 1~N] 탭 + [조작키 설정] 탭 + [음향 · 음량 설정(전체 Master / 배경음악 BGM / 전투·행동 SFX / UI·알림 SFX 드래그 슬라이더·음소거·테스트·기본값 복원, `saves/audio_settings.json` 영구 저장)] 탭 + 계속하기/종료)**를 띄우고 **모든 팝업 UI 창은 Z-Order 클릭 포커스 및 상단 제목 바 마우스 클릭·드래그 위치 이동**을 지원합니다. 화면 하단은 **좌측 스킬 전용 `action_bar`(장착 스킬 `1~0`·경공 `F`·구르기 `Shift`)**와 **우측 소비 아이템 전용 `item_quick_bar`(행낭 상단 4슬롯 프리뷰 & 아이템별 `[R][T][G][V]` 1클릭 원하는 슬롯 지정·교체/우클릭 비우기·하단 바 우클릭 순환 교체·0.4초 공용 쿨타임)**로 분리해 확대 폰트로 표시합니다.
   * [InputManager](src/managers/InputManager.cpp) & [Win32Ime](src/core/Win32Ime.cpp): [data/keybindings.json](data/keybindings.json)의 29개 키 매핑(구르기 `Shift`, 경공 `F`, 소비 슬롯 4칸 `R/T/G/V`, 전체 지도 `M` 포함)을 로비/인플레이 `ESC` 통합 설정창(`O`)에서 실시간 재지정(충돌 키 자동 스왑)하여 `saves/keybindings.json`에 영구 저장하며, Windows 한글 IME `VK_PROCESSKEY` 키 먹힘을 차단하는 **자동 IME 컨텍스트 분리(`ImmAssociateContextEx`: 로비 이름 입력 시에만 IME 활성) + 물리 키 폴백(`GetAsyncKeyState` 단일 엣지 검출)** 2중 방어를 적용했습니다.
   * **3-트랙 강화학습 파이프라인 · 순수 C++17 MLP 추론기 · 비주얼 시나리오 리플레이 & `F9` 실시간 디버그 오버레이 (`JangbaekRPG.exe --rl-env` ↔ `tools/rl_env/` → `src/core/RLPolicyModel` · `data/rl_models/*.json`)**: OpenGL 창·텍스처·폰트·자동저장 없이 실제 C++ 전투·충돌·스킬 엔진을 순수 CPU로 구동하는 JSONL IPC 프로토콜(`ping`/`reset`/`step`/`infer`/`register_skill`/`close`, `reward_profile`: `balance_qa` vs `ingame_fun`, 돌격형 `heuristic_rush` + 카이팅형 `heuristic_kite` + Self-Play, `trace` 공간 프레임 기록, 확장 관측 **`MirrorSelf 30d` / `Boss 24d`**)과 Gymnasium 래퍼([tools/rl_env/gym_env.py](tools/rl_env/gym_env.py))를 구축했습니다.
     - **Track A (밸런스 QA RL)**: 무편향 보상으로 스펙 허점을 탐지([rl_balance_qa_report.md](docs/code/rl_balance_qa_report.md), 로컬 `experiments/` 격리).
     - **Track C (MAP-Elites 신규 스킬 탐색)**: [tools/rl_env/skill_search.py](tools/rl_env/skill_search.py)가 원자 효과 조합을 `register_skill`로 동적 주입해 3×3 니치 격자(`9/9`)의 유망 신규 스킬을 발굴([rl_skill_discovery_report.md](docs/code/rl_skill_discovery_report.md)).
     - **Track B (인게임 탑재 RL)**: `RunningObsNorm` + 스타일 셰이핑(`ingame_fun`)으로 학습된 가중치(`data/rl_models/mirror_stage1~5.json`, `mirror_policy.json`, `boss_dokkaebi_king.json`)를 순수 C++ MLP([RLPolicyModel](src/core/RLPolicyModel.h))로 인게임 실시간 구동하며 [tools/rl_env/eval_report.py](tools/rl_env/eval_report.py)([rl_eval_report.md](docs/code/rl_eval_report.md))로 Python↔C++ 추론 100% 정합성과 7/7 상황 반응 프로브를 검증합니다.
     - **비주얼 시나리오 검증 & 3종 에디션 완전 분리 (`Admin` / `Demo` / `Release`)**: [tools/rl_env/replay_viewer.py](tools/rl_env/replay_viewer.py)가 3개 트랙 전투 장면을 프레임 단위로 재생하는 오프라인 HTML5 리플레이 뷰어([rl_replay_viewer.html](docs/code/rl_replay_viewer.html))를 생성합니다. 빌드 파이프라인은 `build.ps1 -Edition Admin|Demo|Release|All`로 **3가지 독립 에디션**을 별도 빌드 폴더(`build/`, `build_demo/`, `build_release/`)에 분리 컴파일합니다:
       * **관리자 버전 (`-Edition Admin`, `src/dev/AdminToolModule.cpp` 포함)**: **`F9`**(RL 디버그), **`F10`** / `--dev-mode` / ESC **`관리자 [F10]`**(3-탭 드래그 콘솔: ① **능력치** — 레벨·엽전·기본 4스탯·도력·업·11종 전투 스탯 보정치 자유 상하향/초기화, ② **스킬** — 전 스킬 개별/일괄 해금·잠금·성취 `1성~12성(대성)~극성`·숙련도 `0~100%` 상하향·장착/슬롯 제어, ③ **월드·도구** — 완전 회복·무적·쿨 초기화·`F11` JSON/RL 핫리로드·리스폰·8개 지역 즉시 이동) 및 `--smoke-test`·`--rl-env` 포함.
       * **체험판/데모 버전 (`-Edition Demo` → `dist/JangbaekRPG_Demo/`, `src/edition/DemoOverlayModule.cpp` 포함)**: 관리자/스모크/RL 브릿지 코드 및 `dev.*` 문자열을 바이너리·`data.pak`에서 **완전 제거**하고, 대신 체험판 공식 배지·**`H` 키 / 로비 / ESC 체험판 종합 안내 모달(정식판에서 의도적으로 숨기는 도력·성취/극성·심상 거울 자아·업·둔갑술 시스템 상세 해설 + 향후 정식판 5대 개발 로드맵)**·능력치/비급서 내 체험판 전용 팁·승리 화면 감사/로드맵 카드를 제공합니다.
       * **정식 버전 (`-Edition Release` / `-Shipping` → `dist/JangbaekRPG_Release/`)**: 관리자 코드(`src/dev/`)와 체험판 가이드 코드(`src/edition/`), 그리고 `dev.*`/`rl.debug_*`/`demo.*` 문자열을 바이너리·암호화 `data.pak`에서 **모두 완전 제거**하여 플레이어가 직접 세계의 규칙을 탐험·발견하는 순수 RPG 경험을 제공합니다.
   * `JangbaekRPG.exe --smoke-test`: 전체 JSON(652개 문자열, 19종 무공·도술·경공·심법, 14종 아이템, 20종 몬스터 아키타입/치명타/회피, 1종 보스, 27명 NPC, 28종 의뢰, 14종 맵 기대 레벨)·114개 PNG 텍스처·A\* 경로·스킬 슬롯/코스트·스킬 캐스팅(시전 FX·성취 단계별 가부좌 108/109/110 자동 전환·기절 시 취소)·구천뇌법(타겟 균등 분배·선업 비례 추가 피해·성취 1→2→4줄기·극성 전류 보호막·분리 한자 진언)·무술/도술 성취/돌파·심상 공간·대화 선택지·둔갑술·네임드 영구 기록·조건부 포탈 봉쇄·확장 RL 관측(30d/24d) & 순수 C++ MLP 추론기·격리된 `AdminToolModule`(능력치·스킬 상하향/잠금·해금)·실시간 핫리로드·다중 슬롯 저장/불러오기 & 통합 ESC 시스템 메뉴·소비 아이템 전용 퀵슬롯 4칸(0.4초 공용 쿨타임)·키매핑 흐름을 자동 검증합니다.
5. **데이터 드리븐 UI 레이아웃 (`data/ui_layout.json`) & 기획자용 통합 툴 (UI 11탭 + CLI)**
   * [tools/designer_core.py](tools/designer_core.py)에 **고급 맵 에디터(브러시 크기 `1~9`·대칭 그리기·드래그/정밀 직사각형[좌상단/중심 기준·채움/테두리]·직선·수학 함수 곡선[일차·이차·사인·코사인·원/타원 + 위/아래 채움]·영역 스탬프 복사/반전/회전·일괄 치환·무작위 흩뿌리기·실시간 미리보기·Undo/Redo)**·**지역 기대 레벨 & 몬스터 EXP/드랍·퀘스트 일괄 보상·누적 경험치 기댓값 시뮬레이터(`balance` CLI, GUI 탭 10 `10. 몬스터·지역 밸런스` 3-서브탭)**·**오디오·BGM 리소스 & 상태별 동적 분기 · GameAudioForge `gaf_batch_v1` 요청서 작성/발송 및 수신함(`audio_inbox/`) 반입 관리자(`audio` CLI, GUI 탭 11 `11. 오디오·BGM 리소스` 3-서브탭, `data/audio.json` + `data/audio_requests.json` + `contracts/audio/` + `assets/music/`)**·아트 업로드·**아트 시안 스테이징/비교 시트 & 다중 선택/보류 검토기(`art-stage decide/decisions/apply-decisions`, GUI 탭 9 `아트 시안 검토`, `art_staging/`)**·**스토리 시나리오 초안·피드백·개정·승인 워크플로우(`story`, `docs/designer/story/`)**·**무기 손 소켓 시각 편집기(`socket`, GUI 탭 8 `무기 손 소켓`, `data/weapon_sockets.json`)**·아트 요구사항 큐(**Pending → AI 이미지 생성 모델 5종(`Gemini Image`/`Imagen`/`OpenAI`/`로컬 SD WebUI`/`dry_run`) 직접 호출·자동 RGBA 투명 배경 후처리·`art_staging/` 시안 등록, 탭 3 + `art-req generate`**)·JSON 편집/검색·로비/HUD WYSIWYG 편집·스킬 파이프라인 조합·**역할별 권한 분리 Markdown 문서 편집(`docs --role designer|art|code`)**·교차 무결성 검증을 분리하고, 데스크톱 GUI([tools/designer_ui.py](tools/designer_ui.py))와 CLI([tools/designer_tool.py](tools/designer_tool.py))가 동일 코어를 공유합니다. 상세 CLI 문서는 [docs/code/designer_tool_cli.md](docs/code/designer_tool_cli.md)를 참조합니다.

### 1.4 프로젝트 디렉토리 구조
```text
├── AGENTS.md                 # Antigravity 상시 프로젝트 컨텍스트 및 모드 규칙 ([에이전트]/[기획자]/[아트]/[조언])
├── CMakeLists.txt / build.ps1 # CMake 빌드 설정 및 Windows 자동 빌드 스크립트
├── launch_designer_tool.ps1  # 기획자용 통합 툴(UI/CLI) 원클릭 실행 스크립트
├── audio_send_requests.bat   # GameAudioForge 음원 제작 요청 정리 및 발송 (gaf_batch_v1) 배치 파일
├── audio_import_inbox.bat    # audio_inbox/ 생성 음원·JSON 일괄 반입 및 검증 배치 파일
├── docs/
│   ├── code/                 # 개발자 문서 (architecture.md, designer_tool_cli.md)
│   ├── designer/             # 기획자 문서 (game_design.md, tile_design.md)
│   └── art/                  # 아트 문서 (art_resources.md)
├── contracts/
│   └── audio/                # 외부 음원 생성 프로젝트(GameAudioForge) 동기화용 SSOT 계약 번들 (contract.md, schema.json, context.json)
├── audio_inbox/              # GameAudioForge 납품 결과물(`jangbaek_audio_v1`) 수신함 (.gitignore, README.md만 추적)
├── data/                     # JSON 스펙(13종: dosul_chants.json 포함), strings.json, art_requests.json, art_mapping.txt, maps/*.txt(6종)
├── assets/                   # 정식 PNG 아트 리소스 56종 (tiles, characters, monsters, boss, npcs, items, effects)
├── art_staging/              # [아트 모드] 시안 비교·피드백 전용 로컬 스테이징 폴더 (.gitignore, README.md만 추적)
├── tools/                    # generate_art.py + pack_release.py(배포·차분 패치 패커) + test_patch_e2e.py + 기획자용 툴 (designer_core/ui/tool.py)
└── src/
    ├── main.cpp              # 단일 진입점 (GameManager::Get().Run / --manifest-url / 조건부 dev 러너 분기)
    ├── core/                 # Types.h, IManager.h, Version.h, PatchClient, CryptoAEAD, AssetPack(VFS), SpatialGrid, RLPolicyModel, GameManager
    ├── dev/                  # 개발/QA 전용 격리 러너 (SmokeTestRunner, HeadlessRLEnvRunner — -Shipping 빌드 시 제외)
    └── managers/             # 12개 IManager 구현체 (Data, Resource, Audio, Input, Map, Economy, Quest, Entity, Combat, Skill, Save, UI)
```

---

## 2. 기획

상세 명세는 [종합 게임 기획 문서](docs/designer/game_design.md) 및 [타일·맵 설계 문서](docs/designer/tile_design.md)에 정리되어 있습니다.

### 2.1 세계관 및 메인 스토리 1막 ([시나리오 검토 시트](docs/designer/story/main_act1.md))
어린 시절 장백산(백두산) 기슭 **갑산부 운흥촌(甲山府 雲興村)**에서 이름 모를 도사(**장백산 청운도사**)에게 글공부를 배우고 무관 출신 아버지에게 무술을 익힌 주인공 **이도**는 무과(武科) 급제 후 한양에서 근무하다 현실과 이상의 괴리에 낙향한다.  
조선시대 실제 역로 **경흥대로(한양 흥인지문 → 누원·포천 → 철원·김화 → 회양 철령 → 안변·함흥·북청 → 갑산부·삼수 → 혜산진 → 운흥촌)**를 거쳐 고향에 돌아온 뒤, 자취를 감춘 글 스승 **장백산 청운도사**를 찾아 나서는 연속 스토리 퀘스트 5부작(`ms1_01_return_unheung` → `ms1_05_jangbaek_sanctum`)이 메인 스토리 1막을 이루며, 제3장(`ms1_03_doryeok_awakening`)에서 **특수 능력치 `도력(道力)`**이 최초로 개안된다.

### 2.2 조작키 · 스탯(특수 스탯 도력) · 무술/도술 스킬 (`data/player.json`, `data/skills.json`)
* **이동**: `WASD` / 방향키 (8방향 이동)
* **전투 & 무술/도술/경공**: `J` / `Space` / 좌클릭(기본 검격), **`1~0` 키**(장착 무술·도술 슬롯 1~10 — 기본 3슬롯, 최대 10슬롯 확장), 우클릭(1번 스킬 빠른 시전), **`Left Shift`(구르기 — 뇌려타곤)**, **`F`(전용 경공 스킬 발동)**
* **상호작용 / 루팅 / UI / 저장 / 설정 / 관리자 도구 / 종료**: `E`(NPC 대화·서비스 / 약초 채집 / 실내 출입), **`Z`(수동 루팅 — 바닥 아이템 줍기; 설정에서 자동 루팅 ↔ 수동 루팅 전환 가능)**, `C`(스탯창 — 기본 4스탯 + **특수 스탯 도력**), `K`(스킬북), **`R`/`T`/`G`/`V`**(하단 우측 자유 등록 소비 아이템 4슬롯 — 좌클릭 사용·우클릭 순환 교체·0.4초 공용 쿨타임), `I`(인벤토리·장비·소비 퀵슬롯 등록), `Q`(퀘스트 일지), **`M`(한반도 전체 지도 / 미니맵 클릭)**, `F5`(현재 여정 슬롯 빠른 저장 — 새로운 여정은 빈 슬롯에 자동 할당), **`ESC`**(**통합 시스템 메뉴 — 능력치/비급서/행낭/의뢰/지도/[개발 빌드: 관리자] 바로가기 + 동적 슬롯 저장·불러오기 + 자동/수동 루팅 & 조작키 설정 + 음향·음량 설정 + 게임 종료**), `O`(통합 시스템 메뉴 설정 탭 바로 열기), **`F9`**(RL 디버그 오버레이), **`F10`**(**관리자 테스트 모드 — 능력치·스킬 상하향 및 해금/잠금·월드/도구 콘솔**), **`F11`**(밸런스·오디오 JSON·RL 모델 실시간 핫리로드)
* **최대 경지(레벨) 확장 (`max_level: 30`) & 4대 기본 스탯 + ★특수 스탯 `도력(道力)`**:
  * **최대 경지 30 (`Lv 1 ~ 30`)**: 경흥대로 14개 지역 기대 레벨(`Lv 1` 한양 ~ `Lv 24` 용암동굴)과 보스·심상 수련 성장 곡선에 맞춰 레벨 상한을 10에서 30으로 확장했습니다.
  * 기본 스탯: 근력(STR)·신법(AGI)·영력(INT)·기연(LUK) — 레벨업 수련 점수 투자 가능
  * **특수 스탯 `도력(道力, doryeok)`**: **레벨업 점수로는 절대 투자 불가** (스토리·기연 보상으로만 획득). 도력 1당 **기력 총량 +15**, **도술 위력 +8%** 상승!
* **코스트 체계 & 낮은 자연 회복 + 전용 회복 스킬 (총 18종)**:
  * **내공(MP → 무공/경공 소모, 자연 회복 `1.2/s`)** / **기력(Energy → 도술 소모, 자연 회복 `1.5/s`)**
  * **무술(7종)**: 초식 `회풍참`·`벽력장`·`맹호 연격`·**`운기조식`(내공 회복)** + 심법 `철검 심법`·`백호 투기`·`검기 여진`
  * **도술(10종)**: 초식 `청심 호신부(護)`·`도깨비불 부적(火)`·`축지보(縮)`·`삼매진화부(炎)`·`팔괘 천뢰진(雷)`·`혈기전환술(血)`·`산신령의 가호(神)`·**`청운 도인법(氣, 기력 회복)`** + 심법 `청운 토납법`·`위기 호신진(護)`
  * **경공 보법(1종)**: `청풍 경공보` (`F` 전용 슬롯 장착, 내공 소모)

### 2.3 맵 구성 및 타일 데이터 규칙 (`data/maps.json`, `data/maps/*.txt`, 총 13종)
* **신규 캐릭터 시작 지점 (`data/player.json`)**: **① 한양 흥인지문 거리 (`map_hanyang`, `[8, 25]` 종로 안전지대)**에서 시작해 경흥대로 7개 지역을 거쳐 고향 **⑧ 운흥촌 (`town`)**으로 귀향합니다.

| 맵 ID | 지역명 | 크기 | 역할 및 주요 요소 |
| :--- | :--- | :---: | :--- |
| `map_hanyang` | ① 한양 흥인지문 거리 | **`80×52`** | **신규 게임 시작 지점** · 왼쪽=도성 안(종로 고서점·3갈래 잠입) ↔ 한양도성·반원형 옹성·오간수문 ↔ 오른쪽=성밖 경흥대로 (`props 701·702`) |
| `map_pocheon` | ② 누원 · 포천 축석령 | `64×40` | 누원점 주막촌 → `sine` 소나무 고개길 · 축석령 돌탑 3기 순서 퍼즐 (`props 703·704`) |
| `map_cheorwon` | ③ 철원 · 김화 고석정 | `64×40` | 김화 역참 → 현무암 협곡·한탄강·고석정 바위섬 누각 · 보부상 하이브리드 호위 (`props 705·706·707`) |
| `map_cheollyeong` | ④ 회양 · 철령 관문 | `64×40` | 회양 약초 계곡 → 원형 팔괘 운무 도당 · 이항복 시조 4등불 추리 퍼즐 (`props 708·709·717·718`) |
| `map_hamheung` | ⑤ 안변 · 함흥 · 북청 장터 | `64×40` | 함흥 감영 광장 + 북청 사자놀음 원형 무대 장터 · 벽사 큰북 3기 & 불가사리 (`props 710·711`) |
| `map_gapsan` | ⑥ 갑산부 · 삼수 설산 | `64×40` | 삼수갑산 유배 오두막 → 얼음 계곡 다리 → 개마고원 분지 · 혹한 화로 3기 & 장산범 (`props 712·713`) |
| `map_hyesan` | ⑦ 혜산진 압록강 진보 | `64×40` | 북쪽 압록강·국경 성벽 아래 서부 군영 → 3연속 원형 봉화대 보루 & 두억시니 (`props 714·715`) |
| `town` | ⑧ 운흥촌과 장백산 대지 | **`96×64`** | **고향 귀향지 · 단일 심리스 오픈월드(6개 구역)**: 운흥촌 마을(안전지대, 장승 `716`, NPC 8명, 실내 2곳) + 동쪽 뒷산 + 태백 산길 대숲 + 운흥 남쪽 계곡 + 도깨비 고개 + 화귀 화산 분지 |
| `interior_elder` / `interior_inn` | 운흥촌 이장 집 / 산중 주막 | `16×12` | 마을 실내 특수 구역 (`[E]` 상호작용 출입 `interact_only: true`) |
| `field` / `boss_room` / `lava_crypt` | 태백 협곡 / 도깨비굴 / 용암동굴 | `32×24` / `24×18` | 외곽 던전 & 보스 **대도깨비 왕 쇠뿔** 알현실 |

### 2.4 NPC · 몬스터 · 퀘스트 · 아이템 요약
* **NPC 27명 (`data/npcs.json`)**: 운흥촌 마을 NPC 8명(운흥촌 이장 최노인·보부상 박서방·신비의 연못·산포수 김덕수·청운 도사·대장장이 쇠돌이·산사 노승·주모 월향) + 한양~혜산진 7개 경흥대로 지역 NPC 19명.
* **몬스터 20종 (5대 스탯 아키타입 + 14개 지역 기대 레벨 `Lv 1~24` 연동) + 강화된 보스 1종**: 각 몬스터는 **전사형(`bruiser`)·민첩형(`agile`)·술사형(`mystic`)·방벽형(`tank`)·균형형(`balanced`)** 아키타입과 4대 스탯·치명타율·회피율·선제성(`default_aggressive`)을 가지며 기획자 툴(탭 10 / `balance`)에서 지역별 평균 레벨에 맞춰 자동 조율됩니다. 한양 병조 포졸 3종·포두 대장 강철수는 경계령(`hanyang_curfew_alert`) 발령 시 선제·수색 모드로 전환되며, 보스 **대도깨비 왕 쇠뿔**은 최종 보스 위상에 맞게 스펙(`HP 1850 / ATK 54 / DEF 18`, 2페이즈 화염구·장판·돌진 고속화)이 대폭 상향되었습니다.
* **퀘스트 28종 (`data/quests.json`)**: **한양 3단계 도입 체인(사직 무관의 작별 → 옛 서찰·병조 판서 치부 장부 분실 오인 추포령 발령 → 흥인지문 잠입/전투 분기)** + 경흥대로 2~7장 + 운흥촌 메인 5부작 & 마을 의뢰 10종 + **선업/악업 분기 서브 퀘스트 4종(`sq_karma_*`)** + **NPC 없는 시스템 성취 돌파 의뢰(`map_mindscape`)**.
* **아이템 14종 (`data/items.json`)**: 소비 4종(`산삼 달임물`, `도깨비 쑥떡`, `천년 산삼고`, **`둔갑술 부적` — 소모성 도술 `둔갑술` 시전**), 무기 5종(`단도`·`환도`·`태을 목검`·`사인참사검`·`적염 칠지도`), 방어구 4종(`무명 도포`·`청운 도사복`·`두정갑`·`흑철 용린갑`), 유물 1종(`산신령의 옥패`).

---

## 3. 아트

전체 리소스 목록·프레임 규격·아트 컨셉은 [아트 리소스 명세서](docs/art/art_resources.md)에 정의되어 있습니다.

### 3.1 아트 컨셉 및 리소스 매핑 체계
* **비주얼 스타일**: 조선시대 산중 판타지 2D 픽셀아트 (한옥·기와·소나무·약초 꽃밭·장승 관문, 갓·도포·환도의 조선 검객, 산짐승·도깨비·대도깨비 왕 쇠뿔, 신비의 연못, 상평통보 화폐 아이콘).
* **번호-경로 매핑 분리**: 모든 리소스는 고유 정수 ID와 상대 경로가 기록된 [data/art_mapping.txt](data/art_mapping.txt)로 관리되며, 게임 로직은 파일 경로를 직접 하드코딩하지 않고 Art ID만으로 텍스처를 조회합니다.

### 3.2 현재 등록 리소스 대역 및 규격 요약 (총 105종 PNG)
| Art ID 대역 | 카테고리 | 수량 | 규격 / 프레임 구조 | 저장 경로 |
| :---: | :--- | :---: | :--- | :--- |
| `1 ~ 25` | 지형 타일 (기본 16종 + 초가 지붕/벽 + 7개 지역 전용 타일: 한양 돌길·포천 돌탑·철원 현무암·철령 시비·함흥 광장·갑산 화로·혜산진 봉화) | 25 | `32×32` 단일 타일 | `assets/tiles/` |
| `101 ~ 110` | 조선 산중 검객 HD-2D (`Idle`, `Walk`, `Attack 3단 103/105/106`, `Roll 104`, `Dosul 도술 시전 107`, **`Meditate 운기조식 3단계 108 기본 / 109 10할 돌파 대기 / 110 극성`**) | 10 | **`384×768`** (`96×96` × 4프레임 × **8방향 행**, 월드 `48×48` 표시) | `assets/characters/` |
| `201 ~ 213` | 필드 몬스터 HD-2D (산짐승·도깨비 9종 + 한양 병조 포졸 3종 `210·212·213` + 포두 대장 강철수 `211`) | 13 | **`320×80`** (`80×80` × 4프레임, 월드 `40×40`) | `assets/monsters/` |
| `301` | 보스 '대도깨비 왕 쇠뿔' HD-2D (`dokkaebi_king.png`) | 1 | **`640×320`** (`160×160` × 4프레임 × 2행: 1페이즈/광폭화, 월드 `80×80`) | `assets/boss/` |
| `401 ~ 420` | 운흥촌 마을 NPC 8명 + 경흥대로 7개 지역 NPC 12명 HD-2D | 20 | **`320×80`** (`80×80` × 4프레임, 월드 `40×40` 표시) | `assets/npcs/` |
| `501 ~ 513` | 조선 아이템 아이콘 13종 (산삼 달임물·쑥떡·환도·태을 목검·사인참사검·도사복·두정갑·흑철 용린갑·옥패·칠지도 등) | 13 | `32×32` 아이콘 | `assets/items/` |
| `601 ~ 605` | 전투 이펙트 & UI (참격·회오리·화염구·상평통보·**도술 화(火) 결계진 샘플 `605`**) | 5 | `128×32` / `32×32` / `384×96` (4프레임) | `assets/effects/` |
| `701 ~ 718` | 대형 맵 오브젝트 / 프롭 HD-2D (한양 화로·돌문, 포천 돌탑, 철원 꺽지바위·수레·나루터, 철령 4석등 `A/B`, 함흥 큰북, 갑산 화로, 혜산진 봉화대, 운흥촌 장승) | 18 | 비정방형 `64×72` ~ `96×96` (Y-Sort & 점화 전환) | `assets/props/` |

### 3.3 아트 에셋 생성 · 시안 검토(`art_staging/`) · `[아트 모드]` 전담 워크플로우
* **2단계 시안 검토 & 승격 워크플로우 (`art-stage`)**: `[아트 모드]`에서는 신규 생성/교체 시 `assets/`에 바로 덮어쓰지 않고, 먼저 로컬 전용 [art_staging/](art_staging/README.md)에 **기본 3안(`v1_A` / `v1_B` / `v1_C`)**과 체커보드 1x/2x 비교 시트(`preview_sheet.png`)를 생성해 사용자 검토·피드백을 거친 뒤, 확정 지시 시 `art-stage approve`로 정식 승격(`assets/` 배치·`data/art_mapping.txt`·`docs/art/art_resources.md` 자동 동기화)합니다. 승인된 세션 폴더는 추후 참고/재활용을 위해 `approved` 상태로 유지되며 필요 시 `art-stage discard` / `clean`으로 정리할 수 있습니다.
* **일괄 생성 및 업로드**: [tools/generate_art.py](tools/generate_art.py) 및 기획자 툴(`art-stage` / `art upload` + `docs --role art`)로 PNG 리소스 등록과 문서 자동 동기화를 지원합니다.
* **`[아트 모드]` 전담 작업**: [AGENTS.md](AGENTS.md)에 정의된 `[아트 모드]`로 전환하면 [data/art_requests.json](data/art_requests.json)의 요구사항을 기반으로 코드/기획을 건드리지 않고 시안 생성·피드백 반복·최종 승격·검증만 안전하게 수행할 수 있습니다.

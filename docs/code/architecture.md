# 코드 아키텍처 및 확장 가이드 (Architecture & Extension Playbook)

이 문서는 《산중비록: 도깨비 숲의 검객》의 **C++17 엔진 구조, 매니저 간 순서 계약, 데이터-코드-툴 연동 지도, 기능 확장 절차, 핵심 불변 규칙(Invariants)**을 압축 정리한 설계 지도입니다.  
세부 라인 번호나 단순 수치 변경은 기록하지 않으며, **매니저·데이터 스키마·확장 포인트·순서 제약이 바뀔 때만** 갱신합니다.

---

## 1. 매니저 생명주기 및 순서 계약 (Lifecycle & Ordering Contracts)

전역 진입점은 단일 싱글톤 `GameManager`([src/core/GameManager.h](../../src/core/GameManager.h)) 하나뿐이며, 12개 기능 모듈이 모두 `IManager`([src/core/IManager.h](../../src/core/IManager.h))를 구현해 `m_managers` 벡터에 소유·등록됩니다.

### 1.1 `Init()` / `Shutdown()` 고정 순서
`GameManager::GameManager()`의 `m_managers` 등록 순서를 그대로 사용하며, 종료 시 정확히 역순으로 해제합니다.

```text
Init (1 → 12):
  Data → Resource → Audio → Input → Map → Economy → Quest → Entity → Combat → Skill → Save → UI

Shutdown (12 → 1):
  UI → Save → Skill → Combat → Entity → Quest → Economy → Map → Input → Audio → Resource → Data
```

* `DataManager`가 모든 `data/*.json`과 `strings.json`을 먼저 로드해야 `ResourceManager`가 전체 텍스트에서 UTF-8 한글 글리프를 자동 수집하고 텍스처를 로드할 수 있습니다.
* `EntityManager` 초기화 시점에는 `SkillManager::Init()`이 아직 실행 전이므로, `SkillManager::GetPassiveBonusStats()`는 미해금 상태에서 빈 맵을 안전하게 반환하고 `SkillManager::Reset()`이 `EntityManager::RecalculatePlayerStats()`를 재호출해 상시 심법 능력치를 반영합니다.

### 1.2 `StartNewGame()` 초기화 순서 계약
```text
1. Economy::Reset()                 (초기 골드·장비·강화 단계 초기화)
2. Quest::Reset()                   (의뢰 상태 초기화)
3. Combat::ClearTransientEffects()  (투사체·장판·이펙트 제거)
4. Skill::Reset()                   (기본 3슬롯·1경지 스킬/상시 심법 해금)
5. Entity::ResetPlayerFromSpec()    (4대 스탯 + 상시 심법 포함 최종 HP/MP/ATK/DEF 계산 후 만충)
6. Save::ResetPlayTime() → UI::CloseAllPanels() → ChangeMap(startMap)
```
> **핵심 계약**: `Skill::Reset()`은 반드시 `Entity::ResetPlayerFromSpec()`보다 먼저 호출되어야 시작 경지 상시 심법의 능력치가 첫 프레임 최대 생명력·내공에 반영됩니다.

### 1.3 `SaveManager::LoadGame()` 역직렬화 순서 계약
```text
1. Economy::Deserialize()           (장착 무구·강화 단계 복원)
2. Quest::Deserialize()             (의뢰 진행도 ID 기준 복원)
3. Entity::ResetPlayerFromSpec() + DeserializeWorld() (보스 처치 플래그 복원)
4. ChangeMap(savedMapId)            (맵·스폰 로드)
5. Entity::DeserializePlayer()      (좌표·레벨·스탯·영구 보상 복원)
6. Skill::Deserialize()             (확장 슬롯·장착·해금 복원 → 내부에서 RecalculatePlayerStats() 호출)
```

### 1.4 프레임 `Update` / `Render` 순서
* **입력 차단 우선순위**: `ExitDialogOpen` 최우선(월드 시뮬레이션 정지) → `Title` / `GameOver` / `Victory` 화면 → `Playing` 상태에서 `m_managers` 순차 `Update(dt)` → `UpdateCamera(dt)`.
* **렌더링 계층 (`RenderFrame`)**:
  1. **사전 오프스크린 베이크(`BeginDrawing()` 직전)**: `Map::PrepareVisibleChunks()` (신규 진입한 `16×16` 타일 청크를 `RenderTexture2D`로 지연 베이크 — `BeginMode2D` 내부 FBO 전환 충돌 방지)
  2. **월드 공간(`BeginMode2D`)**: `Map::Render()`(프러스텀 컬링 청크 드로우 + 가시 범위 애니메이션 오버레이) → `Combat::RenderGroundEffects()`(예고 장판) → `Entity::Render()`(`SpatialGrid` 프러스텀 컬링 + Y-Sorting) → `Map::RenderWarpLabels()`(근접 워프 이름표·`[E]` 출입 프롬프트) → `Combat::Render()`(투사체·이펙트·플로팅 텍스트)
  3. **화면 공간**: `UI::Render()` (HUD + 심리스 구역 배너 → 보스바 → 의뢰 트래커 → 1-드로우콜 베이크 로컬 윈도우 미니맵 → 액션바 → 토스트 → 팝업 패널 → 종료 모달)

---

## 2. 데이터 ↔ C++ ↔ 기획자 툴 영향 매트릭스 (Impact Matrix)

새로운 필드나 콘텐츠 타입을 추가할 때 **어느 파일들을 함께 손봐야 하는지** 한눈에 확인하는 체크리스트입니다.

| 데이터 파일 | 핵심 C++ 소비처 | 기획자 툴 연동 (`tools/`) |
| :--- | :--- | :--- |
| `data/skills.json` + `data/dosul_chants.json` | `Types.h`(`DosulChantSpec`, `SkillCostType::Cast`, `SkillCostEntry`, `SkillSpec::costs[]` 다중 동시 코스트, `AnimState::Meditate`/`ThunderRite`, `PlayerAnimSpec::{meditateArtId=108, meditateBreakthroughArtId=109, meditateGeukseongArtId=110, thunderRiteArtId=111}`, `ActiveSkillCastState`[`sealSfxPlayed` 포함], `SkillSpec`: `castTime`/`castAnim`/`castAnimArtId`/`castFxStyle`/`castFxColor`/`castCancelOnStun`/`castMoveLocked`/`castGlyph`/`castChantId`/`castTalismanArtId`/`castSfxId`/`sealSfxId`/`execSfxId`/`basePassiveId`/`masteryGainPerCast`, `SkillMasteryState`, `SystemBreakthroughQuest`, `SkillKind::Gyeonggong`, `StatusEffectState::electricShieldTimer/ArtId`), `DataManager::LoadSkills`/`LoadDosulChants`, `ResourceManager::LoadUIFont`(분리된 `data/dosul_chants.json` 한자 전체 + `cast_glyph` 전용 48px 도술 붓글씨 아틀라스 경량화 및 실글리프 래스터 검증), `SkillManager`(전투 초식·복합 다중 코스트 원자 검증/차감·시전 상태 머신 & 기절 취소·**`thunder_rite_strike` 원자 효과: 범위 내 타겟팅 피해 균등 분배[단일 극대화] · 선업 `goodKarma` 비례 추가 피해 · 성취 단계별 1→2→4줄기 연쇄 천뢰 · 극성 전류 보호막+버프 · 3단계 SFX 시전/발령/낙하**), `CombatManager`(`SpawnThunderRiteStrike`/`ExecuteSingleThunderStrike`/`RenderScreenFlash` — 신성 천뢰 광기둥 `607`·착탄 팔괘 링 `608`·대상별 전류 아크·0.1초 수묵 역광 플래시), `EntityManager`(`RenderPlayerCastingFx`: 존상 단전 붉은 태양·뇌공/전모 광배·3단 부두/부신/부각 뇌부 `606`·회전 원주/세로쓰기 한자 진언·극성 전류 보호막 오라 `609`), `UIManager::RenderSkillPanel`/`RenderMindscapeDecisionOverlay` | `designer_core.py`(`DESIGN_DOCS["dosul_chants"]`, `SKILL_EFFECT_CATALOG["thunder_rite_strike"]`, `SKILL_COST_TYPES`, `normalize_skill_costs`, `create_skill`, `update_skill_meta`, `validate_skills`[`cast_chant_id` 교차 검증 포함]), `designer_ui.py`(탭 7 복합 코스트 편집기), `designer_tool.py`(`skill`, `doc --doc dosul_chants`) |
| `data/items.json` | `Types.h`(`ItemSpec`, `ItemVisualSpec`), `DataManager::LoadItems`, `ResourceManager`(GLSL 330 HSV 색상대역 방어구 팔레트 스왑 셰이더), `EconomyManager`, `EntityManager::RenderPlayer`(8방향 무기 손 소켓·오라)·`RecalculatePlayerStats`, `CombatManager`(무기별 검기 색상), `UIManager::RenderShopPanel`/`RenderInventoryPanel` | `designer_core.py`(`DESIGN_DOCS["items"]`, `validate_all` — `visual.weapon_art_id` 검증 포함) |
| `data/quests.json` | `Types.h`(`QuestSpec`: `altKillTargetId`/`alertEventId`, `onAcceptWorldFlag`/`onCompleteWorldFlag`, **`systemIssued`/`choices[]` 선업·악업 선택 분기**), `DataManager::LoadQuests`, `QuestManager`(`kill`/`talk`/`gather`/`deliver`/`stealth`/`puzzle`/`escort`/`clue` + 월드 트리거 `_world_flags` + **선택지 기반 `GrantKarma`**), `EntityManager`(NPC 마커·채집·기믹·호위·선제성·업 스탯), `UIManager`(트래커·일지 시스템 돌파 의뢰·선택지 대화) | `designer_core.py`(`validate_all` — 8종 목표·월드 플래그·`choices`·`system_issued` 검증) |
| `data/npcs.json` | `Types.h`(`NpcSpec`: `frameSize`·`renderSize` 분리), `DataManager::LoadNpcs`, `EntityManager::RenderNpc`, `UIManager::InteractWithNpc`/`RenderNpcServicePanel` | `designer_core.py`(`validate_all` — 역할·상점 아이템·좌표 통행성 검증) |
| `data/tiles.json` + `data/maps/*.txt` + `data/maps.json` | `DataManager`(`MapRegionSpec`, `WorldMapPinSpec`, `WarpSpec::interactOnly`, **`MapInteractableSpec`(통합 맵 오브젝트/프롭 `prop` + 비정방형 스프라이트 `art_id`/`lit_art_id`·`render_w/h`·밑둥 충돌 `collision_radius`·Y-Sorting)**), `MapManager`(프러스텀 컬링·`16×16` 청크 캐시·Bounded Local A\*·심리스 `regions[]`·베이크 미니맵 & `BuildTerrainPreviewTexture`·근접 워프 이름표/출입 프롬프트), `EntityManager`(`TryInteractWarp`, `TryInteractMapObject`, `IsBlockedByMapProps`, `RenderMapObject` Y-Sorting, `RenderGuardVisionAndRelays`, `UpdateEscortMission`), `UIManager::RenderMinimap`/`RenderWorldMapPanel` | `designer_core.py`(`map` 편집·`props`(701~799) 아트 카테고리·`interactables[].art_id`/`lit_art_id` 검증·`validate_maps`), `docs/designer/tile_design.md` |
| `data/strings.json` | `DataManager::GetText`/`FormatText`/`GetDosulFontCandidates`, `ResourceManager::LoadUIFont`(UI 볼드 폰트 + 도술 붓글씨 한자/한글 전용 폰트 자동 글리프 수집), 전체 매니저/UI | `designer_core.py`(`DESIGN_DOCS["strings"]`) |
| `data/ui_layout.json` | `Types.h`(`UILayoutSpec`), `DataManager::LoadUILayout`, `UIManager`(로비[이어하기 시 항상 전체 슬롯 선택 메뉴 표시]·하단 좌측 스킬 전용 `action_bar`·하단 우측 소비 아이템 전용 `item_quick_bar`[행낭 상단 4슬롯 프리뷰 & 아이템별 `[R][T][G][V]` 원하는 슬롯 직접 지정/교체/우클릭 비우기 `EconomyManager::AssignConsumableToSlot` · 하단 바 우클릭 순환 · 0.4초 공용 쿨타임 `UseQuickItemSlot`/`CycleQuickItemSlot`]·**멀티 윈도우 Z-Order & 클릭·드래그 창 이동(`ApplyDraggablePanelRect`, `BringPanelToFront`, `IsPanelInteractive`)**·통합 `ESC` 시스템 메뉴 `exit_panel`[유틸 5종 비종료 중첩 호출 + 동적 다중 슬롯 1~N 저장/불러오기 및 스크롤 + 조작키 설정 탭 + **음향·음량 설정 탭(Master/BGM/전투 SFX/UI SFX 드래그 슬라이더·음소거·테스트·기본값 복원)** + 종료]) | `designer_core.py`(`lobby`/`ui-hud` 편집·`validate_ui_layout`) |
| `data/art_mapping.txt` + `assets/**` | `ResourceManager::LoadAllTextures` (`ArtID → Texture2D`) | `designer_core.py`(`art upload`/`verify`), `docs/art/art_resources.md` |
| `art_staging/<session>/` (로컬 전용 `.gitignore`) | 미확정 시안 검토 공간 (`CMakeLists.txt` `assets/` 미러링 대상 외) | `designer_core.py`(`*_art_stage_*`, `preview_sheet.png` 자동 생성), `designer_tool.py`(`art-stage`) |
| `docs/{code,designer,art}/*.md` | 역할별 설계 문서 (`code`: 개발자, `designer`: 기획자, `art`: 아트 생산자) 및 `docs/designer/story/` 시나리오 검토·피드백 대본 | `designer_core.py`(`DOC_ROLE_DIRS`, `*_role_doc*`, `*_story*`), `designer_tool.py`(`docs --role <role>`, `story`) |
| `data/player.json` / `monsters.json` / `bosses.json` / `data/rl_models/*.json` | `Types.h`(`AnimState::DosulCast`, `PlayerSpec::maxLevel`(30), 특수 스탯 `baseDoryeok`/`totalDoryeok`/`dosulPowerMult`, **몬스터 레벨·5대 아키타입·치명타/회피·드랍 테이블(`MonsterSpec::{level, archetype, statStr/Agi/Int/Luk, critChancePct, evasionPct, dropTable}`)**, **바닥 루팅 엔티티(`WorldLootDrop`, `LootDropEntry`)**, **맵 기대 레벨(`MapSpec::expectedLevel`)**, **몬스터 선제성 스펙 `defaultAggressive`/`aggroTriggerFlag` · 런타임 `MonsterAggroState::Passive/Aggressive`**, **병사 시야/경보 전파 `aiRole`/`visionRange`/`relayRange`**, **보스 RL MDP `BossActionId`(0..7)·`BossObservation`[24]·`BossSpec::rlModelPath`·`BossBTNode`**, **심상 거울 자아 `MirrorSelfObservation`[30]**), `RLPolicyModel`(순수 C++17 MLP 추론기), `DataManager`(`ReloadBalanceSpecs`), **`src/dev/AdminToolModule.{h,cpp}`**(완전 분리된 관리자 에디션 전용 모듈: `JANGBAEK_ENABLE_ADMIN_MODE=1`일 때만 컴파일·링크되며 Demo/Release에서는 0바이트 No-op 스텁 치환 — `F9`/`F10`/`F11` 핫키·실시간 핫리로드·레벨/기본4스탯/도력/업/엽전/11종 전투스탯 보정치 상하향·전 스킬 해금/잠금/성취/숙련도/장착 제어·3-탭 콘솔 UI 전담), **`src/edition/DemoOverlayModule.{h,cpp}`**(완전 분리된 체험판 에디션 전용 모듈: `JANGBAEK_DEMO_BUILD=1`일 때만 컴파일·링크되며 Admin/Release에서는 0바이트 No-op 스텁 치환 — 로비/HUD 체험판 배지·`H` 키 숨겨진 시스템 해설 및 향후 개발 계획 2-탭 모달·능력치/비급서 체험판 전용 팁·승리 화면 로드맵 안내), `EntityManager`(`SpawnLootDrop`/`SpawnMonsterLootDrops`/`UpdateLootDrops`[자동 루팅 자석 수집 ↔ 수동 루팅 키 수집]/`RenderLootDrops`/`RenderLootPickupPrompt`, `EvaluateMonsterAggroState`, `RefreshMonsterAggressionStates`, `PropagateGuardAlert`, `LoadBuiltInRLModels`, `ComputeHazardAndWallFeatures`, `StepBossPolicyDecision`, `StepMirrorPolicyDecision`, `SetBossRLPolicy`, `ExecuteBossAtomicAction`), `CombatManager`(몬스터 회피/치명타 1.45x·관리자 무적 훅·피격 시 `provokedByPlayer` 전환·처치 시 바닥 루팅 스폰), `SkillManager`(`ResetAllCooldowns`, `UnlockAllSkills`), `UIManager`(`RenderStatsPanel`, `RenderSkillPanel`, `RenderExitDialog`) | `designer_core.py`(`MONSTER_ARCHETYPES`, `get_balance_summary`, `set_monster_balance`[EXP/골드 직접 제어], `set/add/remove_monster_drop`, `list/set/batch_scale_quest_rewards`, **`simulate_exp_progression`[누적 경험치 기댓값 시뮬레이터]**, `set_region_expected_level`, `auto_balance_all_regions`, `boss-bt`, `validate_boss_bts`, `validate_all`), `designer_ui.py`(탭 10 `몬스터·지역 밸런스` 3-서브탭: 스펙/EXP/드랍 · 퀘스트 일괄 보상 · 누적 EXP 시뮬레이터), `designer_tool.py`(`balance`), `tools/rl_env/train_ppo.py`(MaskablePPO + Fictitious Self-Play 학습 및 `jangbaek_mlp_v1` JSON 익스포트) |
| `data/weapon_sockets.json` | `Types.h`(`WeaponSocketFrame`/`WeaponSocketSheet`), `DataManager::LoadWeaponSockets`/`GetWeaponSocket`, `EntityManager::RenderPlayer`(시트별 8방향×4프레임 수동 소켓 매핑) | `designer_core.py`(`*_weapon_socket*`, `validate_weapon_sockets`), `designer_ui.py`(탭 8 `무기 손 소켓`), `designer_tool.py`(`socket`) |
| `data/keybindings.json` | `InputManager`(30개 액션 매핑 + `saves/keybindings.json`, `loot_pickup`=`Z` · 글로벌 `auto_loot` 토글 저장 · `potion_1~4`=`R/T/G/V`·`world_map`=`M` 포함) + `Win32Ime`(`ImmAssociateContextEx` 자동 IME 전환·`GetAsyncKeyState` 물리 키 폴백), `SaveManager`(동적 슬롯 `SelectNewJourneySlot`/`FindNextEmptySlot`/`m_activeSlot` — 신규 여정 시작 시 기존 슬롯 1 덮어쓰기 방지), `UIManager::RenderExitDialog`(동적 슬롯 저장/불러오기 + 자동/수동 루팅 토글 & 조작키 설정 탭) | `designer_core.py`(`DESIGN_DOCS["keybindings"]`) |
| `data/audio.json` + `data/audio_requests.json` + `assets/music/**` + `contracts/audio/**` + `audio_inbox/` | `Types.h`(`AudioDefaultsSpec`[`uiSfxVolume` 포함], `AudioTrackSpec`[`bus`/`variantOf`/`pitchMin..Max`/`cooldownSec`/`maxVoices` 포함], `AudioRoutingRuleSpec`, `AudioConfigSpec`, `AudioBgmDecision`), `DataManager::LoadAudioConfig`/`ReloadBalanceSpecs`, **`AudioManager`**(초기화 시 전 BGM 스트림 및 SFX/UI 웨이브 프리로드 → 무지연 즉시 전환 `transition_sec: 0.0` 또는 병렬 크로스페이드 · 우선순위 기반 동적 상태 분기 `captain_alerted`/`guard_chasing`/`world_flag`/`boss_active`/`map_default`/`screen` + `tracks[].target_ids` 자동 폴백 · `SyncBgmImmediate()` 이벤트 즉시 동기화 · **`PlaySfx(idOrGroup)`**: `LoadWaveFromMemory` + `LoadSoundAlias` 제로카피 보이스 풀 · `variant_of` 라운드로빈 변주 · `pitch_min..max` 랜덤 피치 · `cooldown_sec` 스팸 방지 · `max_voices` 동시성 제어 · **4채널 독립 음량·음소거(`Master`/`BGM`/`전투 SFX`/`UI SFX`) & `saves/audio_settings.json` 영구 저장** · `F11` 실시간 핫리로드), `CombatManager`(`sfx_die_<monster_id>` 몬스터·보스별 사망음 우선 조회 → `sfx_monster_die` 폴백 포함)/`SkillManager`/`EntityManager`/`EconomyManager`/`QuestManager`/`UIManager`(ESC 음향 설정 탭 + 20종+ 게임플레이·UI SFX 이벤트 훅), `EntityManager`(`HasChasingGuard`/`IsCaptainAlertActive`/`IsBossAliveOnCurrentMap`), `QuestManager`(`SetWorldFlag`/`ClearWorldFlag` 즉시 동기화) | `designer_core.py`(`AUDIO_CATEGORIES`, `AUDIO_TARGET_TYPES`, `AUDIO_ROUTING_CONDITIONS`, `AUDIO_CONTRACT_VERSION`, `upload/register/update/delete/scan/verify_audio_resources`, `list/get/upsert/delete_audio_routing_rule`, **`get/set_audio_bridge_config`**, **`add_audio_request`/`export_gaf_batch`**, **`export_audio_contract`/`import_audio_bundle`(`jangbaek_audio_v1`/`gaf_batch_v1`/`export_tracks.json` 자동 어댑터)/`list/import_audio_inbox`**, `validate_all_docs`), `designer_ui.py`(탭 11 `11. 오디오·BGM 리소스` — 1. 음원 라이브러리 / 2. 상태별 BGM 분기 규칙 / 3. GameAudioForge 계약·요청서 & 수신함), `designer_tool.py`(`audio`, `audio rule-*`, `audio bridge-*`, `audio req-*`, `audio inbox-*`, `audio export-contract`, `audio import-bundle`), 루트 원클릭 배치(`audio_send_requests.bat`, `audio_import_inbox.bat`), `contracts/audio/`(`audio_schema_contract.md`, `audio.schema.json`, `audio_context.json`) |

---

## 3. 핵심 아키텍처 패턴 & 확장 플레이북 (Extension Playbook)

### 3.1 새 `IManager` 추가
1. `IManager`(`GetName`, `Init`, `Update`, `Render`, `Shutdown`)를 상속하는 클래스 작성.
2. `GameManager.h`에 `std::unique_ptr<NewManager>` 멤버와 접근자 추가.
3. `GameManager.cpp` 생성자에서 인스턴스화 후 의존성 순서에 맞게 `m_managers`에 등록.
4. `CMakeLists.txt`의 소스 목록에 `.cpp` 추가.

### 3.2 스킬 시스템 확장 (Data-Driven Composite + Atomic Effect Registry)
* **공용 원자 효과 추가**: `Types.h`(`SkillEffectSpec` 파라미터) → `DataManager.cpp`(`ParseSkillEffect`) → `SkillManager::RegisterBuiltinEffects()` 핸들러 등록(현재 12종: `damage_aoe`, `damage_target`, `stun`, `heal`, `shield`, `buff_stat`, `dash_impulse`, `spawn_projectile`, `spawn_zone`, `vfx`, `restore_resource`, **`disguise`**) → `tools/designer_core.py`(`SKILL_EFFECT_CATALOG`) → `data/strings.json`(`skill.tag.<type>`).
* **소모성 아이템 스킬 발동 (`use_skill_id`) & 둔갑술 (`disguise`)**:
  1. `ItemSpec::useSkillId`가 지정된 소비 아이템(예: `talisman_disguise` → `dosul_disguise`)은 `EconomyManager::UseOrEquipItem()`에서 `SkillManager::CastSkillFromItem()`을 호출해 미해금 상태·자원 소모 없이 1회 소모성 시전을 수행한다.
  2. `EntityManager::ActivatePlayerDisguise()`는 주변 탐색 반경 내 최인접 **생존 몬스터(대상 `moveSpeed` 그대로 계승)** / **NPC·맵 프롭(이동속도 없는 고정 대상 → `SkillEffectSpec::speed` 느린 지정 속도 `62px/s` 적용)** 형태로 `PlayerDisguiseState`를 활성화하며, 포졸 시야 은신 연동 및 공격/피격/스킬 시전 시 자동 해제를 처리한다.
* **패시브(심법) 트리거 추가**:
  1. `Types.h`(`PassiveTrigger` enum) 및 `DataManager.cpp`(`ParsePassiveTrigger`) 확장.
  2. `SkillManager::FormatPassiveTriggerText()` 및 `data/strings.json`(`skill.trigger.*`) 라벨 추가.
  3. 발생 지점(`CombatManager` 또는 `EntityManager`)에서 `GameManager::Get().Skills().TriggerPassiveEvent(trigger, pos, ...)` 호출.
  4. `tools/designer_core.py`(`PASSIVE_TRIGGERS`) 동기화.
* **상시 능력치 키 추가**: `EntityManager::RecalculatePlayerStats()`와 `FormatBonusStatsSummary()`(`kOrder`)에 키 추가 + `data/strings.json`(`stats.extra.<key>`) 등록.

### 3.3 비전투 퀘스트 목표 / NPC 역할 / 멀티턴 대화 확장
* **퀘스트 목표(`type`) & 완료/봉쇄/네임드 소급 분기(`turnin_npc_id` / `auto_complete` / 조건부 워프 봉쇄 / `is_named`)**: `QuestManager`에 `Notify*()` 메서드 추가 → `EntityManager`/`UIManager`에서 트리거 → `designer_core.py`(`validate_all`)에 목표 검증 분기 추가. 목표 완료 시 개별 아이템 선물이 필요하면 목표 JSON에 `reward_item_id` / `reward_item_count`를 지정한다(`QuestManager::NotifyObjectiveProgress()`에서 자동 지급). 또한 `QuestSpec`의 선택 필드 **`turnin_npc_id`**(미지정 시 `giver_npc_id` 폴백, HUD 트래커·NPC `?` 마커·전체 지도 연동)로 의뢰 수락·보고 NPC를 분리하거나, **`auto_complete: true`**(`MarkQuestReadyOrAutoComplete`)로 목표 달성 즉시 자동 완료·보상 지급 및 다음 퀘스트 해금을 처리할 수 있다. `data/maps.json`의 `warps[]`에는 **`block_on_alert_event` / `block_until_quest_completed` / `block_toast_key`**를 지정해 `MapManager::IsWarpBlocked()`로 경보·퀘스트 조건에 따른 포탈 봉쇄(`[봉쇄됨]` 붉은 결계 표식 + 진입 반발·안내 토스트)를 데이터 드리븐으로 제어한다. `data/monsters.json`에서 **`is_named: true`**(또는 `ai_role == "captain"`)로 지정된 네임드 적은 처치 시 `EntityManager::m_defeatedNamedMonsters`(`world.defeated_named_monsters` 세이브 영구 저장)에 기록되어 재스폰되지 않으며, 퀘스트 수락 시 `QuestManager::SyncRetroactiveNamedKills()`가 이미 처치된 네임드(`kill` 또는 `stealth`의 `alt_kill_target_id`)를 즉시 소급 달성·자동 완료 처리한다.
* **멀티턴 대화 시퀀서 & 대답/질문 선택지 (`dialogue_*_turns[]`, `talk_prompt`, `talk_turns[]`, `choices[]`)**: `QuestSpec`의 `dialogue_offer_turns`·`dialogue_progress_turns`·`dialogue_complete_turns` 및 `talk` 목표의 `talk_turns`에 `{speaker, portrait_art_id, text, choices:[{label, reply_turns:[]}]}` 배열을 작성하면 `UIManager::RenderDialoguePanel()`이 화자 이름·초상화(`DrawDialoguePortrait`, `$PLAYER` 자동 해석)·턴 진행도(`1 / N`)·`[다음 ▶]`(`Space`/`Enter`/`E`) 및 클릭/숫자키(`1~4`) **대화 중 대답 분기 선택지**로 1줄씩 재생한다. 또한 `talk` 목표에 `talk_prompt`가 있거나 NPC에 복수 화제가 겹치면 `UIManager::OpenNpcChoiceHub()`가 **질문/의뢰 선택 허브**를 열어 원하는 화제를 선택할 수 있으며, 완료 시 `QuestManager::NotifyNpcTalkedForQuest()`로 해당 퀘스트 목표만 정밀 갱신한다.
* **NPC 역할(`role`)**: `EntityManager::RenderNpc()`(근접 힌트 키) → `UIManager::InteractWithNpc()` 분기 → `UIManager::RenderNpcServicePanel()` / `RenderShopPanel()` 카드 및 인라인 `[의뢰 대화하기 (!)]`/`[대화하기]` 버튼 추가 → `data/strings.json` 라벨 등록.

### 3.4 UI 패널 추가 / 개편 (조선 한지 & 수묵화 두루마리 테마)
* **테마 헬퍼 재사용**: `UIManager`의 `DrawHanjiPanel`, `DrawHanjiCard`, `DrawSealBadge`, `DrawInkMeter`, `DrawButton` 및 `HanjiTheme` 팔레트 사용.
* **텍스트 범위 이탈 방지 필수**: 단일 줄은 `ResourceManager::DrawTextKRFit()`(자동 축소 + UTF-8 말줄임 `...`), 다중 줄 본문은 `DrawTextKRWrapped()` 사용.
* **위젯 외부화**: 새 팝업/HUD 위젯은 `data/ui_layout.json`에 등록하고 `WidgetRect(data.GetHudWidget("id"), fallback)`으로 좌표를 읽어 `ui-hud` 툴과 정합성 유지.

---

## 4. 핵심 불변 규칙 & 알려진 함정 (Invariants & Gotchas)

1. **C++ UI 문자열 하드코딩 금지**:
   * 사용자에게 보이는 모든 텍스트·접두어·단위·마커는 `data/strings.json`에서 `GetText`/`FormatText`로 조회한다.
   * `ResourceManager::LoadUIFont()`가 `data/*.json` 전체에서 고유 한글/기호 코드포인트를 자동 수집하므로, `strings.json`에만 넣으면 폰트 글리프 누락이 발생하지 않는다.
2. **패시브 트리거 재진입 방지 (`m_inPassiveTrigger`)**:
   * 조건 발동 심법(예: `OnCrit` → `damage_aoe`)이 다시 적에게 피해를 주어 무한 재귀를 일으키지 않도록 `SkillManager::TriggerPassiveEvent()`는 `m_inPassiveTrigger` 플래그로 재진입을 차단한다.
3. **세이브/로드 원자성 & 하위 호환성**:
   * `SaveManager`는 `.tmp → .bak → rename` 원자적 저장을 사용한다. 새 필드를 추가할 때는 `j.value("key", defaultVal)`로 구버전 세이브 파일과 하위 호환을 유지한다.
4. **3종 독립 빌드 에디션 (`Admin` / `Demo` / `Release`) · `AssetPackVfs` · `CryptoAEAD` 패키징**:
   * **`build.ps1 -Edition Admin|Demo|Release|All`**로 3가지 에디션을 서로 독립된 CMake 빌드 폴더(`build/`, `build_demo/`, `build_release/`)와 배포 폴더(`dist/JangbaekRPG_Demo/`, `dist/JangbaekRPG_Release/`)로 분리 컴파일한다(`build/_deps` FetchContent 캐시를 오프라인 재사용).
     * **`Admin` (`build/`, `JANGBAEK_ENABLE_ADMIN_MODE=1`)**: 평문 `data/`·`assets/` 및 평문 세이브 사용. `src/dev/AdminToolModule.cpp`, `src/dev/SmokeTestRunner.cpp`, `src/dev/HeadlessRLEnvRunner.cpp` 포함(`DemoOverlayModule.cpp` 미포함).
     * **`Demo` (`build_demo/` → `dist/JangbaekRPG_Demo/`, `JANGBAEK_DEMO_BUILD=1` + `JANGBAEK_SHIPPING_BUILD=1`)**: `src/edition/DemoOverlayModule.cpp`만 포함하고 **`src/dev/` 3개 소스(`AdminToolModule`/`SmokeTestRunner`/`HeadlessRLEnvRunner`)를 컴파일·링크에서 완전 제외**. `pack_release.py --edition demo`가 `data.pak`에서 `dev.*`/`rl.debug_*` 문자열을 자동 스트립하고 `demo.*` 문자열만 보존한다.
     * **`Release` (`build_release/` → `dist/JangbaekRPG_Release/`, `JANGBAEK_SHIPPING_BUILD=1`, 레거시 `-Shipping` 별칭)**: **`src/dev/` 3개 소스와 `src/edition/DemoOverlayModule.cpp`를 모두 컴파일·링크에서 완전 제외**하고, `pack_release.py --edition release`가 `data.pak`에서 `dev.*`/`rl.debug_*`/`demo.*` 문자열을 모두 스트립한다.
   * **암호화 패키징 & Read-Only 무설치 패치 (`PatchClient`)**:
     * [tools/pack_release.py](../../tools/pack_release.py)가 `data/**`를 **MessagePack(JSON) + raw DEFLATE(`wbits=-15`) + RFC 8439 ChaCha20-Poly1305 AEAD**로 `data.pak`에 암호화·압축하고, `assets/**`는 **비트 단위 무손실 PNG 최적화 + 단일 패킹**으로 `assets.pak`에 묶어 에디션별 `dist/JangbaekRPG_<Demo|Release>/`와 `base_snapshot_<demo|release>.json`을 산출한다.
     * `--patch-out` 모드로 `base_snapshot.json` 대비 변경된 에셋만 모은 차분 `assets_patch.pak`, 최신 `data_patch.pak`, 그리고 `manifest.json`을 생성해 정적 호스팅(GitHub Pages/Releases · Cloudflare R2 등)에 업로드할 수 있으며, [tools/test_patch_e2e.py](../../tools/test_patch_e2e.py)로 로컬 HTTP 3종 시나리오 E2E 검증을 수행한다.
     * [Version.h](../../src/core/Version.h) + [PatchClient.h/.cpp](../../src/core/PatchClient.h)는 외부 의존성 없이 Windows 네이티브 `WinHTTP`(타임아웃 1.5~2s, 오프라인 퍼스트) + `BCrypt SHA-256` + `MoveFileExW` 원자적 교체로 `patches/data_patch.pak`·`patches/assets_patch.pak`을 내려받고 `AssetPackVfs`에 오버레이 마운트한다(원본 베이스 `.pak` 무변경, 클라이언트 버전 상승 시 구 패치 자동 무효화, `data_schema_version`/`min_client_version` 불일치 시 비호환 핫패치 차단 + 로비 업데이트 통보 모달/배너·`ShellExecuteW` 다운로드 링크 연동).
     * `ResourceManager::LoadUIFont()`는 `GameManager::GetPatchResult().GetDisplayGlyphText()`도 함께 수집해 원격 `manifest.json`의 한글 공지·패치노트 글리프를 누락 없이 래스터화한다.
     * 런타임의 [AssetPack.h/.cpp](../../src/core/AssetPack.h)와 [CryptoAEAD.h/.cpp](../../src/core/CryptoAEAD.h)가 분산 마스킹 키를 복원해 `DataManager`·`ResourceManager`(`LoadImageFromMemory`)·`AudioManager`(`LoadMusicStreamFromMemory` + `LoadWaveFromMemory`/`LoadSoundAlias`)·`MapManager`·`InputManager`·`EntityManager`(RL 모델) 전체를 메모리에서 직접 로드한다.
     * `SaveManager`는 `Demo`/`Release`(`JANGBAEK_SHIPPING_BUILD`) 빌드에서 자동으로 **세이브 암호화 + Poly1305 무결성 검증(`JBSV` v1)**을 활성화해 1바이트 변조나 평문 위조 세이브를 즉시 차단한다.
5. **오픈월드 렌더링·AOI·A\* 불변 규칙**:
   * `MapManager::PrepareVisibleChunks()`는 반드시 `BeginDrawing()` **직전**에 호출해 `BeginMode2D` 카메라 행렬이 FBO 전환으로 초기화되지 않도록 유지하며, 청크는 무색(`WHITE`)으로 베이크하고 `m_currentAmbientTint`는 드로우 시 적용한다.
   * `EntityManager`는 `SpatialGrid`(`src/core/SpatialGrid.h`, `512px = 16×16` 타일 섹터)로 몬스터·NPC를 색인해 활성 버블(`kActiveBubbleRadiusPx = 768px`) 외곽 AI를 Sleep시키고, `CombatManager`·`SkillManager`·`UIManager::RenderMinimap()`은 전역 배열 대신 공간 쿼리를 사용한다.
   * `MapManager::FindPath()`는 `LoadMap()` 시 1회 할당한 세대 스탬프(Generation-Stamped) 버퍼를 재사용하고 로컬 박스(`±24` 타일) 및 확장 상한(`maxExpandedNodes = 600`)으로 탐색 비용을 고정한다.
6. **개발/에디션 모듈 완전 분리 구조 (`src/dev/`, `src/edition/`) 및 배포 빌드 스트립**:
   * 개발/QA 전용 로직은 **`src/dev/AdminToolModule.{h,cpp}`**, **`src/dev/SmokeTestRunner.{h,cpp}`**, **`src/dev/HeadlessRLEnvRunner.{h,cpp}`**로, 체험판 전용 UI/가이드/로드맵 로직은 **`src/edition/DemoOverlayModule.{h,cpp}`**로 완전 격리한다. 비활성 에디션에서는 헤더의 0바이트 인라인 No-op 스텁으로 치환되고 `.cpp` 자체가 빌드에서 제외된다.
   * `CMakeLists.txt`의 `JANGBAEK_ENABLE_ADMIN_MODE` / `JANGBAEK_ENABLE_SMOKE_TEST` / `JANGBAEK_ENABLE_RL_ENV` / `JANGBAEK_DEMO_BUILD` / `JANGBAEK_SHIPPING_BUILD` 옵션으로 컴파일·링크를 제어하며, 순수 C++ 추론기 `RLPolicyModel`은 모든 에디션에 유지한다.
   * 스모크 테스트는 격리된 테스트 슬롯(`91~99`)을 사용하고 종료 전 `DeleteSave()`로 정리한다.
   * 전투·보호막 검증 등 결정론적 단언(Assertion) 직전에는 확률적 요소(예: `player.evasionPct`)를 일시 0으로 고정한 뒤 `RecalculatePlayerStats()`로 복원해 간헐적 RNG 실패를 방지한다. (`CombatManager::ApplyDamageToMonster`는 `rawDamage >= 5000` 초고화력 테스트 피해에서는 몬스터 회피 RNG를 우회해 결정론적 처치 테스트를 보장한다.)
   * **격리된 관리자 테스트 모드 (`AdminToolModule`, `F10` / `--dev-mode` / ESC 메뉴 `관리자 [F10]`) & 실시간 핫리로드 (`F11`)**: `Admin` 빌드 전용 3-탭 드래그 콘솔(`능력치` / `스킬` / `월드·도구`)을 제공하며, 레벨·엽전·기본 4스탯(`STR/AGI/INT/LUK`)·도력·잔여 포인트·선업/악업·11종 전투 스탯 보정치(`m_statBonuses`, 세이브 미오염)를 자유롭게 올리고 내릴 수 있다. 스킬 탭에서는 전 스킬 해금/잠금(`m_lockedSkills`로 패시브도 레벨 무관 즉시 비활성화)·장착/해제·슬롯 수(`1~10`)·개별 및 일괄 성취 단계(`1성~12성 대성~극성`)와 숙련도(`0~100%`)를 상향·하향 조절할 수 있다. `AdminToolModule::HotReloadBalanceData()`는 `DataManager::ReloadBalanceSpecs()` → `AudioManager::ReloadFromData()` → `EntityManager::LoadBuiltInRLModels()` → `RecalculatePlayerStats()` → 현재 맵 생존 몬스터/보스 리스폰 순서로 런타임 핫리로드를 수행한다.
   * 각 검증 실패 시 고유한 0이 아닌 종료 코드(`GameManager::RunSmokeTestVerification`)를 반환한다.
   * **헤드리스 RL 브릿지 (`JangbaekRPG.exe --rl-env`) · 3-트랙 파이프라인 · `F9` 오버레이 · HTML5 리플레이 뷰어**: `GameManager::IsHeadless()`가 활성화된 동안 순수 CPU JSONL 프로토콜(`ping` / `reset` / `step` / `infer` / `register_skill` / `close`, `reward_profile`: `balance_qa` | `ingame_fun`, `player_mode`: `heuristic_rush` | `heuristic_kite` | `external`, `trace` 공간 추적)을 제공한다. Track A(밸런스 QA, `experiments/` 격리), Track C(MAP-Elites 신규 스킬 탐색 [tools/rl_env/skill_search.py](tools/rl_env/skill_search.py)), Track B(인게임 탑재 RL, `RunningObsNorm` + 스타일 셰이핑 [tools/rl_env/train_ppo.py](tools/rl_env/train_ppo.py)), 사람+LLM 공용 통합 리포트([tools/rl_env/eval_report.py](tools/rl_env/eval_report.py)), 인터랙티브 HTML5 시나리오 리플레이 뷰어([tools/rl_env/replay_viewer.py](tools/rl_env/replay_viewer.py) → `docs/code/rl_replay_viewer.html`) 및 인게임 `F9` 실시간 확률/센서 디버그 오버레이(`UIManager::RenderRLDebugOverlay`, `EntityManager::RenderRLDebugWorldOverlay`)를 통합 제공한다.

---

## 5. 빠른 검증 명령
```powershell
# 1. 기획 데이터 & 아트 매핑 교차 무결성 검증
python tools/designer_tool.py validate --json
python tools/designer_tool.py art verify --json

# 2. Release 빌드 + 리소스 미러링 + 전체 자동 스모크 테스트
powershell -ExecutionPolicy Bypass -File build.ps1 -SmokeTest

# 3. 헤드리스 C++ <-> Python RL 브릿지 검증 & 처리량 벤치마크
python tools/rl_env/benchmark_bridge.py --episodes 30

# 4. Track A (밸런스 QA RL, 무편향 보상 -> experiments/balance_qa)
python tools/rl_env/train_ppo.py --arena all --reward-profile balance_qa --out-dir experiments/balance_qa
python tools/rl_env/eval_report.py --mode balance_qa --models-dir experiments/balance_qa --out docs/code/rl_balance_qa_report.md

# 5. Track C (MAP-Elites + RL Playtesting 신규 스킬 탐색)
python tools/rl_env/skill_search.py --candidates 35 --episodes 10 --out docs/code/rl_skill_discovery_report.md

# 6. Track B (인게임 탑재 RL -> data/rl_models) + 통합 평가 & HTML5 비주얼 리플레이 생성
python tools/rl_env/train_ppo.py --arena all --reward-profile ingame_fun --out-dir data/rl_models
python tools/rl_env/eval_report.py --mode ingame_fun --models-dir data/rl_models --out docs/code/rl_eval_report.md
python tools/rl_env/replay_viewer.py --out docs/code/rl_replay_viewer.html
```

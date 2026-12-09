#include "core/GameManager.h"

#include "managers/DataManager.h"
#include "managers/ResourceManager.h"
#include "managers/AudioManager.h"
#include "managers/MapManager.h"
#include "managers/EconomyManager.h"
#include "managers/QuestManager.h"
#include "managers/EntityManager.h"
#include "managers/CombatManager.h"
#include "managers/SkillManager.h"
#include "managers/InputManager.h"
#include "managers/SaveManager.h"
#include "managers/UIManager.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>

namespace fs = std::filesystem;

GameManager& GameManager::Get() {
    static GameManager instance;
    return instance;
}

GameManager::GameManager() {
    m_dataManager = std::make_unique<DataManager>();
    m_resourceManager = std::make_unique<ResourceManager>();
    m_audioManager = std::make_unique<AudioManager>();
    m_mapManager = std::make_unique<MapManager>();
    m_economyManager = std::make_unique<EconomyManager>();
    m_questManager = std::make_unique<QuestManager>();
    m_entityManager = std::make_unique<EntityManager>();
    m_combatManager = std::make_unique<CombatManager>();
    m_skillManager = std::make_unique<SkillManager>();
    m_inputManager = std::make_unique<InputManager>();
    m_saveManager = std::make_unique<SaveManager>();
    m_uiManager = std::make_unique<UIManager>();

    // Strict initialization order: Data -> Resources -> Audio -> Input -> Map -> Economy -> Quest -> Entity -> Combat -> Skill -> Save -> UI
    m_managers = {
        m_dataManager.get(),
        m_resourceManager.get(),
        m_audioManager.get(),
        m_inputManager.get(),
        m_mapManager.get(),
        m_economyManager.get(),
        m_questManager.get(),
        m_entityManager.get(),
        m_combatManager.get(),
        m_skillManager.get(),
        m_saveManager.get(),
        m_uiManager.get()
    };
}

GameManager::~GameManager() = default;

ResourceManager& GameManager::Resources() { return *m_resourceManager; }
AudioManager& GameManager::Audio() { return *m_audioManager; }
DataManager& GameManager::Data() { return *m_dataManager; }
MapManager& GameManager::Map() { return *m_mapManager; }
EntityManager& GameManager::Entities() { return *m_entityManager; }
CombatManager& GameManager::Combat() { return *m_combatManager; }
SkillManager& GameManager::Skills() { return *m_skillManager; }
QuestManager& GameManager::Quests() { return *m_questManager; }
EconomyManager& GameManager::Economy() { return *m_economyManager; }
InputManager& GameManager::Input() { return *m_inputManager; }
SaveManager& GameManager::Save() { return *m_saveManager; }
UIManager& GameManager::UI() { return *m_uiManager; }

void GameManager::ResolveProjectBasePath() {
    std::vector<fs::path> candidates = {
        fs::current_path(),
        fs::current_path().parent_path(),
        fs::current_path().parent_path().parent_path(),
        fs::path(GetApplicationDirectory()),
        fs::path(GetApplicationDirectory()).parent_path(),
        fs::path(GetApplicationDirectory()).parent_path().parent_path()
    };

    // Prefer the live source workspace root if running from build/<Config> inside the repo,
    // so art/data edits made without re-copying build/Release are always reflected immediately.
    for (const auto& dir : candidates) {
        if (fs::exists(dir / "CMakeLists.txt") && fs::exists(dir / "data" / "art_mapping.txt")) {
            m_basePath = dir.string();
            return;
        }
    }

    // Standalone distribution fallback: use data/ and assets/ alongside the executable.
    for (const auto& dir : candidates) {
        if (fs::exists(dir / "data" / "art_mapping.txt")) {
            m_basePath = dir.string();
            return;
        }
    }
    m_basePath = fs::current_path().string();
}

std::string GameManager::ResolvePath(const std::string& relativePath) const {
    return (fs::path(m_basePath) / relativePath).string();
}

bool GameManager::InitializeAllManagers() {
    for (IManager* mgr : m_managers) {
        if (!mgr->Init()) {
            std::cerr << "[GameManager] Failed to initialize manager: " << mgr->GetName() << "\n";
            return false;
        }
        if (m_headless) {
            std::cerr << "[GameManager] Initialized (headless): " << mgr->GetName() << "\n";
        } else {
            std::cout << "[GameManager] Initialized: " << mgr->GetName() << "\n";
        }
    }
    return true;
}

void GameManager::ShutdownAllManagers() {
    for (auto it = m_managers.rbegin(); it != m_managers.rend(); ++it) {
        (*it)->Shutdown();
    }
}

void GameManager::StartNewGame(const std::string& customPlayerName) {
    m_economyManager->Reset();
    m_questManager->Reset();
    m_combatManager->ClearTransientEffects();
    std::string chosenName = customPlayerName.empty() ? m_uiManager->GetLobbyPlayerName() : customPlayerName;
    m_skillManager->Reset();
    m_entityManager->ResetPlayerFromSpec(chosenName);
    m_saveManager->ResetPlayTime();
    int newSlot = m_saveManager->SelectNewJourneySlot();
    m_uiManager->CloseAllPanels();

    const PlayerSpec& pSpec = m_dataManager->GetPlayerSpec();
    m_screen = GameScreen::Playing;
    ChangeMap(pSpec.startMap, pSpec.startTileX, pSpec.startTileY, false);
    m_audioManager->SyncBgmImmediate();
    // Claim the newly allocated empty save slot immediately in interactive gameplay (never overwrites existing Slot 1)
    if (!m_headless && !m_smokeTest && m_saveManager->IsAutoSaveEnabled()) {
        m_saveManager->SaveGame(newSlot, true);
    }
    AddToast(m_dataManager->GetText("toast.welcome"), GOLD, 4.0f);
}

bool GameManager::ContinueSavedGame(int slot, bool silent) {
    return m_saveManager->LoadGame(slot, silent);
}

void GameManager::SnapCameraToPlayer() {
    const auto& p = m_entityManager->GetPlayer();
    m_camera.target = p.pos;
    m_camera.offset = { m_screenWidth * 0.5f, m_screenHeight * 0.5f };
    m_camera.rotation = 0.0f;
    m_camera.zoom = 2.0f;
}

bool GameManager::ChangeMap(const std::string& mapId, int spawnTileX, int spawnTileY, bool autoSave) {
    if (!m_mapManager->LoadMap(mapId)) {
        return false;
    }
    m_combatManager->ClearTransientEffects();
    m_entityManager->OnMapChanged(mapId, spawnTileX, spawnTileY);
    m_mapManager->SyncActiveRegionImmediate(m_entityManager->GetPlayer().pos);
    SnapCameraToPlayer();

    const MapRegionSpec* activeRegion = m_mapManager->GetActiveRegion();
    const MapSpec* ms = m_dataManager->GetMapSpec(mapId);
    if (activeRegion) {
        AddToast(m_dataManager->FormatText("toast.enter_map", {activeRegion->name}), SKYBLUE, 2.5f);
    } else if (ms) {
        AddToast(m_dataManager->FormatText("toast.enter_map", {ms->name}), SKYBLUE, 2.5f);
    }
    if (autoSave) {
        m_saveManager->TriggerAutoSave();
    }
    m_audioManager->SyncBgmImmediate();
    return true;
}

void GameManager::RespawnPlayerInTown() {
    const PlayerSpec& pSpec = m_dataManager->GetPlayerSpec();
    m_entityManager->RevivePlayerFull();
    ChangeMap(pSpec.startMap, pSpec.startTileX, pSpec.startTileY, false);
    m_screen = GameScreen::Playing;
    m_saveManager->TriggerAutoSave();
    AddToast(m_dataManager->GetText("toast.respawn_town"), GREEN, 3.2f);
}

void GameManager::OnBossDefeated() {
    m_saveManager->TriggerAutoSave();
    AddToast(m_dataManager->GetText("toast.boss_defeated"), GOLD, 5.0f);
}

bool GameManager::HotReloadBalanceData() {
    bool ok = m_dataManager->ReloadBalanceSpecs();
    if (ok) {
        m_audioManager->ReloadFromData();
        m_entityManager->LoadBuiltInRLModels();
        m_entityManager->RecalculatePlayerStats();
        if (m_screen == GameScreen::Playing && !m_headless) {
            m_entityManager->DevRespawnCurrentMapEnemies();
        }
        if (!m_headless) {
            AddToast(m_dataManager->GetText("dev.hot_reload_ok"), LIME, 2.8f);
        }
    } else if (!m_headless) {
        AddToast(m_dataManager->GetText("dev.hot_reload_fail"), RED, 3.2f);
    }
    return ok;
}

void GameManager::AddToast(const std::string& message, Color color, float duration) {
    if (m_headless) return;
    if (m_uiManager) {
        m_uiManager->PushToast(message, color, duration);
    }
}

void GameManager::RequestExitDialog() {
    if (m_uiManager) {
        m_uiManager->OpenExitDialog();
    }
}

void GameManager::ConfirmQuit(bool saveBeforeQuit, int slot) {
    if (saveBeforeQuit && m_screen != GameScreen::Title) {
        int targetSlot = (slot > 0) ? slot : m_saveManager->GetActiveSlot();
        if (!m_saveManager->SaveGame(targetSlot, false)) {
            return;
        }
    }
    m_shouldQuit = true;
}

void GameManager::UpdateCamera(float dt) {
    const auto& player = m_entityManager->GetPlayer();
    float lerpFactor = 1.0f - std::exp(-10.0f * dt);
    m_camera.target.x += (player.pos.x - m_camera.target.x) * lerpFactor;
    m_camera.target.y += (player.pos.y - m_camera.target.y) * lerpFactor;

    float mapW = static_cast<float>(m_mapManager->GetWidth() * m_mapManager->GetTileSize());
    float mapH = static_cast<float>(m_mapManager->GetHeight() * m_mapManager->GetTileSize());
    float halfViewW = (m_screenWidth * 0.5f) / m_camera.zoom;
    float halfViewH = (m_screenHeight * 0.5f) / m_camera.zoom;

    if (mapW > halfViewW * 2.0f) {
        m_camera.target.x = std::clamp(m_camera.target.x, halfViewW, mapW - halfViewW);
    } else {
        m_camera.target.x = mapW * 0.5f;
    }
    if (mapH > halfViewH * 2.0f) {
        m_camera.target.y = std::clamp(m_camera.target.y, halfViewH, mapH - halfViewH);
    } else {
        m_camera.target.y = mapH * 0.5f;
    }

    m_camera.offset = { m_screenWidth * 0.5f, m_screenHeight * 0.5f };
    if (m_screenShakeTimer > 0.0f) {
        m_screenShakeTimer -= dt;
        m_camera.offset.x += static_cast<float>(GetRandomValue(-100, 100)) * 0.01f * m_screenShakeIntensity;
        m_camera.offset.y += static_cast<float>(GetRandomValue(-100, 100)) * 0.01f * m_screenShakeIntensity;
    }
}

void GameManager::UpdateFrame(float dt) {
    // Keep BGM streaming & zero-delay routing active across all screens (including Title & ESC menus)
    m_audioManager->Update(dt);

    // Enable Windows IME strictly when typing in the Lobby character name box;
    // keep IME disabled during gameplay/settings/menus so Korean IME never swallows WASD/K/Q via VK_PROCESSKEY.
    bool allowTextIme = (m_screen == GameScreen::Title) &&
                        m_uiManager->IsNameInputFocused() &&
                        !m_uiManager->IsSettingsOpen() &&
                        !m_uiManager->IsExitDialogOpen();
    m_inputManager->SyncImeForTextInput(allowTextIme);

    // Pause all screen hotkeys and world simulation while Exit & Save modal is open
    if (m_uiManager->IsExitDialogOpen()) {
        m_uiManager->Update(dt);
        return;
    }

    if (m_screen == GameScreen::Title) {
        m_uiManager->Update(dt);
        if (!m_uiManager->IsSettingsOpen()) {
            if (IsKeyPressed(KEY_ENTER)) {
                StartNewGame();
            } else if (!m_uiManager->IsNameInputFocused()) {
                if (IsKeyPressed(KEY_SPACE)) {
                    StartNewGame();
                } else if (IsKeyPressed(KEY_C) && m_saveManager->HasAnySaveFile()) {
                    int recent = m_saveManager->GetMostRecentSlot();
                    if (recent > 0) ContinueSavedGame(recent);
                }
            }
        }
        return;
    }

    if (m_screen == GameScreen::GameOver) {
        m_uiManager->Update(dt);
        if (IsKeyPressed(KEY_R) || IsKeyPressed(KEY_ENTER)) {
            RespawnPlayerInTown();
        }
        return;
    }

    if (m_screen == GameScreen::Victory) {
        m_uiManager->Update(dt);
        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_ESCAPE)) {
            m_screen = GameScreen::Playing;
        }
        if (IsKeyPressed(KEY_R)) {
            StartNewGame();
        }
        return;
    }

    // F9 toggles live RL Policy Debug Overlay; F10 toggles Developer Balance Mode; F11 hot-reloads JSON & RL weights
    if (IsKeyPressed(KEY_F9)) {
        m_entityManager->ToggleRLDebugOverlay();
        AddToast(m_dataManager->GetText(m_entityManager->IsRLDebugOverlayEnabled()
                                            ? "rl.debug_toggle_on"
                                            : "rl.debug_toggle_off"),
                 Color{120, 245, 215, 255}, 2.0f);
    }
    if (IsKeyPressed(KEY_F10)) {
        ToggleDevMode();
        AddToast(m_dataManager->GetText(m_devModeEnabled ? "dev.toggle_on" : "dev.toggle_off"), GOLD, 2.4f);
    }
    if (IsKeyPressed(KEY_F11)) {
        HotReloadBalanceData();
    }

    // Playing state: invoke sub-managers through unified IManager interface (AudioManager already updated above)
    for (IManager* mgr : m_managers) {
        if (mgr == m_audioManager.get()) continue;
        mgr->Update(dt);
    }
    UpdateCamera(dt);
}

void GameManager::RenderFrame() {
    if (m_screen != GameScreen::Title) {
        // Bake any newly visible 16x16 static map chunks into RenderTexture2D before BeginDrawing()
        m_mapManager->PrepareVisibleChunks();
    }

    BeginDrawing();
    ClearBackground(Color{14, 16, 22, 255});

    if (m_screen != GameScreen::Title) {
        BeginMode2D(m_camera);
        // World-space managers
        m_mapManager->Render();
        m_combatManager->RenderGroundEffects();
        m_entityManager->Render();
        m_entityManager->RenderRLDebugWorldOverlay();
        m_mapManager->RenderWarpLabels();
        m_combatManager->Render();
        EndMode2D();
    }

    // Screen-space UI manager
    m_uiManager->Render();

    EndDrawing();
}

int GameManager::RunSmokeTestVerification() {
    std::cout << "=== [SmokeTest] Running Automated Verification ===\n";
    m_saveManager->SetAutoSaveEnabled(false);

    // 1. Verify DataManager loaded all JSON specs including string table & UI layout
    if (m_dataManager->GetStringCount() < 60 ||
        m_dataManager->GetUILayout().lobby.elements.size() < 5 ||
        m_dataManager->GetUILayout().hudWidgets.size() < 11 ||
        m_dataManager->GetTileCount() < 16 ||
        m_dataManager->GetItemCount() < 9 ||
        m_dataManager->GetMonsterCount() < 3 ||
        m_dataManager->GetBossCount() < 1 ||
        m_dataManager->GetNpcCount() < 3 ||
        m_dataManager->GetQuestCount() < 3 ||
        m_dataManager->GetMapCount() < 3) {
        std::cerr << "[SmokeTest] FAIL: Missing JSON spec records!\n";
        return 1;
    }

    // 2. Verify ResourceManager loaded all mapped textures without fallback
    if (m_resourceManager->GetMissingTextureCount() > 0 || m_resourceManager->GetLoadedTextureCount() < 30) {
        std::cerr << "[SmokeTest] FAIL: Missing art assets (" << m_resourceManager->GetMissingTextureCount()
                  << " missing, " << m_resourceManager->GetLoadedTextureCount() << " loaded)\n";
        return 2;
    }

    // 3. Start game and test initial start map (map_hanyang) + 8-direction movement + quests + combat + shop
    StartNewGame();
    if (m_mapManager->GetCurrentMapId() != m_dataManager->GetPlayerSpec().startMap ||
        m_mapManager->GetCurrentMapId() != "map_hanyang") {
        std::cerr << "[SmokeTest] FAIL: Initial map is not start_map (map_hanyang), got "
                  << m_mapManager->GetCurrentMapId() << "\n";
        return 3;
    }

    // Test 8-direction conversion
    const float dirs[8][2] = {
        {0, 1}, {-1, 1}, {-1, 0}, {-1, -1},
        {0, -1}, {1, -1}, {1, 0}, {1, 1}
    };
    for (int i = 0; i < 8; ++i) {
        Direction8 d = VectorToDirection8(dirs[i][0], dirs[i][1], Direction8::Down);
        if (static_cast<int>(d) != i) {
            std::cerr << "[SmokeTest] FAIL: Direction8 mismatch at index " << i << "\n";
            return 4;
        }
    }

    // Test Economy (buy potion)
    int goldBefore = m_economyManager->GetGold();
    if (!m_economyManager->BuyItem("potion_hp") || m_economyManager->GetGold() >= goldBefore) {
        std::cerr << "[SmokeTest] FAIL: Shop purchase failed\n";
        return 5;
    }

    // Test Quest Accept & Progress (data-driven required_count from quests.json)
    m_questManager->AcceptQuest("q1_slime_hunt");
    if (m_questManager->GetQuestStatus("q1_slime_hunt") != QuestStatus::Active) {
        std::cerr << "[SmokeTest] FAIL: Quest accept failed\n";
        return 6;
    }
    int q1Req = 4;
    if (const QuestSpec* q1Spec = m_dataManager->GetQuestSpec("q1_slime_hunt");
        q1Spec && !q1Spec->objectives.empty()) {
        q1Req = std::max(1, q1Spec->objectives[0].requiredCount);
    }
    for (int i = 0; i < q1Req; ++i) m_questManager->NotifyTargetKilled("slime");
    if (m_questManager->GetQuestStatus("q1_slime_hunt") != QuestStatus::ReadyToTurnIn) {
        std::cerr << "[SmokeTest] FAIL: Quest progression failed\n";
        return 7;
    }

    // Test map loading: field & A* routing across river bridge
    if (!ChangeMap("field", 3, 11) || m_entityManager->GetMonsters().empty()) {
        std::cerr << "[SmokeTest] FAIL: Field map or monster spawn failed\n";
        return 8;
    }
    {
        Vector2 westBank = m_mapManager->TileToWorldCenter(8, 14);
        Vector2 eastBank = m_mapManager->TileToWorldCenter(22, 14);
        auto riverPath = m_mapManager->FindPath(westBank, eastBank, 13.0f);
        if (riverPath.empty()) {
            std::cerr << "[SmokeTest] FAIL: A* failed to route across field river bridge\n";
            return 10;
        }
        for (const auto& wp : riverPath) {
            if (!m_mapManager->IsCircleWalkable(wp, 10.0f)) {
                std::cerr << "[SmokeTest] FAIL: A* field path crossed unwalkable tile\n";
                return 11;
            }
        }
        std::cout << "[SmokeTest] A* field river-bridge path verified (" << riverPath.size() << " waypoints)\n";
    }
    for (int f = 0; f < 15; ++f) {
        UpdateFrame(1.0f / 60.0f);
        RenderFrame();
    }

    // Test boss_room & A* routing around obsidian pillar with boss clearance
    if (!ChangeMap("boss_room", 11, 14) || !m_entityManager->GetBoss().active) {
        std::cerr << "[SmokeTest] FAIL: Boss room map or boss spawn failed\n";
        return 9;
    }
    {
        Vector2 northOfPillar = m_mapManager->TileToWorldCenter(7, 4);
        Vector2 southOfPillar = m_mapManager->TileToWorldCenter(7, 9);
        auto pillarPath = m_mapManager->FindPath(northOfPillar, southOfPillar, m_entityManager->GetBoss().radius);
        if (pillarPath.empty()) {
            std::cerr << "[SmokeTest] FAIL: A* failed to route boss around pillar\n";
            return 12;
        }
        std::cout << "[SmokeTest] A* boss pillar-detour path verified (" << pillarPath.size() << " waypoints)\n";
    }
    for (int f = 0; f < 15; ++f) {
        UpdateFrame(1.0f / 60.0f);
        RenderFrame();
    }

    // Test SaveManager Memento / Snapshot round-trip (including custom player name) on isolated test slot 99
    {
        constexpr int kTestSlot = 99;
        m_saveManager->DeleteSave(kTestSlot);
        StartNewGame("TestKnight");
        ChangeMap("field", 6, 11, false);
        m_economyManager->AddGold(250);
        m_economyManager->BuyItem("sword_iron");
        m_entityManager->GainExp(120);
        m_questManager->AcceptQuest("q1_slime_hunt");
        for (int i = 0; i < q1Req; ++i) m_questManager->NotifyTargetKilled("slime");

        // Verify completing first boss quest q3_dokkaebi_king does NOT trigger GameScreen::Victory
        m_questManager->CompleteQuest("q1_slime_hunt");
        m_questManager->AcceptQuest("q2_ruin_patrol");
        for (int i = 0; i < 3; ++i) m_questManager->NotifyTargetKilled("goblin");
        for (int i = 0; i < 2; ++i) m_questManager->NotifyTargetKilled("skeleton");
        m_questManager->CompleteQuest("q2_ruin_patrol");
        m_questManager->AcceptQuest("q3_dokkaebi_king");
        m_questManager->NotifyTargetKilled("dokkaebi_king");
        m_questManager->CompleteQuest("q3_dokkaebi_king");
        if (m_screen == GameScreen::Victory) {
            std::cerr << "[SmokeTest] FAIL: Completing q3_dokkaebi_king should not show Victory screen\n";
            return 17;
        }
        std::cout << "[SmokeTest] First boss quest completion without Victory screen verified\n";

        int expectedGold = m_economyManager->GetGold();
        int expectedLevel = m_entityManager->GetPlayer().level;
        std::string expectedWeapon = m_economyManager->GetEquippedWeaponId();

        if (!m_saveManager->SaveGame(kTestSlot, true) || !m_saveManager->HasSaveFile(kTestSlot)) {
            std::cerr << "[SmokeTest] FAIL: SaveManager::SaveGame failed\n";
            return 13;
        }
        // Reset state back to fresh new game
        StartNewGame("OtherName");
        if (m_mapManager->GetCurrentMapId() != m_dataManager->GetPlayerSpec().startMap || m_economyManager->GetGold() == expectedGold) {
            std::cerr << "[SmokeTest] FAIL: State reset before LoadGame check failed\n";
            m_saveManager->DeleteSave(kTestSlot);
            return 14;
        }
        // Restore from Memento snapshot
        if (!ContinueSavedGame(kTestSlot, true)) {
            std::cerr << "[SmokeTest] FAIL: SaveManager::LoadGame failed\n";
            m_saveManager->DeleteSave(kTestSlot);
            return 15;
        }
        bool restoredOk = (m_mapManager->GetCurrentMapId() == "field") &&
                          (m_entityManager->GetPlayer().name == "TestKnight") &&
                          (m_economyManager->GetGold() == expectedGold) &&
                          (m_economyManager->GetEquippedWeaponId() == expectedWeapon) &&
                          (m_entityManager->GetPlayer().level == expectedLevel) &&
                          (m_questManager->GetQuestStatus("q3_dokkaebi_king") == QuestStatus::Completed);
        m_saveManager->DeleteSave(kTestSlot);
        if (!restoredOk) {
            std::cerr << "[SmokeTest] FAIL: SaveManager restored state mismatch\n";
            return 16;
        }
        std::cout << "[SmokeTest] SaveManager Memento JSON save/load & custom player name verified\n";
    }

    // Test InputManager custom keybinding rebind, conflict swap, and persistence on isolated temp file
    {
        std::string tmpKb = (fs::path(m_basePath) / "saves" / "keybindings_smoketest.json").string();
        int origAttack = m_inputManager->GetPrimaryKey(InputAction::Attack);
        int origSkill1 = m_inputManager->GetPrimaryKey(InputAction::Skill1);
        int origSkill10 = m_inputManager->GetPrimaryKey(InputAction::Skill10);
        if (origSkill1 != KEY_ONE || origSkill10 != KEY_ZERO) {
            std::cerr << "[SmokeTest] FAIL: Default skill_1..skill_10 keybinding mismatch\n";
            return 18;
        }
        // Rebind Attack to Skill1's key -> should swap automatically
        m_inputManager->SetPrimaryKey(InputAction::Attack, origSkill1, false);
        if (m_inputManager->GetPrimaryKey(InputAction::Attack) != origSkill1 ||
            m_inputManager->GetPrimaryKey(InputAction::Skill1) != origAttack) {
            std::cerr << "[SmokeTest] FAIL: InputManager conflict swap failed\n";
            return 18;
        }
        if (!m_inputManager->SaveUserBindings(tmpKb)) {
            std::cerr << "[SmokeTest] FAIL: InputManager save failed\n";
            return 19;
        }
        m_inputManager->ResetToDefaults(false);
        if (!m_inputManager->LoadUserBindings(tmpKb) ||
            m_inputManager->GetPrimaryKey(InputAction::Attack) != origSkill1) {
            std::error_code ec;
            fs::remove(tmpKb, ec);
            std::cerr << "[SmokeTest] FAIL: InputManager load failed\n";
            return 20;
        }
        m_inputManager->ResetToDefaults(false);
        std::error_code ec;
        fs::remove(tmpKb, ec);

        // Verify IME disassociation state during gameplay (prevents Korean IME VK_PROCESSKEY swallowing WASD/K/Q)
        m_inputManager->SyncImeForTextInput(true);
        bool imeOnOk = m_inputManager->IsTextInputModeActive();
        UpdateFrame(1.0f / 60.0f); // Playing screen must auto-disable text IME
        bool imeOffOk = !m_inputManager->IsTextInputModeActive();
        if (!imeOnOk || !imeOffOk) {
            std::cerr << "[SmokeTest] FAIL: InputManager IME auto-disassociation during gameplay failed\n";
            return 20;
        }
        std::cout << "[SmokeTest] InputManager custom keybinding rebind/swap/save/load & Win32 IME guard verified\n";
    }

    // Test Composable Skill System, Resource Costs (MP/Energy/HP), Expandable Slots (3 -> 10), and Save round-trip
    {
        constexpr int kSkillTestSlot = 98;
        m_saveManager->DeleteSave(kSkillTestSlot);
        StartNewGame("SkillTester");

        if (m_dataManager->GetSkillCount() < 5 ||
            m_skillManager->GetUnlockedSlotCount() != 3 ||
            m_skillManager->GetMaxSlotCount() != 10) {
            std::cerr << "[SmokeTest] FAIL: SkillManager initial slot config mismatch\n";
            return 23;
        }

        // Expand slots from 3 all the way to 10 (max) and verify cap
        m_economyManager->AddGold(2000);
        for (int s = 3; s < 10; ++s) {
            if (!m_skillManager->ExpandEquipSlot(true, false)) {
                std::cerr << "[SmokeTest] FAIL: ExpandEquipSlot failed at slot " << s << "\n";
                return 24;
            }
        }
        if (m_skillManager->GetUnlockedSlotCount() != 10 || m_skillManager->ExpandEquipSlot(true, false)) {
            std::cerr << "[SmokeTest] FAIL: Max 10 skill slot cap verification failed\n";
            return 25;
        }

        // Equip thunder_stomp into slot 3 (index 3) and cast MP/Energy skills
        if (!m_skillManager->EquipSkill(3, "thunder_stomp", false) ||
            m_skillManager->GetEquippedSkillId(3) != "thunder_stomp") {
            std::cerr << "[SmokeTest] FAIL: EquipSkill into expanded slot failed\n";
            return 26;
        }

        float mpBefore = m_entityManager->GetPlayer().mp;
        float enBefore = m_entityManager->GetPlayer().energy;
        // Slot 0 (whirlwind_slash, Martial) consumes MP (내공); Slot 1 (aegis_heal, Dosul) consumes Energy (기력)
        if (!m_skillManager->TryCastSlot(0) || m_entityManager->GetPlayer().mp >= mpBefore) {
            std::cerr << "[SmokeTest] FAIL: Martial MP skill cast or cost deduction failed\n";
            return 27;
        }
        if (!m_skillManager->TryCastSlot(1) ||
            m_entityManager->GetPlayer().energy >= enBefore ||
            m_entityManager->GetPlayer().status.shieldHp <= 0) {
            std::cerr << "[SmokeTest] FAIL: Dosul Energy shield/heal skill cast failed\n";
            return 28;
        }

        // Test insufficient Energy rejection for Dosul slot 2 (ember_bolt)
        m_entityManager->GetPlayerMutable().energy = 0.0f;
        if (m_skillManager->TryCastSlot(2)) {
            std::cerr << "[SmokeTest] FAIL: Dosul cast succeeded with 0 Energy\n";
            return 29;
        }

        // Test shield absorption on DamagePlayer (disable evasion momentarily for deterministic verification)
        int hpBeforeHit = m_entityManager->GetPlayer().hp;
        int shBeforeHit = m_entityManager->GetPlayer().status.shieldHp;
        m_entityManager->GetPlayerMutable().evasionPct = 0.0f;
        m_combatManager->DamagePlayer(20, m_entityManager->GetPlayer().pos);
        m_entityManager->RecalculatePlayerStats();
        if (m_entityManager->GetPlayer().status.shieldHp >= shBeforeHit || m_entityManager->GetPlayer().hp < hpBeforeHit) {
            std::cerr << "[SmokeTest] FAIL: Shield failed to absorb incoming damage\n";
            return 30;
        }

        // Test Martial/Dosul school classification & Always-on / Conditional Passive Skills
        {
            const SkillSpec* skMartial = m_dataManager->GetSkillSpec("whirlwind_slash");
            const SkillSpec* skDosul = m_dataManager->GetSkillSpec("aegis_heal");
            const SkillSpec* skAlways = m_dataManager->GetSkillSpec("iron_sword_mind");
            const SkillSpec* skLowHp = m_dataManager->GetSkillSpec("talisman_aegis");
            const SkillSpec* skOnKill = m_dataManager->GetSkillSpec("tiger_blood_surge");
            if (!skMartial || skMartial->school != SkillSchool::Martial || skMartial->kind != SkillKind::Active ||
                !skDosul || skDosul->school != SkillSchool::Dosul || skDosul->kind != SkillKind::Active ||
                !skAlways || skAlways->kind != SkillKind::Passive || skAlways->passiveTrigger != PassiveTrigger::Always ||
                !skLowHp || skLowHp->kind != SkillKind::Passive || skLowHp->passiveTrigger != PassiveTrigger::OnLowHp ||
                !skOnKill || skOnKill->kind != SkillKind::Passive || skOnKill->passiveTrigger != PassiveTrigger::OnKill) {
                std::cerr << "[SmokeTest] FAIL: Skill school/kind/passive_trigger metadata mismatch\n";
                return 53;
            }
            // Passives must never occupy active cast slots
            if (m_skillManager->EquipSkill(0, "iron_sword_mind", false)) {
                std::cerr << "[SmokeTest] FAIL: Passive skill was wrongly equipped into an active slot\n";
                return 54;
            }
            // Always-on Lv.1 passives (iron_sword_mind + blue_cloud_breath) apply bonus stats automatically
            auto pBonus = m_skillManager->GetPassiveBonusStats();
            const auto& pRef = m_entityManager->GetPlayer();
            if (pBonus["atk"] < 4.0f || pBonus["int"] < 3.0f || pRef.armorPen < 2 || pRef.totalInt <= pRef.baseInt) {
                std::cerr << "[SmokeTest] FAIL: Always-on passive bonus stats not applied\n";
                return 55;
            }
            // Level up to Lv.2 -> unlock conditional passives (tiger_blood_surge & talisman_aegis)
            m_entityManager->GainExp(120);
            if (!m_skillManager->IsPassiveActive("tiger_blood_surge") || !m_skillManager->IsPassiveActive("talisman_aegis")) {
                std::cerr << "[SmokeTest] FAIL: Level 2 conditional passives did not unlock\n";
                return 56;
            }
            // Conditional OnLowHp passive triggers shield & starts internal cooldown
            auto& pMut = m_entityManager->GetPlayerMutable();
            pMut.status.Clear();
            pMut.hp = std::max(1, static_cast<int>(pMut.maxHp * 0.30f));
            int lowProcs = m_skillManager->TriggerPassiveEvent(PassiveTrigger::OnLowHp, pMut.pos);
            if (lowProcs < 1 || pMut.status.shieldHp < 70 || m_skillManager->GetPassiveCooldown("talisman_aegis") <= 0.0f) {
                std::cerr << "[SmokeTest] FAIL: OnLowHp conditional passive failed to trigger\n";
                return 57;
            }
            // Must not double-trigger while on internal cooldown
            if (m_skillManager->TriggerPassiveEvent(PassiveTrigger::OnLowHp, pMut.pos) != 0) {
                std::cerr << "[SmokeTest] FAIL: Conditional passive bypassed internal cooldown\n";
                return 58;
            }
            // Conditional OnKill Martial passive restores MP (내공) & grants combat buff
            pMut.mp = 10.0f;
            int killProcs = m_skillManager->TriggerPassiveEvent(PassiveTrigger::OnKill, pMut.pos);
            if (killProcs < 1 || pMut.mp <= 10.0f || pMut.status.atkBuffMult < 1.15f) {
                std::cerr << "[SmokeTest] FAIL: OnKill conditional passive failed to trigger\n";
                return 59;
            }
            std::cout << "[SmokeTest] Martial/Dosul schools & Always-On / Conditional Passive Skills verified\n";
        }

        // Test SaveManager round-trip for expanded skill slots & equipped skills
        if (!m_saveManager->SaveGame(kSkillTestSlot, true)) {
            std::cerr << "[SmokeTest] FAIL: SaveGame for skill state failed\n";
            return 31;
        }
        StartNewGame("ResetTester");
        if (m_skillManager->GetUnlockedSlotCount() != 3) {
            m_saveManager->DeleteSave(kSkillTestSlot);
            std::cerr << "[SmokeTest] FAIL: SkillManager did not reset to 3 slots\n";
            return 32;
        }
        if (!ContinueSavedGame(kSkillTestSlot, true) ||
            m_skillManager->GetUnlockedSlotCount() != 10 ||
            m_skillManager->GetEquippedSkillId(3) != "thunder_stomp") {
            m_saveManager->DeleteSave(kSkillTestSlot);
            std::cerr << "[SmokeTest] FAIL: SaveManager failed to restore expanded skill slots\n";
            return 33;
        }
        m_saveManager->DeleteSave(kSkillTestSlot);
        std::cout << "[SmokeTest] Composable SkillManager (MP/Energy/HP costs, 3->10 slots, shield/effects, save/load) verified\n";
    }

    // Test 4 Primary Stats (STR/AGI/INT/LUK), Level-up Stat Points, Quest & Special Equipment Additional Stats, and Save/Load
    {
        constexpr int kStatTestSlot = 97;
        m_saveManager->DeleteSave(kStatTestSlot);
        StartNewGame("StatHero");

        const auto& p = m_entityManager->GetPlayer();
        if (p.baseStr != 5 || p.baseAgi != 5 || p.baseInt != 5 || p.baseLuk != 5 || p.statPoints != 3) {
            std::cerr << "[SmokeTest] FAIL: Initial primary stats or stat points mismatch\n";
            return 34;
        }
        int atkBefore = p.atk;
        int mpBefore = p.maxMp;
        float critBefore = p.critChancePct;
        if (!m_entityManager->AllocateStatPoint(PrimaryStat::Strength) ||
            !m_entityManager->AllocateStatPoint(PrimaryStat::Intelligence) ||
            !m_entityManager->AllocateStatPoint(PrimaryStat::Luck)) {
            std::cerr << "[SmokeTest] FAIL: AllocateStatPoint failed\n";
            return 35;
        }
        if (p.atk <= atkBefore || p.maxMp <= mpBefore || p.critChancePct <= critBefore || p.statPoints != 0) {
            std::cerr << "[SmokeTest] FAIL: Primary stat scaling mismatch\n";
            return 36;
        }

        // Level-up grants stat points
        m_entityManager->GainExp(120);
        if (p.level < 2 || p.statPoints < 5) {
            std::cerr << "[SmokeTest] FAIL: Level-up did not grant stat points\n";
            return 37;
        }

        // Quest completion grants permanent additional stats (q1 -> evasion +3%, gold_bonus +5%, stat_points +2)
        float evBefore = p.evasionPct;
        m_questManager->AcceptQuest("q1_slime_hunt");
        for (int i = 0; i < q1Req; ++i) m_questManager->NotifyTargetKilled("slime");
        m_questManager->CompleteQuest("q1_slime_hunt");
        if (p.evasionPct <= evBefore || p.permanentBonusStats.find("evasion") == p.permanentBonusStats.end()) {
            std::cerr << "[SmokeTest] FAIL: Quest permanent bonus stats were not granted\n";
            return 38;
        }

        // Special equipment (sword_ember) & passive relic (sansin_jade) grant additional stats
        m_economyManager->AddItem("sword_ember", 1);
        m_economyManager->UseOrEquipItem("sword_ember");
        m_economyManager->AddItem("sansin_jade", 1);
        if (p.lifestealPct <= 0.0f || p.armorPen <= 0 || p.totalStr <= p.baseStr || p.totalLuk <= p.baseLuk) {
            std::cerr << "[SmokeTest] FAIL: Special equipment / relic bonus stats not applied\n";
            return 39;
        }

        // SaveManager round-trip preserves base stats, stat points, and permanent quest bonus stats
        int expectedStr = p.baseStr;
        int expectedPts = p.statPoints;
        float expectedLifesteal = p.lifestealPct;
        if (!m_saveManager->SaveGame(kStatTestSlot, true)) {
            std::cerr << "[SmokeTest] FAIL: SaveGame for stat state failed\n";
            return 40;
        }
        StartNewGame("FreshReset");
        if (!ContinueSavedGame(kStatTestSlot, true) ||
            m_entityManager->GetPlayer().baseStr != expectedStr ||
            m_entityManager->GetPlayer().statPoints != expectedPts ||
            m_entityManager->GetPlayer().lifestealPct != expectedLifesteal) {
            m_saveManager->DeleteSave(kStatTestSlot);
            std::cerr << "[SmokeTest] FAIL: SaveManager failed to restore primary/bonus stats\n";
            return 41;
        }
        m_saveManager->DeleteSave(kStatTestSlot);
        std::cout << "[SmokeTest] Primary Stats (STR/AGI/INT/LUK), Level-up Points, Quest/Gear Additional Stats & Save/Load verified\n";
    }

    // Test Non-Combat Village Quests (talk / gather / deliver) & Specialized NPC Roles (blacksmith / innkeeper / dosa)
    {
        constexpr int kVillageTestSlot = 96;
        m_saveManager->DeleteSave(kVillageTestSlot);
        StartNewGame("JoseonHero");

        // 1. Non-combat Talk quest (q9_village_tour)
        if (!m_questManager->AcceptQuest("q9_village_tour")) {
            std::cerr << "[SmokeTest] FAIL: Accept q9_village_tour failed\n";
            return 42;
        }
        m_questManager->NotifyNpcTalked("npc_blacksmith");
        m_questManager->NotifyNpcTalked("npc_innkeeper");
        m_questManager->NotifyNpcTalked("npc_dosa");
        if (m_questManager->GetQuestStatus("q9_village_tour") != QuestStatus::ReadyToTurnIn ||
            !m_questManager->CompleteQuest("q9_village_tour") ||
            m_economyManager->GetItemCount("rice_cake") < 2) {
            std::cerr << "[SmokeTest] FAIL: Non-combat talk quest q9_village_tour failed\n";
            return 43;
        }

        // 2. Non-combat Gather + Deliver quest (q10_herb_gathering)
        int cakesBefore = m_economyManager->GetItemCount("rice_cake");
        if (!m_questManager->AcceptQuest("q10_herb_gathering")) {
            std::cerr << "[SmokeTest] FAIL: Accept q10_herb_gathering failed\n";
            return 44;
        }
        for (int i = 0; i < 4; ++i) m_questManager->NotifyGathered("herb");
        if (m_questManager->GetQuestStatus("q10_herb_gathering") != QuestStatus::ReadyToTurnIn ||
            !m_questManager->CompleteQuest("q10_herb_gathering") ||
            m_economyManager->GetItemCount("rice_cake") != cakesBefore - 1) {
            std::cerr << "[SmokeTest] FAIL: Non-combat gather/deliver quest q10_herb_gathering failed\n";
            return 45;
        }

        // 3. Blacksmith Enhancement (+ATK/+DEF/+HP) & Save/Load persistence
        m_economyManager->AddGold(1000);
        int atkBeforeEnh = m_entityManager->GetPlayer().atk;
        int defBeforeEnh = m_entityManager->GetPlayer().def;
        if (!m_economyManager->EnhanceWeapon() || !m_economyManager->EnhanceArmor() ||
            m_entityManager->GetPlayer().atk <= atkBeforeEnh ||
            m_entityManager->GetPlayer().def <= defBeforeEnh) {
            std::cerr << "[SmokeTest] FAIL: Blacksmith enhancement failed\n";
            return 46;
        }

        // 4. Innkeeper Meal Buff & Dosa Stat Reset / Blessing
        if (!m_entityManager->ApplyInnkeeperMeal(2) ||
            m_entityManager->GetPlayer().status.atkBuffMult <= 1.2f ||
            m_entityManager->GetPlayer().status.shieldHp < 60) {
            std::cerr << "[SmokeTest] FAIL: Innkeeper meal buff failed\n";
            return 47;
        }
        m_entityManager->AllocateStatPoint(PrimaryStat::Strength);
        m_entityManager->AllocateStatPoint(PrimaryStat::Agility);
        int investedBefore = m_entityManager->GetInvestedStatPoints();
        int ptsBeforeReset = m_entityManager->GetPlayer().statPoints;
        if (investedBefore < 2 || !m_entityManager->ResetAllocatedStats(100) ||
            m_entityManager->GetInvestedStatPoints() != 0 ||
            m_entityManager->GetPlayer().statPoints != ptsBeforeReset + investedBefore ||
            !m_entityManager->ApplyDosaBlessing(50)) {
            std::cerr << "[SmokeTest] FAIL: Dosa stat reset or blessing failed\n";
            return 48;
        }

        // Save/Load enhancement levels round-trip
        if (!m_saveManager->SaveGame(kVillageTestSlot, true)) {
            std::cerr << "[SmokeTest] FAIL: SaveGame for village/enhance state failed\n";
            return 49;
        }
        StartNewGame("ResetVillage");
        if (!ContinueSavedGame(kVillageTestSlot, true) ||
            m_economyManager->GetWeaponEnhanceLevel() != 1 ||
            m_economyManager->GetArmorEnhanceLevel() != 1 ||
            m_questManager->GetQuestStatus("q10_herb_gathering") != QuestStatus::Completed) {
            m_saveManager->DeleteSave(kVillageTestSlot);
            std::cerr << "[SmokeTest] FAIL: SaveManager failed to restore enhance levels / village quests\n";
            return 50;
        }
        m_saveManager->DeleteSave(kVillageTestSlot);
        std::cout << "[SmokeTest] Non-combat village quests (talk/gather/deliver) & NPC roles (blacksmith/innkeeper/dosa) verified\n";
    }

    // Test Exit & Save confirmation UI flow (window-close interception -> save & quit on isolated slot 99)
    {
        constexpr int kExitTestSlot = 99;
        m_saveManager->DeleteSave(kExitTestSlot);
        StartNewGame("ExitTester");
        m_shouldQuit = false;
        RequestExitDialog();
        if (!m_uiManager->IsExitDialogOpen() || !m_uiManager->IsBlockingGameplayInput() || m_shouldQuit) {
            std::cerr << "[SmokeTest] FAIL: RequestExitDialog did not open modal or quit prematurely\n";
            return 21;
        }
        // Render unified ESC system menu (Tab 0: Save/Load Slots + Tab 1: Keybinding Settings)
        UpdateFrame(1.0f / 60.0f);
        RenderFrame();
        m_uiManager->OpenSystemMenu(1);
        if (!m_uiManager->IsSettingsOpen() || m_uiManager->GetSystemMenuTab() != 1) {
            std::cerr << "[SmokeTest] FAIL: OpenSystemMenu(1) did not switch to keybinding tab\n";
            return 23;
        }
        RenderFrame();
        ConfirmQuit(true, kExitTestSlot);
        if (!m_shouldQuit || !m_saveManager->HasSaveFile(kExitTestSlot)) {
            m_saveManager->DeleteSave(kExitTestSlot);
            std::cerr << "[SmokeTest] FAIL: ConfirmQuit(saveBeforeQuit=true) failed\n";
            return 22;
        }
        SaveSlotSummary summary = m_saveManager->GetSlotSummary(kExitTestSlot);
        if (!summary.exists || summary.playerName != "ExitTester" || summary.level < 1) {
            m_saveManager->DeleteSave(kExitTestSlot);
            std::cerr << "[SmokeTest] FAIL: SaveManager::GetSlotSummary failed to parse saved slot\n";
            return 24;
        }
        // Verify launching utility panels from ESC keeps ESC menu open underneath & supports drag offsets + Z-order
        m_uiManager->OpenUtilityPanelFromSystemMenu("stats_panel");
        m_uiManager->SetPanelDragOffset("exit_panel", Vector2{-30.0f, 10.0f});
        m_uiManager->SetPanelDragOffset("stats_panel", Vector2{45.0f, -15.0f});
        RenderFrame();
        if (!m_uiManager->IsExitDialogOpen() || !m_uiManager->IsStatsOpen() ||
            m_uiManager->GetTopmostOpenPanelId() != "stats_panel" ||
            std::fabs(m_uiManager->GetPanelDragOffset("stats_panel").x - 45.0f) > 1.0f) {
            m_saveManager->DeleteSave(kExitTestSlot);
            std::cerr << "[SmokeTest] FAIL: ESC utility overlay or panel drag offset failed\n";
            return 33;
        }
        m_uiManager->OpenUtilityPanelFromSystemMenu("world_map_panel");
        RenderFrame();
        if (!m_uiManager->IsExitDialogOpen() || !m_uiManager->IsWorldMapOpen() ||
            m_uiManager->GetTopmostOpenPanelId() != "world_map_panel") {
            m_saveManager->DeleteSave(kExitTestSlot);
            std::cerr << "[SmokeTest] FAIL: ESC world map overlay did not keep ESC menu open\n";
            return 34;
        }
        m_uiManager->ResetAllPanelOffsets();
        m_uiManager->CloseAllPanels();
        m_saveManager->DeleteSave(kExitTestSlot);
        m_shouldQuit = false;
        std::cout << "[SmokeTest] Unified ESC System Menu (Non-Closing Utility Overlays + Z-Order + Drag + Save/Load + Keybinds) verified\n";
    }

    // Test Dedicated Consumable Quick-Item Bar (4 freely assignable slots, right-click cycle, 0.4s global cooldown, Save/Load)
    {
        constexpr int kQuickItemSlot = 92;
        m_saveManager->DeleteSave(kQuickItemSlot);
        StartNewGame("QuickItemTester");
        auto& eco = *m_economyManager;
        eco.AddItem("potion_hp", 3);
        eco.AddItem("rice_cake", 2);

        if (eco.GetQuickItemSlot(0).empty() || !eco.SetQuickItemSlot(0, "rice_cake", false) ||
            eco.GetQuickItemSlot(0) != "rice_cake") {
            std::cerr << "[SmokeTest] FAIL: Quick item slot assignment failed\n";
            return 25;
        }
        std::string beforeCycle = eco.GetQuickItemSlot(0);
        if (!eco.CycleQuickItemSlot(0) || eco.GetQuickItemSlot(0) == beforeCycle) {
            std::cerr << "[SmokeTest] FAIL: Quick item right-click cycle failed\n";
            return 26;
        }
        eco.SetQuickItemSlot(0, "potion_hp", false);
        eco.SetQuickItemSlot(1, "rice_cake", false);

        // Verify 0.4s global consumable cooldown blocks rapid double-use
        auto& p = m_entityManager->GetPlayerMutable();
        p.hp = std::max(1, p.maxHp - 80);
        int hpCountBefore = eco.GetItemCount("potion_hp");
        int rcCountBefore = eco.GetItemCount("rice_cake");
        if (!eco.UseQuickItemSlot(0) || eco.GetItemCount("potion_hp") != hpCountBefore - 1 ||
            eco.GetConsumableCooldown() <= 0.3f) {
            std::cerr << "[SmokeTest] FAIL: Quick item slot 0 use or 0.4s cooldown start failed\n";
            return 27;
        }
        if (eco.UseQuickItemSlot(1) || eco.GetItemCount("rice_cake") != rcCountBefore) {
            std::cerr << "[SmokeTest] FAIL: 0.4s global consumable cooldown did not block rapid second use\n";
            return 28;
        }
        eco.Update(0.45f);
        if (eco.GetConsumableCooldown() > 0.0f) {
            std::cerr << "[SmokeTest] FAIL: Consumable cooldown did not expire after 0.45s\n";
            return 29;
        }
        p.hp = std::max(1, p.maxHp - 80);
        if (!eco.UseQuickItemSlot(1) || eco.GetItemCount("rice_cake") != rcCountBefore - 1) {
            std::cerr << "[SmokeTest] FAIL: Quick item slot 1 failed after cooldown expiry\n";
            return 30;
        }

        // Verify Save/Load persistence of custom quick_item_slots
        eco.SetQuickItemSlot(2, "talisman_disguise", false);
        if (!m_saveManager->SaveGame(kQuickItemSlot, true)) {
            std::cerr << "[SmokeTest] FAIL: SaveGame failed during quick item slot test\n";
            return 31;
        }
        eco.SetQuickItemSlot(2, "potion_hp", false);
        if (!m_saveManager->LoadGame(kQuickItemSlot, true) ||
            eco.GetQuickItemSlot(2) != "talisman_disguise") {
            m_saveManager->DeleteSave(kQuickItemSlot);
            std::cerr << "[SmokeTest] FAIL: Quick item slot assignment did not persist across Save/Load\n";
            return 32;
        }
        m_saveManager->DeleteSave(kQuickItemSlot);
        RenderFrame();
        std::cout << "[SmokeTest] Dedicated Consumable Quick-Item Bar (4 slots, cycle, 0.4s GCD, Save/Load) verified\n";
    }

    // Test UTF-8 Korean UI text wrapping & truncation overflow guards
    {
        const NpcSpec* pond = m_dataManager->GetNpcSpec("npc_healer");
        std::string sample = pond ? pond->greeting : m_dataManager->GetText("toast.welcome");
        constexpr float kBoxW = 240.0f;
        auto wrapped = m_resourceManager->WrapTextKR(sample, kBoxW, 15.5f);
        if (wrapped.size() < 2) {
            std::cerr << "[SmokeTest] FAIL: WrapTextKR did not wrap long Korean text\n";
            return 51;
        }
        for (const auto& line : wrapped) {
            if (m_resourceManager->MeasureTextKR(line, 15.5f) > kBoxW + 1.0f) {
                std::cerr << "[SmokeTest] FAIL: Wrapped line exceeded maxWidth\n";
                return 52;
            }
        }
        std::string truncated = m_resourceManager->TruncateTextKR(sample, 110.0f, 15.5f);
        if (truncated.empty() || m_resourceManager->MeasureTextKR(truncated, 15.5f) > 111.0f) {
            std::cerr << "[SmokeTest] FAIL: TruncateTextKR exceeded maxWidth\n";
            return 53;
        }
        std::cout << "[SmokeTest] UTF-8 Korean UI wrap & fit overflow guards verified (" << wrapped.size() << " wrapped lines)\n";
    }

    // Test Open-World Engine Systems (Frustum Culling, 16x16 Chunk Cache, Baked Minimap, Seamless Regions & SpatialGrid AOI)
    {
        StartNewGame("OpenWorldTester");
        ChangeMap("town", 15, 14, false);
        SnapCameraToPlayer();
        UpdateFrame(1.0f / 60.0f);
        RenderFrame();

        int totalTiles = m_mapManager->GetWidth() * m_mapManager->GetHeight();
        if (!m_mapManager->HasMinimapTexture() ||
            m_mapManager->GetMinimapTexture().width != m_mapManager->GetWidth() ||
            m_mapManager->GetMinimapTexture().height != m_mapManager->GetHeight()) {
            std::cerr << "[SmokeTest] FAIL: Baked minimap texture invalid\n";
            return 60;
        }
        if (m_mapManager->GetLastDrawnChunkCount() < 1 ||
            m_mapManager->GetCachedChunkCount() < 1 ||
            m_mapManager->GetLastVisibleTileCount() >= totalTiles) {
            std::cerr << "[SmokeTest] FAIL: Frustum culling or 16x16 chunk RenderTexture2D cache failed\n";
            return 61;
        }

        // Seamless Region transition inside town (town_village safe -> town_backhill combat)
        if (!m_mapManager->GetActiveRegion() || m_mapManager->GetActiveRegion()->id != "town_village" ||
            !m_mapManager->IsSafeZoneAt(m_entityManager->GetPlayer().pos)) {
            std::cerr << "[SmokeTest] FAIL: Initial seamless region detection failed\n";
            return 62;
        }
        m_entityManager->GetPlayerMutable().pos = m_mapManager->TileToWorldCenter(30, 12);
        UpdateFrame(1.0f / 60.0f);
        if (!m_mapManager->GetActiveRegion() || m_mapManager->GetActiveRegion()->id != "town_backhill" ||
            m_mapManager->IsSafeZoneAt(m_entityManager->GetPlayer().pos)) {
            std::cerr << "[SmokeTest] FAIL: Seamless region transition (town_village -> town_backhill) failed\n";
            return 63;
        }

        // SpatialGrid AOI Active Bubble Sleep/Wake & Neighbor Query
        m_entityManager->GetPlayerMutable().pos = m_mapManager->TileToWorldCenter(2, 12);
        SnapCameraToPlayer();
        UpdateFrame(1.0f / 60.0f);
        RenderFrame();
        std::vector<size_t> nearWest;
        m_entityManager->QueryMonstersInRadius(m_entityManager->GetPlayer().pos, 150.0f, nearWest);
        std::vector<size_t> nearBackhill;
        m_entityManager->QueryMonstersInRadius(m_mapManager->TileToWorldCenter(30, 12), 260.0f, nearBackhill);
        if (m_entityManager->GetLastSleepingMonsterCount() < 1 || !nearWest.empty() || nearBackhill.empty()) {
            std::cerr << "[SmokeTest] FAIL: SpatialGrid AOI sleep/wake or neighbor query failed\n";
            return 64;
        }
        std::cout << "[SmokeTest] Open-World systems (Frustum Culling, "
                  << m_mapManager->GetLastDrawnChunkCount() << " cached 16x16 chunks, Baked Minimap, Seamless Regions, "
                  << "SpatialGrid AOI sleeping=" << m_entityManager->GetLastSleepingMonsterCount() << ") verified\n";
    }

    // Test Warp Label Proximity Rendering & interact_only vs Auto-Step-In Warp Separation
    {
        StartNewGame("WarpTester");
        ChangeMap("town", 15, 14, false);
        const WarpSpec* elderDoor = m_mapManager->FindWarpAtWorldPos(m_mapManager->TileToWorldCenter(15, 4));
        const WarpSpec* bossGate = m_mapManager->FindWarpAtWorldPos(m_mapManager->TileToWorldCenter(82, 4));
        if (!elderDoor || !elderDoor->interactOnly || elderDoor->label.empty() ||
            !bossGate || bossGate->interactOnly || bossGate->label.empty()) {
            std::cerr << "[SmokeTest] FAIL: WarpSpec interact_only/label metadata invalid\n";
            return 65;
        }

        // Standing on interact_only doorway MUST NOT auto-warp
        m_entityManager->GetPlayerMutable().pos = m_mapManager->TileToWorldCenter(15, 4);
        m_entityManager->GetPlayerMutable().warpCooldownTimer = 0.0f;
        SnapCameraToPlayer();
        UpdateFrame(1.0f / 60.0f);
        RenderFrame();
        if (m_mapManager->GetCurrentMapId() != "town") {
            std::cerr << "[SmokeTest] FAIL: interact_only warp auto-triggered on step-in\n";
            return 66;
        }

        // Pressing Interact ([E]) on interact_only doorway enters interior_elder
        if (!m_entityManager->TryInteractWarp() || m_mapManager->GetCurrentMapId() != "interior_elder") {
            std::cerr << "[SmokeTest] FAIL: TryInteractWarp failed to enter interior_elder\n";
            return 67;
        }
        RenderFrame();

        // Stepping on interior_elder interact_only exit MUST NOT auto-exit, while TryInteractWarp returns to town
        m_entityManager->GetPlayerMutable().pos = m_mapManager->TileToWorldCenter(7, 10);
        m_entityManager->GetPlayerMutable().warpCooldownTimer = 0.0f;
        UpdateFrame(1.0f / 60.0f);
        if (m_mapManager->GetCurrentMapId() != "interior_elder") {
            std::cerr << "[SmokeTest] FAIL: interior_elder interact_only exit auto-triggered\n";
            return 68;
        }
        if (!m_entityManager->TryInteractWarp() || m_mapManager->GetCurrentMapId() != "town") {
            std::cerr << "[SmokeTest] FAIL: TryInteractWarp failed to return from interior_elder to town\n";
            return 69;
        }

        // Stepping on automatic step-in portal (interact_only == false) MUST auto-warp into boss_room
        m_entityManager->GetPlayerMutable().pos = m_mapManager->TileToWorldCenter(82, 4);
        m_entityManager->GetPlayerMutable().warpCooldownTimer = 0.0f;
        SnapCameraToPlayer();
        UpdateFrame(1.0f / 60.0f);
        if (m_mapManager->GetCurrentMapId() != "boss_room") {
            std::cerr << "[SmokeTest] FAIL: Automatic step-in warp (boss_room) did not trigger\n";
            return 70;
        }
        std::cout << "[SmokeTest] Warp proximity labels & interact_only vs auto step-in warps verified\n";
    }

    // Test Roll (뇌려타곤) animation/physics & Dedicated Gyeonggong (경공) Skill System + Save/Load
    {
        StartNewGame("GyeonggongTester");
        const auto& pSpec = m_dataManager->GetPlayerSpec();
        if (pSpec.anim.rollArtId != 104 || m_resourceManager->GetTexture(104).id == 0 ||
            pSpec.dashSpeed > 260.0f || pSpec.dashCooldown > 0.7f ||
            m_inputManager->GetPrimaryKey(InputAction::Gyeonggong) <= 0) {
            std::cerr << "[SmokeTest] FAIL: Roll sprite/physics or Gyeonggong keybinding invalid\n";
            return 71;
        }

        // Verify Gyeonggong is equipped in its dedicated slot and rejected from normal active slots
        if (m_skillManager->GetEquippedGyeonggongId() != "wind_step_gyeonggong" ||
            m_skillManager->EquipSkill(0, "wind_step_gyeonggong", false)) {
            std::cerr << "[SmokeTest] FAIL: Gyeonggong dedicated slot isolation failed\n";
            return 72;
        }

        // Verify Roll animation state renders cleanly
        auto& p = m_entityManager->GetPlayerMutable();
        p.dashTimer = pSpec.dashDuration;
        p.dashDurationTotal = pSpec.dashDuration;
        p.dashSpeed = pSpec.dashSpeed;
        p.dashIsRoll = true;
        p.animState = AnimState::Roll;
        UpdateFrame(1.0f / 60.0f);
        RenderFrame();
        if (p.animState != AnimState::Roll) {
            std::cerr << "[SmokeTest] FAIL: Roll AnimState did not stay active during roll\n";
            return 73;
        }

        // Clear roll, then cast Gyeonggong (Martial -> consumes MP 내공) and verify distinct dashSpeed (> roll speed), speed buff & cooldown
        p.dashTimer = 0.0f;
        p.dashIsRoll = false;
        p.mp = static_cast<float>(p.maxMp);
        float mpBeforeGyeong = p.mp;
        if (!m_skillManager->TryCastGyeonggong() ||
            p.dashIsRoll || p.dashSpeed <= pSpec.dashSpeed + 50.0f ||
            p.status.speedBuffMult < 1.3f ||
            m_skillManager->GetGyeonggongCooldown() <= 0.0f ||
            p.mp >= mpBeforeGyeong) {
            std::cerr << "[SmokeTest] FAIL: Gyeonggong skill cast/dash_impulse speed/buff failed\n";
            return 74;
        }
        RenderFrame();

        // Verify Gyeonggong save/load persistence in isolated slot 97
        m_saveManager->DeleteSave(97);
        if (!m_saveManager->SaveGame(97, false)) {
            std::cerr << "[SmokeTest] FAIL: Gyeonggong SaveGame failed\n";
            return 75;
        }
        m_skillManager->UnequipGyeonggong();
        if (!m_skillManager->GetEquippedGyeonggongId().empty() ||
            !m_saveManager->LoadGame(97, false) ||
            m_skillManager->GetEquippedGyeonggongId() != "wind_step_gyeonggong") {
            m_saveManager->DeleteSave(97);
            std::cerr << "[SmokeTest] FAIL: Gyeonggong LoadGame restoration failed\n";
            return 76;
        }
        m_saveManager->DeleteSave(97);
        std::cout << "[SmokeTest] Roll (뇌려타곤 8-dir anim) & Dedicated Gyeonggong Skill System verified\n";
    }

    // Test Stage 1 Equipment Visuals (HSV Hue-Band Palette Swap Shader + 8-Dir Weapon Socket + HD-2D render_size separation)
    {
        StartNewGame("VisualTester");
        if (!m_resourceManager->HasPaletteSwapShader()) {
            std::cerr << "[SmokeTest] FAIL: Armor HSV palette-swap GLSL shader failed to compile\n";
            return 77;
        }
        const auto& pSpec = m_dataManager->GetPlayerSpec();
        const Texture2D& pIdleTex = m_resourceManager->GetTexture(pSpec.anim.idleArtId);
        const Texture2D& pAtkKiTex = m_resourceManager->GetTexture(pSpec.anim.attackKiArtId);
        const Texture2D& pAtkDrawTex = m_resourceManager->GetTexture(pSpec.anim.attackDrawArtId);
        const NpcSpec* elderSpec = m_dataManager->GetNpcSpec("npc_elder");
        const Texture2D& elderTex = elderSpec ? m_resourceManager->GetTexture(elderSpec->artId) : Texture2D{};
        WeaponSocketFrame wsCheck;
        if (pSpec.anim.frameWidth != 96 || pSpec.anim.frameHeight != 96 ||
            pSpec.anim.renderWidth != 48.0f || pSpec.anim.renderHeight != 48.0f ||
            pIdleTex.width != 384 || pIdleTex.height != 768 ||
            pAtkKiTex.width != 384 || pAtkKiTex.height != 768 ||
            pAtkDrawTex.width != 384 || pAtkDrawTex.height != 768 ||
            !m_dataManager->GetWeaponSocket(103, Direction8::Down, 1, wsCheck) ||
            !m_dataManager->GetWeaponSocket(105, Direction8::Right, 2, wsCheck) ||
            !m_dataManager->GetWeaponSocket(106, Direction8::Up, 1, wsCheck) ||
            !elderSpec || elderSpec->frameSize != 80 || elderSpec->renderSize != 40.0f ||
            elderTex.width != 320 || elderTex.height != 80) {
            std::cerr << "[SmokeTest] FAIL: HD-2D frame_size/render_size, 3-style attack sheets, or weapon_sockets.json mismatch\n";
            return 80;
        }

        const ItemSpec* emberSword = m_dataManager->GetItemSpec("sword_ember");
        const ItemSpec* dragonscaleArmor = m_dataManager->GetItemSpec("armor_dragonscale");
        if (!emberSword || !emberSword->visual.hasSlashTint || emberSword->visual.weaponArtId != 510 ||
            !dragonscaleArmor || !dragonscaleArmor->visual.hasPaletteSwap || !dragonscaleArmor->visual.hasAura) {
            std::cerr << "[SmokeTest] FAIL: ItemVisualSpec data missing for sword_ember/armor_dragonscale\n";
            return 78;
        }

        m_economyManager->AddItem("sword_ember", 1);
        m_economyManager->UseOrEquipItem("sword_ember");
        m_economyManager->AddItem("armor_dragonscale", 1);
        m_economyManager->UseOrEquipItem("armor_dragonscale");

        Color emberSlash = m_combatManager->GetEquippedWeaponSlashTint();
        if (emberSlash.r < 220 || emberSlash.b > 100) {
            std::cerr << "[SmokeTest] FAIL: Equipped weapon slash tint mismatch\n";
            return 79;
        }

        // Render equipped visuals across North/South Z-order and Idle/Walk/Attack/Roll states
        auto& p = m_entityManager->GetPlayerMutable();
        p.dir = Direction8::Down;
        p.animState = AnimState::Attack;
        p.animFrame = 1;
        m_combatManager->PerformPlayerMeleeAttack();
        RenderFrame();

        p.dir = Direction8::Up;
        p.animState = AnimState::Walk;
        RenderFrame();

        p.animState = AnimState::Idle;
        RenderFrame();

        p.animState = AnimState::Roll;
        RenderFrame();
        std::cout << "[SmokeTest] HD-2D render_size decoupling (96->48 player, 80->40 NPC) & HSV Palette Swap / Weapon Socket verified\n";
    }

    // Test Dosul Casting Animation (Art ID 107) & Dynamic Behind-Character Circular Hanja/Hangul Halo FX
    {
        StartNewGame("DosulTester");
        const auto& pSpec = m_dataManager->GetPlayerSpec();
        const Texture2D& dosulTex = m_resourceManager->GetTexture(pSpec.anim.dosulArtId);
        const SkillSpec* emberSpec = m_dataManager->GetSkillSpec("ember_bolt");
        const SkillSpec* aegisSpec = m_dataManager->GetSkillSpec("aegis_heal");
        if (pSpec.anim.dosulArtId != 107 || dosulTex.width != 384 || dosulTex.height != 768 ||
            !emberSpec || emberSpec->castGlyph != "火" ||
            !aegisSpec || aegisSpec->castGlyph != "護") {
            std::cerr << "[SmokeTest] FAIL: Dosul animation spec (107) or cast_glyph JSON metadata mismatch\n";
            return 81;
        }
        Vector2 glyphSz = m_resourceManager->MeasureDosulGlyph("火", 24.0f);
        if (!m_resourceManager->HasDosulFont() ||
            m_resourceManager->GetDosulFont().texture.id == GetFontDefault().texture.id ||
            glyphSz.x <= 4.0f || glyphSz.y <= 4.0f) {
            std::cerr << "[SmokeTest] FAIL: Dosul TTF glyph font failed to load (or silently fell back to default font)\n";
            return 82;
        }
        for (const auto& sk : m_dataManager->GetAllSkills()) {
            if (!sk.castGlyph.empty() && !m_resourceManager->HasDosulGlyphs(sk.castGlyph)) {
                std::cerr << "[SmokeTest] FAIL: Missing rasterized glyph in Dosul font for skill '" << sk.id << "'\n";
                return 86;
            }
        }

        // Cast Dosul active skill -> must enter AnimState::DosulCast and ignite behind-character '火' halo
        if (!m_skillManager->TryCastSkillById("ember_bolt", true)) {
            std::cerr << "[SmokeTest] FAIL: Failed to cast Dosul skill ember_bolt\n";
            return 83;
        }
        const auto& pDosul = m_entityManager->GetPlayer();
        if (pDosul.animState != AnimState::DosulCast || pDosul.dosulCastTimer <= 0.0f ||
            pDosul.dosulHaloTimer <= 0.0f || pDosul.dosulHaloGlyph != "火") {
            std::cerr << "[SmokeTest] FAIL: Dosul cast did not activate DosulCast anim or dynamic halo FX\n";
            return 84;
        }
        RenderFrame();
        UpdateFrame(0.12f);
        RenderFrame();

        // Cast Martial active skill -> must use AnimState::Attack (not DosulCast)
        if (!m_skillManager->TryCastSkillById("whirlwind_slash", true) ||
            m_entityManager->GetPlayer().animState != AnimState::Attack) {
            std::cerr << "[SmokeTest] FAIL: Martial skill cast did not stay on AnimState::Attack\n";
            return 85;
        }
        std::cout << "[SmokeTest] DosulCast animation (107) & dynamic behind-character JSON glyph halo FX ('火'/'護') verified\n";
    }

    // Test Special Stat '도력(doryeok)', Low Natural Regen, Dedicated Recovery Skills & Main Story 1 Chain
    {
        StartNewGame("DoryeokTester");
        const auto& p0 = m_entityManager->GetPlayer();
        int initMaxEn = p0.maxEnergy;
        float initDosulPow = p0.dosulPowerMult;
        if (p0.totalDoryeok != 0 || p0.mpRegenPerSec >= 2.5f || p0.energyRegenPerSec > 2.0f) {
            std::cerr << "[SmokeTest] FAIL: Initial Doryeok or low natural regen spec mismatch\n";
            return 87;
        }
        // Leveling up must NOT increase special stat Doryeok
        m_entityManager->GainExp(120);
        if (m_entityManager->GetPlayer().totalDoryeok != 0) {
            std::cerr << "[SmokeTest] FAIL: Special stat Doryeok wrongly increased via level-up\n";
            return 88;
        }
        int maxEnAfterLv = m_entityManager->GetPlayer().maxEnergy;
        float dosulPowAfterLv = m_entityManager->GetPlayer().dosulPowerMult;

        // Granting +5 Doryeok via story reward increases Max Energy (+75) & Dosul Power (+40%)
        m_entityManager->GrantPermanentBonusStats({{"doryeok", 5.0f}}, false);
        const auto& pDor = m_entityManager->GetPlayer();
        if (pDor.totalDoryeok != 5 ||
            pDor.maxEnergy != maxEnAfterLv + 75 ||
            pDor.dosulPowerMult < dosulPowAfterLv + 0.39f) {
            std::cerr << "[SmokeTest] FAIL: Doryeok scaling on MaxEnergy or DosulPower mismatch\n";
            return 89;
        }

        // Dedicated recovery skills: inner_breath_meditation (2.2s Casting + Meditate anim + Stun cancel -> MP) & spirit_draw_ritual (Energy + '氣' halo)
        auto& pMut = m_entityManager->GetPlayerMutable();
        pMut.mp = 10.0f;
        pMut.energy = 10.0f;
        pMut.status.stunTimer = 0.0f;

        // 1. Verify Casting starts in Meditate pose, does NOT restore MP immediately, and cancels completely on Stun
        if (!m_skillManager->TryCastSkillById("inner_breath_meditation", true) ||
            !m_skillManager->IsCasting() ||
            m_entityManager->GetPlayer().animState != AnimState::Meditate ||
            m_entityManager->GetPlayer().mp >= 25.0f) {
            std::cerr << "[SmokeTest] FAIL: inner_breath_meditation did not enter casting/meditate state\n";
            return 90;
        }
        m_skillManager->Update(0.5f);
        RenderFrame(); // Renders animated qi_gather casting FX & overhead cast progress bar
        pMut.status.stunTimer = 0.6f;
        m_skillManager->OnPlayerStunned();
        if (m_skillManager->IsCasting() || m_entityManager->GetPlayer().mp >= 25.0f) {
            std::cerr << "[SmokeTest] FAIL: Stun did not cancel active skill casting\n";
            return 90;
        }

        // 2. Verify mastery-tier meditate sprite switching (108 base -> 109 10할 breakthrough ready -> 110 극성)
        auto prevMedMastery = m_skillManager->GetSkillMastery("inner_breath_meditation");
        m_skillManager->SetSkillMastery("inner_breath_meditation", 1, 0.0f, 0);
        int artBase = m_entityManager->ResolvePlayerMeditateArtId();
        m_skillManager->SetSkillMastery("inner_breath_meditation", 1, 100.0f, 0);
        int artBreak = m_entityManager->ResolvePlayerMeditateArtId();
        m_skillManager->SetSkillMastery("inner_breath_meditation", 13, 0.0f, 1);
        int artGeuk = m_entityManager->ResolvePlayerMeditateArtId();
        m_skillManager->SetSkillMastery("inner_breath_meditation", prevMedMastery.tier, prevMedMastery.masteryPct, prevMedMastery.peakTrialStage);
        if (artBase != 108 || artBreak != 109 || artGeuk != 110) {
            std::cerr << "[SmokeTest] FAIL: Mastery-tier meditate sprite switching mismatch ("
                      << artBase << "/" << artBreak << "/" << artGeuk << ")\n";
            return 90;
        }

        // 3. Verify full 2.2s cast completes and restores MP (+45)
        pMut.status.stunTimer = 0.0f;
        pMut.mp = 10.0f;
        if (!m_skillManager->TryCastSkillById("inner_breath_meditation", true) || !m_skillManager->IsCasting()) {
            std::cerr << "[SmokeTest] FAIL: inner_breath_meditation failed to restart cast\n";
            return 90;
        }
        for (int step = 0; step < 25; ++step) {
            m_skillManager->Update(0.1f);
        }
        if (m_skillManager->IsCasting() || m_entityManager->GetPlayer().mp < 50.0f) {
            std::cerr << "[SmokeTest] FAIL: inner_breath_meditation failed to complete cast and restore MP\n";
            return 90;
        }
        if (!m_skillManager->TryCastSkillById("spirit_draw_ritual", true) ||
            m_entityManager->GetPlayer().energy < 50.0f ||
            m_entityManager->GetPlayer().dosulHaloGlyph != "氣") {
            std::cerr << "[SmokeTest] FAIL: spirit_draw_ritual failed to restore Energy or display '氣' halo\n";
            return 91;
        }

        // 4. Verify Simultaneous Multi-Cost Skill (MP + Energy + HP + Cast) atomic check & deduction
        {
            nlohmann::json mcSkill = {
                {"id", "smoke_multi_cost_skill"},
                {"name", "삼원합일검"},
                {"school", "martial"},
                {"kind", "active"},
                {"costs", nlohmann::json::array({
                    {{"type", "mp"}, {"amount", 20}},
                    {{"type", "energy"}, {"amount", 15}},
                    {{"type", "hp"}, {"amount", 10}},
                    {{"type", "cast"}, {"amount", 0.4}}
                })},
                {"cast_anim", "meditate"},
                {"cooldown", 2.0},
                {"effects", nlohmann::json::array({
                    {{"type", "shield"}, {"target", "self"}, {"flat_amount", 25}, {"duration", 3.0}}
                })}
            };
            std::string regId;
            if (!m_dataManager->RegisterTransientSkillFromJson(mcSkill, &regId)) {
                std::cerr << "[SmokeTest] FAIL: RegisterTransientSkillFromJson failed for multi-cost skill\n";
                return 92;
            }
            const SkillSpec* mcSpec = m_dataManager->GetSkillSpec(regId);
            if (!mcSpec || mcSpec->costs.size() != 4 || std::fabs(mcSpec->GetEffectiveCastTime() - 0.4f) > 0.01f) {
                std::cerr << "[SmokeTest] FAIL: Multi-cost skill parsing mismatch\n";
                return 92;
            }
            std::string fmtCost = m_skillManager->FormatSkillCostText(*mcSpec);
            if (fmtCost.find(" + ") == std::string::npos) {
                std::cerr << "[SmokeTest] FAIL: Multi-cost FormatSkillCostText did not join multiple costs\n";
                return 92;
            }

            // Insufficient Energy must fail atomically without deducting MP or HP
            pMut.hp = pMut.maxHp;
            pMut.mp = 50.0f;
            pMut.energy = 5.0f;
            pMut.status.stunTimer = 0.0f;
            int hpBeforeFail = pMut.hp;
            float mpBeforeFail = pMut.mp;
            if (m_skillManager->TryCastSkillById(regId, true) || m_skillManager->IsCasting() ||
                pMut.hp != hpBeforeFail || std::fabs(pMut.mp - mpBeforeFail) > 0.1f) {
                std::cerr << "[SmokeTest] FAIL: Multi-cost atomic insufficient check leaked resource or started cast\n";
                return 92;
            }

            // Sufficient MP+Energy+HP enters 0.4s cast, then deducts all 3 resources simultaneously on completion
            pMut.hp = pMut.maxHp;
            pMut.mp = 60.0f;
            pMut.energy = 40.0f;
            int hpStart = pMut.hp;
            if (!m_skillManager->TryCastSkillById(regId, true) || !m_skillManager->IsCasting()) {
                std::cerr << "[SmokeTest] FAIL: Multi-cost skill failed to start cast\n";
                return 92;
            }
            for (int st = 0; st < 5; ++st) {
                m_skillManager->Update(0.1f);
            }
            if (m_skillManager->IsCasting() ||
                pMut.hp != hpStart - 10 ||
                pMut.mp > 41.0f ||
                pMut.energy > 26.0f ||
                pMut.status.shieldHp < 25) {
                std::cerr << "[SmokeTest] FAIL: Multi-cost skill did not deduct MP+Energy+HP simultaneously on cast completion\n";
                return 92;
            }
            std::cout << "[SmokeTest] Simultaneous Multi-Cost Skill (MP+Energy+HP+Cast atomic check & deduction) verified\n";
        }

        // Main Story 1 sequential chain & Chapter 3 Doryeok reward spec check
        const QuestSpec* ms1 = m_dataManager->GetQuestSpec("ms1_01_return_unheung");
        const QuestSpec* ms3 = m_dataManager->GetQuestSpec("ms1_03_doryeok_awakening");
        const QuestSpec* ms5 = m_dataManager->GetQuestSpec("ms1_05_jangbaek_sanctum");
        auto itDor = ms3 ? ms3->rewardBonusStats.find("doryeok") : std::unordered_map<std::string, float>::const_iterator{};
        if (!ms1 || !ms3 || !ms5 ||
            ms3->prereqQuestId != "ms1_02_hyesan_traces" ||
            ms5->prereqQuestId != "ms1_04_bocheon_ridge" ||
            itDor == ms3->rewardBonusStats.end() || itDor->second < 5.0f) {
            std::cerr << "[SmokeTest] FAIL: Main Story 1 sequential quest chain or Ch3 Doryeok reward mismatch\n";
            return 92;
        }
        std::cout << "[SmokeTest] Special Stat Doryeok (non-levelable, +MaxEnergy/+DosulPower), low regen, recovery skills & Main Story 1 verified\n";
    }

    // Test Guard Vision/Alert Relay, Branching Stealth, Real Joseon Poem Puzzle, Hybrid Escort & RL-Ready Boss BT
    {
        // 1. Pre-Curfew Peaceful Guard Disposition -> Story Quest Chain -> "경계령" Aggro Trigger -> Branching Stealth in map_hanyang
        StartNewGame("StealthTester");
        if (m_mapManager->GetCurrentMapId() != "map_hanyang") {
            std::cerr << "[SmokeTest] FAIL: StartNewGame did not land on map_hanyang\n";
            return 93;
        }
        // Verify Quest Log hides all unaccepted / future-region quests on fresh start
        if (m_uiManager->GetVisibleQuestLogCount(false) != 0 || m_uiManager->GetVisibleQuestLogCount(true) != 0) {
            std::cerr << "[SmokeTest] FAIL: Quest Log exposed unaccepted quests on fresh start\n";
            return 112;
        }
        // Verify default_aggressive disposition on fresh start (no curfew alert yet!):
        // Hanyang guards must be Passive (!IsAggressive), while eoduksini must be Aggressive!
        int passiveGuards = 0, aggressiveEoduksini = 0;
        for (const auto& mon : m_entityManager->GetMonsters()) {
            const MonsterSpec* msp = m_dataManager->GetMonsterSpec(mon.specId);
            if (!msp) continue;
            if (msp->aiRole == "guard" || msp->aiRole == "captain") {
                if (mon.IsAggressive() || msp->defaultAggressive) {
                    std::cerr << "[SmokeTest] FAIL: Hanyang guard '" << mon.specId << "' was wrongly aggressive before curfew alert\n";
                    return 114;
                }
                ++passiveGuards;
            } else if (mon.specId == "eoduksini") {
                if (!mon.IsAggressive() || !msp->defaultAggressive) {
                    std::cerr << "[SmokeTest] FAIL: Monster 'eoduksini' should be default_aggressive=true\n";
                    return 115;
                }
                ++aggressiveEoduksini;
            }
        }
        if (passiveGuards < 6 || aggressiveEoduksini < 1 || m_questManager->HasWorldFlag("hanyang_curfew_alert")) {
            std::cerr << "[SmokeTest] FAIL: Initial Hanyang peaceful guard count or curfew flag mismatch\n";
            return 116;
        }
        // Verify peacetime guard does NOT spot or alert even when player stands right in front of them
        {
            const auto& g0 = m_entityManager->GetMonsters()[0];
            m_entityManager->GetPlayerMutable().pos = Vector2{g0.pos.x - 16.0f, g0.pos.y};
            for (int step = 0; step < 10; ++step) UpdateFrame(1.0f / 60.0f);
            if (m_entityManager->GetAlertedGuardCount() != 0 || m_entityManager->WasCaptainAlerted()) {
                std::cerr << "[SmokeTest] FAIL: Passive peacetime guard wrongly triggered alert before curfew\n";
                return 117;
            }
            // Return player to safe Jongno start tile
            const auto& pSpecH = m_dataManager->GetPlayerSpec();
            m_entityManager->GetPlayerMutable().pos = m_mapManager->TileToWorldCenter(pSpecH.startTileX, pSpecH.startTileY);
        }
        // Verify Hanyang intro progression: only ms1_ch0a_hanyang_farewell is offered first (stealth locked behind curfew!)
        if (!m_questManager->NpcHasAvailableOffer("npc_hanyang_official") ||
            m_questManager->NpcHasAvailableOffer("npc_hanyang_scholar")) {
            std::cerr << "[SmokeTest] FAIL: Initial Hanyang NPC quest gating mismatch\n";
            return 118;
        }
        // Step 1-①: Complete farewell quest -> curfew still OFF, guards stay Passive
        if (!m_questManager->AcceptQuest("ms1_ch0a_hanyang_farewell")) return 119;
        m_questManager->NotifyNpcTalked("npc_hanyang_innkeeper");
        m_questManager->NotifyNpcTalked("npc_hanyang_scholar");
        if (!m_questManager->CompleteQuest("ms1_ch0a_hanyang_farewell") ||
            m_questManager->HasWorldFlag("hanyang_curfew_alert")) {
            std::cerr << "[SmokeTest] FAIL: Farewell quest completion failed or prematurely triggered curfew\n";
            return 119;
        }
        // Step 1-②: Complete red-ink letter quest -> MUST trigger "hanyang_curfew_alert" & shift all live guards to Aggressive!
        if (!m_questManager->AcceptQuest("ms1_ch0b_hanyang_curfew")) return 120;
        m_entityManager->InteractMapObjectById("hanyang_letter_clue");
        m_questManager->NotifyNpcTalked("npc_hanyang_official");
        if (!m_questManager->CompleteQuest("ms1_ch0b_hanyang_curfew") ||
            !m_questManager->HasWorldFlag("hanyang_curfew_alert")) {
            std::cerr << "[SmokeTest] FAIL: Completing ms1_ch0b_hanyang_curfew did not activate hanyang_curfew_alert\n";
            return 120;
        }
        for (const auto& mon : m_entityManager->GetMonsters()) {
            const MonsterSpec* msp = m_dataManager->GetMonsterSpec(mon.specId);
            if (msp && (msp->aiRole == "guard" || msp->aiRole == "captain") && !mon.IsAggressive()) {
                std::cerr << "[SmokeTest] FAIL: Live Hanyang guard did not shift to Aggressive after curfew alert\n";
                return 121;
            }
        }
        // Verify Save/Load persistence of world_flags ("hanyang_curfew_alert")
        {
            constexpr int kCurfewSlot = 95;
            m_saveManager->DeleteSave(kCurfewSlot);
            if (!m_saveManager->SaveGame(kCurfewSlot, true)) return 122;
            StartNewGame("CurfewResetTester");
            if (m_questManager->HasWorldFlag("hanyang_curfew_alert")) {
                m_saveManager->DeleteSave(kCurfewSlot);
                return 122;
            }
            if (!ContinueSavedGame(kCurfewSlot, true) || !m_questManager->HasWorldFlag("hanyang_curfew_alert") ||
                !m_entityManager->GetMonsters()[0].IsAggressive()) {
                m_saveManager->DeleteSave(kCurfewSlot);
                std::cerr << "[SmokeTest] FAIL: SaveManager failed to persist world_flags / aggressive guard state\n";
                return 122;
            }
            m_saveManager->DeleteSave(kCurfewSlot);
        }
        // Step 1-③: Accept ms1_ch1_hanyang_stealth & test Branch A (Undetected clear -> auto_complete + Pocheon Ch2 unlocked!)
        if (!m_questManager->AcceptQuest("ms1_ch1_hanyang_stealth")) {
            std::cerr << "[SmokeTest] FAIL: Could not accept ms1_ch1_hanyang_stealth\n";
            return 93;
        }
        if (m_uiManager->GetVisibleQuestLogCount(false) != 1 || m_uiManager->GetVisibleQuestLogCount(true) != 2) {
            std::cerr << "[SmokeTest] FAIL: Quest Log active/completed count mismatch (expected 1 active, 2 completed)\n";
            return 113;
        }
        // Verify turnin_npc_id routing independently (giver=npc_hanyang_scholar, turnin=npc_pocheon_monk)
        {
            const QuestSpec* qStealth = m_dataManager->GetQuestSpec("ms1_ch1_hanyang_stealth");
            if (!qStealth || !qStealth->autoComplete || qStealth->GetTurnInNpcId() != "npc_pocheon_monk") {
                std::cerr << "[SmokeTest] FAIL: ms1_ch1_hanyang_stealth auto_complete/turnin_npc_id metadata mismatch\n";
                return 155;
            }
            nlohmann::json savedQ = m_questManager->Serialize();
            nlohmann::json testReady = savedQ;
            testReady["ms1_ch1_hanyang_stealth"]["status"] = "ready";
            testReady["ms1_ch1_hanyang_stealth"]["counts"] = nlohmann::json::array({1});
            m_questManager->Deserialize(testReady);
            if (m_questManager->NpcHasReadyTurnIn("npc_hanyang_scholar") ||
                !m_questManager->NpcHasReadyTurnIn("npc_pocheon_monk") ||
                m_questManager->FindRelevantQuestForNpc("npc_pocheon_monk") != "ms1_ch1_hanyang_stealth") {
                std::cerr << "[SmokeTest] FAIL: Separate turnin_npc_id routing failed\n";
                return 156;
            }
            m_questManager->Deserialize(savedQ);
        }
        int goldBeforeEscape = m_economyManager->GetGold();
        m_entityManager->InteractMapObjectById("hanyang_east_gate");
        if (m_questManager->GetQuestStatus("ms1_ch1_hanyang_stealth") != QuestStatus::Completed ||
            m_economyManager->GetGold() <= goldBeforeEscape ||
            !m_questManager->NpcHasAvailableOffer("npc_pocheon_monk")) {
            std::cerr << "[SmokeTest] FAIL: Undetected stealth branch did not auto-complete & unlock Pocheon Ch2\n";
            return 94;
        }
        // Branch B: Spotted guard relays alert across chain -> Captain alerted -> must defeat Captain -> auto_complete!
        StartNewGame("StealthAlertTester");
        m_questManager->AcceptQuest("ms1_ch1_hanyang_stealth");
        m_entityManager->PropagateGuardAlert(0);
        if (!m_entityManager->WasCaptainAlerted() ||
            m_entityManager->GetAlertedGuardCount() < 3 ||
            !m_questManager->IsStealthAlertTriggered("hanyang_podu_spotted")) {
            std::cerr << "[SmokeTest] FAIL: Guard alert propagation to Podu Captain failed\n";
            return 95;
        }
        // Gate AND East Portal ([77, 25] -> map_pocheon) must BOTH be blocked once captain alerted!
        m_entityManager->InteractMapObjectById("hanyang_east_gate");
        if (m_questManager->GetQuestStatus("ms1_ch1_hanyang_stealth") != QuestStatus::Active) {
            std::cerr << "[SmokeTest] FAIL: Compromised stealth gate wrongly cleared without defeating Captain\n";
            return 96;
        }
        const WarpSpec* hanyangEastWarp = m_mapManager->FindWarpAtWorldPos(m_mapManager->TileToWorldCenter(77, 25));
        if (!hanyangEastWarp || !m_mapManager->IsWarpBlocked(*hanyangEastWarp)) {
            std::cerr << "[SmokeTest] FAIL: East portal was not sealed when Podu Captain was alerted\n";
            return 157;
        }
        m_entityManager->GetPlayerMutable().pos = m_mapManager->TileToWorldCenter(77, 25);
        m_entityManager->GetPlayerMutable().warpCooldownTimer = 0.0f;
        SnapCameraToPlayer();
        UpdateFrame(1.0f / 60.0f);
        RenderFrame();
        if (m_mapManager->GetCurrentMapId() != "map_hanyang") {
            std::cerr << "[SmokeTest] FAIL: Player slipped through sealed east portal before defeating Podu Captain\n";
            return 158;
        }
        // Defeating Podu Captain auto-completes stealth quest AND lifts the east portal seal!
        m_questManager->NotifyTargetKilled("hanyang_podu_captain");
        if (m_questManager->GetQuestStatus("ms1_ch1_hanyang_stealth") != QuestStatus::Completed) {
            std::cerr << "[SmokeTest] FAIL: Defeating alerted Podu Captain did not auto-complete stealth branch\n";
            return 97;
        }
        if (m_mapManager->IsWarpBlocked(*hanyangEastWarp)) {
            std::cerr << "[SmokeTest] FAIL: East portal remained sealed after defeating Podu Captain\n";
            return 159;
        }
        m_entityManager->GetPlayerMutable().pos = m_mapManager->TileToWorldCenter(77, 25);
        m_entityManager->GetPlayerMutable().warpCooldownTimer = 0.0f;
        UpdateFrame(1.0f / 60.0f);
        if (m_mapManager->GetCurrentMapId() != "map_pocheon") {
            std::cerr << "[SmokeTest] FAIL: Unsealed east portal failed to warp to map_pocheon after defeating Captain\n";
            return 160;
        }

        // 2. Real Joseon Sijo (이항복 〈철령 높은 봉에〉) 4-lantern deduction puzzle in map_cheollyeong
        ChangeMap("map_cheollyeong", 33, 18, false);
        m_questManager->AcceptQuest("ms1_ch4_cheollyeong_doryeok");
        m_entityManager->InteractMapObjectById("cheollyeong_lantern_2"); // wrong first -> resets
        m_entityManager->InteractMapObjectById("cheollyeong_lantern_1");
        m_entityManager->InteractMapObjectById("cheollyeong_lantern_2");
        m_entityManager->InteractMapObjectById("cheollyeong_lantern_3");
        m_entityManager->InteractMapObjectById("cheollyeong_lantern_4");
        const auto* ch4Prog = m_questManager->GetQuestProgress("ms1_ch4_cheollyeong_doryeok");
        if (!ch4Prog || ch4Prog->counts.empty() || ch4Prog->counts[0] < 1) {
            std::cerr << "[SmokeTest] FAIL: Cheollyeong real-poem 4-lantern puzzle failed\n";
            return 98;
        }

        // 3. Hybrid Follow + Fixed-Point Defend Escort in map_cheorwon (64x40)
        ChangeMap("map_cheorwon", 14, 20, false);
        m_questManager->AcceptQuest("ms1_ch3_cheorwon_escort");
        m_entityManager->InteractMapObjectById("cheorwon_escort_start");
        if (!m_entityManager->GetEscortState().active || m_entityManager->GetEscortState().defendingPoint) {
            std::cerr << "[SmokeTest] FAIL: Hybrid escort did not enter Phase 1 (follow)\n";
            return 99;
        }
        // Guide player step-by-step along Hantangang north highway (y=20) so ally follows smoothly into Phase 2 (defend point)
        const int escortWaypoints[][2] = {{19, 20}, {25, 20}, {32, 20}, {39, 20}, {45, 20}, {51, 20}};
        for (const auto& wp : escortWaypoints) {
            m_entityManager->GetPlayerMutable().pos = m_mapManager->TileToWorldCenter(wp[0], wp[1]);
            for (int step = 0; step < 80 && !m_entityManager->GetEscortState().defendingPoint; ++step) {
                m_entityManager->Update(0.05f);
            }
        }
        for (int step = 0; step < 120 && !m_entityManager->GetEscortState().defendingPoint; ++step) {
            m_entityManager->Update(0.05f);
        }
        if (!m_entityManager->GetEscortState().defendingPoint) {
            std::cerr << "[SmokeTest] FAIL: Hybrid escort did not transition to Phase 2 (defend point)\n";
            return 100;
        }
        for (int step = 0; step < 200 && m_entityManager->GetEscortState().active; ++step) {
            m_entityManager->Update(0.05f);
        }
        const auto* ch3Prog = m_questManager->GetQuestProgress("ms1_ch3_cheorwon_escort");
        if (!ch3Prog || ch3Prog->counts.size() < 2 || ch3Prog->counts[1] < 1) {
            std::cerr << "[SmokeTest] FAIL: Hybrid escort Phase 2 completion failed\n";
            return 101;
        }

        // 4. Atomic-Action Boss Behavior Tree & RL MDP Policy Hook in boss_room
        ChangeMap("boss_room", 12, 13, false);
        const BossSpec* alSpec = m_dataManager->GetBossSpec("dokkaebi_king");
        if (!alSpec || !alSpec->hasBehaviorTree) {
            std::cerr << "[SmokeTest] FAIL: dokkaebi_king missing data-driven behavior_tree\n";
            return 102;
        }
        BossObservation obs = m_entityManager->ComputeBossObservation();
        if (obs.features[0] <= 0.0f || obs.features[0] > 1.0f) {
            std::cerr << "[SmokeTest] FAIL: Boss RL MDP observation vector out of range\n";
            return 103;
        }
        // Drop HP below 50% -> BT must select EnrageRoar!
        m_entityManager->GetBoss().hp = m_entityManager->GetBoss().maxHp / 3;
        const BossBTNode* btNode = nullptr;
        BossActionId btAct = m_entityManager->StepBossPolicyDecision(*alSpec, btNode);
        if (btAct != BossActionId::EnrageRoar) {
            std::cerr << "[SmokeTest] FAIL: Boss BT did not pick EnrageRoar at low HP\n";
            return 104;
        }
        // Plug external RL Policy callback (Action Space = FireballRing)
        m_entityManager->SetBossRLPolicy([](const BossObservation&) { return BossActionId::FireballRing; });
        BossActionId rlAct = m_entityManager->StepBossPolicyDecision(*alSpec, btNode);
        bool execOk = m_entityManager->ExecuteBossAtomicAction(rlAct, *alSpec, nullptr, 1.0f / 60.0f);
        m_entityManager->ClearBossRLPolicy();
        if (rlAct != BossActionId::FireballRing || !execOk) {
            std::cerr << "[SmokeTest] FAIL: External RL Boss Policy callback or atomic action execution failed\n";
            return 105;
        }
        RenderFrame();
        std::cout << "[SmokeTest] Guard Vision/Alert Relay, Branching Stealth, Poem Puzzle, Hybrid Escort & RL-Ready Boss BT verified\n";
    }

    // Smoke Test: Korean Peninsula World Map Overlay (all field maps on peninsula + full-field zoom)
    {
        if (m_inputManager->GetPrimaryKey(InputAction::WorldMap) != KEY_M) {
            std::cerr << "[SmokeTest] FAIL: InputAction::WorldMap not bound to KEY_M\n";
            return 106;
        }
        int visibleWorldMaps = 0;
        for (const auto& mid : m_dataManager->GetMapOrder()) {
            const MapSpec* ms = m_dataManager->GetMapSpec(mid);
            if (ms && ms->worldMap.show) ++visibleWorldMaps;
        }
        if (visibleWorldMaps < 11) {
            std::cerr << "[SmokeTest] FAIL: Expected >= 11 overworld maps on Korean Peninsula, got " << visibleWorldMaps << "\n";
            return 107;
        }
        ChangeMap("town", 15, 10, false);
        m_uiManager->OpenWorldMap(false);
        RenderFrame(); // Peninsula overview with all field maps overlaid
        size_t bakedThumbs = m_uiManager->GetCachedWorldMapThumbCount();
        m_uiManager->OpenWorldMap(true);
        RenderFrame(); // Full-field terrain zoom mode
        m_uiManager->CloseWorldMap();
        if (bakedThumbs < 11) {
            std::cerr << "[SmokeTest] FAIL: World Map baked terrain thumbnail count too low: " << bakedThumbs << "\n";
            return 108;
        }
        std::cout << "[SmokeTest] Korean Peninsula World Map Overlay verified (" << visibleWorldMaps
                  << " overworld pins, " << bakedThumbs << " baked field terrain previews)\n";
    }

    // Smoke Test: Unified Map Object / Prop system (non-square sprite, base collision, Y-sorting, kind=="prop")
    {
        ChangeMap("map_pocheon", 24, 15, false);
        const MapSpec* pSpec = m_dataManager->GetMapSpec("map_pocheon");
        const MapInteractableSpec* cairnObj = nullptr;
        const MapInteractableSpec* propObj = nullptr;
        if (pSpec) {
            for (const auto& obj : pSpec->interactables) {
                if (obj.id == "pocheon_cairn_1") cairnObj = &obj;
                if (obj.id == "pocheon_prop_cairn_gate_n") propObj = &obj;
            }
        }
        if (!cairnObj || cairnObj->artId != 703 || cairnObj->litArtId != 704 || cairnObj->collisionRadius <= 0.0f || !cairnObj->ySort ||
            !propObj || propObj->kind != "prop" || propObj->artId != 703 || propObj->collisionRadius <= 0.0f) {
            std::cerr << "[SmokeTest] FAIL: Map object / prop specs missing expected sprite or collision fields\n";
            return 109;
        }
        // Base collision check: standing directly on prop base must be blocked, while behind/above top is clear
        Vector2 propBase = m_mapManager->TileToWorldCenter(propObj->tileX, propObj->tileY);
        Vector2 behindTop{propBase.x, propBase.y - (propObj->collisionRadius + m_entityManager->GetPlayer().radius + 6.0f)};
        if (!m_entityManager->IsBlockedByMapProps(propBase, m_entityManager->GetPlayer().radius) ||
            m_entityManager->IsBlockedByMapProps(behindTop, m_entityManager->GetPlayer().radius)) {
            std::cerr << "[SmokeTest] FAIL: Map prop base collision check failed\n";
            return 110;
        }
        // Pure decorative prop must not trigger interaction, while puzzle cairn must render & interact cleanly
        if (m_entityManager->InteractMapObjectById("pocheon_prop_cairn_gate_n")) {
            std::cerr << "[SmokeTest] FAIL: Pure decorative prop wrongly allowed interaction\n";
            return 111;
        }
        RenderFrame();
        std::cout << "[SmokeTest] Unified Map Object / Prop system (non-square sprite, base collision, Y-sort) verified\n";
    }

    // Smoke Test: Skill Mastery Tiers (1성~12성 대성/극성), Base Passive Growth, System Breakthrough Quest,
    // Mindscape RL-Ready Mirror-Self Gauntlet, Martial Geukseong Dosul-Ban, Dosul Geukseong Karma Gate & Save/Load
    {
        constexpr int kMasterySlot = 94;
        m_saveManager->DeleteSave(kMasterySlot);
        StartNewGame("MasteryTester");

        // 0. Generic quest completion string must NOT hardcode 운흥촌
        if (m_dataManager->GetText("hud.quest_turnin_hint").find("운흥촌") != std::string::npos) {
            std::cerr << "[SmokeTest] FAIL: hud.quest_turnin_hint still mentions region name\n";
            return 123;
        }

        // 1. Active cast raises own mastery faster than linked base passive (whirlwind_slash -> iron_sword_mind)
        if (!m_skillManager->TryCastSkillById("whirlwind_slash", true)) {
            std::cerr << "[SmokeTest] FAIL: Failed to cast whirlwind_slash for mastery test\n";
            return 124;
        }
        auto mAct = m_skillManager->GetSkillMastery("whirlwind_slash");
        auto mPas = m_skillManager->GetSkillMastery("iron_sword_mind");
        if (mAct.tier != 1 || mAct.masteryPct < 9.5f || mPas.masteryPct < 2.0f || mPas.masteryPct >= mAct.masteryPct) {
            std::cerr << "[SmokeTest] FAIL: Active/Base-Passive mastery growth rates mismatch\n";
            return 125;
        }

        // 2. Reaching 100% mastery must NOT auto-advance tier; must issue NPC-less system breakthrough quest
        m_skillManager->SetSkillMastery("whirlwind_slash", 1, 100.0f, 0);
        auto sysQs = m_skillManager->GetAvailableBreakthroughQuests();
        bool hasWhirlwindBt = false;
        for (const auto& sq : sysQs) {
            if (sq.skillId == "whirlwind_slash" && sq.fromTier == 1 && sq.toTier == 2) hasWhirlwindBt = true;
        }
        if (!hasWhirlwindBt || m_skillManager->GetSkillMastery("whirlwind_slash").tier != 1) {
            std::cerr << "[SmokeTest] FAIL: System breakthrough quest missing or auto-leveled without trial\n";
            return 126;
        }

        // 3. Enter Mindscape Trial -> Mirror-Self exact stat & skill mirroring + RL Policy Hook + Stage 1->2 Gauntlet
        int expectedHp = m_entityManager->GetPlayer().maxHp;
        int expectedAtk = m_entityManager->GetEffectivePlayerAtk();
        if (!m_entityManager->StartMindscapeTrial("whirlwind_slash") ||
            m_mapManager->GetCurrentMapId() != "map_mindscape") {
            std::cerr << "[SmokeTest] FAIL: Failed to enter map_mindscape breakthrough trial\n";
            return 127;
        }
        const auto& mir1 = m_entityManager->GetMirrorSelf();
        if (!mir1.active || !mir1.alive || mir1.maxHp != expectedHp || mir1.atk != expectedAtk ||
            mir1.equippedSkillIds.empty() || mir1.modelProfile.stage != 1) {
            std::cerr << "[SmokeTest] FAIL: Mirror-Self stat/skill mirroring mismatch\n";
            return 128;
        }
        // Plug external RL Policy callback on Mirror-Self and verify observation/execution
        m_entityManager->SetMirrorRLPolicy([](const MirrorSelfObservation&) { return MirrorSelfActionId::ChaseMelee; });
        MirrorSelfObservation mObs = m_entityManager->ComputeMirrorObservation();
        MirrorSelfActionId mActId = m_entityManager->StepMirrorPolicyDecision();
        bool mExecOk = m_entityManager->ExecuteMirrorAtomicAction(mActId, 1.0f / 60.0f);
        m_entityManager->ClearMirrorRLPolicy();
        if (mObs.features[0] <= 0.0f || mActId != MirrorSelfActionId::ChaseMelee || !mExecOk) {
            std::cerr << "[SmokeTest] FAIL: Mirror-Self RL observation/policy/action execution failed\n";
            return 129;
        }
        RenderFrame();

        // Defeat Stage 1 -> advance to Stage 2 (smarter RL profile) -> defeat Stage 2 -> finish breakthrough
        int ep1 = mir1.modelProfile.trainingEpisodes;
        int elo1 = mir1.modelProfile.eloRating;
        m_combatManager->ApplyDamageToMirrorSelf(m_entityManager->GetMirrorSelfMutable(), expectedHp * 5, m_entityManager->GetPlayer().pos, 0.0f);
        if (!m_entityManager->GetMindscapeTrial().awaitingNextDecision ||
            m_entityManager->GetMindscapeTrial().highestStageCleared != 1) {
            std::cerr << "[SmokeTest] FAIL: Stage 1 mirror defeat did not open next-stage decision\n";
            return 130;
        }
        RenderFrame();
        if (!m_entityManager->AdvanceMindscapeNextStage() ||
            m_entityManager->GetMirrorSelf().modelProfile.stage != 2 ||
            m_entityManager->GetMirrorSelf().modelProfile.trainingEpisodes <= ep1 ||
            m_entityManager->GetMirrorSelf().modelProfile.eloRating <= elo1) {
            std::cerr << "[SmokeTest] FAIL: Stage 2 RL profile escalation failed\n";
            return 131;
        }
        m_combatManager->ApplyDamageToMirrorSelf(m_entityManager->GetMirrorSelfMutable(), expectedHp * 5, m_entityManager->GetPlayer().pos, 0.0f);
        m_entityManager->FinishMindscapeTrial(true);
        auto mAfter = m_skillManager->GetSkillMastery("whirlwind_slash");
        if (mAfter.tier != 2 || mAfter.peakTrialStage != 2 || mAfter.masteryPct != 0.0f ||
            m_skillManager->GetSkillPerformanceMultiplier("whirlwind_slash") <= 1.13f ||
            m_mapManager->GetCurrentMapId() != "map_hanyang") {
            std::cerr << "[SmokeTest] FAIL: Breakthrough completion, peak stage bonus, or map return failed\n";
            return 132;
        }

        // 4. Martial Geukseong (12성 대성 -> 극성): Player Dosul BANNED, Mirror-Self CAN use Dosul!
        m_skillManager->SetSkillMastery("whirlwind_slash", 12, 100.0f, 2);
        if (!m_entityManager->StartMindscapeTrial("whirlwind_slash") ||
            !m_entityManager->IsPlayerDosulBanned() ||
            !m_entityManager->GetMirrorSelf().canUseDosul) {
            std::cerr << "[SmokeTest] FAIL: Martial Geukseong trial did not enforce Dosul ban on player / allow on mirror\n";
            return 133;
        }
        if (m_skillManager->TryCastSkillById("ember_bolt", true)) {
            std::cerr << "[SmokeTest] FAIL: Player wrongly cast Dosul skill during Martial Geukseong trial\n";
            return 134;
        }
        m_combatManager->ApplyDamageToMirrorSelf(m_entityManager->GetMirrorSelfMutable(), expectedHp * 5, m_entityManager->GetPlayer().pos, 0.0f);
        m_entityManager->FinishMindscapeTrial(true);
        if (m_skillManager->GetSkillMastery("whirlwind_slash").tier != 13) {
            std::cerr << "[SmokeTest] FAIL: Martial Geukseong tier 13 not reached\n";
            return 135;
        }

        // 5. Dosul Geukseong (12성 대성 -> 극성): Gated by goodKarma + evilKarma >= 100 via Moral Choice Sub-Quests
        m_skillManager->SetSkillMastery("ember_bolt", 12, 100.0f, 0);
        if (m_entityManager->StartMindscapeTrial("ember_bolt")) {
            std::cerr << "[SmokeTest] FAIL: Dosul Geukseong trial wrongly allowed with 0 Karma\n";
            return 136;
        }
        // Complete 3 Karma choice sub-quests: Choice 0 (+35 good), Choice 1 (+35 evil), Choice 0 (+35 good) => total 105 >= 100!
        m_questManager->AcceptQuest("sq_karma_hanyang_grain");
        m_questManager->NotifyNpcTalked("npc_hanyang_official");
        m_questManager->CompleteQuest("sq_karma_hanyang_grain", 0);
        m_questManager->AcceptQuest("sq_karma_pocheon_spirit");
        m_questManager->NotifyTargetKilled("geuseundae");
        m_questManager->CompleteQuest("sq_karma_pocheon_spirit", 1);
        m_questManager->AcceptQuest("sq_karma_cheorwon_cargo");
        m_questManager->NotifyTargetKilled("susalgwi");
        m_questManager->CompleteQuest("sq_karma_cheorwon_cargo", 0);
        if (m_entityManager->GetPlayer().goodKarma != 70 || m_entityManager->GetPlayer().evilKarma != 35) {
            std::cerr << "[SmokeTest] FAIL: Moral choice Karma accumulation mismatch\n";
            return 137;
        }
        if (!m_entityManager->StartMindscapeTrial("ember_bolt")) {
            std::cerr << "[SmokeTest] FAIL: Dosul Geukseong trial rejected despite sufficient Karma (105 >= 100)\n";
            return 138;
        }
        m_combatManager->ApplyDamageToMirrorSelf(m_entityManager->GetMirrorSelfMutable(), expectedHp * 5, m_entityManager->GetPlayer().pos, 0.0f);
        m_entityManager->FinishMindscapeTrial(true);
        if (m_skillManager->GetSkillMastery("ember_bolt").tier != 13) {
            std::cerr << "[SmokeTest] FAIL: Dosul Geukseong tier 13 not reached\n";
            return 139;
        }

        // 6. Save/Load round-trip for Karma & Skill Mastery Tiers
        if (!m_saveManager->SaveGame(kMasterySlot, true)) return 140;
        StartNewGame("FreshMasteryReset");
        if (!ContinueSavedGame(kMasterySlot, true) ||
            m_entityManager->GetPlayer().goodKarma != 70 ||
            m_entityManager->GetPlayer().evilKarma != 35 ||
            m_skillManager->GetSkillMastery("whirlwind_slash").tier != 13 ||
            m_skillManager->GetSkillMastery("ember_bolt").tier != 13) {
            m_saveManager->DeleteSave(kMasterySlot);
            std::cerr << "[SmokeTest] FAIL: SaveManager failed to restore Karma or Skill Mastery tiers\n";
            return 140;
        }
        m_saveManager->DeleteSave(kMasterySlot);
        std::cout << "[SmokeTest] Skill Mastery (1성~12성 대성/극성), Base Passive Linkage, Mindscape RL Mirror-Self Gauntlet & Karma System verified\n";
    }

    // Test Multi-Turn Dialogue Sequencer, Innkeeper Service+Dialogue Integration, Talk Gifts (rice_cake & talisman_disguise),
    // and Disguise (둔갑술) Object-Transform & Speed Inheritance
    {
        StartNewGame("DisguiseDialogueTester");
        const QuestSpec* qFarewell = m_dataManager->GetQuestSpec("ms1_ch0a_hanyang_farewell");
        const NpcSpec* npcYoon = m_dataManager->GetNpcSpec("npc_hanyang_official");
        const NpcSpec* npcInn = m_dataManager->GetNpcSpec("npc_hanyang_innkeeper");
        const NpcSpec* npcSch = m_dataManager->GetNpcSpec("npc_hanyang_scholar");
        if (!qFarewell || !npcYoon || !npcInn || !npcSch ||
            qFarewell->dialogueOfferTurns.size() < 3 ||
            qFarewell->objectives.size() < 2 ||
            qFarewell->objectives[0].talkTurns.size() < 3 ||
            qFarewell->objectives[1].talkTurns.size() < 3) {
            std::cerr << "[SmokeTest] FAIL: Multi-turn dialogue specs missing on ms1_ch0a_hanyang_farewell\n";
            return 141;
        }

        // 1. Yoon Seo-jin multi-turn offer dialogue: portrait switches 410 -> 101 and accepts quest on last turn
        m_uiManager->InteractWithNpc(*npcYoon);
        if (!m_uiManager->IsDialogueOpen() || m_uiManager->GetDialogueTurnCount() != qFarewell->dialogueOfferTurns.size() ||
            m_uiManager->GetCurrentDialoguePortraitArtId() != 410) {
            std::cerr << "[SmokeTest] FAIL: Yoon Seo-jin multi-turn offer dialogue failed to open\n";
            return 142;
        }
        RenderFrame();
        m_uiManager->AdvanceDialogueTurn();
        if (m_uiManager->GetDialogueTurnIndex() != 1 || m_uiManager->GetCurrentDialoguePortraitArtId() != 101) {
            std::cerr << "[SmokeTest] FAIL: Multi-turn dialogue did not advance turn or switch to player portrait\n";
            return 143;
        }
        while (m_uiManager->IsDialogueOpen()) {
            m_uiManager->AdvanceDialogueTurn();
        }
        if (m_questManager->GetQuestStatus("ms1_ch0a_hanyang_farewell") != QuestStatus::Active) {
            std::cerr << "[SmokeTest] FAIL: Completing multi-turn offer did not accept ms1_ch0a_hanyang_farewell\n";
            return 144;
        }

        // 2. Innkeeper opens Service UI first (allowing BOTH food service & quest dialogue!) without prematurely completing talk objective
        int riceBefore = m_economyManager->GetItemCount("rice_cake");
        m_uiManager->InteractWithNpc(*npcInn);
        if (!m_uiManager->IsServicePanelOpen() || m_uiManager->IsDialogueOpen()) {
            std::cerr << "[SmokeTest] FAIL: Innkeeper should open Service UI with dialogue button\n";
            return 145;
        }
        RenderFrame();
        std::string talkQid;
        size_t talkObjIdx = 99;
        if (!m_questManager->FindActiveTalkObjective(npcInn->id, talkQid, talkObjIdx) ||
            talkQid != "ms1_ch0a_hanyang_farewell" || talkObjIdx != 0) {
            std::cerr << "[SmokeTest] FAIL: Active talk objective for innkeeper missing or prematurely completed\n";
            return 146;
        }
        m_uiManager->OpenTalkObjectiveDialogue(*npcInn, talkQid, talkObjIdx, true);
        if (!m_uiManager->IsDialogueOpen() || m_uiManager->GetCurrentDialoguePortraitArtId() != 408) {
            std::cerr << "[SmokeTest] FAIL: Innkeeper talk objective dialogue failed to open\n";
            return 147;
        }
        RenderFrame();
        while (m_uiManager->IsDialogueOpen()) {
            m_uiManager->AdvanceDialogueTurn();
        }
        if (m_economyManager->GetItemCount("rice_cake") != riceBefore + 1 || !m_uiManager->IsServicePanelOpen()) {
            std::cerr << "[SmokeTest] FAIL: Innkeeper talk dialogue did not grant rice_cake or return to Service UI\n";
            return 148;
        }

        // 3. Old Bookstore Scholar multi-turn farewell dialogue grants consumable talisman_disguise
        int talismanBefore = m_economyManager->GetItemCount("talisman_disguise");
        m_uiManager->InteractWithNpc(*npcSch);
        if (!m_uiManager->IsDialogueOpen() || m_uiManager->GetCurrentDialoguePortraitArtId() != 409) {
            std::cerr << "[SmokeTest] FAIL: Scholar talk objective dialogue failed to open\n";
            return 149;
        }
        while (m_uiManager->IsDialogueOpen()) {
            m_uiManager->AdvanceDialogueTurn();
        }
        if (m_economyManager->GetItemCount("talisman_disguise") != talismanBefore + 1 ||
            m_questManager->GetQuestStatus("ms1_ch0a_hanyang_farewell") != QuestStatus::ReadyToTurnIn) {
            std::cerr << "[SmokeTest] FAIL: Scholar talk dialogue did not grant talisman_disguise or mark quest ReadyToTurnIn\n";
            return 150;
        }

        // 4. Consumable talisman_disguise casts locked Dosul skill dosul_disguise (stationary target -> fallback slow speed 62)
        if (m_skillManager->IsSkillUnlocked("dosul_disguise")) {
            std::cerr << "[SmokeTest] FAIL: dosul_disguise should remain locked at level 1 until future learn content\n";
            return 151;
        }
        // Position player right next to stationary prop/NPC (scholar at tile 10,18)
        m_entityManager->GetPlayerMutable().pos = m_mapManager->TileToWorldCenter(10, 18);
        if (!m_economyManager->UseOrEquipItem("talisman_disguise") ||
            m_economyManager->GetItemCount("talisman_disguise") != talismanBefore ||
            !m_entityManager->IsPlayerDisguised() ||
            std::fabs(m_entityManager->GetPlayer().disguise.moveSpeed - 62.0f) > 0.5f) {
            std::cerr << "[SmokeTest] FAIL: Consumable talisman_disguise failed to trigger stationary disguise (speed 62)\n";
            return 152;
        }
        RenderFrame();

        // 5. Disguising near a moving monster (hanyang_guard, moveSpeed=68) inherits the monster's exact moveSpeed!
        const auto& monsters = m_entityManager->GetMonsters();
        bool foundGuard = false;
        for (const auto& mon : monsters) {
            if (mon.alive && mon.specId == "hanyang_guard") {
                m_entityManager->GetPlayerMutable().pos = Vector2{mon.pos.x + 8.0f, mon.pos.y};
                foundGuard = true;
                break;
            }
        }
        const MonsterSpec* gSpec = m_dataManager->GetMonsterSpec("hanyang_guard");
        if (!foundGuard || !gSpec || !m_entityManager->ActivatePlayerDisguise(18.0f, 240.0f, 62.0f) ||
            m_entityManager->GetPlayer().disguise.sourceKind != "monster" ||
            std::fabs(m_entityManager->GetPlayer().disguise.moveSpeed - gSpec->moveSpeed) > 0.5f) {
            std::cerr << "[SmokeTest] FAIL: Monster disguise did not inherit target monster moveSpeed\n";
            return 153;
        }
        RenderFrame();
        m_entityManager->CancelPlayerDisguise(false);
        if (m_entityManager->IsPlayerDisguised()) {
            std::cerr << "[SmokeTest] FAIL: CancelPlayerDisguise did not clear active disguise\n";
            return 154;
        }
        std::cout << "[SmokeTest] Multi-turn dialogue sequencer, Innkeeper Service+Dialogue UI, Talk gifts (rice_cake & talisman_disguise), and Disguise speed inheritance verified\n";
    }

    // Test Interactive NPC Dialogue Response Choices & Topic Hub (Innkeeper Sub-Quest sq_karma_hanyang_grain -> Yoon Seo-jin)
    {
        StartNewGame("DialogueChoiceTester");
        const NpcSpec* npcYoon = m_dataManager->GetNpcSpec("npc_hanyang_official");
        const QuestSpec* qGrain = m_dataManager->GetQuestSpec("sq_karma_hanyang_grain");
        if (!npcYoon || !qGrain || qGrain->objectives.empty() ||
            qGrain->objectives[0].talkPrompt.empty() ||
            qGrain->objectives[0].talkTurns.size() < 2 ||
            qGrain->objectives[0].talkTurns[1].choices.size() < 3) {
            std::cerr << "[SmokeTest] FAIL: sq_karma_hanyang_grain talk_prompt or reply choices missing\n";
            return 161;
        }
        if (!m_questManager->AcceptQuest("sq_karma_hanyang_grain")) {
            std::cerr << "[SmokeTest] FAIL: Could not accept sq_karma_hanyang_grain\n";
            return 162;
        }
        // Talking to Yoon Seo-jin opens Topic Choice Hub with grain inquiry + Yoon's own quest + farewell
        m_uiManager->InteractWithNpc(*npcYoon);
        if (!m_uiManager->IsDialogueOpen() || !m_uiManager->IsDialogueWaitingForChoice() ||
            m_uiManager->GetDialogueChoiceCount() < 3) {
            std::cerr << "[SmokeTest] FAIL: Yoon Seo-jin did not open NPC topic choice hub for sq_karma_hanyang_grain\n";
            return 163;
        }
        RenderFrame();
        // AdvanceDialogueTurn must NOT bypass an active choice prompt
        size_t beforeCount = m_uiManager->GetDialogueChoiceCount();
        m_uiManager->AdvanceDialogueTurn();
        if (!m_uiManager->IsDialogueWaitingForChoice() || m_uiManager->GetDialogueChoiceCount() != beforeCount) {
            std::cerr << "[SmokeTest] FAIL: AdvanceDialogueTurn wrongly bypassed dialogue choice prompt\n";
            return 164;
        }
        // Select choice 0 (Ask about Jongno alley military grain)
        if (!m_uiManager->SelectDialogueChoice(0) || m_uiManager->IsDialogueWaitingForChoice() ||
            m_uiManager->GetDialogueTurnCount() != 2) {
            std::cerr << "[SmokeTest] FAIL: Selecting grain inquiry topic did not launch talk_turns\n";
            return 165;
        }
        // Advance Turn 0 (Yi-do asks) -> Turn 1 (Yoon answers & offers 3 reply choices)
        m_uiManager->AdvanceDialogueTurn();
        if (!m_uiManager->IsDialogueWaitingForChoice() || m_uiManager->GetDialogueChoiceCount() != 3) {
            std::cerr << "[SmokeTest] FAIL: Turn 1 did not present 3 interactive player reply choices\n";
            return 166;
        }
        RenderFrame();
        // Pick reply choice 0 -> splices 2 follow-up reply_turns (total turns = 4) and advances to turn 2
        if (!m_uiManager->SelectDialogueChoice(0) || m_uiManager->IsDialogueWaitingForChoice() ||
            m_uiManager->GetDialogueTurnCount() != 4 || m_uiManager->GetDialogueTurnIndex() != 2) {
            std::cerr << "[SmokeTest] FAIL: Selecting reply choice 0 did not splice reply_turns cleanly\n";
            return 167;
        }
        while (m_uiManager->IsDialogueOpen()) {
            m_uiManager->AdvanceDialogueTurn();
        }
        if (m_questManager->GetQuestStatus("sq_karma_hanyang_grain") != QuestStatus::ReadyToTurnIn ||
            m_questManager->GetQuestStatus("ms1_ch0a_hanyang_farewell") != QuestStatus::NotStarted) {
            std::cerr << "[SmokeTest] FAIL: Grain inquiry did not mark sq_karma_hanyang_grain ReadyToTurnIn cleanly\n";
            return 168;
        }
        std::cout << "[SmokeTest] Interactive NPC dialogue topic hub & branching reply choices (sq_karma_hanyang_grain -> Yoon Seo-jin) verified\n";
    }

    // Test Named Monster Persistent Defeat State & Retroactive Quest Auto-Clear on Accept (hanyang_podu_captain)
    {
        constexpr int kNamedSlot = 93;
        m_saveManager->DeleteSave(kNamedSlot);
        StartNewGame("NamedKillTester");

        // 1. Kill named enemy (hanyang_podu_captain) BEFORE accepting ms1_ch1_hanyang_stealth
        auto& monsters = m_entityManager->GetMonsters();
        bool killedCaptain = false;
        for (auto& mon : monsters) {
            if (mon.alive && mon.specId == "hanyang_podu_captain") {
                m_combatManager->ApplyDamageToMonster(mon, 9999, m_entityManager->GetPlayer().pos, 0.0f);
                killedCaptain = !mon.alive;
                break;
            }
        }
        if (!killedCaptain || !m_entityManager->IsNamedMonsterDefeated("hanyang_podu_captain")) {
            std::cerr << "[SmokeTest] FAIL: Defeating named hanyang_podu_captain did not record persistent defeat\n";
            return 169;
        }

        // 2. Map transition & Save/Load MUST preserve defeated named enemy (never respawns!)
        ChangeMap("map_pocheon", 4, 20, false);
        ChangeMap("map_hanyang", 12, 27, false);
        for (const auto& mon : m_entityManager->GetMonsters()) {
            if (mon.specId == "hanyang_podu_captain") {
                std::cerr << "[SmokeTest] FAIL: Defeated named hanyang_podu_captain respawned on map re-entry\n";
                return 170;
            }
        }
        if (!m_saveManager->SaveGame(kNamedSlot, true)) return 171;
        StartNewGame("NamedResetTester");
        if (m_entityManager->IsNamedMonsterDefeated("hanyang_podu_captain")) return 171;
        if (!ContinueSavedGame(kNamedSlot, true) ||
            !m_entityManager->IsNamedMonsterDefeated("hanyang_podu_captain")) {
            m_saveManager->DeleteSave(kNamedSlot);
            std::cerr << "[SmokeTest] FAIL: SaveManager failed to restore defeated_named_monsters\n";
            return 172;
        }
        for (const auto& mon : m_entityManager->GetMonsters()) {
            if (mon.specId == "hanyang_podu_captain") {
                m_saveManager->DeleteSave(kNamedSlot);
                std::cerr << "[SmokeTest] FAIL: Defeated named hanyang_podu_captain respawned after Save/Load\n";
                return 173;
            }
        }
        m_saveManager->DeleteSave(kNamedSlot);

        // 3. Accepting ms1_ch1_hanyang_stealth AFTER captain is already dead MUST retroactively auto-complete immediately!
        int goldBefore = m_economyManager->GetGold();
        if (!m_questManager->AcceptQuest("ms1_ch1_hanyang_stealth") ||
            m_questManager->GetQuestStatus("ms1_ch1_hanyang_stealth") != QuestStatus::Completed ||
            m_economyManager->GetGold() <= goldBefore ||
            !m_questManager->NpcHasAvailableOffer("npc_pocheon_monk")) {
            std::cerr << "[SmokeTest] FAIL: Accepting ms1_ch1_hanyang_stealth did not retroactively clear from defeated named captain\n";
            return 174;
        }
        std::cout << "[SmokeTest] Named monster persistent defeat (Save/Load + no respawn) & retroactive quest clear on accept verified\n";
    }

    // Test Expanded RL Observations (30d Mirror / 24d Boss) & Pure C++ MLP Inference Engine (RLPolicyModel)
    {
        // 1. In-memory JSON MLP inference & strict action-masking verification
        RLPolicyModel unitModel;
        nlohmann::json mockJson = {
            {"format", "jangbaek_mlp_v1"},
            {"model_id", "unit_test_mlp"},
            {"arena", "mindscape"},
            {"obs_dim", 4},
            {"action_dim", 3},
            {"activation", "tanh"},
            {"layers", {
                {{"weight", {{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}}}, {"bias", {0.0f, 0.0f}}},
                {{"weight", {{2.0f, 0.0f}, {0.5f, 1.0f}, {-1.0f, 0.0f}}}, {"bias", {0.0f, 0.1f, -0.5f}}}
            }}
        };
        if (!unitModel.LoadFromJson(mockJson) || !unitModel.IsLoaded() ||
            unitModel.ObsDim() != 4 || unitModel.ActionDim() != 3) {
            std::cerr << "[SmokeTest] FAIL: RLPolicyModel failed to load valid JSON weights\n";
            return 175;
        }
        float mockObs[4] = {1.0f, 0.2f, 0.0f, 0.0f};
        bool maskAll[3] = {true, true, true};
        bool maskNo0[3] = {false, true, true};
        int bestUnmasked = unitModel.SelectAction(mockObs, 4, maskAll, 3, 0.0f);
        int bestMasked = unitModel.SelectAction(mockObs, 4, maskNo0, 3, 0.0f);
        if (bestUnmasked != 0 || bestMasked != 1) {
            std::cerr << "[SmokeTest] FAIL: RLPolicyModel action masking mismatch (got "
                      << bestUnmasked << ", " << bestMasked << ")\n";
            return 176;
        }

        // 2. Verify expanded 30d Mirror-Self & 24d Boss observations stay strictly within [-1, 1]
        m_entityManager->ResetMindscapeRLArena(1, 5, {"whirlwind_slash", "ember_bolt", "aegis_heal"}, false);
        MirrorSelfObservation mo = m_entityManager->ComputeMirrorObservation();
        for (float v : mo.features) {
            if (!std::isfinite(v) || v < -1.001f || v > 1.001f) {
                std::cerr << "[SmokeTest] FAIL: Expanded 30d MirrorSelfObservation out of [-1, 1]\n";
                return 177;
            }
        }
        // Check wall clearance features [26..29] are active and non-zero in open mindscape arena
        if (mo.features[26] <= 0.0f && mo.features[27] <= 0.0f && mo.features[28] <= 0.0f && mo.features[29] <= 0.0f) {
            std::cerr << "[SmokeTest] FAIL: MirrorSelfObservation wall clearance raycasts all zero\n";
            return 178;
        }
        m_entityManager->ResetBossRLArena(8, {"whirlwind_slash", "ember_bolt", "aegis_heal"});
        BossObservation bo = m_entityManager->ComputeBossObservation();
        for (float v : bo.features) {
            if (!std::isfinite(v) || v < -1.001f || v > 1.001f) {
                std::cerr << "[SmokeTest] FAIL: Expanded 24d BossObservation out of [-1, 1]\n";
                return 179;
            }
        }
        // If trained models are present in data/rl_models/, verify live masked C++ inference
        if (m_entityManager->HasLoadedMirrorPolicyModel()) {
            m_entityManager->ResetMindscapeRLArena(1, 5, {"whirlwind_slash", "ember_bolt", "aegis_heal"}, false);
            auto mm = m_entityManager->ComputeMirrorActionMask();
            MirrorSelfActionId ma = m_entityManager->StepMirrorPolicyDecision();
            if (!mm[static_cast<size_t>(ma)]) {
                std::cerr << "[SmokeTest] FAIL: Trained Mirror RLPolicyModel selected a masked-out invalid action\n";
                return 180;
            }
        }
        if (m_entityManager->HasLoadedBossPolicyModel("dokkaebi_king")) {
            m_entityManager->ResetBossRLArena(8, {"whirlwind_slash", "ember_bolt", "aegis_heal"});
            const BossSpec* dkSpec = m_dataManager->GetBossSpec("dokkaebi_king");
            auto bm = m_entityManager->ComputeBossActionMask();
            const BossBTNode* btOut = nullptr;
            BossActionId ba = m_entityManager->StepBossPolicyDecision(*dkSpec, btOut);
            if (!bm[static_cast<size_t>(ba)]) {
                std::cerr << "[SmokeTest] FAIL: Trained Boss RLPolicyModel selected a masked-out invalid action\n";
                return 181;
            }
        }
        m_entityManager->SetExternalRLStepControl(false, false);
        std::cout << "[SmokeTest] Expanded RL observations (30d/24d) & Pure C++ MLP inference (mirror="
                  << (m_entityManager->HasLoadedMirrorPolicyModel() ? "loaded" : "fallback")
                  << ", boss=" << (m_entityManager->HasLoadedBossPolicyModel("dokkaebi_king") ? "loaded" : "fallback")
                  << ") verified\n";
    }

    // Test Expanded Max Level (30), Monster Archetypes / Regional Expected Levels & F11 Dev Hot-Reload
    {
        if (m_dataManager->GetPlayerSpec().maxLevel < 30) {
            std::cerr << "[SmokeTest] FAIL: Player max_level should be >= 30\n";
            return 182;
        }
        const MonsterSpec* agileMon = m_dataManager->GetMonsterSpec("jangsanbeom");
        const MonsterSpec* tankMon = m_dataManager->GetMonsterSpec("bulgasari");
        const MapSpec* hyesanMap = m_dataManager->GetMapSpec("map_hyesan");
        if (!agileMon || agileMon->archetype != "agile" || agileMon->evasionPct < 10.0f ||
            !tankMon || tankMon->archetype != "tank" || tankMon->def < 15 ||
            !hyesanMap || hyesanMap->expectedLevel < 15) {
            std::cerr << "[SmokeTest] FAIL: Monster archetypes or regional expected_level missing\n";
            return 183;
        }
        if (!HotReloadBalanceData()) {
            std::cerr << "[SmokeTest] FAIL: Developer Mode F11 HotReloadBalanceData failed\n";
            return 184;
        }
        std::cout << "[SmokeTest] Max Level 30, Monster Archetypes (agile/tank/bruiser/mystic), Regional Levels & Dev Hot-Reload verified\n";
    }

    // Test Data-Driven Dynamic Zero-Delay BGM Routing (Curfew -> Guard Chase -> Captain Alert -> Village)
    {
        if (m_dataManager->GetAudioTrackCount() < 3 || m_dataManager->GetAudioRoutingRuleCount() < 5 ||
            m_audioManager->GetMissingAudioFileCount() > 0) {
            std::cerr << "[SmokeTest] FAIL: Audio manifest missing tracks/rules or missing files ("
                      << m_audioManager->GetMissingAudioFileCount() << " missing)\n";
            return 185;
        }
        // Reset cleanly to map_hanyang before curfew
        StartNewGame("SmokeBgm");
        if (m_audioManager->GetActiveRuleId() != "hanyang_peaceful" ||
            m_audioManager->GetActiveTrackId() != "bgm_pyongyang_mist") {
            std::cerr << "[SmokeTest] FAIL: Expected hanyang_peaceful (bgm_pyongyang_mist) before curfew, got rule="
                      << m_audioManager->GetActiveRuleId() << " track=" << m_audioManager->GetActiveTrackId() << "\n";
            return 186;
        }
        // Trigger curfew alert (hanyang_curfew_alert) -> must immediately switch to hanyang_curfew_stealth (bgm_pyongyang_night)
        m_questManager->SetWorldFlag("hanyang_curfew_alert");
        if (m_audioManager->GetActiveRuleId() != "hanyang_curfew_stealth" ||
            m_audioManager->GetActiveTrackId() != "bgm_pyongyang_night") {
            std::cerr << "[SmokeTest] FAIL: Expected hanyang_curfew_stealth (bgm_pyongyang_night) on curfew, got rule="
                      << m_audioManager->GetActiveRuleId() << " track=" << m_audioManager->GetActiveTrackId() << "\n";
            return 187;
        }
        // Simulate non-captain guard spotting player (without reaching captain yet) -> hanyang_guard_chase
        auto& mons = m_entityManager->GetMonsters();
        size_t guardIdx = mons.size();
        size_t captainIdx = mons.size();
        for (size_t i = 0; i < mons.size(); ++i) {
            if (!mons[i].alive) continue;
            if (mons[i].specId == "hanyang_guard" && guardIdx == mons.size()) guardIdx = i;
            if (mons[i].specId == "hanyang_podu_captain" && captainIdx == mons.size()) captainIdx = i;
        }
        if (guardIdx == mons.size() || captainIdx == mons.size()) {
            std::cerr << "[SmokeTest] FAIL: Hanyang guard or podu captain not found for BGM alert test\n";
            return 188;
        }
        mons[guardIdx].alertState = GuardAlertState::Alerted;
        m_audioManager->SyncBgmImmediate();
        if (m_audioManager->GetActiveRuleId() != "hanyang_guard_chase") {
            std::cerr << "[SmokeTest] FAIL: Expected hanyang_guard_chase when guard spots player, got rule="
                      << m_audioManager->GetActiveRuleId() << "\n";
            return 189;
        }
        // Propagate alert to Podu Captain (hanyang_podu_captain) -> must immediately switch to hanyang_captain_alert
        m_entityManager->PropagateGuardAlert(captainIdx);
        if (m_audioManager->GetActiveRuleId() != "hanyang_captain_alert") {
            std::cerr << "[SmokeTest] FAIL: Expected hanyang_captain_alert when alert reaches captain, got rule="
                      << m_audioManager->GetActiveRuleId() << "\n";
            return 190;
        }
        // Verify Village & Indoor maps route to village_default (bgm_sunny_village)
        for (const char* vMap : {"town", "interior_inn", "interior_elder"}) {
            ChangeMap(vMap, 8, 8, false);
            if (m_audioManager->GetActiveRuleId() != "village_default" ||
                m_audioManager->GetActiveTrackId() != "bgm_sunny_village") {
                std::cerr << "[SmokeTest] FAIL: Expected village_default (bgm_sunny_village) on " << vMap
                          << ", got rule=" << m_audioManager->GetActiveRuleId()
                          << " track=" << m_audioManager->GetActiveTrackId() << "\n";
                return 191;
            }
        }
        std::cout << "[SmokeTest] Dynamic Zero-Delay BGM Routing (peaceful -> curfew -> guard chase -> captain alert -> village) verified\n";
    }

    // Test New-Journey Automatic Save Slot Allocation (never clobbers occupied slots) + Ground Loot Auto/Manual Modes
    {
        // 1. Isolated slot allocation test using slots 91..93
        m_saveManager->DeleteSave(91);
        m_saveManager->DeleteSave(92);
        if (!m_saveManager->SaveGame(91, true)) {
            std::cerr << "[SmokeTest] FAIL: Could not create isolated test save slot 91\n";
            return 192;
        }
        int nextEmpty = m_saveManager->FindNextEmptySlot(91, 95);
        if (nextEmpty != 92) {
            std::cerr << "[SmokeTest] FAIL: Expected FindNextEmptySlot(91,95)==92, got " << nextEmpty << "\n";
            m_saveManager->DeleteSave(91);
            return 193;
        }
        m_saveManager->DeleteSave(91);
        m_saveManager->DeleteSave(92);

        // 2. Ground loot drop + Auto-Loot vs Manual-Loot verification
        const bool prevAutoLoot = m_inputManager->IsAutoLootEnabled();
        m_entityManager->ClearLootDrops();
        int beforePotions = m_economyManager->GetItemCount("potion_hp");
        Vector2 pPos = m_entityManager->GetPlayer().pos;

        // Manual-Loot mode: item stays on ground until explicit pickup
        m_inputManager->SetAutoLootEnabled(false, false);
        m_entityManager->SpawnLootDrop("potion_hp", 2, pPos, 0.0f);
        m_entityManager->Update(0.05f);
        if (m_entityManager->GetLootDrops().size() != 1 ||
            m_economyManager->GetItemCount("potion_hp") != beforePotions) {
            std::cerr << "[SmokeTest] FAIL: Manual-loot mode should keep ground loot until pickup key\n";
            m_inputManager->SetAutoLootEnabled(prevAutoLoot, false);
            return 194;
        }
        if (!m_entityManager->TryPickupNearestLoot(80.0f) ||
            !m_entityManager->GetLootDrops().empty() ||
            m_economyManager->GetItemCount("potion_hp") != beforePotions + 2) {
            std::cerr << "[SmokeTest] FAIL: Manual-loot TryPickupNearestLoot failed\n";
            m_inputManager->SetAutoLootEnabled(prevAutoLoot, false);
            return 195;
        }

        // Auto-Loot mode: item automatically collected on proximity update
        m_inputManager->SetAutoLootEnabled(true, false);
        m_entityManager->SpawnLootDrop("potion_hp", 1, pPos, 0.0f);
        m_entityManager->Update(0.05f);
        if (!m_entityManager->GetLootDrops().empty() ||
            m_economyManager->GetItemCount("potion_hp") != beforePotions + 3) {
            std::cerr << "[SmokeTest] FAIL: Auto-loot mode did not automatically collect nearby ground drop\n";
            m_inputManager->SetAutoLootEnabled(prevAutoLoot, false);
            return 196;
        }
        m_inputManager->SetAutoLootEnabled(prevAutoLoot, false);
        std::cout << "[SmokeTest] New-Journey Slot Allocation & Ground Loot System (Auto/Manual Looting) verified\n";
    }

    std::cout << "[SmokeTest] PASS: All JSON specs (" << m_dataManager->GetStringCount() << " strings, "
              << m_dataManager->GetItemCount() << " items, "
              << m_dataManager->GetMonsterCount() << " monsters, " << m_dataManager->GetBossCount() << " boss, "
              << m_dataManager->GetQuestCount() << " quests, " << m_dataManager->GetMapCount() << " maps), "
              << m_resourceManager->GetLoadedTextureCount() << " mapped PNG textures, 3 tilemaps, "
              << "8-direction system, economy, quest, and combat verified!\n";
    return 0;
}

int GameManager::Run(bool smokeTest) {
    m_smokeTest = smokeTest;
    SetTraceLogLevel(LOG_WARNING);
    if (smokeTest) {
        SetConfigFlags(FLAG_WINDOW_HIDDEN);
    }
    InitWindow(m_screenWidth, m_screenHeight, "Loading...");
    SetTargetFPS(60);
    SetExitKey(KEY_NULL); // ESC closes UI panels instead of terminating immediately

    ResolveProjectBasePath();
    std::cout << "[GameManager] Base Path: " << m_basePath << "\n";

    if (!InitializeAllManagers()) {
        ShutdownAllManagers();
        CloseWindow();
        return 1;
    }
    SetWindowTitle(m_dataManager->GetText("window.title").c_str());

    m_shouldQuit = false;
    int exitCode = 0;
    if (smokeTest) {
        exitCode = RunSmokeTestVerification();
    } else {
        while (!m_shouldQuit) {
            if (WindowShouldClose()) {
                RequestExitDialog();
            }
            float dt = std::min(GetFrameTime(), 0.05f);
            UpdateFrame(dt);
            RenderFrame();
        }
    }

    ShutdownAllManagers();
    CloseWindow();
    return exitCode;
}

void GameManager::StepHeadlessSimulation(float dt) {
    m_mapManager->Update(dt);
    m_entityManager->Update(dt);
    m_combatManager->Update(dt);
    m_skillManager->Update(dt);
}

int GameManager::RunHeadlessRLEnv() {
    using json = nlohmann::json;

    m_headless = true;
    SetTraceLogLevel(LOG_NONE);

    ResolveProjectBasePath();
    std::cerr << "[RL-Env] Headless Base Path: " << m_basePath << "\n";

    if (!InitializeAllManagers()) {
        ShutdownAllManagers();
        return 1;
    }

    m_saveManager->SetAutoSaveEnabled(false);
    m_entityManager->SetHeadlessPlayerControlled(true);
    m_screen = GameScreen::Playing;

    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    std::string arena = "mindscape";
    std::string playerMode = "heuristic";
    std::string rewardProfile = "ingame_fun";
    bool traceMode = false;
    float simDt = 1.0f / 30.0f;
    int frameSkip = 4;
    int maxSteps = 450;
    int currentStep = 0;
    int consecutiveIdleRepos = 0;
    int stepsSinceDealtDamage = 0;
    bool episodeActive = false;
    std::unordered_map<std::string, RLPolicyModel> inferModelCache;

    auto sendJson = [](const json& resp) {
        std::cout << resp.dump() << '\n' << std::flush;
    };

    auto buildStatePayload = [&](bool includeStepFields, float reward, bool terminated, bool truncated, const std::string& winner) -> json {
        json obsArr = json::array();
        json maskArr = json::array();
        const auto& p = m_entityManager->GetPlayer();
        int selfHp = 0;
        int selfMaxHp = 1;
        float dist = 0.0f;

        if (arena == "boss") {
            BossObservation bo = m_entityManager->ComputeBossObservation();
            for (float v : bo.features) obsArr.push_back(v);
            auto bm = m_entityManager->ComputeBossActionMask();
            for (bool b : bm) maskArr.push_back(b);
            const auto& boss = m_entityManager->GetBoss();
            selfHp = boss.hp;
            selfMaxHp = std::max(1, boss.maxHp);
            float dx = p.pos.x - boss.pos.x;
            float dy = p.pos.y - boss.pos.y;
            dist = std::sqrt(dx * dx + dy * dy);
        } else {
            MirrorSelfObservation mo = m_entityManager->ComputeMirrorObservation();
            for (float v : mo.features) obsArr.push_back(v);
            auto mm = m_entityManager->ComputeMirrorActionMask();
            for (bool b : mm) maskArr.push_back(b);
            const auto& ms = m_entityManager->GetMirrorSelf();
            selfHp = ms.hp;
            selfMaxHp = std::max(1, ms.maxHp);
            float dx = p.pos.x - ms.pos.x;
            float dy = p.pos.y - ms.pos.y;
            dist = std::sqrt(dx * dx + dy * dy);
        }

        MirrorSelfObservation pObs = m_entityManager->ComputePlayerObservation();
        json pObsArr = json::array();
        for (float v : pObs.features) pObsArr.push_back(v);
        auto pMask = m_entityManager->ComputePlayerActionMask();
        json pMaskArr = json::array();
        for (bool b : pMask) pMaskArr.push_back(b);

        json out = {
            {"ok", true},
            {"obs", obsArr},
            {"action_mask", maskArr},
            {"player_obs", pObsArr},
            {"player_action_mask", pMaskArr},
            {"info", {
                {"arena", arena},
                {"step", currentStep},
                {"self_hp", selfHp},
                {"self_max_hp", selfMaxHp},
                {"player_hp", p.hp},
                {"player_max_hp", std::max(1, p.maxHp)},
                {"dist", dist},
                {"winner", winner}
            }}
        };
        if (includeStepFields) {
            out["reward"] = reward;
            out["terminated"] = terminated;
            out["truncated"] = truncated;
        }
        return out;
    };

    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) continue;
        json req;
        try {
            req = json::parse(line);
        } catch (const std::exception& e) {
            sendJson({{"ok", false}, {"error", std::string("invalid_json: ") + e.what()}});
            continue;
        }

        std::string cmd = req.value("cmd", "");
        if (cmd == "ping") {
            sendJson({
                {"ok", true},
                {"protocol", "jangbaek_rl_v1"},
                {"arenas", {"mindscape", "boss"}},
                {"mirror_obs_dim", MirrorSelfObservation::kDim},
                {"mirror_action_dim", static_cast<int>(MirrorSelfActionId::Count)},
                {"boss_obs_dim", BossObservation::kDim},
                {"boss_action_dim", static_cast<int>(BossActionId::Count)}
            });
            continue;
        }

        if (cmd == "close" || cmd == "quit") {
            sendJson({{"ok", true}});
            break;
        }

        if (cmd == "register_skill") {
            if (!req.contains("skill") || !req["skill"].is_object()) {
                sendJson({{"ok", false}, {"error", "missing_skill_object"}});
                continue;
            }
            std::string regId;
            if (!m_dataManager->RegisterTransientSkillFromJson(req["skill"], &regId)) {
                sendJson({{"ok", false}, {"error", "register_skill_failed"}});
                continue;
            }
            sendJson({{"ok", true}, {"skill_id", regId}});
            continue;
        }

        if (cmd == "infer") {
            std::string relPath = req.value("model_path", "");
            if (relPath.empty() || !req.contains("obs") || !req["obs"].is_array()) {
                sendJson({{"ok", false}, {"error", "missing_model_path_or_obs"}});
                continue;
            }
            auto it = inferModelCache.find(relPath);
            if (it == inferModelCache.end()) {
                namespace fs = std::filesystem;
                fs::path fullPath(relPath);
                if (fullPath.is_relative()) {
                    fullPath = fs::path(m_basePath) / fullPath;
                }
                RLPolicyModel loaded;
                if (!loaded.LoadFromFile(fullPath.string())) {
                    sendJson({{"ok", false}, {"error", "model_load_failed: " + fullPath.string()}});
                    continue;
                }
                it = inferModelCache.emplace(relPath, std::move(loaded)).first;
            }
            const RLPolicyModel& mdl = it->second;
            std::vector<float> obsVec;
            obsVec.reserve(req["obs"].size());
            for (const auto& v : req["obs"]) obsVec.push_back(v.get<float>());

            std::unique_ptr<bool[]> maskBuf;
            bool* maskPtr = nullptr;
            int maskDim = mdl.ActionDim();
            if (req.contains("action_mask") && req["action_mask"].is_array() && !req["action_mask"].empty()) {
                maskDim = static_cast<int>(req["action_mask"].size());
                maskBuf = std::make_unique<bool[]>(static_cast<size_t>(maskDim));
                for (int i = 0; i < maskDim; ++i) {
                    maskBuf[i] = req["action_mask"][static_cast<size_t>(i)].get<bool>();
                }
                maskPtr = maskBuf.get();
            }

            float temp = req.value("temperature", 0.0f);
            std::vector<float> logits = mdl.ForwardLogits(obsVec.data(), static_cast<int>(obsVec.size()));
            int act = mdl.SelectAction(obsVec.data(), static_cast<int>(obsVec.size()), maskPtr, maskDim, temp);

            json logitsArr = json::array();
            for (float lv : logits) logitsArr.push_back(lv);
            const auto& meta = mdl.Metadata();
            sendJson({
                {"ok", true},
                {"obs_dim", mdl.ObsDim()},
                {"action_dim", mdl.ActionDim()},
                {"logits", logitsArr},
                {"action", act},
                {"metadata", {
                    {"model_id", meta.modelId},
                    {"arena", meta.arena},
                    {"training_episodes", meta.trainingEpisodes},
                    {"elo_rating", meta.eloRating},
                    {"win_rate_pct", meta.winRatePct}
                }}
            });
            continue;
        }

        if (cmd == "reset") {
            arena = req.value("arena", "mindscape");
            playerMode = req.value("player_mode", "heuristic");
            rewardProfile = req.value("reward_profile", "ingame_fun");
            traceMode = req.value("trace", false);
            simDt = std::clamp(req.value("dt", 1.0f / 30.0f), 0.005f, 0.1f);
            frameSkip = std::clamp(req.value("frame_skip", 4), 1, 30);
            maxSteps = std::clamp(req.value("max_steps", 450), 1, 10000);
            int stage = std::max(1, req.value("stage", 1));
            int playerLevel = std::clamp(req.value("player_level", 5), 1, 30);
            bool banPlayerDosul = req.value("ban_player_dosul", false);
            unsigned int seed = req.value("seed", 42u);
            SetRandomSeed(seed);

            std::vector<std::string> skills;
            if (req.contains("skills") && req["skills"].is_array()) {
                for (const auto& s : req["skills"]) {
                    if (s.is_string() && !s.get<std::string>().empty()) {
                        skills.push_back(s.get<std::string>());
                    }
                }
            }
            if (skills.empty()) {
                skills = {"whirlwind_slash", "ember_bolt", "aegis_heal"};
            }

            bool ok = false;
            if (arena == "boss") {
                m_entityManager->SetExternalRLStepControl(false, true);
                ok = m_entityManager->ResetBossRLArena(playerLevel, skills);
            } else {
                arena = "mindscape";
                m_entityManager->SetExternalRLStepControl(true, false);
                ok = m_entityManager->ResetMindscapeRLArena(stage, playerLevel, skills, banPlayerDosul);
            }
            if (!ok) {
                sendJson({{"ok", false}, {"error", "arena_reset_failed"}});
                continue;
            }
            currentStep = 0;
            consecutiveIdleRepos = 0;
            stepsSinceDealtDamage = 0;
            episodeActive = true;
            json resetResp = buildStatePayload(false, 0.0f, false, false, "none");
            if (traceMode) {
                int mw = m_mapManager->GetWidth();
                int mh = m_mapManager->GetHeight();
                json rows = json::array();
                for (int ty = 0; ty < mh; ++ty) {
                    json row = json::array();
                    for (int tx = 0; tx < mw; ++tx) {
                        row.push_back(m_mapManager->IsTileWalkable(tx, ty) ? 0 : 1);
                    }
                    rows.push_back(std::move(row));
                }
                resetResp["arena_grid"] = {
                    {"w", mw},
                    {"h", mh},
                    {"tile_size", m_mapManager->GetTileSize()},
                    {"solid", rows}
                };
            }
            sendJson(resetResp);
            continue;
        }

        if (cmd == "step") {
            if (!episodeActive) {
                sendJson({{"ok", false}, {"error", "call_reset_first"}});
                continue;
            }

            int rawAct = req.value("action", 0);
            bool hasExtPlayerAct = req.contains("player_action") && req["player_action"].is_number_integer();
            int rawPlayerAct = hasExtPlayerAct ? req["player_action"].get<int>() : -1;

            const auto& pBefore = m_entityManager->GetPlayer();
            float prevPlayerHpRatio = static_cast<float>(pBefore.hp) / static_cast<float>(std::max(1, pBefore.maxHp));
            float prevSelfHpRatio = 0.0f;
            float prevSelfShieldRatio = 0.0f;
            float prevDist = 0.0f;
            bool prevThreatImminent = false;
            bool prevBossEnraged = false;
            if (arena == "boss") {
                const auto& b = m_entityManager->GetBoss();
                prevSelfHpRatio = static_cast<float>(b.hp) / static_cast<float>(std::max(1, b.maxHp));
                prevBossEnraged = b.enraged;
                BossObservation prevBo = m_entityManager->ComputeBossObservation();
                prevDist = prevBo.features[2] * 360.0f;
                prevThreatImminent = (prevBo.features[16] > 0.55f && prevBo.features[17] > 0.5f) || (prevBo.features[19] > 0.5f);
            } else {
                const auto& ms = m_entityManager->GetMirrorSelf();
                prevSelfHpRatio = static_cast<float>(ms.hp) / static_cast<float>(std::max(1, ms.maxHp));
                prevSelfShieldRatio = static_cast<float>(ms.status.shieldHp) / static_cast<float>(std::max(1, ms.maxHp));
                MirrorSelfObservation prevMo = m_entityManager->ComputeMirrorObservation();
                prevDist = prevMo.features[7] * 320.0f;
                prevThreatImminent = (prevMo.features[20] > 0.50f && prevMo.features[21] > 0.5f) ||
                    (prevMo.features[25] > 0.5f);
            }

            // Issue agent atomic action at the start of the frame_skip window
            bool agentDashed = false;
            bool agentPassiveOrRetreat = false;
            bool agentUsedMelee = false;
            bool agentUsedMeleeSkill = false;
            bool agentUsedDefSkill = false;
            int executedAgentAct = 0;

            if (arena == "boss") {
                int clamped = std::clamp(rawAct, 0, static_cast<int>(BossActionId::Count) - 1);
                BossActionId bAct = static_cast<BossActionId>(clamped);
                executedAgentAct = clamped;
                agentDashed = (bAct == BossActionId::ChargeDash);
                agentPassiveOrRetreat = (bAct == BossActionId::IdleReposition);
                if (bAct == BossActionId::IdleReposition) ++consecutiveIdleRepos;
                else consecutiveIdleRepos = 0;
                const BossSpec* bSpec = m_dataManager->GetBossSpec(m_entityManager->GetBoss().specId);
                if (bSpec && m_entityManager->GetBoss().alive) {
                    m_entityManager->GetBoss().lastAction = bAct;
                    if (!m_entityManager->ExecuteBossAtomicAction(bAct, *bSpec, nullptr, simDt)) {
                        executedAgentAct = static_cast<int>(BossActionId::ChaseAStar);
                        m_entityManager->GetBoss().lastAction = BossActionId::ChaseAStar;
                        m_entityManager->ExecuteBossAtomicAction(BossActionId::ChaseAStar, *bSpec, nullptr, simDt);
                    }
                }
            } else {
                int clamped = std::clamp(rawAct, 0, static_cast<int>(MirrorSelfActionId::Count) - 1);
                MirrorSelfActionId mAct = static_cast<MirrorSelfActionId>(clamped);
                executedAgentAct = clamped;
                agentDashed = (mAct == MirrorSelfActionId::DashEvade);
                agentPassiveOrRetreat = (mAct == MirrorSelfActionId::RetreatKite || mAct == MirrorSelfActionId::IdleStrafe);
                agentUsedMelee = (mAct == MirrorSelfActionId::MeleeSlash);
                if (mAct == MirrorSelfActionId::CastSkill0 || mAct == MirrorSelfActionId::CastSkill1 || mAct == MirrorSelfActionId::CastSkill2) {
                    size_t si = static_cast<size_t>(clamped - static_cast<int>(MirrorSelfActionId::CastSkill0));
                    const auto& msRef = m_entityManager->GetMirrorSelf();
                    if (si < msRef.equippedSkillIds.size()) {
                        if (const SkillSpec* sk = m_dataManager->GetSkillSpec(msRef.equippedSkillIds[si])) {
                            bool hasRanged = false, hasDef = false, hasMeleeDmg = false;
                            for (const auto& ef : sk->effects) {
                                if (ef.type == "spawn_projectile" || ef.type == "spawn_zone" || ef.type == "dash_impulse") hasRanged = true;
                                if (ef.type == "heal" || ef.type == "shield" || ef.type == "buff_stat" || ef.type == "restore_resource") hasDef = true;
                                if (ef.type == "damage_aoe" || ef.type == "damage_target") hasMeleeDmg = true;
                            }
                            agentUsedDefSkill = hasDef && !hasMeleeDmg && !hasRanged;
                            agentUsedMeleeSkill = hasMeleeDmg && !hasRanged && !hasDef;
                        }
                    }
                }
                if (m_entityManager->GetMirrorSelf().alive) {
                    m_entityManager->GetMirrorSelfMutable().lastAction = mAct;
                    if (!m_entityManager->ExecuteMirrorAtomicAction(mAct, simDt)) {
                        executedAgentAct = static_cast<int>(MirrorSelfActionId::ChaseMelee);
                        m_entityManager->GetMirrorSelfMutable().lastAction = MirrorSelfActionId::ChaseMelee;
                        m_entityManager->ExecuteMirrorAtomicAction(MirrorSelfActionId::ChaseMelee, simDt);
                    }
                }
            }

            // Issue player-side atomic action (external for Self-Play, or rush/kite heuristic opponent)
            MirrorSelfActionId pAct = MirrorSelfActionId::IdleStrafe;
            if (hasExtPlayerAct || playerMode == "external") {
                int clampedP = std::clamp(hasExtPlayerAct ? rawPlayerAct : 0, 0, static_cast<int>(MirrorSelfActionId::Count) - 1);
                pAct = static_cast<MirrorSelfActionId>(clampedP);
            } else {
                pAct = m_entityManager->StepPlayerHeuristicDecision(playerMode);
            }

            bool playerLoco = (pAct == MirrorSelfActionId::ChaseMelee ||
                               pAct == MirrorSelfActionId::IdleStrafe ||
                               pAct == MirrorSelfActionId::RetreatKite);
            if (!m_entityManager->ExecutePlayerAtomicAction(pAct, simDt)) {
                pAct = MirrorSelfActionId::ChaseMelee;
                playerLoco = true;
                m_entityManager->ExecutePlayerAtomicAction(pAct, simDt);
            }

            bool terminated = false;
            for (int f = 0; f < frameSkip; ++f) {
                if (f > 0 && playerLoco && m_entityManager->GetPlayer().hp > 0) {
                    m_entityManager->ExecutePlayerAtomicAction(pAct, simDt);
                }
                StepHeadlessSimulation(simDt);
                bool playerDead = (m_entityManager->GetPlayer().hp <= 0);
                bool agentDead = (arena == "boss")
                    ? !m_entityManager->GetBoss().alive
                    : !m_entityManager->GetMirrorSelf().alive;
                if (playerDead || agentDead) {
                    terminated = true;
                    break;
                }
            }

            ++currentStep;
            const auto& pAfter = m_entityManager->GetPlayer();
            float curPlayerHpRatio = static_cast<float>(pAfter.hp) / static_cast<float>(std::max(1, pAfter.maxHp));
            float curSelfHpRatio = 0.0f;
            bool agentAlive = false;
            bool curBossEnraged = false;
            if (arena == "boss") {
                const auto& b = m_entityManager->GetBoss();
                curSelfHpRatio = static_cast<float>(b.hp) / static_cast<float>(std::max(1, b.maxHp));
                agentAlive = b.alive;
                curBossEnraged = b.enraged;
            } else {
                const auto& ms = m_entityManager->GetMirrorSelf();
                curSelfHpRatio = static_cast<float>(ms.hp) / static_cast<float>(std::max(1, ms.maxHp));
                agentAlive = ms.alive;
            }

            bool truncated = (!terminated && currentStep >= maxSteps);
            float dmgDealtRatio = std::max(0.0f, prevPlayerHpRatio - curPlayerHpRatio);
            float dmgTakenRatio = std::max(0.0f, prevSelfHpRatio - curSelfHpRatio);
            float healGainRatio = std::max(0.0f, curSelfHpRatio - prevSelfHpRatio);

            float curDist = 0.0f;
            bool curInDangerZone = false;
            float curProjProx = 0.0f;
            float wallN = 1.0f, wallS = 1.0f, wallW = 1.0f, wallE = 1.0f;
            if (arena == "boss") {
                BossObservation curBo = m_entityManager->ComputeBossObservation();
                curDist = curBo.features[2] * 360.0f;
                curProjProx = curBo.features[16];
                curInDangerZone = (curBo.features[19] > 0.5f);
                wallN = curBo.features[20]; wallS = curBo.features[21];
                wallW = curBo.features[22]; wallE = curBo.features[23];
            } else {
                MirrorSelfObservation curMo = m_entityManager->ComputeMirrorObservation();
                curDist = curMo.features[7] * 320.0f;
                curProjProx = curMo.features[20];
                curInDangerZone = (curMo.features[25] > 0.5f);
                wallN = curMo.features[26]; wallS = curMo.features[27];
                wallW = curMo.features[28]; wallE = curMo.features[29];
            }
            float minWallClearance = std::min({wallN, wallS, wallW, wallE});

            if (dmgDealtRatio > 0.001f) stepsSinceDealtDamage = 0;
            else ++stepsSinceDealtDamage;

            float reward = 0.0f;
            float shapingBonus = 0.0f;
            const bool isBalanceQA = (rewardProfile == "balance_qa");
            if (isBalanceQA) {
                // Track A (Balance QA): Strictly unbiased pure outcome + HP exchange (exposes true spec imbalances)
                reward = dmgDealtRatio * 2.5f - dmgTakenRatio * 2.5f - 0.004f;
            } else {
                // Track B (In-Game Fun): Active engagement, anti-stall decay, distance discipline, clutch heals, boss presence
                reward = dmgDealtRatio * 4.0f - dmgTakenRatio * 2.2f - 0.008f;

                // 0. Bounded no-damage stagnation penalty (kept well below -10 loss anchor to prevent suicide exploit)
                if (stepsSinceDealtDamage >= 12) {
                    shapingBonus -= 0.012f;
                }
                // 1. Out-of-range whiff penalties (immediate credit assignment for distance awareness)
                if (agentUsedMelee && prevDist > 64.0f && dmgDealtRatio <= 0.0001f) {
                    shapingBonus -= 0.08f;
                }
                if (agentUsedMeleeSkill && prevDist > 92.0f && dmgDealtRatio <= 0.0001f) {
                    shapingBonus -= 0.12f;
                }
                // 2. Smart recovery shaping (reward clutch low-HP heal, penalize wasting heal/shield at full HP)
                if (healGainRatio > 0.001f) {
                    if (prevSelfHpRatio < 0.65f) shapingBonus += 1.0f * healGainRatio;
                    else if (prevSelfHpRatio >= 0.85f) shapingBonus -= 0.08f;
                }
                if (agentUsedDefSkill && prevSelfHpRatio > 0.88f && prevSelfShieldRatio > 0.05f) {
                    shapingBonus -= 0.08f;
                }
                // 3. Clean projectile/telegraph dodge bonus & danger zone penalty
                if (agentDashed && prevThreatImminent && dmgTakenRatio <= 0.0001f) {
                    shapingBonus += 0.20f;
                }
                if (curInDangerZone) {
                    shapingBonus -= 0.045f;
                }
                // 4. Engagement discipline: reward closing gap; discourage far-range stalling without overpowering win/loss
                if (prevDist > 75.0f && curDist < prevDist - 2.0f) {
                    shapingBonus += 0.030f;
                }
                if (agentPassiveOrRetreat && curDist > 105.0f) {
                    shapingBonus -= 0.028f;
                }
                if (minWallClearance < 0.14f && agentPassiveOrRetreat) {
                    shapingBonus -= 0.020f;
                }
                // 5. Boss presence shaping: Phase 2 Enrage activation, Melee/Charge hits, anti-IdleReposition spam
                if (arena == "boss") {
                    if (!prevBossEnraged && curBossEnraged) {
                        shapingBonus += 1.25f;
                    }
                    if ((executedAgentAct == static_cast<int>(BossActionId::MeleeSlam) ||
                         executedAgentAct == static_cast<int>(BossActionId::ChargeDash)) && dmgDealtRatio > 0.01f) {
                        shapingBonus += 0.40f;
                    }
                    if (consecutiveIdleRepos >= 3) {
                        shapingBonus -= 0.045f;
                    }
                }
                reward += shapingBonus;
            }

            std::string winner = "none";

            if (terminated) {
                episodeActive = false;
                if (pAfter.hp <= 0 && !agentAlive) {
                    winner = "draw";
                } else if (pAfter.hp <= 0) {
                    winner = "agent";
                    reward += isBalanceQA ? 10.0f : (10.0f + 2.0f * curSelfHpRatio);
                } else {
                    winner = "player";
                    reward -= 10.0f;
                }
            } else if (truncated) {
                episodeActive = false;
                reward += (isBalanceQA ? 3.0f : 2.5f) * (curSelfHpRatio - curPlayerHpRatio) - (isBalanceQA ? 0.0f : 1.5f);
                if (curSelfHpRatio > curPlayerHpRatio + 0.02f) winner = "agent";
                else if (curPlayerHpRatio > curSelfHpRatio + 0.02f) winner = "player";
                else winner = "draw";
            }

            json stepResp = buildStatePayload(true, reward, terminated, truncated, winner);
            if (traceMode) {
                json agentObj;
                if (arena == "boss") {
                    const auto& b = m_entityManager->GetBoss();
                    agentObj = {
                        {"x", b.pos.x}, {"y", b.pos.y}, {"hp", b.hp}, {"max_hp", b.maxHp},
                        {"mp", 0}, {"en", 0}, {"shield", 0}, {"enraged", b.enraged},
                        {"action", executedAgentAct}
                    };
                } else {
                    const auto& ms = m_entityManager->GetMirrorSelf();
                    agentObj = {
                        {"x", ms.pos.x}, {"y", ms.pos.y}, {"hp", ms.hp}, {"max_hp", ms.maxHp},
                        {"mp", static_cast<int>(ms.mp)}, {"en", static_cast<int>(ms.energy)},
                        {"shield", ms.status.shieldHp}, {"enraged", false},
                        {"action", executedAgentAct}
                    };
                }
                json projs = json::array();
                for (const auto& pr : m_combatManager->GetProjectiles()) {
                    if (pr.lifetime <= 0.0f) continue;
                    projs.push_back({{"x", pr.pos.x}, {"y", pr.pos.y}, {"vx", pr.vel.x}, {"vy", pr.vel.y}, {"fp", pr.fromPlayer}});
                }
                json zones = json::array();
                for (const auto& tz : m_combatManager->GetTelegraphs()) {
                    if (tz.triggered) continue;
                    zones.push_back({{"x", tz.pos.x}, {"y", tz.pos.y}, {"r", tz.radius},
                                     {"prog", std::clamp(tz.timer / std::max(0.1f, tz.duration), 0.0f, 1.0f)},
                                     {"fp", tz.fromPlayer}});
                }
                json minions = json::array();
                for (const auto& mon : m_entityManager->GetMonsters()) {
                    if (!mon.alive) continue;
                    minions.push_back({{"x", mon.pos.x}, {"y", mon.pos.y}, {"hp", mon.hp}});
                }
                stepResp["trace"] = {
                    {"agent", agentObj},
                    {"player", {
                        {"x", pAfter.pos.x}, {"y", pAfter.pos.y},
                        {"hp", pAfter.hp}, {"max_hp", pAfter.maxHp},
                        {"action", static_cast<int>(pAct)}
                    }},
                    {"projectiles", projs},
                    {"telegraphs", zones},
                    {"minions", minions},
                    {"walls", {wallN, wallS, wallW, wallE}},
                    {"proj_prox", curProjProx},
                    {"in_zone", curInDangerZone},
                    {"shaping", shapingBonus}
                };
            }
            sendJson(stepResp);
            continue;
        }

        sendJson({{"ok", false}, {"error", "unknown_cmd"}});
    }

    ShutdownAllManagers();
    return 0;
}

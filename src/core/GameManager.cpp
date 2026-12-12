#include "core/GameManager.h"
#include "core/CryptoAEAD.h"
#include "core/Version.h"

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
    m_vfs.UnmountAll();
    std::vector<fs::path> candidates = {
        fs::path(GetApplicationDirectory()),
        fs::current_path(),
        fs::current_path().parent_path(),
        fs::current_path().parent_path().parent_path(),
        fs::path(GetApplicationDirectory()).parent_path(),
        fs::path(GetApplicationDirectory()).parent_path().parent_path()
    };

#ifdef JANGBAEK_SHIPPING_BUILD
    // Shipping mode: exclusively locate and mount encrypted data.pak + packed assets.pak,
    // then check remote manifest.json (if configured) and overlay-mount verified patches/*.pak.
    m_vfs.SetShippingPackOnly(true);
    for (const auto& dir : candidates) {
        if (fs::exists(dir / "data.pak") && fs::exists(dir / "assets.pak")) {
            m_basePath = dir.string();
            m_vfs.SetBasePath(m_basePath);
            uint8_t dataKey[CryptoAEAD::kKeySize];
            CryptoAEAD::DeriveDataPackKey(dataKey);
            bool okData = m_vfs.MountPack((dir / "data.pak").string(), dataKey);
            bool okAssets = m_vfs.MountPack((dir / "assets.pak").string(), nullptr);

            // Read-Only hot-patch sync (offline-first, 1.5~2s manifest timeout, zero base mutation)
            if (!m_headless && !m_smokeTest) {
                m_patchResult = PatchClient::CheckAndDownloadPatches(m_basePath, m_manifestUrlOverride);
            } else {
                m_patchResult = PatchCheckResult{};
                m_patchResult.clientVersion = JangbaekVersion::kClientVersion;
            }

            // Overlay mount compatible patches on top of base packs (fallback cleanly to base if corrupt/incompatible)
            if (!m_patchResult.clientUpdateRequired && !m_patchResult.patchSkippedBySchema) {
                const fs::path patchData   = dir / "patches" / "data_patch.pak";
                const fs::path patchAssets = dir / "patches" / "assets_patch.pak";
                if (fs::exists(patchData)) {
                    m_patchResult.dataPatchMounted = m_vfs.MountPack(patchData.string(), dataKey);
                    if (!m_patchResult.dataPatchMounted) {
                        std::cerr << "[PatchClient] WARNING: Failed to mount data_patch.pak; falling back to base.\n";
                    }
                }
                if (fs::exists(patchAssets)) {
                    m_patchResult.assetsPatchMounted = m_vfs.MountPack(patchAssets.string(), nullptr);
                    if (!m_patchResult.assetsPatchMounted) {
                        std::cerr << "[PatchClient] WARNING: Failed to mount assets_patch.pak; falling back to base.\n";
                    }
                }
            }
            std::memset(dataKey, 0, sizeof(dataKey));

            std::cout << "[AssetPackVfs] Shipping packs mounted (data.pak=" << (okData ? "OK" : "FAIL")
                      << ", assets.pak=" << (okAssets ? "OK" : "FAIL")
                      << ", data_patch=" << (m_patchResult.dataPatchMounted ? "ON" : "OFF")
                      << ", assets_patch=" << (m_patchResult.assetsPatchMounted ? "ON" : "OFF")
                      << ", client_update=" << (m_patchResult.clientUpdateAvailable
                                                    ? (m_patchResult.clientUpdateRequired ? "REQUIRED" : "OPTIONAL")
                                                    : "NONE")
                      << ", entries=" << m_vfs.GetMountedEntryCount() << ")" << std::endl;
            return;
        }
    }
    m_basePath = fs::path(GetApplicationDirectory()).string();
    m_vfs.SetBasePath(m_basePath);
    m_patchResult = PatchCheckResult{};
    m_patchResult.clientVersion = JangbaekVersion::kClientVersion;
    std::cerr << "[AssetPackVfs] WARNING: Shipping build could not find data.pak/assets.pak!\n";
#else
    m_vfs.SetShippingPackOnly(false);
    m_patchResult = PatchCheckResult{};
    m_patchResult.clientVersion = JangbaekVersion::kClientVersion;
    // Prefer the live source workspace root if running from build/<Config> inside the repo,
    // so art/data edits made without re-copying build/Release are always reflected immediately.
    for (const auto& dir : candidates) {
        if (fs::exists(dir / "CMakeLists.txt") && fs::exists(dir / "data" / "art_mapping.txt")) {
            m_basePath = dir.string();
            m_vfs.SetBasePath(m_basePath);
            return;
        }
    }

    // Standalone distribution fallback: use loose data/ and assets/ alongside the executable,
    // or mount data.pak/assets.pak if present.
    for (const auto& dir : candidates) {
        if (fs::exists(dir / "data" / "art_mapping.txt")) {
            m_basePath = dir.string();
            m_vfs.SetBasePath(m_basePath);
            return;
        }
        if (fs::exists(dir / "data.pak") && fs::exists(dir / "assets.pak")) {
            m_basePath = dir.string();
            m_vfs.SetBasePath(m_basePath);
            uint8_t dataKey[CryptoAEAD::kKeySize];
            CryptoAEAD::DeriveDataPackKey(dataKey);
            m_vfs.MountPack((dir / "data.pak").string(), dataKey);
            std::memset(dataKey, 0, sizeof(dataKey));
            m_vfs.MountPack((dir / "assets.pak").string(), nullptr);
            return;
        }
    }
    m_basePath = fs::current_path().string();
    m_vfs.SetBasePath(m_basePath);
#endif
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
            std::cout << "[GameManager] Initialized: " << mgr->GetName() << std::endl;
        }
    }
    return true;
}

void GameManager::ShutdownAllManagers() {
    for (auto it = m_managers.rbegin(); it != m_managers.rend(); ++it) {
        (*it)->Shutdown();
    }
    m_vfs.UnmountAll();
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
        if (!m_uiManager->IsSettingsOpen() && !m_uiManager->IsUpdateNoticeModalOpen()) {
            if (IsKeyPressed(KEY_ENTER)) {
                StartNewGame();
            } else if (!m_uiManager->IsNameInputFocused()) {
                if (IsKeyPressed(KEY_SPACE)) {
                    StartNewGame();
                } else if (IsKeyPressed(KEY_C) && m_saveManager->HasAnySaveFile()) {
                    m_uiManager->OpenSystemMenu(0);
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

#ifndef JANGBAEK_SHIPPING_BUILD
    // F9 toggles live RL Policy Debug Overlay; F10 toggles Admin Test Mode; F11 hot-reloads JSON & RL weights
    if (IsKeyPressed(KEY_F9)) {
        m_entityManager->ToggleRLDebugOverlay();
        AddToast(m_dataManager->GetText(m_entityManager->IsRLDebugOverlayEnabled()
                                            ? "rl.debug_toggle_on"
                                            : "rl.debug_toggle_off"),
                 Color{120, 245, 215, 255}, 2.0f);
    }
    if (IsKeyPressed(KEY_F10)) {
        ToggleDevMode();
        if (m_devModeEnabled) {
            m_uiManager->BringPanelToFront("dev_panel");
        }
        AddToast(m_dataManager->GetText(m_devModeEnabled ? "dev.toggle_on" : "dev.toggle_off"), GOLD, 2.4f);
    }
    if (IsKeyPressed(KEY_F11)) {
        HotReloadBalanceData();
    }
#endif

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
        m_combatManager->RenderScreenFlash();
    }

    // Screen-space UI manager
    m_uiManager->Render();

    EndDrawing();
}

bool GameManager::InitForExternalRunner(bool headless, bool smokeTest) {
    m_headless = headless;
    m_smokeTest = smokeTest;
    ResolveProjectBasePath();
    if (m_headless) {
        std::cerr << "[RL-Env] Headless Base Path: " << m_basePath << "\n";
    } else {
        std::cout << "[GameManager] Base Path: " << m_basePath << "\n";
    }
    return InitializeAllManagers();
}

void GameManager::ShutdownExternalRunner() {
    ShutdownAllManagers();
    m_headless = false;
    m_smokeTest = false;
}

int GameManager::Run() {
    m_headless = false;
    m_smokeTest = false;
    SetTraceLogLevel(LOG_WARNING);
    InitWindow(m_screenWidth, m_screenHeight, "Loading...");
    SetTargetFPS(60);
    SetExitKey(KEY_NULL); // ESC closes UI panels instead of terminating immediately

    // Present a dark initial frame immediately so Windows never shows a white unresponsive window during patch sync
    BeginDrawing();
    ClearBackground(Color{18, 16, 14, 255});
    EndDrawing();

    ResolveProjectBasePath();
    std::cout << "[GameManager] Base Path: " << m_basePath << "\n";

    if (!InitializeAllManagers()) {
        ShutdownAllManagers();
        CloseWindow();
        return 1;
    }
    SetWindowTitle(m_dataManager->GetText("window.title").c_str());

    if (m_patchResult.dataPatchDownloaded || m_patchResult.assetsPatchDownloaded) {
        std::string verTag = !m_patchResult.activeDataPatchVersion.empty()
                                 ? m_patchResult.activeDataPatchVersion
                                 : m_patchResult.activeAssetsPatchVersion;
        AddToast(m_dataManager->FormatText("patch.toast_applied_fmt", {verTag}), LIME, 4.0f);
    }

    m_shouldQuit = false;
    while (!m_shouldQuit) {
        if (WindowShouldClose()) {
            RequestExitDialog();
        }
        float dt = std::min(GetFrameTime(), 0.05f);
        UpdateFrame(dt);
        RenderFrame();
    }

    ShutdownAllManagers();
    CloseWindow();
    return 0;
}

void GameManager::StepHeadlessSimulation(float dt) {
    m_mapManager->Update(dt);
    m_entityManager->Update(dt);
    m_combatManager->Update(dt);
    m_skillManager->Update(dt);
}

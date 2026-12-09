#pragma once

#include "core/IManager.h"
#include "core/Types.h"
#include "core/AssetPack.h"
#include "core/PatchClient.h"
#include <memory>
#include <string>
#include <vector>

class ResourceManager;
class AudioManager;
class DataManager;
class MapManager;
class EntityManager;
class CombatManager;
class SkillManager;
class QuestManager;
class EconomyManager;
class InputManager;
class SaveManager;
class UIManager;

// [Requirement 9] Singleton Unified Manager (Singleton + Facade)
// Owns all abstracted IManager sub-managers and coordinates their unified lifecycle.
class GameManager {
public:
    static GameManager& Get();

    GameManager(const GameManager&) = delete;
    GameManager& operator=(const GameManager&) = delete;
    GameManager(GameManager&&) = delete;
    GameManager& operator=(GameManager&&) = delete;

    // Main interactive game entry point
    int Run();

    // External runner lifecycle hooks (used by isolated src/dev/ SmokeTestRunner & HeadlessRLEnvRunner)
    bool InitForExternalRunner(bool headless, bool smokeTest);
    void ShutdownExternalRunner();
    void UpdateFrame(float dt);
    void RenderFrame();
    void StepHeadlessSimulation(float dt);

    bool IsHeadless() const { return m_headless; }
    bool IsSmokeTest() const { return m_smokeTest; }

    // Sub-manager accessors
    ResourceManager& Resources();
    AudioManager& Audio();
    DataManager& Data();
    MapManager& Map();
    EntityManager& Entities();
    CombatManager& Combat();
    SkillManager& Skills();
    QuestManager& Quests();
    EconomyManager& Economy();
    InputManager& Input();
    SaveManager& Save();
    UIManager& UI();

    // High-level game flow & shared state
    void StartNewGame(const std::string& customPlayerName = "");
    bool ContinueSavedGame(int slot = 1, bool silent = false);
    bool ChangeMap(const std::string& mapId, int spawnTileX, int spawnTileY, bool autoSave = false);
    void SnapCameraToPlayer();
    void RespawnPlayerInTown();
    void OnBossDefeated();
    void AddToast(const std::string& message, Color color = GOLD, float duration = 2.8f);
    void RequestExitDialog();
    void ConfirmQuit(bool saveBeforeQuit, int slot = 0);
    bool ShouldQuit() const { return m_shouldQuit; }
    void SetShouldQuit(bool quit) { m_shouldQuit = quit; }

    GameScreen GetScreen() const { return m_screen; }
    void SetScreen(GameScreen s) { m_screen = s; }

    const Camera2D& GetCamera() const { return m_camera; }
    const std::string& GetBasePath() const { return m_basePath; }
    std::string ResolvePath(const std::string& relativePath) const;
    AssetPackVfs& Vfs() { return m_vfs; }
    const AssetPackVfs& Vfs() const { return m_vfs; }
    void SetManifestUrlOverride(const std::string& url) { m_manifestUrlOverride = url; }
    const std::string& GetManifestUrlOverride() const { return m_manifestUrlOverride; }
    const PatchCheckResult& GetPatchResult() const { return m_patchResult; }
    void SetPatchResultForTest(const PatchCheckResult& r) { m_patchResult = r; }

    int GetScreenWidthPx() const { return m_screenWidth; }
    int GetScreenHeightPx() const { return m_screenHeight; }

    // Developer Balance Testing Mode (F10 / --dev-mode) & Live Hot-Reload (F11)
    bool IsDevModeEnabled() const { return m_devModeEnabled; }
    void SetDevModeEnabled(bool enabled) { m_devModeEnabled = enabled; }
    void ToggleDevMode() { m_devModeEnabled = !m_devModeEnabled; }
    bool IsDevGodMode() const { return m_devGodMode; }
    void SetDevGodMode(bool enabled) { m_devGodMode = enabled; }
    void ToggleDevGodMode() { m_devGodMode = !m_devGodMode; }
    bool HotReloadBalanceData();

private:
    GameManager();
    ~GameManager();

    void ResolveProjectBasePath();
    bool InitializeAllManagers();
    void ShutdownAllManagers();
    void UpdateCamera(float dt);

    int m_screenWidth = 1280;
    int m_screenHeight = 720;
    GameScreen m_screen = GameScreen::Title;
    bool m_headless = false;
    bool m_smokeTest = false;
    bool m_shouldQuit = false;
    bool m_devModeEnabled = false;
    bool m_devGodMode = false;
    std::string m_basePath;
    std::string m_manifestUrlOverride;
    PatchCheckResult m_patchResult;
    AssetPackVfs m_vfs;
    Camera2D m_camera{};
    float m_screenShakeTimer = 0.0f;
    float m_screenShakeIntensity = 0.0f;

    // Concrete sub-managers owned by the single GameManager
    std::unique_ptr<DataManager> m_dataManager;
    std::unique_ptr<ResourceManager> m_resourceManager;
    std::unique_ptr<AudioManager> m_audioManager;
    std::unique_ptr<MapManager> m_mapManager;
    std::unique_ptr<EconomyManager> m_economyManager;
    std::unique_ptr<QuestManager> m_questManager;
    std::unique_ptr<EntityManager> m_entityManager;
    std::unique_ptr<CombatManager> m_combatManager;
    std::unique_ptr<SkillManager> m_skillManager;
    std::unique_ptr<InputManager> m_inputManager;
    std::unique_ptr<SaveManager> m_saveManager;
    std::unique_ptr<UIManager> m_uiManager;

    // Ordered polymorphic registry for unified IManager lifecycle orchestration
    std::vector<IManager*> m_managers;
};

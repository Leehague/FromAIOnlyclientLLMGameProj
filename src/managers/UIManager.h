#pragma once

#include "core/IManager.h"
#include "core/Types.h"
#include <string>
#include <unordered_map>
#include <vector>

struct ToastMessage {
    std::string text;
    Color color = GOLD;
    float timer = 0.0f;
    float duration = 2.5f;
};

// Manages Lobby (with Character Name Input & Settings), HUD, Minimap, Boss Bar,
// Quest Tracker, Dialogue, Shop, Inventory, Keybinding Settings, and Overlays.
class UIManager : public IManager {
public:
    const char* GetName() const override { return "UIManager"; }
    bool Init() override;
    void Update(float dt) override;
    void Render() override;
    void Shutdown() override;

    void InteractWithNpc(const NpcSpec& npc);
    void CloseAllPanels();
    bool IsBlockingGameplayInput() const;
    void PushToast(const std::string& text, Color color = GOLD, float duration = 2.5f);

    void OpenWorldMap(bool fullFieldMode = false);
    void CloseWorldMap();
    bool IsWorldMapOpen() const { return m_worldMapOpen; }
    size_t GetCachedWorldMapThumbCount() const { return m_worldMapThumbs.size(); }
    size_t GetVisibleQuestLogCount(bool completedTab = false) const;

    const std::string& GetLobbyPlayerName() const { return m_lobbyPlayerName; }
    bool IsNameInputFocused() const { return m_nameInputFocused; }
    bool IsSettingsOpen() const { return m_settingsOpen; }
    void OpenExitDialog();
    void CloseExitDialog();
    bool IsExitDialogOpen() const { return m_exitDialogOpen; }

private:
    void UpdateLobbyNameInput(float dt);
    void RenderTitleScreen();
    void RenderHUD() const;
    void RenderBossBar() const;
    void RenderQuestTracker() const;
    void RenderMinimap();
    void RenderActionBar();
    void RenderToasts() const;

    void RenderDialoguePanel();
    void RenderShopPanel();
    void RenderNpcServicePanel();
    void RenderInventoryPanel();
    void RenderQuestLogPanel();
    void RenderSkillPanel();
    void RenderStatsPanel();
    void RenderWorldMapPanel();
    void RenderSettingsPanel();
    void RenderMindscapeDecisionOverlay();
    void RenderExitDialog();

    void EnsureWorldMapThumbnails();
    void UnloadWorldMapThumbnails();
    std::string ResolveOverworldMapId(const std::string& mapId) const;
    void RenderGameOverOverlay() const;
    void RenderVictoryOverlay() const;

    void OpenQuestDialogueForNpc(const NpcSpec& npc);
    void DrawHanjiPanel(Rectangle rect, Color bg, Color border, bool scrollEnds = false) const;
    void DrawHanjiCard(Rectangle rect, bool highlighted = false, Color borderColor = Color{148, 124, 92, 220}) const;
    void DrawSealBadge(Rectangle rect, const std::string& label, Color sealColor = Color{174, 48, 40, 255}, float fontSize = 13.0f) const;
    void DrawInkMeter(Rectangle rect, float ratio, Color fillCol, Color trackCol, const std::string& label,
                      float fontSize, int shieldOverlay = 0, int maxVal = 1) const;
    void DrawSumukhwaBackdrop(int sw, int sh, Color topCol, Color bottomCol) const;
    bool DrawButton(Rectangle rect, const std::string& label, Color bg, Color hoverBg, bool ignoreExitModal = false) const;
    static void PopLastUtf8Char(std::string& s);
    static size_t CountUtf8Chars(const std::string& s);

    bool m_dialogueOpen = false;
    bool m_shopOpen = false;
    bool m_serviceOpen = false;
    bool m_inventoryOpen = false;
    bool m_questLogOpen = false;
    bool m_skillBookOpen = false;
    bool m_statsOpen = false;
    bool m_worldMapOpen = false;
    bool m_settingsOpen = false;
    bool m_exitDialogOpen = false;

    struct WorldMapThumb {
        Texture2D tex{};
        int width = 0;
        int height = 0;
        bool valid = false;
    };
    std::unordered_map<std::string, WorldMapThumb> m_worldMapThumbs;
    bool m_worldMapThumbsLoaded = false;
    std::string m_selectedWorldMapId;
    bool m_worldMapFullFieldMode = false;
    bool m_worldMapShowTerrainPins = true;

    int m_selectedSkillSlot = 0;
    int m_skillFilterTab = 0; // 0=All (2-col Martial|Dosul), 1=Martial, 2=Dosul, 3=Passive
    int m_skillBookScroll = 0;
    int m_questLogTab = 0; // 0=Accepted (Active/ReadyToTurnIn), 1=Completed
    int m_questLogScroll = 0;

    bool m_waitingRebind = false;
    InputAction m_rebindTargetAction = InputAction::MoveUp;

    std::string m_lobbyPlayerName;
    bool m_nameInputFocused = false;
    float m_cursorBlinkTimer = 0.0f;

    std::string m_dialogueNpcName;
    std::string m_dialogueText;
    std::string m_dialogueQuestId;
    int m_dialogueQuestAction = 0; // 0=none, 1=accept, 2=complete
    std::string m_activeShopNpcId;
    std::string m_activeServiceNpcId;

    std::vector<ToastMessage> m_toasts;
};

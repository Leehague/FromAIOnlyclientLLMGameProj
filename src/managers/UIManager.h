#pragma once

#include "core/IManager.h"
#include "core/Types.h"
#include "managers/SaveManager.h"
#include <array>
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
    void OpenTalkObjectiveDialogue(const NpcSpec& npc, const std::string& questId, size_t objIdx, bool returnToService = false);
    void AdvanceDialogueTurn();
    bool SelectDialogueChoice(size_t idx);
    bool IsDialogueWaitingForChoice() const;
    size_t GetDialogueChoiceCount() const;
    std::string GetDialogueChoiceLabel(size_t idx) const;
    void CloseAllPanels();
    bool IsBlockingGameplayInput() const;
    bool IsMouseOverDevPanel() const;
    bool IsDialogueOpen() const { return m_dialogueOpen; }
    bool IsServicePanelOpen() const { return m_serviceOpen; }
    bool IsDialogueOnLastTurn() const { return m_dialogueTurns.empty() || (m_dialogueTurnIdx + 1 >= m_dialogueTurns.size()); }
    size_t GetDialogueTurnCount() const { return m_dialogueTurns.size(); }
    size_t GetDialogueTurnIndex() const { return m_dialogueTurnIdx; }
    std::string GetCurrentDialogueSpeaker() const;
    int GetCurrentDialoguePortraitArtId() const;
    void PushToast(const std::string& text, Color color = GOLD, float duration = 2.5f);

    void OpenWorldMap(bool fullFieldMode = false, bool preserveSystemMenu = false);
    void CloseWorldMap();
    bool IsWorldMapOpen() const { return m_worldMapOpen; }
    bool IsStatsOpen() const { return m_statsOpen; }
    bool IsSkillBookOpen() const { return m_skillBookOpen; }
    bool IsInventoryOpen() const { return m_inventoryOpen; }
    bool IsQuestLogOpen() const { return m_questLogOpen; }
    size_t GetCachedWorldMapThumbCount() const { return m_worldMapThumbs.size(); }
    size_t GetVisibleQuestLogCount(bool completedTab = false) const;

    const std::string& GetLobbyPlayerName() const { return m_lobbyPlayerName; }
    bool IsNameInputFocused() const { return m_nameInputFocused; }
    bool IsSettingsOpen() const { return m_settingsOpen || (m_exitDialogOpen && m_systemMenuTab == 1); }
    bool IsUpdateNoticeModalOpen() const { return m_updateNoticeModalOpen; }
    void SetUpdateNoticeModalOpen(bool open) { m_updateNoticeModalOpen = open; }
    void OpenExitDialog();
    void OpenSystemMenu(int initialTab = 0);
    void OpenUtilityPanelFromSystemMenu(const std::string& panelId);
    int GetSystemMenuTab() const { return m_systemMenuTab; }
    void CloseExitDialog();
    bool IsExitDialogOpen() const { return m_exitDialogOpen; }
    void RefreshSaveSlotCache();

    // Window Z-order & click-and-drag state (also used by automated smoke tests)
    void BringPanelToFront(const std::string& panelId);
    std::string GetTopmostOpenPanelId() const;
    void SetPanelDragOffset(const std::string& panelId, Vector2 offset);
    Vector2 GetPanelDragOffset(const std::string& panelId) const;
    void ResetAllPanelOffsets();

private:
    void UpdateLobbyNameInput(float dt);
    void RenderTitleScreen();
    void RenderLobbyPatchOverlays();
    void RenderHUD() const;
    void RenderBossBar() const;
    void RenderQuestTracker() const;
    void RenderMinimap();
    void RenderActionBar();
    void RenderItemQuickBar();
    void RenderRLDebugOverlay() const;
    void RenderDevBalancePanel();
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

    enum class DialogueChoiceKind {
        ReplyBranch,
        QuestTalkTopic,
        QuestGiverMain,
        CloseDialogue
    };
    struct RuntimeDialogueChoice {
        DialogueChoiceKind kind = DialogueChoiceKind::ReplyBranch;
        std::string label;
        std::string questId;
        size_t objectiveIndex = 0;
        std::vector<DialogueLineSpec> replyTurns;
    };

    void OpenQuestDialogueForNpc(const NpcSpec& npc, bool returnToService = false);
    void OpenSimpleNpcDialogue(const NpcSpec& npc, bool returnToService = false);
    void OpenNpcChoiceHub(const NpcSpec& npc, const std::string& ownQuestId,
                          const std::vector<std::pair<std::string, size_t>>& talkTopics,
                          bool returnToService = false);
    void DrawDialoguePortrait(Rectangle frame, int artId) const;
    void DrawHanjiPanel(Rectangle rect, Color bg, Color border, bool scrollEnds = false) const;
    void DrawHanjiCard(Rectangle rect, bool highlighted = false, Color borderColor = Color{148, 124, 92, 220}) const;
    void DrawSealBadge(Rectangle rect, const std::string& label, Color sealColor = Color{174, 48, 40, 255}, float fontSize = 13.0f) const;
    void DrawInkMeter(Rectangle rect, float ratio, Color fillCol, Color trackCol, const std::string& label,
                      float fontSize, int shieldOverlay = 0, int maxVal = 1) const;
    void DrawSumukhwaBackdrop(int sw, int sh, Color topCol, Color bottomCol) const;
    bool DrawButton(Rectangle rect, const std::string& label, Color bg, Color hoverBg, bool ignoreExitModal = false) const;
    bool DrawMiniButton(Rectangle rect, const std::string& label, Color bg, Color hoverBg, float fontSize = 12.0f) const;
    bool IsPanelOpenById(const std::string& panelId) const;
    bool IsPanelInteractive(const std::string& panelId) const;
    bool CloseTopmostUtilityPanel();
    void EnsureOpenPanelsInZOrder();
    Rectangle ApplyDraggablePanelRect(const std::string& panelId, Rectangle baseRect,
                                      float dragBarHeight = 40.0f, float dragBarMaxWidth = -1.0f);
    void DrawDragGripIndicator(Rectangle panel, float dragBarHeight = 40.0f, float dragBarMaxWidth = -1.0f) const;
    void RenderManagedPanelById(const std::string& panelId);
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
    bool m_updateNoticeModalOpen = false;
    int m_systemMenuTab = 0; // 0=Save/Load Slots, 1=Keybinding Settings, 2=Audio Volume Settings
    int m_draggingAudioSlider = -1; // -1=none, 0=Master, 1=BGM, 2=Combat SFX, 3=UI SFX
    std::vector<SaveSlotSummary> m_saveSlotCache;
    int m_saveSlotScrollOffset = 0;

    // Multi-window Z-order & click-and-drag window manager state
    std::vector<std::string> m_panelZOrder;
    std::unordered_map<std::string, Vector2> m_panelOffsets;
    std::unordered_map<std::string, Rectangle> m_lastPanelRects;
    std::string m_draggingPanelId;
    Vector2 m_dragGrabOffset{0.0f, 0.0f};
    std::string m_activeRenderPanelId;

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
    int m_selectedQuickItemSlot = 0;
    int m_inventoryScroll = 0;
    int m_skillFilterTab = 0; // 0=All (2-col Martial|Dosul), 1=Martial, 2=Dosul, 3=Passive
    int m_skillBookScroll = 0;
    int m_questLogTab = 0; // 0=Accepted (Active/ReadyToTurnIn), 1=Completed
    int m_questLogScroll = 0;
    int m_devTab = 0; // 0=Stats, 1=Skills, 2=World/Tools
    int m_devCombatStatScroll = 0;
    int m_devSkillFilter = 0; // 0=All, 1=Martial, 2=Dosul, 3=Gyeonggong, 4=Passive
    int m_devSkillScroll = 0;

    bool m_waitingRebind = false;
    InputAction m_rebindTargetAction = InputAction::MoveUp;

    std::string m_lobbyPlayerName;
    bool m_nameInputFocused = false;
    float m_cursorBlinkTimer = 0.0f;

    std::string m_dialogueNpcName;
    std::string m_dialogueText;
    std::string m_dialogueSubtitle;
    std::string m_dialogueQuestId;
    int m_dialogueQuestAction = 0; // 0=none, 1=accept, 2=complete, 3=finish talk objective
    std::vector<DialogueTurnSpec> m_dialogueTurns;
    size_t m_dialogueTurnIdx = 0;
    int m_dialogueDefaultPortraitArtId = 0;
    std::string m_dialogueNpcId;
    std::vector<RuntimeDialogueChoice> m_activeHubChoices;
    std::string m_pendingTalkNpcId;
    bool m_dialogueReturnToService = false;
    std::string m_dialogueReturnNpcId;
    bool m_dialogueOpenedThisFrame = false;
    std::string m_activeShopNpcId;
    std::string m_activeServiceNpcId;

    std::vector<ToastMessage> m_toasts;
};

#include "managers/UIManager.h"
#include "managers/DataManager.h"
#include "managers/ResourceManager.h"
#include "managers/MapManager.h"
#include "managers/EntityManager.h"
#include "managers/EconomyManager.h"
#include "managers/QuestManager.h"
#include "managers/SkillManager.h"
#include "managers/InputManager.h"
#include "managers/SaveManager.h"
#include "managers/AudioManager.h"
#include "core/GameManager.h"
#include "core/PatchClient.h"
#include "core/Version.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace HanjiTheme {
    constexpr Color kInkDark     = {30, 24, 18, 255};
    constexpr Color kInkSub      = {86, 72, 56, 255};
    constexpr Color kInkMuted    = {122, 106, 86, 255};
    constexpr Color kSealRed     = {174, 46, 38, 255};
    constexpr Color kSealHover   = {202, 62, 50, 255};
    constexpr Color kJade        = {38, 114, 92, 255};
    constexpr Color kJadeHover   = {52, 144, 118, 255};
    constexpr Color kIndigo      = {42, 84, 124, 255};
    constexpr Color kIndigoHover = {58, 110, 158, 255};
    constexpr Color kBronze      = {148, 96, 28, 255};
    constexpr Color kBronzeHover = {182, 120, 38, 255};
    constexpr Color kWood        = {78, 64, 48, 255};
    constexpr Color kWoodHover   = {106, 86, 64, 255};
    constexpr Color kBorder      = {68, 52, 36, 248};
    constexpr Color kCardBorder  = {148, 124, 92, 220};
    constexpr Color kPaperBg     = {244, 235, 214, 248};
}

static Rectangle WidgetRect(const HudWidgetSpec* w, Rectangle fallback) {
    if (!w) return fallback;
    return Rectangle{w->x, w->y, w->width, w->height};
}

bool UIManager::Init() {
    auto& gm = GameManager::Get();
    m_lobbyPlayerName = gm.Data().GetPlayerSpec().name;
    m_nameInputFocused = false;
    m_settingsOpen = false;
    m_waitingRebind = false;
    m_exitDialogOpen = false;
    m_updateNoticeModalOpen = gm.GetPatchResult().clientUpdateAvailable;
    return true;
}

void UIManager::PopLastUtf8Char(std::string& s) {
    if (s.empty()) return;
    size_t i = s.size() - 1;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) {
        --i;
    }
    s.erase(i);
}

size_t UIManager::CountUtf8Chars(const std::string& s) {
    size_t count = 0;
    for (unsigned char c : s) {
        if ((c & 0xC0) != 0x80) ++count;
    }
    return count;
}

void UIManager::Shutdown() {
    CloseAllPanels();
    UnloadWorldMapThumbnails();
    m_toasts.clear();
}

void UIManager::UnloadWorldMapThumbnails() {
    for (auto& kv : m_worldMapThumbs) {
        if (kv.second.valid && kv.second.tex.id != 0) {
            UnloadTexture(kv.second.tex);
        }
    }
    m_worldMapThumbs.clear();
    m_worldMapThumbsLoaded = false;
}

void UIManager::EnsureWorldMapThumbnails() {
    if (m_worldMapThumbsLoaded) return;
    const auto& data = GameManager::Get().Data();
    for (const auto& mid : data.GetMapOrder()) {
        const MapSpec* ms = data.GetMapSpec(mid);
        if (!ms) continue;
        WorldMapThumb thumb{};
        if (MapManager::BuildTerrainPreviewTexture(ms->txtPath, thumb.tex, thumb.width, thumb.height)) {
            thumb.valid = true;
            m_worldMapThumbs[mid] = thumb;
        }
    }
    m_worldMapThumbsLoaded = true;
}

std::string UIManager::ResolveOverworldMapId(const std::string& mapId) const {
    const auto& data = GameManager::Get().Data();
    const MapSpec* ms = data.GetMapSpec(mapId);
    if (ms && !ms->worldMap.show && !ms->worldMap.parentMapId.empty()) {
        return ms->worldMap.parentMapId;
    }
    return mapId;
}

void UIManager::OpenWorldMap(bool fullFieldMode, bool preserveSystemMenu) {
    if (!preserveSystemMenu) {
        CloseAllPanels();
    }
    EnsureWorldMapThumbnails();
    m_worldMapOpen = true;
    m_worldMapFullFieldMode = fullFieldMode;
    m_selectedWorldMapId = ResolveOverworldMapId(GameManager::Get().Map().GetCurrentMapId());
    BringPanelToFront("world_map_panel");
}

void UIManager::CloseWorldMap() {
    m_worldMapOpen = false;
    if (m_draggingPanelId == "world_map_panel") m_draggingPanelId.clear();
}

void UIManager::CloseAllPanels() {
    m_dialogueOpen = false;
    m_dialogueTurns.clear();
    m_dialogueTurnIdx = 0;
    m_dialogueSubtitle.clear();
    m_dialogueNpcId.clear();
    m_activeHubChoices.clear();
    m_pendingTalkNpcId.clear();
    m_dialogueReturnToService = false;
    m_dialogueReturnNpcId.clear();
    m_shopOpen = false;
    m_serviceOpen = false;
    m_inventoryOpen = false;
    m_questLogOpen = false;
    m_skillBookOpen = false;
    m_statsOpen = false;
    m_worldMapOpen = false;
    m_settingsOpen = false;
    m_waitingRebind = false;
    m_nameInputFocused = false;
    m_exitDialogOpen = false;
    m_draggingPanelId.clear();
    m_panelZOrder.clear();
    m_lastPanelRects.clear();
}

void UIManager::RefreshSaveSlotCache() {
    auto& save = GameManager::Get().Save();
    auto& res = GameManager::Get().Resources();
    int totalSlots = save.GetVisibleSlotCount();
    m_saveSlotCache.clear();
    m_saveSlotCache.reserve(static_cast<size_t>(totalSlots));
    for (int s = 1; s <= totalSlots; ++s) {
        SaveSlotSummary info = save.GetSlotSummary(s);
        if (info.exists) {
            res.EnsureGlyphsForText(info.playerName);
            res.EnsureGlyphsForText(info.mapName);
        }
        m_saveSlotCache.push_back(std::move(info));
    }
    int maxScroll = std::max(0, totalSlots - SaveManager::kMaxManualSlots);
    m_saveSlotScrollOffset = std::clamp(m_saveSlotScrollOffset, 0, maxScroll);
}

void UIManager::OpenSystemMenu(int initialTab) {
    m_nameInputFocused = false;
    m_waitingRebind = false;
    m_draggingAudioSlider = -1;
    m_settingsOpen = false;
    m_systemMenuTab = std::clamp(initialTab, 0, 2);
    RefreshSaveSlotCache();
    m_exitDialogOpen = true;
    BringPanelToFront("exit_panel");
}

void UIManager::OpenUtilityPanelFromSystemMenu(const std::string& panelId) {
    // Keep the ESC system menu open underneath while opening & focusing the requested utility panel on top!
    if (panelId == "stats_panel") {
        m_statsOpen = true;
        BringPanelToFront("stats_panel");
    } else if (panelId == "skill_panel") {
        m_skillBookOpen = true;
        BringPanelToFront("skill_panel");
    } else if (panelId == "inventory_panel") {
        m_inventoryOpen = true;
        BringPanelToFront("inventory_panel");
    } else if (panelId == "quest_log_panel") {
        m_questLogOpen = true;
        BringPanelToFront("quest_log_panel");
    } else if (panelId == "world_map_panel") {
        OpenWorldMap(false, true);
    }
}

void UIManager::OpenExitDialog() {
    OpenSystemMenu(0);
}

void UIManager::CloseExitDialog() {
    m_exitDialogOpen = false;
    m_waitingRebind = false;
    m_draggingAudioSlider = -1;
    if (m_draggingPanelId == "exit_panel") m_draggingPanelId.clear();
}

bool UIManager::IsPanelOpenById(const std::string& panelId) const {
    if (panelId == "exit_panel")      return m_exitDialogOpen;
    if (panelId == "dialogue_panel")  return m_dialogueOpen;
    if (panelId == "shop_panel")      return m_shopOpen;
    if (panelId == "service_panel")   return m_serviceOpen;
    if (panelId == "inventory_panel") return m_inventoryOpen;
    if (panelId == "quest_log_panel") return m_questLogOpen;
    if (panelId == "skill_panel")     return m_skillBookOpen;
    if (panelId == "stats_panel")     return m_statsOpen;
    if (panelId == "world_map_panel") return m_worldMapOpen;
    if (panelId == "dev_panel")       return GameManager::Get().IsDevModeEnabled();
    return false;
}

void UIManager::BringPanelToFront(const std::string& panelId) {
    if (panelId.empty()) return;
    auto it = std::find(m_panelZOrder.begin(), m_panelZOrder.end(), panelId);
    if (it != m_panelZOrder.end()) {
        m_panelZOrder.erase(it);
    }
    m_panelZOrder.push_back(panelId);
}

std::string UIManager::GetTopmostOpenPanelId() const {
    for (auto it = m_panelZOrder.rbegin(); it != m_panelZOrder.rend(); ++it) {
        if (*it == "dev_panel") continue;
        if (IsPanelOpenById(*it)) return *it;
    }
    return "";
}

void UIManager::SetPanelDragOffset(const std::string& panelId, Vector2 offset) {
    if (panelId.empty()) return;
    m_panelOffsets[panelId] = offset;
}

Vector2 UIManager::GetPanelDragOffset(const std::string& panelId) const {
    auto it = m_panelOffsets.find(panelId);
    if (it != m_panelOffsets.end()) return it->second;
    return Vector2{0.0f, 0.0f};
}

void UIManager::ResetAllPanelOffsets() {
    m_panelOffsets.clear();
    m_draggingPanelId.clear();
}

bool UIManager::CloseTopmostUtilityPanel() {
    for (auto it = m_panelZOrder.rbegin(); it != m_panelZOrder.rend(); ++it) {
        const std::string& id = *it;
        if (id == "exit_panel" || id == "dev_panel") continue;
        if (!IsPanelOpenById(id)) continue;
        if (id == "world_map_panel")      CloseWorldMap();
        else if (id == "stats_panel")     m_statsOpen = false;
        else if (id == "skill_panel")     m_skillBookOpen = false;
        else if (id == "inventory_panel") m_inventoryOpen = false;
        else if (id == "quest_log_panel") m_questLogOpen = false;
        else if (id == "shop_panel")      m_shopOpen = false;
        else if (id == "service_panel")   m_serviceOpen = false;
        else if (id == "dialogue_panel")  m_dialogueOpen = false;
        if (m_draggingPanelId == id) m_draggingPanelId.clear();
        return true;
    }
    return false;
}

void UIManager::EnsureOpenPanelsInZOrder() {
    static const char* kAllPanels[] = {
        "dialogue_panel", "shop_panel", "service_panel",
        "inventory_panel", "quest_log_panel", "skill_panel",
        "stats_panel", "world_map_panel", "exit_panel", "dev_panel"
    };
    for (const char* pid : kAllPanels) {
        if (IsPanelOpenById(pid)) {
            if (std::find(m_panelZOrder.begin(), m_panelZOrder.end(), pid) == m_panelZOrder.end()) {
                m_panelZOrder.push_back(pid);
            }
        }
    }
    // Prune closed panels from Z-order & last-rect cache
    m_panelZOrder.erase(
        std::remove_if(m_panelZOrder.begin(), m_panelZOrder.end(),
                       [this](const std::string& id) {
                           if (!IsPanelOpenById(id)) {
                               m_lastPanelRects.erase(id);
                               return true;
                           }
                           return false;
                       }),
        m_panelZOrder.end());
}

bool UIManager::IsPanelInteractive(const std::string& panelId) const {
    if (panelId.empty()) return !m_exitDialogOpen && m_draggingPanelId.empty();
    if (!m_draggingPanelId.empty()) return (m_draggingPanelId == panelId);

    Vector2 mp = GetMousePosition();
    // Walk front-to-back: if any open higher panel covers the cursor, lower panels cannot be clicked.
    for (auto it = m_panelZOrder.rbegin(); it != m_panelZOrder.rend(); ++it) {
        const std::string& id = *it;
        if (!IsPanelOpenById(id)) continue;
        if (id == panelId) return true;
        auto rectIt = m_lastPanelRects.find(id);
        if (rectIt != m_lastPanelRects.end() && CheckCollisionPointRec(mp, rectIt->second)) {
            return false;
        }
    }
    return true;
}

Rectangle UIManager::ApplyDraggablePanelRect(const std::string& panelId, Rectangle baseRect,
                                             float dragBarHeight, float dragBarMaxWidth) {
    auto& gm = GameManager::Get();
    float sw = static_cast<float>(gm.GetScreenWidthPx());
    float sh = static_cast<float>(gm.GetScreenHeightPx());

    Vector2& off = m_panelOffsets[panelId];
    auto clampRect = [&](Rectangle& r) {
        float minX = 6.0f - std::max(0.0f, r.width - 140.0f);
        float maxX = std::max(minX, sw - 140.0f);
        if (r.width <= sw - 12.0f) {
            minX = 6.0f;
            maxX = sw - r.width - 6.0f;
        }
        float minY = 6.0f;
        float maxY = std::max(minY, sh - std::min(r.height, 64.0f) - 6.0f);
        if (r.height <= sh - 12.0f) {
            maxY = sh - r.height - 6.0f;
        }
        r.x = std::clamp(r.x, minX, maxX);
        r.y = std::clamp(r.y, minY, maxY);
    };

    Rectangle rect{baseRect.x + off.x, baseRect.y + off.y, baseRect.width, baseRect.height};
    clampRect(rect);
    off.x = rect.x - baseRect.x;
    off.y = rect.y - baseRect.y;

    Vector2 mp = GetMousePosition();
    float barW = (dragBarMaxWidth > 0.0f) ? std::min(dragBarMaxWidth, rect.width) : rect.width;
    Rectangle dragStrip{rect.x, rect.y, barW, dragBarHeight};

    if (m_draggingPanelId == panelId) {
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            rect.x = mp.x - m_dragGrabOffset.x;
            rect.y = mp.y - m_dragGrabOffset.y;
            clampRect(rect);
            off.x = rect.x - baseRect.x;
            off.y = rect.y - baseRect.y;
        } else {
            m_draggingPanelId.clear();
        }
    } else if (m_draggingPanelId.empty() && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && IsPanelInteractive(panelId)) {
        if (CheckCollisionPointRec(mp, rect)) {
            BringPanelToFront(panelId);
            if (CheckCollisionPointRec(mp, dragStrip)) {
                m_draggingPanelId = panelId;
                m_dragGrabOffset = Vector2{mp.x - rect.x, mp.y - rect.y};
            }
        }
    }

    m_lastPanelRects[panelId] = rect;
    return rect;
}

void UIManager::DrawDragGripIndicator(Rectangle panel, float dragBarHeight, float dragBarMaxWidth) const {
    float barW = (dragBarMaxWidth > 0.0f) ? std::min(dragBarMaxWidth, panel.width) : panel.width;
    Rectangle dragStrip{panel.x + 4.0f, panel.y + 2.0f, std::max(24.0f, barW - 8.0f), std::max(12.0f, dragBarHeight - 4.0f)};
    Vector2 mp = GetMousePosition();
    bool isDragging = (!m_activeRenderPanelId.empty() && m_draggingPanelId == m_activeRenderPanelId);
    bool hover = isDragging || (m_draggingPanelId.empty() && IsPanelInteractive(m_activeRenderPanelId) && CheckCollisionPointRec(mp, dragStrip));
    if (hover) {
        DrawRectangleRounded(dragStrip, 0.25f, 4, Color{174, 48, 40, static_cast<unsigned char>(isDragging ? 34 : 18)});
    }
    // Subtle 3-dot centered top drag handle
    float cx = panel.x + barW * 0.5f;
    float cy = panel.y + 6.5f;
    Color dotCol = hover ? HanjiTheme::kSealRed : Color{130, 110, 86, 140};
    DrawCircle(static_cast<int>(cx - 8.0f), static_cast<int>(cy), 1.8f, dotCol);
    DrawCircle(static_cast<int>(cx), static_cast<int>(cy), 1.8f, dotCol);
    DrawCircle(static_cast<int>(cx + 8.0f), static_cast<int>(cy), 1.8f, dotCol);
}

bool UIManager::IsBlockingGameplayInput() const {
    return m_dialogueOpen || m_shopOpen || m_serviceOpen || m_inventoryOpen || m_questLogOpen || m_skillBookOpen || m_statsOpen || m_worldMapOpen || m_settingsOpen || m_exitDialogOpen ||
           GameManager::Get().Entities().GetMindscapeTrial().awaitingNextDecision;
}

bool UIManager::IsMouseOverDevPanel() const {
    if (!GameManager::Get().IsDevModeEnabled()) return false;
    if (m_draggingPanelId == "dev_panel") return true;
    auto it = m_lastPanelRects.find("dev_panel");
    if (it == m_lastPanelRects.end()) return false;
    return CheckCollisionPointRec(GetMousePosition(), it->second);
}

void UIManager::PushToast(const std::string& text, Color color, float duration) {
    m_toasts.push_back(ToastMessage{text, color, 0.0f, duration});
    if (m_toasts.size() > 4) {
        m_toasts.erase(m_toasts.begin());
    }
}

std::string UIManager::GetCurrentDialogueSpeaker() const {
    if (!m_dialogueTurns.empty() && m_dialogueTurnIdx < m_dialogueTurns.size()) {
        const std::string& sp = m_dialogueTurns[m_dialogueTurnIdx].speaker;
        if (sp == "$PLAYER") {
            return GameManager::Get().Entities().GetPlayer().name;
        }
        if (!sp.empty()) return sp;
    }
    return m_dialogueNpcName;
}

int UIManager::GetCurrentDialoguePortraitArtId() const {
    if (!m_dialogueTurns.empty() && m_dialogueTurnIdx < m_dialogueTurns.size()) {
        const auto& turn = m_dialogueTurns[m_dialogueTurnIdx];
        if (turn.portraitArtId > 0) return turn.portraitArtId;
        const auto& p = GameManager::Get().Entities().GetPlayer();
        const auto& pSpec = GameManager::Get().Data().GetPlayerSpec();
        if (turn.speaker == "$PLAYER" || turn.speaker == p.name || turn.speaker == pSpec.name) {
            return pSpec.anim.idleArtId;
        }
    }
    return m_dialogueDefaultPortraitArtId;
}

bool UIManager::IsDialogueWaitingForChoice() const {
    if (!m_dialogueOpen) return false;
    if (!m_activeHubChoices.empty()) return true;
    if (!m_dialogueTurns.empty() && m_dialogueTurnIdx < m_dialogueTurns.size() &&
        !m_dialogueTurns[m_dialogueTurnIdx].choices.empty()) {
        return true;
    }
    return false;
}

size_t UIManager::GetDialogueChoiceCount() const {
    if (!m_dialogueOpen) return 0;
    if (!m_activeHubChoices.empty()) return m_activeHubChoices.size();
    if (!m_dialogueTurns.empty() && m_dialogueTurnIdx < m_dialogueTurns.size()) {
        return m_dialogueTurns[m_dialogueTurnIdx].choices.size();
    }
    return 0;
}

std::string UIManager::GetDialogueChoiceLabel(size_t idx) const {
    if (!m_dialogueOpen) return "";
    if (!m_activeHubChoices.empty()) {
        return (idx < m_activeHubChoices.size()) ? m_activeHubChoices[idx].label : "";
    }
    if (!m_dialogueTurns.empty() && m_dialogueTurnIdx < m_dialogueTurns.size()) {
        const auto& ch = m_dialogueTurns[m_dialogueTurnIdx].choices;
        return (idx < ch.size()) ? ch[idx].label : "";
    }
    return "";
}

void UIManager::OpenSimpleNpcDialogue(const NpcSpec& npc, bool returnToService) {
    m_serviceOpen = false;
    m_shopOpen = false;
    m_dialogueOpen = true;
    m_dialogueOpenedThisFrame = true;
    m_dialogueNpcId = npc.id;
    m_dialogueNpcName = npc.name;
    m_dialogueDefaultPortraitArtId = npc.artId;
    m_dialogueText = npc.greeting;
    m_dialogueSubtitle.clear();
    m_dialogueQuestId.clear();
    m_dialogueQuestAction = 0;
    m_activeHubChoices.clear();
    m_pendingTalkNpcId.clear();
    m_dialogueReturnToService = returnToService;
    m_dialogueReturnNpcId = returnToService ? npc.id : "";
    m_dialogueTurns.clear();
    m_dialogueTurns.push_back(DialogueTurnSpec{npc.name, npc.artId, npc.greeting, {}});
    m_dialogueTurnIdx = 0;
}

void UIManager::OpenNpcChoiceHub(const NpcSpec& npc, const std::string& ownQuestId,
                                 const std::vector<std::pair<std::string, size_t>>& talkTopics,
                                 bool returnToService) {
    const auto& data = GameManager::Get().Data();
    const auto& quests = GameManager::Get().Quests();
    m_serviceOpen = false;
    m_shopOpen = false;
    m_dialogueOpen = true;
    m_dialogueOpenedThisFrame = true;
    m_dialogueNpcId = npc.id;
    m_dialogueNpcName = npc.name;
    m_dialogueDefaultPortraitArtId = npc.artId;
    m_dialogueText = npc.greeting;
    m_dialogueSubtitle.clear();
    m_dialogueQuestId.clear();
    m_dialogueQuestAction = 0;
    m_pendingTalkNpcId.clear();
    m_dialogueReturnToService = returnToService;
    m_dialogueReturnNpcId = returnToService ? npc.id : "";
    m_dialogueTurns.clear();
    m_dialogueTurns.push_back(DialogueTurnSpec{npc.name, npc.artId, npc.greeting, {}});
    m_dialogueTurnIdx = 0;
    m_activeHubChoices.clear();

    // 1. Selectable quest inquiry topics targeting this NPC
    for (const auto& tp : talkTopics) {
        const QuestSpec* qSpec = data.GetQuestSpec(tp.first);
        if (!qSpec || tp.second >= qSpec->objectives.size()) continue;
        const auto& obj = qSpec->objectives[tp.second];
        std::string topicText = !obj.talkPrompt.empty() ? obj.talkPrompt : obj.targetName;
        RuntimeDialogueChoice ch;
        ch.kind = DialogueChoiceKind::QuestTalkTopic;
        ch.label = data.FormatText("npc.choice_ask_fmt", {topicText});
        ch.questId = tp.first;
        ch.objectiveIndex = tp.second;
        m_activeHubChoices.push_back(std::move(ch));
    }

    // 2. NPC's own quest offer / progress / turn-in if available
    if (!ownQuestId.empty()) {
        if (const QuestSpec* qSpec = data.GetQuestSpec(ownQuestId)) {
            QuestStatus st = quests.GetQuestStatus(ownQuestId);
            std::string fmtKey = "npc.choice_quest_offer_fmt";
            if (st == QuestStatus::ReadyToTurnIn) fmtKey = "npc.choice_quest_ready_fmt";
            else if (st == QuestStatus::Active) fmtKey = "npc.choice_quest_active_fmt";
            RuntimeDialogueChoice ch;
            ch.kind = DialogueChoiceKind::QuestGiverMain;
            ch.label = data.FormatText(fmtKey, {qSpec->title});
            ch.questId = ownQuestId;
            m_activeHubChoices.push_back(std::move(ch));
        }
    }

    // 3. Polite close / farewell option
    RuntimeDialogueChoice closeCh;
    closeCh.kind = DialogueChoiceKind::CloseDialogue;
    closeCh.label = data.GetText("npc.choice_farewell");
    m_activeHubChoices.push_back(std::move(closeCh));
}

void UIManager::OpenTalkObjectiveDialogue(const NpcSpec& npc, const std::string& questId, size_t objIdx, bool returnToService) {
    const auto& data = GameManager::Get().Data();
    const QuestSpec* qSpec = data.GetQuestSpec(questId);
    m_serviceOpen = false;
    m_shopOpen = false;
    m_dialogueOpen = true;
    m_dialogueOpenedThisFrame = true;
    m_dialogueNpcId = npc.id;
    m_dialogueNpcName = npc.name;
    m_dialogueDefaultPortraitArtId = npc.artId;
    m_dialogueQuestId = questId;
    m_dialogueQuestAction = 3; // Finish talk objective on last turn
    m_activeHubChoices.clear();
    m_pendingTalkNpcId = npc.id;
    m_dialogueReturnToService = returnToService;
    m_dialogueReturnNpcId = returnToService ? npc.id : "";
    m_dialogueTurns.clear();
    m_dialogueTurnIdx = 0;
    m_dialogueSubtitle.clear();

    if (qSpec && objIdx < qSpec->objectives.size()) {
        const auto& obj = qSpec->objectives[objIdx];
        if (!obj.talkTurns.empty()) {
            m_dialogueTurns = obj.talkTurns;
        }
        if (!obj.rewardItemId.empty()) {
            if (const ItemSpec* gift = data.GetItemSpec(obj.rewardItemId)) {
                m_dialogueSubtitle = data.FormatText("npc.talk_gift_preview_fmt", {
                    gift->name, std::to_string(std::max(1, obj.rewardItemCount))
                });
            }
        }
    }
    if (m_dialogueTurns.empty()) {
        m_dialogueTurns.push_back(DialogueTurnSpec{npc.name, npc.artId, npc.greeting, {}});
    }
    m_dialogueText = m_dialogueTurns[0].text;
}

void UIManager::OpenQuestDialogueForNpc(const NpcSpec& npc, bool returnToService) {
    const auto& data = GameManager::Get().Data();
    m_serviceOpen = false;
    m_shopOpen = false;
    m_dialogueOpen = true;
    m_dialogueOpenedThisFrame = true;
    m_dialogueNpcId = npc.id;
    m_dialogueNpcName = npc.name;
    m_dialogueDefaultPortraitArtId = npc.artId;
    m_dialogueQuestId.clear();
    m_dialogueQuestAction = 0;
    m_dialogueSubtitle.clear();
    m_activeHubChoices.clear();
    m_pendingTalkNpcId.clear();
    m_dialogueReturnToService = returnToService;
    m_dialogueReturnNpcId = returnToService ? npc.id : "";
    m_dialogueTurns.clear();
    m_dialogueTurnIdx = 0;

    auto& quests = GameManager::Get().Quests();
    std::string qid = quests.FindRelevantQuestForNpc(npc.id);
    if (qid.empty()) {
        m_dialogueText = data.FormatText("npc.all_quests_done", {npc.greeting});
        m_dialogueTurns.push_back(DialogueTurnSpec{npc.name, npc.artId, m_dialogueText, {}});
        return;
    }

    const QuestSpec* qSpec = data.GetQuestSpec(qid);
    if (!qSpec) return;

    m_dialogueQuestId = qid;
    QuestStatus st = quests.GetQuestStatus(qid);
    if (st == QuestStatus::NotStarted) {
        m_dialogueQuestAction = 1;
        if (!qSpec->dialogueOfferTurns.empty()) {
            m_dialogueTurns = qSpec->dialogueOfferTurns;
            m_dialogueSubtitle = data.FormatText("npc.quest_offer_reward_fmt", {
                qSpec->title, std::to_string(qSpec->rewardGold), std::to_string(qSpec->rewardExp)
            });
        } else {
            m_dialogueText = data.FormatText("npc.quest_offer_fmt", {
                qSpec->title, qSpec->dialogueOffer,
                std::to_string(qSpec->rewardGold), std::to_string(qSpec->rewardExp)
            });
            m_dialogueTurns.push_back(DialogueTurnSpec{npc.name, npc.artId, m_dialogueText, {}});
        }
    } else if (st == QuestStatus::Active) {
        m_dialogueQuestAction = 0;
        if (!qSpec->dialogueProgressTurns.empty()) {
            m_dialogueTurns = qSpec->dialogueProgressTurns;
            m_dialogueSubtitle = qSpec->title;
        } else {
            m_dialogueText = data.FormatText("npc.quest_active_fmt", {qSpec->title, qSpec->dialogueProgress});
            m_dialogueTurns.push_back(DialogueTurnSpec{npc.name, npc.artId, m_dialogueText, {}});
        }
    } else if (st == QuestStatus::ReadyToTurnIn) {
        m_dialogueQuestAction = 2;
        if (!qSpec->dialogueCompleteTurns.empty()) {
            m_dialogueTurns = qSpec->dialogueCompleteTurns;
            m_dialogueSubtitle = qSpec->title;
        } else {
            m_dialogueText = data.FormatText("npc.quest_ready_fmt", {qSpec->title, qSpec->dialogueComplete});
            m_dialogueTurns.push_back(DialogueTurnSpec{npc.name, npc.artId, m_dialogueText, {}});
        }
    }
    if (!m_dialogueTurns.empty()) {
        m_dialogueText = m_dialogueTurns[0].text;
    }
}

bool UIManager::SelectDialogueChoice(size_t idx) {
    if (!m_dialogueOpen) return false;
    auto& gm = GameManager::Get();

    // 1. Hub topic selection
    if (!m_activeHubChoices.empty()) {
        if (idx >= m_activeHubChoices.size()) return false;
        RuntimeDialogueChoice chosen = m_activeHubChoices[idx];
        const NpcSpec* npc = gm.Data().GetNpcSpec(m_dialogueNpcId);
        bool retSvc = m_dialogueReturnToService;
        std::string retNpcId = m_dialogueReturnNpcId;
        m_activeHubChoices.clear();

        if (chosen.kind == DialogueChoiceKind::QuestTalkTopic && npc) {
            OpenTalkObjectiveDialogue(*npc, chosen.questId, chosen.objectiveIndex, retSvc);
            return true;
        }
        if (chosen.kind == DialogueChoiceKind::QuestGiverMain && npc) {
            OpenQuestDialogueForNpc(*npc, retSvc);
            return true;
        }
        // CloseDialogue
        m_dialogueOpen = false;
        m_dialogueTurns.clear();
        m_dialogueTurnIdx = 0;
        if (retSvc && !retNpcId.empty()) {
            if (const NpcSpec* rNpc = gm.Data().GetNpcSpec(retNpcId)) {
                if (rNpc->role == "shop") { m_shopOpen = true; m_activeShopNpcId = rNpc->id; }
                else if (rNpc->role == "innkeeper" || rNpc->role == "blacksmith" || rNpc->role == "dosa") {
                    m_serviceOpen = true; m_activeServiceNpcId = rNpc->id;
                }
            }
        }
        return true;
    }

    // 2. Per-turn interactive reply choice
    if (!m_dialogueTurns.empty() && m_dialogueTurnIdx < m_dialogueTurns.size()) {
        auto& curTurn = m_dialogueTurns[m_dialogueTurnIdx];
        if (idx >= curTurn.choices.size()) return false;
        DialogueReplyChoiceSpec chosen = curTurn.choices[idx];
        curTurn.choices.clear(); // Consumed

        if (!chosen.replyTurns.empty()) {
            std::vector<DialogueTurnSpec> inserted;
            inserted.reserve(chosen.replyTurns.size());
            for (const auto& line : chosen.replyTurns) {
                inserted.push_back(DialogueTurnSpec{line.speaker, line.portraitArtId, line.text, {}});
            }
            m_dialogueTurns.insert(
                m_dialogueTurns.begin() + static_cast<std::ptrdiff_t>(m_dialogueTurnIdx + 1),
                inserted.begin(), inserted.end());
            ++m_dialogueTurnIdx;
            m_dialogueText = m_dialogueTurns[m_dialogueTurnIdx].text;
            m_dialogueOpenedThisFrame = true;
            return true;
        }
        AdvanceDialogueTurn();
        return true;
    }
    return false;
}

void UIManager::AdvanceDialogueTurn() {
    if (!m_dialogueOpen) return;
    if (IsDialogueWaitingForChoice()) return; // Require explicit choice selection
    auto& gm = GameManager::Get();

    if (!IsDialogueOnLastTurn()) {
        ++m_dialogueTurnIdx;
        if (m_dialogueTurnIdx < m_dialogueTurns.size()) {
            m_dialogueText = m_dialogueTurns[m_dialogueTurnIdx].text;
        }
        return;
    }

    auto finishAndClose = [&]() {
        bool retSvc = m_dialogueReturnToService;
        std::string retNpcId = m_dialogueReturnNpcId;
        m_dialogueOpen = false;
        m_dialogueTurns.clear();
        m_dialogueTurnIdx = 0;
        m_dialogueSubtitle.clear();
        m_dialogueNpcId.clear();
        m_activeHubChoices.clear();
        m_pendingTalkNpcId.clear();
        m_dialogueReturnToService = false;
        m_dialogueReturnNpcId.clear();
        if (retSvc && !retNpcId.empty()) {
            if (const NpcSpec* npc = gm.Data().GetNpcSpec(retNpcId)) {
                if (npc->role == "shop") {
                    m_shopOpen = true;
                    m_activeShopNpcId = npc->id;
                } else if (npc->role == "innkeeper" || npc->role == "blacksmith" || npc->role == "dosa") {
                    m_serviceOpen = true;
                    m_activeServiceNpcId = npc->id;
                }
            }
        }
    };

    if (m_dialogueQuestAction == 1) {
        gm.Quests().AcceptQuest(m_dialogueQuestId);
        finishAndClose();
    } else if (m_dialogueQuestAction == 2) {
        const QuestSpec* qSpec = gm.Data().GetQuestSpec(m_dialogueQuestId);
        if (qSpec && qSpec->choices.size() >= 2) {
            // Require explicit click on moral choice buttons
            return;
        }
        gm.Quests().CompleteQuest(m_dialogueQuestId);
        finishAndClose();
    } else if (m_dialogueQuestAction == 3) {
        if (!m_pendingTalkNpcId.empty()) {
            gm.Quests().NotifyNpcTalkedForQuest(m_dialogueQuestId, m_pendingTalkNpcId);
        }
        finishAndClose();
    } else {
        finishAndClose();
    }
}

void UIManager::InteractWithNpc(const NpcSpec& npc) {
    CloseAllPanels();
    const auto& data = GameManager::Get().Data();
    auto& quests = GameManager::Get().Quests();

    // Partition active "talk" objectives targeting this NPC into interactive (prompt/turns) vs legacy instant-complete
    auto allTalks = quests.FindAllActiveTalkObjectives(npc.id);
    std::vector<std::pair<std::string, size_t>> interactiveTalks;
    bool hasExplicitTalkPrompt = false;
    for (const auto& ref : allTalks) {
        const QuestSpec* tq = data.GetQuestSpec(ref.questId);
        if (!tq || ref.objectiveIndex >= tq->objectives.size()) continue;
        const auto& obj = tq->objectives[ref.objectiveIndex];
        if (!obj.talkPrompt.empty() || !obj.talkTurns.empty()) {
            interactiveTalks.emplace_back(ref.questId, ref.objectiveIndex);
            if (!obj.talkPrompt.empty()) hasExplicitTalkPrompt = true;
        } else {
            // Legacy talk objectives without talk_prompt/talk_turns advance immediately
            quests.NotifyNpcTalkedForQuest(ref.questId, npc.id);
        }
    }

    std::string ownQuestId = quests.FindRelevantQuestForNpc(npc.id);
    bool shouldOpenChoiceHub = hasExplicitTalkPrompt ||
                               (interactiveTalks.size() >= 2) ||
                               (!interactiveTalks.empty() && !ownQuestId.empty());

    if (npc.role == "healer") {
        auto& player = GameManager::Get().Entities().GetPlayerMutable();
        player.hp = player.maxHp;
        player.mp = static_cast<float>(player.maxMp);
        player.energy = static_cast<float>(player.maxEnergy);
        PushToast(data.FormatText("toast.healer_blessing", {npc.name}), LIME, 2.4f);
        GameManager::Get().Save().TriggerAutoSave();

        if (shouldOpenChoiceHub) {
            OpenNpcChoiceHub(npc, ownQuestId, interactiveTalks, false);
        } else if (!interactiveTalks.empty()) {
            OpenTalkObjectiveDialogue(npc, interactiveTalks[0].first, interactiveTalks[0].second, false);
        } else if (!ownQuestId.empty()) {
            OpenQuestDialogueForNpc(npc, false);
        } else {
            OpenSimpleNpcDialogue(npc, false);
        }
        return;
    }

    if (npc.role == "shop") {
        // Shop NPC opens Shop UI (which also provides an inline [의뢰 대화하기] / [대화하기] button)
        m_shopOpen = true;
        m_activeShopNpcId = npc.id;
        return;
    }

    if (npc.role == "blacksmith" || npc.role == "innkeeper" || npc.role == "dosa") {
        // Service/Innkeeper NPC opens Service UI (which ALSO provides [의뢰 대화하기 (!)] / [대화하기] button!)
        m_serviceOpen = true;
        m_activeServiceNpcId = npc.id;
        return;
    }

    // Quest NPC: open interactive choice hub when explicit talk_prompt or multiple dialogue topics exist
    if (shouldOpenChoiceHub) {
        OpenNpcChoiceHub(npc, ownQuestId, interactiveTalks, false);
        return;
    }

    if (!interactiveTalks.empty()) {
        OpenTalkObjectiveDialogue(npc, interactiveTalks[0].first, interactiveTalks[0].second, false);
        return;
    }

    // Standard Quest NPC dialogue flow
    OpenQuestDialogueForNpc(npc, false);
}

void UIManager::UpdateLobbyNameInput(float dt) {
    m_cursorBlinkTimer += dt;
    if (!m_nameInputFocused) return;

    if (IsKeyPressed(KEY_ESCAPE)) {
        m_nameInputFocused = false;
        return;
    }

    if (IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) {
        PopLastUtf8Char(m_lobbyPlayerName);
    }

    bool added = false;
    while (int cp = GetCharPressed()) {
        if (cp < 32) continue;
        if (CountUtf8Chars(m_lobbyPlayerName) >= 14) break;
        int byteSize = 0;
        const char* utf8 = CodepointToUTF8(cp, &byteSize);
        if (utf8 && byteSize > 0) {
            m_lobbyPlayerName.append(utf8, static_cast<size_t>(byteSize));
            added = true;
        }
    }
    if (added) {
        GameManager::Get().Resources().EnsureGlyphsForText(m_lobbyPlayerName);
    }
}

void UIManager::Update(float dt) {
    // Update toast timers
    for (auto it = m_toasts.begin(); it != m_toasts.end();) {
        it->timer += dt;
        if (it->timer >= it->duration) it = m_toasts.erase(it);
        else ++it;
    }

    auto& gm = GameManager::Get();
    auto& input = gm.Input();

    // Top-level Unified ESC System Menu (keeps utility panels usable on top, ESC pops topmost first!)
    if (m_exitDialogOpen) {
        if (m_waitingRebind) {
            if (IsKeyPressed(KEY_ESCAPE)) {
                m_waitingRebind = false;
                return;
            }
            int key = GetKeyPressed();
            if (key > 0 && InputManager::IsBindableKey(key)) {
                input.SetPrimaryKey(m_rebindTargetAction, key, true);
                m_waitingRebind = false;
                PushToast(gm.Data().GetText("toast.keybind_saved"), LIME, 2.0f);
            }
            return;
        }
        if (IsKeyPressed(KEY_ESCAPE)) {
            if (CloseTopmostUtilityPanel()) {
                return;
            }
            CloseExitDialog();
            return;
        }
        if (gm.GetScreen() == GameScreen::Playing) {
            if (input.IsActionPressed(InputAction::CharacterStats)) {
                if (m_statsOpen && GetTopmostOpenPanelId() == "stats_panel") m_statsOpen = false;
                else OpenUtilityPanelFromSystemMenu("stats_panel");
                return;
            }
            if (input.IsActionPressed(InputAction::SkillBook)) {
                if (m_skillBookOpen && GetTopmostOpenPanelId() == "skill_panel") m_skillBookOpen = false;
                else OpenUtilityPanelFromSystemMenu("skill_panel");
                return;
            }
            if (input.IsActionPressed(InputAction::Inventory)) {
                if (m_inventoryOpen && GetTopmostOpenPanelId() == "inventory_panel") m_inventoryOpen = false;
                else OpenUtilityPanelFromSystemMenu("inventory_panel");
                return;
            }
            if (input.IsActionPressed(InputAction::QuestLog)) {
                if (m_questLogOpen && GetTopmostOpenPanelId() == "quest_log_panel") m_questLogOpen = false;
                else OpenUtilityPanelFromSystemMenu("quest_log_panel");
                return;
            }
            if (input.IsActionPressed(InputAction::WorldMap)) {
                if (m_worldMapOpen && GetTopmostOpenPanelId() == "world_map_panel") CloseWorldMap();
                else OpenUtilityPanelFromSystemMenu("world_map_panel");
                return;
            }
        }
        if (input.IsActionPressed(InputAction::Settings)) {
            if (m_systemMenuTab == 1 && GetTopmostOpenPanelId() == "exit_panel") CloseExitDialog();
            else {
                m_systemMenuTab = 1;
                BringPanelToFront("exit_panel");
            }
            return;
        }
        return;
    }

    // Legacy standalone Settings panel fallback (routes cleanly if opened directly)
    if (m_settingsOpen) {
        m_settingsOpen = false;
        OpenSystemMenu(1);
        return;
    }

    if (gm.GetScreen() == GameScreen::Title) {
        bool wasFocused = m_nameInputFocused;
        UpdateLobbyNameInput(dt);
        if (!wasFocused && IsKeyPressed(KEY_ESCAPE)) {
            OpenSystemMenu(0);
        }
        return;
    }

    if (gm.GetScreen() != GameScreen::Playing) return;

    if (IsKeyPressed(KEY_ESCAPE)) {
        if (m_dialogueOpen || m_shopOpen || m_serviceOpen || m_inventoryOpen || m_questLogOpen || m_skillBookOpen || m_statsOpen || m_worldMapOpen || m_settingsOpen) {
            CloseAllPanels();
        } else {
            OpenSystemMenu(0);
        }
        return;
    }

    if (!m_dialogueOpen && !m_shopOpen && !m_serviceOpen) {
        if (input.IsActionPressed(InputAction::Inventory)) {
            m_inventoryOpen = !m_inventoryOpen;
            if (m_inventoryOpen) { m_questLogOpen = false; m_skillBookOpen = false; m_statsOpen = false; m_worldMapOpen = false; m_settingsOpen = false; BringPanelToFront("inventory_panel"); }
        }
        if (input.IsActionPressed(InputAction::QuestLog)) {
            m_questLogOpen = !m_questLogOpen;
            if (m_questLogOpen) { m_inventoryOpen = false; m_skillBookOpen = false; m_statsOpen = false; m_worldMapOpen = false; m_settingsOpen = false; BringPanelToFront("quest_log_panel"); }
        }
        if (input.IsActionPressed(InputAction::SkillBook)) {
            m_skillBookOpen = !m_skillBookOpen;
            if (m_skillBookOpen) { m_inventoryOpen = false; m_questLogOpen = false; m_statsOpen = false; m_worldMapOpen = false; m_settingsOpen = false; BringPanelToFront("skill_panel"); }
        }
        if (input.IsActionPressed(InputAction::CharacterStats)) {
            m_statsOpen = !m_statsOpen;
            if (m_statsOpen) { m_inventoryOpen = false; m_questLogOpen = false; m_skillBookOpen = false; m_worldMapOpen = false; m_settingsOpen = false; BringPanelToFront("stats_panel"); }
        }
        if (input.IsActionPressed(InputAction::WorldMap)) {
            if (m_worldMapOpen) CloseWorldMap();
            else OpenWorldMap(false);
        }
        if (input.IsActionPressed(InputAction::Settings)) {
            CloseAllPanels();
            OpenSystemMenu(1);
        }
    }

    // Quick keyboard choice selection (1..4) or turn advance inside multi-turn dialogue
    bool openedJustNow = m_dialogueOpenedThisFrame;
    m_dialogueOpenedThisFrame = false;
    if (m_dialogueOpen && !openedJustNow) {
        if (IsDialogueWaitingForChoice()) {
            static constexpr int kChoiceKeys[4] = {KEY_ONE, KEY_TWO, KEY_THREE, KEY_FOUR};
            size_t cnt = std::min<size_t>(4, GetDialogueChoiceCount());
            for (size_t ci = 0; ci < cnt; ++ci) {
                if (IsKeyPressed(kChoiceKeys[ci])) {
                    SelectDialogueChoice(ci);
                    break;
                }
            }
        } else if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE) || input.IsActionPressed(InputAction::Interact)) {
            AdvanceDialogueTurn();
        }
    }
}

void UIManager::DrawHanjiPanel(Rectangle rect, Color bg, Color border, bool scrollEnds) const {
    // Soft ink drop shadow
    DrawRectangleRounded(Rectangle{rect.x + 4.0f, rect.y + 5.0f, rect.width, rect.height},
                         0.04f, 6, Color{24, 18, 12, 78});

    // Main Hanji rice-paper body
    DrawRectangleRounded(rect, 0.04f, 6, bg);

    // Subtle horizontal handmade Hanji paper fiber lines
    Color grainCol{
        static_cast<unsigned char>(std::max(0, static_cast<int>(bg.r) - 20)),
        static_cast<unsigned char>(std::max(0, static_cast<int>(bg.g) - 22)),
        static_cast<unsigned char>(std::max(0, static_cast<int>(bg.b) - 26)),
        static_cast<unsigned char>(std::min(48, static_cast<int>(bg.a) / 5))
    };
    for (float gy = rect.y + 8.0f; gy < rect.y + rect.height - 6.0f; gy += 9.0f) {
        DrawLineEx(Vector2{rect.x + 6.0f, gy}, Vector2{rect.x + rect.width - 6.0f, gy}, 1.0f, grainCol);
    }

    // Outer ink/wood border + recessed inner Changsal hairline
    DrawRectangleRoundedLinesEx(rect, 0.04f, 6, 2.0f, border);
    if (rect.width > 24.0f && rect.height > 24.0f) {
        Rectangle inner{rect.x + 4.5f, rect.y + 4.5f, rect.width - 9.0f, rect.height - 9.0f};
        Color innerCol{156, 132, 96, static_cast<unsigned char>(std::min(210, static_cast<int>(border.a)))};
        DrawRectangleLinesEx(inner, 1.0f, innerCol);

        // Traditional Joseon corner L-brackets (창살 모서리 장식)
        float k = std::min(12.0f, std::min(rect.width, rect.height) * 0.18f);
        float x0 = rect.x + 4.0f, y0 = rect.y + 4.0f;
        float x1 = rect.x + rect.width - 4.0f, y1 = rect.y + rect.height - 4.0f;
        DrawLineEx(Vector2{x0, y0 + k}, Vector2{x0, y0}, 2.0f, border);
        DrawLineEx(Vector2{x0, y0}, Vector2{x0 + k, y0}, 2.0f, border);
        DrawLineEx(Vector2{x1 - k, y0}, Vector2{x1, y0}, 2.0f, border);
        DrawLineEx(Vector2{x1, y0}, Vector2{x1, y0 + k}, 2.0f, border);
        DrawLineEx(Vector2{x0, y1 - k}, Vector2{x0, y1}, 2.0f, border);
        DrawLineEx(Vector2{x0, y1}, Vector2{x0 + k, y1}, 2.0f, border);
        DrawLineEx(Vector2{x1 - k, y1}, Vector2{x1, y1}, 2.0f, border);
        DrawLineEx(Vector2{x1, y1}, Vector2{x1, y1 - k}, 2.0f, border);
    }

    // Optional left & right wooden scroll rollers with brass caps (두루마리 축봉)
    if (scrollEnds) {
        const float rodW = 10.0f;
        const float capH = 9.0f;
        Color woodDark{64, 44, 28, 255};
        Color woodHi{108, 76, 48, 255};
        Color brass{198, 156, 68, 255};
        Color outline{34, 24, 16, 255};
        for (float rx : {rect.x - rodW + 2.0f, rect.x + rect.width - 2.0f}) {
            Rectangle rod{rx, rect.y - 5.0f, rodW, rect.height + 10.0f};
            DrawRectangleRounded(rod, 0.35f, 4, woodDark);
            DrawRectangle(static_cast<int>(rx + 2), static_cast<int>(rod.y + capH), 3,
                          static_cast<int>(rod.height - capH * 2), woodHi);
            DrawRectangleRoundedLinesEx(rod, 0.35f, 4, 1.5f, outline);
            // Brass top & bottom endcaps
            DrawRectangleRounded(Rectangle{rx - 1.0f, rod.y - 3.0f, rodW + 2.0f, capH}, 0.3f, 4, brass);
            DrawRectangleRoundedLinesEx(Rectangle{rx - 1.0f, rod.y - 3.0f, rodW + 2.0f, capH}, 0.3f, 4, 1.0f, outline);
            DrawRectangleRounded(Rectangle{rx - 1.0f, rod.y + rod.height - capH + 3.0f, rodW + 2.0f, capH}, 0.3f, 4, brass);
            DrawRectangleRoundedLinesEx(Rectangle{rx - 1.0f, rod.y + rod.height - capH + 3.0f, rodW + 2.0f, capH}, 0.3f, 4, 1.0f, outline);
        }
    }
}

void UIManager::DrawHanjiCard(Rectangle rect, bool highlighted, Color borderColor) const {
    Color fill = highlighted ? Color{250, 242, 222, 255} : Color{232, 220, 194, 255};
    DrawRectangleRounded(rect, 0.08f, 4, fill);
    DrawLineEx(Vector2{rect.x + 3.0f, rect.y + 1.5f}, Vector2{rect.x + rect.width - 3.0f, rect.y + 1.5f},
               1.0f, Color{255, 250, 236, 175});
    DrawRectangleRoundedLinesEx(rect, 0.08f, 4, highlighted ? 1.8f : 1.0f, borderColor);
}

void UIManager::DrawSealBadge(Rectangle rect, const std::string& label, Color sealColor, float fontSize) const {
    DrawRectangleRounded(rect, 0.16f, 4, sealColor);
    DrawRectangleRoundedLinesEx(rect, 0.16f, 4, 1.5f, Color{96, 22, 18, 255});
    if (rect.width > 8.0f && rect.height > 8.0f) {
        DrawRectangleLinesEx(Rectangle{rect.x + 2.5f, rect.y + 2.5f, rect.width - 5.0f, rect.height - 5.0f},
                             1.0f, Color{252, 236, 214, 175});
    }
    const auto& res = GameManager::Get().Resources();
    res.DrawTextKRFit(label, rect.x + 3.0f, rect.y + (rect.height - fontSize) * 0.5f,
                      std::max(10.0f, rect.width - 6.0f), fontSize, Color{252, 246, 232, 255}, 9.0f, 1);
}

void UIManager::DrawInkMeter(Rectangle rect, float ratio, Color fillCol, Color trackCol, const std::string& label,
                             float fontSize, int shieldOverlay, int maxVal) const {
    float clamped = std::clamp(ratio, 0.0f, 1.0f);
    DrawRectangleRounded(rect, 0.2f, 4, trackCol);
    if (clamped > 0.001f) {
        Rectangle fillR{rect.x + 1.0f, rect.y + 1.0f, std::max(2.0f, (rect.width - 2.0f) * clamped), rect.height - 2.0f};
        DrawRectangleRounded(fillR, 0.2f, 4, fillCol);
        // Subtle brush highlight along upper edge
        DrawLineEx(Vector2{fillR.x + 2.0f, fillR.y + 2.0f},
                   Vector2{fillR.x + std::max(2.0f, fillR.width - 2.0f), fillR.y + 2.0f},
                   1.5f, Color{255, 248, 230, 85});
    }
    if (shieldOverlay > 0 && maxVal > 0) {
        float shRatio = std::clamp(static_cast<float>(shieldOverlay) / static_cast<float>(maxVal), 0.0f, 1.0f);
        DrawRectangleRounded(Rectangle{rect.x + 1.0f, rect.y + 1.0f, (rect.width - 2.0f) * shRatio, rect.height - 2.0f},
                             0.2f, 4, Color{96, 206, 224, 145});
    }
    DrawRectangleRoundedLinesEx(rect, 0.2f, 4, 1.2f, Color{56, 44, 32, 220});

    if (!label.empty()) {
        const auto& res = GameManager::Get().Resources();
        res.DrawTextKRFit(label, rect.x + 6.0f, rect.y + (rect.height - fontSize) * 0.5f,
                          std::max(24.0f, rect.width - 12.0f), fontSize, Color{254, 250, 240, 255}, 9.5f, 0);
    }
}

void UIManager::DrawSumukhwaBackdrop(int sw, int sh, Color topCol, Color bottomCol) const {
    // Aged Hanji sky gradient
    DrawRectangleGradientV(0, 0, sw, sh, topCol, bottomCol);

    // Subtle handmade paper grain across screen
    for (int y = 0; y < sh; y += 12) {
        DrawLine(0, y, sw, y, Color{150, 134, 108, 18});
    }

    // Distant pale sumi-e ink mountain range (원경 수묵산)
    Color farInk{146, 140, 128, 72};
    DrawTriangle(Vector2{-40, (float)sh}, Vector2{460, (float)sh}, Vector2{210, sh * 0.44f}, farInk);
    DrawTriangle(Vector2{240, (float)sh}, Vector2{860, (float)sh}, Vector2{560, sh * 0.38f}, farInk);
    DrawTriangle(Vector2{680, (float)sh}, Vector2{(float)sw + 60, (float)sh}, Vector2{1010, sh * 0.42f}, farInk);

    // Misty morning clouds band (수묵 안개)
    DrawRectangleGradientV(0, static_cast<int>(sh * 0.50f), sw, static_cast<int>(sh * 0.22f),
                           Color{242, 234, 214, 115}, Color{242, 234, 214, 0});

    // Closer darker ink mountain peaks (근경 먹산)
    Color nearInk{76, 70, 62, 105};
    DrawTriangle(Vector2{-60, (float)sh}, Vector2{380, (float)sh}, Vector2{120, sh * 0.58f}, nearInk);
    DrawTriangle(Vector2{840, (float)sh}, Vector2{(float)sw + 80, (float)sh}, Vector2{1140, sh * 0.54f}, nearInk);

    // Subtle red seal sun/moon emblem behind top sprite
    DrawCircle(sw / 2, 118, 66.0f, Color{186, 62, 50, 32});
    DrawCircleLines(sw / 2, 118, 66.0f, Color{168, 56, 46, 75});

    // Outer decorative scroll frame around screen perimeter
    DrawRectangleLinesEx(Rectangle{12.0f, 12.0f, sw - 24.0f, sh - 24.0f}, 2.0f, Color{84, 66, 46, 155});
    DrawRectangleLinesEx(Rectangle{18.0f, 18.0f, sw - 36.0f, sh - 36.0f}, 1.0f, Color{148, 124, 92, 130});
}

bool UIManager::DrawButton(Rectangle rect, const std::string& label, Color bg, Color hoverBg, bool ignoreExitModal) const {
    bool blocked = false;
    if (!m_activeRenderPanelId.empty()) {
        blocked = !IsPanelInteractive(m_activeRenderPanelId) || !m_draggingPanelId.empty();
    } else {
        blocked = (m_exitDialogOpen && !ignoreExitModal) || !m_draggingPanelId.empty();
    }
    Vector2 mp = GetMousePosition();
    bool hover = !blocked && CheckCollisionPointRec(mp, rect);
    DrawRectangleRounded(Rectangle{rect.x + 1.5f, rect.y + 2.0f, rect.width, rect.height}, 0.16f, 6, Color{34, 26, 18, 68});
    DrawRectangleRounded(rect, 0.16f, 6, hover ? hoverBg : bg);
    DrawRectangleRoundedLinesEx(rect, 0.16f, 6, 1.5f, Color{54, 38, 24, 235});
    if (rect.width > 12.0f && rect.height > 12.0f) {
        DrawRectangleLinesEx(Rectangle{rect.x + 2.5f, rect.y + 2.5f, rect.width - 5.0f, rect.height - 5.0f},
                             1.0f, Color{248, 236, 206, 85});
    }

    const auto& res = GameManager::Get().Resources();
    res.DrawTextKRFit(label, rect.x + 6.0f, rect.y + (rect.height - 16.0f) * 0.5f,
                      std::max(12.0f, rect.width - 12.0f), 16.0f, Color{252, 246, 234, 255}, 10.5f, 1);

    bool clicked = hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    if (clicked) {
        GameManager::Get().Audio().PlaySfx("sfx_ui_click");
    }
    return clicked;
}

bool UIManager::DrawMiniButton(Rectangle rect, const std::string& label, Color bg, Color hoverBg, float fontSize) const {
    bool blocked = false;
    if (!m_activeRenderPanelId.empty()) {
        blocked = !IsPanelInteractive(m_activeRenderPanelId) || !m_draggingPanelId.empty();
    } else {
        blocked = m_exitDialogOpen || !m_draggingPanelId.empty();
    }
    Vector2 mp = GetMousePosition();
    bool hover = !blocked && CheckCollisionPointRec(mp, rect);
    DrawRectangleRounded(rect, 0.18f, 4, hover ? hoverBg : bg);
    DrawRectangleRoundedLinesEx(rect, 0.18f, 4, 1.0f, Color{95, 108, 134, 210});

    const auto& res = GameManager::Get().Resources();
    float padX = 3.0f;
    float fitW = std::max(8.0f, rect.width - padX * 2.0f);
    res.DrawTextKRFit(label, rect.x + padX, rect.y + (rect.height - fontSize) * 0.5f,
                      fitW, fontSize, Color{248, 244, 232, 255}, 9.0f, 1);

    bool clicked = hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    if (clicked) {
        GameManager::Get().Audio().PlaySfx("sfx_ui_click");
    }
    return clicked;
}

void UIManager::RenderTitleScreen() {
    auto& gm = GameManager::Get();
    const auto& res = gm.Resources();
    const auto& data = gm.Data();
    const auto& lobby = data.GetUILayout().lobby;
    int sw = gm.GetScreenWidthPx();
    int sh = gm.GetScreenHeightPx();

    DrawSumukhwaBackdrop(sw, sh, lobby.bgTopColor, lobby.bgBottomColor);

    auto resolveElemText = [&](const LobbyElementSpec& e) -> std::string {
        if (!e.text.empty()) return e.text;
        if (!e.textKey.empty()) return data.GetText(e.textKey);
        return "";
    };

    bool clickedInsideNameBox = false;
    bool modalOpen = m_settingsOpen || m_exitDialogOpen || m_updateNoticeModalOpen;
    bool mousePressed = !modalOpen && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    Vector2 mp = GetMousePosition();

    for (const auto& elem : lobby.elements) {
        if (!elem.visible) continue;
        Rectangle r{elem.x, elem.y, elem.width, elem.height};

        if (elem.type == "sprite") {
            const Texture2D& tex = res.GetTexture(elem.artId);
            float srcW = (elem.frameW > 0) ? static_cast<float>(elem.frameW) : static_cast<float>(tex.width);
            float srcH = (elem.frameH > 0) ? static_cast<float>(elem.frameH) : static_cast<float>(tex.height);
            DrawTexturePro(tex, Rectangle{0, 0, srcW, srcH}, r, Vector2{0, 0}, 0.0f, elem.color);
        } else if (elem.type == "panel") {
            DrawHanjiPanel(r, elem.bgColor, elem.borderColor, false);
        } else if (elem.type == "text") {
            std::string txt = resolveElemText(elem);
            int alignCode = (elem.align == "center") ? 1 : (elem.align == "right" ? 2 : 0);
            res.DrawTextKRFit(txt, r.x, r.y, r.width, elem.fontSize, elem.color, 11.0f, alignCode);
        } else if (elem.type == "guide_card") {
            DrawHanjiPanel(r, elem.bgColor, elem.borderColor, true);
            float lineY = r.y + 16.0f;
            float stepY = elem.textKeys.empty() ? 28.0f
                : std::max(22.0f, (r.height - 24.0f) / static_cast<float>(elem.textKeys.size()));
            for (size_t i = 0; i < elem.textKeys.size(); ++i) {
                Color lineCol = elem.color;
                if (i == 3) lineCol = HanjiTheme::kIndigo;
                else if (i >= 4) lineCol = HanjiTheme::kJade;
                res.DrawTextKRFit(data.GetText(elem.textKeys[i]), r.x + 20.0f, lineY,
                                  std::max(60.0f, r.width - 40.0f), elem.fontSize, lineCol, 10.5f, 0);
                lineY += stepY;
            }
        } else if (elem.type == "name_input") {
            std::string lbl = resolveElemText(elem);
            float lblW = res.MeasureTextKR(lbl, elem.fontSize);
            Rectangle inputBox{r.x + lblW + 14.0f, r.y + 5.0f, std::max(140.0f, r.width - lblW - 22.0f), r.height - 10.0f};

            DrawHanjiPanel(r, Color{238, 228, 204, 240}, HanjiTheme::kBorder, false);
            res.DrawTextKR(lbl, r.x + 12.0f, r.y + (r.height - elem.fontSize) * 0.5f, elem.fontSize, HanjiTheme::kSealRed);

            Color boxBorder = m_nameInputFocused ? HanjiTheme::kSealRed : elem.borderColor;
            DrawRectangleRounded(inputBox, 0.12f, 6, elem.bgColor);
            DrawRectangleRoundedLinesEx(inputBox, 0.12f, 6, m_nameInputFocused ? 2.0f : 1.4f, boxBorder);

            float textMaxW = std::max(40.0f, inputBox.width - 20.0f);
            if (m_lobbyPlayerName.empty()) {
                res.DrawTextKRFit(data.GetText("title.name_placeholder"),
                                  inputBox.x + 10.0f, inputBox.y + (inputBox.height - elem.fontSize) * 0.5f,
                                  textMaxW, elem.fontSize, HanjiTheme::kInkMuted, 11.0f, 0);
            } else {
                res.DrawTextKRFit(m_lobbyPlayerName,
                                  inputBox.x + 10.0f, inputBox.y + (inputBox.height - elem.fontSize) * 0.5f,
                                  textMaxW, elem.fontSize, elem.color, 11.0f, 0);
            }

            if (m_nameInputFocused && static_cast<int>(m_cursorBlinkTimer * 2.2f) % 2 == 0) {
                float cw = std::min(textMaxW, res.MeasureTextKR(m_lobbyPlayerName, elem.fontSize));
                float cx = inputBox.x + 11.0f + cw;
                DrawLineEx(Vector2{cx, inputBox.y + 6.0f}, Vector2{cx, inputBox.y + inputBox.height - 6.0f}, 2.0f, HanjiTheme::kSealRed);
            }

            if (mousePressed && CheckCollisionPointRec(mp, r)) {
                m_nameInputFocused = true;
                clickedInsideNameBox = true;
            }
        } else if (elem.type == "button") {
            std::string label = resolveElemText(elem);
            bool disabled = (elem.action == "continue_game" && !gm.Save().HasAnySaveFile());
            bool hover = !modalOpen && !disabled && CheckCollisionPointRec(mp, r);
            Color bgCol = disabled ? Color{178, 168, 148, 210} : (hover ? elem.hoverColor : elem.bgColor);
            Color bdCol = disabled ? Color{128, 118, 100, 200} : elem.borderColor;
            Color txtCol = disabled ? Color{112, 102, 86, 220} : elem.color;

            DrawRectangleRounded(Rectangle{r.x + 2.0f, r.y + 3.0f, r.width, r.height}, 0.16f, 6, Color{34, 26, 18, 72});
            DrawRectangleRounded(r, 0.16f, 6, bgCol);
            DrawRectangleRoundedLinesEx(r, 0.16f, 6, 1.8f, bdCol);
            if (!disabled) {
                DrawRectangleLinesEx(Rectangle{r.x + 3.0f, r.y + 3.0f, r.width - 6.0f, r.height - 6.0f},
                                     1.0f, Color{252, 240, 212, 100});
            }
            res.DrawTextKRFit(label, r.x + 6.0f, r.y + (r.height - elem.fontSize) * 0.5f,
                              std::max(20.0f, r.width - 12.0f), elem.fontSize, txtCol, 11.0f, 1);
            if (!disabled && hover && mousePressed) {
                gm.Audio().PlaySfx("sfx_ui_click");
                if (elem.action == "start_game") {
                    gm.StartNewGame();
                } else if (elem.action == "continue_game") {
                    // Always open the full Save/Load slot selector so the player can inspect & choose any slot
                    OpenSystemMenu(0);
                } else if (elem.action == "open_settings") {
                    OpenSystemMenu(1);
                }
            }
        }
    }

    if (mousePressed && !clickedInsideNameBox) {
        m_nameInputFocused = false;
    }

    RenderLobbyPatchOverlays();

    RenderSettingsPanel();
    if (m_exitDialogOpen) {
        EnsureOpenPanelsInZOrder();
        int sw = gm.GetScreenWidthPx();
        int sh = gm.GetScreenHeightPx();
        DrawRectangle(0, 0, sw, sh, Color{24, 18, 12, 155});
        m_activeRenderPanelId = "exit_panel";
        RenderExitDialog();
        m_activeRenderPanelId.clear();
    }
    RenderToasts();
}

void UIManager::RenderLobbyPatchOverlays() {
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const auto& res = gm.Resources();
    const PatchCheckResult& pr = gm.GetPatchResult();
    const int sw = gm.GetScreenWidthPx();
    const int sh = gm.GetScreenHeightPx();

    // 1. Subtle bottom-right client & active hot-patch version stamp
    std::string clientVer = pr.clientVersion.empty() ? std::string(JangbaekVersion::kClientVersion) : pr.clientVersion;
    std::string patchTag;
    if (pr.dataPatchMounted && !pr.activeDataPatchVersion.empty()) {
        patchTag = pr.activeDataPatchVersion;
    } else if (pr.assetsPatchMounted && !pr.activeAssetsPatchVersion.empty()) {
        patchTag = pr.activeAssetsPatchVersion;
    }
    std::string verLabel = patchTag.empty()
        ? data.FormatText("patch.version_badge_fmt", {clientVer})
        : data.FormatText("patch.version_patched_fmt", {clientVer, patchTag});
    const float verW = std::min(300.0f, std::max(84.0f, res.MeasureTextKR(verLabel, 13.0f) + 22.0f));
    Rectangle verRect{static_cast<float>(sw) - verW - 24.0f, static_cast<float>(sh) - 44.0f, verW, 24.0f};
    DrawRectangleRounded(verRect, 0.25f, 6, Color{238, 228, 204, 210});
    DrawRectangleRoundedLinesEx(verRect, 0.25f, 6, 1.0f, Color{148, 124, 92, 180});
    res.DrawTextKRFit(verLabel, verRect.x + 8.0f, verRect.y + 5.0f, verRect.width - 16.0f, 13.0f,
                      HanjiTheme::kInkSub, 10.0f, 1);

    if (!pr.clientUpdateAvailable) {
        return;
    }

    const std::string latestVer = pr.latestClientVersion.empty() ? clientVer : pr.latestClientVersion;

    // 2. Compact top banner when modal is dismissed (optional update)
    if (!m_updateNoticeModalOpen) {
        const float bw = 540.0f;
        const float bh = 42.0f;
        Rectangle banner{(sw - bw) * 0.5f, 24.0f, bw, bh};
        DrawHanjiPanel(banner, Color{248, 234, 212, 244}, HanjiTheme::kSealRed, false);
        std::string msg = data.FormatText(
            pr.clientUpdateRequired ? "patch.banner_update_req_fmt" : "patch.banner_update_avail_fmt",
            {latestVer});
        res.DrawTextKRFit(msg, banner.x + 14.0f, banner.y + 12.0f, banner.width - 138.0f, 15.0f,
                          HanjiTheme::kSealRed, 11.0f, 0);
        Rectangle detailBtn{banner.x + banner.width - 114.0f, banner.y + 6.0f, 102.0f, 30.0f};
        if (DrawButton(detailBtn, data.GetText("patch.banner_btn_detail"),
                       HanjiTheme::kSealRed, HanjiTheme::kSealHover, true)) {
            m_updateNoticeModalOpen = true;
        }
        return;
    }

    // 3. Client Update / Reinstall Notification Modal (Hanji Scroll Dialog)
    DrawRectangle(0, 0, sw, sh, Color{24, 18, 12, 165});
    const float mw = 560.0f;
    const float mh = 290.0f;
    Rectangle modal{(sw - mw) * 0.5f, (sh - mh) * 0.5f, mw, mh};
    DrawHanjiPanel(modal, HanjiTheme::kPaperBg, HanjiTheme::kSealRed, true);

    // Top red seal version badge + modal title
    std::string badgeTxt = data.FormatText("patch.modal_badge_fmt", {clientVer, latestVer});
    DrawSealBadge(Rectangle{modal.x + 22.0f, modal.y + 20.0f, 134.0f, 26.0f}, badgeTxt, HanjiTheme::kSealRed, 13.0f);
    std::string titleTxt = !pr.updateNoticeTitle.empty()
        ? pr.updateNoticeTitle
        : data.GetText("patch.modal_title_default");
    res.DrawTextKRFit(titleTxt, modal.x + 168.0f, modal.y + 22.0f, modal.width - 190.0f, 21.0f,
                      HanjiTheme::kInkDark, 14.0f, 0);

    DrawLineEx(Vector2{modal.x + 20.0f, modal.y + 58.0f},
               Vector2{modal.x + modal.width - 20.0f, modal.y + 58.0f}, 1.5f, HanjiTheme::kCardBorder);

    // Notice body text card
    Rectangle bodyCard{modal.x + 22.0f, modal.y + 70.0f, modal.width - 44.0f, 106.0f};
    DrawHanjiCard(bodyCard, false, HanjiTheme::kCardBorder);
    std::string bodyTxt = !pr.updateNoticeMessage.empty()
        ? pr.updateNoticeMessage
        : data.FormatText("patch.modal_msg_default_fmt", {clientVer, latestVer});
    res.DrawTextKRWrapped(bodyTxt,
                          Rectangle{bodyCard.x + 14.0f, bodyCard.y + 12.0f, bodyCard.width - 28.0f, bodyCard.height - 24.0f},
                          16.0f, HanjiTheme::kInkDark, 1.3f);

    // Required vs Optional hint line
    std::string hintTxt = data.GetText(pr.clientUpdateRequired ? "patch.modal_required_hint" : "patch.modal_optional_hint");
    res.DrawTextKRFit(hintTxt, modal.x + 24.0f, modal.y + 188.0f, modal.width - 48.0f, 13.5f,
                      pr.clientUpdateRequired ? HanjiTheme::kSealRed : HanjiTheme::kInkSub, 10.5f, 1);

    // Action buttons
    const float btnY = modal.y + modal.height - 62.0f;
    const float btnH = 40.0f;
    const bool hasDownloadUrl = !pr.downloadUrl.empty();

    if (hasDownloadUrl) {
        Rectangle dlBtn{modal.x + 34.0f, btnY, 240.0f, btnH};
        if (DrawButton(dlBtn, data.GetText("patch.modal_btn_download"),
                       HanjiTheme::kSealRed, HanjiTheme::kSealHover, true)) {
            if (PatchClient::OpenDownloadUrlInBrowser(pr.downloadUrl)) {
                PushToast(data.GetText("patch.toast_browser_opened"), LIME, 3.0f);
            } else {
                PushToast(data.GetText("patch.toast_browser_failed"), ORANGE, 3.5f);
            }
        }

        Rectangle rightBtn{modal.x + modal.width - 274.0f, btnY, 240.0f, btnH};
        if (pr.clientUpdateRequired) {
            if (DrawButton(rightBtn, data.GetText("patch.modal_btn_quit"),
                           HanjiTheme::kWood, HanjiTheme::kWoodHover, true)) {
                gm.SetShouldQuit(true);
            }
        } else {
            if (DrawButton(rightBtn, data.GetText("patch.modal_btn_continue"),
                           HanjiTheme::kJade, HanjiTheme::kJadeHover, true)) {
                m_updateNoticeModalOpen = false;
            }
        }
    } else {
        Rectangle centerBtn{modal.x + (modal.width - 240.0f) * 0.5f, btnY, 240.0f, btnH};
        if (pr.clientUpdateRequired) {
            if (DrawButton(centerBtn, data.GetText("patch.modal_btn_quit"),
                           HanjiTheme::kWood, HanjiTheme::kWoodHover, true)) {
                gm.SetShouldQuit(true);
            }
        } else {
            if (DrawButton(centerBtn, data.GetText("patch.modal_btn_continue"),
                           HanjiTheme::kJade, HanjiTheme::kJadeHover, true)) {
                m_updateNoticeModalOpen = false;
            }
        }
    }
}

void UIManager::RenderHUD() const {
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const auto& res = gm.Resources();
    const auto& ent = gm.Entities();
    const auto& player = ent.GetPlayer();
    const auto& eco = gm.Economy();
    const auto& mapMgr = gm.Map();

    // --- Player Status Card (Hanji Scroll Card + Cinnabar Level Seal) ---
    const HudWidgetSpec* statusSpec = data.GetHudWidget("player_status");
    if (!statusSpec || statusSpec->visible) {
        Rectangle card = WidgetRect(statusSpec, Rectangle{14, 14, 298, 178});
        Color bg = statusSpec ? statusSpec->bgColor : Color{240, 231, 208, 236};
        Color border = statusSpec ? statusSpec->borderColor : HanjiTheme::kBorder;
        Color accent = statusSpec ? statusSpec->accentColor : HanjiTheme::kSealRed;

        DrawHanjiPanel(card, bg, border, false);

        float innerW = std::max(120.0f, card.width - 26.0f);
        // Cinnabar red stamp seal for Level (낙관 도장)
        DrawSealBadge(Rectangle{card.x + 12, card.y + 9, 44, 21},
                      data.FormatText("hud.level_fmt", {std::to_string(player.level)}), accent, 12.0f);
        std::string displayName = player.name.empty() ? data.GetPlayerSpec().name : player.name;
        res.DrawTextKRFit(displayName, card.x + 62, card.y + 10, std::max(80.0f, innerW - 50.0f), 17.0f,
                          HanjiTheme::kInkDark, 11.5f, 0);

        // HP Bar (+ Shield overlay)
        float hpRatio = std::clamp(static_cast<float>(player.hp) / static_cast<float>(std::max(1, player.maxHp)), 0.0f, 1.0f);
        std::string hpLabel = data.GetText("hud.hp_label") + " " + std::to_string(player.hp) + " / " + std::to_string(player.maxHp);
        if (player.status.shieldHp > 0) {
            hpLabel += data.FormatText("hud.hp_shield_suffix_fmt", {std::to_string(player.status.shieldHp)});
        }
        DrawInkMeter(Rectangle{card.x + 13, card.y + 34, innerW, 17}, hpRatio,
                     Color{184, 50, 44, 255}, Color{72, 42, 38, 230}, hpLabel, 13.0f, player.status.shieldHp, player.maxHp);

        // MP Bar (Indigo Ink)
        float mpRatio = std::clamp(player.mp / static_cast<float>(std::max(1, player.maxMp)), 0.0f, 1.0f);
        DrawInkMeter(Rectangle{card.x + 13, card.y + 55, innerW, 15}, mpRatio,
                     Color{44, 96, 146, 255}, Color{36, 52, 68, 225},
                     data.GetText("hud.mp_label") + " " + std::to_string(static_cast<int>(player.mp)) + " / " + std::to_string(player.maxMp),
                     12.0f);

        // Energy Bar (Warm Ochre/Brass Ink)
        float enRatio = std::clamp(player.energy / static_cast<float>(std::max(1, player.maxEnergy)), 0.0f, 1.0f);
        DrawInkMeter(Rectangle{card.x + 13, card.y + 74, innerW, 15}, enRatio,
                     Color{186, 130, 38, 255}, Color{68, 54, 34, 225},
                     data.GetText("hud.energy_label") + " " + std::to_string(static_cast<int>(player.energy)) + " / " + std::to_string(player.maxEnergy),
                     12.0f);

        // EXP Bar (Celadon Jade)
        int needExp = ent.GetExpToNextLevel();
        float expRatio = std::clamp(static_cast<float>(player.exp) / static_cast<float>(std::max(1, needExp)), 0.0f, 1.0f);
        DrawInkMeter(Rectangle{card.x + 13, card.y + 93, innerW, 13}, expRatio,
                     Color{54, 132, 98, 255}, Color{42, 56, 48, 220},
                     data.GetText("hud.exp_label") + " " + std::to_string(player.exp) + " / " + std::to_string(needExp), 11.0f);

        // Stats & Sangpyeong-tongbo Gold
        int effAtk = ent.GetEffectivePlayerAtk();
        std::string statLine = data.FormatText("hud.atk_def_fmt", {std::to_string(effAtk), std::to_string(player.def)});
        const Texture2D& coinTex = res.GetTexture(604);
        float goldX = card.x + card.width - 110.0f;
        res.DrawTextKRFit(statLine, card.x + 13, card.y + 114, std::max(60.0f, goldX - (card.x + 18.0f)), 15.0f,
                          player.status.buffTimer > 0.0f ? HanjiTheme::kSealRed : HanjiTheme::kInkDark, 11.0f, 0);

        DrawTexturePro(coinTex, Rectangle{0, 0, (float)coinTex.width, (float)coinTex.height},
                       Rectangle{goldX, card.y + 113, 18, 18}, Vector2{0, 0}, 0.0f, WHITE);
        res.DrawTextKRFit(data.FormatText("hud.gold_fmt", {std::to_string(eco.GetGold())}), goldX + 23.0f, card.y + 114, 82.0f, 15.5f,
                          HanjiTheme::kBronze, 11.0f, 0);

        // 8-Direction Live Compass Indicator (Traditional Baegua/Compass style)
        std::string dirLine = data.FormatText("hud.direction_fmt", {data.GetDirectionName(player.dir)});
        res.DrawTextKRFit(dirLine, card.x + 13, card.y + 143, std::max(80.0f, card.width - 66.0f), 14.0f,
                          HanjiTheme::kIndigo, 10.5f, 0);
        Vector2 cc{card.x + card.width - 33.0f, card.y + 150.0f};
        DrawCircle(static_cast<int>(cc.x), static_cast<int>(cc.y), 11.5f, Color{226, 214, 188, 255});
        DrawCircleLines(static_cast<int>(cc.x), static_cast<int>(cc.y), 11.5f, HanjiTheme::kBorder);
        DrawCircle(static_cast<int>(cc.x + player.facingVec.x * 8.0f),
                   static_cast<int>(cc.y + player.facingVec.y * 8.0f), 3.5f, accent);
    }

    // --- Current Map / Seamless Region Banner (Traditional Wooden Plaque / 현판) ---
    const HudWidgetSpec* bannerSpec = data.GetHudWidget("map_banner");
    if (!bannerSpec || bannerSpec->visible) {
        if (const MapSpec* ms = mapMgr.GetCurrentMapSpec()) {
            const MapRegionSpec* region = mapMgr.GetActiveRegion();
            const std::string& dispName = region ? region->name : ms->name;
            bool isSafe = region ? region->safeZone : ms->safeZone;
            const std::string& zoneType = region ? region->type : ms->type;

            std::string zoneTag = isSafe
                ? data.GetText("hud.zone_safe")
                : (zoneType == "boss" ? data.GetText("hud.zone_boss") : data.GetText("hud.zone_field"));
            std::string mapTitle = dispName + zoneTag;
            float mw = res.MeasureTextKR(mapTitle, 17.5f);

            Rectangle base = WidgetRect(bannerSpec, Rectangle{510, 14, 260, 34});
            float drawW = std::max(base.width, mw + 44.0f);
            Rectangle banner{base.x + (base.width - drawW) * 0.5f, base.y, drawW, base.height};
            Color bg = bannerSpec ? bannerSpec->bgColor : Color{240, 231, 208, 236};
            Color border = (zoneType == "boss") ? HanjiTheme::kSealRed : (bannerSpec ? bannerSpec->borderColor : HanjiTheme::kBorder);

            DrawHanjiPanel(banner, bg, border, false);
            res.DrawTextKRFit(mapTitle, banner.x + 14.0f, banner.y + (banner.height - 17.5f) * 0.5f,
                              banner.width - 28.0f, 17.5f,
                              zoneType == "boss" ? HanjiTheme::kSealRed : HanjiTheme::kInkDark, 12.0f, 1);
        }
    }
}

void UIManager::RenderBossBar() const {
    const auto& ent = GameManager::Get().Entities();
    const auto& boss = ent.GetBoss();
    const auto& mirror = ent.GetMirrorSelf();
    const auto& data = GameManager::Get().Data();
    const HudWidgetSpec* specWidget = data.GetHudWidget("boss_bar");
    if (specWidget && !specWidget->visible) return;
    const auto& res = GameManager::Get().Resources();

    if ((!boss.active || !boss.alive) && mirror.active && mirror.alive) {
        Rectangle box = WidgetRect(specWidget, Rectangle{340, 54, 600, 50});
        Color bg = specWidget ? specWidget->bgColor : Color{238, 232, 218, 244};
        DrawHanjiPanel(box, bg, HanjiTheme::kIndigo, true);

        const auto& prof = mirror.modelProfile;
        std::string label = data.FormatText("mindscape.boss_bar_fmt", {
            mirror.displayName,
            std::to_string(prof.trainingEpisodes),
            std::to_string(prof.eloRating),
            std::to_string(static_cast<int>(std::round(prof.winRatePct)))
        });
        if (ent.IsPlayerDosulBanned()) {
            label += "  " + data.GetText("mindscape.dosul_ban_tag");
        }
        res.DrawTextKRFit(label, box.x + 12.0f, box.y + 5.0f, std::max(60.0f, box.width - 24.0f), 14.5f,
                          ent.IsPlayerDosulBanned() ? HanjiTheme::kSealRed : HanjiTheme::kIndigo, 10.5f, 0);

        float barW = std::max(80.0f, box.width - 24.0f);
        float ratio = std::clamp(static_cast<float>(mirror.hp) / static_cast<float>(std::max(1, mirror.maxHp)), 0.0f, 1.0f);
        std::string hpTxt = data.FormatText("hud.boss_hp_fmt", {std::to_string(mirror.hp), std::to_string(mirror.maxHp)});
        DrawInkMeter(Rectangle{box.x + 12.0f, box.y + 26.0f, barW, 16.0f}, ratio,
                     Color{62, 118, 198, 255}, Color{34, 44, 68, 235}, hpTxt, 12.0f, mirror.status.shieldHp, mirror.maxHp);
        return;
    }

    if (!boss.active || !boss.alive) return;

    const BossSpec* spec = data.GetBossSpec(boss.specId);
    if (!spec) return;

    Rectangle box = WidgetRect(specWidget, Rectangle{360, 54, 560, 48});
    Color bg = specWidget ? specWidget->bgColor : Color{242, 232, 210, 242};
    Color border = boss.enraged ? Color{198, 56, 28, 255} : (specWidget ? specWidget->borderColor : HanjiTheme::kSealRed);
    Color fill = boss.enraged ? Color{216, 78, 28, 255} : (specWidget ? specWidget->accentColor : Color{182, 42, 38, 255});

    DrawHanjiPanel(box, bg, border, true);

    std::string label = data.FormatText("hud.boss_label_fmt", {spec->name, spec->title}) +
                        (boss.enraged ? data.GetText("hud.boss_enraged_tag") : "");
    res.DrawTextKRFit(label, box.x + 12.0f, box.y + 5.0f, std::max(60.0f, box.width - 24.0f), 15.5f,
                      boss.enraged ? Color{186, 46, 22, 255} : HanjiTheme::kInkDark, 11.0f, 0);

    float barW = std::max(80.0f, box.width - 24.0f);
    float ratio = std::clamp(static_cast<float>(boss.hp) / static_cast<float>(std::max(1, boss.maxHp)), 0.0f, 1.0f);
    std::string hpTxt = data.FormatText("hud.boss_hp_fmt", {std::to_string(boss.hp), std::to_string(boss.maxHp)});
    DrawInkMeter(Rectangle{box.x + 12.0f, box.y + 25.0f, barW, 16.0f}, ratio, fill, Color{62, 34, 30, 235}, hpTxt, 12.5f);
}

void UIManager::RenderQuestTracker() const {
    auto& gm = GameManager::Get();
    const auto& res = gm.Resources();
    const auto& quests = gm.Quests();
    const auto& data = gm.Data();

    const HudWidgetSpec* spec = data.GetHudWidget("quest_tracker");
    if (spec && !spec->visible) return;

    Rectangle box = WidgetRect(spec, Rectangle{996.0f, 14.0f, 270.0f, 136.0f});
    Color bg = spec ? spec->bgColor : Color{240, 231, 208, 232};
    Color border = spec ? spec->borderColor : HanjiTheme::kBorder;
    Color accent = spec ? spec->accentColor : HanjiTheme::kSealRed;

    DrawHanjiPanel(box, bg, border, false);

    float contentW = std::max(80.0f, box.width - 26.0f);
    res.DrawTextKRFit(data.GetText("hud.quest_tracker_title"), box.x + 13, box.y + 9, contentW, 15.5f, accent, 11.0f, 0);
    DrawLineEx(Vector2{box.x + 12, box.y + 29}, Vector2{box.x + box.width - 12, box.y + 29}, 1.0f, HanjiTheme::kCardBorder);

    float y = box.y + 34.0f;
    float maxBottom = box.y + box.height - 8.0f;
    bool shown = false;
    for (const auto& qp : quests.GetAllProgress()) {
        if (qp.status == QuestStatus::Active || qp.status == QuestStatus::ReadyToTurnIn) {
            const QuestSpec* qs = data.GetQuestSpec(qp.questId);
            if (!qs) continue;
            shown = true;
            std::string title = qs->title +
                                (qp.status == QuestStatus::ReadyToTurnIn ? data.GetText("hud.quest_ready_tag") : "");
            res.DrawTextKRFit(title, box.x + 13, y, contentW, 14.5f,
                              qp.status == QuestStatus::ReadyToTurnIn ? HanjiTheme::kJade : HanjiTheme::kInkDark, 10.5f, 0);
            y += 20.0f;
            for (size_t i = 0; i < qs->objectives.size(); ++i) {
                if (y + 15.0f > maxBottom) break;
                std::string obj = " - " + qs->objectives[i].targetName + ": " +
                                  std::to_string(qp.counts[i]) + " / " + std::to_string(qs->objectives[i].requiredCount);
                res.DrawTextKRFit(obj, box.x + 13, y, contentW, 13.0f, HanjiTheme::kInkSub, 10.0f, 0);
                y += 18.0f;
            }
            if (qp.status == QuestStatus::ReadyToTurnIn && y + 13.0f <= maxBottom) {
                const NpcSpec* turnInNpc = !qs->turnInNpcId.empty() ? data.GetNpcSpec(qs->turnInNpcId) : nullptr;
                std::string hint = turnInNpc
                    ? data.FormatText("hud.quest_turnin_npc_fmt", {turnInNpc->name})
                    : data.GetText("hud.quest_turnin_hint");
                res.DrawTextKRFit(hint, box.x + 13, y, contentW, 12.5f, accent, 10.0f, 0);
            }
            break;
        }
    }

    if (!shown) {
        res.DrawTextKRFit(data.GetText("hud.quest_none"), box.x + 13, y, contentW, 14.0f, HanjiTheme::kInkSub, 10.5f, 0);
        res.DrawTextKRWrapped(data.GetText("hud.quest_none_hint"),
                              Rectangle{box.x + 13, y + 22.0f, contentW, std::max(24.0f, maxBottom - (y + 22.0f))},
                              12.5f, HanjiTheme::kIndigo, 1.28f);
    }
}

void UIManager::RenderMinimap() {
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const HudWidgetSpec* spec = data.GetHudWidget("minimap");
    if (spec && !spec->visible) return;

    const auto& mapMgr = gm.Map();
    const auto& ent = gm.Entities();
    int mw = mapMgr.GetWidth();
    int mh = mapMgr.GetHeight();
    if (mw <= 0 || mh <= 0) return;

    Rectangle box = WidgetRect(spec, Rectangle{1096.0f, 158.0f, 170.0f, 128.0f});
    Color bg = spec ? spec->bgColor : Color{232, 220, 192, 238};
    Color border = spec ? spec->borderColor : HanjiTheme::kBorder;

    // Small maps show full terrain; large open-world maps (>40x30) scroll a local window centered on player
    const auto& p = ent.GetPlayer();
    float ts = static_cast<float>(mapMgr.GetTileSize());
    constexpr int kMaxWindowW = 38;
    constexpr int kMaxWindowH = 28;
    bool useLocalWindow = (mw > 40 || mh > 30);

    float viewTilesW = useLocalWindow ? static_cast<float>(std::min(mw, kMaxWindowW)) : static_cast<float>(mw);
    float viewTilesH = useLocalWindow ? static_cast<float>(std::min(mh, kMaxWindowH)) : static_cast<float>(mh);
    float startTx = 0.0f;
    float startTy = 0.0f;
    if (useLocalWindow) {
        float pTx = p.pos.x / ts;
        float pTy = p.pos.y / ts;
        startTx = std::clamp(pTx - viewTilesW * 0.5f, 0.0f, std::max(0.0f, static_cast<float>(mw) - viewTilesW));
        startTy = std::clamp(pTy - viewTilesH * 0.5f, 0.0f, std::max(0.0f, static_cast<float>(mh) - viewTilesH));
    }

    float maxCellW = (box.width - 14.0f) / viewTilesW;
    float maxCellH = (box.height - 14.0f) / viewTilesH;
    float preferred = spec ? spec->cellSize : 5.0f;
    float cell = std::max(2.0f, std::min({preferred, maxCellW, maxCellH}));
    float w = viewTilesW * cell;
    float h = viewTilesH * cell;
    float ox = box.x + (box.width - w) * 0.5f;
    float oy = box.y + (box.height - h) * 0.5f;

    DrawHanjiPanel(box, bg, border, false);

    // Single draw-call baked minimap texture (1px per tile, POINT filtered)
    if (mapMgr.HasMinimapTexture()) {
        Rectangle src{startTx, startTy, viewTilesW, viewTilesH};
        Rectangle dst{ox, oy, w, h};
        DrawTexturePro(mapMgr.GetMinimapTexture(), src, dst, Vector2{0, 0}, 0.0f, WHITE);
    } else {
        int iMinX = std::max(0, static_cast<int>(std::floor(startTx)));
        int iMaxX = std::min(mw - 1, static_cast<int>(std::ceil(startTx + viewTilesW)) - 1);
        int iMinY = std::max(0, static_cast<int>(std::floor(startTy)));
        int iMaxY = std::min(mh - 1, static_cast<int>(std::ceil(startTy + viewTilesH)) - 1);
        for (int ty = iMinY; ty <= iMaxY; ++ty) {
            for (int tx = iMinX; tx <= iMaxX; ++tx) {
                DrawRectangle(static_cast<int>(ox + (tx - startTx) * cell),
                              static_cast<int>(oy + (ty - startTy) * cell),
                              static_cast<int>(std::ceil(cell)), static_cast<int>(std::ceil(cell)),
                              MapManager::GetMinimapTileColor(mapMgr.GetTileAt(tx, ty)));
            }
        }
    }
    DrawRectangleLinesEx(Rectangle{ox, oy, w, h}, 1.0f, HanjiTheme::kBorder);

    // Draw only markers inside the visible minimap window via SpatialGrid AOI
    Rectangle worldWindow{startTx * ts, startTy * ts, viewTilesW * ts, viewTilesH * ts};
    auto toMiniPos = [&](Vector2 wp, int& mx, int& my) -> bool {
        float relX = (wp.x / ts) - startTx;
        float relY = (wp.y / ts) - startTy;
        if (relX < 0.0f || relX > viewTilesW || relY < 0.0f || relY > viewTilesH) return false;
        mx = static_cast<int>(ox + relX * cell);
        my = static_cast<int>(oy + relY * cell);
        return true;
    };

    std::vector<size_t> visibleIds;
    ent.QueryNpcsInRect(worldWindow, visibleIds);
    const auto& npcs = ent.GetNpcs();
    for (size_t idx : visibleIds) {
        if (idx >= npcs.size()) continue;
        int mx = 0, my = 0;
        if (toMiniPos(npcs[idx].pos, mx, my)) {
            DrawCircle(mx, my, 2.6f, HanjiTheme::kIndigo);
        }
    }

    ent.QueryMonstersInRect(worldWindow, visibleIds);
    const auto& monsters = ent.GetMonsters();
    for (size_t idx : visibleIds) {
        if (idx >= monsters.size() || !monsters[idx].alive) continue;
        int mx = 0, my = 0;
        if (toMiniPos(monsters[idx].pos, mx, my)) {
            DrawCircle(mx, my, 2.3f, HanjiTheme::kSealRed);
        }
    }

    if (ent.GetBoss().active && ent.GetBoss().alive) {
        int bx = 0, by = 0;
        if (toMiniPos(ent.GetBoss().pos, bx, by)) {
            DrawCircle(bx, by, 4.0f, Color{148, 24, 32, 255});
        }
    }

    int px = 0, py = 0;
    if (toMiniPos(p.pos, px, py)) {
        DrawCircle(px, py, 3.8f, HanjiTheme::kInkDark);
        DrawCircle(px, py, 2.2f, Color{252, 248, 236, 255});
    }

    // Subtle clickable World Map prompt pill on minimap bottom-right
    const auto& res = gm.Resources();
    std::string mapKey = InputManager::GetKeyDisplayName(gm.Input().GetPrimaryKey(InputAction::WorldMap));
    std::string hintTxt = data.FormatText("hud.minimap_hint_fmt", {mapKey});
    Rectangle hintR{box.x + 6.0f, box.y + box.height - 20.0f, box.width - 12.0f, 16.0f};
    bool hoverMini = !IsBlockingGameplayInput() && CheckCollisionPointRec(GetMousePosition(), box);
    DrawRectangleRounded(hintR, 0.25f, 4, hoverMini ? Color{174, 46, 38, 220} : Color{42, 34, 26, 178});
    res.DrawTextKRFit(hintTxt, hintR.x + 4.0f, hintR.y + 1.5f, hintR.width - 8.0f, 11.5f,
                      Color{252, 246, 232, 255}, 9.0f, 1);
    if (hoverMini && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        OpenWorldMap(false);
    }
}

void UIManager::RenderActionBar() {
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const HudWidgetSpec* spec = data.GetHudWidget("action_bar");
    if (spec && !spec->visible) return;

    const auto& res = gm.Resources();
    const auto& input = gm.Input();
    const auto& player = gm.Entities().GetPlayer();
    const auto& pSpec = data.GetPlayerSpec();
    auto& skills = gm.Skills();

    Rectangle bar = WidgetRect(spec, Rectangle{20.0f, 632.0f, 796.0f, 76.0f});
    Color bg = spec ? spec->bgColor : Color{240, 231, 208, 238};
    Color border = spec ? spec->borderColor : HanjiTheme::kBorder;
    Color accent = spec ? spec->accentColor : HanjiTheme::kSealRed;

    DrawHanjiPanel(bar, bg, border, true);

    enum class SlotKind { Skill, Gyeonggong, Dash };
    struct SlotInfo {
        SlotKind kind = SlotKind::Skill;
        std::string key;
        std::string name;
        std::string subText;
        Color subColor = HanjiTheme::kIndigo;
        float cd = 0.0f;
        float maxCd = 1.0f;
        bool affordable = true;
        int clickAction = 0; // 0=none, 5=skillbook, 7=gyeonggong, 100+i=cast skill slot i
    };

    auto kName = [&](InputAction act) { return InputManager::GetKeyDisplayName(input.GetPrimaryKey(act)); };
    std::vector<SlotInfo> slots;

    // 1. Equipped Skill Slots (1..0)
    int slotCount = skills.GetUnlockedSlotCount();
    for (int i = 0; i < slotCount; ++i) {
        SlotInfo s;
        s.kind = SlotKind::Skill;
        s.key = kName(SkillSlotToInputAction(i));
        const std::string& sid = skills.GetEquippedSkillId(i);
        const SkillSpec* sk = sid.empty() ? nullptr : data.GetSkillSpec(sid);
        if (sk) {
            s.name = sk->name;
            s.cd = skills.GetSlotCooldown(i);
            s.maxCd = sk->cooldown;
            bool dosulBanned = (sk->school == SkillSchool::Dosul && gm.Entities().IsPlayerDosulBanned());
            s.affordable = !dosulBanned && skills.CanPayCost(*sk);
            s.subText = dosulBanned ? data.GetText("mindscape.slot_banned_tag") : skills.FormatSkillCostText(*sk);
            if (sk->costs.size() > 1) s.subColor = HanjiTheme::kBronze;
            else if (sk->costType == SkillCostType::Mp) s.subColor = HanjiTheme::kIndigo;
            else if (sk->costType == SkillCostType::Energy) s.subColor = HanjiTheme::kBronze;
            else if (sk->costType == SkillCostType::Hp) s.subColor = HanjiTheme::kSealRed;
            else if (sk->costType == SkillCostType::Cast) s.subColor = HanjiTheme::kJade;
            else s.subColor = HanjiTheme::kInkSub;
            s.clickAction = 100 + i;
        } else {
            s.name = data.GetText("action.empty_slot");
            s.subColor = HanjiTheme::kInkMuted;
            s.clickAction = 5; // Clicking an empty slot opens Skill Book to equip
        }
        slots.push_back(std::move(s));
    }

    // 2. Dedicated Gyeonggong (경공) Movement Skill Slot
    {
        SlotInfo g;
        g.kind = SlotKind::Gyeonggong;
        g.key = kName(InputAction::Gyeonggong);
        const std::string& gsid = skills.GetEquippedGyeonggongId();
        const SkillSpec* gsk = gsid.empty() ? nullptr : data.GetSkillSpec(gsid);
        if (gsk) {
            g.name = gsk->name;
            g.cd = skills.GetGyeonggongCooldown();
            g.maxCd = gsk->cooldown;
            g.affordable = skills.CanPayCost(*gsk);
            g.subText = skills.FormatSkillCostText(*gsk);
            g.subColor = HanjiTheme::kJade;
            g.clickAction = 7;
        } else {
            g.name = data.GetText("action.name_gyeonggong");
            g.subText = data.GetText("action.empty_slot");
            g.subColor = HanjiTheme::kInkMuted;
            g.clickAction = 5;
        }
        slots.push_back(std::move(g));
    }

    // 3. Roll (구르기)
    {
        SlotInfo d;
        d.kind = SlotKind::Dash;
        d.key = kName(InputAction::Dash);
        d.name = data.GetText("action.name_dash");
        d.cd = player.dashCooldownTimer;
        d.maxCd = pSpec.dashCooldown;
        d.subColor = HanjiTheme::kInkSub;
        slots.push_back(std::move(d));
    }

    if (slots.empty()) return;

    const float gap = 6.0f;
    const float padX = 12.0f;
    const float availW = std::max(120.0f, bar.width - padX * 2.0f);
    const float countF = static_cast<float>(slots.size());
    float slotW = (availW - gap * (countF - 1.0f)) / countF;
    slotW = std::clamp(slotW, 56.0f, 144.0f);
    const float totalW = slotW * countF + gap * (countF - 1.0f);
    const float slotH = std::max(50.0f, bar.height - 14.0f);
    float sx = bar.x + (bar.width - totalW) * 0.5f;
    Vector2 mp = GetMousePosition();

    for (const auto& s : slots) {
        Rectangle r{sx, bar.y + (bar.height - slotH) * 0.5f, slotW, slotH};
        bool clickable = (s.clickAction > 0);
        bool hover = clickable && !IsBlockingGameplayInput() && CheckCollisionPointRec(mp, r);

        Color slotBg = Color{246, 239, 222, 255};
        Color bd = HanjiTheme::kBronze;
        if (s.kind == SlotKind::Gyeonggong) {
            slotBg = s.affordable ? Color{232, 245, 238, 255} : Color{226, 206, 194, 255};
            bd = HanjiTheme::kJade;
        } else if (s.kind == SlotKind::Skill) {
            slotBg = s.affordable ? Color{250, 243, 224, 255} : Color{226, 206, 194, 255};
            bd = HanjiTheme::kBronze;
        } else {
            slotBg = Color{234, 225, 204, 255};
            bd = HanjiTheme::kCardBorder;
        }
        if (hover) {
            slotBg = Color{255, 249, 232, 255};
            bd = HanjiTheme::kSealRed;
        }

        DrawRectangleRounded(r, 0.14f, 4, slotBg);
        if (s.cd > 0.0f && s.maxCd > 0.0f) {
            float ratio = std::clamp(s.cd / s.maxCd, 0.0f, 1.0f);
            DrawRectangle(static_cast<int>(r.x), static_cast<int>(r.y + r.height * (1.0f - ratio)),
                          static_cast<int>(r.width), static_cast<int>(r.height * ratio), Color{34, 26, 20, 145});
        }
        DrawRectangleRoundedLinesEx(r, 0.14f, 4, hover ? 1.8f : 1.15f, bd);

        res.DrawTextKRFit(s.key, r.x + 6.0f, r.y + 3.0f, std::max(24.0f, slotW - 36.0f), 13.5f, accent, 10.5f, 0);

        float nameFont = (slotW < 84.0f) ? 13.5f : 15.5f;
        res.DrawTextKRFit(s.name, r.x + 6.0f, r.y + 21.0f, std::max(24.0f, slotW - 12.0f), nameFont,
                          s.affordable ? HanjiTheme::kInkDark : Color{148, 62, 54, 255}, 10.5f, 0);

        if (!s.subText.empty()) {
            res.DrawTextKRFit(s.subText, r.x + 6.0f, r.y + slotH - 18.0f, std::max(24.0f, slotW - 12.0f), 12.5f,
                              s.affordable ? s.subColor : HanjiTheme::kSealRed, 9.5f, 0);
        }

        if (s.cd > 0.0f) {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "%.1f", s.cd);
            res.DrawTextKRFit(buf, r.x + slotW - 38.0f, r.y + 3.0f, 32.0f, 13.0f, HanjiTheme::kSealRed, 10.0f, 2);
        }

        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            if (s.clickAction == 5) { CloseAllPanels(); m_skillBookOpen = true; }
            else if (s.clickAction == 7) { skills.TryCastGyeonggong(); }
            else if (s.clickAction >= 100 && s.clickAction < 200) { skills.TryCastSlot(s.clickAction - 100); }
        }
        sx += slotW + gap;
    }
}

void UIManager::RenderItemQuickBar() {
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const HudWidgetSpec* spec = data.GetHudWidget("item_quick_bar");
    if (spec && !spec->visible) return;

    const auto& res = gm.Resources();
    const auto& input = gm.Input();
    auto& eco = gm.Economy();

    Rectangle bar = WidgetRect(spec, Rectangle{828.0f, 632.0f, 432.0f, 76.0f});
    Color bg = spec ? spec->bgColor : Color{236, 232, 212, 240};
    Color border = spec ? spec->borderColor : HanjiTheme::kJade;
    Color accent = spec ? spec->accentColor : HanjiTheme::kJade;

    DrawHanjiPanel(bar, bg, border, true);

    const int slotCount = EconomyManager::kQuickItemSlotCount;
    const float gap = 6.0f;
    const float padX = 10.0f;
    const float slotW = std::max(64.0f, (bar.width - padX * 2.0f - gap * static_cast<float>(slotCount - 1)) / static_cast<float>(slotCount));
    const float slotH = std::max(50.0f, bar.height - 14.0f);
    float sx = bar.x + padX;
    Vector2 mp = GetMousePosition();

    const float gcd = eco.GetConsumableCooldown();
    const float gcdMax = eco.GetConsumableCooldownMax();
    const bool blocked = IsBlockingGameplayInput();

    for (int i = 0; i < slotCount; ++i) {
        Rectangle r{sx, bar.y + (bar.height - slotH) * 0.5f, slotW, slotH};
        const std::string& itemId = eco.GetQuickItemSlot(i);
        const ItemSpec* it = itemId.empty() ? nullptr : data.GetItemSpec(itemId);
        int cnt = it ? eco.GetItemCount(itemId) : 0;
        std::string keyLabel = InputManager::GetKeyDisplayName(input.GetPrimaryKey(QuickItemSlotToInputAction(i)));
        bool hover = !blocked && CheckCollisionPointRec(mp, r);

        Color slotBg = (cnt > 0) ? Color{236, 246, 236, 255} : Color{226, 218, 202, 238};
        Color bd = (cnt > 0) ? HanjiTheme::kJade : HanjiTheme::kCardBorder;
        if (hover) {
            slotBg = Color{252, 250, 236, 255};
            bd = HanjiTheme::kSealRed;
        }

        DrawRectangleRounded(r, 0.14f, 4, slotBg);
        if (gcd > 0.0f && gcdMax > 0.0f) {
            float ratio = std::clamp(gcd / gcdMax, 0.0f, 1.0f);
            DrawRectangle(static_cast<int>(r.x), static_cast<int>(r.y + r.height * (1.0f - ratio)),
                          static_cast<int>(r.width), static_cast<int>(r.height * ratio), Color{34, 26, 20, 150});
        }
        DrawRectangleRoundedLinesEx(r, 0.14f, 4, hover ? 1.8f : 1.15f, bd);

        // Top-right item icon
        if (it && it->artId > 0) {
            const Texture2D& tex = res.GetTexture(it->artId);
            if (tex.id != 0) {
                float icoSz = 20.0f;
                DrawTexturePro(tex, Rectangle{0, 0, static_cast<float>(tex.width), static_cast<float>(tex.height)},
                               Rectangle{r.x + slotW - icoSz - 5.0f, r.y + 3.0f, icoSz, icoSz},
                               Vector2{0, 0}, 0.0f, (cnt > 0) ? WHITE : Color{180, 180, 180, 150});
            }
        }

        // Top-left hotkey
        res.DrawTextKRFit(keyLabel, r.x + 6.0f, r.y + 3.0f, std::max(20.0f, slotW - 32.0f), 13.5f, accent, 10.5f, 0);

        // Center item name
        const std::string& dispName = it ? it->name : data.GetText("action.empty_slot");
        res.DrawTextKRFit(dispName, r.x + 6.0f, r.y + 21.0f, std::max(24.0f, slotW - 12.0f), 14.5f,
                          (cnt > 0) ? HanjiTheme::kInkDark : HanjiTheme::kInkMuted, 10.0f, 0);

        // Bottom-left micro-hint or global CD
        if (gcd > 0.0f) {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "%.1fs", gcd);
            res.DrawTextKRFit(buf, r.x + 6.0f, r.y + slotH - 18.0f, std::max(24.0f, slotW - 44.0f), 12.0f, HanjiTheme::kSealRed, 9.5f, 0);
        } else {
            const std::string& hint = (cnt > 0) ? data.GetText("itembar.hint_short") : data.GetText("action.out_of_stock");
            res.DrawTextKRFit(hint, r.x + 6.0f, r.y + slotH - 17.0f, std::max(24.0f, slotW - 44.0f), 10.5f,
                              (cnt > 0) ? HanjiTheme::kInkSub : HanjiTheme::kInkMuted, 8.5f, 0);
        }

        // Bottom-right count
        if (it) {
            std::string cntTxt = data.FormatText("ui.count_fmt", {std::to_string(cnt)});
            res.DrawTextKRFit(cntTxt, r.x + slotW - 40.0f, r.y + slotH - 19.0f, 34.0f, 14.0f,
                              (cnt > 0) ? HanjiTheme::kJade : HanjiTheme::kInkMuted, 10.5f, 2);
        }

        if (hover) {
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                eco.UseQuickItemSlot(i);
            } else if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
                eco.CycleQuickItemSlot(i);
            }
        }
        sx += slotW + gap;
    }
}

void UIManager::RenderToasts() const {
    const auto& data = GameManager::Get().Data();
    const HudWidgetSpec* spec = data.GetHudWidget("toast_area");
    if (spec && !spec->visible) return;

    const auto& res = GameManager::Get().Resources();
    Rectangle area = WidgetRect(spec, Rectangle{390.0f, 115.0f, 500.0f, 32.0f});
    Color baseBg = spec ? spec->bgColor : Color{12, 14, 22, 205};
    float centerX = area.x + area.width * 0.5f;
    float y = area.y;

    float maxToastW = static_cast<float>(GameManager::Get().GetScreenWidthPx()) - 40.0f;
    for (const auto& t : m_toasts) {
        float fade = 1.0f - std::clamp((t.timer - (t.duration - 0.6f)) / 0.6f, 0.0f, 1.0f);
        unsigned char a = static_cast<unsigned char>(255 * fade);
        float tw = res.MeasureTextKR(t.text, 16.0f);
        float boxW = std::min(maxToastW, tw + 32.0f);
        Rectangle r{centerX - boxW * 0.5f, y, boxW, std::max(28.0f, area.height)};
        Color bg = baseBg;
        bg.a = static_cast<unsigned char>(baseBg.a * fade);
        DrawRectangleRounded(r, 0.18f, 6, bg);
        Color bd = spec ? spec->borderColor : Color{186, 148, 86, 235};
        bd.a = static_cast<unsigned char>(bd.a * fade);
        DrawRectangleRoundedLinesEx(r, 0.18f, 6, 1.2f, bd);
        Color c = t.color;
        c.a = a;
        res.DrawTextKRFit(t.text, r.x + 12.0f, r.y + (r.height - 16.0f) * 0.5f,
                          std::max(40.0f, r.width - 24.0f), 16.0f, c, 11.5f, 1);
        y += r.height + 6.0f;
    }
}

void UIManager::DrawDialoguePortrait(Rectangle frame, int artId) const {
    const auto& res = GameManager::Get().Resources();
    DrawRectangleRounded(frame, 0.10f, 6, Color{234, 224, 200, 255});
    DrawRectangleRoundedLinesEx(frame, 0.10f, 6, 2.0f, HanjiTheme::kBronze);
    Rectangle inner{frame.x + 3.0f, frame.y + 3.0f, frame.width - 6.0f, frame.height - 6.0f};
    DrawRectangleRounded(inner, 0.08f, 4, Color{245, 238, 222, 255});

    if (artId <= 0) return;
    const Texture2D& tex = res.GetTexture(artId);
    if (tex.id == 0 || tex.width <= 0 || tex.height <= 0) return;

    Rectangle src{0.0f, 0.0f, static_cast<float>(tex.width), static_cast<float>(tex.height)};
    if (artId >= 101 && artId <= 107) {
        // Player 8-dir 4-frame sheet (384x768, 96x96 per frame): crop front-facing row 0 frame 0
        float fw = static_cast<float>(tex.width) / 4.0f;
        float fh = static_cast<float>(tex.height) / 8.0f;
        src = Rectangle{fw * 0.10f, fh * 0.06f, fw * 0.80f, fh * 0.80f};
    } else if (tex.width >= tex.height * 2) {
        // Horizontal 4-frame NPC/Monster sheet (e.g. 320x80): crop frame 0 cleanly
        float fs = static_cast<float>(tex.height);
        src = Rectangle{fs * 0.06f, fs * 0.04f, fs * 0.88f, fs * 0.88f};
    }

    Rectangle dst{inner.x + 2.0f, inner.y + 2.0f, inner.width - 4.0f, inner.height - 4.0f};
    DrawTexturePro(tex, src, dst, Vector2{0.0f, 0.0f}, 0.0f, WHITE);
}

void UIManager::RenderDialoguePanel() {
    if (!m_dialogueOpen) return;
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const auto& res = gm.Resources();
    const HudWidgetSpec* spec = data.GetHudWidget("dialogue_panel");

    Rectangle box = WidgetRect(spec, Rectangle{286.0f, 436.0f, 708.0f, 206.0f});
    bool waitingChoice = IsDialogueWaitingForChoice();
    size_t choiceCount = waitingChoice ? GetDialogueChoiceCount() : 0;
    float choiceRowH = 29.0f;
    float choiceGap = 5.0f;
    float choicesBlockH = (choiceCount > 0) ? (static_cast<float>(choiceCount) * (choiceRowH + choiceGap) + 6.0f) : 0.0f;
    if (choicesBlockH > 0.0f) {
        float neededH = 148.0f + choicesBlockH;
        if (neededH > box.height) {
            float grow = neededH - box.height;
            box.y = std::max(72.0f, box.y - grow);
            box.height += grow;
        }
    }

    box = ApplyDraggablePanelRect("dialogue_panel", box, 36.0f);
    Color bg = spec ? spec->bgColor : HanjiTheme::kPaperBg;
    Color border = spec ? spec->borderColor : HanjiTheme::kBorder;
    Color accent = spec ? spec->accentColor : HanjiTheme::kSealRed;

    DrawHanjiPanel(box, bg, border, true);
    DrawDragGripIndicator(box, 36.0f);

    std::string speaker = GetCurrentDialogueSpeaker();
    int portraitArtId = GetCurrentDialoguePortraitArtId();
    const auto& player = gm.Entities().GetPlayer();
    const auto& pSpec = data.GetPlayerSpec();
    bool isPlayerSpeaker = (speaker == player.name || speaker == pSpec.name);
    Color speakerCol = isPlayerSpeaker ? HanjiTheme::kIndigo : accent;

    // Header: Speaker Name + Turn Progress Counter (e.g. 1 / 4)
    float counterW = (m_dialogueTurns.size() > 1 && m_activeHubChoices.empty()) ? 72.0f : 0.0f;
    res.DrawTextKRFit(speaker, box.x + 22.0f, box.y + 12.0f, std::max(80.0f, box.width - 44.0f - counterW), 19.5f, speakerCol, 13.0f, 0);
    if (m_dialogueTurns.size() > 1 && m_activeHubChoices.empty()) {
        std::string turnProg = std::to_string(m_dialogueTurnIdx + 1) + " / " + std::to_string(m_dialogueTurns.size());
        float pw = res.MeasureTextKR(turnProg, 13.5f);
        res.DrawTextKR(turnProg, box.x + box.width - 22.0f - pw, box.y + 16.0f, 13.5f, HanjiTheme::kBronze);
    }
    DrawLineEx(Vector2{box.x + 20.0f, box.y + 38.0f}, Vector2{box.x + box.width - 20.0f, box.y + 38.0f}, 1.0f, HanjiTheme::kCardBorder);

    // Portrait on the left + current turn text on the right
    float textLeftX = box.x + 22.0f;
    if (portraitArtId > 0) {
        Rectangle portraitRect{box.x + 20.0f, box.y + 48.0f, 88.0f, 88.0f};
        DrawDialoguePortrait(portraitRect, portraitArtId);
        textLeftX = portraitRect.x + portraitRect.width + 16.0f;
    }

    std::string bodyText = m_dialogueText;
    if (!m_dialogueTurns.empty() && m_dialogueTurnIdx < m_dialogueTurns.size()) {
        bodyText = m_dialogueTurns[m_dialogueTurnIdx].text;
    }

    bool onLastTurn = IsDialogueOnLastTurn();
    float subtitleH = (!waitingChoice && onLastTurn && !m_dialogueSubtitle.empty()) ? 22.0f : 0.0f;
    float bottomReserve = waitingChoice ? (choicesBlockH + 14.0f) : (52.0f + subtitleH);
    Rectangle textBox{
        textLeftX,
        box.y + 46.0f,
        std::max(120.0f, (box.x + box.width - 22.0f) - textLeftX),
        std::max(44.0f, box.height - 46.0f - bottomReserve)
    };
    res.DrawTextKRWrapped(bodyText, textBox, 15.5f, HanjiTheme::kInkDark, 1.32f);

    // Interactive Dialogue Reply / Topic Choices
    if (waitingChoice && choiceCount > 0) {
        float cy = box.y + box.height - choicesBlockH - 8.0f;
        for (size_t ci = 0; ci < choiceCount; ++ci) {
            std::string rawLbl = GetDialogueChoiceLabel(ci);
            std::string numberedLbl = std::to_string(ci + 1) + ". " + rawLbl;
            Color cBg = HanjiTheme::kIndigo;
            Color cHv = HanjiTheme::kIndigoHover;
            if (!m_activeHubChoices.empty() && ci < m_activeHubChoices.size()) {
                const auto& hc = m_activeHubChoices[ci];
                if (hc.kind == DialogueChoiceKind::QuestTalkTopic) {
                    cBg = HanjiTheme::kJade;
                    cHv = HanjiTheme::kJadeHover;
                } else if (hc.kind == DialogueChoiceKind::QuestGiverMain) {
                    cBg = HanjiTheme::kBronze;
                    cHv = HanjiTheme::kBronzeHover;
                } else if (hc.kind == DialogueChoiceKind::CloseDialogue) {
                    cBg = HanjiTheme::kWood;
                    cHv = HanjiTheme::kWoodHover;
                }
            }
            if (DrawButton(Rectangle{textLeftX, cy, textBox.width, choiceRowH}, numberedLbl, cBg, cHv)) {
                SelectDialogueChoice(ci);
                return;
            }
            cy += choiceRowH + choiceGap;
        }
        return;
    }

    if (onLastTurn && !m_dialogueSubtitle.empty()) {
        res.DrawTextKRFit(m_dialogueSubtitle, textLeftX, box.y + box.height - 68.0f,
                          textBox.width, 13.0f, HanjiTheme::kBronze, 10.0f, 0);
    }

    // Bottom Action Buttons: [다음 ▶] while more turns remain, or final action button on last turn
    if (!onLastTurn) {
        if (DrawButton(Rectangle{box.x + box.width - 255.0f, box.y + box.height - 46.0f, 115.0f, 34.0f},
                       data.GetText("ui.btn_next_dialogue"), HanjiTheme::kIndigo, HanjiTheme::kIndigoHover)) {
            AdvanceDialogueTurn();
            return;
        }
    } else if (m_dialogueQuestAction == 1) {
        if (DrawButton(Rectangle{box.x + box.width - 255.0f, box.y + box.height - 46.0f, 115.0f, 34.0f},
                       data.GetText("ui.btn_accept_quest"), HanjiTheme::kJade, HanjiTheme::kJadeHover)) {
            AdvanceDialogueTurn();
            return;
        }
    } else if (m_dialogueQuestAction == 2) {
        const QuestSpec* qSpec = data.GetQuestSpec(m_dialogueQuestId);
        if (qSpec && qSpec->choices.size() >= 2) {
            float btnAreaW = std::max(220.0f, box.width - 165.0f);
            float btnW = (btnAreaW - 10.0f) * 0.5f;
            const auto& c0 = qSpec->choices[0];
            const auto& c1 = qSpec->choices[1];
            if (DrawButton(Rectangle{box.x + 22.0f, box.y + box.height - 46.0f, btnW, 34.0f},
                           c0.label, HanjiTheme::kJade, HanjiTheme::kJadeHover)) {
                gm.Quests().CompleteQuest(m_dialogueQuestId, 0);
                m_dialogueOpen = false;
                return;
            }
            if (DrawButton(Rectangle{box.x + 32.0f + btnW, box.y + box.height - 46.0f, btnW, 34.0f},
                           c1.label, HanjiTheme::kSealRed, HanjiTheme::kSealHover)) {
                gm.Quests().CompleteQuest(m_dialogueQuestId, 1);
                m_dialogueOpen = false;
                return;
            }
        } else {
            if (DrawButton(Rectangle{box.x + box.width - 255.0f, box.y + box.height - 46.0f, 115.0f, 34.0f},
                           data.GetText("ui.btn_claim_reward"), HanjiTheme::kSealRed, HanjiTheme::kSealHover)) {
                AdvanceDialogueTurn();
                return;
            }
        }
    } else if (m_dialogueQuestAction == 3) {
        if (DrawButton(Rectangle{box.x + box.width - 255.0f, box.y + box.height - 46.0f, 115.0f, 34.0f},
                       data.GetText("ui.btn_finish_dialogue"), HanjiTheme::kJade, HanjiTheme::kJadeHover)) {
            AdvanceDialogueTurn();
            return;
        }
    }

    if (DrawButton(Rectangle{box.x + box.width - 130.0f, box.y + box.height - 46.0f, 110.0f, 34.0f},
                   data.GetText("ui.btn_close"), HanjiTheme::kWood, HanjiTheme::kWoodHover)) {
        m_dialogueOpen = false;
        m_dialogueTurns.clear();
        m_activeHubChoices.clear();
        m_pendingTalkNpcId.clear();
    }
}

void UIManager::RenderShopPanel() {
    if (!m_shopOpen) return;
    auto& gm = GameManager::Get();
    const auto& res = gm.Resources();
    const auto& data = gm.Data();
    auto& eco = gm.Economy();
    const NpcSpec* npc = data.GetNpcSpec(m_activeShopNpcId);
    if (!npc) return;

    const HudWidgetSpec* spec = data.GetHudWidget("shop_panel");
    Rectangle panel = ApplyDraggablePanelRect("shop_panel", WidgetRect(spec, Rectangle{306.0f, 108.0f, 668.0f, 502.0f}), 40.0f);
    Color bg = spec ? spec->bgColor : HanjiTheme::kPaperBg;
    Color border = spec ? spec->borderColor : HanjiTheme::kBorder;
    Color accent = spec ? spec->accentColor : HanjiTheme::kSealRed;

    DrawHanjiPanel(panel, bg, border, true);
    DrawDragGripIndicator(panel, 40.0f);

    res.DrawTextKRFit(data.FormatText("ui.shop_header_fmt", {npc->name, std::to_string(eco.GetGold())}),
                      panel.x + 22, panel.y + 15, std::max(100.0f, panel.width - 44.0f), 19.5f, accent, 13.0f, 0);
    res.DrawTextKRFit(npc->greeting, panel.x + 22, panel.y + 43, std::max(100.0f, panel.width - 44.0f), 14.0f,
                      HanjiTheme::kInkSub, 10.5f, 0);
    DrawLineEx(Vector2{panel.x + 20, panel.y + 65}, Vector2{panel.x + panel.width - 20, panel.y + 65}, 1.0f, HanjiTheme::kCardBorder);

    float y = panel.y + 74.0f;
    for (const auto& itemId : npc->shopItems) {
        const ItemSpec* item = data.GetItemSpec(itemId);
        if (!item) continue;

        Rectangle row{panel.x + 20, y, panel.width - 40, 44};
        DrawHanjiCard(row, false, HanjiTheme::kCardBorder);

        const Texture2D& icon = res.GetTexture(item->artId);
        DrawTexturePro(icon, Rectangle{0, 0, (float)icon.width, (float)icon.height},
                       Rectangle{row.x + 8, row.y + 6, 32, 32}, Vector2{0, 0}, 0.0f, WHITE);

        float textMaxW = std::max(80.0f, row.width - 172.0f);
        res.DrawTextKRFit(item->name, row.x + 48, row.y + 4, textMaxW, 15.5f, HanjiTheme::kInkDark, 11.5f, 0);
        res.DrawTextKRFit(item->description, row.x + 48, row.y + 24, textMaxW, 12.5f, HanjiTheme::kInkSub, 10.0f, 0);

        bool ownedGear = (item->type == ItemType::Weapon || item->type == ItemType::Armor) && eco.GetItemCount(itemId) > 0;
        std::string btnLabel = ownedGear
            ? data.GetText("ui.shop_owned")
            : data.FormatText("ui.shop_buy_fmt", {std::to_string(item->price)});
        Color btnBg = ownedGear ? Color{154, 144, 126, 255}
                                : (eco.GetGold() >= item->price ? HanjiTheme::kJade : HanjiTheme::kSealRed);
        if (DrawButton(Rectangle{row.x + row.width - 115, row.y + 6, 105, 32}, btnLabel, btnBg, HanjiTheme::kJadeHover)) {
            if (!ownedGear) {
                eco.BuyItem(itemId);
            }
        }
        y += 49.0f;
        if (y > panel.y + panel.height - 62.0f) break;
    }

    // Allow Quest / Talk Dialogue directly from Shop UI
    {
        auto& quests = gm.Quests();
        std::string talkQid;
        size_t talkObjIdx = 0;
        if (quests.FindActiveTalkObjective(npc->id, talkQid, talkObjIdx)) {
            if (DrawButton(Rectangle{panel.x + 20, panel.y + panel.height - 44, 195, 32},
                           data.GetText("npc.service_btn_talk_quest"), HanjiTheme::kSealRed, HanjiTheme::kSealHover)) {
                OpenTalkObjectiveDialogue(*npc, talkQid, talkObjIdx, true);
                return;
            }
        } else if (!quests.FindRelevantQuestForNpc(npc->id).empty()) {
            if (DrawButton(Rectangle{panel.x + 20, panel.y + panel.height - 44, 195, 32},
                           data.GetText("npc.service_btn_quest_offer"), HanjiTheme::kJade, HanjiTheme::kJadeHover)) {
                OpenQuestDialogueForNpc(*npc, true);
                return;
            }
        } else {
            if (DrawButton(Rectangle{panel.x + 20, panel.y + panel.height - 44, 130, 32},
                           data.GetText("npc.service_btn_talk"), HanjiTheme::kIndigo, HanjiTheme::kIndigoHover)) {
                OpenSimpleNpcDialogue(*npc, true);
                return;
            }
        }
    }

    if (DrawButton(Rectangle{panel.x + panel.width - 130, panel.y + panel.height - 44, 110, 32},
                   data.GetText("ui.btn_close"), HanjiTheme::kWood, HanjiTheme::kWoodHover)) {
        m_shopOpen = false;
    }
}

void UIManager::RenderNpcServicePanel() {
    if (!m_serviceOpen) return;
    auto& gm = GameManager::Get();
    const auto& res = gm.Resources();
    const auto& data = gm.Data();
    auto& eco = gm.Economy();
    auto& ent = gm.Entities();
    auto& quests = gm.Quests();
    const NpcSpec* npc = data.GetNpcSpec(m_activeServiceNpcId);
    if (!npc) return;

    const HudWidgetSpec* spec = data.GetHudWidget("shop_panel");
    Rectangle panel = WidgetRect(spec, Rectangle{306.0f, 120.0f, 668.0f, 460.0f});
    panel.height = std::min(panel.height, 444.0f);
    panel = ApplyDraggablePanelRect("service_panel", panel, 40.0f);
    Color bg = spec ? spec->bgColor : HanjiTheme::kPaperBg;
    Color border = spec ? spec->borderColor : HanjiTheme::kBorder;
    Color accent = spec ? spec->accentColor : HanjiTheme::kSealRed;

    DrawHanjiPanel(panel, bg, border, true);
    DrawDragGripIndicator(panel, 40.0f);

    std::string roleTitleKey = "npc.service_title_blacksmith";
    if (npc->role == "innkeeper") roleTitleKey = "npc.service_title_innkeeper";
    else if (npc->role == "dosa") roleTitleKey = "npc.service_title_dosa";

    res.DrawTextKRFit(data.FormatText(roleTitleKey, {npc->name, std::to_string(eco.GetGold())}),
                      panel.x + 22, panel.y + 15, std::max(100.0f, panel.width - 44.0f), 19.5f, accent, 13.0f, 0);
    res.DrawTextKRFit(npc->greeting, panel.x + 22, panel.y + 44, std::max(100.0f, panel.width - 44.0f), 14.0f,
                      HanjiTheme::kInkSub, 10.5f, 0);
    DrawLineEx(Vector2{panel.x + 20, panel.y + 68}, Vector2{panel.x + panel.width - 20, panel.y + 68}, 1.0f, HanjiTheme::kCardBorder);

    float y = panel.y + 80.0f;
    auto drawServiceCard = [&](const std::string& title, const std::string& desc,
                               const std::string& btnText, bool enabled, Color btnBg, Color btnHv) -> bool {
        Rectangle card{panel.x + 20, y, panel.width - 40, 72};
        DrawHanjiCard(card, false, HanjiTheme::kCardBorder);
        float textMaxW = std::max(80.0f, card.width - 172.0f);
        res.DrawTextKRFit(title, card.x + 14, card.y + 9, textMaxW, 16.0f, HanjiTheme::kInkDark, 11.5f, 0);
        res.DrawTextKRWrapped(desc, Rectangle{card.x + 14, card.y + 33, textMaxW, 34.0f}, 12.5f, HanjiTheme::kInkSub, 1.24f);
        Rectangle btnR{card.x + card.width - 148, card.y + 18, 134, 36};
        bool clicked = false;
        if (enabled) {
            clicked = DrawButton(btnR, btnText, btnBg, btnHv);
        } else {
            DrawRectangleRounded(btnR, 0.16f, 4, Color{186, 176, 156, 220});
            DrawRectangleRoundedLinesEx(btnR, 0.16f, 4, 1.0f, HanjiTheme::kCardBorder);
            res.DrawTextKRFit(btnText, btnR.x + 6.0f, btnR.y + 10.0f, btnR.width - 12.0f, 14.0f, HanjiTheme::kInkMuted, 10.0f, 1);
        }
        y += 82.0f;
        return clicked;
    };

    if (npc->role == "blacksmith") {
        int wLv = eco.GetWeaponEnhanceLevel();
        int aLv = eco.GetArmorEnhanceLevel();
        int wCost = eco.GetWeaponEnhanceCost();
        int aCost = eco.GetArmorEnhanceCost();
        bool wMax = (wLv >= EconomyManager::kMaxEnhanceLevel);
        bool aMax = (aLv >= EconomyManager::kMaxEnhanceLevel);

        if (drawServiceCard(
                data.FormatText("npc.bs_weapon_title", {std::to_string(wLv), std::to_string(EconomyManager::kMaxEnhanceLevel)}),
                data.FormatText("npc.bs_weapon_desc", {std::to_string(wLv * 4)}),
                wMax ? data.GetText("npc.bs_btn_max") : data.FormatText("npc.bs_btn_enhance_fmt", {std::to_string(wCost)}),
                !wMax, HanjiTheme::kBronze, HanjiTheme::kBronzeHover)) {
            eco.EnhanceWeapon();
        }
        if (drawServiceCard(
                data.FormatText("npc.bs_armor_title", {std::to_string(aLv), std::to_string(EconomyManager::kMaxEnhanceLevel)}),
                data.FormatText("npc.bs_armor_desc", {std::to_string(aLv * 2), std::to_string(aLv * 15)}),
                aMax ? data.GetText("npc.bs_btn_max") : data.FormatText("npc.bs_btn_enhance_fmt", {std::to_string(aCost)}),
                !aMax, HanjiTheme::kIndigo, HanjiTheme::kIndigoHover)) {
            eco.EnhanceArmor();
        }
        if (!npc->shopItems.empty()) {
            if (drawServiceCard(
                    data.GetText("npc.bs_shop_title"),
                    data.GetText("npc.bs_shop_desc"),
                    data.GetText("npc.bs_btn_shop"),
                    true, HanjiTheme::kJade, HanjiTheme::kJadeHover)) {
                m_serviceOpen = false;
                m_shopOpen = true;
                m_activeShopNpcId = npc->id;
                return;
            }
        }
    } else if (npc->role == "innkeeper") {
        if (drawServiceCard(
                data.GetText("npc.inn_meal1_title"),
                data.GetText("npc.inn_meal1_desc"),
                data.FormatText("npc.service_cost_fmt", {"40"}),
                true, HanjiTheme::kJade, HanjiTheme::kJadeHover)) {
            ent.ApplyInnkeeperMeal(1);
        }
        if (drawServiceCard(
                data.GetText("npc.inn_meal2_title"),
                data.GetText("npc.inn_meal2_desc"),
                data.FormatText("npc.service_cost_fmt", {"70"}),
                true, HanjiTheme::kBronze, HanjiTheme::kBronzeHover)) {
            ent.ApplyInnkeeperMeal(2);
        }
    } else if (npc->role == "dosa") {
        int invested = ent.GetInvestedStatPoints();
        if (drawServiceCard(
                data.FormatText("npc.dosa_reset_title", {std::to_string(invested)}),
                data.GetText("npc.dosa_reset_desc"),
                data.FormatText("npc.service_cost_fmt", {"100"}),
                invested > 0, HanjiTheme::kSealRed, HanjiTheme::kSealHover)) {
            ent.ResetAllocatedStats(100);
        }
        if (drawServiceCard(
                data.GetText("npc.dosa_blessing_title"),
                data.GetText("npc.dosa_blessing_desc"),
                data.FormatText("npc.service_cost_fmt", {"50"}),
                true, HanjiTheme::kIndigo, HanjiTheme::kIndigoHover)) {
            ent.ApplyDosaBlessing(50);
        }
    }

    // Dialogue & Quest buttons on specialized Service / Innkeeper / Shop NPC panels
    float leftBtnX = panel.x + 20.0f;
    std::string talkQid;
    size_t talkObjIdx = 0;
    bool hasTalkObj = quests.FindActiveTalkObjective(npc->id, talkQid, talkObjIdx);
    if (hasTalkObj) {
        if (DrawButton(Rectangle{leftBtnX, panel.y + panel.height - 46, 198, 34},
                       data.GetText("npc.service_btn_talk_quest"), HanjiTheme::kSealRed, HanjiTheme::kSealHover)) {
            OpenTalkObjectiveDialogue(*npc, talkQid, talkObjIdx, true);
            return;
        }
        leftBtnX += 208.0f;
    }

    std::string qid = quests.FindRelevantQuestForNpc(npc->id);
    if (!qid.empty()) {
        QuestStatus qst = quests.GetQuestStatus(qid);
        std::string qBtnKey = "npc.service_btn_quest_active";
        Color qBg = HanjiTheme::kIndigo;
        Color qHv = HanjiTheme::kIndigoHover;
        if (qst == QuestStatus::ReadyToTurnIn) {
            qBtnKey = "npc.service_btn_quest_ready";
            qBg = HanjiTheme::kSealRed;
            qHv = HanjiTheme::kSealHover;
        } else if (qst == QuestStatus::NotStarted) {
            qBtnKey = "npc.service_btn_quest_offer";
            qBg = HanjiTheme::kJade;
            qHv = HanjiTheme::kJadeHover;
        }
        if (DrawButton(Rectangle{leftBtnX, panel.y + panel.height - 46, 198, 34},
                       data.GetText(qBtnKey), qBg, qHv)) {
            OpenQuestDialogueForNpc(*npc, true);
            return;
        }
    } else if (!hasTalkObj) {
        if (DrawButton(Rectangle{leftBtnX, panel.y + panel.height - 46, 132, 34},
                       data.GetText("npc.service_btn_talk"), HanjiTheme::kIndigo, HanjiTheme::kIndigoHover)) {
            OpenSimpleNpcDialogue(*npc, true);
            return;
        }
    }

    if (DrawButton(Rectangle{panel.x + panel.width - 130, panel.y + panel.height - 46, 110, 34},
                   data.GetText("ui.btn_close"), HanjiTheme::kWood, HanjiTheme::kWoodHover)) {
        m_serviceOpen = false;
    }
}

void UIManager::RenderInventoryPanel() {
    if (!m_inventoryOpen) return;
    auto& gm = GameManager::Get();
    const auto& res = gm.Resources();
    const auto& data = gm.Data();
    const auto& input = gm.Input();
    auto& eco = gm.Economy();

    const HudWidgetSpec* spec = data.GetHudWidget("inventory_panel");
    Rectangle panel = ApplyDraggablePanelRect("inventory_panel", WidgetRect(spec, Rectangle{336.0f, 112.0f, 608.0f, 494.0f}), 40.0f);
    Color bg = spec ? spec->bgColor : HanjiTheme::kPaperBg;
    Color border = spec ? spec->borderColor : HanjiTheme::kBorder;
    Color accent = spec ? spec->accentColor : HanjiTheme::kJade;

    DrawHanjiPanel(panel, bg, border, true);
    DrawDragGripIndicator(panel, 40.0f);

    res.DrawTextKRFit(data.GetText("ui.inv_title"), panel.x + 22, panel.y + 15, panel.width - 44, 19.5f, accent, 13.0f, 0);

    std::string eqW = eco.GetEquippedWeaponId().empty() ? data.GetText("ui.inv_none")
                      : data.GetItemSpec(eco.GetEquippedWeaponId())->name;
    if (eco.GetWeaponEnhanceLevel() > 0) {
        eqW += data.FormatText("ui.enhance_badge_fmt", {std::to_string(eco.GetWeaponEnhanceLevel())});
    }
    std::string eqA = eco.GetEquippedArmorId().empty() ? data.GetText("ui.inv_none")
                      : data.GetItemSpec(eco.GetEquippedArmorId())->name;
    if (eco.GetArmorEnhanceLevel() > 0) {
        eqA += data.FormatText("ui.enhance_badge_fmt", {std::to_string(eco.GetArmorEnhanceLevel())});
    }
    res.DrawTextKRFit(data.FormatText("ui.inv_equip_status_fmt", {eqW, eqA}),
                      panel.x + 22, panel.y + 44, std::max(100.0f, panel.width - 44.0f), 14.5f, HanjiTheme::kBronze, 11.0f, 0);
    DrawLineEx(Vector2{panel.x + 20, panel.y + 66}, Vector2{panel.x + panel.width - 20, panel.y + 66}, 1.0f, HanjiTheme::kCardBorder);

    // --- Interactive 4-Slot Consumable Quick-Item Selector Strip ---
    const bool interactive = IsPanelInteractive("inventory_panel") && m_draggingPanelId.empty();
    const Vector2 mp = GetMousePosition();
    const int kQuickCount = EconomyManager::kQuickItemSlotCount;
    m_selectedQuickItemSlot = std::clamp(m_selectedQuickItemSlot, 0, kQuickCount - 1);

    std::array<std::string, EconomyManager::kQuickItemSlotCount> quickKeyLabels;
    for (int i = 0; i < kQuickCount; ++i) {
        quickKeyLabels[static_cast<size_t>(i)] = InputManager::GetKeyDisplayName(input.GetPrimaryKey(QuickItemSlotToInputAction(i)));
    }

    res.DrawTextKRFit(data.GetText("ui.inv_quickbar_header"), panel.x + 22.0f, panel.y + 72.0f,
                      panel.width - 44.0f, 12.0f, HanjiTheme::kInkSub, 9.5f, 0);

    const float qGap = 6.0f;
    const float qCardW = (panel.width - 44.0f - qGap * (kQuickCount - 1)) / static_cast<float>(kQuickCount);
    const float qCardH = 44.0f;
    const float qCardY = panel.y + 89.0f;
    for (int i = 0; i < kQuickCount; ++i) {
        Rectangle qr{panel.x + 22.0f + i * (qCardW + qGap), qCardY, qCardW, qCardH};
        const std::string& qId = eco.GetQuickItemSlot(i);
        const ItemSpec* qItem = qId.empty() ? nullptr : data.GetItemSpec(qId);
        int qCnt = qItem ? eco.GetItemCount(qId) : 0;
        bool selected = (i == m_selectedQuickItemSlot);
        bool hover = interactive && CheckCollisionPointRec(mp, qr);

        Color cardBorder = selected ? HanjiTheme::kSealRed : (hover ? HanjiTheme::kBronze : (qItem ? HanjiTheme::kJade : HanjiTheme::kCardBorder));
        DrawHanjiCard(qr, selected || qItem != nullptr, cardBorder);
        if (selected) {
            DrawRectangleRoundedLinesEx(qr, 0.14f, 4, 2.0f, HanjiTheme::kSealRed);
        }

        std::string slotBadge = data.FormatText("ui.inv_quickslot_badge_fmt", {std::to_string(i + 1), quickKeyLabels[static_cast<size_t>(i)]});
        res.DrawTextKRFit(slotBadge, qr.x + 6.0f, qr.y + 3.0f, qr.width - 12.0f, 11.5f,
                          selected ? HanjiTheme::kSealRed : HanjiTheme::kJade, 9.0f, 0);

        float textX = qr.x + 6.0f;
        if (qItem && qItem->artId > 0) {
            const Texture2D& qTex = res.GetTexture(qItem->artId);
            if (qTex.id != 0) {
                DrawTexturePro(qTex, Rectangle{0, 0, static_cast<float>(qTex.width), static_cast<float>(qTex.height)},
                               Rectangle{qr.x + 6.0f, qr.y + 19.0f, 20.0f, 20.0f}, Vector2{0, 0}, 0.0f,
                               (qCnt > 0) ? WHITE : Color{180, 180, 180, 150});
                textX = qr.x + 30.0f;
            }
        }
        std::string itemLbl = qItem
            ? (qItem->name + " " + data.FormatText("ui.count_fmt", {std::to_string(qCnt)}))
            : data.GetText("ui.inv_quickslot_empty");
        res.DrawTextKRFit(itemLbl, textX, qr.y + 22.0f, std::max(30.0f, qr.x + qr.width - textX - 5.0f), 11.5f,
                          qItem ? ((qCnt > 0) ? HanjiTheme::kInkDark : HanjiTheme::kInkMuted) : HanjiTheme::kInkMuted, 9.0f, 0);

        if (hover) {
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                m_selectedQuickItemSlot = i;
            } else if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
                eco.AssignConsumableToSlot(i, "", true);
            }
        }
    }

    DrawLineEx(Vector2{panel.x + 20.0f, qCardY + qCardH + 7.0f},
               Vector2{panel.x + panel.width - 20.0f, qCardY + qCardH + 7.0f}, 1.0f, HanjiTheme::kCardBorder);

    // --- Inventory Item List (with scroll support & direct 1..4 target slot buttons) ---
    const float listTop = qCardY + qCardH + 13.0f;
    const float listBottom = panel.y + panel.height - 52.0f;
    const float rowH = 44.0f;
    const float rowStep = 49.0f;
    const int visibleRows = std::max(1, static_cast<int>((listBottom - listTop + 5.0f) / rowStep));

    auto invCopy = eco.GetInventory();
    const int invCount = static_cast<int>(invCopy.size());
    const int maxScroll = std::max(0, invCount - visibleRows);
    if (maxScroll > 0 && interactive && CheckCollisionPointRec(mp, panel)) {
        float wheel = GetMouseWheelMove();
        if (wheel > 0.1f) m_inventoryScroll = std::max(0, m_inventoryScroll - 1);
        else if (wheel < -0.1f) m_inventoryScroll = std::min(maxScroll, m_inventoryScroll + 1);
    }
    m_inventoryScroll = std::clamp(m_inventoryScroll, 0, maxScroll);

    float y = listTop;
    if (invCopy.empty()) {
        res.DrawTextKR(data.GetText("ui.inv_empty"), panel.x + 24, y, 16.0f, HanjiTheme::kInkSub);
    } else {
        for (int idx = m_inventoryScroll; idx < invCount && (idx - m_inventoryScroll) < visibleRows; ++idx) {
            const auto& slot = invCopy[static_cast<size_t>(idx)];
            const ItemSpec* item = data.GetItemSpec(slot.itemId);
            if (!item) continue;
            bool equipped = (slot.itemId == eco.GetEquippedWeaponId() || slot.itemId == eco.GetEquippedArmorId());
            Rectangle row{panel.x + 20, y, panel.width - 40, rowH};
            DrawHanjiCard(row, equipped, equipped ? HanjiTheme::kBronze : HanjiTheme::kCardBorder);

            const Texture2D& icon = res.GetTexture(item->artId);
            DrawTexturePro(icon, Rectangle{0, 0, (float)icon.width, (float)icon.height},
                           Rectangle{row.x + 8, row.y + 6, 32, 32}, Vector2{0, 0}, 0.0f, WHITE);

            int qSlot = (item->type == ItemType::Consumable) ? eco.FindQuickItemSlot(slot.itemId) : -1;
            std::string qTag;
            if (qSlot >= 0) {
                qTag = " [" + quickKeyLabels[static_cast<size_t>(qSlot)] + "]";
            }
            std::string title = item->name + " " + data.FormatText("ui.count_fmt", {std::to_string(slot.count)}) +
                                (equipped ? data.GetText("ui.inv_equipped_tag") : "") + qTag;
            float btnReserve = (item->type == ItemType::Consumable) ? 222.0f : 152.0f;
            float textMaxW = std::max(80.0f, row.width - btnReserve);
            res.DrawTextKRFit(title, row.x + 48, row.y + 4, textMaxW, 15.5f,
                              equipped ? HanjiTheme::kSealRed : HanjiTheme::kInkDark, 11.5f, 0);
            res.DrawTextKRFit(item->description, row.x + 48, row.y + 24, textMaxW, 12.5f, HanjiTheme::kInkSub, 10.0f, 0);

            if (item->type == ItemType::Consumable) {
                // Direct 1-click slot assignment buttons for all 4 quick-item slots ([R][T][G][V])
                const float slotBtnW = 30.0f;
                const float slotBtnGap = 4.0f;
                const float useBtnW = 64.0f;
                const float slotsStartX = row.x + row.width - (slotBtnW * kQuickCount + slotBtnGap * (kQuickCount - 1) + 8.0f + useBtnW + 8.0f);
                for (int sIdx = 0; sIdx < kQuickCount; ++sIdx) {
                    Rectangle sb{slotsStartX + sIdx * (slotBtnW + slotBtnGap), row.y + 7.0f, slotBtnW, 30.0f};
                    bool assignedHere = (eco.GetQuickItemSlot(sIdx) == slot.itemId);
                    bool isSelSlot = (sIdx == m_selectedQuickItemSlot);
                    Color sBg = assignedHere ? HanjiTheme::kJade
                                             : (isSelSlot ? HanjiTheme::kBronze : HanjiTheme::kWood);
                    Color sHv = assignedHere ? HanjiTheme::kJadeHover
                                             : (isSelSlot ? HanjiTheme::kBronzeHover : HanjiTheme::kWoodHover);
                    if (DrawButton(sb, quickKeyLabels[static_cast<size_t>(sIdx)], sBg, sHv)) {
                        m_selectedQuickItemSlot = sIdx;
                        eco.AssignConsumableToSlot(sIdx, slot.itemId, true);
                    }
                }
                if (DrawButton(Rectangle{row.x + row.width - useBtnW - 8.0f, row.y + 7.0f, useBtnW, 30.0f},
                               data.GetText("ui.inv_use"), HanjiTheme::kIndigo, HanjiTheme::kIndigoHover)) {
                    eco.UseOrEquipItem(slot.itemId);
                }
            } else if (item->type != ItemType::Quest && !equipped) {
                if (DrawButton(Rectangle{row.x + row.width - 95, row.y + 6, 85, 32}, data.GetText("ui.inv_equip"),
                               HanjiTheme::kIndigo, HanjiTheme::kIndigoHover)) {
                    eco.UseOrEquipItem(slot.itemId);
                }
            }
            y += rowStep;
        }
    }

    if (maxScroll > 0) {
        if (DrawButton(Rectangle{panel.x + 20.0f, panel.y + panel.height - 44.0f, 36.0f, 32.0f},
                       "▲", HanjiTheme::kWood, HanjiTheme::kWoodHover)) {
            m_inventoryScroll = std::max(0, m_inventoryScroll - 1);
        }
        if (DrawButton(Rectangle{panel.x + 62.0f, panel.y + panel.height - 44.0f, 36.0f, 32.0f},
                       "▼", HanjiTheme::kWood, HanjiTheme::kWoodHover)) {
            m_inventoryScroll = std::min(maxScroll, m_inventoryScroll + 1);
        }
        std::string pageTxt = std::to_string(m_inventoryScroll + 1) + "-" +
                              std::to_string(std::min(invCount, m_inventoryScroll + visibleRows)) +
                              " / " + std::to_string(invCount);
        res.DrawTextKRFit(pageTxt, panel.x + 106.0f, panel.y + panel.height - 36.0f, 140.0f, 13.0f, HanjiTheme::kInkSub, 10.0f, 0);
    }

    if (DrawButton(Rectangle{panel.x + panel.width - 130, panel.y + panel.height - 44, 110, 32},
                   data.GetText("ui.btn_close"), HanjiTheme::kWood, HanjiTheme::kWoodHover)) {
        m_inventoryOpen = false;
    }
}

size_t UIManager::GetVisibleQuestLogCount(bool completedTab) const {
    const auto& quests = GameManager::Get().Quests();
    size_t count = 0;
    for (const auto& qp : quests.GetAllProgress()) {
        if (qp.status == QuestStatus::NotStarted) continue;
        if (!completedTab && (qp.status == QuestStatus::Active || qp.status == QuestStatus::ReadyToTurnIn)) {
            ++count;
        } else if (completedTab && qp.status == QuestStatus::Completed) {
            ++count;
        }
    }
    return count;
}

void UIManager::RenderQuestLogPanel() {
    if (!m_questLogOpen) return;
    auto& gm = GameManager::Get();
    const auto& res = gm.Resources();
    const auto& data = gm.Data();
    const auto& quests = gm.Quests();

    const HudWidgetSpec* spec = data.GetHudWidget("quest_log_panel");
    Rectangle basePanel = WidgetRect(spec, Rectangle{326.0f, 138.0f, 628.0f, 442.0f});
    float dragMaxW = std::max(140.0f, basePanel.width - 280.0f);
    Rectangle panel = ApplyDraggablePanelRect("quest_log_panel", basePanel, 40.0f, dragMaxW);
    Color bg = spec ? spec->bgColor : HanjiTheme::kPaperBg;
    Color border = spec ? spec->borderColor : HanjiTheme::kBorder;
    Color accent = spec ? spec->accentColor : HanjiTheme::kSealRed;

    DrawHanjiPanel(panel, bg, border, true);
    DrawDragGripIndicator(panel, 40.0f, dragMaxW);

    res.DrawTextKRFit(data.GetText("ui.quest_log_title"), panel.x + 22, panel.y + 14, 240.0f, 19.5f, accent, 13.0f, 0);

    // Filter strictly to accepted quests (Never expose QuestStatus::NotStarted / unvisited-region quests!)
    std::vector<const QuestProgress*> activeList;
    std::vector<const QuestProgress*> completedList;
    for (const auto& qp : quests.GetAllProgress()) {
        if (qp.status == QuestStatus::ReadyToTurnIn) {
            activeList.push_back(&qp);
        }
    }
    for (const auto& qp : quests.GetAllProgress()) {
        if (qp.status == QuestStatus::Active) {
            activeList.push_back(&qp);
        } else if (qp.status == QuestStatus::Completed) {
            completedList.push_back(&qp);
        }
    }

    // System-issued breakthrough quests (NPC-less) appear at top of Active tab when any skill hits 100% mastery
    auto sysQuests = gm.Skills().GetAvailableBreakthroughQuests();
    std::string tabActiveLbl = data.FormatText("ui.quest_tab_active", {std::to_string(activeList.size() + sysQuests.size())});
    std::string tabDoneLbl = data.FormatText("ui.quest_tab_completed", {std::to_string(completedList.size())});
    Rectangle tabActiveBtn{panel.x + panel.width - 266.0f, panel.y + 11.0f, 118.0f, 28.0f};
    Rectangle tabDoneBtn{panel.x + panel.width - 140.0f, panel.y + 11.0f, 118.0f, 28.0f};
    if (DrawButton(tabActiveBtn, tabActiveLbl,
                   m_questLogTab == 0 ? HanjiTheme::kSealRed : HanjiTheme::kWood,
                   m_questLogTab == 0 ? HanjiTheme::kSealHover : HanjiTheme::kWoodHover)) {
        m_questLogTab = 0;
        m_questLogScroll = 0;
    }
    if (DrawButton(tabDoneBtn, tabDoneLbl,
                   m_questLogTab == 1 ? HanjiTheme::kBronze : HanjiTheme::kWood,
                   m_questLogTab == 1 ? HanjiTheme::kBronzeHover : HanjiTheme::kWoodHover)) {
        m_questLogTab = 1;
        m_questLogScroll = 0;
    }

    DrawLineEx(Vector2{panel.x + 20, panel.y + 44}, Vector2{panel.x + panel.width - 20, panel.y + 44}, 1.0f, HanjiTheme::kCardBorder);

    const auto& visibleList = (m_questLogTab == 0) ? activeList : completedList;
    const int kSysCount = (m_questLogTab == 0) ? static_cast<int>(sysQuests.size()) : 0;
    const int totalVisibleCount = kSysCount + static_cast<int>(visibleList.size());
    const int kPerPage = 3;
    int maxScroll = std::max(0, totalVisibleCount - kPerPage);
    float wheel = GetMouseWheelMove();
    if (IsPanelInteractive("quest_log_panel") && wheel != 0.0f) {
        m_questLogScroll -= (wheel > 0.0f) ? 1 : -1;
    }
    m_questLogScroll = std::clamp(m_questLogScroll, 0, maxScroll);

    float y = panel.y + 56.0f;
    if (totalVisibleCount == 0) {
        Rectangle emptyCard{panel.x + 20.0f, y + 18.0f, panel.width - 40.0f, 116.0f};
        DrawHanjiCard(emptyCard, false, HanjiTheme::kCardBorder);
        std::string emptyTitle = data.GetText(m_questLogTab == 0 ? "ui.quest_log_empty_active" : "ui.quest_log_empty_completed");
        res.DrawTextKRFit(emptyTitle, emptyCard.x + 18.0f, emptyCard.y + 28.0f, emptyCard.width - 36.0f, 16.5f,
                          HanjiTheme::kInkSub, 12.0f, 1);
        if (m_questLogTab == 0) {
            res.DrawTextKRFit(data.GetText("hud.quest_none_hint"), emptyCard.x + 18.0f, emptyCard.y + 62.0f,
                              emptyCard.width - 36.0f, 13.5f, HanjiTheme::kIndigo, 10.5f, 1);
        }
    } else {
        for (int idx = m_questLogScroll; idx < totalVisibleCount && idx < m_questLogScroll + kPerPage; ++idx) {
            if (idx < kSysCount) {
                const auto& sq = sysQuests[static_cast<size_t>(idx)];
                const SkillSpec* sk = data.GetSkillSpec(sq.skillId);
                if (!sk) continue;
                Rectangle card{panel.x + 20, y, panel.width - 40, 88};
                DrawHanjiCard(card, true, HanjiTheme::kIndigo);
                float cardTextW = std::max(100.0f, card.width - 158.0f);
                std::string title = data.FormatText("mindscape.sys_quest_title_fmt", {
                    sk->name, gm.Skills().FormatSkillTierText(sq.fromTier), gm.Skills().FormatSkillTierText(sq.toTier)
                });
                res.DrawTextKRFit(title, card.x + 14, card.y + 8, cardTextW, 15.0f, HanjiTheme::kIndigo, 11.0f, 0);
                std::string descKey = sq.banPlayerDosul
                    ? "mindscape.sys_quest_desc_martial_geuk"
                    : (sq.requiresKarma ? "mindscape.sys_quest_desc_dosul_geuk" : "mindscape.sys_quest_desc_normal");
                res.DrawTextKRFit(data.GetText(descKey), card.x + 14, card.y + 32, cardTextW, 12.0f, HanjiTheme::kInkSub, 9.5f, 0);
                std::string condTxt;
                bool canStart = gm.Skills().CanStartBreakthrough(sq.skillId, &condTxt);
                res.DrawTextKRFit(canStart ? data.GetText("mindscape.sys_quest_ready_hint") : condTxt,
                                  card.x + 14, card.y + 58, cardTextW, 12.0f, canStart ? HanjiTheme::kJade : HanjiTheme::kSealRed, 9.5f, 0);
                Rectangle goBtn{card.x + card.width - 134.0f, card.y + 24.0f, 120.0f, 38.0f};
                if (DrawButton(goBtn, data.GetText("mindscape.btn_enter_trial"),
                               canStart ? HanjiTheme::kIndigo : HanjiTheme::kWood,
                               canStart ? HanjiTheme::kIndigoHover : HanjiTheme::kWoodHover)) {
                    gm.Entities().StartMindscapeTrial(sq.skillId);
                }
                y += 96.0f;
                continue;
            }
            const auto& qp = *visibleList[static_cast<size_t>(idx - kSysCount)];
            const QuestSpec* qs = data.GetQuestSpec(qp.questId);
            if (!qs) continue;

            bool activeOrReady = (qp.status == QuestStatus::Active || qp.status == QuestStatus::ReadyToTurnIn);
            Rectangle card{panel.x + 20, y, panel.width - 40, 88};
            DrawHanjiCard(card, activeOrReady, qp.status == QuestStatus::ReadyToTurnIn ? HanjiTheme::kJade : HanjiTheme::kCardBorder);

            std::string stKey = "ui.quest_st_active";
            Color stColor = HanjiTheme::kIndigo;
            if (qp.status == QuestStatus::ReadyToTurnIn) { stKey = "ui.quest_st_ready"; stColor = HanjiTheme::kJade; }
            else if (qp.status == QuestStatus::Completed) { stKey = "ui.quest_st_completed"; stColor = HanjiTheme::kBronze; }

            float cardTextW = std::max(100.0f, card.width - 28.0f);
            res.DrawTextKRFit(qs->title + "  " + data.GetText(stKey), card.x + 14, card.y + 6, cardTextW, 15.5f, stColor, 11.5f, 0);
            res.DrawTextKRFit(qs->description, card.x + 14, card.y + 27, cardTextW, 12.5f, HanjiTheme::kInkSub, 10.0f, 0);

            std::string objLine = data.GetText("ui.quest_progress_prefix");
            for (size_t i = 0; i < qs->objectives.size(); ++i) {
                if (i > 0) objLine += "  |  ";
                objLine += qs->objectives[i].targetName + " " +
                           std::to_string(qp.counts[i]) + "/" + std::to_string(qs->objectives[i].requiredCount);
            }
            res.DrawTextKRFit(objLine, card.x + 14, card.y + 47, cardTextW, 13.0f, HanjiTheme::kInkDark, 10.0f, 0);
            std::string rewardLine = data.FormatText("ui.quest_reward_fmt", {
                std::to_string(qs->rewardGold), std::to_string(qs->rewardExp)
            });
            if (qs->rewardStatPoints > 0 || !qs->rewardBonusStats.empty()) {
                rewardLine += "   |   " + data.FormatText("ui.quest_stat_reward_fmt", {
                    std::to_string(qs->rewardStatPoints),
                    gm.Entities().FormatBonusStatsSummary(qs->rewardBonusStats)
                });
            }
            res.DrawTextKRFit(rewardLine, card.x + 14, card.y + 66, cardTextW, 12.0f, HanjiTheme::kBronze, 9.5f, 0);
            y += 96.0f;
        }
    }

    if (maxScroll > 0) {
        std::string pageInfo = data.FormatText("ui.page_range_fmt", {
            std::to_string(m_questLogScroll + 1),
            std::to_string(std::min(totalVisibleCount, m_questLogScroll + kPerPage)),
            std::to_string(totalVisibleCount)
        });
        res.DrawTextKR(pageInfo, panel.x + 178, panel.y + panel.height - 36, 14.0f, HanjiTheme::kInkSub);
        if (DrawButton(Rectangle{panel.x + 20, panel.y + panel.height - 44, 70, 32},
                       data.GetText("ui.btn_scroll_up"), HanjiTheme::kWood, HanjiTheme::kWoodHover)) {
            m_questLogScroll = std::max(0, m_questLogScroll - 1);
        }
        if (DrawButton(Rectangle{panel.x + 98, panel.y + panel.height - 44, 70, 32},
                       data.GetText("ui.btn_scroll_down"), HanjiTheme::kWood, HanjiTheme::kWoodHover)) {
            m_questLogScroll = std::min(maxScroll, m_questLogScroll + 1);
        }
    }

    if (DrawButton(Rectangle{panel.x + panel.width - 130, panel.y + panel.height - 44, 110, 32},
                   data.GetText("ui.btn_close"), HanjiTheme::kWood, HanjiTheme::kWoodHover)) {
        m_questLogOpen = false;
    }
}

static void CollectEffectTags(const std::vector<SkillEffectSpec>& effects, std::vector<std::string>& outTags) {
    for (const auto& ef : effects) {
        if (ef.type != "vfx" && std::find(outTags.begin(), outTags.end(), ef.type) == outTags.end()) {
            outTags.push_back(ef.type);
        }
        CollectEffectTags(ef.onHitEffects, outTags);
        CollectEffectTags(ef.onExplodeEffects, outTags);
    }
}

void UIManager::RenderSkillPanel() {
    if (!m_skillBookOpen) return;
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const auto& res = gm.Resources();
    const auto& input = gm.Input();
    const auto& ent = gm.Entities();
    auto& skills = gm.Skills();
    const auto& player = ent.GetPlayer();

    const HudWidgetSpec* spec = data.GetHudWidget("skill_panel");
    Rectangle basePanel = WidgetRect(spec, Rectangle{206.0f, 70.0f, 868.0f, 578.0f});
    float dragMaxW = std::max(160.0f, basePanel.width - 460.0f);
    Rectangle panel = ApplyDraggablePanelRect("skill_panel", basePanel, 44.0f, dragMaxW);
    Color bg = spec ? spec->bgColor : HanjiTheme::kPaperBg;
    Color border = spec ? spec->borderColor : HanjiTheme::kBorder;
    Color accent = spec ? spec->accentColor : HanjiTheme::kSealRed;

    DrawHanjiPanel(panel, bg, border, true);
    DrawDragGripIndicator(panel, 44.0f, dragMaxW);

    res.DrawTextKRFit(data.GetText("skill.panel_title"), panel.x + 22, panel.y + 12, panel.width - 475, 20.0f, accent, 13.0f, 0);

    int unlockedSlots = skills.GetUnlockedSlotCount();
    int maxSlots = skills.GetMaxSlotCount();
    m_selectedSkillSlot = std::clamp(m_selectedSkillSlot, 0, std::max(0, unlockedSlots - 1));

    res.DrawTextKRFit(data.FormatText("skill.slots_header_fmt", {std::to_string(unlockedSlots), std::to_string(maxSlots)}),
                      panel.x + 22, panel.y + 38, panel.width - 240, 12.5f, HanjiTheme::kInkSub, 10.0f, 0);

    // Dedicated Gyeonggong (경공) Slot Pill in top bar
    {
        Rectangle gSlot{panel.x + panel.width - 445.0f, panel.y + 12.0f, 232.0f, 30.0f};
        const std::string& gsid = skills.GetEquippedGyeonggongId();
        const SkillSpec* gsk = gsid.empty() ? nullptr : data.GetSkillSpec(gsid);
        DrawHanjiCard(gSlot, gsk != nullptr, HanjiTheme::kJade);
        std::string gKey = InputManager::GetKeyDisplayName(input.GetPrimaryKey(InputAction::Gyeonggong));
        std::string gLabel = data.FormatText("skill.gyeonggong_slot_fmt",
                                             {gKey, gsk ? gsk->name : data.GetText("action.empty_slot")});
        float gTextMaxW = gsk ? (gSlot.width - 52.0f) : (gSlot.width - 14.0f);
        res.DrawTextKRFit(gLabel, gSlot.x + 8.0f, gSlot.y + 7.5f, std::max(60.0f, gTextMaxW), 12.5f,
                          gsk ? HanjiTheme::kJade : HanjiTheme::kInkMuted, 9.5f, 0);
        if (gsk) {
            Rectangle gUnq{gSlot.x + gSlot.width - 40.0f, gSlot.y + 5.0f, 35.0f, 20.0f};
            if (DrawButton(gUnq, data.GetText("skill.btn_unequip"), HanjiTheme::kSealRed, HanjiTheme::kSealHover)) {
                skills.UnequipGyeonggong();
            }
        }
    }

    // Slot Expand button (+1 up to max 10)
    Rectangle expandBtn{panel.x + panel.width - 205.0f, panel.y + 12.0f, 185.0f, 30.0f};
    if (unlockedSlots < maxSlots) {
        std::string expLabel = data.FormatText("skill.expand_btn_fmt", {std::to_string(skills.GetSlotExpandGoldCost())});
        if (DrawButton(expandBtn, expLabel, HanjiTheme::kJade, HanjiTheme::kJadeHover)) {
            skills.ExpandEquipSlot(true, true);
        }
    } else {
        DrawHanjiCard(expandBtn, true, HanjiTheme::kBronze);
        res.DrawTextKRFit(data.GetText("skill.expand_max"), expandBtn.x + 6.0f, expandBtn.y + 7.0f,
                          expandBtn.width - 12.0f, 13.5f, HanjiTheme::kBronze, 10.0f, 1);
    }

    // --- Top Section: Equipped Active Slots (compact 44px rows, max 2 rows = 10 slots) ---
    const int slotsPerRow = 5;
    const float slotGap = 8.0f;
    const float slotW = (panel.width - 44.0f - slotGap * (slotsPerRow - 1)) / static_cast<float>(slotsPerRow);
    const float slotH = 44.0f;
    const float slotsStartY = panel.y + 58.0f;
    Vector2 mp = GetMousePosition();
    bool mouseClick = IsPanelInteractive("skill_panel") && m_draggingPanelId.empty() && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);

    for (int i = 0; i < unlockedSlots; ++i) {
        int col = i % slotsPerRow;
        int row = i / slotsPerRow;
        Rectangle sr{panel.x + 22.0f + col * (slotW + slotGap), slotsStartY + row * (slotH + 5.0f), slotW, slotH};
        bool selected = (i == m_selectedSkillSlot);
        bool hover = !m_exitDialogOpen && CheckCollisionPointRec(mp, sr);

        DrawHanjiCard(sr, selected || hover, selected ? HanjiTheme::kSealRed : (hover ? HanjiTheme::kBronze : HanjiTheme::kCardBorder));

        const std::string& sid = skills.GetEquippedSkillId(i);
        const SkillSpec* sk = sid.empty() ? nullptr : data.GetSkillSpec(sid);
        if (sk) {
            Color schoolBar = (sk->school == SkillSchool::Dosul) ? HanjiTheme::kIndigo : HanjiTheme::kSealRed;
            DrawRectangleRounded(Rectangle{sr.x + 2.0f, sr.y + 4.0f, 3.5f, sr.height - 8.0f}, 0.5f, 2, schoolBar);
        }

        std::string keyBadge = "[" + InputManager::GetKeyDisplayName(input.GetPrimaryKey(SkillSlotToInputAction(i))) + "]";
        res.DrawTextKR(keyBadge, sr.x + 9.0f, sr.y + 4.0f, 11.5f, accent);

        res.DrawTextKRFit(sk ? sk->name : data.GetText("action.empty_slot"),
                          sr.x + 9.0f, sr.y + 22.0f, std::max(30.0f, sr.width - 16.0f), 12.5f,
                          sk ? HanjiTheme::kInkDark : HanjiTheme::kInkMuted, 9.5f, 0);

        // Unequip mini button
        bool clickedUnequip = false;
        if (sk) {
            Rectangle unqBtn{sr.x + sr.width - 40.0f, sr.y + 3.0f, 35.0f, 18.0f};
            if (DrawButton(unqBtn, data.GetText("skill.btn_unequip"), HanjiTheme::kSealRed, HanjiTheme::kSealHover)) {
                skills.UnequipSlot(i);
                clickedUnequip = true;
            }
        }
        if (hover && mouseClick && !clickedUnequip) {
            m_selectedSkillSlot = i;
        }
    }

    // --- School / Kind Filter Tab Strip ---
    int slotRows = (unlockedSlots + slotsPerRow - 1) / slotsPerRow;
    float tabY = slotsStartY + slotRows * (slotH + 5.0f) + 6.0f;
    struct FilterTabDef {
        int id;
        const char* labelKey;
        Color activeBg;
        Color hoverBg;
    };
    const FilterTabDef tabs[5] = {
        {0, "skill.tab_all",        HanjiTheme::kBronze,  HanjiTheme::kBronzeHover},
        {1, "skill.tab_martial",    HanjiTheme::kSealRed, HanjiTheme::kSealHover},
        {2, "skill.tab_dosul",      HanjiTheme::kIndigo,  HanjiTheme::kIndigoHover},
        {3, "skill.tab_gyeonggong", Color{36, 132, 124, 255}, Color{48, 162, 152, 255}},
        {4, "skill.tab_passive",    HanjiTheme::kJade,    HanjiTheme::kJadeHover},
    };
    float tabGap = 7.0f;
    float tabW = (panel.width - 44.0f - tabGap * 4.0f) / 5.0f;
    for (int t = 0; t < 5; ++t) {
        Rectangle tr{panel.x + 22.0f + t * (tabW + tabGap), tabY, tabW, 28.0f};
        bool active = (m_skillFilterTab == tabs[t].id);
        Color tBg = active ? tabs[t].activeBg : Color{216, 204, 178, 245};
        Color tHv = active ? tabs[t].hoverBg : Color{234, 222, 196, 255};
        bool hover = !m_exitDialogOpen && CheckCollisionPointRec(mp, tr);
        DrawRectangleRounded(tr, 0.16f, 4, hover ? tHv : tBg);
        DrawRectangleRoundedLinesEx(tr, 0.16f, 4, active ? 1.8f : 1.0f, active ? HanjiTheme::kInkDark : HanjiTheme::kCardBorder);
        res.DrawTextKRFit(data.GetText(tabs[t].labelKey), tr.x + 6.0f, tr.y + 6.0f, tr.width - 12.0f, 13.0f,
                          active ? Color{252, 246, 234, 255} : HanjiTheme::kInkDark, 9.5f, 1);
        if (hover && mouseClick) {
            if (m_skillFilterTab != tabs[t].id) {
                m_skillFilterTab = tabs[t].id;
                m_skillBookScroll = 0;
            }
        }
    }

    // Collect & categorize skills by School (Martial vs Dosul), keeping Active -> Gyeonggong -> Passive order
    const auto& allSkills = data.GetAllSkills();
    std::vector<const SkillSpec*> martialSkills;
    std::vector<const SkillSpec*> dosulSkills;
    std::vector<const SkillSpec*> filteredSkills;
    int martialActiveCnt = 0, martialPassiveCnt = 0;
    int dosulActiveCnt = 0, dosulPassiveCnt = 0;

    auto pushOrdered = [&](std::vector<const SkillSpec*>& out, auto pred) {
        for (const auto& sk : allSkills) {
            if (sk.kind == SkillKind::Active && pred(sk)) out.push_back(&sk);
        }
        for (const auto& sk : allSkills) {
            if (sk.kind == SkillKind::Gyeonggong && pred(sk)) out.push_back(&sk);
        }
        for (const auto& sk : allSkills) {
            if (sk.kind == SkillKind::Passive && pred(sk)) out.push_back(&sk);
        }
    };

    pushOrdered(martialSkills, [](const SkillSpec& sk) { return sk.school == SkillSchool::Martial; });
    pushOrdered(dosulSkills, [](const SkillSpec& sk) { return sk.school == SkillSchool::Dosul; });
    for (const auto* sk : martialSkills) {
        if (sk->kind == SkillKind::Passive) ++martialPassiveCnt;
        else ++martialActiveCnt;
    }
    for (const auto* sk : dosulSkills) {
        if (sk->kind == SkillKind::Passive) ++dosulPassiveCnt;
        else ++dosulActiveCnt;
    }

    if (m_skillFilterTab == 1) {
        filteredSkills = martialSkills;
    } else if (m_skillFilterTab == 2) {
        filteredSkills = dosulSkills;
    } else if (m_skillFilterTab == 3) {
        for (const auto& sk : allSkills) {
            if (sk.kind == SkillKind::Gyeonggong) filteredSkills.push_back(&sk);
        }
    } else if (m_skillFilterTab == 4) {
        for (const auto& sk : allSkills) {
            if (sk.kind == SkillKind::Passive && sk.school == SkillSchool::Martial) filteredSkills.push_back(&sk);
        }
        for (const auto& sk : allSkills) {
            if (sk.kind == SkillKind::Passive && sk.school == SkillSchool::Dosul) filteredSkills.push_back(&sk);
        }
    }

    // Helper: Render a single skill card (Active, Gyeonggong & Passive, with School & Kind badges)
    auto drawSkillCard = [&](const SkillSpec& sk, Rectangle card) {
        bool isPassive = (sk.kind == SkillKind::Passive);
        bool isGyeonggong = (sk.kind == SkillKind::Gyeonggong);
        bool unlocked = isPassive ? skills.IsPassiveActive(sk.id)
                                  : (skills.IsSkillUnlocked(sk.id) || (player.level >= sk.unlockLevel));
        int eqSlot = (isPassive || isGyeonggong) ? -1 : skills.FindEquippedSlot(sk.id);
        bool eqGyeonggong = isGyeonggong && (skills.GetEquippedGyeonggongId() == sk.id);
        Color schoolCol = (sk.school == SkillSchool::Dosul) ? HanjiTheme::kIndigo : HanjiTheme::kSealRed;
        Color tealCol{36, 132, 124, 255};
        Color tealHover{48, 162, 152, 255};
        Color cardBorder = isPassive
            ? (unlocked ? HanjiTheme::kJade : HanjiTheme::kCardBorder)
            : (eqGyeonggong ? tealCol : (eqSlot >= 0 ? HanjiTheme::kBronze : HanjiTheme::kCardBorder));

        DrawHanjiCard(card, isPassive ? unlocked : (eqSlot >= 0 || eqGyeonggong), cardBorder);

        // Left vertical school accent stripe
        DrawRectangleRounded(Rectangle{card.x + 2.0f, card.y + 4.0f, 4.0f, card.height - 8.0f}, 0.5f, 2,
                             isGyeonggong ? tealCol : schoolCol);

        // Icon
        const Texture2D& icon = res.GetTexture(sk.iconArtId);
        float srcW = (icon.width >= icon.height * 2) ? static_cast<float>(icon.height) : static_cast<float>(icon.width);
        DrawTexturePro(icon, Rectangle{0, 0, srcW, static_cast<float>(icon.height)},
                       Rectangle{card.x + 10.0f, card.y + 8.0f, 28.0f, 28.0f}, Vector2{0, 0}, 0.0f, unlocked ? WHITE : GRAY);

        // Badges + Name row
        float badgeX = card.x + 43.0f;
        float badgeY = card.y + 6.0f;
        std::string schoolTxt = skills.FormatSkillSchoolText(sk.school);
        float schoolW = std::clamp(res.MeasureTextKR(schoolTxt, 10.0f) + 10.0f, 32.0f, 48.0f);
        DrawRectangleRounded(Rectangle{badgeX, badgeY, schoolW, 16.0f}, 0.3f, 4, schoolCol);
        res.DrawTextKRFit(schoolTxt, badgeX + 2.0f, badgeY + 2.5f, schoolW - 4.0f, 10.0f,
                          Color{252, 246, 234, 255}, 8.5f, 1);

        float kindX = badgeX + schoolW + 4.0f;
        const char* kindKey = isPassive ? "skill.kind.passive" : (isGyeonggong ? "skill.kind.gyeonggong" : "skill.kind.active");
        std::string kindTxt = data.GetText(kindKey);
        Color kindBg = isPassive ? HanjiTheme::kJade : (isGyeonggong ? tealCol : HanjiTheme::kWood);
        float kindW = std::clamp(res.MeasureTextKR(kindTxt, 10.0f) + 10.0f, 32.0f, 48.0f);
        DrawRectangleRounded(Rectangle{kindX, badgeY, kindW, 16.0f}, 0.3f, 4, kindBg);
        res.DrawTextKRFit(kindTxt, kindX + 2.0f, badgeY + 2.5f, kindW - 4.0f, 10.0f,
                          Color{252, 246, 234, 255}, 8.5f, 1);

        float nameX = kindX + kindW + 6.0f;
        float rightBtnX = card.x + card.width - 78.0f;
        float nameMaxW = std::max(40.0f, rightBtnX - nameX - 4.0f);
        SkillMasteryState mst = skills.GetSkillMastery(sk.id);
        std::string tierTxt = skills.FormatSkillTierText(mst.tier);
        std::string nameWithTier = sk.name + " [" + tierTxt + "]";
        res.DrawTextKRFit(nameWithTier, nameX, card.y + 6.0f, nameMaxW, 14.0f,
                          unlocked ? HanjiTheme::kInkDark : HanjiTheme::kInkMuted, 10.0f, 0);

        // Meta row (Mastery % + Cost/Cooldown for Active & Gyeonggong, Trigger/Internal CD for Passive)
        float metaMaxW = std::max(60.0f, rightBtnX - (card.x + 43.0f) - 4.0f);
        std::string meta;
        Color metaCol = isGyeonggong ? tealCol : HanjiTheme::kIndigo;
        std::string masteryTxt = data.FormatText("skill.mastery_pct_fmt", {std::to_string(static_cast<int>(std::round(mst.masteryPct)))});
        if (isPassive) {
            meta = masteryTxt + " | " + skills.FormatPassiveTriggerText(sk);
            metaCol = (sk.passiveTrigger == PassiveTrigger::Always) ? HanjiTheme::kJade : HanjiTheme::kBronze;
        } else {
            char cdBuf[16];
            std::snprintf(cdBuf, sizeof(cdBuf), "%.1f", sk.cooldown);
            meta = masteryTxt + " | " + skills.FormatSkillCostText(sk) + " | " + data.FormatText("skill.cd_fmt", {cdBuf});
            if (eqGyeonggong) {
                meta += " [" + data.GetText("skill.gyeonggong_equipped_tag") + "]";
            } else if (eqSlot >= 0) {
                meta += " [" + data.FormatText("skill.equipped_slot_fmt", {std::to_string(eqSlot + 1)}) + "]";
            }
        }
        res.DrawTextKRFit(meta, card.x + 43.0f, card.y + 24.5f, metaMaxW, 10.8f, metaCol, 8.8f, 0);

        // Detail / Base Passive / Effect Tags row
        float bodyMaxW = std::max(80.0f, card.width - 20.0f);
        if (isPassive && !sk.passiveBonusStats.empty()) {
            std::string statLine = ent.FormatBonusStatsSummary(sk.passiveBonusStats);
            res.DrawTextKRFit(statLine, card.x + 10.0f, card.y + 42.5f, bodyMaxW, 10.8f, HanjiTheme::kJade, 8.8f, 0);
        } else {
            std::string tagLine;
            if (!sk.basePassiveId.empty()) {
                if (const SkillSpec* bp = data.GetSkillSpec(sk.basePassiveId)) {
                    tagLine = data.FormatText("skill.base_passive_fmt", {bp->name}) + "  ";
                }
            }
            std::vector<std::string> tags;
            CollectEffectTags(sk.effects, tags);
            for (const auto& t : tags) {
                if (!tagLine.empty()) tagLine += " ";
                tagLine += "[" + data.GetText("skill.tag." + t) + "]";
            }
            res.DrawTextKRFit(tagLine, card.x + 10.0f, card.y + 42.5f, bodyMaxW, 10.8f, HanjiTheme::kBronze, 8.8f, 0);
        }
        res.DrawTextKRFit(sk.description, card.x + 10.0f, card.y + 60.0f, bodyMaxW, 10.8f, HanjiTheme::kInkSub, 8.8f, 0);

        // Right Action / Status pill (+ Breakthrough Trial button when Mastery == 100%!)
        bool btReady = unlocked && skills.IsBreakthroughReady(sk.id);
        Rectangle btnR{rightBtnX, card.y + 7.0f, 70.0f, btReady ? 22.0f : 27.0f};
        if (!unlocked) {
            DrawRectangleRounded(btnR, 0.16f, 4, Color{200, 190, 168, 230});
            DrawRectangleRoundedLinesEx(btnR, 0.16f, 4, 1.0f, HanjiTheme::kCardBorder);
            std::string lk = data.FormatText("skill.locked_lv_fmt", {std::to_string(sk.unlockLevel)});
            res.DrawTextKRFit(lk, btnR.x + 4.0f, btnR.y + 7.0f, btnR.width - 8.0f, 10.5f, HanjiTheme::kSealRed, 8.5f, 1);
        } else if (isPassive) {
            DrawSealBadge(btnR, data.GetText("skill.passive_active_badge"), HanjiTheme::kJade, 10.5f);
        } else if (isGyeonggong) {
            if (DrawButton(btnR, data.GetText("skill.btn_equip"), tealCol, tealHover)) {
                skills.UnlockSkill(sk.id, false);
                skills.EquipGyeonggong(sk.id, true);
            }
        } else {
            Color eqBg = (sk.school == SkillSchool::Dosul) ? HanjiTheme::kIndigo : HanjiTheme::kSealRed;
            Color eqHv = (sk.school == SkillSchool::Dosul) ? HanjiTheme::kIndigoHover : HanjiTheme::kSealHover;
            if (DrawButton(btnR, data.GetText("skill.btn_equip"), eqBg, eqHv)) {
                skills.UnlockSkill(sk.id, false);
                skills.EquipSkill(m_selectedSkillSlot, sk.id, true);
            }
        }
        if (btReady) {
            Rectangle btBtn{rightBtnX, card.y + 32.0f, 70.0f, 22.0f};
            if (DrawButton(btBtn, data.GetText("skill.btn_breakthrough"), HanjiTheme::kBronze, HanjiTheme::kBronzeHover)) {
                gm.Entities().StartMindscapeTrial(sk.id);
            }
        }
    };

    // --- Scrollable Skill List Geometry ---
    float listHeaderY = tabY + 34.0f;
    float listStartY = listHeaderY + 28.0f;
    float footerY = panel.y + panel.height - 46.0f;
    const float colGap = 14.0f;
    const float cardW = (panel.width - 44.0f - colGap) / 2.0f;
    const float cardH = 80.0f;
    const float rowStep = cardH + 6.0f;
    int visibleRows = std::max(1, static_cast<int>((footerY - 6.0f - listStartY) / rowStep));

    int totalRows = 0;
    if (m_skillFilterTab == 0) {
        totalRows = static_cast<int>(std::max(martialSkills.size(), dosulSkills.size()));
    } else {
        totalRows = static_cast<int>((filteredSkills.size() + 1) / 2);
    }
    int maxScroll = std::max(0, totalRows - visibleRows);

    float wheel = GetMouseWheelMove();
    if (IsPanelInteractive("skill_panel") && wheel != 0.0f) {
        m_skillBookScroll -= (wheel > 0.0f) ? 1 : -1;
    }
    m_skillBookScroll = std::clamp(m_skillBookScroll, 0, maxScroll);

    if (m_skillFilterTab == 0) {
        // Side-by-side Split View: Left Column = 무술 (Martial), Right Column = 도술 (Dosul)
        Rectangle leftHdr{panel.x + 22.0f, listHeaderY, cardW, 23.0f};
        DrawRectangleRounded(leftHdr, 0.18f, 4, Color{244, 224, 214, 245});
        DrawRectangleRoundedLinesEx(leftHdr, 0.18f, 4, 1.3f, HanjiTheme::kSealRed);
        res.DrawTextKRFit(
            data.FormatText("skill.section_martial_fmt", {std::to_string(martialActiveCnt), std::to_string(martialPassiveCnt)}),
            leftHdr.x + 10.0f, leftHdr.y + 4.0f, leftHdr.width - 20.0f, 13.0f, HanjiTheme::kSealRed, 10.0f, 1);

        Rectangle rightHdr{panel.x + 22.0f + cardW + colGap, listHeaderY, cardW, 23.0f};
        DrawRectangleRounded(rightHdr, 0.18f, 4, Color{220, 232, 244, 245});
        DrawRectangleRoundedLinesEx(rightHdr, 0.18f, 4, 1.3f, HanjiTheme::kIndigo);
        res.DrawTextKRFit(
            data.FormatText("skill.section_dosul_fmt", {std::to_string(dosulActiveCnt), std::to_string(dosulPassiveCnt)}),
            rightHdr.x + 10.0f, rightHdr.y + 4.0f, rightHdr.width - 20.0f, 13.0f, HanjiTheme::kIndigo, 10.0f, 1);

        for (int r = 0; r < visibleRows; ++r) {
            int idx = m_skillBookScroll + r;
            float cy = listStartY + r * rowStep;
            if (idx < static_cast<int>(martialSkills.size())) {
                drawSkillCard(*martialSkills[static_cast<size_t>(idx)], Rectangle{panel.x + 22.0f, cy, cardW, cardH});
            }
            if (idx < static_cast<int>(dosulSkills.size())) {
                drawSkillCard(*dosulSkills[static_cast<size_t>(idx)], Rectangle{panel.x + 22.0f + cardW + colGap, cy, cardW, cardH});
            }
        }
    } else {
        // Focused 2-column grid for selected tab (1=Martial, 2=Dosul, 3=Gyeonggong, 4=Passive)
        Rectangle fullHdr{panel.x + 22.0f, listHeaderY, panel.width - 44.0f, 23.0f};
        Color hdrTint = (m_skillFilterTab == 1) ? Color{244, 224, 214, 245}
                      : (m_skillFilterTab == 2) ? Color{220, 232, 244, 245}
                      : (m_skillFilterTab == 3) ? Color{216, 242, 238, 245}
                                                : Color{218, 238, 228, 245};
        Color hdrLine = (m_skillFilterTab == 1) ? HanjiTheme::kSealRed
                      : (m_skillFilterTab == 2) ? HanjiTheme::kIndigo
                      : (m_skillFilterTab == 3) ? Color{36, 132, 124, 255}
                                                : HanjiTheme::kJade;
        std::string gKey = InputManager::GetKeyDisplayName(input.GetPrimaryKey(InputAction::Gyeonggong));
        std::string hdrText = (m_skillFilterTab == 1)
            ? data.FormatText("skill.section_martial_fmt", {std::to_string(martialActiveCnt), std::to_string(martialPassiveCnt)})
            : (m_skillFilterTab == 2)
                ? data.FormatText("skill.section_dosul_fmt", {std::to_string(dosulActiveCnt), std::to_string(dosulPassiveCnt)})
                : (m_skillFilterTab == 3)
                    ? data.FormatText("skill.section_gyeonggong_fmt", {gKey, std::to_string(filteredSkills.size())})
                    : data.FormatText("skill.section_passive_fmt", {std::to_string(filteredSkills.size())});
        DrawRectangleRounded(fullHdr, 0.18f, 4, hdrTint);
        DrawRectangleRoundedLinesEx(fullHdr, 0.18f, 4, 1.3f, hdrLine);
        res.DrawTextKRFit(hdrText, fullHdr.x + 10.0f, fullHdr.y + 4.0f, fullHdr.width - 20.0f, 13.0f, hdrLine, 10.0f, 1);

        for (int r = 0; r < visibleRows; ++r) {
            int rowIdx = m_skillBookScroll + r;
            float cy = listStartY + r * rowStep;
            for (int c = 0; c < 2; ++c) {
                size_t idx = static_cast<size_t>(rowIdx * 2 + c);
                if (idx >= filteredSkills.size()) break;
                float cx = panel.x + 22.0f + c * (cardW + colGap);
                drawSkillCard(*filteredSkills[idx], Rectangle{cx, cy, cardW, cardH});
            }
        }
    }

    // Bottom scroll controls + Close button
    if (maxScroll > 0) {
        std::string pageInfo = data.FormatText("ui.page_range_fmt", {
            std::to_string(m_skillBookScroll + 1),
            std::to_string(std::min(totalRows, m_skillBookScroll + visibleRows)),
            std::to_string(totalRows)
        });
        res.DrawTextKR(pageInfo, panel.x + 178, footerY + 8.0f, 13.5f, HanjiTheme::kInkSub);
        if (DrawButton(Rectangle{panel.x + 22, footerY, 70, 32},
                       data.GetText("ui.btn_scroll_up"), HanjiTheme::kWood, HanjiTheme::kWoodHover)) {
            m_skillBookScroll = std::max(0, m_skillBookScroll - 1);
        }
        if (DrawButton(Rectangle{panel.x + 100, footerY, 70, 32},
                       data.GetText("ui.btn_scroll_down"), HanjiTheme::kWood, HanjiTheme::kWoodHover)) {
            m_skillBookScroll = std::min(maxScroll, m_skillBookScroll + 1);
        }
    }

    if (DrawButton(Rectangle{panel.x + panel.width - 132, footerY, 110, 32},
                   data.GetText("ui.btn_close"), HanjiTheme::kWood, HanjiTheme::kWoodHover)) {
        m_skillBookOpen = false;
    }
}

void UIManager::RenderStatsPanel() {
    if (!m_statsOpen) return;
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const auto& res = gm.Resources();
    auto& ent = gm.Entities();
    const auto& player = ent.GetPlayer();

    const HudWidgetSpec* spec = data.GetHudWidget("stats_panel");
    Rectangle panel = ApplyDraggablePanelRect("stats_panel", WidgetRect(spec, Rectangle{216.0f, 82.0f, 848.0f, 554.0f}), 40.0f);
    Color bg = spec ? spec->bgColor : HanjiTheme::kPaperBg;
    Color border = spec ? spec->borderColor : HanjiTheme::kBorder;
    Color accent = spec ? spec->accentColor : HanjiTheme::kSealRed;

    DrawHanjiPanel(panel, bg, border, true);
    DrawDragGripIndicator(panel, 40.0f);

    res.DrawTextKRFit(data.GetText("stats.panel_title"), panel.x + 22, panel.y + 14, panel.width - 260, 20.5f, accent, 13.0f, 0);
    std::string ptsTxt = data.FormatText("stats.points_fmt", {std::to_string(player.statPoints)});
    float ptsW = res.MeasureTextKR(ptsTxt, 16.5f);
    res.DrawTextKR(ptsTxt, panel.x + panel.width - ptsW - 24.0f, panel.y + 17, 16.5f,
                   player.statPoints > 0 ? HanjiTheme::kJade : HanjiTheme::kInkMuted);

    // --- Left Column: 4 Primary Stats (STR / AGI / INT / LUK) ---
    float leftX = panel.x + 22.0f;
    float leftW = 392.0f;
    res.DrawTextKR(data.GetText("stats.primary_header"), leftX, panel.y + 48, 14.5f, HanjiTheme::kIndigo);

    struct PrimaryRow {
        PrimaryStat stat;
        const char* nameKey;
        const char* descKey;
        int baseVal;
        int totalVal;
        Color nameColor;
    };
    std::vector<PrimaryRow> rows = {
        {PrimaryStat::Strength,     "stats.str_name", "stats.str_desc", player.baseStr, player.totalStr, HanjiTheme::kSealRed},
        {PrimaryStat::Agility,      "stats.agi_name", "stats.agi_desc", player.baseAgi, player.totalAgi, HanjiTheme::kJade},
        {PrimaryStat::Intelligence, "stats.int_name", "stats.int_desc", player.baseInt, player.totalInt, HanjiTheme::kIndigo},
        {PrimaryStat::Luck,         "stats.luk_name", "stats.luk_desc", player.baseLuk, player.totalLuk, HanjiTheme::kBronze},
    };

    float ry = panel.y + 72.0f;
    for (const auto& r : rows) {
        Rectangle card{leftX, ry, leftW, 51.0f};
        DrawHanjiCard(card, false, HanjiTheme::kCardBorder);

        int bonus = r.totalVal - r.baseVal;
        float statTextW = std::max(80.0f, card.width - 86.0f);
        std::string valTxt = data.FormatText("stats.breakdown_fmt", {
            std::to_string(r.totalVal), std::to_string(r.baseVal), std::to_string(bonus)
        });
        res.DrawTextKRFit(data.GetText(r.nameKey) + "  " + valTxt, card.x + 12, card.y + 5, statTextW, 13.5f, r.nameColor, 10.5f, 0);
        res.DrawTextKRFit(data.GetText(r.descKey), card.x + 12, card.y + 27, statTextW, 10.8f, HanjiTheme::kInkSub, 8.8f, 0);

        Rectangle addBtn{card.x + card.width - 64.0f, card.y + 9.0f, 52.0f, 32.0f};
        if (player.statPoints > 0) {
            if (DrawButton(addBtn, data.GetText("stats.btn_add"), HanjiTheme::kJade, HanjiTheme::kJadeHover)) {
                ent.AllocateStatPoint(r.stat);
            }
        } else {
            DrawRectangleRounded(addBtn, 0.16f, 4, Color{202, 192, 170, 220});
            DrawRectangleRoundedLinesEx(addBtn, 0.16f, 4, 1.0f, HanjiTheme::kCardBorder);
            res.DrawTextKRFit(data.GetText("stats.btn_add"), addBtn.x + 4.0f, addBtn.y + 9.0f, addBtn.width - 8.0f, 14.5f, HanjiTheme::kInkMuted, 11.0f, 1);
        }
        ry += 55.0f;
    }

    // Special Stat Card 1: 도력 (道力) — strictly non-allocatable via level-up points
    {
        Rectangle spCard{leftX, ry + 2.0f, leftW, 56.0f};
        DrawRectangleRounded(spCard, 0.12f, 6, Color{234, 238, 248, 245});
        DrawRectangleRoundedLinesEx(spCard, 0.12f, 6, 1.5f, HanjiTheme::kIndigo);
        float spTextW = std::max(80.0f, spCard.width - 86.0f);
        int dorBonus = player.totalDoryeok - player.baseDoryeok;
        std::string dorVal = (player.totalDoryeok > 0)
            ? data.FormatText("stats.breakdown_fmt", {
                std::to_string(player.totalDoryeok), std::to_string(player.baseDoryeok), std::to_string(dorBonus)
              })
            : data.GetText("stats.doryeok_unawakened");
        res.DrawTextKRFit(data.GetText("stats.doryeok_name") + "  " + dorVal, spCard.x + 12, spCard.y + 6, spTextW, 13.5f, HanjiTheme::kIndigo, 10.5f, 0);
        res.DrawTextKRFit(data.GetText("stats.doryeok_desc"), spCard.x + 12, spCard.y + 30, spCard.width - 24.0f, 10.5f, HanjiTheme::kInkSub, 8.5f, 0);

        Rectangle badgeR{spCard.x + spCard.width - 68.0f, spCard.y + 6.0f, 56.0f, 22.0f};
        DrawSealBadge(badgeR, data.GetText("stats.special_badge"), HanjiTheme::kIndigo, 10.0f);
        ry += 60.0f;
    }

    // Special Stat Card 2: 업 시스템 (선업 / 악업 — 도술 극성 돌파 조건)
    {
        Rectangle kCard{leftX, ry + 2.0f, leftW, 56.0f};
        DrawRectangleRounded(kCard, 0.12f, 6, Color{244, 236, 224, 245});
        DrawRectangleRoundedLinesEx(kCard, 0.12f, 6, 1.5f, HanjiTheme::kBronze);
        int reqKarma = data.GetSkillConfig().dosulGeukseongKarmaRequired;
        int totalKarma = player.goodKarma + player.evilKarma;
        std::string kLine = data.FormatText("stats.karma_values_fmt", {
            std::to_string(player.goodKarma), std::to_string(player.evilKarma),
            std::to_string(totalKarma), std::to_string(reqKarma)
        });
        res.DrawTextKRFit(data.GetText("stats.karma_name"), kCard.x + 12, kCard.y + 6, kCard.width - 90.0f, 13.5f, HanjiTheme::kBronze, 10.5f, 0);
        res.DrawTextKRFit(kLine, kCard.x + 12, kCard.y + 28, kCard.width - 24.0f, 11.5f,
                          totalKarma >= reqKarma ? HanjiTheme::kJade : HanjiTheme::kInkDark, 9.5f, 0);
        Rectangle kBadge{kCard.x + kCard.width - 68.0f, kCard.y + 6.0f, 56.0f, 22.0f};
        DrawSealBadge(kBadge, data.GetText("stats.karma_badge"), HanjiTheme::kBronze, 10.0f);
    }

    // --- Right Column: Combat & Additional Bonus Stats ---
    float rightX = leftX + leftW + 16.0f;
    float rightW = panel.width - 44.0f - leftW - 16.0f;
    res.DrawTextKR(data.GetText("stats.derived_header"), rightX, panel.y + 48, 14.5f, HanjiTheme::kIndigo);

    Rectangle derivedCard{rightX, panel.y + 72.0f, rightW, 330.0f};
    DrawHanjiCard(derivedCard, true, HanjiTheme::kCardBorder);

    char buf1[32], buf2[32], buf3[32];
    std::snprintf(buf1, sizeof(buf1), "%.1f", player.mpRegenPerSec);
    std::snprintf(buf2, sizeof(buf2), "%d", static_cast<int>(std::round(player.moveSpeedMult * 100.0f)));
    std::snprintf(buf3, sizeof(buf3), "%.1f", player.energyRegenPerSec);

    float dy = derivedCard.y + 10.0f;
    float derivedW = std::max(80.0f, derivedCard.width - 28.0f);
    res.DrawTextKRFit(data.FormatText("stats.derived_atk_def_fmt", {
        std::to_string(ent.GetEffectivePlayerAtk()), std::to_string(player.def), std::to_string(player.armorPen)
    }), derivedCard.x + 14, dy, derivedW, 14.0f, HanjiTheme::kSealRed, 10.0f, 0);
    dy += 23.0f;
    res.DrawTextKRFit(data.FormatText("stats.derived_res_fmt", {
        std::to_string(player.maxHp), std::to_string(player.maxMp), buf1, std::to_string(player.maxEnergy), buf3
    }), derivedCard.x + 14, dy, derivedW, 12.5f, HanjiTheme::kInkDark, 9.5f, 0);
    dy += 21.0f;
    res.DrawTextKRFit(data.FormatText("stats.derived_spd_fmt", {buf2}), derivedCard.x + 14, dy, derivedW, 13.0f, HanjiTheme::kJade, 10.0f, 0);
    dy += 25.0f;

    DrawLineEx(Vector2{derivedCard.x + 12, dy - 5}, Vector2{derivedCard.x + derivedCard.width - 12, dy - 5}, 1.0f, HanjiTheme::kCardBorder);

    auto drawExtraRow = [&](const char* key, const std::string& valStr, Color valCol) {
        res.DrawTextKR(data.GetText(key), derivedCard.x + 16, dy, 13.5f, HanjiTheme::kInkSub);
        float vw = res.MeasureTextKR(valStr, 14.0f);
        res.DrawTextKR(valStr, derivedCard.x + derivedCard.width - vw - 16.0f, dy, 14.0f, valCol);
        dy += 26.0f;
    };

    char fbuf[32];
    std::snprintf(fbuf, sizeof(fbuf), "%.1f%%", player.critChancePct);
    drawExtraRow("stats.extra.crit_chance", fbuf, HanjiTheme::kSealRed);
    std::snprintf(fbuf, sizeof(fbuf), "%d%%", static_cast<int>(std::round(player.critDamageMult * 100.0f)));
    drawExtraRow("stats.extra.crit_damage", fbuf, HanjiTheme::kBronze);
    std::snprintf(fbuf, sizeof(fbuf), "%.1f%%", player.evasionPct);
    drawExtraRow("stats.extra.evasion", fbuf, HanjiTheme::kIndigo);
    std::snprintf(fbuf, sizeof(fbuf), "%.1f%%", player.lifestealPct);
    drawExtraRow("stats.extra.lifesteal", fbuf, Color{162, 42, 68, 255});
    std::snprintf(fbuf, sizeof(fbuf), "%d%%", static_cast<int>(std::round(player.skillPowerMult * 100.0f)));
    drawExtraRow("stats.extra.skill_power", fbuf, HanjiTheme::kSealRed);
    std::snprintf(fbuf, sizeof(fbuf), "%d%%", static_cast<int>(std::round(player.dosulPowerMult * 100.0f)));
    drawExtraRow("stats.extra.dosul_power", fbuf, HanjiTheme::kIndigo);
    std::snprintf(fbuf, sizeof(fbuf), "+%.1f%%", player.goldBonusPct);
    drawExtraRow("stats.extra.gold_bonus", fbuf, HanjiTheme::kBronze);
    drawExtraRow("stats.extra.armor_pen", std::to_string(player.armorPen), HanjiTheme::kJade);

    // --- Bottom Section: Bonus Stat Sources (Quests, Special Equipment/Relics & Always-On Passives) ---
    Rectangle srcBox{panel.x + 22.0f, panel.y + 408.0f, panel.width - 44.0f, 90.0f};
    DrawHanjiCard(srcBox, false, HanjiTheme::kCardBorder);
    float srcW = std::max(100.0f, srcBox.width - 24.0f);
    res.DrawTextKRFit(data.GetText("stats.sources_header"), srcBox.x + 12, srcBox.y + 6, srcW, 13.0f, accent, 10.0f, 0);
    res.DrawTextKRFit(data.FormatText("stats.source_quest_fmt", {ent.FormatBonusStatsSummary(player.permanentBonusStats)}),
                      srcBox.x + 12, srcBox.y + 26, srcW, 12.0f, HanjiTheme::kIndigo, 9.5f, 0);
    res.DrawTextKRFit(data.FormatText("stats.source_equip_fmt", {ent.FormatBonusStatsSummary(gm.Economy().GetEquipmentBonusStats())}),
                      srcBox.x + 12, srcBox.y + 46, srcW, 12.0f, HanjiTheme::kBronze, 9.5f, 0);
    res.DrawTextKRFit(data.FormatText("stats.source_passive_fmt", {ent.FormatBonusStatsSummary(gm.Skills().GetPassiveBonusStats())}),
                      srcBox.x + 12, srcBox.y + 66, srcW, 12.0f, HanjiTheme::kJade, 9.5f, 0);

    if (DrawButton(Rectangle{panel.x + panel.width - 132, panel.y + panel.height - 44, 110, 32},
                   data.GetText("ui.btn_close"), HanjiTheme::kWood, HanjiTheme::kWoodHover)) {
        m_statsOpen = false;
    }
}

void UIManager::RenderSettingsPanel() {
    // Keybinding settings are now integrated into the unified ESC System Menu (RenderExitDialog, tab 1).
    if (!m_settingsOpen) return;
    m_settingsOpen = false;
    OpenSystemMenu(1);
}

void UIManager::RenderExitDialog() {
    if (!m_exitDialogOpen) return;
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const auto& res = gm.Resources();
    auto& input = gm.Input();
    auto& save = gm.Save();

    const HudWidgetSpec* spec = data.GetHudWidget("exit_panel");
    Rectangle panel = ApplyDraggablePanelRect("exit_panel", WidgetRect(spec, Rectangle{176.0f, 42.0f, 928.0f, 636.0f}), 42.0f);
    Color bg = spec ? spec->bgColor : HanjiTheme::kPaperBg;
    Color border = spec ? spec->borderColor : HanjiTheme::kBorder;
    Color accent = spec ? spec->accentColor : HanjiTheme::kSealRed;

    bool inGame = (gm.GetScreen() != GameScreen::Title);
    DrawHanjiPanel(panel, bg, border, true);
    DrawDragGripIndicator(panel, 42.0f);

    // 1. Header: Title + current player status (when in-game)
    const std::string& title = inGame ? data.GetText("sysmenu.title") : data.GetText("sysmenu.title_lobby");
    res.DrawTextKRFit(title, panel.x + 24.0f, panel.y + 14.0f, 360.0f, 21.5f, accent, 14.0f, 0);

    if (inGame) {
        const auto& player = gm.Entities().GetPlayer();
        std::string pName = player.name.empty() ? data.GetPlayerSpec().name : player.name;
        const MapSpec* ms = gm.Map().GetCurrentMapSpec();
        std::string mapName = ms ? ms->name : gm.Map().GetCurrentMapId();
        std::string statusLine = data.FormatText("exit.status_fmt", {pName, std::to_string(player.level), mapName});
        res.DrawTextKRFit(statusLine, panel.x + 390.0f, panel.y + 18.0f,
                          std::max(120.0f, panel.width - 414.0f), 14.5f, HanjiTheme::kIndigo, 10.5f, 2);
    }

    // 1.5 Utility UI Quick-Launch Bar (Stats, Skill Book, Inventory, Quest Log, World Map)
    float tabY = panel.y + 50.0f;
    if (inGame) {
        auto kName = [&](InputAction act) { return InputManager::GetKeyDisplayName(input.GetPrimaryKey(act)); };
        const auto& player = gm.Entities().GetPlayer();
        std::string statsLbl = data.FormatText("sysmenu.util_btn_fmt", {data.GetText("action.name_stats"), kName(InputAction::CharacterStats)});
        if (player.statPoints > 0) {
            statsLbl += " (+" + std::to_string(player.statPoints) + ")";
        }
        std::string skillLbl = data.FormatText("sysmenu.util_btn_fmt", {data.GetText("action.name_skillbook"), kName(InputAction::SkillBook)});
        std::string invLbl   = data.FormatText("sysmenu.util_btn_fmt", {data.GetText("action.name_inv"),       kName(InputAction::Inventory)});
        std::string questLbl = data.FormatText("sysmenu.util_btn_fmt", {data.GetText("action.name_quest"),     kName(InputAction::QuestLog)});
        std::string mapLbl   = data.FormatText("sysmenu.util_btn_fmt", {data.GetText("action.name_map"),       kName(InputAction::WorldMap)});

        const float utilY = panel.y + 46.0f;
        const float utilH = 34.0f;
        const float utilGap = 6.0f;
#ifndef JANGBAEK_SHIPPING_BUILD
        const int utilCount = 6;
#else
        const int utilCount = 5;
#endif
        const float utilW = (panel.width - 48.0f - utilGap * static_cast<float>(utilCount - 1)) / static_cast<float>(utilCount);
        float ux = panel.x + 24.0f;

        if (DrawButton(Rectangle{ux, utilY, utilW, utilH}, statsLbl, HanjiTheme::kBronze, HanjiTheme::kWoodHover, true)) {
            OpenUtilityPanelFromSystemMenu("stats_panel");
            return;
        }
        ux += utilW + utilGap;
        if (DrawButton(Rectangle{ux, utilY, utilW, utilH}, skillLbl, HanjiTheme::kBronze, HanjiTheme::kWoodHover, true)) {
            OpenUtilityPanelFromSystemMenu("skill_panel");
            return;
        }
        ux += utilW + utilGap;
        if (DrawButton(Rectangle{ux, utilY, utilW, utilH}, invLbl, HanjiTheme::kBronze, HanjiTheme::kWoodHover, true)) {
            OpenUtilityPanelFromSystemMenu("inventory_panel");
            return;
        }
        ux += utilW + utilGap;
        if (DrawButton(Rectangle{ux, utilY, utilW, utilH}, questLbl, HanjiTheme::kBronze, HanjiTheme::kWoodHover, true)) {
            OpenUtilityPanelFromSystemMenu("quest_log_panel");
            return;
        }
        ux += utilW + utilGap;
        if (DrawButton(Rectangle{ux, utilY, utilW, utilH}, mapLbl, HanjiTheme::kJade, HanjiTheme::kJadeHover, true)) {
            OpenUtilityPanelFromSystemMenu("world_map_panel");
            return;
        }
#ifndef JANGBAEK_SHIPPING_BUILD
        ux += utilW + utilGap;
        Color devBtnBg = gm.IsDevModeEnabled() ? HanjiTheme::kSealRed : HanjiTheme::kIndigo;
        Color devBtnHv = gm.IsDevModeEnabled() ? HanjiTheme::kSealHover : HanjiTheme::kIndigoHover;
        if (DrawButton(Rectangle{ux, utilY, utilW, utilH}, data.GetText("dev.btn_sysmenu"), devBtnBg, devBtnHv, true)) {
            gm.ToggleDevMode();
            if (gm.IsDevModeEnabled()) {
                BringPanelToFront("dev_panel");
            }
            gm.AddToast(data.GetText(gm.IsDevModeEnabled() ? "dev.toggle_on" : "dev.toggle_off"), GOLD, 2.2f);
            return;
        }
#endif
        tabY = utilY + utilH + 8.0f;
    }

    // 2. Top Tab Bar: [Save / Load (Slots 1-N)] | [Keybinding Settings] | [Audio Volume Settings]
    float tabGap = 10.0f;
    float tabW = (panel.width - 48.0f - tabGap * 2.0f) / 3.0f;
    float tabH = 34.0f;

    Color tab0Bg = (m_systemMenuTab == 0) ? HanjiTheme::kIndigo : HanjiTheme::kWood;
    Color tab0Hv = (m_systemMenuTab == 0) ? HanjiTheme::kIndigoHover : HanjiTheme::kWoodHover;
    Color tab1Bg = (m_systemMenuTab == 1) ? HanjiTheme::kIndigo : HanjiTheme::kWood;
    Color tab1Hv = (m_systemMenuTab == 1) ? HanjiTheme::kIndigoHover : HanjiTheme::kWoodHover;
    Color tab2Bg = (m_systemMenuTab == 2) ? HanjiTheme::kIndigo : HanjiTheme::kWood;
    Color tab2Hv = (m_systemMenuTab == 2) ? HanjiTheme::kIndigoHover : HanjiTheme::kWoodHover;

    int totalSlots = std::max(SaveManager::kMaxManualSlots, static_cast<int>(m_saveSlotCache.size()));
    std::string tabSaveLabel = data.FormatText("sysmenu.tab_save_load_dyn", {std::to_string(totalSlots)});
    if (DrawButton(Rectangle{panel.x + 24.0f, tabY, tabW, tabH},
                   tabSaveLabel, tab0Bg, tab0Hv, true)) {
        m_waitingRebind = false;
        m_draggingAudioSlider = -1;
        m_systemMenuTab = 0;
        RefreshSaveSlotCache();
    }
    if (DrawButton(Rectangle{panel.x + 24.0f + tabW + tabGap, tabY, tabW, tabH},
                   data.GetText("sysmenu.tab_keybinds"), tab1Bg, tab1Hv, true)) {
        m_draggingAudioSlider = -1;
        m_systemMenuTab = 1;
    }
    if (DrawButton(Rectangle{panel.x + 24.0f + (tabW + tabGap) * 2.0f, tabY, tabW, tabH},
                   data.GetText("sysmenu.tab_audio"), tab2Bg, tab2Hv, true)) {
        m_waitingRebind = false;
        m_systemMenuTab = 2;
    }

    DrawLineEx(Vector2{panel.x + 22.0f, tabY + tabH + 8.0f},
               Vector2{panel.x + panel.width - 22.0f, tabY + tabH + 8.0f},
               1.2f, HanjiTheme::kCardBorder);

    // 3. Tab Body
    const float bodyTop = tabY + tabH + 16.0f;
    const float footerTop = panel.y + panel.height - 84.0f;

    if (m_systemMenuTab == 0) {
        // Tab 0: Multi-Slot Save / Load (Dynamic Slots 1..N with mouse-wheel & button scroll when > 3)
        const int visibleRows = SaveManager::kMaxManualSlots;
        const int slotCount = static_cast<int>(m_saveSlotCache.size());
        const int maxScroll = std::max(0, slotCount - visibleRows);
        if (maxScroll > 0 && IsPanelInteractive("exit_panel") && CheckCollisionPointRec(GetMousePosition(), panel)) {
            float wheel = GetMouseWheelMove();
            if (wheel > 0.1f) m_saveSlotScrollOffset = std::max(0, m_saveSlotScrollOffset - 1);
            else if (wheel < -0.1f) m_saveSlotScrollOffset = std::min(maxScroll, m_saveSlotScrollOffset + 1);
        }
        m_saveSlotScrollOffset = std::clamp(m_saveSlotScrollOffset, 0, maxScroll);

        std::string subHint = inGame
            ? data.FormatText("sysmenu.save_hint_playing_dyn", {std::to_string(save.GetActiveSlot())})
            : data.FormatText("sysmenu.save_hint_lobby_dyn", {std::to_string(totalSlots)});
        float hintMaxW = (maxScroll > 0) ? (panel.width - 280.0f) : (panel.width - 48.0f);
        res.DrawTextKRFit(subHint, panel.x + 24.0f, bodyTop + 2.0f, std::max(120.0f, hintMaxW), 14.0f, HanjiTheme::kInkSub, 10.5f, 0);

        if (maxScroll > 0) {
            int firstShown = m_saveSlotScrollOffset + 1;
            int lastShown = std::min(slotCount, m_saveSlotScrollOffset + visibleRows);
            std::string rangeTxt = data.FormatText("sysmenu.slot_range_fmt", {
                std::to_string(firstShown), std::to_string(lastShown), std::to_string(slotCount)
            });
            res.DrawTextKRFit(rangeTxt, panel.x + panel.width - 246.0f, bodyTop + 2.0f, 148.0f, 12.5f, HanjiTheme::kIndigo, 9.5f, 2);
            if (DrawButton(Rectangle{panel.x + panel.width - 92.0f, bodyTop - 3.0f, 30.0f, 24.0f},
                           "▲", HanjiTheme::kWood, HanjiTheme::kWoodHover, true)) {
                m_saveSlotScrollOffset = std::max(0, m_saveSlotScrollOffset - 1);
            }
            if (DrawButton(Rectangle{panel.x + panel.width - 56.0f, bodyTop - 3.0f, 30.0f, 24.0f},
                           "▼", HanjiTheme::kWood, HanjiTheme::kWoodHover, true)) {
                m_saveSlotScrollOffset = std::min(maxScroll, m_saveSlotScrollOffset + 1);
            }
        }

        auto formatPlayTime = [](float sec) -> std::string {
            int total = std::max(0, static_cast<int>(sec));
            int h = total / 3600;
            int m = (total % 3600) / 60;
            int s = total % 60;
            char buf[24];
            std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d", h, m, s);
            return std::string(buf);
        };

        float cardY = bodyTop + 28.0f;
        float availBodyH = std::max(240.0f, footerTop - cardY - 12.0f);
        float cardGap = 12.0f;
        float cardH = std::min(114.0f, (availBodyH - cardGap * 2.0f) / 3.0f);
        float cardW = panel.width - 48.0f;

        for (int row = 0; row < visibleRows && (m_saveSlotScrollOffset + row) < slotCount; ++row) {
            int idx = m_saveSlotScrollOffset + row;
            const auto& info = m_saveSlotCache[static_cast<size_t>(idx)];
            int slotNum = info.slot;
            bool isActiveSlot = inGame && (slotNum == save.GetActiveSlot());
            Rectangle card{panel.x + 24.0f, cardY + row * (cardH + cardGap), cardW, cardH};
            DrawHanjiCard(card, info.exists || isActiveSlot,
                          isActiveSlot ? HanjiTheme::kJade : (info.exists ? HanjiTheme::kBronze : HanjiTheme::kCardBorder));

            std::string badgeLabel = data.FormatText("sysmenu.slot_badge_fmt", {std::to_string(slotNum)});
            if (isActiveSlot) {
                badgeLabel += "·" + data.GetText("sysmenu.slot_active_badge");
            }
            DrawSealBadge(Rectangle{card.x + 14.0f, card.y + (card.height - 32.0f) * 0.5f, 84.0f, 32.0f},
                          badgeLabel, isActiveSlot ? HanjiTheme::kJade : (info.exists ? HanjiTheme::kSealRed : HanjiTheme::kWood), 12.5f);

            float infoX = card.x + 112.0f;
            float btnZoneW = inGame ? 302.0f : 238.0f;
            float infoW = std::max(140.0f, card.width - 124.0f - btnZoneW);

            if (info.exists) {
                std::string line1 = data.FormatText("sysmenu.slot_info_fmt", {info.playerName, std::to_string(info.level), info.mapName});
                std::string line2 = data.FormatText("sysmenu.slot_meta_fmt", {info.savedAt, formatPlayTime(info.playTimeSec)});
                res.DrawTextKRFit(line1, infoX, card.y + card.height * 0.5f - 22.0f, infoW, 17.0f, HanjiTheme::kInkDark, 12.0f, 0);
                res.DrawTextKRFit(line2, infoX, card.y + card.height * 0.5f + 6.0f, infoW, 13.5f, HanjiTheme::kInkSub, 10.0f, 0);
            } else {
                res.DrawTextKRFit(data.GetText("sysmenu.slot_empty"), infoX, card.y + card.height * 0.5f - 20.0f,
                                  infoW, 16.5f, HanjiTheme::kInkMuted, 12.0f, 0);
                res.DrawTextKRFit(inGame ? data.GetText("sysmenu.slot_empty_hint") : data.GetText("sysmenu.slot_empty_lobby"),
                                  infoX, card.y + card.height * 0.5f + 6.0f, infoW, 13.0f, HanjiTheme::kInkMuted, 10.0f, 0);
            }

            float btnY = card.y + (card.height - 40.0f) * 0.5f;
            float bx = card.x + card.width - btnZoneW + 8.0f;

            if (inGame) {
                if (DrawButton(Rectangle{bx, btnY, 94.0f, 40.0f},
                               data.GetText("sysmenu.btn_save"), HanjiTheme::kJade, HanjiTheme::kJadeHover, true)) {
                    if (save.SaveGame(slotNum, false)) {
                        RefreshSaveSlotCache();
                    }
                }
                bx += 102.0f;
            }

            // Load button (disabled style when slot is empty)
            float loadW = inGame ? 104.0f : 132.0f;
            Rectangle loadRect{bx, btnY, loadW, 40.0f};
            if (info.exists) {
                if (DrawButton(loadRect, data.GetText("sysmenu.btn_load"), HanjiTheme::kIndigo, HanjiTheme::kIndigoHover, true)) {
                    if (inGame) {
                        save.LoadGame(slotNum, false);
                    } else {
                        gm.ContinueSavedGame(slotNum);
                    }
                    return;
                }
            } else {
                DrawRectangleRounded(loadRect, 0.14f, 4, Color{192, 184, 166, 200});
                DrawRectangleRoundedLinesEx(loadRect, 0.14f, 4, 1.0f, HanjiTheme::kCardBorder);
                res.DrawTextKRFit(data.GetText("sysmenu.btn_load"), loadRect.x + 6.0f, loadRect.y + 12.0f,
                                  loadRect.width - 12.0f, 14.0f, HanjiTheme::kInkMuted, 10.5f, 1);
            }
            bx += loadW + 8.0f;

            // Delete button
            float delW = 74.0f;
            Rectangle delRect{bx, btnY, delW, 40.0f};
            if (info.exists) {
                if (DrawButton(delRect, data.GetText("sysmenu.btn_delete"), HanjiTheme::kSealRed, HanjiTheme::kSealHover, true)) {
                    if (save.DeleteSave(slotNum)) {
                        PushToast(data.FormatText("toast.save_deleted", {std::to_string(slotNum)}), ORANGE, 2.2f);
                        RefreshSaveSlotCache();
                    }
                }
            } else {
                DrawRectangleRounded(delRect, 0.14f, 4, Color{192, 184, 166, 175});
                DrawRectangleRoundedLinesEx(delRect, 0.14f, 4, 1.0f, HanjiTheme::kCardBorder);
                res.DrawTextKRFit(data.GetText("sysmenu.btn_delete"), delRect.x + 6.0f, delRect.y + 12.0f,
                                  delRect.width - 12.0f, 13.5f, HanjiTheme::kInkMuted, 10.0f, 1);
            }
        }
    } else if (m_systemMenuTab == 1) {
        // Tab 1: Integrated Gameplay Settings (Auto/Manual Looting) + Keybinding Settings (3 columns)
        const bool autoLoot = input.IsAutoLootEnabled();
        std::string lootKeyName = InputManager::GetKeyDisplayName(input.GetPrimaryKey(InputAction::LootPickup));
        std::string lootModeText = autoLoot
            ? data.GetText("settings.loot_mode_auto")
            : data.FormatText("settings.loot_mode_manual", {lootKeyName});

        Rectangle lootBar{panel.x + 24.0f, bodyTop - 2.0f, panel.width - 216.0f, 30.0f};
        DrawHanjiCard(lootBar, true, autoLoot ? HanjiTheme::kJade : HanjiTheme::kBronze);
        res.DrawTextKRFit(data.GetText("settings.loot_mode_label"), lootBar.x + 10.0f, lootBar.y + 8.0f,
                          86.0f, 13.5f, HanjiTheme::kInkDark, 10.5f, 0);
        Rectangle lootToggleBtn{lootBar.x + 102.0f, lootBar.y + 3.0f, lootBar.width - 108.0f, lootBar.height - 6.0f};
        if (DrawButton(lootToggleBtn, lootModeText,
                       autoLoot ? HanjiTheme::kJade : HanjiTheme::kIndigo,
                       autoLoot ? HanjiTheme::kJadeHover : HanjiTheme::kIndigoHover, true)) {
            input.ToggleAutoLoot(true);
            bool nowAuto = input.IsAutoLootEnabled();
            PushToast(nowAuto ? data.GetText("toast.loot_mode_auto")
                              : data.FormatText("toast.loot_mode_manual", {lootKeyName}),
                      GOLD, 2.4f);
        }

        if (DrawButton(Rectangle{panel.x + panel.width - 178.0f, bodyTop - 2.0f, 154.0f, 30.0f},
                       data.GetText("settings.reset_btn"), HanjiTheme::kSealRed, HanjiTheme::kSealHover, true)) {
            m_waitingRebind = false;
            input.ResetToDefaults(true);
            PushToast(data.GetText("toast.keybind_reset"), GOLD, 2.2f);
        }

        const auto& bindings = input.GetAllBindings();
        const int cols = 3;
        const int rows = std::max(1, static_cast<int>((bindings.size() + cols - 1) / cols));
        const float colGap = 10.0f;
        const float rowGap = 3.0f;
        const float colW = (panel.width - 48.0f - colGap * (cols - 1)) / static_cast<float>(cols);
        const float gridTop = bodyTop + 34.0f;
        const float availGridH = std::max(200.0f, footerTop - gridTop - 8.0f);
        const float rowH = std::min(38.0f, (availGridH - rowGap * (rows - 1)) / static_cast<float>(rows));

        for (size_t i = 0; i < bindings.size(); ++i) {
            const auto& b = bindings[i];
            int col = static_cast<int>(i % cols);
            int row = static_cast<int>(i / cols);
            float rx = panel.x + 24.0f + col * (colW + colGap);
            float ry = gridTop + row * (rowH + rowGap);

            Rectangle card{rx, ry, colW, rowH};
            bool listening = (m_waitingRebind && m_rebindTargetAction == b.action);
            DrawHanjiCard(card, listening, listening ? HanjiTheme::kSealRed : HanjiTheme::kCardBorder);
            res.DrawTextKRFit(data.GetText(b.labelKey), card.x + 10.0f, card.y + (rowH - 14.0f) * 0.5f,
                              std::max(50.0f, card.width - 108.0f), 13.5f, HanjiTheme::kInkDark, 10.0f, 0);

            std::string keyText = listening
                ? data.GetText("settings.waiting_key")
                : InputManager::GetKeyDisplayName(b.primaryKey);
            Color btnBg = listening ? HanjiTheme::kSealRed : HanjiTheme::kIndigo;
            Color btnHv = listening ? HanjiTheme::kSealHover : HanjiTheme::kIndigoHover;

            Rectangle keyBtn{card.x + card.width - 94.0f, card.y + 4.0f, 86.0f, std::max(24.0f, rowH - 8.0f)};
            if (DrawButton(keyBtn, keyText, btnBg, btnHv, true)) {
                m_waitingRebind = true;
                m_rebindTargetAction = b.action;
            }
        }
    } else {
        // Tab 2: Master / BGM / Combat SFX / UI SFX Volume & Mute Controls (persisted in saves/audio_settings.json)
        auto& audio = gm.Audio();
        const bool canInteract = IsPanelInteractive("exit_panel") && m_draggingPanelId.empty();
        Vector2 mp = GetMousePosition();

        res.DrawTextKRFit(data.GetText("settings.audio_hint"),
                          panel.x + 24.0f, bodyTop + 2.0f, panel.width - 48.0f, 13.5f, HanjiTheme::kInkSub, 10.5f, 0);

        struct AudioChannelRow {
            int index;
            const char* labelKey;
            const char* descKey;
            Color accent;
            float value;
            bool muted;
        };
        const AudioChannelRow rows[4] = {
            {0, "settings.audio_master_label", "settings.audio_master_desc", HanjiTheme::kSealRed, audio.GetMasterVolumeLevel(), audio.IsMasterMuted()},
            {1, "settings.audio_bgm_label",    "settings.audio_bgm_desc",    HanjiTheme::kIndigo,  audio.GetBgmVolumeLevel(),    audio.IsBgmMuted()},
            {2, "settings.audio_sfx_label",    "settings.audio_sfx_desc",    HanjiTheme::kBronze,  audio.GetSfxVolumeLevel(),    audio.IsSfxMuted()},
            {3, "settings.audio_ui_label",     "settings.audio_ui_desc",     HanjiTheme::kJade,    audio.GetUiSfxVolumeLevel(),  audio.IsUiSfxMuted()}
        };

        auto applyChannelVol = [&](int idx, float val, bool persist) {
            float snapped = std::round(std::clamp(val, 0.0f, 1.0f) * 100.0f) / 100.0f;
            if (idx == 0)      audio.SetMasterVolumeLevel(snapped, persist);
            else if (idx == 1) audio.SetBgmVolumeLevel(snapped, persist);
            else if (idx == 2) audio.SetSfxVolumeLevel(snapped, persist);
            else if (idx == 3) audio.SetUiSfxVolumeLevel(snapped, persist);
        };
        auto toggleChannelMute = [&](int idx) {
            if (idx == 0)      audio.SetMasterMuted(!audio.IsMasterMuted(), true);
            else if (idx == 1) audio.SetBgmMuted(!audio.IsBgmMuted(), true);
            else if (idx == 2) audio.SetSfxMuted(!audio.IsSfxMuted(), true);
            else if (idx == 3) audio.SetUiSfxMuted(!audio.IsUiSfxMuted(), true);
        };

        const float actionBarH = 36.0f;
        const float actionBarY = footerTop - actionBarH - 10.0f;
        const float cardStartY = bodyTop + 28.0f;
        const float availCardsH = std::max(220.0f, actionBarY - cardStartY - 12.0f);
        const float cardGap = 10.0f;
        const float cardH = (availCardsH - cardGap * 3.0f) / 4.0f;
        const float cardW = panel.width - 48.0f;

        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT) && m_draggingAudioSlider >= 0) {
            audio.SaveUserSettings();
            m_draggingAudioSlider = -1;
        }

        for (const auto& ch : rows) {
            Rectangle card{panel.x + 24.0f, cardStartY + ch.index * (cardH + cardGap), cardW, cardH};
            const bool effectiveMuted = ch.muted || (ch.index > 0 && audio.IsMasterMuted());
            DrawHanjiCard(card, !effectiveMuted, effectiveMuted ? HanjiTheme::kCardBorder : ch.accent);

            // Left title + description
            const float textW = 310.0f;
            res.DrawTextKRFit(data.GetText(ch.labelKey), card.x + 16.0f, card.y + card.height * 0.5f - 22.0f,
                              textW, 16.5f, effectiveMuted ? HanjiTheme::kInkMuted : HanjiTheme::kInkDark, 12.0f, 0);
            res.DrawTextKRFit(data.GetText(ch.descKey), card.x + 16.0f, card.y + card.height * 0.5f + 5.0f,
                              textW + 12.0f, 12.0f, HanjiTheme::kInkSub, 9.5f, 0);

            // Right-side controls: [-] [=====O-----] [+] [ 80% ] [켜짐/음소거]
            const float ctrlH = 32.0f;
            const float ctrlY = card.y + (card.height - ctrlH) * 0.5f;
            const float muteW = 86.0f;
            const float pctW = 68.0f;
            const float stepW = 34.0f;
            const float gap = 8.0f;

            const float muteX = card.x + card.width - 14.0f - muteW;
            const float pctX = muteX - gap - pctW;
            const float plusX = pctX - gap - stepW;
            const float minusX = card.x + textW + 34.0f;
            const float sliderX = minusX + stepW + gap;
            const float sliderW = std::max(120.0f, plusX - gap - sliderX);

            if (DrawButton(Rectangle{minusX, ctrlY, stepW, ctrlH}, "-", HanjiTheme::kWood, HanjiTheme::kWoodHover, true)) {
                applyChannelVol(ch.index, ch.value - 0.10f, true);
                if (ch.index == 2) audio.PlaySfx("sfx_sword_slash");
                else if (ch.index == 3) audio.PlaySfx("sfx_ui_click");
            }

            Rectangle sliderHit{sliderX - 4.0f, ctrlY, sliderW + 8.0f, ctrlH};
            Rectangle sliderTrack{sliderX, card.y + card.height * 0.5f - 6.0f, sliderW, 12.0f};
            if (canInteract) {
                if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mp, sliderHit)) {
                    m_draggingAudioSlider = ch.index;
                }
                if (m_draggingAudioSlider == ch.index && IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
                    float t = std::clamp((mp.x - sliderTrack.x) / std::max(1.0f, sliderTrack.width), 0.0f, 1.0f);
                    applyChannelVol(ch.index, t, false);
                }
            }

            float curVal = (ch.index == 0) ? audio.GetMasterVolumeLevel()
                         : (ch.index == 1) ? audio.GetBgmVolumeLevel()
                         : (ch.index == 2) ? audio.GetSfxVolumeLevel()
                                           : audio.GetUiSfxVolumeLevel();
            DrawRectangleRounded(sliderTrack, 0.45f, 6, Color{196, 184, 158, 240});
            DrawRectangleRoundedLinesEx(sliderTrack, 0.45f, 6, 1.2f, HanjiTheme::kBorder);

            float fillW = sliderTrack.width * curVal;
            if (fillW > 2.0f) {
                Color fillCol = effectiveMuted ? Color{148, 140, 126, 210} : ch.accent;
                DrawRectangleRounded(Rectangle{sliderTrack.x, sliderTrack.y, fillW, sliderTrack.height}, 0.45f, 6, fillCol);
            }
            float knobX = sliderTrack.x + fillW;
            float knobY = sliderTrack.y + sliderTrack.height * 0.5f;
            DrawCircleV(Vector2{knobX, knobY}, 9.5f, HanjiTheme::kInkDark);
            DrawCircleV(Vector2{knobX, knobY}, 7.2f, effectiveMuted ? Color{176, 168, 152, 255} : Color{250, 242, 222, 255});
            DrawCircleV(Vector2{knobX, knobY}, 3.2f, effectiveMuted ? HanjiTheme::kInkMuted : ch.accent);

            if (DrawButton(Rectangle{plusX, ctrlY, stepW, ctrlH}, "+", HanjiTheme::kWood, HanjiTheme::kWoodHover, true)) {
                applyChannelVol(ch.index, ch.value + 0.10f, true);
                if (ch.index == 2) audio.PlaySfx("sfx_sword_slash");
                else if (ch.index == 3) audio.PlaySfx("sfx_ui_click");
            }

            // Percentage / Muted badge
            Rectangle pctRect{pctX, ctrlY + 1.0f, pctW, ctrlH - 2.0f};
            DrawRectangleRounded(pctRect, 0.16f, 4, Color{234, 224, 198, 240});
            DrawRectangleRoundedLinesEx(pctRect, 0.16f, 4, 1.0f, HanjiTheme::kCardBorder);
            std::string pctText = ch.muted
                ? data.GetText("settings.audio_muted_badge")
                : (std::to_string(static_cast<int>(std::round(curVal * 100.0f))) + "%");
            res.DrawTextKRFit(pctText, pctRect.x + 4.0f, pctRect.y + 7.0f, pctRect.width - 8.0f, 14.0f,
                              ch.muted ? HanjiTheme::kSealRed : HanjiTheme::kInkDark, 10.5f, 1);

            // Mute toggle button
            const std::string& muteLabel = ch.muted ? data.GetText("settings.audio_mute") : data.GetText("settings.audio_unmute");
            Color muteBg = ch.muted ? HanjiTheme::kSealRed : HanjiTheme::kJade;
            Color muteHv = ch.muted ? HanjiTheme::kSealHover : HanjiTheme::kJadeHover;
            if (DrawButton(Rectangle{muteX, ctrlY, muteW, ctrlH}, muteLabel, muteBg, muteHv, true)) {
                toggleChannelMute(ch.index);
            }
        }

        // Bottom Audio Utility Row (Test Combat SFX / Test UI SFX / Reset Defaults)
        if (DrawButton(Rectangle{panel.x + 24.0f, actionBarY, 186.0f, actionBarH},
                       data.GetText("settings.audio_test_sfx"), HanjiTheme::kBronze, HanjiTheme::kBronzeHover, true)) {
            audio.PlaySfx("sfx_sword_slash");
        }
        if (DrawButton(Rectangle{panel.x + 220.0f, actionBarY, 176.0f, actionBarH},
                       data.GetText("settings.audio_test_ui"), HanjiTheme::kJade, HanjiTheme::kJadeHover, true)) {
            audio.PlaySfx("sfx_loot_pickup");
        }
        if (DrawButton(Rectangle{panel.x + panel.width - 204.0f, actionBarY, 180.0f, actionBarH},
                       data.GetText("settings.audio_reset_btn"), HanjiTheme::kSealRed, HanjiTheme::kSealHover, true)) {
            audio.ResetVolumeSettings(true);
            PushToast(data.GetText("toast.audio_reset"), GOLD, 2.2f);
        }
    }

    // 4. Bottom Fixed Bar (Continue / Save & Quit / Quit Without Save)
    DrawLineEx(Vector2{panel.x + 22.0f, footerTop},
               Vector2{panel.x + panel.width - 22.0f, footerTop},
               1.2f, HanjiTheme::kCardBorder);

    float btnY = footerTop + 10.0f;
    float btnH = 42.0f;
    float totalBtnW = panel.width - 48.0f;
    if (inGame) {
        float gap = 14.0f;
        float w = (totalBtnW - gap * 2.0f) / 3.0f;
        if (DrawButton(Rectangle{panel.x + 24.0f, btnY, w, btnH},
                       data.GetText("sysmenu.btn_resume"), HanjiTheme::kWood, HanjiTheme::kWoodHover, true)) {
            CloseExitDialog();
            return;
        }
        if (DrawButton(Rectangle{panel.x + 24.0f + w + gap, btnY, w, btnH},
                       data.GetText("exit.btn_save_quit"), HanjiTheme::kJade, HanjiTheme::kJadeHover, true)) {
            gm.ConfirmQuit(true, save.GetActiveSlot());
            return;
        }
        if (DrawButton(Rectangle{panel.x + 24.0f + (w + gap) * 2.0f, btnY, w, btnH},
                       data.GetText("exit.btn_quit_no_save"), HanjiTheme::kSealRed, HanjiTheme::kSealHover, true)) {
            gm.ConfirmQuit(false);
            return;
        }
    } else {
        float gap = 16.0f;
        float w = (totalBtnW - gap) * 0.5f;
        if (DrawButton(Rectangle{panel.x + 24.0f, btnY, w, btnH},
                       data.GetText("exit.btn_cancel"), HanjiTheme::kWood, HanjiTheme::kWoodHover, true)) {
            CloseExitDialog();
            return;
        }
        if (DrawButton(Rectangle{panel.x + 24.0f + w + gap, btnY, w, btnH},
                       data.GetText("exit.btn_quit_confirm"), HanjiTheme::kSealRed, HanjiTheme::kSealHover, true)) {
            gm.ConfirmQuit(false);
            return;
        }
    }

    const std::string& hint = data.GetText("sysmenu.hint");
    res.DrawTextKRFit(hint, panel.x + 24.0f, panel.y + panel.height - 24.0f,
                      std::max(80.0f, panel.width - 48.0f), 12.0f, HanjiTheme::kInkMuted, 9.5f, 1);
}

namespace {

static float Cross2D(Vector2 a, Vector2 b, Vector2 c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

static bool PointInTri2D(Vector2 p, Vector2 a, Vector2 b, Vector2 c) {
    float c1 = Cross2D(a, b, p);
    float c2 = Cross2D(b, c, p);
    float c3 = Cross2D(c, a, p);
    bool hasNeg = (c1 < 0.0f) || (c2 < 0.0f) || (c3 < 0.0f);
    bool hasPos = (c1 > 0.0f) || (c2 > 0.0f) || (c3 > 0.0f);
    return !(hasNeg && hasPos);
}

// Ear-clipping fill for concave simple polygons (guaranteed raylib CCW screen-space winding)
static void FillSimplePolygon(const std::vector<Vector2>& inputPts, Color col) {
    if (inputPts.size() < 3) return;
    std::vector<Vector2> pts = inputPts;
    double signedArea = 0.0;
    for (size_t i = 0; i < pts.size(); ++i) {
        const Vector2& a = pts[i];
        const Vector2& b = pts[(i + 1) % pts.size()];
        signedArea += static_cast<double>(a.x) * b.y - static_cast<double>(b.x) * a.y;
    }
    // In screen space (+Y down), CCW polygon has negative signedArea
    if (signedArea > 0.0) {
        std::reverse(pts.begin(), pts.end());
    }

    int guard = static_cast<int>(pts.size()) * 4;
    while (pts.size() > 3 && guard-- > 0) {
        bool clipped = false;
        size_t n = pts.size();
        for (size_t i = 0; i < n; ++i) {
            Vector2 prev = pts[(i + n - 1) % n];
            Vector2 curr = pts[i];
            Vector2 next = pts[(i + 1) % n];
            // Convex ear in CCW screen-space has negative cross product
            if (Cross2D(prev, curr, next) >= -1e-4f) continue;
            bool anyInside = false;
            for (size_t j = 0; j < n; ++j) {
                if (j == i || j == (i + n - 1) % n || j == (i + 1) % n) continue;
                if (PointInTri2D(pts[j], prev, curr, next)) {
                    anyInside = true;
                    break;
                }
            }
            if (anyInside) continue;
            DrawTriangle(prev, curr, next, col);
            pts.erase(pts.begin() + static_cast<ptrdiff_t>(i));
            clipped = true;
            break;
        }
        if (!clipped) break;
    }
    if (pts.size() == 3) {
        if (Cross2D(pts[0], pts[1], pts[2]) < 0.0f) DrawTriangle(pts[0], pts[1], pts[2], col);
        else DrawTriangle(pts[0], pts[2], pts[1], col);
    }
}

static void StrokeClosedPolygon(const std::vector<Vector2>& pts, float thick, Color col) {
    if (pts.size() < 2) return;
    for (size_t i = 0; i < pts.size(); ++i) {
        DrawLineEx(pts[i], pts[(i + 1) % pts.size()], thick, col);
    }
}

} // namespace

void UIManager::RenderWorldMapPanel() {
    if (!m_worldMapOpen) return;

    EnsureWorldMapThumbnails();

    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const auto& res = gm.Resources();
    const auto& mapMgr = gm.Map();
    const auto& ent = gm.Entities();
    const auto& quests = gm.Quests();

    const HudWidgetSpec* spec = data.GetHudWidget("world_map_panel");
    Rectangle basePanel = WidgetRect(spec, Rectangle{70.0f, 42.0f, 1140.0f, 636.0f});
    float dragMaxW = std::max(240.0f, basePanel.width - 560.0f);
    Rectangle panel = ApplyDraggablePanelRect("world_map_panel", basePanel, 48.0f, dragMaxW);
    Color panelBg = spec ? spec->bgColor : HanjiTheme::kPaperBg;
    Color panelBorder = spec ? spec->borderColor : HanjiTheme::kBorder;
    Color accent = spec ? spec->accentColor : HanjiTheme::kSealRed;

    DrawHanjiPanel(panel, panelBg, panelBorder, true);
    DrawDragGripIndicator(panel, 48.0f, dragMaxW);

    std::string curMapId = mapMgr.GetCurrentMapId();
    std::string curOverworldId = ResolveOverworldMapId(curMapId);
    if (m_selectedWorldMapId.empty() || !data.GetMapSpec(m_selectedWorldMapId)) {
        m_selectedWorldMapId = curOverworldId;
    }

    // Header bar
    DrawSealBadge(Rectangle{panel.x + 18.0f, panel.y + 14.0f, 54.0f, 26.0f}, data.GetText("action.name_map"), accent, 14.0f);
    res.DrawTextKRFit(data.GetText("worldmap.title"), panel.x + 82.0f, panel.y + 12.0f, 430.0f, 22.0f, HanjiTheme::kInkDark, 14.0f, 0);
    res.DrawTextKRFit(data.GetText("worldmap.subtitle"), panel.x + 82.0f, panel.y + 38.0f, 500.0f, 12.5f, HanjiTheme::kInkSub, 10.0f, 0);

    // Top-right mode tabs & Close button
    Rectangle closeBtn{panel.x + panel.width - 96.0f, panel.y + 14.0f, 78.0f, 32.0f};
    if (DrawButton(closeBtn, data.GetText("ui.close"), HanjiTheme::kWood, HanjiTheme::kWoodHover)) {
        CloseWorldMap();
        return;
    }

    Rectangle tabFull{closeBtn.x - 146.0f, panel.y + 14.0f, 138.0f, 32.0f};
    Rectangle tabPeninsula{tabFull.x - 138.0f, panel.y + 14.0f, 130.0f, 32.0f};
    if (DrawButton(tabPeninsula, data.GetText("worldmap.tab_peninsula"),
                   !m_worldMapFullFieldMode ? HanjiTheme::kSealRed : HanjiTheme::kWood,
                   !m_worldMapFullFieldMode ? HanjiTheme::kSealHover : HanjiTheme::kWoodHover)) {
        m_worldMapFullFieldMode = false;
    }
    if (DrawButton(tabFull, data.GetText("worldmap.tab_full_field"),
                   m_worldMapFullFieldMode ? HanjiTheme::kIndigo : HanjiTheme::kWood,
                   m_worldMapFullFieldMode ? HanjiTheme::kIndigoHover : HanjiTheme::kWoodHover)) {
        m_worldMapFullFieldMode = true;
    }

    if (!m_worldMapFullFieldMode) {
        Rectangle togTerrain{tabPeninsula.x - 156.0f, panel.y + 14.0f, 148.0f, 32.0f};
        std::string togLbl = m_worldMapShowTerrainPins
            ? data.GetText("worldmap.toggle_terrain_on")
            : data.GetText("worldmap.toggle_terrain_off");
        if (DrawButton(togTerrain, togLbl,
                       m_worldMapShowTerrainPins ? HanjiTheme::kJade : HanjiTheme::kWood,
                       m_worldMapShowTerrainPins ? HanjiTheme::kJadeHover : HanjiTheme::kWoodHover)) {
            m_worldMapShowTerrainPins = !m_worldMapShowTerrainPins;
        }
    }

    DrawLineEx(Vector2{panel.x + 16.0f, panel.y + 56.0f}, Vector2{panel.x + panel.width - 16.0f, panel.y + 56.0f},
               1.5f, HanjiTheme::kCardBorder);

    // Helper: check if a map has any ACCEPTED (active/ready) quest via NPCs on that map
    // (Never leak unaccepted quests from unvisited/future regions onto the World Map!)
    auto getMapQuestBadge = [&](const std::string& mid) -> int {
        // 0=none, 2=active, 3=ready(?)
        int best = 0;
        for (const auto& npc : data.GetAllNpcs()) {
            if (npc.mapId != mid) continue;
            std::string qid = quests.FindRelevantQuestForNpc(npc.id);
            if (qid.empty()) continue;
            QuestStatus st = quests.GetQuestStatus(qid);
            if (st == QuestStatus::ReadyToTurnIn) best = std::max(best, 3);
            else if (st == QuestStatus::Active) best = std::max(best, 2);
        }
        return best;
    };

    // Helper: draw full detailed terrain + entities/regions/warps for any MapSpec inside target rectangle
    auto drawDetailedFieldTerrain = [&](const MapSpec& mSpec, Rectangle box, bool drawLabels) {
        DrawRectangleRounded(box, 0.03f, 4, Color{226, 214, 186, 255});
        DrawRectangleRoundedLinesEx(box, 0.03f, 4, 1.5f, HanjiTheme::kBorder);

        auto itThumb = m_worldMapThumbs.find(mSpec.id);
        int mw = (itThumb != m_worldMapThumbs.end() && itThumb->second.valid) ? itThumb->second.width : 32;
        int mh = (itThumb != m_worldMapThumbs.end() && itThumb->second.valid) ? itThumb->second.height : 22;
        float pad = 10.0f;
        float availW = std::max(20.0f, box.width - pad * 2.0f);
        float availH = std::max(20.0f, box.height - pad * 2.0f);
        float scale = std::min(availW / static_cast<float>(std::max(1, mw)),
                               availH / static_cast<float>(std::max(1, mh)));
        float drawW = static_cast<float>(mw) * scale;
        float drawH = static_cast<float>(mh) * scale;
        float ox = box.x + (box.width - drawW) * 0.5f;
        float oy = box.y + (box.height - drawH) * 0.5f;

        if (itThumb != m_worldMapThumbs.end() && itThumb->second.valid) {
            DrawTexturePro(itThumb->second.tex,
                           Rectangle{0.0f, 0.0f, static_cast<float>(mw), static_cast<float>(mh)},
                           Rectangle{ox, oy, drawW, drawH}, Vector2{0.0f, 0.0f}, 0.0f, WHITE);
        }
        DrawRectangleLinesEx(Rectangle{ox, oy, drawW, drawH}, 1.5f, HanjiTheme::kInkDark);

        auto tileToPx = [&](float tx, float ty) -> Vector2 {
            return Vector2{ox + tx * scale, oy + ty * scale};
        };

        // 1. Seamless Regions overlay (especially rich for 96x64 open-world town!)
        for (const auto& reg : mSpec.regions) {
            Rectangle rr{ox + reg.x * scale, oy + reg.y * scale, reg.width * scale, reg.height * scale};
            DrawRectangleLinesEx(rr, 1.2f, Color{48, 36, 24, 155});
            if (drawLabels && rr.width >= 56.0f && rr.height >= 28.0f) {
                Rectangle pill{rr.x + 4.0f, rr.y + 4.0f, std::min(rr.width - 8.0f, 150.0f), 18.0f};
                DrawRectangleRounded(pill, 0.25f, 4, Color{244, 235, 214, 215});
                DrawRectangleRoundedLinesEx(pill, 0.25f, 4, 1.0f, HanjiTheme::kCardBorder);
                res.DrawTextKRFit(reg.name, pill.x + 4.0f, pill.y + 2.0f, pill.width - 8.0f, 12.0f,
                                  HanjiTheme::kInkDark, 9.0f, 0);
            }
        }

        // 2. Warps (sky-blue diamonds)
        for (const auto& w : mSpec.warps) {
            Vector2 p = tileToPx(static_cast<float>(w.tileX) + 0.5f, static_cast<float>(w.tileY) + 0.5f);
            DrawPoly(p, 4, drawLabels ? 6.0f : 4.0f, 45.0f, Color{42, 118, 178, 240});
            DrawPolyLinesEx(p, 4, drawLabels ? 6.0f : 4.0f, 45.0f, 1.2f, WHITE);
            if (drawLabels && !w.label.empty()) {
                float lx = std::clamp(p.x - 52.0f, ox + 2.0f, ox + drawW - 108.0f);
                float ly = std::clamp(p.y - 20.0f, oy + 2.0f, oy + drawH - 18.0f);
                DrawRectangleRounded(Rectangle{lx, ly, 106.0f, 16.0f}, 0.25f, 4, Color{34, 72, 108, 215});
                res.DrawTextKRFit(w.label, lx + 3.0f, ly + 1.5f, 100.0f, 10.5f, WHITE, 8.5f, 1);
            }
        }

        // 3. Interactables (gold pins; skip pure decorative props)
        for (const auto& obj : mSpec.interactables) {
            if (obj.kind == "prop") continue;
            Vector2 p = tileToPx(static_cast<float>(obj.tileX) + 0.5f, static_cast<float>(obj.tileY) + 0.5f);
            DrawCircleV(p, drawLabels ? 4.8f : 3.2f, Color{226, 172, 44, 245});
            DrawCircleLinesV(p, drawLabels ? 4.8f : 3.2f, HanjiTheme::kInkDark);
        }

        // 4. Monster / Guard spawns (red dots)
        for (const auto& ms : mSpec.monsterSpawns) {
            Vector2 p = tileToPx(static_cast<float>(ms.tileX) + 0.5f, static_cast<float>(ms.tileY) + 0.5f);
            DrawCircleV(p, drawLabels ? 4.2f : 2.8f, HanjiTheme::kSealRed);
        }

        // 5. Boss spawn (large dark crimson ring)
        if (mSpec.bossSpawn.hasBoss) {
            Vector2 p = tileToPx(static_cast<float>(mSpec.bossSpawn.tileX) + 0.5f, static_cast<float>(mSpec.bossSpawn.tileY) + 0.5f);
            DrawCircleV(p, drawLabels ? 7.5f : 5.0f, Color{154, 24, 30, 255});
            DrawCircleLinesV(p, drawLabels ? 9.0f : 6.0f, GOLD);
        }

        // 6. NPCs on this map (indigo dots + labels in zoom mode)
        for (const auto& npc : data.GetAllNpcs()) {
            if (npc.mapId != mSpec.id) continue;
            Vector2 p = tileToPx(static_cast<float>(npc.tileX) + 0.5f, static_cast<float>(npc.tileY) + 0.5f);
            DrawCircleV(p, drawLabels ? 5.2f : 3.4f, HanjiTheme::kIndigo);
            DrawCircleLinesV(p, drawLabels ? 5.2f : 3.4f, WHITE);
            if (drawLabels) {
                float lx = std::clamp(p.x - 42.0f, ox + 2.0f, ox + drawW - 88.0f);
                float ly = std::clamp(p.y + 7.0f, oy + 2.0f, oy + drawH - 16.0f);
                DrawRectangleRounded(Rectangle{lx, ly, 86.0f, 15.0f}, 0.25f, 4, Color{244, 236, 218, 222});
                res.DrawTextKRFit(npc.name, lx + 2.0f, ly + 1.5f, 82.0f, 10.0f, HanjiTheme::kIndigo, 8.0f, 1);
            }
        }

        // 7. Live Player Position (if viewing current map)
        if (mSpec.id == curMapId || (mSpec.id == curOverworldId && curMapId != curOverworldId)) {
            float ts = static_cast<float>(std::max(1, mapMgr.GetTileSize()));
            Vector2 pTile = (mSpec.id == curMapId)
                ? Vector2{ent.GetPlayer().pos.x / ts, ent.GetPlayer().pos.y / ts}
                : Vector2{static_cast<float>(mw) * 0.5f, static_cast<float>(mh) * 0.5f};
            Vector2 pp = tileToPx(pTile.x, pTile.y);
            float pulse = 2.0f * std::sin(static_cast<float>(GetTime()) * 5.0f);
            DrawCircleLinesV(pp, (drawLabels ? 11.0f : 7.5f) + pulse, HanjiTheme::kSealRed);
            DrawCircleV(pp, drawLabels ? 6.0f : 4.5f, HanjiTheme::kInkDark);
            DrawCircleV(pp, drawLabels ? 3.5f : 2.6f, Color{255, 250, 234, 255});
        }
    };

    // ==================== MODE B: FULL SELECTED FIELD ZOOM ====================
    if (m_worldMapFullFieldMode) {
        const MapSpec* sel = data.GetMapSpec(m_selectedWorldMapId);
        if (!sel) sel = data.GetMapSpec(curOverworldId);
        if (sel) {
            // Sub-header with map title & return button
            res.DrawTextKRFit(sel->name + (sel->worldMap.province.empty() ? "" : ("  [" + sel->worldMap.province + "]")),
                              panel.x + 22.0f, panel.y + 66.0f, 680.0f, 18.0f, HanjiTheme::kInkDark, 12.5f, 0);
            Rectangle backBtn{panel.x + panel.width - 238.0f, panel.y + 62.0f, 220.0f, 28.0f};
            if (DrawButton(backBtn, data.GetText("worldmap.back_peninsula"), HanjiTheme::kBronze, HanjiTheme::kBronzeHover)) {
                m_worldMapFullFieldMode = false;
            }

            Rectangle bigBox{panel.x + 18.0f, panel.y + 96.0f, panel.width - 36.0f, panel.height - 134.0f};
            drawDetailedFieldTerrain(*sel, bigBox, true);

            res.DrawTextKRFit(data.GetText("worldmap.full_legend"),
                              panel.x + 22.0f, panel.y + panel.height - 28.0f, panel.width - 44.0f, 13.0f,
                              HanjiTheme::kInkSub, 10.0f, 1);
        }
        return;
    }

    // ==================== MODE A: KOREAN PENINSULA WORLD MAP + RIGHT INSPECTOR ====================
    Rectangle mapCanvas{panel.x + 18.0f, panel.y + 66.0f, 676.0f, panel.height - 102.0f};
    Rectangle infoPanel{mapCanvas.x + mapCanvas.width + 14.0f, mapCanvas.y, panel.width - mapCanvas.width - 50.0f, mapCanvas.height};

    // 1. Aged Joseon Sea Wash (Celadon-Indigo Sumi-e)
    DrawRectangleGradientV(static_cast<int>(mapCanvas.x), static_cast<int>(mapCanvas.y),
                           static_cast<int>(mapCanvas.width), static_cast<int>(mapCanvas.height),
                           Color{188, 208, 214, 255}, Color{162, 188, 198, 255});
    // Traditional Joseon sea wave ripples (파도 문양)
    Color waveCol{122, 152, 166, 95};
    for (int wy = 0; wy < 14; ++wy) {
        float y = mapCanvas.y + 26.0f + wy * 38.0f;
        for (int wx = 0; wx < 11; ++wx) {
            float x = mapCanvas.x + 24.0f + wx * 60.0f + ((wy % 2) ? 28.0f : 0.0f);
            DrawLineEx(Vector2{x - 14.0f, y}, Vector2{x, y - 4.0f}, 1.2f, waveCol);
            DrawLineEx(Vector2{x, y - 4.0f}, Vector2{x + 14.0f, y}, 1.2f, waveCol);
        }
    }

    // Helper: normalized Korean Peninsula coordinate -> screen pixel
    // Keep clean aspect box centered in mapCanvas so peninsula looks natural (tall & graceful)
    float penH = mapCanvas.height - 34.0f;
    float penW = std::min(mapCanvas.width - 36.0f, penH * 0.96f);
    float penOx = mapCanvas.x + (mapCanvas.width - penW) * 0.5f;
    float penOy = mapCanvas.y + 12.0f;
    auto toPen = [&](float nx, float ny) -> Vector2 {
        return Vector2{penOx + nx * penW, penOy + ny * penH};
    };

    // 2. Korean Peninsula Coastline Silhouette (한반도 실루엣)
    static const std::array<std::pair<float, float>, 26> kPeninsulaNorm = {{
        {0.22f, 0.24f}, {0.34f, 0.20f}, {0.48f, 0.16f}, {0.62f, 0.10f}, {0.74f, 0.06f}, {0.84f, 0.09f},
        {0.79f, 0.17f}, {0.72f, 0.24f}, {0.64f, 0.30f}, {0.58f, 0.37f}, {0.64f, 0.44f}, {0.69f, 0.52f},
        {0.73f, 0.62f}, {0.73f, 0.72f}, {0.71f, 0.79f}, {0.63f, 0.82f}, {0.55f, 0.84f}, {0.46f, 0.86f},
        {0.39f, 0.85f}, {0.37f, 0.79f}, {0.39f, 0.71f}, {0.34f, 0.63f}, {0.39f, 0.57f}, {0.32f, 0.51f},
        {0.28f, 0.44f}, {0.32f, 0.36f}
    }};
    std::vector<Vector2> penPoly;
    penPoly.reserve(kPeninsulaNorm.size());
    std::vector<Vector2> penShadow;
    penShadow.reserve(kPeninsulaNorm.size());
    for (const auto& pt : kPeninsulaNorm) {
        Vector2 p = toPen(pt.first, pt.second);
        penPoly.push_back(p);
        penShadow.push_back(Vector2{p.x + 4.0f, p.y + 5.0f});
    }
    FillSimplePolygon(penShadow, Color{72, 92, 104, 95});
    FillSimplePolygon(penPoly, Color{234, 221, 188, 255});
    StrokeClosedPolygon(penPoly, 2.2f, Color{64, 50, 36, 235});

    // Jeju Island (제주도)
    Vector2 jejuC = toPen(0.44f, 0.935f);
    DrawEllipse(static_cast<int>(jejuC.x + 2.0f), static_cast<int>(jejuC.y + 2.0f), 26.0f, 11.0f, Color{72, 92, 104, 85});
    DrawEllipse(static_cast<int>(jejuC.x), static_cast<int>(jejuC.y), 26.0f, 11.0f, Color{234, 221, 188, 255});
    DrawEllipseLines(static_cast<int>(jejuC.x), static_cast<int>(jejuC.y), 26.0f, 11.0f, Color{64, 50, 36, 220});
    res.DrawTextKRFit(data.GetText("worldmap.island_jeju"), jejuC.x - 18.0f, jejuC.y - 6.0f, 36.0f, 10.5f, HanjiTheme::kInkSub, 8.5f, 1);

    // Ulleungdo & Dokdo (울릉도 · 독도)
    Vector2 ulleung = toPen(0.84f, 0.55f);
    Vector2 dokdo = toPen(0.90f, 0.56f);
    DrawCircleV(ulleung, 5.5f, Color{234, 221, 188, 255});
    DrawCircleLinesV(ulleung, 5.5f, Color{64, 50, 36, 220});
    DrawCircleV(dokdo, 3.0f, Color{234, 221, 188, 255});
    DrawCircleLinesV(dokdo, 3.0f, Color{64, 50, 36, 220});
    res.DrawTextKRFit(data.GetText("worldmap.island_ulleung"), ulleung.x - 18.0f, ulleung.y + 8.0f, 76.0f, 10.0f, Color{48, 66, 78, 220}, 8.5f, 0);

    // 3. Major Rivers (압록강 · 두만강 · 대동강 · 한강 · 낙동강)
    Color riverCol{108, 152, 170, 190};
    auto drawRiver = [&](std::initializer_list<std::pair<float, float>> pts) {
        Vector2 prev{};
        bool first = true;
        for (const auto& pt : pts) {
            Vector2 cur = toPen(pt.first, pt.second);
            if (!first) DrawLineEx(prev, cur, 2.0f, riverCol);
            prev = cur;
            first = false;
        }
    };
    drawRiver({{0.62f, 0.11f}, {0.50f, 0.17f}, {0.35f, 0.21f}, {0.23f, 0.24f}}); // 압록강
    drawRiver({{0.64f, 0.10f}, {0.74f, 0.07f}, {0.83f, 0.10f}});                 // 두만강
    drawRiver({{0.47f, 0.32f}, {0.39f, 0.37f}, {0.33f, 0.38f}});                 // 대동강
    drawRiver({{0.58f, 0.56f}, {0.49f, 0.55f}, {0.40f, 0.56f}});                 // 한강
    drawRiver({{0.65f, 0.62f}, {0.63f, 0.72f}, {0.66f, 0.79f}});                 // 낙동강

    // 4. Baekdudaegan Mountain Ridge sumi-e brushstrokes (백두대간 산맥)
    static const std::array<std::pair<float, float>, 10> kPeaks = {{
        {0.64f, 0.11f}, {0.61f, 0.19f}, {0.59f, 0.26f}, {0.54f, 0.36f}, {0.59f, 0.45f},
        {0.65f, 0.53f}, {0.67f, 0.61f}, {0.61f, 0.68f}, {0.55f, 0.74f}, {0.50f, 0.79f}
    }};
    Color mtnInk{138, 122, 96, 170};
    for (size_t i = 0; i < kPeaks.size(); ++i) {
        Vector2 pk = toPen(kPeaks[i].first, kPeaks[i].second);
        float s = (i == 0) ? 10.0f : 6.5f;
        DrawLineEx(Vector2{pk.x - s, pk.y + s * 0.65f}, Vector2{pk.x, pk.y - s * 0.55f}, 1.8f, mtnInk);
        DrawLineEx(Vector2{pk.x, pk.y - s * 0.55f}, Vector2{pk.x + s, pk.y + s * 0.65f}, 1.8f, mtnInk);
    }
    Vector2 baekduPt = toPen(0.64f, 0.10f);
    res.DrawTextKRFit(data.GetText("worldmap.peak_baekdu"), baekduPt.x - 84.0f, baekduPt.y - 22.0f, 92.0f, 11.0f, HanjiTheme::kSealRed, 9.0f, 2);

    // Sea names (동해 · 서해 · 남해)
    res.DrawTextKRFit(data.GetText("worldmap.sea_east"), mapCanvas.x + mapCanvas.width - 118.0f, mapCanvas.y + mapCanvas.height * 0.40f, 108.0f, 14.0f, Color{48, 76, 92, 185}, 10.0f, 1);
    res.DrawTextKRFit(data.GetText("worldmap.sea_west"), mapCanvas.x + 16.0f, mapCanvas.y + mapCanvas.height * 0.60f, 108.0f, 14.0f, Color{48, 76, 92, 185}, 10.0f, 1);
    res.DrawTextKRFit(data.GetText("worldmap.sea_south"), mapCanvas.x + mapCanvas.width * 0.55f, mapCanvas.y + mapCanvas.height - 56.0f, 118.0f, 14.0f, Color{48, 76, 92, 185}, 10.0f, 1);

    // 5. Collect visible overworld maps & draw Warp Route Network (경흥대로 + 지선)
    std::vector<const MapSpec*> overworldMaps;
    for (const auto& mid : data.GetMapOrder()) {
        const MapSpec* ms = data.GetMapSpec(mid);
        if (ms && ms->worldMap.show) overworldMaps.push_back(ms);
    }

    // Draw edges between connected maps
    for (const MapSpec* a : overworldMaps) {
        Vector2 pa = toPen(a->worldMap.x, a->worldMap.y);
        for (const auto& w : a->warps) {
            std::string targetOw = ResolveOverworldMapId(w.targetMap);
            if (targetOw == a->id) continue;
            const MapSpec* b = data.GetMapSpec(targetOw);
            if (!b || !b->worldMap.show) continue;
            if (a->id > b->id) continue; // Draw undirected pair once

            Vector2 pb = toPen(b->worldMap.x, b->worldMap.y);
            bool isMainRoad = (a->worldMap.order > 0 && b->worldMap.order > 0 &&
                               std::abs(a->worldMap.order - b->worldMap.order) == 1);
            if (isMainRoad) {
                DrawLineEx(pa, pb, 4.2f, Color{112, 46, 32, 145});
                DrawLineEx(pa, pb, 2.0f, Color{208, 92, 54, 230});
            } else {
                DrawLineEx(pa, pb, 2.0f, Color{96, 82, 62, 165});
            }
        }
    }

    // 6. Overlay ALL Field Maps directly on top of the Korean Peninsula!
    Vector2 mousePos = GetMousePosition();
    bool leftClicked = IsPanelInteractive("world_map_panel") && m_draggingPanelId.empty() && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    float pulse = 2.2f * std::sin(static_cast<float>(GetTime()) * 5.0f);

    // Sort so selected & current map render on top of overlapping pins
    std::sort(overworldMaps.begin(), overworldMaps.end(), [&](const MapSpec* a, const MapSpec* b) {
        int pa = (a->id == m_selectedWorldMapId ? 2 : 0) + (a->id == curOverworldId ? 1 : 0);
        int pb = (b->id == m_selectedWorldMapId ? 2 : 0) + (b->id == curOverworldId ? 1 : 0);
        return pa < pb;
    });

    for (const MapSpec* ms : overworldMaps) {
        Vector2 center = toPen(ms->worldMap.x, ms->worldMap.y);
        bool isCurrent = (ms->id == curOverworldId);
        bool isSelected = (ms->id == m_selectedWorldMapId);
        bool isBoss = (ms->type == "boss");
        int qBadge = getMapQuestBadge(ms->id);

        Rectangle hitRect{};
        if (m_worldMapShowTerrainPins) {
            float tw = (ms->id == "town") ? 50.0f : 38.0f;
            float th = (ms->id == "town") ? 34.0f : 26.0f;
            hitRect = Rectangle{center.x - tw * 0.5f, center.y - th * 0.5f, tw, th};
            bool hover = CheckCollisionPointRec(mousePos, hitRect);

            // Drop shadow + miniature baked field terrain right on the peninsula!
            DrawRectangleRounded(Rectangle{hitRect.x + 2.0f, hitRect.y + 2.5f, hitRect.width, hitRect.height},
                                 0.14f, 4, Color{28, 20, 14, 115});
            auto itT = m_worldMapThumbs.find(ms->id);
            if (itT != m_worldMapThumbs.end() && itT->second.valid) {
                DrawTexturePro(itT->second.tex,
                               Rectangle{0.0f, 0.0f, static_cast<float>(itT->second.width), static_cast<float>(itT->second.height)},
                               hitRect, Vector2{0.0f, 0.0f}, 0.0f, WHITE);
            } else {
                DrawRectangleRec(hitRect, Color{186, 184, 148, 255});
            }

            Color frameCol = isCurrent ? HanjiTheme::kSealRed
                           : (isSelected ? Color{216, 152, 34, 255}
                           : (isBoss ? Color{154, 28, 34, 255} : HanjiTheme::kBorder));
            float thick = (isSelected || isCurrent || hover) ? 2.5f : 1.5f;
            DrawRectangleLinesEx(hitRect, thick, frameCol);

            if (isCurrent) {
                DrawRectangleLinesEx(Rectangle{hitRect.x - 3.0f - pulse * 0.4f, hitRect.y - 3.0f - pulse * 0.4f,
                                               hitRect.width + 6.0f + pulse * 0.8f, hitRect.height + 6.0f + pulse * 0.8f},
                                     1.8f, HanjiTheme::kSealRed);
                // Live player dot inside miniature map!
                float ts = static_cast<float>(std::max(1, mapMgr.GetTileSize()));
                int mw = std::max(1, mapMgr.GetWidth());
                int mh = std::max(1, mapMgr.GetHeight());
                float rx = (ms->id == curMapId) ? std::clamp((ent.GetPlayer().pos.x / ts) / mw, 0.05f, 0.95f) : 0.5f;
                float ry = (ms->id == curMapId) ? std::clamp((ent.GetPlayer().pos.y / ts) / mh, 0.05f, 0.95f) : 0.5f;
                Vector2 dot{hitRect.x + rx * hitRect.width, hitRect.y + ry * hitRect.height};
                DrawCircleV(dot, 3.6f, HanjiTheme::kInkDark);
                DrawCircleV(dot, 2.2f, WHITE);
            }
        } else {
            float rad = isCurrent ? 9.5f : (isSelected ? 8.5f : 7.0f);
            hitRect = Rectangle{center.x - 14.0f, center.y - 14.0f, 28.0f, 28.0f};
            Color pinCol = isCurrent ? HanjiTheme::kSealRed
                         : (isBoss ? Color{148, 24, 30, 255}
                         : (ms->type == "town" ? HanjiTheme::kJade : HanjiTheme::kIndigo));
            if (isCurrent) {
                DrawCircleLinesV(center, rad + 4.0f + pulse * 0.5f, HanjiTheme::kSealRed);
            }
            DrawCircleV(center, rad, pinCol);
            DrawCircleLinesV(center, rad, isSelected ? GOLD : Color{252, 246, 232, 255});
        }

        // Order seal badge (1..8) on top-left corner
        if (ms->worldMap.order > 0 && ms->worldMap.order <= 8) {
            Vector2 bp{hitRect.x, hitRect.y};
            DrawCircleV(bp, 8.0f, isCurrent ? HanjiTheme::kSealRed : HanjiTheme::kInkDark);
            DrawCircleLinesV(bp, 8.0f, Color{248, 236, 206, 235});
            res.DrawTextKRFit(std::to_string(ms->worldMap.order), bp.x - 6.0f, bp.y - 6.0f, 12.0f, 10.5f,
                              Color{254, 248, 234, 255}, 8.5f, 1);
        }

        // Quest indicator dot on top-right corner
        if (qBadge > 0) {
            Vector2 qp{hitRect.x + hitRect.width, hitRect.y};
            Color qCol = (qBadge == 3) ? Color{56, 178, 108, 255}
                       : ((qBadge == 2) ? Color{234, 176, 44, 255} : Color{220, 86, 56, 255});
            DrawCircleV(qp, 6.5f, qCol);
            DrawCircleLinesV(qp, 6.5f, HanjiTheme::kInkDark);
            res.DrawTextKRFit(qBadge == 3 ? "?" : "!", qp.x - 4.0f, qp.y - 5.5f, 8.0f, 10.0f, WHITE, 8.0f, 1);
        }

        // Compact readable nameplate tucked cleanly beside or below the node
        float lblW = 92.0f;
        float lblX = center.x - lblW * 0.5f;
        float lblY = hitRect.y + hitRect.height + 2.0f;
        // Avoid overlapping right neighbors for tightly clustered northern maps
        if (ms->id == "map_hyesan") { lblX = hitRect.x - lblW - 4.0f; lblY = center.y - 8.0f; }
        else if (ms->id == "map_gapsan") { lblX = hitRect.x - lblW - 4.0f; lblY = center.y - 8.0f; }
        else if (ms->id == "map_hamheung") { lblX = hitRect.x - lblW - 4.0f; lblY = center.y - 8.0f; }
        else if (ms->id == "boss_room") { lblX = hitRect.x + hitRect.width + 4.0f; lblY = center.y - 8.0f; }
        else if (ms->id == "lava_crypt") { lblX = hitRect.x + hitRect.width + 4.0f; lblY = center.y - 8.0f; }
        else if (ms->id == "field") { lblX = hitRect.x + hitRect.width + 4.0f; lblY = center.y - 8.0f; }
        else if (ms->id == "map_hanyang" || ms->id == "map_pocheon" || ms->id == "map_cheorwon" || ms->id == "map_cheollyeong") {
            lblX = hitRect.x - lblW - 4.0f;
            lblY = center.y - 8.0f;
        }
        lblX = std::clamp(lblX, mapCanvas.x + 4.0f, mapCanvas.x + mapCanvas.width - lblW - 4.0f);
        lblY = std::clamp(lblY, mapCanvas.y + 4.0f, mapCanvas.y + mapCanvas.height - 38.0f);

        Rectangle lblR{lblX, lblY, lblW, 16.0f};
        DrawRectangleRounded(lblR, 0.25f, 4,
                             isSelected ? Color{68, 48, 30, 235} : Color{244, 236, 216, 224});
        DrawRectangleRoundedLinesEx(lblR, 0.25f, 4, 1.0f,
                                    isCurrent ? HanjiTheme::kSealRed : HanjiTheme::kCardBorder);
        res.DrawTextKRFit(ms->name, lblR.x + 3.0f, lblR.y + 2.0f, lblR.width - 6.0f, 10.5f,
                          isSelected ? Color{254, 246, 226, 255} : HanjiTheme::kInkDark, 8.0f, 1);

        // Click on thumbnail OR label to select (click already-selected thumbnail to open Full Zoom!)
        if (leftClicked && (CheckCollisionPointRec(mousePos, hitRect) || CheckCollisionPointRec(mousePos, lblR))) {
            if (m_selectedWorldMapId == ms->id && CheckCollisionPointRec(mousePos, hitRect)) {
                m_worldMapFullFieldMode = true;
            } else {
                m_selectedWorldMapId = ms->id;
            }
        }
    }

    // Bottom legend bar inside Korean Peninsula canvas
    Rectangle legR{mapCanvas.x + 8.0f, mapCanvas.y + mapCanvas.height - 26.0f, mapCanvas.width - 16.0f, 20.0f};
    DrawRectangleRounded(legR, 0.25f, 4, Color{244, 236, 216, 225});
    DrawRectangleRoundedLinesEx(legR, 0.25f, 4, 1.0f, HanjiTheme::kCardBorder);
    float lx = legR.x + 12.0f;
    float ly = legR.y + 10.0f;
    DrawCircle(static_cast<int>(lx), static_cast<int>(ly), 4.5f, HanjiTheme::kSealRed);
    res.DrawTextKRFit(data.GetText("worldmap.legend_current"), lx + 9.0f, legR.y + 3.0f, 90.0f, 11.5f, HanjiTheme::kInkDark, 9.0f, 0);
    lx += 110.0f;
    DrawLineEx(Vector2{lx, ly}, Vector2{lx + 18.0f, ly}, 3.0f, Color{208, 92, 54, 235});
    res.DrawTextKRFit(data.GetText("worldmap.legend_route"), lx + 24.0f, legR.y + 3.0f, 110.0f, 11.5f, HanjiTheme::kInkDark, 9.0f, 0);
    lx += 148.0f;
    DrawCircle(static_cast<int>(lx), static_cast<int>(ly), 4.5f, Color{234, 176, 44, 255});
    res.DrawTextKRFit(data.GetText("worldmap.legend_quest"), lx + 9.0f, legR.y + 3.0f, 115.0f, 11.5f, HanjiTheme::kInkDark, 9.0f, 0);
    lx += 132.0f;
    DrawCircle(static_cast<int>(lx), static_cast<int>(ly), 4.5f, Color{148, 24, 30, 255});
    res.DrawTextKRFit(data.GetText("worldmap.legend_boss"), lx + 9.0f, legR.y + 3.0f, 95.0f, 11.5f, HanjiTheme::kInkDark, 9.0f, 0);

    DrawRectangleLinesEx(mapCanvas, 2.0f, HanjiTheme::kBorder);

    // ==================== RIGHT SIDE: SELECTED REGION INSPECTOR ====================
    DrawHanjiCard(infoPanel, false, HanjiTheme::kBorder);
    const MapSpec* sel = data.GetMapSpec(m_selectedWorldMapId);
    if (!sel) sel = data.GetMapSpec(curOverworldId);
    if (sel) {
        float ix = infoPanel.x + 14.0f;
        float iw = infoPanel.width - 28.0f;
        float iy = infoPanel.y + 12.0f;

        // Title + Current-Location seal
        bool selIsCurrent = (sel->id == curOverworldId);
        if (selIsCurrent) {
            DrawSealBadge(Rectangle{infoPanel.x + infoPanel.width - 84.0f, iy, 70.0f, 22.0f},
                          data.GetText("worldmap.here_badge"), HanjiTheme::kSealRed, 11.0f);
        }
        res.DrawTextKRFit(sel->name, ix, iy, selIsCurrent ? (iw - 78.0f) : iw, 18.5f, HanjiTheme::kInkDark, 12.5f, 0);
        iy += 24.0f;

        std::string typeStr = (sel->type == "town") ? data.GetText("worldmap.type_town")
                            : ((sel->type == "boss") ? data.GetText("worldmap.type_boss") : data.GetText("worldmap.type_field"));
        std::string metaLine = sel->worldMap.province.empty() ? typeStr : (sel->worldMap.province + " · " + typeStr);
        res.DrawTextKRFit(metaLine, ix, iy, iw, 12.5f, HanjiTheme::kIndigo, 10.0f, 0);
        iy += 18.0f;

        if (!sel->worldMap.subtitle.empty()) {
            res.DrawTextKRFit(sel->worldMap.subtitle, ix, iy, iw, 12.0f, HanjiTheme::kInkSub, 9.5f, 0);
            iy += 18.0f;
        }

        // Large Full-Field Terrain Preview Box (clickable to zoom!)
        Rectangle previewBox{ix, iy, iw, 198.0f};
        drawDetailedFieldTerrain(*sel, previewBox, false);
        if (leftClicked && CheckCollisionPointRec(mousePos, previewBox)) {
            m_worldMapFullFieldMode = true;
        }
        iy += previewBox.height + 8.0f;

        // Zoom button
        if (DrawButton(Rectangle{ix, iy, iw, 28.0f}, data.GetText("worldmap.zoom_selected"),
                       HanjiTheme::kIndigo, HanjiTheme::kIndigoHover)) {
            m_worldMapFullFieldMode = true;
        }
        iy += 35.0f;

        // Map Stats (Dimensions, NPC / Monster / Warp counts)
        int tw = 32, th = 22;
        auto itT = m_worldMapThumbs.find(sel->id);
        if (itT != m_worldMapThumbs.end() && itT->second.valid) { tw = itT->second.width; th = itT->second.height; }
        int npcCnt = 0;
        for (const auto& npc : data.GetAllNpcs()) {
            if (npc.mapId == sel->id) ++npcCnt;
        }
        int enemyCnt = static_cast<int>(sel->monsterSpawns.size()) + (sel->bossSpawn.hasBoss ? 1 : 0);
        res.DrawTextKRFit(data.FormatText("worldmap.size_fmt", {std::to_string(tw), std::to_string(th)}),
                          ix, iy, iw, 12.5f, HanjiTheme::kInkDark, 10.0f, 0);
        iy += 17.0f;
        res.DrawTextKRFit(data.FormatText("worldmap.counts_fmt", {std::to_string(npcCnt), std::to_string(enemyCnt), std::to_string(sel->warps.size())}),
                          ix, iy, iw, 12.0f, HanjiTheme::kInkSub, 9.5f, 0);
        iy += 22.0f;

        // Connected Neighbor Maps (clickable chips!)
        res.DrawTextKRFit(data.GetText("worldmap.warps_title"), ix, iy, iw, 13.0f, HanjiTheme::kSealRed, 10.5f, 0);
        iy += 18.0f;
        std::vector<std::string> uniqueNeighbors;
        for (const auto& w : sel->warps) {
            std::string ow = ResolveOverworldMapId(w.targetMap);
            if (ow == sel->id) continue;
            if (std::find(uniqueNeighbors.begin(), uniqueNeighbors.end(), ow) == uniqueNeighbors.end()) {
                uniqueNeighbors.push_back(ow);
            }
        }
        if (uniqueNeighbors.empty()) {
            res.DrawTextKRFit(data.GetText("worldmap.warps_none"), ix + 4.0f, iy, iw - 8.0f, 12.0f, HanjiTheme::kInkMuted, 9.5f, 0);
            iy += 22.0f;
        } else {
            float cx = ix;
            for (const auto& nid : uniqueNeighbors) {
                const MapSpec* nSpec = data.GetMapSpec(nid);
                if (!nSpec) continue;
                float chipW = std::min(iw * 0.48f, 178.0f);
                if (cx + chipW > ix + iw + 2.0f) { cx = ix; iy += 26.0f; }
                if (iy + 24.0f > infoPanel.y + infoPanel.height - 70.0f) break;
                if (DrawButton(Rectangle{cx, iy, chipW, 22.0f}, nSpec->name, HanjiTheme::kWood, HanjiTheme::kWoodHover)) {
                    m_selectedWorldMapId = nid;
                }
                cx += chipW + 6.0f;
            }
            iy += 28.0f;
        }

        // Accepted / Completed Quests in this Region (Never expose NotStarted quests!)
        if (iy + 36.0f <= infoPanel.y + infoPanel.height - 8.0f) {
            res.DrawTextKRFit(data.GetText("worldmap.quests_title"), ix, iy, iw, 13.0f, HanjiTheme::kJade, 10.5f, 0);
            iy += 18.0f;
            int shownQ = 0;
            for (const auto& q : data.GetAllQuests()) {
                const NpcSpec* giver = data.GetNpcSpec(q.giverNpcId);
                const NpcSpec* turnIn = data.GetNpcSpec(q.GetTurnInNpcId());
                bool inRegion = (giver && giver->mapId == sel->id) || (turnIn && turnIn->mapId == sel->id);
                if (!inRegion) continue;
                QuestStatus st = quests.GetQuestStatus(q.id);
                if (st == QuestStatus::NotStarted) continue;
                if (iy + 16.0f > infoPanel.y + infoPanel.height - 8.0f) break;
                Color qCol = (st == QuestStatus::Completed) ? HanjiTheme::kInkMuted
                           : ((st == QuestStatus::ReadyToTurnIn) ? HanjiTheme::kJade : HanjiTheme::kSealRed);
                res.DrawTextKRFit("• " + q.title, ix + 4.0f, iy, iw - 8.0f, 11.5f, qCol, 9.0f, 0);
                iy += 16.0f;
                ++shownQ;
            }
            if (shownQ == 0) {
                res.DrawTextKRFit(data.GetText("worldmap.quests_none"), ix + 4.0f, iy, iw - 8.0f, 11.5f, HanjiTheme::kInkMuted, 9.0f, 0);
            }
        }
    }

    // Bottom hint line
    res.DrawTextKRFit(data.GetText("worldmap.click_hint"), panel.x + 20.0f, panel.y + panel.height - 26.0f,
                      panel.width - 40.0f, 12.5f, HanjiTheme::kInkSub, 10.0f, 1);
}

void UIManager::RenderGameOverOverlay() const {
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const auto& res = gm.Resources();
    int sw = gm.GetScreenWidthPx();
    int sh = gm.GetScreenHeightPx();

    DrawRectangle(0, 0, sw, sh, Color{26, 14, 12, 185});
    Rectangle card{sw * 0.5f - 280.0f, sh * 0.30f, 560.0f, 240.0f};
    DrawHanjiPanel(card, HanjiTheme::kPaperBg, HanjiTheme::kSealRed, true);

    res.DrawTextKRFit(data.GetText("gameover.title"), card.x + 24.0f, card.y + 34.0f, card.width - 48.0f, 32.0f,
                      HanjiTheme::kSealRed, 18.0f, 1);
    res.DrawTextKRFit(data.GetText("gameover.subtitle"), card.x + 24.0f, card.y + 92.0f, card.width - 48.0f, 16.5f,
                      HanjiTheme::kInkSub, 12.0f, 1);

    if (DrawButton(Rectangle{sw * 0.5f - 135.0f, card.y + 152.0f, 270.0f, 48.0f},
                   data.GetText("gameover.respawn_btn"), HanjiTheme::kSealRed, HanjiTheme::kSealHover)) {
        GameManager::Get().RespawnPlayerInTown();
    }
}

void UIManager::RenderVictoryOverlay() const {
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const auto& res = gm.Resources();
    int sw = gm.GetScreenWidthPx();
    int sh = gm.GetScreenHeightPx();

    DrawRectangle(0, 0, sw, sh, Color{24, 18, 12, 175});
    Rectangle card{sw * 0.5f - 310.0f, sh * 0.16f, 620.0f, 420.0f};
    DrawHanjiPanel(card, HanjiTheme::kPaperBg, HanjiTheme::kBronze, true);

    const Texture2D& crown = res.GetTexture(509);
    DrawTexturePro(crown, Rectangle{0, 0, (float)crown.width, (float)crown.height},
                   Rectangle{sw * 0.5f - 48.0f, card.y + 28.0f, 96.0f, 96.0f}, Vector2{0, 0}, 0.0f, WHITE);

    res.DrawTextKRFit(data.GetText("victory.title"), card.x + 24.0f, card.y + 142.0f, card.width - 48.0f, 28.0f,
                      HanjiTheme::kSealRed, 16.0f, 1);
    res.DrawTextKRWrapped(data.GetText("victory.subtitle"),
                          Rectangle{card.x + 30.0f, card.y + 194.0f, card.width - 60.0f, 70.0f},
                          16.0f, HanjiTheme::kInkDark, 1.32f);

    if (DrawButton(Rectangle{sw * 0.5f - 230.0f, card.y + 324.0f, 210.0f, 46.0f},
                   data.GetText("victory.continue_btn"), HanjiTheme::kJade, HanjiTheme::kJadeHover)) {
        GameManager::Get().SetScreen(GameScreen::Playing);
    }
    if (DrawButton(Rectangle{sw * 0.5f + 20.0f, card.y + 324.0f, 210.0f, 46.0f},
                   data.GetText("victory.restart_btn"), HanjiTheme::kBronze, HanjiTheme::kBronzeHover)) {
        GameManager::Get().StartNewGame();
    }
}

void UIManager::RenderMindscapeDecisionOverlay() {
    auto& gm = GameManager::Get();
    auto& ent = gm.Entities();
    const auto& trial = ent.GetMindscapeTrial();
    if (!trial.active || !trial.awaitingNextDecision) return;

    const auto& data = gm.Data();
    const auto& res = gm.Resources();
    const auto& skills = gm.Skills();
    const SkillSpec* sk = data.GetSkillSpec(trial.targetSkillId);
    if (!sk) return;

    int sw = gm.GetScreenWidthPx();
    int sh = gm.GetScreenHeightPx();
    DrawRectangle(0, 0, sw, sh, Color{16, 20, 36, 175});

    Rectangle card{sw * 0.5f - 310.0f, sh * 0.24f, 620.0f, 290.0f};
    DrawHanjiPanel(card, HanjiTheme::kPaperBg, HanjiTheme::kIndigo, true);

    std::string title = data.FormatText("mindscape.modal_title_fmt", {
        sk->name, skills.FormatSkillTierText(trial.toTier), std::to_string(trial.highestStageCleared)
    });
    res.DrawTextKRFit(title, card.x + 24.0f, card.y + 22.0f, card.width - 48.0f, 22.0f, HanjiTheme::kIndigo, 14.0f, 1);

    MirrorRLModelProfile nextProf = EntityManager::ComputeMirrorRLProfile(trial.currentStage + 1);
    int curBonusPct = static_cast<int>(std::round(trial.highestStageCleared * data.GetSkillConfig().peakStageBonusPct));
    int nextBonusPct = static_cast<int>(std::round((trial.currentStage + 1) * data.GetSkillConfig().peakStageBonusPct));
    std::string desc = data.FormatText("mindscape.modal_body_fmt", {
        std::to_string(trial.highestStageCleared),
        std::to_string(curBonusPct),
        std::to_string(nextProf.stage),
        std::to_string(nextProf.trainingEpisodes),
        std::to_string(nextProf.eloRating),
        std::to_string(nextBonusPct)
    });
    res.DrawTextKRWrapped(desc, Rectangle{card.x + 28.0f, card.y + 72.0f, card.width - 56.0f, 118.0f},
                          15.0f, HanjiTheme::kInkDark, 1.35f);

    if (DrawButton(Rectangle{card.x + 28.0f, card.y + 214.0f, 270.0f, 46.0f},
                   data.FormatText("mindscape.btn_next_stage_fmt", {std::to_string(nextProf.stage)}),
                   HanjiTheme::kIndigo, HanjiTheme::kIndigoHover)) {
        ent.AdvanceMindscapeNextStage();
    }
    if (DrawButton(Rectangle{card.x + card.width - 298.0f, card.y + 214.0f, 270.0f, 46.0f},
                   data.FormatText("mindscape.btn_finish_fmt", {std::to_string(trial.highestStageCleared)}),
                   HanjiTheme::kSealRed, HanjiTheme::kSealHover)) {
        ent.FinishMindscapeTrial(true);
    }
}

void UIManager::RenderManagedPanelById(const std::string& panelId) {
    m_activeRenderPanelId = panelId;
    if (panelId == "dialogue_panel")       RenderDialoguePanel();
    else if (panelId == "shop_panel")      RenderShopPanel();
    else if (panelId == "service_panel")   RenderNpcServicePanel();
    else if (panelId == "inventory_panel") RenderInventoryPanel();
    else if (panelId == "quest_log_panel") RenderQuestLogPanel();
    else if (panelId == "skill_panel")     RenderSkillPanel();
    else if (panelId == "stats_panel")     RenderStatsPanel();
    else if (panelId == "world_map_panel") RenderWorldMapPanel();
    else if (panelId == "exit_panel")      RenderExitDialog();
    else if (panelId == "dev_panel")       RenderDevBalancePanel();
    m_activeRenderPanelId.clear();
}

void UIManager::Render() {
    auto& gm = GameManager::Get();
    GameScreen screen = gm.GetScreen();
    if (screen == GameScreen::Title) {
        RenderTitleScreen();
        return;
    }

    RenderHUD();
    RenderBossBar();
    RenderQuestTracker();
    RenderMinimap();
    RenderActionBar();
    RenderItemQuickBar();
    RenderRLDebugOverlay();
    RenderToasts();

    // Ensure legacy settings flag routes into unified ESC menu before Z-order pass
    RenderSettingsPanel();
    EnsureOpenPanelsInZOrder();

    if (m_exitDialogOpen || m_worldMapOpen) {
        DrawRectangle(0, 0, gm.GetScreenWidthPx(), gm.GetScreenHeightPx(), Color{24, 18, 12, 150});
    }

    // Snapshot Z-order since clicking a background panel promotes it to front
    auto zSnapshot = m_panelZOrder;
    for (const auto& pid : zSnapshot) {
        if (IsPanelOpenById(pid)) {
            RenderManagedPanelById(pid);
        }
    }

    RenderMindscapeDecisionOverlay();

    if (screen == GameScreen::GameOver) RenderGameOverOverlay();
    else if (screen == GameScreen::Victory) RenderVictoryOverlay();

    if (!zSnapshot.empty()) RenderToasts();
}

void UIManager::RenderRLDebugOverlay() const {
    const auto& ent = GameManager::Get().Entities();
    if (!ent.IsRLDebugOverlayEnabled()) return;
    const auto& res = GameManager::Get().Resources();
    const auto& data = GameManager::Get().Data();
    const auto& snap = ent.GetRLDebugSnapshot();

    Rectangle box{14.0f, 168.0f, 296.0f, 244.0f};
    DrawRectangleRec(box, Color{12, 16, 24, 218});
    DrawRectangleLinesEx(box, 1.5f, Color{95, 220, 195, 235});

    res.DrawTextKRFit(data.GetText("rl.debug_title"), box.x + 10.0f, box.y + 8.0f, box.width - 20.0f, 16.0f, Color{120, 245, 215, 255});
    DrawLine(static_cast<int>(box.x + 8), static_cast<int>(box.y + 28), static_cast<int>(box.x + box.width - 8), static_cast<int>(box.y + 28), Color{75, 130, 125, 180});

    if (!snap.valid) {
        res.DrawTextKRWrapped(data.GetText("rl.debug_waiting"),
                              Rectangle{box.x + 10.0f, box.y + 42.0f, box.width - 20.0f, box.height - 52.0f},
                              13.0f, Color{205, 215, 225, 230});
        return;
    }

    char headerBuf[160];
    std::snprintf(headerBuf, sizeof(headerBuf), "%s | ELO %d | %dd | d=%.0fpx",
                  snap.modelId.c_str(), snap.eloRating, snap.obsDim, snap.distPx);
    res.DrawTextKRFit(headerBuf, box.x + 10.0f, box.y + 34.0f, box.width - 20.0f, 12.5f, Color{235, 225, 185, 255});

    char sensorBuf[160];
    std::snprintf(sensorBuf, sizeof(sensorBuf), "Proj:%.2f Zone:%d Wall[N%.1f S%.1f W%.1f E%.1f]",
                  snap.projProx, snap.inZoneDanger ? 1 : 0, snap.wallN, snap.wallS, snap.wallW, snap.wallE);
    res.DrawTextKRFit(sensorBuf, box.x + 10.0f, box.y + 52.0f, box.width - 20.0f, 11.5f,
                      snap.inZoneDanger ? Color{255, 110, 95, 255} : Color{175, 210, 225, 235});

    static const char* kMirrorNames[8] = {
        "IdleStrafe", "ChaseMelee", "MeleeSlash", "DashEvade",
        "CastSkill0", "CastSkill1", "CastSkill2", "RetreatKite"
    };
    static const char* kBossNames[8] = {
        "IdleRepos", "ChaseAStar", "MeleeSlam", "FireballRing",
        "AoeZone", "ChargeDash", "Summon", "EnrageRoar"
    };
    const char** names = (snap.arena == "boss") ? kBossNames : kMirrorNames;

    float y = box.y + 74.0f;
    for (int i = 0; i < 8; ++i) {
        bool valid = snap.mask[static_cast<size_t>(i)];
        bool chosen = (i == snap.chosenAction);
        float prob = snap.probs[static_cast<size_t>(i)];
        Color labelCol = chosen ? GOLD : (valid ? RAYWHITE : Color{110, 118, 130, 180});
        res.DrawTextKRFit(names[i], box.x + 10.0f, y, 88.0f, 12.0f, labelCol);

        Rectangle barBg{box.x + 102.0f, y + 2.0f, 136.0f, 12.0f};
        DrawRectangleRec(barBg, Color{28, 34, 46, 220});
        if (valid && prob > 0.001f) {
            Rectangle barFg{barBg.x, barBg.y, barBg.width * std::clamp(prob, 0.0f, 1.0f), barBg.height};
            DrawRectangleRec(barFg, chosen ? Color{245, 195, 65, 240} : Color{85, 185, 235, 215});
        }
        DrawRectangleLinesEx(barBg, 1.0f, chosen ? GOLD : Color{70, 82, 102, 190});

        char pctBuf[24];
        std::snprintf(pctBuf, sizeof(pctBuf), valid ? "%4.1f%%" : "MASK", prob * 100.0f);
        res.DrawTextKRFit(pctBuf, box.x + 244.0f, y, 44.0f, 11.5f, labelCol);
        y += 20.0f;
    }
}

void UIManager::RenderDevBalancePanel() {
#ifdef JANGBAEK_SHIPPING_BUILD
    return;
#else
    auto& gm = GameManager::Get();
    if (!gm.IsDevModeEnabled()) return;
    const auto& res = gm.Resources();
    const auto& data = gm.Data();
    auto& ent = gm.Entities();
    auto& skills = gm.Skills();
    auto& eco = gm.Economy();
    const auto& p = ent.GetPlayer();

    float sw = static_cast<float>(gm.GetScreenWidthPx());
    Rectangle box = ApplyDraggablePanelRect("dev_panel", Rectangle{sw - 486.0f, 68.0f, 472.0f, 588.0f}, 30.0f, 434.0f);
    DrawRectangleRec(box, Color{16, 19, 30, 236});
    DrawRectangleLinesEx(box, 1.8f, Color{245, 195, 65, 240});
    DrawDragGripIndicator(box, 30.0f, 434.0f);

    // Header title + Close [X]
    res.DrawTextKRFit(data.GetText("dev.title"), box.x + 12.0f, box.y + 7.0f, box.width - 52.0f, 16.0f, GOLD);
    if (DrawMiniButton(Rectangle{box.x + box.width - 32.0f, box.y + 5.0f, 26.0f, 22.0f}, "X",
                       Color{115, 36, 34, 240}, Color{168, 52, 46, 250}, 12.5f)) {
        gm.SetDevModeEnabled(false);
        return;
    }

    // Live 2-line player summary
    std::string sum1 = data.FormatText("dev.summary_fmt", {
        std::to_string(p.level), std::to_string(data.GetPlayerSpec().maxLevel),
        std::to_string(p.hp), std::to_string(p.maxHp),
        std::to_string(static_cast<int>(std::round(p.mp))), std::to_string(p.maxMp),
        std::to_string(static_cast<int>(std::round(p.energy))), std::to_string(p.maxEnergy)
    });
    std::string sum2 = data.FormatText("dev.summary2_fmt", {
        std::to_string(ent.GetEffectivePlayerAtk()), std::to_string(p.def),
        std::to_string(p.goodKarma), std::to_string(p.evilKarma),
        std::to_string(eco.GetGold())
    });
    res.DrawTextKRFit(sum1, box.x + 12.0f, box.y + 30.0f, box.width - 24.0f, 11.5f, Color{198, 228, 245, 245});
    res.DrawTextKRFit(sum2, box.x + 12.0f, box.y + 46.0f, box.width - 24.0f, 11.5f, Color{236, 214, 152, 245});
    DrawLine(static_cast<int>(box.x + 8), static_cast<int>(box.y + 63),
             static_cast<int>(box.x + box.width - 8), static_cast<int>(box.y + 63), Color{95, 85, 58, 195});

    const Color btnBg{34, 42, 62, 240};
    const Color btnHover{62, 82, 122, 250};
    const Color btnMinus{72, 36, 44, 240};
    const Color btnMinusHv{112, 52, 62, 250};
    const Color btnPlus{30, 68, 56, 240};
    const Color btnPlusHv{44, 104, 84, 250};
    const Color btnAccent{108, 46, 38, 245};
    const Color btnAccentHv{148, 64, 52, 250};
    const Color tabActive{136, 98, 34, 248};
    const Color tabActiveHv{168, 124, 48, 252};

    // 3 Top Tabs: [Stats] | [Skills] | [World & Tools]
    const float tabY = box.y + 69.0f;
    const float tabGap = 6.0f;
    const float tabW = (box.width - 24.0f - tabGap * 2.0f) / 3.0f;
    const char* tabKeys[3] = {"dev.tab_stats", "dev.tab_skills", "dev.tab_world"};
    for (int t = 0; t < 3; ++t) {
        Rectangle tr{box.x + 12.0f + t * (tabW + tabGap), tabY, tabW, 26.0f};
        bool sel = (m_devTab == t);
        if (DrawMiniButton(tr, data.GetText(tabKeys[t]), sel ? tabActive : btnBg, sel ? tabActiveHv : btnHover, 13.5f)) {
            m_devTab = t;
        }
    }

    float y = tabY + 32.0f;
    const float innerX = box.x + 12.0f;
    const float innerW = box.width - 24.0f;

    if (m_devTab == 0) {
        // ==================== TAB 0: STATS (RAISE & LOWER ALL STATS) ====================
        res.DrawTextKRFit(data.GetText("dev.sec_level_gold"), innerX, y, innerW, 12.0f, Color{238, 212, 146, 245});
        y += 16.0f;

        // Level row: [-5][-1][+1][+5]
        res.DrawTextKRFit(data.FormatText("dev.stat_level_fmt", {
            std::to_string(p.level), std::to_string(data.GetPlayerSpec().maxLevel)
        }), innerX, y + 3.0f, 168.0f, 12.5f, WHITE);
        {
            const float bw = 54.0f;
            const float bgap = 4.0f;
            float bx = innerX + innerW - (bw * 4.0f + bgap * 3.0f);
            if (DrawMiniButton(Rectangle{bx, y, bw, 22.0f}, "-5", btnMinus, btnMinusHv)) ent.DevSetPlayerLevel(p.level - 5);
            bx += bw + bgap;
            if (DrawMiniButton(Rectangle{bx, y, bw, 22.0f}, "-1", btnMinus, btnMinusHv)) ent.DevSetPlayerLevel(p.level - 1);
            bx += bw + bgap;
            if (DrawMiniButton(Rectangle{bx, y, bw, 22.0f}, "+1", btnPlus, btnPlusHv))   ent.DevSetPlayerLevel(p.level + 1);
            bx += bw + bgap;
            if (DrawMiniButton(Rectangle{bx, y, bw, 22.0f}, "+5", btnPlus, btnPlusHv))   ent.DevSetPlayerLevel(p.level + 5);
        }
        y += 25.0f;

        // Gold row: [-1000][+1000][+10000]
        res.DrawTextKRFit(data.FormatText("dev.stat_gold_fmt", {std::to_string(eco.GetGold())}),
                          innerX, y + 3.0f, 168.0f, 12.5f, Color{245, 215, 110, 255});
        {
            const float bw = 73.0f;
            const float bgap = 4.0f;
            float bx = innerX + innerW - (bw * 3.0f + bgap * 2.0f);
            if (DrawMiniButton(Rectangle{bx, y, bw, 22.0f}, "-1000", btnMinus, btnMinusHv))  eco.DevAdjustGold(-1000);
            bx += bw + bgap;
            if (DrawMiniButton(Rectangle{bx, y, bw, 22.0f}, "+1000", btnPlus, btnPlusHv))    eco.DevAdjustGold(1000);
            bx += bw + bgap;
            if (DrawMiniButton(Rectangle{bx, y, bw, 22.0f}, "+10000", btnPlus, btnPlusHv))   eco.DevAdjustGold(10000);
        }
        y += 29.0f;

        // Section: Base / Special Stats & Karma
        res.DrawTextKRFit(data.GetText("dev.sec_base_stats"), innerX, y, innerW, 12.0f, Color{238, 212, 146, 245});
        y += 16.0f;

        struct BaseStatRow {
            const char* labelKey;
            const char* statKey;
            int baseVal;
            int totalVal;
            bool showTotal;
            int stepSmall;
            int stepBig;
            bool isKarmaGood;
            bool isKarmaEvil;
        };
        const BaseStatRow baseRows[8] = {
            {"dev.stat_str",        "str",         p.baseStr,     p.totalStr,     true,  1,  10, false, false},
            {"dev.stat_agi",        "agi",         p.baseAgi,     p.totalAgi,     true,  1,  10, false, false},
            {"dev.stat_int",        "int",         p.baseInt,     p.totalInt,     true,  1,  10, false, false},
            {"dev.stat_luk",        "luk",         p.baseLuk,     p.totalLuk,     true,  1,  10, false, false},
            {"dev.stat_doryeok",    "doryeok",     p.baseDoryeok, p.totalDoryeok, true,  1,  10, false, false},
            {"dev.stat_points",     "stat_points", p.statPoints,  p.statPoints,   false, 1,  10, false, false},
            {"dev.stat_good_karma", "",            p.goodKarma,   p.goodKarma,    false, 10, 50, true,  false},
            {"dev.stat_evil_karma", "",            p.evilKarma,   p.evilKarma,    false, 10, 50, false, true},
        };

        const float sbw = 54.0f;
        const float sgap = 4.0f;
        const float btnBlockW = sbw * 4.0f + sgap * 3.0f;
        for (int i = 0; i < 8; ++i) {
            const auto& row = baseRows[i];
            if (i % 2 == 0) {
                DrawRectangleRec(Rectangle{innerX, y, innerW, 21.0f}, Color{26, 30, 44, 150});
            }
            char valBuf[96];
            if (row.showTotal && row.totalVal != row.baseVal) {
                std::snprintf(valBuf, sizeof(valBuf), "%s: %d (%d)",
                              data.GetText(row.labelKey).c_str(), row.baseVal, row.totalVal);
            } else {
                std::snprintf(valBuf, sizeof(valBuf), "%s: %d",
                              data.GetText(row.labelKey).c_str(), row.baseVal);
            }
            res.DrawTextKRFit(valBuf, innerX + 4.0f, y + 3.0f, innerW - btnBlockW - 10.0f, 12.0f, Color{236, 238, 244, 250});

            float bx = innerX + innerW - btnBlockW;
            std::string lblBigM   = "-" + std::to_string(row.stepBig);
            std::string lblSmallM = "-" + std::to_string(row.stepSmall);
            std::string lblSmallP = "+" + std::to_string(row.stepSmall);
            std::string lblBigP   = "+" + std::to_string(row.stepBig);

            auto applyDelta = [&](int d) {
                if (row.isKarmaGood)      ent.DevAdjustKarma(d, 0);
                else if (row.isKarmaEvil) ent.DevAdjustKarma(0, d);
                else                      ent.DevAdjustBaseStat(row.statKey, d);
            };
            if (DrawMiniButton(Rectangle{bx, y, sbw, 20.0f}, lblBigM, btnMinus, btnMinusHv, 11.5f))   applyDelta(-row.stepBig);
            bx += sbw + sgap;
            if (DrawMiniButton(Rectangle{bx, y, sbw, 20.0f}, lblSmallM, btnMinus, btnMinusHv, 11.5f)) applyDelta(-row.stepSmall);
            bx += sbw + sgap;
            if (DrawMiniButton(Rectangle{bx, y, sbw, 20.0f}, lblSmallP, btnPlus, btnPlusHv, 11.5f))   applyDelta(row.stepSmall);
            bx += sbw + sgap;
            if (DrawMiniButton(Rectangle{bx, y, sbw, 20.0f}, lblBigP, btnPlus, btnPlusHv, 11.5f))     applyDelta(row.stepBig);
            y += 22.0f;
        }

        // Section: Direct Combat Stat Overrides (Scrollable)
        y += 4.0f;
        struct CombatStatRow {
            const char* labelKey;
            const char* bonusKey;
            float currentVal;
            bool isPercent;
            float stepSmall;
            float stepBig;
        };
        const CombatStatRow cRows[11] = {
            {"dev.cstat_atk",         "atk",            static_cast<float>(ent.GetEffectivePlayerAtk()), false, 10.0f,  50.0f},
            {"dev.cstat_def",         "def",            static_cast<float>(p.def),                       false, 5.0f,   20.0f},
            {"dev.cstat_max_hp",      "max_hp",         static_cast<float>(p.maxHp),                     false, 50.0f,  200.0f},
            {"dev.cstat_max_mp",      "max_mp",         static_cast<float>(p.maxMp),                     false, 30.0f,  100.0f},
            {"dev.cstat_max_energy",  "max_energy",     static_cast<float>(p.maxEnergy),                 false, 30.0f,  100.0f},
            {"dev.cstat_move_speed",  "move_speed_pct", p.moveSpeedMult * 100.0f,                        true,  10.0f,  30.0f},
            {"dev.cstat_crit_chance", "crit_chance",    p.critChancePct,                                 true,  5.0f,   20.0f},
            {"dev.cstat_crit_dmg",    "crit_damage",    p.critDamageMult * 100.0f,                       true,  25.0f,  100.0f},
            {"dev.cstat_evasion",     "evasion",        p.evasionPct,                                    true,  5.0f,   20.0f},
            {"dev.cstat_skill_power", "skill_power",    p.skillPowerMult * 100.0f,                       true,  20.0f,  100.0f},
            {"dev.cstat_dosul_power", "dosul_power",    p.dosulPowerMult * 100.0f,                       true,  20.0f,  100.0f},
        };
        const int totalCRows = 11;
        const int visibleCRows = 7;
        const int maxCScroll = std::max(0, totalCRows - visibleCRows);

        res.DrawTextKRFit(data.GetText("dev.sec_combat_stats"), innerX, y, innerW - 60.0f, 12.0f, Color{238, 212, 146, 245});
        if (DrawMiniButton(Rectangle{innerX + innerW - 54.0f, y - 2.0f, 24.0f, 17.0f}, "^", btnBg, btnHover, 11.0f)) {
            m_devCombatStatScroll = std::max(0, m_devCombatStatScroll - 1);
        }
        if (DrawMiniButton(Rectangle{innerX + innerW - 26.0f, y - 2.0f, 24.0f, 17.0f}, "v", btnBg, btnHover, 11.0f)) {
            m_devCombatStatScroll = std::min(maxCScroll, m_devCombatStatScroll + 1);
        }
        y += 17.0f;

        Rectangle cListRect{innerX, y, innerW, static_cast<float>(visibleCRows) * 22.0f};
        if (IsPanelInteractive("dev_panel") && CheckCollisionPointRec(GetMousePosition(), cListRect)) {
            float wheel = GetMouseWheelMove();
            if (wheel > 0.0f) m_devCombatStatScroll = std::max(0, m_devCombatStatScroll - 1);
            else if (wheel < 0.0f) m_devCombatStatScroll = std::min(maxCScroll, m_devCombatStatScroll + 1);
        }
        m_devCombatStatScroll = std::clamp(m_devCombatStatScroll, 0, maxCScroll);

        for (int vi = 0; vi < visibleCRows; ++vi) {
            int idx = m_devCombatStatScroll + vi;
            if (idx >= totalCRows) break;
            const auto& row = cRows[idx];
            if (vi % 2 == 0) {
                DrawRectangleRec(Rectangle{innerX, y, innerW, 21.0f}, Color{26, 30, 44, 150});
            }
            float bonus = ent.GetDevCombatStatBonus(row.bonusKey);
            char valBuf[96];
            if (std::abs(bonus) > 0.01f) {
                std::snprintf(valBuf, sizeof(valBuf), row.isPercent ? "%s: %.0f%% (%+.0f)" : "%s: %.0f (%+.0f)",
                              data.GetText(row.labelKey).c_str(), row.currentVal, bonus);
            } else {
                std::snprintf(valBuf, sizeof(valBuf), row.isPercent ? "%s: %.0f%%" : "%s: %.0f",
                              data.GetText(row.labelKey).c_str(), row.currentVal);
            }
            Color valCol = (bonus > 0.01f) ? Color{140, 238, 172, 255}
                                           : ((bonus < -0.01f) ? Color{248, 148, 148, 255} : Color{226, 230, 240, 250});
            res.DrawTextKRFit(valBuf, innerX + 4.0f, y + 3.0f, innerW - btnBlockW - 10.0f, 11.5f, valCol);

            float bx = innerX + innerW - btnBlockW;
            std::string lblBigM   = "-" + std::to_string(static_cast<int>(row.stepBig));
            std::string lblSmallM = "-" + std::to_string(static_cast<int>(row.stepSmall));
            std::string lblSmallP = "+" + std::to_string(static_cast<int>(row.stepSmall));
            std::string lblBigP   = "+" + std::to_string(static_cast<int>(row.stepBig));
            if (DrawMiniButton(Rectangle{bx, y, sbw, 20.0f}, lblBigM, btnMinus, btnMinusHv, 11.0f))   ent.DevAdjustCombatStat(row.bonusKey, -row.stepBig);
            bx += sbw + sgap;
            if (DrawMiniButton(Rectangle{bx, y, sbw, 20.0f}, lblSmallM, btnMinus, btnMinusHv, 11.0f)) ent.DevAdjustCombatStat(row.bonusKey, -row.stepSmall);
            bx += sbw + sgap;
            if (DrawMiniButton(Rectangle{bx, y, sbw, 20.0f}, lblSmallP, btnPlus, btnPlusHv, 11.0f))   ent.DevAdjustCombatStat(row.bonusKey, row.stepSmall);
            bx += sbw + sgap;
            if (DrawMiniButton(Rectangle{bx, y, sbw, 20.0f}, lblBigP, btnPlus, btnPlusHv, 11.0f))     ent.DevAdjustCombatStat(row.bonusKey, row.stepBig);
            y += 22.0f;
        }

        // Bottom quick actions
        const float footY = box.y + box.height - 34.0f;
        const float fw = (innerW - 8.0f) / 3.0f;
        if (DrawMiniButton(Rectangle{innerX, footY, fw, 26.0f}, data.GetText("dev.btn_full_heal"), btnPlus, btnPlusHv, 12.5f)) {
            ent.RevivePlayerFull();
        }
        if (DrawMiniButton(Rectangle{innerX + fw + 4.0f, footY, fw, 26.0f},
                           data.GetText(gm.IsDevGodMode() ? "dev.btn_god_on" : "dev.btn_god_off"),
                           gm.IsDevGodMode() ? btnAccent : btnBg, gm.IsDevGodMode() ? btnAccentHv : btnHover, 12.5f)) {
            gm.ToggleDevGodMode();
        }
        if (DrawMiniButton(Rectangle{innerX + (fw + 4.0f) * 2.0f, footY, fw, 26.0f},
                           data.GetText("dev.btn_reset_stats"), btnAccent, btnAccentHv, 12.5f)) {
            ent.DevResetAllStats();
            gm.AddToast(data.GetText("dev.toast_stats_reset"), SKYBLUE, 2.2f);
        }
    } else if (m_devTab == 1) {
        // ==================== TAB 1: SKILLS (ALL SKILLS UP/DOWN & UNLOCK/LOCK) ====================
        const auto& cfg = data.GetSkillConfig();
        const float bw3 = (innerW - 8.0f) / 3.0f;
        if (DrawMiniButton(Rectangle{innerX, y, bw3, 24.0f}, data.GetText("dev.btn_unlock_skills"), btnPlus, btnPlusHv, 12.0f)) {
            skills.UnlockAllSkills();
        }
        if (DrawMiniButton(Rectangle{innerX + bw3 + 4.0f, y, bw3, 24.0f}, data.GetText("dev.btn_reset_skills"), btnMinus, btnMinusHv, 12.0f)) {
            skills.DevResetAllSkillsToDefault();
        }
        if (DrawMiniButton(Rectangle{innerX + (bw3 + 4.0f) * 2.0f, y, bw3, 24.0f}, data.GetText("dev.btn_reset_cd"), btnBg, btnHover, 12.0f)) {
            skills.ResetAllCooldowns();
        }
        y += 28.0f;

        // Bulk mastery tier controls
        const float bw5 = (innerW - 16.0f) / 5.0f;
        if (DrawMiniButton(Rectangle{innerX, y, bw5, 22.0f}, data.GetText("dev.btn_all_tier1"), btnMinus, btnMinusHv, 11.0f)) {
            skills.DevSetAllSkillsMastery(1, 0.0f);
        }
        if (DrawMiniButton(Rectangle{innerX + (bw5 + 4.0f) * 1.0f, y, bw5, 22.0f}, data.GetText("dev.btn_all_tier_down"), btnMinus, btnMinusHv, 11.0f)) {
            skills.DevAdjustAllSkillsTier(-1);
        }
        if (DrawMiniButton(Rectangle{innerX + (bw5 + 4.0f) * 2.0f, y, bw5, 22.0f}, data.GetText("dev.btn_all_tier_up"), btnPlus, btnPlusHv, 11.0f)) {
            skills.DevAdjustAllSkillsTier(1);
        }
        if (DrawMiniButton(Rectangle{innerX + (bw5 + 4.0f) * 3.0f, y, bw5, 22.0f}, data.GetText("dev.btn_all_100"), btnBg, btnHover, 11.0f)) {
            for (const auto& sk : data.GetAllSkills()) {
                skills.DevAdjustSkillMasteryPct(sk.id, 100.0f);
            }
        }
        if (DrawMiniButton(Rectangle{innerX + (bw5 + 4.0f) * 4.0f, y, bw5, 22.0f}, data.GetText("dev.btn_all_geuk"), tabActive, tabActiveHv, 11.0f)) {
            skills.UnlockAllSkills();
            skills.DevSetAllSkillsMastery(cfg.geukseongTier, 100.0f);
        }
        y += 26.0f;

        // Slot count stepper + category filter pills
        std::string slotLbl = data.FormatText("dev.slots_fmt", {
            std::to_string(skills.GetUnlockedSlotCount()), std::to_string(skills.GetMaxSlotCount())
        });
        res.DrawTextKRFit(slotLbl, innerX, y + 3.0f, 84.0f, 11.5f, Color{238, 212, 146, 245});
        if (DrawMiniButton(Rectangle{innerX + 86.0f, y, 22.0f, 20.0f}, "-", btnMinus, btnMinusHv, 12.0f)) {
            skills.SetUnlockedSlotCount(skills.GetUnlockedSlotCount() - 1);
        }
        if (DrawMiniButton(Rectangle{innerX + 110.0f, y, 22.0f, 20.0f}, "+", btnPlus, btnPlusHv, 12.0f)) {
            skills.SetUnlockedSlotCount(skills.GetUnlockedSlotCount() + 1);
        }

        const char* filterKeys[5] = {
            "dev.filter_all", "dev.filter_martial", "dev.filter_dosul", "dev.filter_gyeonggong", "dev.filter_passive"
        };
        float fx = innerX + 140.0f;
        const float fwPill = (innerW - 140.0f - 12.0f) / 5.0f;
        for (int fi = 0; fi < 5; ++fi) {
            bool activeF = (m_devSkillFilter == fi);
            if (DrawMiniButton(Rectangle{fx + fi * (fwPill + 3.0f), y, fwPill, 20.0f},
                               data.GetText(filterKeys[fi]), activeF ? tabActive : btnBg, activeF ? tabActiveHv : btnHover, 11.0f)) {
                m_devSkillFilter = fi;
                m_devSkillScroll = 0;
            }
        }
        y += 24.0f;

        // Filter skill list
        std::vector<const SkillSpec*> filtered;
        for (const auto& sk : data.GetAllSkills()) {
            bool keep = true;
            if (m_devSkillFilter == 1)      keep = (sk.kind == SkillKind::Active && sk.school == SkillSchool::Martial);
            else if (m_devSkillFilter == 2) keep = (sk.kind == SkillKind::Active && sk.school == SkillSchool::Dosul);
            else if (m_devSkillFilter == 3) keep = (sk.kind == SkillKind::Gyeonggong);
            else if (m_devSkillFilter == 4) keep = (sk.kind == SkillKind::Passive);
            if (keep) filtered.push_back(&sk);
        }

        const int visibleCards = 8;
        const int totalSkills = static_cast<int>(filtered.size());
        const int maxSkillScroll = std::max(0, totalSkills - visibleCards);
        m_devSkillScroll = std::clamp(m_devSkillScroll, 0, maxSkillScroll);

        // Count & scroll buttons bar
        int shownFrom = (totalSkills > 0) ? (m_devSkillScroll + 1) : 0;
        int shownTo = std::min(totalSkills, m_devSkillScroll + visibleCards);
        res.DrawTextKRFit(data.FormatText("dev.skill_count_fmt", {
            std::to_string(totalSkills), std::to_string(shownFrom), std::to_string(shownTo)
        }), innerX, y + 1.0f, innerW - 60.0f, 11.0f, Color{185, 208, 226, 230});
        if (DrawMiniButton(Rectangle{innerX + innerW - 54.0f, y - 1.0f, 24.0f, 17.0f}, "^", btnBg, btnHover, 11.0f)) {
            m_devSkillScroll = std::max(0, m_devSkillScroll - 1);
        }
        if (DrawMiniButton(Rectangle{innerX + innerW - 26.0f, y - 1.0f, 24.0f, 17.0f}, "v", btnBg, btnHover, 11.0f)) {
            m_devSkillScroll = std::min(maxSkillScroll, m_devSkillScroll + 1);
        }
        y += 18.0f;

        const float cardH = 44.0f;
        const float cardGap = 3.0f;
        Rectangle listRect{innerX, y, innerW, static_cast<float>(visibleCards) * (cardH + cardGap)};
        if (IsPanelInteractive("dev_panel") && CheckCollisionPointRec(GetMousePosition(), listRect)) {
            float wheel = GetMouseWheelMove();
            if (wheel > 0.0f) m_devSkillScroll = std::max(0, m_devSkillScroll - 1);
            else if (wheel < 0.0f) m_devSkillScroll = std::min(maxSkillScroll, m_devSkillScroll + 1);
        }

        for (int vi = 0; vi < visibleCards; ++vi) {
            int idx = m_devSkillScroll + vi;
            if (idx >= totalSkills) break;
            const SkillSpec& sk = *filtered[static_cast<size_t>(idx)];
            bool unlocked = (sk.kind == SkillKind::Passive) ? skills.IsPassiveActive(sk.id) : skills.IsSkillUnlocked(sk.id);
            SkillMasteryState ms = skills.GetSkillMastery(sk.id);

            Rectangle card{innerX, y, innerW, cardH};
            DrawRectangleRounded(card, 0.12f, 4, unlocked ? Color{26, 33, 50, 225} : Color{22, 22, 30, 195});
            DrawRectangleRoundedLinesEx(card, 0.12f, 4, 1.0f,
                                        unlocked ? Color{118, 102, 68, 215} : Color{62, 62, 74, 170});

            // Row 1 inside card: Name + School/Kind | [Unlock/Lock] [Equip/Slot]
            std::string titleText = sk.name + " [" + skills.FormatSkillSchoolText(sk.school) + "]";
            res.DrawTextKRFit(titleText, card.x + 6.0f, card.y + 3.0f, card.width - 134.0f, 12.5f,
                              unlocked ? Color{248, 240, 214, 255} : Color{148, 150, 160, 220});

            // Unlock / Lock toggle
            if (DrawMiniButton(Rectangle{card.x + card.width - 124.0f, card.y + 2.0f, 54.0f, 18.0f},
                               data.GetText(unlocked ? "dev.skill_unlocked" : "dev.skill_locked"),
                               unlocked ? btnPlus : Color{54, 52, 62, 235},
                               unlocked ? btnPlusHv : Color{82, 78, 94, 245}, 11.0f)) {
                skills.DevSetSkillUnlocked(sk.id, !unlocked);
            }

            // Equip / Unequip button (or Passive tag)
            Rectangle eqRect{card.x + card.width - 66.0f, card.y + 2.0f, 60.0f, 18.0f};
            if (sk.kind == SkillKind::Passive) {
                DrawRectangleRounded(eqRect, 0.18f, 4, Color{48, 44, 34, 210});
                res.DrawTextKRFit(data.GetText("dev.skill_passive_tag"), eqRect.x + 4.0f, eqRect.y + 3.0f,
                                  eqRect.width - 8.0f, 10.5f, Color{228, 206, 138, 240}, 9.0f, 1);
            } else if (sk.kind == SkillKind::Gyeonggong) {
                bool eq = (skills.GetEquippedGyeonggongId() == sk.id);
                if (DrawMiniButton(eqRect, data.GetText(eq ? "dev.skill_equipped_gg" : "dev.skill_equip"),
                                   eq ? Color{36, 98, 92, 245} : btnBg, eq ? Color{52, 132, 124, 250} : btnHover, 10.5f)) {
                    skills.DevToggleEquipSkill(sk.id);
                }
            } else {
                int eqSlot = skills.FindEquippedSlot(sk.id);
                std::string eqLbl = (eqSlot >= 0)
                    ? data.FormatText("dev.skill_equipped_fmt", {std::to_string(eqSlot + 1)})
                    : data.GetText("dev.skill_equip");
                if (DrawMiniButton(eqRect, eqLbl, eqSlot >= 0 ? Color{48, 76, 134, 245} : btnBg,
                                   eqSlot >= 0 ? Color{70, 106, 178, 250} : btnHover, 10.5f)) {
                    skills.DevToggleEquipSkill(sk.id);
                }
            }

            // Row 2 inside card: Tier [-1][TierText][+1]  |  Mastery [-25%][XX%][+25%][100%]
            float r2y = card.y + 23.0f;
            if (DrawMiniButton(Rectangle{card.x + 6.0f, r2y, 28.0f, 18.0f}, "-1", btnMinus, btnMinusHv, 11.0f)) {
                skills.DevAdjustSkillTier(sk.id, -1);
            }
            std::string tierText = skills.FormatSkillTierText(ms.tier);
            Color tierCol = (ms.tier >= cfg.geukseongTier) ? GOLD
                                                           : ((ms.tier >= cfg.maxNormalTier) ? Color{245, 178, 96, 255} : Color{198, 224, 244, 250});
            res.DrawTextKRFit(tierText, card.x + 38.0f, r2y + 2.0f, 90.0f, 11.5f, tierCol, 9.5f, 1);
            if (DrawMiniButton(Rectangle{card.x + 132.0f, r2y, 28.0f, 18.0f}, "+1", btnPlus, btnPlusHv, 11.0f)) {
                skills.DevAdjustSkillTier(sk.id, 1);
            }

            // Mastery % controls on right half
            float mx = card.x + card.width - 216.0f;
            if (DrawMiniButton(Rectangle{mx, r2y, 42.0f, 18.0f}, "-25%", btnMinus, btnMinusHv, 10.5f)) {
                skills.DevAdjustSkillMasteryPct(sk.id, -25.0f);
            }
            char pctBuf[24];
            std::snprintf(pctBuf, sizeof(pctBuf), "%3d%%", static_cast<int>(std::round(ms.masteryPct)));
            Color pctCol = (ms.masteryPct >= 99.9f) ? GOLD : Color{215, 224, 236, 245};
            res.DrawTextKRFit(pctBuf, mx + 46.0f, r2y + 2.0f, 40.0f, 11.5f, pctCol, 9.5f, 1);
            if (DrawMiniButton(Rectangle{mx + 90.0f, r2y, 42.0f, 18.0f}, "+25%", btnPlus, btnPlusHv, 10.5f)) {
                skills.DevAdjustSkillMasteryPct(sk.id, 25.0f);
            }
            if (DrawMiniButton(Rectangle{mx + 136.0f, r2y, 40.0f, 18.0f}, "100%", tabActive, tabActiveHv, 10.5f)) {
                skills.DevAdjustSkillMasteryPct(sk.id, 100.0f);
            }
            if (DrawMiniButton(Rectangle{mx + 180.0f, r2y, 30.0f, 18.0f}, "0%", btnBg, btnHover, 10.5f)) {
                skills.DevAdjustSkillMasteryPct(sk.id, -100.0f);
            }

            y += cardH + cardGap;
        }
    } else {
        // ==================== TAB 2: WORLD & TOOLS ====================
        const float colW2 = (innerW - 6.0f) / 2.0f;
        const float colW3 = (innerW - 12.0f) / 3.0f;

        res.DrawTextKRFit(data.GetText("dev.sec_player"), innerX, y, innerW, 12.5f, Color{238, 212, 146, 245});
        y += 20.0f;
        if (DrawMiniButton(Rectangle{innerX, y, colW3, 28.0f}, data.GetText("dev.btn_full_heal"), btnPlus, btnPlusHv, 13.0f)) {
            ent.RevivePlayerFull();
        }
        if (DrawMiniButton(Rectangle{innerX + colW3 + 6.0f, y, colW3, 28.0f},
                           data.GetText(gm.IsDevGodMode() ? "dev.btn_god_on" : "dev.btn_god_off"),
                           gm.IsDevGodMode() ? btnAccent : btnBg, gm.IsDevGodMode() ? btnAccentHv : btnHover, 13.0f)) {
            gm.ToggleDevGodMode();
        }
        if (DrawMiniButton(Rectangle{innerX + (colW3 + 6.0f) * 2.0f, y, colW3, 28.0f}, data.GetText("dev.btn_reset_cd"), btnBg, btnHover, 13.0f)) {
            skills.ResetAllCooldowns();
        }
        y += 40.0f;

        res.DrawTextKRFit(data.GetText("dev.sec_tools"), innerX, y, innerW, 12.5f, Color{238, 212, 146, 245});
        y += 20.0f;
        if (DrawMiniButton(Rectangle{innerX, y, innerW, 30.0f}, data.GetText("dev.btn_hot_reload"), btnAccent, btnAccentHv, 13.5f)) {
            gm.HotReloadBalanceData();
        }
        y += 36.0f;
        if (DrawMiniButton(Rectangle{innerX, y, colW2, 28.0f}, data.GetText("dev.btn_respawn"), btnBg, btnHover, 13.0f)) {
            ent.DevRespawnCurrentMapEnemies();
        }
        if (DrawMiniButton(Rectangle{innerX + colW2 + 6.0f, y, colW2, 28.0f}, data.GetText("dev.btn_rl_debug"), btnBg, btnHover, 13.0f)) {
            ent.ToggleRLDebugOverlay();
        }
        y += 42.0f;

        res.DrawTextKRFit(data.GetText("dev.sec_teleport"), innerX, y, innerW, 12.5f, Color{238, 212, 146, 245});
        y += 20.0f;
        struct DevTpEntry { const char* key; const char* mapId; int tx; int ty; bool mindscape; };
        static const DevTpEntry kTeleports[8] = {
            {"dev.tp_boss",      "boss_room",     11, 13, false},
            {"dev.tp_mindscape", "map_mindscape",  7,  9, true},
            {"dev.tp_hanyang",   "map_hanyang",   12, 27, false},
            {"dev.tp_pocheon",   "map_pocheon",    6, 20, false},
            {"dev.tp_cheorwon",  "map_cheorwon",   8, 18, false},
            {"dev.tp_gapsan",    "map_gapsan",     8, 18, false},
            {"dev.tp_hyesan",    "map_hyesan",     8, 18, false},
            {"dev.tp_lava",      "lava_crypt",     6, 12, false},
        };
        for (int i = 0; i < 8; ++i) {
            int col = i % 2;
            int row = i / 2;
            Rectangle r{innerX + col * (colW2 + 6.0f), y + row * 34.0f, colW2, 28.0f};
            if (DrawMiniButton(r, data.GetText(kTeleports[i].key), btnBg, btnHover, 13.0f)) {
                if (kTeleports[i].mindscape) {
                    gm.ChangeMap("map_mindscape", 7, 9, false);
                    ent.RevivePlayerFull();
                    ent.SpawnMirrorSelfFromPlayer(1);
                } else {
                    gm.ChangeMap(kTeleports[i].mapId, kTeleports[i].tx, kTeleports[i].ty, false);
                }
            }
        }
    }
#endif
}

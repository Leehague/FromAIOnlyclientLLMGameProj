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
#include "core/GameManager.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

static Rectangle WidgetRect(const HudWidgetSpec* w, Rectangle fallback) {
    if (!w) return fallback;
    return Rectangle{w->x, w->y, w->width, w->height};
}

bool UIManager::Init() {
    m_lobbyPlayerName = GameManager::Get().Data().GetPlayerSpec().name;
    m_nameInputFocused = false;
    m_settingsOpen = false;
    m_waitingRebind = false;
    m_exitDialogOpen = false;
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

void UIManager::CloseAllPanels() {
    m_dialogueOpen = false;
    m_shopOpen = false;
    m_serviceOpen = false;
    m_inventoryOpen = false;
    m_questLogOpen = false;
    m_skillBookOpen = false;
    m_statsOpen = false;
    m_settingsOpen = false;
    m_waitingRebind = false;
    m_exitDialogOpen = false;
}

void UIManager::OpenExitDialog() {
    m_nameInputFocused = false;
    m_waitingRebind = false;
    m_exitDialogOpen = true;
}

void UIManager::CloseExitDialog() {
    m_exitDialogOpen = false;
}

bool UIManager::IsBlockingGameplayInput() const {
    return m_dialogueOpen || m_shopOpen || m_serviceOpen || m_inventoryOpen || m_questLogOpen || m_skillBookOpen || m_statsOpen || m_settingsOpen || m_exitDialogOpen;
}

void UIManager::PushToast(const std::string& text, Color color, float duration) {
    m_toasts.push_back(ToastMessage{text, color, 0.0f, duration});
    if (m_toasts.size() > 4) {
        m_toasts.erase(m_toasts.begin());
    }
}

void UIManager::OpenQuestDialogueForNpc(const NpcSpec& npc) {
    const auto& data = GameManager::Get().Data();
    m_serviceOpen = false;
    m_shopOpen = false;
    m_dialogueOpen = true;
    m_dialogueNpcName = npc.name;
    m_dialogueQuestId.clear();
    m_dialogueQuestAction = 0;

    auto& quests = GameManager::Get().Quests();
    std::string qid = quests.FindRelevantQuestForNpc(npc.id);
    if (qid.empty()) {
        m_dialogueText = data.FormatText("npc.all_quests_done", {npc.greeting});
        return;
    }

    const QuestSpec* qSpec = data.GetQuestSpec(qid);
    if (!qSpec) return;

    m_dialogueQuestId = qid;
    QuestStatus st = quests.GetQuestStatus(qid);
    if (st == QuestStatus::NotStarted) {
        m_dialogueText = data.FormatText("npc.quest_offer_fmt", {
            qSpec->title, qSpec->dialogueOffer,
            std::to_string(qSpec->rewardGold), std::to_string(qSpec->rewardExp)
        });
        m_dialogueQuestAction = 1;
    } else if (st == QuestStatus::Active) {
        m_dialogueText = data.FormatText("npc.quest_active_fmt", {qSpec->title, qSpec->dialogueProgress});
        m_dialogueQuestAction = 0;
    } else if (st == QuestStatus::ReadyToTurnIn) {
        m_dialogueText = data.FormatText("npc.quest_ready_fmt", {qSpec->title, qSpec->dialogueComplete});
        m_dialogueQuestAction = 2;
    }
}

void UIManager::InteractWithNpc(const NpcSpec& npc) {
    CloseAllPanels();
    const auto& data = GameManager::Get().Data();
    auto& quests = GameManager::Get().Quests();

    // Advance any active non-combat "talk" objectives targeting this NPC
    quests.NotifyNpcTalked(npc.id);

    if (npc.role == "healer") {
        auto& player = GameManager::Get().Entities().GetPlayerMutable();
        player.hp = player.maxHp;
        player.mp = static_cast<float>(player.maxMp);
        player.energy = static_cast<float>(player.maxEnergy);
        PushToast(data.FormatText("toast.healer_blessing", {npc.name}), LIME, 2.4f);
        GameManager::Get().Save().TriggerAutoSave();

        if (!quests.FindRelevantQuestForNpc(npc.id).empty()) {
            OpenQuestDialogueForNpc(npc);
        } else {
            m_dialogueOpen = true;
            m_dialogueNpcName = npc.name;
            m_dialogueText = npc.greeting;
            m_dialogueQuestId.clear();
            m_dialogueQuestAction = 0;
        }
        return;
    }

    if (npc.role == "shop") {
        m_shopOpen = true;
        m_activeShopNpcId = npc.id;
        return;
    }

    if (npc.role == "blacksmith" || npc.role == "innkeeper" || npc.role == "dosa") {
        m_serviceOpen = true;
        m_activeServiceNpcId = npc.id;
        return;
    }

    // Quest NPC dialogue flow
    OpenQuestDialogueForNpc(npc);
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

    // Top-level Exit & Save confirmation modal takes highest input priority
    if (m_exitDialogOpen) {
        if (IsKeyPressed(KEY_ESCAPE)) {
            m_exitDialogOpen = false;
        }
        return;
    }

    // Settings panel input capture (works on BOTH Title screen and Playing screen)
    if (m_settingsOpen) {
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
        if (IsKeyPressed(KEY_ESCAPE) || input.IsActionPressed(InputAction::Settings)) {
            m_settingsOpen = false;
        }
        return;
    }

    if (gm.GetScreen() == GameScreen::Title) {
        UpdateLobbyNameInput(dt);
        return;
    }

    if (gm.GetScreen() != GameScreen::Playing) return;

    if (IsKeyPressed(KEY_ESCAPE)) {
        if (m_dialogueOpen || m_shopOpen || m_serviceOpen || m_inventoryOpen || m_questLogOpen || m_skillBookOpen || m_statsOpen || m_settingsOpen) {
            CloseAllPanels();
        } else {
            OpenExitDialog();
        }
        return;
    }

    if (!m_dialogueOpen && !m_shopOpen && !m_serviceOpen) {
        if (input.IsActionPressed(InputAction::Inventory)) {
            m_inventoryOpen = !m_inventoryOpen;
            if (m_inventoryOpen) { m_questLogOpen = false; m_skillBookOpen = false; m_statsOpen = false; m_settingsOpen = false; }
        }
        if (input.IsActionPressed(InputAction::QuestLog)) {
            m_questLogOpen = !m_questLogOpen;
            if (m_questLogOpen) { m_inventoryOpen = false; m_skillBookOpen = false; m_statsOpen = false; m_settingsOpen = false; }
        }
        if (input.IsActionPressed(InputAction::SkillBook)) {
            m_skillBookOpen = !m_skillBookOpen;
            if (m_skillBookOpen) { m_inventoryOpen = false; m_questLogOpen = false; m_statsOpen = false; m_settingsOpen = false; }
        }
        if (input.IsActionPressed(InputAction::CharacterStats)) {
            m_statsOpen = !m_statsOpen;
            if (m_statsOpen) { m_inventoryOpen = false; m_questLogOpen = false; m_skillBookOpen = false; m_settingsOpen = false; }
        }
        if (input.IsActionPressed(InputAction::Settings)) {
            m_settingsOpen = !m_settingsOpen;
            if (m_settingsOpen) { m_inventoryOpen = false; m_questLogOpen = false; m_skillBookOpen = false; m_statsOpen = false; }
        }
    }

    // Quick keyboard confirm inside dialogue
    if (m_dialogueOpen && (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE))) {
        if (m_dialogueQuestAction == 1) {
            gm.Quests().AcceptQuest(m_dialogueQuestId);
        } else if (m_dialogueQuestAction == 2) {
            gm.Quests().CompleteQuest(m_dialogueQuestId);
        }
        m_dialogueOpen = false;
    }
}

bool UIManager::DrawButton(Rectangle rect, const std::string& label, Color bg, Color hoverBg, bool ignoreExitModal) const {
    bool blocked = m_exitDialogOpen && !ignoreExitModal;
    Vector2 mp = GetMousePosition();
    bool hover = !blocked && CheckCollisionPointRec(mp, rect);
    DrawRectangleRounded(rect, 0.22f, 6, hover ? hoverBg : bg);
    DrawRectangleRoundedLinesEx(rect, 0.22f, 6, 1.5f, Color{200, 185, 145, 220});

    const auto& res = GameManager::Get().Resources();
    res.DrawTextKRFit(label, rect.x + 6.0f, rect.y + (rect.height - 16.0f) * 0.5f,
                      std::max(12.0f, rect.width - 12.0f), 16.0f, WHITE, 10.5f, 1);

    return hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

void UIManager::RenderTitleScreen() {
    auto& gm = GameManager::Get();
    const auto& res = gm.Resources();
    const auto& data = gm.Data();
    const auto& lobby = data.GetUILayout().lobby;
    int sw = gm.GetScreenWidthPx();
    int sh = gm.GetScreenHeightPx();

    DrawRectangleGradientV(0, 0, sw, sh, lobby.bgTopColor, lobby.bgBottomColor);

    auto resolveElemText = [&](const LobbyElementSpec& e) -> std::string {
        if (!e.text.empty()) return e.text;
        if (!e.textKey.empty()) return data.GetText(e.textKey);
        return "";
    };

    bool clickedInsideNameBox = false;
    bool modalOpen = m_settingsOpen || m_exitDialogOpen;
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
            DrawRectangleRounded(r, 0.1f, 8, elem.bgColor);
            DrawRectangleRoundedLinesEx(r, 0.1f, 8, 1.5f, elem.borderColor);
        } else if (elem.type == "text") {
            std::string txt = resolveElemText(elem);
            int alignCode = (elem.align == "center") ? 1 : (elem.align == "right" ? 2 : 0);
            res.DrawTextKRFit(txt, r.x, r.y, r.width, elem.fontSize, elem.color, 11.0f, alignCode);
        } else if (elem.type == "guide_card") {
            DrawRectangleRounded(r, 0.1f, 8, elem.bgColor);
            DrawRectangleRoundedLinesEx(r, 0.1f, 8, 1.5f, elem.borderColor);
            float lineY = r.y + 16.0f;
            float stepY = elem.textKeys.empty() ? 28.0f
                : std::max(22.0f, (r.height - 24.0f) / static_cast<float>(elem.textKeys.size()));
            for (size_t i = 0; i < elem.textKeys.size(); ++i) {
                Color lineCol = elem.color;
                if (i == 3) lineCol = Color{180, 225, 255, 255};
                else if (i >= 4) lineCol = Color{190, 210, 180, 255};
                res.DrawTextKRFit(data.GetText(elem.textKeys[i]), r.x + 18.0f, lineY,
                                  std::max(60.0f, r.width - 36.0f), elem.fontSize, lineCol, 10.5f, 0);
                lineY += stepY;
            }
        } else if (elem.type == "name_input") {
            std::string lbl = resolveElemText(elem);
            float lblW = res.MeasureTextKR(lbl, elem.fontSize);
            Rectangle inputBox{r.x + lblW + 14.0f, r.y + 4.0f, std::max(140.0f, r.width - lblW - 22.0f), r.height - 8.0f};

            DrawRectangleRounded(r, 0.18f, 6, Color{15, 18, 28, 200});
            DrawRectangleRoundedLinesEx(r, 0.18f, 6, 1.2f, Color{120, 110, 88, 180});
            res.DrawTextKR(lbl, r.x + 12.0f, r.y + (r.height - elem.fontSize) * 0.5f, elem.fontSize, GOLD);

            Color boxBorder = m_nameInputFocused ? SKYBLUE : elem.borderColor;
            DrawRectangleRounded(inputBox, 0.18f, 6, elem.bgColor);
            DrawRectangleRoundedLinesEx(inputBox, 0.18f, 6, m_nameInputFocused ? 2.0f : 1.5f, boxBorder);

            float textMaxW = std::max(40.0f, inputBox.width - 20.0f);
            if (m_lobbyPlayerName.empty()) {
                res.DrawTextKRFit(data.GetText("title.name_placeholder"),
                                  inputBox.x + 10.0f, inputBox.y + (inputBox.height - elem.fontSize) * 0.5f,
                                  textMaxW, elem.fontSize, GRAY, 11.0f, 0);
            } else {
                res.DrawTextKRFit(m_lobbyPlayerName,
                                  inputBox.x + 10.0f, inputBox.y + (inputBox.height - elem.fontSize) * 0.5f,
                                  textMaxW, elem.fontSize, elem.color, 11.0f, 0);
            }

            if (m_nameInputFocused && static_cast<int>(m_cursorBlinkTimer * 2.2f) % 2 == 0) {
                float cw = std::min(textMaxW, res.MeasureTextKR(m_lobbyPlayerName, elem.fontSize));
                float cx = inputBox.x + 11.0f + cw;
                DrawLineEx(Vector2{cx, inputBox.y + 7.0f}, Vector2{cx, inputBox.y + inputBox.height - 7.0f}, 2.0f, GOLD);
            }

            if (mousePressed && CheckCollisionPointRec(mp, r)) {
                m_nameInputFocused = true;
                clickedInsideNameBox = true;
            }
        } else if (elem.type == "button") {
            std::string label = resolveElemText(elem);
            bool disabled = (elem.action == "continue_game" && !gm.Save().HasSaveFile(1));
            bool hover = !modalOpen && !disabled && CheckCollisionPointRec(mp, r);
            Color bgCol = disabled ? Color{48, 52, 64, 180} : (hover ? elem.hoverColor : elem.bgColor);
            Color bdCol = disabled ? Color{90, 92, 105, 160} : elem.borderColor;
            Color txtCol = disabled ? Color{140, 145, 160, 200} : elem.color;

            DrawRectangleRounded(r, 0.22f, 6, bgCol);
            DrawRectangleRoundedLinesEx(r, 0.22f, 6, 1.5f, bdCol);
            res.DrawTextKRFit(label, r.x + 6.0f, r.y + (r.height - elem.fontSize) * 0.5f,
                              std::max(20.0f, r.width - 12.0f), elem.fontSize, txtCol, 11.0f, 1);
            if (!disabled && hover && mousePressed) {
                if (elem.action == "start_game") {
                    gm.StartNewGame();
                } else if (elem.action == "continue_game") {
                    gm.ContinueSavedGame(1);
                } else if (elem.action == "open_settings") {
                    m_nameInputFocused = false;
                    m_settingsOpen = true;
                    m_waitingRebind = false;
                }
            }
        }
    }

    if (mousePressed && !clickedInsideNameBox) {
        m_nameInputFocused = false;
    }

    RenderSettingsPanel();
    RenderExitDialog();
    RenderToasts();
}

void UIManager::RenderHUD() const {
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const auto& res = gm.Resources();
    const auto& ent = gm.Entities();
    const auto& player = ent.GetPlayer();
    const auto& eco = gm.Economy();
    const auto& mapMgr = gm.Map();

    // --- Player Status Card ---
    const HudWidgetSpec* statusSpec = data.GetHudWidget("player_status");
    if (!statusSpec || statusSpec->visible) {
        Rectangle card = WidgetRect(statusSpec, Rectangle{14, 14, 295, 176});
        Color bg = statusSpec ? statusSpec->bgColor : Color{14, 16, 24, 215};
        Color border = statusSpec ? statusSpec->borderColor : Color{130, 118, 92, 220};
        Color accent = statusSpec ? statusSpec->accentColor : GOLD;

        DrawRectangleRounded(card, 0.12f, 8, bg);
        DrawRectangleRoundedLinesEx(card, 0.12f, 8, 1.5f, border);

        float innerW = std::max(120.0f, card.width - 24.0f);
        std::string displayName = player.name.empty() ? data.GetPlayerSpec().name : player.name;
        std::string header = "Lv." + std::to_string(player.level) + "  " + displayName;
        res.DrawTextKRFit(header, card.x + 12, card.y + 8, innerW, 17.5f, accent, 12.0f, 0);

        // HP Bar (+ Shield overlay)
        float hpRatio = std::clamp(static_cast<float>(player.hp) / static_cast<float>(std::max(1, player.maxHp)), 0.0f, 1.0f);
        DrawRectangleRounded(Rectangle{card.x + 12, card.y + 32, innerW, 17}, 0.25f, 4, Color{45, 20, 22, 255});
        DrawRectangleRounded(Rectangle{card.x + 12, card.y + 32, innerW * hpRatio, 17}, 0.25f, 4, Color{215, 48, 52, 255});
        if (player.status.shieldHp > 0) {
            float shRatio = std::clamp(static_cast<float>(player.status.shieldHp) / static_cast<float>(std::max(1, player.maxHp)), 0.0f, 1.0f);
            DrawRectangleRounded(Rectangle{card.x + 12, card.y + 32, innerW * shRatio, 17}, 0.25f, 4, Color{85, 215, 255, 155});
        }
        std::string hpLabel = "HP " + std::to_string(player.hp) + " / " + std::to_string(player.maxHp);
        if (player.status.shieldHp > 0) {
            hpLabel += "  (+" + std::to_string(player.status.shieldHp) + ")";
        }
        res.DrawTextKRFit(hpLabel, card.x + 18, card.y + 33, innerW - 12.0f, 13.5f, WHITE, 10.0f, 0);

        // MP Bar (Mana)
        float mpRatio = std::clamp(player.mp / static_cast<float>(std::max(1, player.maxMp)), 0.0f, 1.0f);
        DrawRectangleRounded(Rectangle{card.x + 12, card.y + 53, innerW, 15}, 0.25f, 4, Color{18, 28, 52, 255});
        DrawRectangleRounded(Rectangle{card.x + 12, card.y + 53, innerW * mpRatio, 15}, 0.25f, 4, Color{58, 135, 235, 255});
        res.DrawTextKRFit(data.GetText("hud.mp_label") + " " + std::to_string(static_cast<int>(player.mp)) + " / " + std::to_string(player.maxMp),
                          card.x + 18, card.y + 54, innerW - 12.0f, 12.5f, WHITE, 10.0f, 0);

        // Energy Bar (Stamina / 기력)
        float enRatio = std::clamp(player.energy / static_cast<float>(std::max(1, player.maxEnergy)), 0.0f, 1.0f);
        DrawRectangleRounded(Rectangle{card.x + 12, card.y + 72, innerW, 15}, 0.25f, 4, Color{48, 36, 16, 255});
        DrawRectangleRounded(Rectangle{card.x + 12, card.y + 72, innerW * enRatio, 15}, 0.25f, 4, Color{225, 168, 42, 255});
        res.DrawTextKRFit(data.GetText("hud.energy_label") + " " + std::to_string(static_cast<int>(player.energy)) + " / " + std::to_string(player.maxEnergy),
                          card.x + 18, card.y + 73, innerW - 12.0f, 12.5f, WHITE, 10.0f, 0);

        // EXP Bar
        int needExp = ent.GetExpToNextLevel();
        float expRatio = std::clamp(static_cast<float>(player.exp) / static_cast<float>(std::max(1, needExp)), 0.0f, 1.0f);
        DrawRectangleRounded(Rectangle{card.x + 12, card.y + 92, innerW, 13}, 0.25f, 4, Color{24, 30, 48, 255});
        DrawRectangleRounded(Rectangle{card.x + 12, card.y + 92, innerW * expRatio, 13}, 0.25f, 4, Color{110, 195, 130, 255});
        res.DrawTextKRFit("EXP " + std::to_string(player.exp) + " / " + std::to_string(needExp),
                          card.x + 18, card.y + 92, innerW - 12.0f, 11.5f, WHITE, 9.5f, 0);

        // Stats & Gold
        int effAtk = ent.GetEffectivePlayerAtk();
        std::string statLine = "ATK " + std::to_string(effAtk) + "   DEF " + std::to_string(player.def);
        const Texture2D& coinTex = res.GetTexture(604);
        float goldX = card.x + card.width - 110.0f;
        res.DrawTextKRFit(statLine, card.x + 12, card.y + 114, std::max(60.0f, goldX - (card.x + 18.0f)), 15.0f,
                          player.status.buffTimer > 0.0f ? GOLD : RAYWHITE, 11.0f, 0);

        DrawTexturePro(coinTex, Rectangle{0, 0, (float)coinTex.width, (float)coinTex.height},
                       Rectangle{goldX, card.y + 112, 18, 18}, Vector2{0, 0}, 0.0f, WHITE);
        res.DrawTextKRFit(std::to_string(eco.GetGold()) + " G", goldX + 23.0f, card.y + 113, 82.0f, 16.0f, accent, 11.0f, 0);

        // 8-Direction Live Compass Indicator
        std::string dirLine = data.FormatText("hud.direction_fmt", {data.GetDirectionName(player.dir)});
        res.DrawTextKRFit(dirLine, card.x + 12, card.y + 142, std::max(80.0f, card.width - 66.0f), 14.0f, SKYBLUE, 10.5f, 0);
        Vector2 cc{card.x + card.width - 33.0f, card.y + 150.0f};
        DrawCircleLines(static_cast<int>(cc.x), static_cast<int>(cc.y), 11.0f, Color{120, 160, 210, 180});
        DrawCircle(static_cast<int>(cc.x + player.facingVec.x * 8.0f),
                   static_cast<int>(cc.y + player.facingVec.y * 8.0f), 3.5f, accent);
    }

    // --- Current Map Banner ---
    const HudWidgetSpec* bannerSpec = data.GetHudWidget("map_banner");
    if (!bannerSpec || bannerSpec->visible) {
        if (const MapSpec* ms = mapMgr.GetCurrentMapSpec()) {
            std::string zoneTag = ms->safeZone
                ? data.GetText("hud.zone_safe")
                : (ms->type == "boss" ? data.GetText("hud.zone_boss") : data.GetText("hud.zone_field"));
            std::string mapTitle = ms->name + zoneTag;
            float mw = res.MeasureTextKR(mapTitle, 18.0f);

            Rectangle base = WidgetRect(bannerSpec, Rectangle{510, 14, 260, 32});
            float drawW = std::max(base.width, mw + 36.0f);
            Rectangle banner{base.x + (base.width - drawW) * 0.5f, base.y, drawW, base.height};
            Color bg = bannerSpec ? bannerSpec->bgColor : Color{14, 16, 24, 215};
            Color border = (ms->type == "boss") ? RED : (bannerSpec ? bannerSpec->borderColor : Color{130, 118, 92, 220});

            DrawRectangleRounded(banner, 0.25f, 6, bg);
            DrawRectangleRoundedLinesEx(banner, 0.25f, 6, 1.5f, border);
            res.DrawTextKR(mapTitle, banner.x + (banner.width - mw) * 0.5f, banner.y + (banner.height - 18.0f) * 0.5f,
                           18.0f, ms->type == "boss" ? Color{255, 130, 120, 255} : WHITE);
        }
    }
}

void UIManager::RenderBossBar() const {
    const auto& boss = GameManager::Get().Entities().GetBoss();
    if (!boss.active || !boss.alive) return;
    const auto& data = GameManager::Get().Data();
    const HudWidgetSpec* specWidget = data.GetHudWidget("boss_bar");
    if (specWidget && !specWidget->visible) return;

    const BossSpec* spec = data.GetBossSpec(boss.specId);
    if (!spec) return;

    const auto& res = GameManager::Get().Resources();
    Rectangle box = WidgetRect(specWidget, Rectangle{360, 52, 560, 48});
    Color bg = specWidget ? specWidget->bgColor : Color{18, 10, 12, 225};
    Color border = boss.enraged ? ORANGE : (specWidget ? specWidget->borderColor : RED);
    Color fill = boss.enraged ? Color{240, 95, 25, 255} : (specWidget ? specWidget->accentColor : Color{205, 35, 45, 255});

    DrawRectangleRounded(box, 0.15f, 6, bg);
    DrawRectangleRoundedLinesEx(box, 0.15f, 6, 1.5f, border);

    std::string label = data.FormatText("hud.boss_label_fmt", {spec->name, spec->title}) +
                        (boss.enraged ? data.GetText("hud.boss_enraged_tag") : "");
    res.DrawTextKRFit(label, box.x + 10.0f, box.y + 4.0f, std::max(60.0f, box.width - 20.0f), 16.0f,
                      boss.enraged ? ORANGE : Color{255, 210, 190, 255}, 11.0f, 0);

    float barW = std::max(80.0f, box.width - 20.0f);
    float ratio = std::clamp(static_cast<float>(boss.hp) / static_cast<float>(std::max(1, boss.maxHp)), 0.0f, 1.0f);
    DrawRectangleRounded(Rectangle{box.x + 10.0f, box.y + 26.0f, barW, 16.0f}, 0.2f, 4, Color{45, 15, 18, 255});
    DrawRectangleRounded(Rectangle{box.x + 10.0f, box.y + 26.0f, barW * ratio, 16.0f}, 0.2f, 4, fill);

    std::string hpTxt = std::to_string(boss.hp) + " / " + std::to_string(boss.maxHp);
    float tw = res.MeasureTextKR(hpTxt, 13.0f);
    res.DrawTextKR(hpTxt, box.x + 10.0f + (barW - tw) * 0.5f, box.y + 27.0f, 13.0f, WHITE);
}

void UIManager::RenderQuestTracker() const {
    auto& gm = GameManager::Get();
    const auto& res = gm.Resources();
    const auto& quests = gm.Quests();
    const auto& data = gm.Data();

    const HudWidgetSpec* spec = data.GetHudWidget("quest_tracker");
    if (spec && !spec->visible) return;

    Rectangle box = WidgetRect(spec, Rectangle{1000.0f, 14.0f, 266.0f, 135.0f});
    Color bg = spec ? spec->bgColor : Color{14, 16, 24, 205};
    Color border = spec ? spec->borderColor : Color{130, 118, 92, 200};
    Color accent = spec ? spec->accentColor : GOLD;

    DrawRectangleRounded(box, 0.12f, 8, bg);
    DrawRectangleRoundedLinesEx(box, 0.12f, 8, 1.5f, border);

    float contentW = std::max(80.0f, box.width - 24.0f);
    res.DrawTextKRFit(data.GetText("hud.quest_tracker_title"), box.x + 12, box.y + 8, contentW, 16.0f, accent, 11.0f, 0);

    float y = box.y + 32;
    float maxBottom = box.y + box.height - 6.0f;
    bool shown = false;
    for (const auto& qp : quests.GetAllProgress()) {
        if (qp.status == QuestStatus::Active || qp.status == QuestStatus::ReadyToTurnIn) {
            const QuestSpec* qs = data.GetQuestSpec(qp.questId);
            if (!qs) continue;
            shown = true;
            std::string title = qs->title +
                                (qp.status == QuestStatus::ReadyToTurnIn ? data.GetText("hud.quest_ready_tag") : "");
            res.DrawTextKRFit(title, box.x + 12, y, contentW, 14.5f,
                              qp.status == QuestStatus::ReadyToTurnIn ? LIME : WHITE, 10.5f, 0);
            y += 21.0f;
            for (size_t i = 0; i < qs->objectives.size(); ++i) {
                if (y + 15.0f > maxBottom) break;
                std::string obj = " - " + qs->objectives[i].targetName + ": " +
                                  std::to_string(qp.counts[i]) + " / " + std::to_string(qs->objectives[i].requiredCount);
                res.DrawTextKRFit(obj, box.x + 12, y, contentW, 13.5f, Color{205, 220, 240, 255}, 10.0f, 0);
                y += 19.0f;
            }
            if (qp.status == QuestStatus::ReadyToTurnIn && y + 13.0f <= maxBottom) {
                res.DrawTextKRFit(data.GetText("hud.quest_turnin_hint"), box.x + 12, y, contentW, 12.5f, accent, 10.0f, 0);
            }
            break;
        }
    }

    if (!shown) {
        res.DrawTextKRFit(data.GetText("hud.quest_none"), box.x + 12, y, contentW, 14.0f, LIGHTGRAY, 10.5f, 0);
        res.DrawTextKRWrapped(data.GetText("hud.quest_none_hint"),
                              Rectangle{box.x + 12, y + 22.0f, contentW, std::max(24.0f, maxBottom - (y + 22.0f))},
                              12.5f, SKYBLUE, 1.28f);
    }
}

void UIManager::RenderMinimap() const {
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const HudWidgetSpec* spec = data.GetHudWidget("minimap");
    if (spec && !spec->visible) return;

    const auto& mapMgr = gm.Map();
    const auto& ent = gm.Entities();
    int mw = mapMgr.GetWidth();
    int mh = mapMgr.GetHeight();
    if (mw <= 0 || mh <= 0) return;

    Rectangle box = WidgetRect(spec, Rectangle{1100.0f, 158.0f, 166.0f, 126.0f});
    Color bg = spec ? spec->bgColor : Color{10, 12, 18, 210};
    Color border = spec ? spec->borderColor : Color{130, 118, 92, 200};

    float maxCellW = (box.width - 10.0f) / static_cast<float>(mw);
    float maxCellH = (box.height - 10.0f) / static_cast<float>(mh);
    float preferred = spec ? spec->cellSize : 5.0f;
    float cell = std::max(2.0f, std::min({preferred, maxCellW, maxCellH}));
    float w = mw * cell;
    float h = mh * cell;
    float ox = box.x + (box.width - w) * 0.5f;
    float oy = box.y + (box.height - h) * 0.5f;

    DrawRectangleRounded(box, 0.1f, 6, bg);
    DrawRectangleRoundedLinesEx(box, 0.1f, 6, 1.2f, border);

    for (int ty = 0; ty < mh; ++ty) {
        for (int tx = 0; tx < mw; ++tx) {
            int tid = mapMgr.GetTileAt(tx, ty);
            Color c{55, 110, 55, 255};
            if (tid == 1) c = Color{150, 120, 75, 255};
            else if (tid == 2) c = Color{150, 145, 135, 255};
            else if (tid == 3) c = Color{75, 80, 95, 255};
            else if (tid == 4) c = Color{155, 35, 40, 255};
            else if (tid == 5) c = Color{135, 90, 50, 255};
            else if (tid == 6 || tid == 7 || tid == 8 || tid == 9) c = Color{35, 38, 46, 255};
            else if (tid == 10) c = Color{45, 120, 175, 255};
            else if (tid == 11) c = Color{215, 75, 25, 255};
            else if (tid == 12) c = Color{110, 185, 82, 255};
            else if (tid == 13) c = Color{80, 195, 235, 255};
            else if (tid == 14) c = Color{70, 200, 255, 255};
            else if (tid == 15) c = Color{255, 50, 55, 255};
            DrawRectangle(static_cast<int>(ox + tx * cell), static_cast<int>(oy + ty * cell),
                          static_cast<int>(std::ceil(cell)), static_cast<int>(std::ceil(cell)), c);
        }
    }

    float ts = static_cast<float>(mapMgr.GetTileSize());
    for (const auto& npc : ent.GetNpcs()) {
        DrawCircle(static_cast<int>(ox + (npc.pos.x / ts) * cell),
                   static_cast<int>(oy + (npc.pos.y / ts) * cell), 2.5f, YELLOW);
    }
    for (const auto& m : ent.GetMonsters()) {
        if (!m.alive) continue;
        DrawCircle(static_cast<int>(ox + (m.pos.x / ts) * cell),
                   static_cast<int>(oy + (m.pos.y / ts) * cell), 2.2f, RED);
    }
    if (ent.GetBoss().active && ent.GetBoss().alive) {
        DrawCircle(static_cast<int>(ox + (ent.GetBoss().pos.x / ts) * cell),
                   static_cast<int>(oy + (ent.GetBoss().pos.y / ts) * cell), 4.0f, MAGENTA);
    }
    const auto& p = ent.GetPlayer();
    DrawCircle(static_cast<int>(ox + (p.pos.x / ts) * cell),
               static_cast<int>(oy + (p.pos.y / ts) * cell), 3.0f, WHITE);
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
    const auto& eco = gm.Economy();
    auto& skills = gm.Skills();

    Rectangle bar = WidgetRect(spec, Rectangle{70.0f, 648.0f, 1140.0f, 60.0f});
    Color bg = spec ? spec->bgColor : Color{14, 16, 24, 220};
    Color border = spec ? spec->borderColor : Color{130, 118, 92, 220};
    Color accent = spec ? spec->accentColor : GOLD;

    DrawRectangleRounded(bar, 0.16f, 8, bg);
    DrawRectangleRoundedLinesEx(bar, 0.16f, 8, 1.5f, border);

    struct SlotInfo {
        std::string key;
        std::string name;
        std::string subText;
        Color subColor = SKYBLUE;
        float cd = 0.0f;
        float maxCd = 1.0f;
        int count = -1;
        bool affordable = true;
        int clickAction = 0; // 0=none, 1=inv, 2=quest, 3=save, 4=settings, 5=skillbook, 100+i=cast skill slot i
    };

    auto kName = [&](InputAction act) { return InputManager::GetKeyDisplayName(input.GetPrimaryKey(act)); };
    std::vector<SlotInfo> slots;

    // 1. Dynamic Equipped Skill Slots (default 3 .. expandable up to 10, default keys 1..0)
    int slotCount = skills.GetUnlockedSlotCount();
    for (int i = 0; i < slotCount; ++i) {
        SlotInfo s;
        s.key = kName(SkillSlotToInputAction(i));
        const std::string& sid = skills.GetEquippedSkillId(i);
        const SkillSpec* sk = sid.empty() ? nullptr : data.GetSkillSpec(sid);
        if (sk) {
            s.name = sk->name;
            s.cd = skills.GetSlotCooldown(i);
            s.maxCd = sk->cooldown;
            s.affordable = skills.CanPayCost(*sk);
            s.subText = skills.FormatSkillCostText(*sk);
            if (sk->costType == SkillCostType::Mp) s.subColor = Color{110, 195, 255, 255};
            else if (sk->costType == SkillCostType::Energy) s.subColor = GOLD;
            else if (sk->costType == SkillCostType::Hp) s.subColor = Color{255, 115, 115, 255};
            else s.subColor = LIGHTGRAY;
            s.clickAction = 100 + i;
        } else {
            s.name = data.GetText("action.empty_slot");
            s.subColor = GRAY;
            s.clickAction = 5; // Clicking an empty slot opens Skill Book to equip
        }
        slots.push_back(std::move(s));
    }

    // 2. Combat & Utility Quick Slots
    std::string statSub = (player.statPoints > 0) ? ("+" + std::to_string(player.statPoints)) : "";
    slots.push_back({kName(InputAction::Dash),           data.GetText("action.name_dash"),      "", WHITE, player.dashCooldownTimer, pSpec.dashCooldown, -1, true, 0});
    slots.push_back({kName(InputAction::Potion1),        data.GetText("action.name_potion1"),   "", WHITE, 0.0f, 1.0f, eco.GetItemCount("potion_hp"), true, 0});
    slots.push_back({kName(InputAction::Potion2),        data.GetText("action.name_potion2"),   "", WHITE, 0.0f, 1.0f, eco.GetItemCount("potion_hi"), true, 0});
    slots.push_back({kName(InputAction::CharacterStats), data.GetText("action.name_stats"),     statSub, LIME, 0.0f, 1.0f, -1, true, 6});
    slots.push_back({kName(InputAction::SkillBook),      data.GetText("action.name_skillbook"), "", WHITE, 0.0f, 1.0f, -1, true, 5});
    slots.push_back({kName(InputAction::Inventory),      data.GetText("action.name_inv"),       "", WHITE, 0.0f, 1.0f, -1, true, 1});
    slots.push_back({kName(InputAction::QuestLog),       data.GetText("action.name_quest"),     "", WHITE, 0.0f, 1.0f, -1, true, 2});
    slots.push_back({kName(InputAction::QuickSave),      data.GetText("action.name_save"),      "", WHITE, 0.0f, 1.0f, -1, true, 3});
    slots.push_back({kName(InputAction::Settings),       data.GetText("action.name_settings"),  "", WHITE, 0.0f, 1.0f, -1, true, 4});

    float gap = 4.0f;
    float padX = 8.0f;
    float slotW = std::max(46.0f, (bar.width - padX * 2.0f - gap * static_cast<float>(slots.size() - 1)) / static_cast<float>(slots.size()));
    float slotH = std::max(36.0f, bar.height - 10.0f);
    float sx = bar.x + padX;
    Vector2 mp = GetMousePosition();

    for (const auto& s : slots) {
        Rectangle r{sx, bar.y + 5.0f, slotW, slotH};
        bool isSkillSlot = (s.clickAction >= 100);
        bool hover = s.clickAction > 0 && !IsBlockingGameplayInput() && CheckCollisionPointRec(mp, r);
        Color slotBg = isSkillSlot
            ? (s.affordable ? Color{28, 36, 56, 255} : Color{38, 24, 30, 255})
            : Color{28, 32, 46, 255};
        if (hover) slotBg = Color{48, 60, 88, 255};

        DrawRectangleRounded(r, 0.18f, 4, slotBg);
        if (s.cd > 0.0f && s.maxCd > 0.0f) {
            float ratio = std::clamp(s.cd / s.maxCd, 0.0f, 1.0f);
            DrawRectangle(static_cast<int>(r.x), static_cast<int>(r.y + r.height * (1.0f - ratio)),
                          static_cast<int>(r.width), static_cast<int>(r.height * ratio), Color{0, 0, 0, 160});
        }
        Color bd = isSkillSlot ? Color{130, 175, 225, 210} : Color{110, 105, 90, 200};
        DrawRectangleRoundedLinesEx(r, 0.18f, 4, 1.0f, bd);

        res.DrawTextKRFit(s.key, r.x + 4, r.y + 2, std::max(16.0f, slotW - 26.0f), 10.5f, accent, 8.5f, 0);
        float nameFont = (slotW < 64.0f) ? 10.0f : 11.5f;
        res.DrawTextKRFit(s.name, r.x + 4, r.y + 16.0f, std::max(16.0f, slotW - 8.0f), nameFont,
                          s.affordable ? WHITE : Color{180, 130, 130, 255}, 8.5f, 0);

        if (!s.subText.empty()) {
            res.DrawTextKRFit(s.subText, r.x + 4, r.y + slotH - 14.0f, std::max(16.0f, slotW - 8.0f), 9.5f,
                              s.affordable ? s.subColor : RED, 8.0f, 0);
        }

        if (s.count >= 0) {
            std::string cnt = "x" + std::to_string(s.count);
            res.DrawTextKR(cnt, r.x + slotW - 22.0f, r.y + slotH - 15.0f, 11.0f, s.count > 0 ? LIME : GRAY);
        } else if (s.cd > 0.0f) {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "%.1f", s.cd);
            res.DrawTextKR(buf, r.x + slotW - 24.0f, r.y + 2, 10.5f, ORANGE);
        }

        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            if (s.clickAction == 1) { CloseAllPanels(); m_inventoryOpen = true; }
            else if (s.clickAction == 2) { CloseAllPanels(); m_questLogOpen = true; }
            else if (s.clickAction == 3) { gm.Save().SaveGame(1, false); }
            else if (s.clickAction == 4) { CloseAllPanels(); m_settingsOpen = true; }
            else if (s.clickAction == 5) { CloseAllPanels(); m_skillBookOpen = true; }
            else if (s.clickAction == 6) { CloseAllPanels(); m_statsOpen = true; }
            else if (s.clickAction >= 100) { skills.TryCastSlot(s.clickAction - 100); }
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
        DrawRectangleRounded(r, 0.25f, 6, bg);
        Color c = t.color;
        c.a = a;
        res.DrawTextKRFit(t.text, r.x + 12.0f, r.y + (r.height - 16.0f) * 0.5f,
                          std::max(40.0f, r.width - 24.0f), 16.0f, c, 11.5f, 1);
        y += r.height + 6.0f;
    }
}

void UIManager::RenderDialoguePanel() {
    if (!m_dialogueOpen) return;
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const auto& res = gm.Resources();
    const HudWidgetSpec* spec = data.GetHudWidget("dialogue_panel");

    Rectangle box = WidgetRect(spec, Rectangle{290.0f, 480.0f, 700.0f, 165.0f});
    Color bg = spec ? spec->bgColor : Color{14, 16, 26, 240};
    Color border = spec ? spec->borderColor : GOLD;
    Color accent = spec ? spec->accentColor : GOLD;

    DrawRectangleRounded(box, 0.1f, 8, bg);
    DrawRectangleRoundedLinesEx(box, 0.1f, 8, 2.0f, border);

    res.DrawTextKRFit(m_dialogueNpcName, box.x + 22, box.y + 12, std::max(80.0f, box.width - 44.0f), 20.0f, accent, 13.0f, 0);
    res.DrawTextKRWrapped(m_dialogueText,
                          Rectangle{box.x + 22, box.y + 42, std::max(80.0f, box.width - 44.0f), std::max(40.0f, box.height - 96.0f)},
                          15.5f, RAYWHITE, 1.32f);

    if (m_dialogueQuestAction == 1) {
        if (DrawButton(Rectangle{box.x + box.width - 255, box.y + box.height - 46, 115, 34},
                       data.GetText("ui.btn_accept_quest"), Color{45, 115, 60, 255}, Color{60, 150, 80, 255})) {
            gm.Quests().AcceptQuest(m_dialogueQuestId);
            m_dialogueOpen = false;
        }
    } else if (m_dialogueQuestAction == 2) {
        if (DrawButton(Rectangle{box.x + box.width - 255, box.y + box.height - 46, 115, 34},
                       data.GetText("ui.btn_claim_reward"), Color{165, 120, 30, 255}, Color{205, 155, 45, 255})) {
            gm.Quests().CompleteQuest(m_dialogueQuestId);
            m_dialogueOpen = false;
        }
    }

    if (DrawButton(Rectangle{box.x + box.width - 130, box.y + box.height - 46, 110, 34},
                   data.GetText("ui.btn_close"), Color{65, 65, 78, 255}, Color{95, 95, 112, 255})) {
        m_dialogueOpen = false;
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
    Rectangle panel = WidgetRect(spec, Rectangle{310.0f, 110.0f, 660.0f, 500.0f});
    Color bg = spec ? spec->bgColor : Color{14, 16, 26, 244};
    Color border = spec ? spec->borderColor : GOLD;
    Color accent = spec ? spec->accentColor : GOLD;

    DrawRectangleRounded(panel, 0.08f, 8, bg);
    DrawRectangleRoundedLinesEx(panel, 0.08f, 8, 2.0f, border);

    res.DrawTextKRFit(data.FormatText("ui.shop_header_fmt", {npc->name, std::to_string(eco.GetGold())}),
                      panel.x + 22, panel.y + 16, std::max(100.0f, panel.width - 44.0f), 20.0f, accent, 13.0f, 0);
    res.DrawTextKRFit(npc->greeting, panel.x + 22, panel.y + 44, std::max(100.0f, panel.width - 44.0f), 14.0f, LIGHTGRAY, 10.5f, 0);

    float y = panel.y + 74.0f;
    for (const auto& itemId : npc->shopItems) {
        const ItemSpec* item = data.GetItemSpec(itemId);
        if (!item) continue;

        Rectangle row{panel.x + 20, y, panel.width - 40, 44};
        DrawRectangleRounded(row, 0.15f, 4, Color{25, 28, 42, 255});

        const Texture2D& icon = res.GetTexture(item->artId);
        DrawTexturePro(icon, Rectangle{0, 0, (float)icon.width, (float)icon.height},
                       Rectangle{row.x + 8, row.y + 6, 32, 32}, Vector2{0, 0}, 0.0f, WHITE);

        float textMaxW = std::max(80.0f, row.width - 172.0f);
        res.DrawTextKRFit(item->name, row.x + 48, row.y + 4, textMaxW, 16.0f, WHITE, 11.5f, 0);
        res.DrawTextKRFit(item->description, row.x + 48, row.y + 24, textMaxW, 13.0f, Color{185, 195, 215, 255}, 10.0f, 0);

        bool ownedGear = (item->type == ItemType::Weapon || item->type == ItemType::Armor) && eco.GetItemCount(itemId) > 0;
        std::string btnLabel = ownedGear
            ? data.GetText("ui.shop_owned")
            : data.FormatText("ui.shop_buy_fmt", {std::to_string(item->price)});
        Color btnBg = ownedGear ? Color{60, 65, 75, 255}
                                : (eco.GetGold() >= item->price ? Color{45, 115, 65, 255} : Color{110, 45, 45, 255});
        if (DrawButton(Rectangle{row.x + row.width - 115, row.y + 6, 105, 32}, btnLabel, btnBg, Color{70, 145, 90, 255})) {
            if (!ownedGear) {
                eco.BuyItem(itemId);
            }
        }
        y += 49.0f;
        if (y > panel.y + panel.height - 62.0f) break;
    }

    if (DrawButton(Rectangle{panel.x + panel.width - 130, panel.y + panel.height - 44, 110, 32},
                   data.GetText("ui.btn_close"), Color{65, 65, 78, 255}, Color{95, 95, 112, 255})) {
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
    Rectangle panel = WidgetRect(spec, Rectangle{310.0f, 120.0f, 660.0f, 460.0f});
    panel.height = std::min(panel.height, 440.0f);
    Color bg = spec ? spec->bgColor : Color{14, 16, 26, 246};
    Color border = spec ? spec->borderColor : GOLD;
    Color accent = spec ? spec->accentColor : GOLD;

    DrawRectangleRounded(panel, 0.08f, 8, bg);
    DrawRectangleRoundedLinesEx(panel, 0.08f, 8, 2.0f, border);

    std::string roleTitleKey = "npc.service_title_blacksmith";
    if (npc->role == "innkeeper") roleTitleKey = "npc.service_title_innkeeper";
    else if (npc->role == "dosa") roleTitleKey = "npc.service_title_dosa";

    res.DrawTextKRFit(data.FormatText(roleTitleKey, {npc->name, std::to_string(eco.GetGold())}),
                      panel.x + 22, panel.y + 16, std::max(100.0f, panel.width - 44.0f), 20.0f, accent, 13.0f, 0);
    res.DrawTextKRFit(npc->greeting, panel.x + 22, panel.y + 46, std::max(100.0f, panel.width - 44.0f), 14.0f, LIGHTGRAY, 10.5f, 0);

    float y = panel.y + 82.0f;
    auto drawServiceCard = [&](const std::string& title, const std::string& desc,
                               const std::string& btnText, bool enabled, Color btnBg, Color btnHv) -> bool {
        Rectangle card{panel.x + 20, y, panel.width - 40, 72};
        DrawRectangleRounded(card, 0.14f, 4, Color{25, 28, 42, 255});
        DrawRectangleRoundedLinesEx(card, 0.14f, 4, 1.0f, Color{95, 102, 126, 200});
        float textMaxW = std::max(80.0f, card.width - 172.0f);
        res.DrawTextKRFit(title, card.x + 14, card.y + 10, textMaxW, 16.5f, WHITE, 11.5f, 0);
        res.DrawTextKRWrapped(desc, Rectangle{card.x + 14, card.y + 34, textMaxW, 34.0f}, 12.5f, Color{190, 202, 222, 255}, 1.24f);
        Rectangle btnR{card.x + card.width - 148, card.y + 18, 134, 36};
        bool clicked = false;
        if (enabled) {
            clicked = DrawButton(btnR, btnText, btnBg, btnHv);
        } else {
            DrawRectangleRounded(btnR, 0.2f, 4, Color{52, 56, 68, 210});
            res.DrawTextKRFit(btnText, btnR.x + 6.0f, btnR.y + 10.0f, btnR.width - 12.0f, 14.5f, GRAY, 10.0f, 1);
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
                !wMax, Color{150, 82, 34, 255}, Color{192, 108, 46, 255})) {
            eco.EnhanceWeapon();
        }
        if (drawServiceCard(
                data.FormatText("npc.bs_armor_title", {std::to_string(aLv), std::to_string(EconomyManager::kMaxEnhanceLevel)}),
                data.FormatText("npc.bs_armor_desc", {std::to_string(aLv * 2), std::to_string(aLv * 15)}),
                aMax ? data.GetText("npc.bs_btn_max") : data.FormatText("npc.bs_btn_enhance_fmt", {std::to_string(aCost)}),
                !aMax, Color{48, 102, 148, 255}, Color{68, 134, 192, 255})) {
            eco.EnhanceArmor();
        }
        if (!npc->shopItems.empty()) {
            if (drawServiceCard(
                    data.GetText("npc.bs_shop_title"),
                    data.GetText("npc.bs_shop_desc"),
                    data.GetText("npc.bs_btn_shop"),
                    true, Color{48, 118, 68, 255}, Color{68, 152, 92, 255})) {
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
                true, Color{48, 118, 68, 255}, Color{68, 152, 92, 255})) {
            ent.ApplyInnkeeperMeal(1);
        }
        if (drawServiceCard(
                data.GetText("npc.inn_meal2_title"),
                data.GetText("npc.inn_meal2_desc"),
                data.FormatText("npc.service_cost_fmt", {"70"}),
                true, Color{158, 108, 32, 255}, Color{198, 138, 46, 255})) {
            ent.ApplyInnkeeperMeal(2);
        }
    } else if (npc->role == "dosa") {
        int invested = ent.GetInvestedStatPoints();
        if (drawServiceCard(
                data.FormatText("npc.dosa_reset_title", {std::to_string(invested)}),
                data.GetText("npc.dosa_reset_desc"),
                data.FormatText("npc.service_cost_fmt", {"100"}),
                invested > 0, Color{140, 62, 54, 255}, Color{178, 82, 72, 255})) {
            ent.ResetAllocatedStats(100);
        }
        if (drawServiceCard(
                data.GetText("npc.dosa_blessing_title"),
                data.GetText("npc.dosa_blessing_desc"),
                data.FormatText("npc.service_cost_fmt", {"50"}),
                true, Color{46, 98, 152, 255}, Color{68, 134, 198, 255})) {
            ent.ApplyDosaBlessing(50);
        }
    }

    // Optional Quest switch button if this specialized NPC also gives quests
    std::string qid = quests.FindRelevantQuestForNpc(npc->id);
    if (!qid.empty()) {
        QuestStatus qst = quests.GetQuestStatus(qid);
        std::string qBtnKey = "npc.service_btn_quest_active";
        Color qBg{55, 88, 132, 255};
        Color qHv{76, 118, 175, 255};
        if (qst == QuestStatus::ReadyToTurnIn) {
            qBtnKey = "npc.service_btn_quest_ready";
            qBg = Color{168, 120, 30, 255};
            qHv = Color{208, 154, 46, 255};
        } else if (qst == QuestStatus::NotStarted) {
            qBtnKey = "npc.service_btn_quest_offer";
            qBg = Color{44, 118, 66, 255};
            qHv = Color{62, 152, 88, 255};
        }
        if (DrawButton(Rectangle{panel.x + 20, panel.y + panel.height - 46, 210, 34},
                       data.GetText(qBtnKey), qBg, qHv)) {
            OpenQuestDialogueForNpc(*npc);
            return;
        }
    }

    if (DrawButton(Rectangle{panel.x + panel.width - 130, panel.y + panel.height - 46, 110, 34},
                   data.GetText("ui.btn_close"), Color{65, 65, 78, 255}, Color{95, 95, 112, 255})) {
        m_serviceOpen = false;
    }
}

void UIManager::RenderInventoryPanel() {
    if (!m_inventoryOpen) return;
    auto& gm = GameManager::Get();
    const auto& res = gm.Resources();
    const auto& data = gm.Data();
    auto& eco = gm.Economy();

    const HudWidgetSpec* spec = data.GetHudWidget("inventory_panel");
    Rectangle panel = WidgetRect(spec, Rectangle{340.0f, 130.0f, 600.0f, 460.0f});
    Color bg = spec ? spec->bgColor : Color{14, 16, 26, 244};
    Color border = spec ? spec->borderColor : SKYBLUE;
    Color accent = spec ? spec->accentColor : SKYBLUE;

    DrawRectangleRounded(panel, 0.08f, 8, bg);
    DrawRectangleRoundedLinesEx(panel, 0.08f, 8, 2.0f, border);

    res.DrawTextKR(data.GetText("ui.inv_title"), panel.x + 22, panel.y + 16, 20.0f, accent);

    std::string eqW = eco.GetEquippedWeaponId().empty() ? data.GetText("ui.inv_none")
                      : data.GetItemSpec(eco.GetEquippedWeaponId())->name;
    if (eco.GetWeaponEnhanceLevel() > 0) eqW += " (+" + std::to_string(eco.GetWeaponEnhanceLevel()) + ")";
    std::string eqA = eco.GetEquippedArmorId().empty() ? data.GetText("ui.inv_none")
                      : data.GetItemSpec(eco.GetEquippedArmorId())->name;
    if (eco.GetArmorEnhanceLevel() > 0) eqA += " (+" + std::to_string(eco.GetArmorEnhanceLevel()) + ")";
    res.DrawTextKRFit(data.FormatText("ui.inv_equip_status_fmt", {eqW, eqA}),
                      panel.x + 22, panel.y + 46, std::max(100.0f, panel.width - 44.0f), 15.0f, GOLD, 11.0f, 0);

    float y = panel.y + 78.0f;
    auto invCopy = eco.GetInventory();
    if (invCopy.empty()) {
        res.DrawTextKR(data.GetText("ui.inv_empty"), panel.x + 24, y, 16.0f, LIGHTGRAY);
    } else {
        for (const auto& slot : invCopy) {
            const ItemSpec* item = data.GetItemSpec(slot.itemId);
            if (!item) continue;
            Rectangle row{panel.x + 20, y, panel.width - 40, 44};
            DrawRectangleRounded(row, 0.15f, 4, Color{25, 28, 42, 255});

            const Texture2D& icon = res.GetTexture(item->artId);
            DrawTexturePro(icon, Rectangle{0, 0, (float)icon.width, (float)icon.height},
                           Rectangle{row.x + 8, row.y + 6, 32, 32}, Vector2{0, 0}, 0.0f, WHITE);

            bool equipped = (slot.itemId == eco.GetEquippedWeaponId() || slot.itemId == eco.GetEquippedArmorId());
            std::string title = item->name + " x" + std::to_string(slot.count) +
                                (equipped ? data.GetText("ui.inv_equipped_tag") : "");
            float textMaxW = std::max(80.0f, row.width - 152.0f);
            res.DrawTextKRFit(title, row.x + 48, row.y + 4, textMaxW, 16.0f, equipped ? GOLD : WHITE, 11.5f, 0);
            res.DrawTextKRFit(item->description, row.x + 48, row.y + 24, textMaxW, 13.0f, Color{185, 195, 215, 255}, 10.0f, 0);

            if (item->type != ItemType::Quest && !equipped) {
                const std::string& act = (item->type == ItemType::Consumable)
                    ? data.GetText("ui.inv_use") : data.GetText("ui.inv_equip");
                if (DrawButton(Rectangle{row.x + row.width - 95, row.y + 6, 85, 32}, act,
                               Color{50, 95, 145, 255}, Color{70, 125, 185, 255})) {
                    eco.UseOrEquipItem(slot.itemId);
                }
            }
            y += 49.0f;
            if (y > panel.y + panel.height - 65.0f) break;
        }
    }

    if (DrawButton(Rectangle{panel.x + panel.width - 130, panel.y + panel.height - 44, 110, 32},
                   data.GetText("ui.btn_close"), Color{65, 65, 78, 255}, Color{95, 95, 112, 255})) {
        m_inventoryOpen = false;
    }
}

void UIManager::RenderQuestLogPanel() {
    if (!m_questLogOpen) return;
    auto& gm = GameManager::Get();
    const auto& res = gm.Resources();
    const auto& data = gm.Data();
    const auto& quests = gm.Quests();

    const HudWidgetSpec* spec = data.GetHudWidget("quest_log_panel");
    Rectangle panel = WidgetRect(spec, Rectangle{330.0f, 140.0f, 620.0f, 440.0f});
    Color bg = spec ? spec->bgColor : Color{14, 16, 26, 244};
    Color border = spec ? spec->borderColor : GOLD;
    Color accent = spec ? spec->accentColor : GOLD;

    DrawRectangleRounded(panel, 0.08f, 8, bg);
    DrawRectangleRoundedLinesEx(panel, 0.08f, 8, 2.0f, border);

    res.DrawTextKR(data.GetText("ui.quest_log_title"), panel.x + 22, panel.y + 16, 20.0f, accent);

    const auto& allProgress = quests.GetAllProgress();
    const int kPerPage = 3;
    int maxScroll = std::max(0, static_cast<int>(allProgress.size()) - kPerPage);
    float wheel = GetMouseWheelMove();
    if (!m_exitDialogOpen && wheel != 0.0f) {
        m_questLogScroll -= (wheel > 0.0f) ? 1 : -1;
    }
    m_questLogScroll = std::clamp(m_questLogScroll, 0, maxScroll);

    float y = panel.y + 56.0f;
    for (int idx = m_questLogScroll; idx < static_cast<int>(allProgress.size()) && idx < m_questLogScroll + kPerPage; ++idx) {
        const auto& qp = allProgress[static_cast<size_t>(idx)];
        const QuestSpec* qs = data.GetQuestSpec(qp.questId);
        if (!qs) continue;

        Rectangle card{panel.x + 20, y, panel.width - 40, 86};
        DrawRectangleRounded(card, 0.12f, 4, Color{25, 28, 42, 255});

        std::string stKey = "ui.quest_st_not_started";
        Color stColor = GRAY;
        if (qp.status == QuestStatus::Active) { stKey = "ui.quest_st_active"; stColor = SKYBLUE; }
        else if (qp.status == QuestStatus::ReadyToTurnIn) { stKey = "ui.quest_st_ready"; stColor = LIME; }
        else if (qp.status == QuestStatus::Completed) { stKey = "ui.quest_st_completed"; stColor = GOLD; }

        float cardTextW = std::max(100.0f, card.width - 28.0f);
        res.DrawTextKRFit(qs->title + "  " + data.GetText(stKey), card.x + 14, card.y + 6, cardTextW, 16.0f, stColor, 11.5f, 0);
        res.DrawTextKRFit(qs->description, card.x + 14, card.y + 26, cardTextW, 12.5f, Color{200, 205, 215, 255}, 10.0f, 0);

        std::string objLine = data.GetText("ui.quest_progress_prefix");
        for (size_t i = 0; i < qs->objectives.size(); ++i) {
            if (i > 0) objLine += "  |  ";
            objLine += qs->objectives[i].targetName + " " +
                       std::to_string(qp.counts[i]) + "/" + std::to_string(qs->objectives[i].requiredCount);
        }
        res.DrawTextKRFit(objLine, card.x + 14, card.y + 46, cardTextW, 13.0f, WHITE, 10.0f, 0);
        std::string rewardLine = data.FormatText("ui.quest_reward_fmt", {
            std::to_string(qs->rewardGold), std::to_string(qs->rewardExp)
        });
        if (qs->rewardStatPoints > 0 || !qs->rewardBonusStats.empty()) {
            rewardLine += "   |   " + data.FormatText("ui.quest_stat_reward_fmt", {
                std::to_string(qs->rewardStatPoints),
                gm.Entities().FormatBonusStatsSummary(qs->rewardBonusStats)
            });
        }
        res.DrawTextKRFit(rewardLine, card.x + 14, card.y + 64, cardTextW, 12.0f, accent, 9.5f, 0);
        y += 94.0f;
    }

    if (maxScroll > 0) {
        std::string pageInfo = std::to_string(m_questLogScroll + 1) + "-" +
                               std::to_string(std::min(static_cast<int>(allProgress.size()), m_questLogScroll + kPerPage)) +
                               " / " + std::to_string(allProgress.size());
        res.DrawTextKR(pageInfo, panel.x + 178, panel.y + panel.height - 36, 14.0f, LIGHTGRAY);
        if (DrawButton(Rectangle{panel.x + 20, panel.y + panel.height - 44, 70, 32},
                       "▲", Color{48, 56, 76, 255}, Color{68, 82, 112, 255})) {
            m_questLogScroll = std::max(0, m_questLogScroll - 1);
        }
        if (DrawButton(Rectangle{panel.x + 98, panel.y + panel.height - 44, 70, 32},
                       "▼", Color{48, 56, 76, 255}, Color{68, 82, 112, 255})) {
            m_questLogScroll = std::min(maxScroll, m_questLogScroll + 1);
        }
    }

    if (DrawButton(Rectangle{panel.x + panel.width - 130, panel.y + panel.height - 44, 110, 32},
                   data.GetText("ui.btn_close"), Color{65, 65, 78, 255}, Color{95, 95, 112, 255})) {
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
    auto& skills = gm.Skills();
    const auto& player = gm.Entities().GetPlayer();

    const HudWidgetSpec* spec = data.GetHudWidget("skill_panel");
    Rectangle panel = WidgetRect(spec, Rectangle{210.0f, 72.0f, 860.0f, 576.0f});
    Color bg = spec ? spec->bgColor : Color{14, 16, 26, 246};
    Color border = spec ? spec->borderColor : SKYBLUE;
    Color accent = spec ? spec->accentColor : GOLD;

    DrawRectangleRounded(panel, 0.05f, 8, bg);
    DrawRectangleRoundedLinesEx(panel, 0.05f, 8, 2.0f, border);

    res.DrawTextKR(data.GetText("skill.panel_title"), panel.x + 22, panel.y + 14, 21.0f, accent);

    int unlockedSlots = skills.GetUnlockedSlotCount();
    int maxSlots = skills.GetMaxSlotCount();
    m_selectedSkillSlot = std::clamp(m_selectedSkillSlot, 0, std::max(0, unlockedSlots - 1));

    res.DrawTextKR(data.FormatText("skill.slots_header_fmt", {std::to_string(unlockedSlots), std::to_string(maxSlots)}),
                   panel.x + 22, panel.y + 42, 13.5f, LIGHTGRAY);

    // Slot Expand button (+1 up to max 10)
    Rectangle expandBtn{panel.x + panel.width - 205.0f, panel.y + 14.0f, 185.0f, 32.0f};
    if (unlockedSlots < maxSlots) {
        std::string expLabel = data.FormatText("skill.expand_btn_fmt", {std::to_string(skills.GetSlotExpandGoldCost())});
        if (DrawButton(expandBtn, expLabel, Color{48, 112, 68, 255}, Color{65, 148, 90, 255})) {
            skills.ExpandEquipSlot(true, true);
        }
    } else {
        DrawRectangleRounded(expandBtn, 0.22f, 6, Color{46, 50, 62, 200});
        float tw = res.MeasureTextKR(data.GetText("skill.expand_max"), 14.0f);
        res.DrawTextKR(data.GetText("skill.expand_max"), expandBtn.x + (expandBtn.width - tw) * 0.5f, expandBtn.y + 8.0f, 14.0f, GOLD);
    }

    // --- Top Section: Equipped Slots (up to 5 per row, max 2 rows = 10 slots) ---
    const int slotsPerRow = 5;
    const float slotGap = 8.0f;
    const float slotW = (panel.width - 44.0f - slotGap * (slotsPerRow - 1)) / static_cast<float>(slotsPerRow);
    const float slotH = 54.0f;
    const float slotsStartY = panel.y + 66.0f;
    Vector2 mp = GetMousePosition();
    bool mouseClick = !m_exitDialogOpen && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);

    for (int i = 0; i < unlockedSlots; ++i) {
        int col = i % slotsPerRow;
        int row = i / slotsPerRow;
        Rectangle sr{panel.x + 22.0f + col * (slotW + slotGap), slotsStartY + row * (slotH + 6.0f), slotW, slotH};
        bool selected = (i == m_selectedSkillSlot);
        bool hover = !m_exitDialogOpen && CheckCollisionPointRec(mp, sr);

        DrawRectangleRounded(sr, 0.16f, 4, selected ? Color{42, 58, 92, 255} : (hover ? Color{34, 42, 64, 255} : Color{24, 28, 42, 255}));
        DrawRectangleRoundedLinesEx(sr, 0.16f, 4, selected ? 2.0f : 1.0f, selected ? GOLD : Color{110, 125, 155, 200});

        std::string keyBadge = "[" + InputManager::GetKeyDisplayName(input.GetPrimaryKey(SkillSlotToInputAction(i))) + "]";
        res.DrawTextKR(keyBadge, sr.x + 7.0f, sr.y + 5.0f, 12.0f, accent);

        const std::string& sid = skills.GetEquippedSkillId(i);
        const SkillSpec* sk = sid.empty() ? nullptr : data.GetSkillSpec(sid);
        res.DrawTextKRFit(sk ? sk->name : data.GetText("action.empty_slot"),
                          sr.x + 7.0f, sr.y + 26.0f, std::max(30.0f, sr.width - 14.0f), 13.0f,
                          sk ? WHITE : GRAY, 9.5f, 0);

        // Unequip mini button
        bool clickedUnequip = false;
        if (sk) {
            Rectangle unqBtn{sr.x + sr.width - 42.0f, sr.y + 4.0f, 36.0f, 20.0f};
            if (DrawButton(unqBtn, data.GetText("skill.btn_unequip"), Color{95, 42, 46, 255}, Color{135, 58, 64, 255})) {
                skills.UnequipSlot(i);
                clickedUnequip = true;
            }
        }
        if (hover && mouseClick && !clickedUnequip) {
            m_selectedSkillSlot = i;
        }
    }

    // --- Bottom Section: All Composable Skills (2-column cards) ---
    int slotRows = (unlockedSlots + slotsPerRow - 1) / slotsPerRow;
    float listStartY = slotsStartY + slotRows * (slotH + 6.0f) + 12.0f;
    const auto& allSkills = data.GetAllSkills();
    const int cols = 2;
    const float colGap = 14.0f;
    const float cardW = (panel.width - 44.0f - colGap) / static_cast<float>(cols);
    const float cardH = 82.0f;

    for (size_t i = 0; i < allSkills.size(); ++i) {
        const auto& sk = allSkills[i];
        int col = static_cast<int>(i % cols);
        int row = static_cast<int>(i / cols);
        float cx = panel.x + 22.0f + col * (cardW + colGap);
        float cy = listStartY + row * (cardH + 8.0f);
        if (cy + cardH > panel.y + panel.height - 50.0f) break;

        Rectangle card{cx, cy, cardW, cardH};
        bool unlocked = skills.IsSkillUnlocked(sk.id) || (player.level >= sk.unlockLevel);
        int eqSlot = skills.FindEquippedSlot(sk.id);

        DrawRectangleRounded(card, 0.12f, 4, unlocked ? Color{22, 26, 40, 255} : Color{20, 20, 28, 220});
        DrawRectangleRoundedLinesEx(card, 0.12f, 4, 1.0f, eqSlot >= 0 ? Color{110, 200, 140, 220} : Color{85, 92, 115, 180});

        // Icon
        const Texture2D& icon = res.GetTexture(sk.iconArtId);
        float srcW = (icon.width >= icon.height * 2) ? static_cast<float>(icon.height) : static_cast<float>(icon.width);
        DrawTexturePro(icon, Rectangle{0, 0, srcW, static_cast<float>(icon.height)},
                       Rectangle{card.x + 8.0f, card.y + 8.0f, 30.0f, 30.0f}, Vector2{0, 0}, 0.0f, unlocked ? WHITE : GRAY);

        // Name + Cost + Cooldown
        float headMaxW = std::max(60.0f, card.width - 130.0f);
        res.DrawTextKRFit(sk.name, card.x + 44.0f, card.y + 6.0f, headMaxW, 15.0f, unlocked ? WHITE : GRAY, 11.0f, 0);
        char cdBuf[16];
        std::snprintf(cdBuf, sizeof(cdBuf), "%.1f", sk.cooldown);
        std::string meta = skills.FormatSkillCostText(sk) + "  |  " + data.FormatText("skill.cd_fmt", {cdBuf});
        if (eqSlot >= 0) {
            meta += "  [" + data.FormatText("skill.equipped_slot_fmt", {std::to_string(eqSlot + 1)}) + "]";
        }
        res.DrawTextKRFit(meta, card.x + 44.0f, card.y + 25.0f, headMaxW, 11.5f, SKYBLUE, 9.5f, 0);

        // Composed Effect Tags (shows atomic building blocks from skills.json!)
        std::vector<std::string> tags;
        CollectEffectTags(sk.effects, tags);
        std::string tagLine;
        for (const auto& t : tags) {
            if (!tagLine.empty()) tagLine += " ";
            tagLine += "[" + data.GetText("skill.tag." + t) + "]";
        }
        float bodyMaxW = std::max(80.0f, card.width - 20.0f);
        res.DrawTextKRFit(tagLine, card.x + 10.0f, card.y + 44.0f, bodyMaxW, 11.0f, GOLD, 9.0f, 0);
        res.DrawTextKRFit(sk.description, card.x + 10.0f, card.y + 61.0f, bodyMaxW, 11.0f, Color{185, 195, 215, 255}, 9.0f, 0);

        // Equip / Locked button
        Rectangle btnR{card.x + card.width - 78.0f, card.y + 8.0f, 70.0f, 28.0f};
        if (unlocked) {
            if (DrawButton(btnR, data.GetText("skill.btn_equip"), Color{46, 98, 148, 255}, Color{68, 134, 195, 255})) {
                skills.UnlockSkill(sk.id, false);
                skills.EquipSkill(m_selectedSkillSlot, sk.id, true);
            }
        } else {
            DrawRectangleRounded(btnR, 0.2f, 4, Color{48, 48, 58, 220});
            std::string lk = data.FormatText("skill.locked_lv_fmt", {std::to_string(sk.unlockLevel)});
            float lkw = res.MeasureTextKR(lk, 11.0f);
            res.DrawTextKR(lk, btnR.x + (btnR.width - lkw) * 0.5f, btnR.y + 8.0f, 11.0f, ORANGE);
        }
    }

    if (DrawButton(Rectangle{panel.x + panel.width - 132, panel.y + panel.height - 44, 110, 32},
                   data.GetText("ui.btn_close"), Color{65, 65, 78, 255}, Color{95, 95, 112, 255})) {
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
    Rectangle panel = WidgetRect(spec, Rectangle{220.0f, 84.0f, 840.0f, 552.0f});
    Color bg = spec ? spec->bgColor : Color{14, 16, 26, 246};
    Color border = spec ? spec->borderColor : GOLD;
    Color accent = spec ? spec->accentColor : GOLD;

    DrawRectangleRounded(panel, 0.05f, 8, bg);
    DrawRectangleRoundedLinesEx(panel, 0.05f, 8, 2.0f, border);

    res.DrawTextKR(data.GetText("stats.panel_title"), panel.x + 22, panel.y + 14, 21.0f, accent);
    std::string ptsTxt = data.FormatText("stats.points_fmt", {std::to_string(player.statPoints)});
    float ptsW = res.MeasureTextKR(ptsTxt, 17.0f);
    res.DrawTextKR(ptsTxt, panel.x + panel.width - ptsW - 24.0f, panel.y + 17, 17.0f, player.statPoints > 0 ? LIME : LIGHTGRAY);

    // --- Left Column: 4 Primary Stats (STR / AGI / INT / LUK) ---
    float leftX = panel.x + 22.0f;
    float leftW = 390.0f;
    res.DrawTextKR(data.GetText("stats.primary_header"), leftX, panel.y + 48, 14.5f, SKYBLUE);

    struct PrimaryRow {
        PrimaryStat stat;
        const char* nameKey;
        const char* descKey;
        int baseVal;
        int totalVal;
        Color nameColor;
    };
    std::vector<PrimaryRow> rows = {
        {PrimaryStat::Strength,     "stats.str_name", "stats.str_desc", player.baseStr, player.totalStr, Color{255, 130, 110, 255}},
        {PrimaryStat::Agility,      "stats.agi_name", "stats.agi_desc", player.baseAgi, player.totalAgi, Color{130, 240, 150, 255}},
        {PrimaryStat::Intelligence, "stats.int_name", "stats.int_desc", player.baseInt, player.totalInt, Color{115, 200, 255, 255}},
        {PrimaryStat::Luck,         "stats.luk_name", "stats.luk_desc", player.baseLuk, player.totalLuk, Color{255, 220, 95, 255}},
    };

    float ry = panel.y + 74.0f;
    for (const auto& r : rows) {
        Rectangle card{leftX, ry, leftW, 76.0f};
        DrawRectangleRounded(card, 0.14f, 4, Color{24, 28, 42, 255});
        DrawRectangleRoundedLinesEx(card, 0.14f, 4, 1.0f, Color{95, 100, 125, 190});

        int bonus = r.totalVal - r.baseVal;
        float statTextW = std::max(80.0f, card.width - 86.0f);
        res.DrawTextKRFit(data.GetText(r.nameKey), card.x + 12, card.y + 8, statTextW, 16.5f, r.nameColor, 12.0f, 0);
        std::string valTxt = data.FormatText("stats.breakdown_fmt", {
            std::to_string(r.totalVal), std::to_string(r.baseVal), std::to_string(bonus)
        });
        res.DrawTextKRFit(valTxt, card.x + 12, card.y + 30, statTextW, 14.0f, WHITE, 10.5f, 0);
        res.DrawTextKRFit(data.GetText(r.descKey), card.x + 12, card.y + 52, statTextW, 11.5f, Color{185, 195, 215, 255}, 9.5f, 0);

        Rectangle addBtn{card.x + card.width - 68.0f, card.y + 18.0f, 56.0f, 38.0f};
        if (player.statPoints > 0) {
            if (DrawButton(addBtn, data.GetText("stats.btn_add"), Color{42, 128, 72, 255}, Color{62, 168, 96, 255})) {
                ent.AllocateStatPoint(r.stat);
            }
        } else {
            DrawRectangleRounded(addBtn, 0.2f, 4, Color{45, 48, 58, 200});
            float bw = res.MeasureTextKR(data.GetText("stats.btn_add"), 15.0f);
            res.DrawTextKR(data.GetText("stats.btn_add"), addBtn.x + (addBtn.width - bw) * 0.5f, addBtn.y + 11.0f, 15.0f, GRAY);
        }
        ry += 84.0f;
    }

    // --- Right Column: Combat & Additional Bonus Stats ---
    float rightX = leftX + leftW + 16.0f;
    float rightW = panel.width - 44.0f - leftW - 16.0f;
    res.DrawTextKR(data.GetText("stats.derived_header"), rightX, panel.y + 48, 14.5f, SKYBLUE);

    Rectangle derivedCard{rightX, panel.y + 74.0f, rightW, 328.0f};
    DrawRectangleRounded(derivedCard, 0.1f, 6, Color{20, 24, 38, 255});
    DrawRectangleRoundedLinesEx(derivedCard, 0.1f, 6, 1.0f, Color{95, 105, 130, 190});

    char buf1[32], buf2[32];
    std::snprintf(buf1, sizeof(buf1), "%.1f", player.mpRegenPerSec);
    std::snprintf(buf2, sizeof(buf2), "%d", static_cast<int>(std::round(player.moveSpeedMult * 100.0f)));

    float dy = derivedCard.y + 12.0f;
    float derivedW = std::max(80.0f, derivedCard.width - 28.0f);
    res.DrawTextKRFit(data.FormatText("stats.derived_atk_def_fmt", {
        std::to_string(ent.GetEffectivePlayerAtk()), std::to_string(player.def), std::to_string(player.armorPen)
    }), derivedCard.x + 14, dy, derivedW, 14.5f, GOLD, 10.5f, 0);
    dy += 26.0f;
    res.DrawTextKRFit(data.FormatText("stats.derived_res_fmt", {
        std::to_string(player.maxHp), std::to_string(player.maxMp), buf1, std::to_string(player.maxEnergy)
    }), derivedCard.x + 14, dy, derivedW, 13.5f, RAYWHITE, 10.0f, 0);
    dy += 24.0f;
    res.DrawTextKRFit(data.FormatText("stats.derived_spd_fmt", {buf2}), derivedCard.x + 14, dy, derivedW, 13.5f, Color{150, 235, 175, 255}, 10.0f, 0);
    dy += 30.0f;

    DrawLineEx(Vector2{derivedCard.x + 12, dy - 6}, Vector2{derivedCard.x + derivedCard.width - 12, dy - 6}, 1.0f, Color{70, 78, 102, 200});

    auto drawExtraRow = [&](const char* key, const std::string& valStr, Color valCol) {
        res.DrawTextKR(data.GetText(key), derivedCard.x + 16, dy, 14.0f, Color{215, 222, 238, 255});
        float vw = res.MeasureTextKR(valStr, 14.5f);
        res.DrawTextKR(valStr, derivedCard.x + derivedCard.width - vw - 16.0f, dy, 14.5f, valCol);
        dy += 28.0f;
    };

    char fbuf[32];
    std::snprintf(fbuf, sizeof(fbuf), "%.1f%%", player.critChancePct);
    drawExtraRow("stats.extra.crit_chance", fbuf, ORANGE);
    std::snprintf(fbuf, sizeof(fbuf), "%d%%", static_cast<int>(std::round(player.critDamageMult * 100.0f)));
    drawExtraRow("stats.extra.crit_damage", fbuf, GOLD);
    std::snprintf(fbuf, sizeof(fbuf), "%.1f%%", player.evasionPct);
    drawExtraRow("stats.extra.evasion", fbuf, SKYBLUE);
    std::snprintf(fbuf, sizeof(fbuf), "%.1f%%", player.lifestealPct);
    drawExtraRow("stats.extra.lifesteal", fbuf, Color{255, 120, 145, 255});
    std::snprintf(fbuf, sizeof(fbuf), "%d%%", static_cast<int>(std::round(player.skillPowerMult * 100.0f)));
    drawExtraRow("stats.extra.skill_power", fbuf, Color{140, 210, 255, 255});
    std::snprintf(fbuf, sizeof(fbuf), "+%.1f%%", player.goldBonusPct);
    drawExtraRow("stats.extra.gold_bonus", fbuf, YELLOW);
    drawExtraRow("stats.extra.armor_pen", std::to_string(player.armorPen), Color{255, 175, 110, 255});

    // --- Bottom Section: Bonus Stat Sources (Quests & Special Equipment/Relics) ---
    Rectangle srcBox{panel.x + 22.0f, panel.y + 414.0f, panel.width - 44.0f, 80.0f};
    DrawRectangleRounded(srcBox, 0.12f, 6, Color{20, 24, 36, 245});
    DrawRectangleRoundedLinesEx(srcBox, 0.12f, 6, 1.0f, Color{125, 115, 88, 200});
    float srcW = std::max(100.0f, srcBox.width - 24.0f);
    res.DrawTextKRFit(data.GetText("stats.sources_header"), srcBox.x + 12, srcBox.y + 8, srcW, 13.5f, accent, 10.0f, 0);
    res.DrawTextKRFit(data.FormatText("stats.source_quest_fmt", {ent.FormatBonusStatsSummary(player.permanentBonusStats)}),
                      srcBox.x + 12, srcBox.y + 30, srcW, 12.5f, SKYBLUE, 9.5f, 0);
    res.DrawTextKRFit(data.FormatText("stats.source_equip_fmt", {ent.FormatBonusStatsSummary(gm.Economy().GetEquipmentBonusStats())}),
                      srcBox.x + 12, srcBox.y + 52, srcW, 12.5f, LIME, 9.5f, 0);

    if (DrawButton(Rectangle{panel.x + panel.width - 132, panel.y + panel.height - 44, 110, 32},
                   data.GetText("ui.btn_close"), Color{65, 65, 78, 255}, Color{95, 95, 112, 255})) {
        m_statsOpen = false;
    }
}

void UIManager::RenderSettingsPanel() {
    if (!m_settingsOpen) return;
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const auto& res = gm.Resources();
    auto& input = gm.Input();

    int sw = gm.GetScreenWidthPx();
    int sh = gm.GetScreenHeightPx();
    DrawRectangle(0, 0, sw, sh, Color{8, 10, 16, 165});

    const HudWidgetSpec* spec = data.GetHudWidget("settings_panel");
    Rectangle panel = WidgetRect(spec, Rectangle{200.0f, 66.0f, 880.0f, 588.0f});
    Color bg = spec ? spec->bgColor : Color{14, 16, 26, 246};
    Color border = spec ? spec->borderColor : SKYBLUE;
    Color accent = spec ? spec->accentColor : GOLD;

    DrawRectangleRounded(panel, 0.05f, 8, bg);
    DrawRectangleRoundedLinesEx(panel, 0.05f, 8, 2.0f, border);

    res.DrawTextKR(data.GetText("settings.title"), panel.x + 22, panel.y + 14, 21.0f, accent);
    res.DrawTextKR(data.GetText("settings.hint"), panel.x + 22, panel.y + 42, 13.5f, LIGHTGRAY);

    const auto& bindings = input.GetAllBindings();
    const int cols = 3;
    const float colGap = 12.0f;
    const float colW = (panel.width - 44.0f - colGap * (cols - 1)) / static_cast<float>(cols);
    const float rowH = 42.0f;
    const float startY = panel.y + 68.0f;

    for (size_t i = 0; i < bindings.size(); ++i) {
        const auto& b = bindings[i];
        int col = static_cast<int>(i % cols);
        int row = static_cast<int>(i / cols);
        float rx = panel.x + 22.0f + col * (colW + colGap);
        float ry = startY + row * (rowH + 5.0f);

        Rectangle card{rx, ry, colW, rowH};
        DrawRectangleRounded(card, 0.16f, 4, Color{24, 28, 42, 255});
        res.DrawTextKRFit(data.GetText(b.labelKey), card.x + 10, card.y + 13,
                          std::max(50.0f, card.width - 112.0f), 13.0f, RAYWHITE, 9.5f, 0);

        bool listening = (m_waitingRebind && m_rebindTargetAction == b.action);
        std::string keyText = listening
            ? data.GetText("settings.waiting_key")
            : InputManager::GetKeyDisplayName(b.primaryKey);
        Color btnBg = listening ? Color{175, 118, 28, 255} : Color{48, 62, 92, 255};
        Color btnHv = listening ? Color{205, 142, 40, 255} : Color{68, 88, 128, 255};

        Rectangle keyBtn{card.x + card.width - 96.0f, card.y + 5.0f, 88.0f, 32.0f};
        if (DrawButton(keyBtn, keyText, btnBg, btnHv)) {
            m_waitingRebind = true;
            m_rebindTargetAction = b.action;
        }
    }

    if (DrawButton(Rectangle{panel.x + 22, panel.y + panel.height - 46, 150, 34},
                   data.GetText("settings.reset_btn"), Color{118, 56, 46, 255}, Color{155, 74, 60, 255})) {
        m_waitingRebind = false;
        input.ResetToDefaults(true);
        PushToast(data.GetText("toast.keybind_reset"), GOLD, 2.2f);
    }

    if (DrawButton(Rectangle{panel.x + panel.width - 134, panel.y + panel.height - 46, 112, 34},
                   data.GetText("ui.btn_close"), Color{65, 65, 78, 255}, Color{95, 95, 112, 255})) {
        m_waitingRebind = false;
        m_settingsOpen = false;
    }
}

void UIManager::RenderExitDialog() {
    if (!m_exitDialogOpen) return;
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const auto& res = gm.Resources();

    int sw = gm.GetScreenWidthPx();
    int sh = gm.GetScreenHeightPx();
    DrawRectangle(0, 0, sw, sh, Color{6, 8, 14, 185});

    const HudWidgetSpec* spec = data.GetHudWidget("exit_panel");
    Rectangle panel = WidgetRect(spec, Rectangle{380.0f, 175.0f, 520.0f, 370.0f});
    Color bg = spec ? spec->bgColor : Color{14, 16, 26, 248};
    Color border = spec ? spec->borderColor : Color{215, 165, 90, 255};
    Color accent = spec ? spec->accentColor : GOLD;

    bool inGame = (gm.GetScreen() != GameScreen::Title);
    if (!inGame) {
        panel.height = std::min(panel.height, 250.0f);
        panel.y = (sh - panel.height) * 0.5f;
    }

    DrawRectangleRounded(panel, 0.08f, 8, bg);
    DrawRectangleRoundedLinesEx(panel, 0.08f, 8, 2.0f, border);

    const std::string& title = inGame ? data.GetText("exit.title") : data.GetText("exit.title_lobby");
    res.DrawTextKRFit(title, panel.x + 20.0f, panel.y + 22.0f, std::max(80.0f, panel.width - 40.0f), 24.0f, accent, 15.0f, 1);

    const std::string& subtitle = inGame ? data.GetText("exit.subtitle_playing") : data.GetText("exit.subtitle_lobby");
    res.DrawTextKRFit(subtitle, panel.x + 20.0f, panel.y + 58.0f, std::max(80.0f, panel.width - 40.0f), 15.5f, RAYWHITE, 11.0f, 1);

    if (inGame) {
        const auto& player = gm.Entities().GetPlayer();
        std::string pName = player.name.empty() ? data.GetPlayerSpec().name : player.name;
        const MapSpec* ms = gm.Map().GetCurrentMapSpec();
        std::string mapName = ms ? ms->name : gm.Map().GetCurrentMapId();
        std::string statusLine = data.FormatText("exit.status_fmt", {pName, std::to_string(player.level), mapName});

        Rectangle statusCard{panel.x + 28.0f, panel.y + 92.0f, panel.width - 56.0f, 40.0f};
        DrawRectangleRounded(statusCard, 0.18f, 6, Color{24, 28, 42, 235});
        DrawRectangleRoundedLinesEx(statusCard, 0.18f, 6, 1.0f, Color{110, 105, 92, 180});
        res.DrawTextKRFit(statusLine, statusCard.x + 10.0f, statusCard.y + 12.0f,
                          std::max(60.0f, statusCard.width - 20.0f), 14.5f, SKYBLUE, 10.5f, 1);

        float btnX = panel.x + 36.0f;
        float btnW = panel.width - 72.0f;
        float halfW = (btnW - 14.0f) * 0.5f;

        if (DrawButton(Rectangle{btnX, panel.y + 152.0f, btnW, 46.0f},
                       data.GetText("exit.btn_save_quit"), Color{42, 122, 68, 255}, Color{58, 158, 90, 255}, true)) {
            gm.ConfirmQuit(true);
            return;
        }
        if (DrawButton(Rectangle{btnX, panel.y + 208.0f, btnW, 42.0f},
                       data.GetText("exit.btn_save_only"), Color{44, 92, 138, 255}, Color{62, 126, 184, 255}, true)) {
            gm.Save().SaveGame(1, false);
        }
        if (DrawButton(Rectangle{btnX, panel.y + 262.0f, halfW, 44.0f},
                       data.GetText("exit.btn_quit_no_save"), Color{140, 46, 46, 255}, Color{182, 62, 62, 255}, true)) {
            gm.ConfirmQuit(false);
            return;
        }
        if (DrawButton(Rectangle{btnX + halfW + 14.0f, panel.y + 262.0f, halfW, 44.0f},
                       data.GetText("exit.btn_cancel"), Color{65, 68, 82, 255}, Color{92, 96, 116, 255}, true)) {
            m_exitDialogOpen = false;
            return;
        }
    } else {
        float btnX = panel.x + 36.0f;
        float btnW = panel.width - 72.0f;
        float halfW = (btnW - 14.0f) * 0.5f;
        float btnY = panel.y + 118.0f;

        if (DrawButton(Rectangle{btnX, btnY, halfW, 46.0f},
                       data.GetText("exit.btn_quit_confirm"), Color{140, 46, 46, 255}, Color{182, 62, 62, 255}, true)) {
            gm.ConfirmQuit(false);
            return;
        }
        if (DrawButton(Rectangle{btnX + halfW + 14.0f, btnY, halfW, 46.0f},
                       data.GetText("exit.btn_cancel"), Color{65, 68, 82, 255}, Color{92, 96, 116, 255}, true)) {
            m_exitDialogOpen = false;
            return;
        }
    }

    const std::string& hint = data.GetText("exit.hint");
    res.DrawTextKRFit(hint, panel.x + 20.0f, panel.y + panel.height - 28.0f,
                      std::max(80.0f, panel.width - 40.0f), 12.5f, LIGHTGRAY, 9.5f, 1);
}

void UIManager::RenderGameOverOverlay() const {
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const auto& res = gm.Resources();
    int sw = gm.GetScreenWidthPx();
    int sh = gm.GetScreenHeightPx();

    DrawRectangle(0, 0, sw, sh, Color{25, 5, 8, 195});
    const std::string& msg = data.GetText("gameover.title");
    float mw = res.MeasureTextKR(msg, 38.0f);
    res.DrawTextKR(msg, (sw - mw) * 0.5f, sh * 0.36f, 38.0f, RED);

    const std::string& sub = data.GetText("gameover.subtitle");
    float sw2 = res.MeasureTextKR(sub, 18.0f);
    res.DrawTextKR(sub, (sw - sw2) * 0.5f, sh * 0.46f, 18.0f, LIGHTGRAY);

    if (DrawButton(Rectangle{sw * 0.5f - 130.0f, sh * 0.56f, 260.0f, 48.0f},
                   data.GetText("gameover.respawn_btn"), Color{140, 45, 45, 255}, Color{185, 65, 65, 255})) {
        GameManager::Get().RespawnPlayerInTown();
    }
}

void UIManager::RenderVictoryOverlay() const {
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const auto& res = gm.Resources();
    int sw = gm.GetScreenWidthPx();
    int sh = gm.GetScreenHeightPx();

    DrawRectangle(0, 0, sw, sh, Color{10, 14, 24, 200});
    const Texture2D& crown = res.GetTexture(509);
    DrawTexturePro(crown, Rectangle{0, 0, (float)crown.width, (float)crown.height},
                   Rectangle{sw * 0.5f - 48.0f, sh * 0.2f, 96.0f, 96.0f}, Vector2{0, 0}, 0.0f, WHITE);

    const std::string& msg = data.GetText("victory.title");
    float mw = res.MeasureTextKR(msg, 34.0f);
    res.DrawTextKR(msg, (sw - mw) * 0.5f, sh * 0.38f, 34.0f, GOLD);

    const std::string& sub = data.GetText("victory.subtitle");
    float sw2 = res.MeasureTextKR(sub, 18.0f);
    res.DrawTextKR(sub, (sw - sw2) * 0.5f, sh * 0.47f, 18.0f, RAYWHITE);

    if (DrawButton(Rectangle{sw * 0.5f - 230.0f, sh * 0.57f, 210.0f, 46.0f},
                   data.GetText("victory.continue_btn"), Color{45, 115, 70, 255}, Color{65, 150, 95, 255})) {
        GameManager::Get().SetScreen(GameScreen::Playing);
    }
    if (DrawButton(Rectangle{sw * 0.5f + 20.0f, sh * 0.57f, 210.0f, 46.0f},
                   data.GetText("victory.restart_btn"), Color{125, 85, 35, 255}, Color{165, 115, 50, 255})) {
        GameManager::Get().StartNewGame();
    }
}

void UIManager::Render() {
    GameScreen screen = GameManager::Get().GetScreen();
    if (screen == GameScreen::Title) {
        RenderTitleScreen();
        return;
    }

    RenderHUD();
    RenderBossBar();
    RenderQuestTracker();
    RenderMinimap();
    RenderActionBar();
    RenderToasts();

    RenderDialoguePanel();
    RenderShopPanel();
    RenderNpcServicePanel();
    RenderInventoryPanel();
    RenderQuestLogPanel();
    RenderSkillPanel();
    RenderStatsPanel();
    RenderSettingsPanel();

    if (screen == GameScreen::GameOver) RenderGameOverOverlay();
    else if (screen == GameScreen::Victory) RenderVictoryOverlay();

    RenderExitDialog();
    if (m_exitDialogOpen) RenderToasts();
}

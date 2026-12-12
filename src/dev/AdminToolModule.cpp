#ifdef JANGBAEK_ENABLE_ADMIN_MODE

#include "dev/AdminToolModule.h"
#include "core/GameManager.h"
#include "managers/AudioManager.h"
#include "managers/DataManager.h"
#include "managers/EconomyManager.h"
#include "managers/EntityManager.h"
#include "managers/MapManager.h"
#include "managers/ResourceManager.h"
#include "managers/SkillManager.h"
#include "managers/UIManager.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

AdminToolModule& AdminToolModule::Get() {
    static AdminToolModule s_instance;
    return s_instance;
}

void AdminToolModule::AppendStatBonusOverrides(std::unordered_map<std::string, float>& combinedBonus) const {
    for (const auto& kv : m_statBonuses) {
        combinedBonus[kv.first] += kv.second;
    }
}

float AdminToolModule::GetCombatStatBonus(const std::string& statKey) const {
    auto it = m_statBonuses.find(statKey);
    return (it != m_statBonuses.end()) ? it->second : 0.0f;
}

void AdminToolModule::HandleHotkeys(GameManager& gm) {
    if (IsKeyPressed(KEY_F9)) {
        gm.Entities().ToggleRLDebugOverlay();
        gm.AddToast(gm.Data().GetText(gm.Entities().IsRLDebugOverlayEnabled()
                                          ? "rl.debug_toggle_on"
                                          : "rl.debug_toggle_off"),
                    Color{120, 245, 215, 255}, 2.0f);
    }
    if (IsKeyPressed(KEY_F10)) {
        ToggleOpen();
        if (m_open) {
            gm.UI().BringPanelToFront("dev_panel");
        }
        gm.AddToast(gm.Data().GetText(m_open ? "dev.toggle_on" : "dev.toggle_off"), GOLD, 2.4f);
    }
    if (IsKeyPressed(KEY_F11)) {
        HotReloadBalanceData(gm);
    }
}

bool AdminToolModule::HotReloadBalanceData(GameManager& gm) {
    bool ok = gm.Data().ReloadBalanceSpecs();
    if (ok) {
        gm.Audio().ReloadFromData();
        gm.Entities().LoadBuiltInRLModels();
        gm.Entities().RecalculatePlayerStats();
        if (gm.GetScreen() == GameScreen::Playing && !gm.IsHeadless()) {
            RespawnCurrentMapEnemies(gm);
        }
        if (!gm.IsHeadless()) {
            gm.AddToast(gm.Data().GetText("dev.hot_reload_ok"), LIME, 2.8f);
        }
    } else if (!gm.IsHeadless()) {
        gm.AddToast(gm.Data().GetText("dev.hot_reload_fail"), RED, 3.2f);
    }
    return ok;
}

void AdminToolModule::SetPlayerLevel(GameManager& gm, int newLevel) {
    auto& ent = gm.Entities();
    auto& p = ent.m_player;
    const auto& spec = gm.Data().GetPlayerSpec();
    int clamped = std::clamp(newLevel, 1, spec.maxLevel);
    int delta = clamped - p.level;
    p.level = clamped;
    p.exp = 0;
    if (delta > 0) {
        p.statPoints += delta * spec.statPointsPerLevel;
    } else if (delta < 0) {
        p.statPoints = std::max(0, p.statPoints + delta * spec.statPointsPerLevel);
    }
    gm.Skills().RefreshUnlocksForLevel(p.level, false);
    ent.RecalculatePlayerStats();
    p.hp = p.maxHp;
    p.mp = static_cast<float>(p.maxMp);
    p.energy = static_cast<float>(p.maxEnergy);
}

void AdminToolModule::AdjustBaseStat(GameManager& gm, const std::string& statKey, int delta) {
    if (delta == 0) return;
    auto& ent = gm.Entities();
    auto& p = ent.m_player;
    if (statKey == "str") {
        p.baseStr = std::clamp(p.baseStr + delta, 0, 999);
    } else if (statKey == "agi") {
        p.baseAgi = std::clamp(p.baseAgi + delta, 0, 999);
    } else if (statKey == "int") {
        p.baseInt = std::clamp(p.baseInt + delta, 0, 999);
    } else if (statKey == "luk") {
        p.baseLuk = std::clamp(p.baseLuk + delta, 0, 999);
    } else if (statKey == "doryeok") {
        p.baseDoryeok = std::clamp(p.baseDoryeok + delta, 0, 999);
    } else if (statKey == "stat_points") {
        p.statPoints = std::clamp(p.statPoints + delta, 0, 999);
    } else {
        return;
    }
    ent.RecalculatePlayerStats();
}

void AdminToolModule::AdjustKarma(GameManager& gm, int goodDelta, int evilDelta) {
    if (goodDelta == 0 && evilDelta == 0) return;
    auto& p = gm.Entities().m_player;
    p.goodKarma = std::clamp(p.goodKarma + goodDelta, 0, 9999);
    p.evilKarma = std::clamp(p.evilKarma + evilDelta, 0, 9999);
    if (p.goodKarma > 0 || p.evilKarma > 0) {
        p.karmaUnlocked = true;
    }
}

void AdminToolModule::AdjustCombatStat(GameManager& gm, const std::string& statKey, float delta) {
    if (statKey.empty() || std::abs(delta) < 1e-5f) return;
    float nextVal = m_statBonuses[statKey] + delta;
    if (std::abs(nextVal) < 1e-4f) {
        m_statBonuses.erase(statKey);
    } else {
        m_statBonuses[statKey] = std::clamp(nextVal, -9999.0f, 99999.0f);
    }
    gm.Entities().RecalculatePlayerStats();
}

void AdminToolModule::ResetAllStats(GameManager& gm) {
    auto& ent = gm.Entities();
    auto& p = ent.m_player;
    const auto& spec = gm.Data().GetPlayerSpec();
    p.baseStr = spec.baseStr;
    p.baseAgi = spec.baseAgi;
    p.baseInt = spec.baseInt;
    p.baseLuk = spec.baseLuk;
    p.baseDoryeok = spec.baseDoryeok;
    p.goodKarma = 0;
    p.evilKarma = 0;
    p.statPoints = spec.startStatPoints + std::max(0, p.level - 1) * spec.statPointsPerLevel;
    m_statBonuses.clear();
    ent.RecalculatePlayerStats();
    p.hp = p.maxHp;
    p.mp = static_cast<float>(p.maxMp);
    p.energy = static_cast<float>(p.maxEnergy);
}

void AdminToolModule::AdjustGold(GameManager& gm, int delta) {
    auto& eco = gm.Economy();
    eco.m_gold = std::max(0, eco.m_gold + delta);
}

void AdminToolModule::RespawnCurrentMapEnemies(GameManager& gm) {
    auto& ent = gm.Entities();
    const std::string& mapId = gm.Map().GetCurrentMapId();
    int tx = 0, ty = 0;
    gm.Map().WorldToTile(ent.m_player.pos, tx, ty);
    Vector2 savedPos = ent.m_player.pos;
    ent.m_boss.defeatedOnce = false;
    ent.m_defeatedNamedMonsters.clear();
    ent.OnMapChanged(mapId, tx, ty);
    ent.m_player.pos = savedPos;
    ent.RebuildSpatialGrids();
}

bool AdminToolModule::SetSkillUnlocked(GameManager& gm, const std::string& skillId, bool unlocked) {
    const SkillSpec* spec = gm.Data().GetSkillSpec(skillId);
    if (!spec) return false;
    auto& skills = gm.Skills();
    if (unlocked) {
        m_lockedSkills.erase(skillId);
        skills.UnlockSkill(skillId, false);
        gm.Entities().RecalculatePlayerStats();
        return true;
    }

    m_lockedSkills.insert(skillId);
    skills.m_unlockedSkills.erase(
        std::remove(skills.m_unlockedSkills.begin(), skills.m_unlockedSkills.end(), skillId),
        skills.m_unlockedSkills.end());
    for (size_t i = 0; i < skills.m_equippedSlots.size(); ++i) {
        if (skills.m_equippedSlots[i] == skillId) {
            skills.m_equippedSlots[i].clear();
            skills.m_slotCooldowns[i] = 0.0f;
        }
    }
    if (skills.m_equippedGyeonggongId == skillId) {
        skills.m_equippedGyeonggongId.clear();
        skills.m_gyeonggongCooldown = 0.0f;
    }
    if (skills.m_activeCast.active && skills.m_activeCast.skillId == skillId) {
        skills.CancelActiveCast(false, false);
    }
    gm.Entities().RecalculatePlayerStats();
    return true;
}

void AdminToolModule::UnlockAllSkills(GameManager& gm) {
    m_lockedSkills.clear();
    gm.Skills().UnlockAllSkills();
}

bool AdminToolModule::AdjustSkillTier(GameManager& gm, const std::string& skillId, int deltaTier) {
    if (deltaTier == 0) return false;
    const auto& data = gm.Data();
    const SkillSpec* spec = data.GetSkillSpec(skillId);
    if (!spec) return false;
    const auto& cfg = data.GetSkillConfig();
    auto& skills = gm.Skills();

    if (deltaTier > 0 && !skills.IsSkillUnlocked(skillId)) {
        SetSkillUnlocked(gm, skillId, true);
    }
    SkillMasteryState& st = skills.m_mastery[skillId];
    int oldTier = st.tier;
    int newTier = std::clamp(oldTier + deltaTier, 1, cfg.geukseongTier);
    st.tier = newTier;
    if (newTier >= cfg.geukseongTier) {
        st.masteryPct = 100.0f;
    } else if (oldTier >= cfg.geukseongTier && newTier < cfg.geukseongTier) {
        st.masteryPct = 0.0f;
    }
    gm.Entities().RecalculatePlayerStats();
    return true;
}

bool AdminToolModule::AdjustSkillMasteryPct(GameManager& gm, const std::string& skillId, float deltaPct) {
    if (std::abs(deltaPct) < 1e-4f) return false;
    const auto& data = gm.Data();
    const SkillSpec* spec = data.GetSkillSpec(skillId);
    if (!spec) return false;
    const auto& cfg = data.GetSkillConfig();
    auto& skills = gm.Skills();

    if (deltaPct > 0.0f && !skills.IsSkillUnlocked(skillId)) {
        SetSkillUnlocked(gm, skillId, true);
    }
    SkillMasteryState& st = skills.m_mastery[skillId];
    if (st.tier >= cfg.geukseongTier) {
        st.masteryPct = 100.0f;
    } else {
        st.masteryPct = std::clamp(st.masteryPct + deltaPct, 0.0f, 100.0f);
    }
    gm.Entities().RecalculatePlayerStats();
    return true;
}

void AdminToolModule::SetAllSkillsMastery(GameManager& gm, int tier, float masteryPct) {
    const auto& data = gm.Data();
    const auto& cfg = data.GetSkillConfig();
    auto& skills = gm.Skills();
    int clampedTier = std::clamp(tier, 1, cfg.geukseongTier);
    float clampedPct = (clampedTier >= cfg.geukseongTier) ? 100.0f : std::clamp(masteryPct, 0.0f, 100.0f);
    for (const auto& sk : data.GetAllSkills()) {
        SkillMasteryState& st = skills.m_mastery[sk.id];
        st.tier = clampedTier;
        st.masteryPct = clampedPct;
        if (clampedTier <= 1 && clampedPct <= 0.0f) {
            st.peakTrialStage = 0;
        }
    }
    gm.Entities().RecalculatePlayerStats();
}

void AdminToolModule::AdjustAllSkillsTier(GameManager& gm, int deltaTier) {
    if (deltaTier == 0) return;
    const auto& data = gm.Data();
    const auto& cfg = data.GetSkillConfig();
    auto& skills = gm.Skills();
    for (const auto& sk : data.GetAllSkills()) {
        SkillMasteryState& st = skills.m_mastery[sk.id];
        int oldTier = st.tier;
        int newTier = std::clamp(oldTier + deltaTier, 1, cfg.geukseongTier);
        st.tier = newTier;
        if (newTier >= cfg.geukseongTier) {
            st.masteryPct = 100.0f;
        } else if (oldTier >= cfg.geukseongTier && newTier < cfg.geukseongTier) {
            st.masteryPct = 0.0f;
        }
    }
    gm.Entities().RecalculatePlayerStats();
}

void AdminToolModule::ResetAllSkillsToDefault(GameManager& gm) {
    m_lockedSkills.clear();
    gm.Skills().Reset();
}

bool AdminToolModule::ToggleEquipSkill(GameManager& gm, const std::string& skillId) {
    const SkillSpec* spec = gm.Data().GetSkillSpec(skillId);
    if (!spec) return false;
    auto& skills = gm.Skills();

    if (spec->kind == SkillKind::Gyeonggong) {
        if (skills.GetEquippedGyeonggongId() == skillId) {
            return skills.UnequipGyeonggong();
        }
        if (!skills.IsSkillUnlocked(skillId)) SetSkillUnlocked(gm, skillId, true);
        return skills.EquipGyeonggong(skillId, false);
    }

    if (spec->kind != SkillKind::Active) return false;
    int existingSlot = skills.FindEquippedSlot(skillId);
    if (existingSlot >= 0) {
        return skills.UnequipSlot(existingSlot);
    }
    if (!skills.IsSkillUnlocked(skillId)) SetSkillUnlocked(gm, skillId, true);
    int targetSlot = -1;
    for (int i = 0; i < skills.GetUnlockedSlotCount(); ++i) {
        if (skills.GetEquippedSkillId(i).empty()) {
            targetSlot = i;
            break;
        }
    }
    if (targetSlot < 0 && skills.GetUnlockedSlotCount() < skills.GetMaxSlotCount()) {
        skills.SetUnlockedSlotCount(skills.GetUnlockedSlotCount() + 1);
        targetSlot = skills.GetUnlockedSlotCount() - 1;
    }
    if (targetSlot < 0) {
        targetSlot = std::max(0, skills.GetUnlockedSlotCount() - 1);
    }
    return skills.EquipSkill(targetSlot, skillId, false);
}

bool AdminToolModule::IsMouseOverPanel(const UIManager& ui) const {
    if (!m_open) return false;
    if (ui.m_draggingPanelId == "dev_panel") return true;
    auto it = ui.m_lastPanelRects.find("dev_panel");
    if (it == ui.m_lastPanelRects.end()) return false;
    return CheckCollisionPointRec(GetMousePosition(), it->second);
}

void AdminToolModule::RenderPanel(GameManager& gm) {
    if (!m_open) return;
    auto& ui = gm.UI();
    const auto& res = gm.Resources();
    const auto& data = gm.Data();
    auto& ent = gm.Entities();
    auto& skills = gm.Skills();
    auto& eco = gm.Economy();
    const auto& p = ent.GetPlayer();

    float sw = static_cast<float>(gm.GetScreenWidthPx());
    Rectangle box = ui.ApplyDraggablePanelRect("dev_panel", Rectangle{sw - 486.0f, 68.0f, 472.0f, 588.0f}, 30.0f, 434.0f);
    DrawRectangleRec(box, Color{16, 19, 30, 236});
    DrawRectangleLinesEx(box, 1.8f, Color{245, 195, 65, 240});
    ui.DrawDragGripIndicator(box, 30.0f, 434.0f);

    // Header title + Close [X]
    res.DrawTextKRFit(data.GetText("dev.title"), box.x + 12.0f, box.y + 7.0f, box.width - 52.0f, 16.0f, GOLD);
    if (ui.DrawMiniButton(Rectangle{box.x + box.width - 32.0f, box.y + 5.0f, 26.0f, 22.0f}, "X",
                          Color{115, 36, 34, 240}, Color{168, 52, 46, 250}, 12.5f)) {
        m_open = false;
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
        bool sel = (m_tab == t);
        if (ui.DrawMiniButton(tr, data.GetText(tabKeys[t]), sel ? tabActive : btnBg, sel ? tabActiveHv : btnHover, 13.5f)) {
            m_tab = t;
        }
    }

    float y = tabY + 32.0f;
    const float innerX = box.x + 12.0f;
    const float innerW = box.width - 24.0f;

    if (m_tab == 0) {
        // ==================== TAB 0: STATS ====================
        res.DrawTextKRFit(data.GetText("dev.sec_level_gold"), innerX, y, innerW, 12.0f, Color{238, 212, 146, 245});
        y += 16.0f;

        res.DrawTextKRFit(data.FormatText("dev.stat_level_fmt", {
            std::to_string(p.level), std::to_string(data.GetPlayerSpec().maxLevel)
        }), innerX, y + 3.0f, 168.0f, 12.5f, WHITE);
        {
            const float bw = 54.0f;
            const float bgap = 4.0f;
            float bx = innerX + innerW - (bw * 4.0f + bgap * 3.0f);
            if (ui.DrawMiniButton(Rectangle{bx, y, bw, 22.0f}, "-5", btnMinus, btnMinusHv)) SetPlayerLevel(gm, p.level - 5);
            bx += bw + bgap;
            if (ui.DrawMiniButton(Rectangle{bx, y, bw, 22.0f}, "-1", btnMinus, btnMinusHv)) SetPlayerLevel(gm, p.level - 1);
            bx += bw + bgap;
            if (ui.DrawMiniButton(Rectangle{bx, y, bw, 22.0f}, "+1", btnPlus, btnPlusHv))   SetPlayerLevel(gm, p.level + 1);
            bx += bw + bgap;
            if (ui.DrawMiniButton(Rectangle{bx, y, bw, 22.0f}, "+5", btnPlus, btnPlusHv))   SetPlayerLevel(gm, p.level + 5);
        }
        y += 25.0f;

        res.DrawTextKRFit(data.FormatText("dev.stat_gold_fmt", {std::to_string(eco.GetGold())}),
                          innerX, y + 3.0f, 168.0f, 12.5f, Color{245, 215, 110, 255});
        {
            const float bw = 73.0f;
            const float bgap = 4.0f;
            float bx = innerX + innerW - (bw * 3.0f + bgap * 2.0f);
            if (ui.DrawMiniButton(Rectangle{bx, y, bw, 22.0f}, "-1000", btnMinus, btnMinusHv))  AdjustGold(gm, -1000);
            bx += bw + bgap;
            if (ui.DrawMiniButton(Rectangle{bx, y, bw, 22.0f}, "+1000", btnPlus, btnPlusHv))    AdjustGold(gm, 1000);
            bx += bw + bgap;
            if (ui.DrawMiniButton(Rectangle{bx, y, bw, 22.0f}, "+10000", btnPlus, btnPlusHv))   AdjustGold(gm, 10000);
        }
        y += 29.0f;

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
                if (row.isKarmaGood)      AdjustKarma(gm, d, 0);
                else if (row.isKarmaEvil) AdjustKarma(gm, 0, d);
                else                      AdjustBaseStat(gm, row.statKey, d);
            };
            if (ui.DrawMiniButton(Rectangle{bx, y, sbw, 20.0f}, lblBigM, btnMinus, btnMinusHv, 11.5f))   applyDelta(-row.stepBig);
            bx += sbw + sgap;
            if (ui.DrawMiniButton(Rectangle{bx, y, sbw, 20.0f}, lblSmallM, btnMinus, btnMinusHv, 11.5f)) applyDelta(-row.stepSmall);
            bx += sbw + sgap;
            if (ui.DrawMiniButton(Rectangle{bx, y, sbw, 20.0f}, lblSmallP, btnPlus, btnPlusHv, 11.5f))   applyDelta(row.stepSmall);
            bx += sbw + sgap;
            if (ui.DrawMiniButton(Rectangle{bx, y, sbw, 20.0f}, lblBigP, btnPlus, btnPlusHv, 11.5f))     applyDelta(row.stepBig);
            y += 22.0f;
        }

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
        if (ui.DrawMiniButton(Rectangle{innerX + innerW - 54.0f, y - 2.0f, 24.0f, 17.0f}, "^", btnBg, btnHover, 11.0f)) {
            m_combatStatScroll = std::max(0, m_combatStatScroll - 1);
        }
        if (ui.DrawMiniButton(Rectangle{innerX + innerW - 26.0f, y - 2.0f, 24.0f, 17.0f}, "v", btnBg, btnHover, 11.0f)) {
            m_combatStatScroll = std::min(maxCScroll, m_combatStatScroll + 1);
        }
        y += 17.0f;

        Rectangle cListRect{innerX, y, innerW, static_cast<float>(visibleCRows) * 22.0f};
        if (ui.IsPanelInteractive("dev_panel") && CheckCollisionPointRec(GetMousePosition(), cListRect)) {
            float wheel = GetMouseWheelMove();
            if (wheel > 0.0f) m_combatStatScroll = std::max(0, m_combatStatScroll - 1);
            else if (wheel < 0.0f) m_combatStatScroll = std::min(maxCScroll, m_combatStatScroll + 1);
        }
        m_combatStatScroll = std::clamp(m_combatStatScroll, 0, maxCScroll);

        for (int vi = 0; vi < visibleCRows; ++vi) {
            int idx = m_combatStatScroll + vi;
            if (idx >= totalCRows) break;
            const auto& row = cRows[idx];
            if (vi % 2 == 0) {
                DrawRectangleRec(Rectangle{innerX, y, innerW, 21.0f}, Color{26, 30, 44, 150});
            }
            float bonus = GetCombatStatBonus(row.bonusKey);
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
            if (ui.DrawMiniButton(Rectangle{bx, y, sbw, 20.0f}, lblBigM, btnMinus, btnMinusHv, 11.0f))   AdjustCombatStat(gm, row.bonusKey, -row.stepBig);
            bx += sbw + sgap;
            if (ui.DrawMiniButton(Rectangle{bx, y, sbw, 20.0f}, lblSmallM, btnMinus, btnMinusHv, 11.0f)) AdjustCombatStat(gm, row.bonusKey, -row.stepSmall);
            bx += sbw + sgap;
            if (ui.DrawMiniButton(Rectangle{bx, y, sbw, 20.0f}, lblSmallP, btnPlus, btnPlusHv, 11.0f))   AdjustCombatStat(gm, row.bonusKey, row.stepSmall);
            bx += sbw + sgap;
            if (ui.DrawMiniButton(Rectangle{bx, y, sbw, 20.0f}, lblBigP, btnPlus, btnPlusHv, 11.0f))     AdjustCombatStat(gm, row.bonusKey, row.stepBig);
            y += 22.0f;
        }

        const float footY = box.y + box.height - 34.0f;
        const float fw = (innerW - 8.0f) / 3.0f;
        if (ui.DrawMiniButton(Rectangle{innerX, footY, fw, 26.0f}, data.GetText("dev.btn_full_heal"), btnPlus, btnPlusHv, 12.5f)) {
            ent.RevivePlayerFull();
        }
        if (ui.DrawMiniButton(Rectangle{innerX + fw + 4.0f, footY, fw, 26.0f},
                              data.GetText(m_godMode ? "dev.btn_god_on" : "dev.btn_god_off"),
                              m_godMode ? btnAccent : btnBg, m_godMode ? btnAccentHv : btnHover, 12.5f)) {
            ToggleGodMode();
        }
        if (ui.DrawMiniButton(Rectangle{innerX + (fw + 4.0f) * 2.0f, footY, fw, 26.0f},
                              data.GetText("dev.btn_reset_stats"), btnAccent, btnAccentHv, 12.5f)) {
            ResetAllStats(gm);
            gm.AddToast(data.GetText("dev.toast_stats_reset"), SKYBLUE, 2.2f);
        }
    } else if (m_tab == 1) {
        // ==================== TAB 1: SKILLS ====================
        const auto& cfg = data.GetSkillConfig();
        const float bw3 = (innerW - 8.0f) / 3.0f;
        if (ui.DrawMiniButton(Rectangle{innerX, y, bw3, 24.0f}, data.GetText("dev.btn_unlock_skills"), btnPlus, btnPlusHv, 12.0f)) {
            UnlockAllSkills(gm);
        }
        if (ui.DrawMiniButton(Rectangle{innerX + bw3 + 4.0f, y, bw3, 24.0f}, data.GetText("dev.btn_reset_skills"), btnMinus, btnMinusHv, 12.0f)) {
            ResetAllSkillsToDefault(gm);
        }
        if (ui.DrawMiniButton(Rectangle{innerX + (bw3 + 4.0f) * 2.0f, y, bw3, 24.0f}, data.GetText("dev.btn_reset_cd"), btnBg, btnHover, 12.0f)) {
            skills.ResetAllCooldowns();
        }
        y += 28.0f;

        const float bw5 = (innerW - 16.0f) / 5.0f;
        if (ui.DrawMiniButton(Rectangle{innerX, y, bw5, 22.0f}, data.GetText("dev.btn_all_tier1"), btnMinus, btnMinusHv, 11.0f)) {
            SetAllSkillsMastery(gm, 1, 0.0f);
        }
        if (ui.DrawMiniButton(Rectangle{innerX + (bw5 + 4.0f) * 1.0f, y, bw5, 22.0f}, data.GetText("dev.btn_all_tier_down"), btnMinus, btnMinusHv, 11.0f)) {
            AdjustAllSkillsTier(gm, -1);
        }
        if (ui.DrawMiniButton(Rectangle{innerX + (bw5 + 4.0f) * 2.0f, y, bw5, 22.0f}, data.GetText("dev.btn_all_tier_up"), btnPlus, btnPlusHv, 11.0f)) {
            AdjustAllSkillsTier(gm, 1);
        }
        if (ui.DrawMiniButton(Rectangle{innerX + (bw5 + 4.0f) * 3.0f, y, bw5, 22.0f}, data.GetText("dev.btn_all_100"), btnBg, btnHover, 11.0f)) {
            for (const auto& sk : data.GetAllSkills()) {
                AdjustSkillMasteryPct(gm, sk.id, 100.0f);
            }
        }
        if (ui.DrawMiniButton(Rectangle{innerX + (bw5 + 4.0f) * 4.0f, y, bw5, 22.0f}, data.GetText("dev.btn_all_geuk"), tabActive, tabActiveHv, 11.0f)) {
            UnlockAllSkills(gm);
            SetAllSkillsMastery(gm, cfg.geukseongTier, 100.0f);
        }
        y += 26.0f;

        std::string slotLbl = data.FormatText("dev.slots_fmt", {
            std::to_string(skills.GetUnlockedSlotCount()), std::to_string(skills.GetMaxSlotCount())
        });
        res.DrawTextKRFit(slotLbl, innerX, y + 3.0f, 84.0f, 11.5f, Color{238, 212, 146, 245});
        if (ui.DrawMiniButton(Rectangle{innerX + 86.0f, y, 22.0f, 20.0f}, "-", btnMinus, btnMinusHv, 12.0f)) {
            skills.SetUnlockedSlotCount(skills.GetUnlockedSlotCount() - 1);
        }
        if (ui.DrawMiniButton(Rectangle{innerX + 110.0f, y, 22.0f, 20.0f}, "+", btnPlus, btnPlusHv, 12.0f)) {
            skills.SetUnlockedSlotCount(skills.GetUnlockedSlotCount() + 1);
        }

        const char* filterKeys[5] = {
            "dev.filter_all", "dev.filter_martial", "dev.filter_dosul", "dev.filter_gyeonggong", "dev.filter_passive"
        };
        float fx = innerX + 140.0f;
        const float fwPill = (innerW - 140.0f - 12.0f) / 5.0f;
        for (int fi = 0; fi < 5; ++fi) {
            bool activeF = (m_skillFilter == fi);
            if (ui.DrawMiniButton(Rectangle{fx + fi * (fwPill + 3.0f), y, fwPill, 20.0f},
                                  data.GetText(filterKeys[fi]), activeF ? tabActive : btnBg, activeF ? tabActiveHv : btnHover, 11.0f)) {
                m_skillFilter = fi;
                m_skillScroll = 0;
            }
        }
        y += 24.0f;

        std::vector<const SkillSpec*> filtered;
        for (const auto& sk : data.GetAllSkills()) {
            bool keep = true;
            if (m_skillFilter == 1)      keep = (sk.kind == SkillKind::Active && sk.school == SkillSchool::Martial);
            else if (m_skillFilter == 2) keep = (sk.kind == SkillKind::Active && sk.school == SkillSchool::Dosul);
            else if (m_skillFilter == 3) keep = (sk.kind == SkillKind::Gyeonggong);
            else if (m_skillFilter == 4) keep = (sk.kind == SkillKind::Passive);
            if (keep) filtered.push_back(&sk);
        }

        const int visibleCards = 8;
        const int totalSkills = static_cast<int>(filtered.size());
        const int maxSkillScroll = std::max(0, totalSkills - visibleCards);
        m_skillScroll = std::clamp(m_skillScroll, 0, maxSkillScroll);

        int shownFrom = (totalSkills > 0) ? (m_skillScroll + 1) : 0;
        int shownTo = std::min(totalSkills, m_skillScroll + visibleCards);
        res.DrawTextKRFit(data.FormatText("dev.skill_count_fmt", {
            std::to_string(totalSkills), std::to_string(shownFrom), std::to_string(shownTo)
        }), innerX, y + 1.0f, innerW - 60.0f, 11.0f, Color{185, 208, 226, 230});
        if (ui.DrawMiniButton(Rectangle{innerX + innerW - 54.0f, y - 1.0f, 24.0f, 17.0f}, "^", btnBg, btnHover, 11.0f)) {
            m_skillScroll = std::max(0, m_skillScroll - 1);
        }
        if (ui.DrawMiniButton(Rectangle{innerX + innerW - 26.0f, y - 1.0f, 24.0f, 17.0f}, "v", btnBg, btnHover, 11.0f)) {
            m_skillScroll = std::min(maxSkillScroll, m_skillScroll + 1);
        }
        y += 18.0f;

        const float cardH = 44.0f;
        const float cardGap = 3.0f;
        Rectangle listRect{innerX, y, innerW, static_cast<float>(visibleCards) * (cardH + cardGap)};
        if (ui.IsPanelInteractive("dev_panel") && CheckCollisionPointRec(GetMousePosition(), listRect)) {
            float wheel = GetMouseWheelMove();
            if (wheel > 0.0f) m_skillScroll = std::max(0, m_skillScroll - 1);
            else if (wheel < 0.0f) m_skillScroll = std::min(maxSkillScroll, m_skillScroll + 1);
        }

        for (int vi = 0; vi < visibleCards; ++vi) {
            int idx = m_skillScroll + vi;
            if (idx >= totalSkills) break;
            const SkillSpec& sk = *filtered[static_cast<size_t>(idx)];
            bool unlocked = (sk.kind == SkillKind::Passive) ? skills.IsPassiveActive(sk.id) : skills.IsSkillUnlocked(sk.id);
            SkillMasteryState ms = skills.GetSkillMastery(sk.id);

            Rectangle card{innerX, y, innerW, cardH};
            DrawRectangleRounded(card, 0.12f, 4, unlocked ? Color{26, 33, 50, 225} : Color{22, 22, 30, 195});
            DrawRectangleRoundedLinesEx(card, 0.12f, 4, 1.0f,
                                        unlocked ? Color{118, 102, 68, 215} : Color{62, 62, 74, 170});

            std::string titleText = sk.name + " [" + skills.FormatSkillSchoolText(sk.school) + "]";
            res.DrawTextKRFit(titleText, card.x + 6.0f, card.y + 3.0f, card.width - 134.0f, 12.5f,
                              unlocked ? Color{248, 240, 214, 255} : Color{148, 150, 160, 220});

            if (ui.DrawMiniButton(Rectangle{card.x + card.width - 124.0f, card.y + 2.0f, 54.0f, 18.0f},
                                  data.GetText(unlocked ? "dev.skill_unlocked" : "dev.skill_locked"),
                                  unlocked ? btnPlus : Color{54, 52, 62, 235},
                                  unlocked ? btnPlusHv : Color{82, 78, 94, 245}, 11.0f)) {
                SetSkillUnlocked(gm, sk.id, !unlocked);
            }

            Rectangle eqRect{card.x + card.width - 66.0f, card.y + 2.0f, 60.0f, 18.0f};
            if (sk.kind == SkillKind::Passive) {
                DrawRectangleRounded(eqRect, 0.18f, 4, Color{48, 44, 34, 210});
                res.DrawTextKRFit(data.GetText("dev.skill_passive_tag"), eqRect.x + 4.0f, eqRect.y + 3.0f,
                                  eqRect.width - 8.0f, 10.5f, Color{228, 206, 138, 240}, 9.0f, 1);
            } else if (sk.kind == SkillKind::Gyeonggong) {
                bool eq = (skills.GetEquippedGyeonggongId() == sk.id);
                if (ui.DrawMiniButton(eqRect, data.GetText(eq ? "dev.skill_equipped_gg" : "dev.skill_equip"),
                                      eq ? Color{36, 98, 92, 245} : btnBg, eq ? Color{52, 132, 124, 250} : btnHover, 10.5f)) {
                    ToggleEquipSkill(gm, sk.id);
                }
            } else {
                int eqSlot = skills.FindEquippedSlot(sk.id);
                std::string eqLbl = (eqSlot >= 0)
                    ? data.FormatText("dev.skill_equipped_fmt", {std::to_string(eqSlot + 1)})
                    : data.GetText("dev.skill_equip");
                if (ui.DrawMiniButton(eqRect, eqLbl, eqSlot >= 0 ? Color{48, 76, 134, 245} : btnBg,
                                      eqSlot >= 0 ? Color{70, 106, 178, 250} : btnHover, 10.5f)) {
                    ToggleEquipSkill(gm, sk.id);
                }
            }

            float r2y = card.y + 23.0f;
            if (ui.DrawMiniButton(Rectangle{card.x + 6.0f, r2y, 28.0f, 18.0f}, "-1", btnMinus, btnMinusHv, 11.0f)) {
                AdjustSkillTier(gm, sk.id, -1);
            }
            std::string tierText = skills.FormatSkillTierText(ms.tier);
            Color tierCol = (ms.tier >= cfg.geukseongTier) ? GOLD
                                                           : ((ms.tier >= cfg.maxNormalTier) ? Color{245, 178, 96, 255} : Color{198, 224, 244, 250});
            res.DrawTextKRFit(tierText, card.x + 38.0f, r2y + 2.0f, 90.0f, 11.5f, tierCol, 9.5f, 1);
            if (ui.DrawMiniButton(Rectangle{card.x + 132.0f, r2y, 28.0f, 18.0f}, "+1", btnPlus, btnPlusHv, 11.0f)) {
                AdjustSkillTier(gm, sk.id, 1);
            }

            float mx = card.x + card.width - 216.0f;
            if (ui.DrawMiniButton(Rectangle{mx, r2y, 42.0f, 18.0f}, "-25%", btnMinus, btnMinusHv, 10.5f)) {
                AdjustSkillMasteryPct(gm, sk.id, -25.0f);
            }
            char pctBuf[24];
            std::snprintf(pctBuf, sizeof(pctBuf), "%3d%%", static_cast<int>(std::round(ms.masteryPct)));
            Color pctCol = (ms.masteryPct >= 99.9f) ? GOLD : Color{215, 224, 236, 245};
            res.DrawTextKRFit(pctBuf, mx + 46.0f, r2y + 2.0f, 40.0f, 11.5f, pctCol, 9.5f, 1);
            if (ui.DrawMiniButton(Rectangle{mx + 90.0f, r2y, 42.0f, 18.0f}, "+25%", btnPlus, btnPlusHv, 10.5f)) {
                AdjustSkillMasteryPct(gm, sk.id, 25.0f);
            }
            if (ui.DrawMiniButton(Rectangle{mx + 136.0f, r2y, 40.0f, 18.0f}, "100%", tabActive, tabActiveHv, 10.5f)) {
                AdjustSkillMasteryPct(gm, sk.id, 100.0f);
            }
            if (ui.DrawMiniButton(Rectangle{mx + 180.0f, r2y, 30.0f, 18.0f}, "0%", btnBg, btnHover, 10.5f)) {
                AdjustSkillMasteryPct(gm, sk.id, -100.0f);
            }

            y += cardH + cardGap;
        }
    } else {
        // ==================== TAB 2: WORLD & TOOLS ====================
        const float colW2 = (innerW - 6.0f) / 2.0f;
        const float colW3 = (innerW - 12.0f) / 3.0f;

        res.DrawTextKRFit(data.GetText("dev.sec_player"), innerX, y, innerW, 12.5f, Color{238, 212, 146, 245});
        y += 20.0f;
        if (ui.DrawMiniButton(Rectangle{innerX, y, colW3, 28.0f}, data.GetText("dev.btn_full_heal"), btnPlus, btnPlusHv, 13.0f)) {
            ent.RevivePlayerFull();
        }
        if (ui.DrawMiniButton(Rectangle{innerX + colW3 + 6.0f, y, colW3, 28.0f},
                              data.GetText(m_godMode ? "dev.btn_god_on" : "dev.btn_god_off"),
                              m_godMode ? btnAccent : btnBg, m_godMode ? btnAccentHv : btnHover, 13.0f)) {
            ToggleGodMode();
        }
        if (ui.DrawMiniButton(Rectangle{innerX + (colW3 + 6.0f) * 2.0f, y, colW3, 28.0f}, data.GetText("dev.btn_reset_cd"), btnBg, btnHover, 13.0f)) {
            skills.ResetAllCooldowns();
        }
        y += 40.0f;

        res.DrawTextKRFit(data.GetText("dev.sec_tools"), innerX, y, innerW, 12.5f, Color{238, 212, 146, 245});
        y += 20.0f;
        if (ui.DrawMiniButton(Rectangle{innerX, y, innerW, 30.0f}, data.GetText("dev.btn_hot_reload"), btnAccent, btnAccentHv, 13.5f)) {
            HotReloadBalanceData(gm);
        }
        y += 36.0f;
        if (ui.DrawMiniButton(Rectangle{innerX, y, colW2, 28.0f}, data.GetText("dev.btn_respawn"), btnBg, btnHover, 13.0f)) {
            RespawnCurrentMapEnemies(gm);
        }
        if (ui.DrawMiniButton(Rectangle{innerX + colW2 + 6.0f, y, colW2, 28.0f}, data.GetText("dev.btn_rl_debug"), btnBg, btnHover, 13.0f)) {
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
            if (ui.DrawMiniButton(r, data.GetText(kTeleports[i].key), btnBg, btnHover, 13.0f)) {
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
}

#endif // JANGBAEK_ENABLE_ADMIN_MODE

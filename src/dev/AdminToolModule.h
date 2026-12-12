#pragma once

#include <string>
#include <unordered_map>
#include <unordered_set>

class GameManager;
class UIManager;

// Completely isolated Developer/Admin Test Mode module (src/dev/).
// Compiled and linked ONLY when JANGBAEK_ENABLE_ADMIN_MODE=1 (Admin build edition).
// In Demo and Release editions, this header collapses to a zero-overhead inline no-op stub
// so zero admin code, state, or symbols exist in shipping binaries.
#ifdef JANGBAEK_ENABLE_ADMIN_MODE

class AdminToolModule {
public:
    static AdminToolModule& Get();

    AdminToolModule(const AdminToolModule&) = delete;
    AdminToolModule& operator=(const AdminToolModule&) = delete;

    // Panel & God Mode flags
    bool IsOpen() const { return m_open; }
    void SetOpen(bool open) { m_open = open; }
    void ToggleOpen() { m_open = !m_open; }

    bool IsGodMode() const { return m_godMode; }
    void SetGodMode(bool enabled) { m_godMode = enabled; }
    void ToggleGodMode() { m_godMode = !m_godMode; }

    // Per-session override state hooks (called from EntityManager / SkillManager)
    void ResetStatOverrides() { m_statBonuses.clear(); }
    void AppendStatBonusOverrides(std::unordered_map<std::string, float>& combinedBonus) const;
    float GetCombatStatBonus(const std::string& statKey) const;

    void ClearLockedSkills() { m_lockedSkills.clear(); }
    void ClearLockedSkill(const std::string& skillId) { m_lockedSkills.erase(skillId); }
    bool IsSkillForceLocked(const std::string& skillId) const { return m_lockedSkills.count(skillId) > 0; }

    // Hotkeys (F9 RL Debug, F10 Admin Console, F11 Live JSON/RL Hot-Reload)
    void HandleHotkeys(GameManager& gm);
    bool HotReloadBalanceData(GameManager& gm);

    // Player Stats, Level, Karma, Gold & Map Enemy Admin APIs
    void SetPlayerLevel(GameManager& gm, int newLevel);
    void AdjustBaseStat(GameManager& gm, const std::string& statKey, int delta);
    void AdjustKarma(GameManager& gm, int goodDelta, int evilDelta);
    void AdjustCombatStat(GameManager& gm, const std::string& statKey, float delta);
    void ResetAllStats(GameManager& gm);
    void AdjustGold(GameManager& gm, int delta);
    void RespawnCurrentMapEnemies(GameManager& gm);

    // Skill Unlock/Lock, Mastery Tier/Pct & Quick-Equip Admin APIs
    bool SetSkillUnlocked(GameManager& gm, const std::string& skillId, bool unlocked);
    void UnlockAllSkills(GameManager& gm);
    bool AdjustSkillTier(GameManager& gm, const std::string& skillId, int deltaTier);
    bool AdjustSkillMasteryPct(GameManager& gm, const std::string& skillId, float deltaPct);
    void SetAllSkillsMastery(GameManager& gm, int tier, float masteryPct);
    void AdjustAllSkillsTier(GameManager& gm, int deltaTier);
    void ResetAllSkillsToDefault(GameManager& gm);
    bool ToggleEquipSkill(GameManager& gm, const std::string& skillId);

    // 3-Tab Draggable Admin Console UI
    bool IsMouseOverPanel(const UIManager& ui) const;
    void RenderPanel(GameManager& gm);

private:
    AdminToolModule() = default;

    bool m_open = false;
    bool m_godMode = false;
    std::unordered_map<std::string, float> m_statBonuses;
    std::unordered_set<std::string> m_lockedSkills;

    int m_tab = 0; // 0=Stats, 1=Skills, 2=World/Tools
    int m_combatStatScroll = 0;
    int m_skillFilter = 0; // 0=All, 1=Martial, 2=Dosul, 3=Gyeonggong, 4=Passive
    int m_skillScroll = 0;
};

#else

class AdminToolModule {
public:
    static AdminToolModule& Get() {
        static AdminToolModule s_stub;
        return s_stub;
    }

    constexpr bool IsOpen() const { return false; }
    void SetOpen(bool) {}
    void ToggleOpen() {}

    constexpr bool IsGodMode() const { return false; }
    void SetGodMode(bool) {}
    void ToggleGodMode() {}

    void ResetStatOverrides() {}
    void AppendStatBonusOverrides(std::unordered_map<std::string, float>&) const {}
    constexpr float GetCombatStatBonus(const std::string&) const { return 0.0f; }

    void ClearLockedSkills() {}
    void ClearLockedSkill(const std::string&) {}
    constexpr bool IsSkillForceLocked(const std::string&) const { return false; }

    void HandleHotkeys(GameManager&) {}
    constexpr bool HotReloadBalanceData(GameManager&) { return false; }

    constexpr bool IsMouseOverPanel(const UIManager&) const { return false; }
    void RenderPanel(GameManager&) {}
};

#endif

#pragma once

#include "core/IManager.h"
#include "core/Types.h"
#include <nlohmann/json.hpp>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// Data-Driven Composite + Atomic Effect Registry Skill System.
// Designers compose new skills purely in data/skills.json using registered atomic effect handlers
// (damage_aoe, damage_target, stun, heal, shield, buff_stat, dash_impulse, spawn_projectile, spawn_zone, vfx, restore_resource).
// Supports resource costs (MP / Energy / HP) and dynamically expandable equip slots (default 3, max 10).
class SkillManager : public IManager {
public:
    using SkillEffectHandler = std::function<void(const SkillEffectSpec&, const SkillExecContext&)>;

    const char* GetName() const override { return "SkillManager"; }
    bool Init() override;
    void Update(float dt) override;
    void Render() override {}
    void Shutdown() override;

    void Reset();
    void RegisterEffectHandler(const std::string& effectType, SkillEffectHandler handler);
    bool HasEffectHandler(const std::string& effectType) const;
    void ExecuteEffects(const std::vector<SkillEffectSpec>& effects, const SkillExecContext& ctx);

    // Skill unlocking & expandable equip slots (default 3, max 10)
    void RefreshUnlocksForLevel(int playerLevel, bool showToast = false);
    bool UnlockSkill(const std::string& skillId, bool showToast = false);
    bool IsSkillUnlocked(const std::string& skillId) const;
    const std::vector<std::string>& GetUnlockedSkillIds() const { return m_unlockedSkills; }

    int GetUnlockedSlotCount() const { return m_unlockedSlotCount; }
    int GetMaxSlotCount() const;
    int GetSlotExpandGoldCost() const;
    bool ExpandEquipSlot(bool spendGold = true, bool showToast = true);
    bool SetUnlockedSlotCount(int count);

    bool EquipSkill(int slotIdx, const std::string& skillId, bool showToast = false);
    bool UnequipSlot(int slotIdx);
    const std::string& GetEquippedSkillId(int slotIdx) const;
    int FindEquippedSlot(const std::string& skillId) const;
    float GetSlotCooldown(int slotIdx) const;

    // Dedicated Gyeonggong (경공) movement skill slot (separate from 1..0 active combat slots)
    bool EquipGyeonggong(const std::string& skillId, bool showToast = false);
    bool UnequipGyeonggong();
    const std::string& GetEquippedGyeonggongId() const { return m_equippedGyeonggongId; }
    float GetGyeonggongCooldown() const { return m_gyeonggongCooldown; }
    bool TryCastGyeonggong(bool ignoreCooldown = false);

    // Resource cost & casting (Active skills — including Casting/Channeling with stun cancel)
    bool CanPayCost(const SkillSpec& spec) const;
    bool TryCastSlot(int slotIdx);
    bool TryCastSkillById(const std::string& skillId, bool ignoreCooldown = false);
    bool CastSkillFromItem(const std::string& skillId);
    bool ExecuteMirrorSkill(const std::string& skillId, Vector2 origin, Vector2 dir, int mirrorAtk, float mirrorDosulMult);
    std::string FormatSkillCostText(const SkillSpec& spec) const;

    bool IsCasting() const { return m_activeCast.active; }
    const ActiveSkillCastState& GetActiveCast() const { return m_activeCast; }
    float GetCastProgress() const;
    bool IsCastMoveLocked() const;
    bool CancelActiveCast(bool dueToStun = false, bool showFeedback = true);
    void OnPlayerStunned();

    // Mastery Tier System (1성..12성 대성, 극성) & System Breakthrough Quests
    SkillMasteryState GetSkillMastery(const std::string& skillId) const;
    void SetSkillMastery(const std::string& skillId, int tier, float masteryPct, int peakStage = 0);
    bool AddSkillMastery(const std::string& skillId, float deltaPct, bool showToast = true);
    bool IsBreakthroughReady(const std::string& skillId) const;
    bool CanStartBreakthrough(const std::string& skillId, std::string* outBlockReason = nullptr) const;
    bool CompleteSkillBreakthrough(const std::string& skillId, int highestStageCleared);
    std::vector<SystemBreakthroughQuest> GetAvailableBreakthroughQuests() const;
    float GetSkillPerformanceMultiplier(const std::string& skillId) const;
    std::string FormatSkillTierText(int tier) const;

    // Passive skills (always-on stat bonuses + conditional combat triggers)
    bool IsPassiveActive(const std::string& skillId) const;
    std::unordered_map<std::string, float> GetPassiveBonusStats() const;
    float GetPassiveCooldown(const std::string& skillId) const;
    void ResetPassiveCooldowns();
    void ResetAllCooldowns();
    void UnlockAllSkills();
    bool DevSetSkillUnlocked(const std::string& skillId, bool unlocked);
    bool DevAdjustSkillTier(const std::string& skillId, int deltaTier);
    bool DevAdjustSkillMasteryPct(const std::string& skillId, float deltaPct);
    void DevSetAllSkillsMastery(int tier, float masteryPct);
    void DevAdjustAllSkillsTier(int deltaTier);
    void DevResetAllSkillsToDefault();
    bool DevToggleEquipSkill(const std::string& skillId);
    int TriggerPassiveEvent(PassiveTrigger trigger, Vector2 eventPos, int hitMonsterId = -1, bool hitBoss = false);
    std::string FormatSkillSchoolText(SkillSchool school) const;
    std::string FormatPassiveTriggerText(const SkillSpec& spec) const;

    // Memento / Snapshot serialization
    nlohmann::json Serialize() const;
    void Deserialize(const nlohmann::json& j);

private:
    void RegisterBuiltinEffects();
    bool StartSkillCast(const SkillSpec& spec, int slotIdx, bool ignoreCooldown);
    bool CompleteSkillExecution(const SkillSpec& spec, int slotIdx, bool ignoreCooldown);
    bool DeductCost(const SkillSpec& spec, bool showToast);
    void ShowInsufficientCostFeedback(const SkillSpec& spec) const;
    void RecordSkillCastMastery(const SkillSpec& spec);

    // Atomic Effect Handlers
    void HandleDamageAoe(const SkillEffectSpec& ef, const SkillExecContext& ctx);
    void HandleDamageTarget(const SkillEffectSpec& ef, const SkillExecContext& ctx);
    void HandleStun(const SkillEffectSpec& ef, const SkillExecContext& ctx);
    void HandleHeal(const SkillEffectSpec& ef, const SkillExecContext& ctx);
    void HandleShield(const SkillEffectSpec& ef, const SkillExecContext& ctx);
    void HandleBuffStat(const SkillEffectSpec& ef, const SkillExecContext& ctx);
    void HandleDashImpulse(const SkillEffectSpec& ef, const SkillExecContext& ctx);
    void HandleSpawnProjectile(const SkillEffectSpec& ef, const SkillExecContext& ctx);
    void HandleSpawnZone(const SkillEffectSpec& ef, const SkillExecContext& ctx);
    void HandleVfx(const SkillEffectSpec& ef, const SkillExecContext& ctx);
    void HandleRestoreResource(const SkillEffectSpec& ef, const SkillExecContext& ctx);
    void HandleDisguise(const SkillEffectSpec& ef, const SkillExecContext& ctx);
    void HandleThunderRiteStrike(const SkillEffectSpec& ef, const SkillExecContext& ctx);

    std::unordered_map<std::string, SkillEffectHandler> m_effectRegistry;
    int m_unlockedSlotCount = 3;
    std::vector<std::string> m_equippedSlots;
    std::vector<float> m_slotCooldowns;
    std::string m_equippedGyeonggongId;
    float m_gyeonggongCooldown = 0.0f;
    std::vector<std::string> m_unlockedSkills;
    std::unordered_set<std::string> m_devLockedSkills;
    std::unordered_map<std::string, float> m_passiveCooldowns;
    std::unordered_map<std::string, SkillMasteryState> m_mastery;
    ActiveSkillCastState m_activeCast;
    bool m_inPassiveTrigger = false;
};

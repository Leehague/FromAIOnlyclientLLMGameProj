#include "managers/SkillManager.h"
#include "managers/DataManager.h"
#include "managers/EntityManager.h"
#include "managers/CombatManager.h"
#include "managers/EconomyManager.h"
#include "managers/InputManager.h"
#include "managers/ResourceManager.h"
#include "managers/SaveManager.h"
#include "managers/UIManager.h"
#include "managers/AudioManager.h"
#include "core/GameManager.h"

#include <algorithm>
#include <cmath>
#include <iostream>

static float Dist2(Vector2 a, Vector2 b) {
    float dx = a.x - b.x;
    float dy = a.y - b.y;
    return dx * dx + dy * dy;
}

static Vector2 SafeNorm(Vector2 v) {
    float len = std::sqrt(v.x * v.x + v.y * v.y);
    if (len < 0.0001f) return Vector2{0.0f, 1.0f};
    return Vector2{v.x / len, v.y / len};
}

static bool IsInsideCone(Vector2 origin, Vector2 dir, Vector2 targetPos, float radius, float coneAngleDeg) {
    Vector2 diff{targetPos.x - origin.x, targetPos.y - origin.y};
    float d2 = diff.x * diff.x + diff.y * diff.y;
    if (d2 > radius * radius) return false;
    if (d2 < 1.0f) return true;
    Vector2 nd = SafeNorm(dir);
    Vector2 nt = SafeNorm(diff);
    float dot = nd.x * nt.x + nd.y * nt.y;
    float halfRad = (coneAngleDeg * 0.5f) * (PI / 180.0f);
    return dot >= std::cos(halfRad);
}

static void PlaySkillExecutionSfx(const SkillSpec& spec) {
    bool hasProjectile = false;
    bool hasShield = false;
    bool hasThunderRite = false;
    for (const auto& ef : spec.effects) {
        if (ef.type == "spawn_projectile") hasProjectile = true;
        else if (ef.type == "shield") hasShield = true;
        else if (ef.type == "thunder_rite_strike") hasThunderRite = true;
    }
    if (hasThunderRite) {
        // HandleThunderRiteStrike triggers execSfxId directly per bolt impact
        return;
    }
    auto& audio = GameManager::Get().Audio();
    if (!spec.execSfxId.empty()) {
        if (audio.PlaySfx(spec.execSfxId)) return;
    }
    if (hasProjectile) {
        audio.PlaySfx("sfx_fireball_cast");
    } else if (hasShield) {
        audio.PlaySfx("sfx_shield_up");
    } else if (spec.school == SkillSchool::Dosul) {
        audio.PlaySfx("sfx_dosul_cast");
    } else if (spec.castAnim != "meditate") {
        audio.PlaySfx("sfx_sword_slash");
    }
}

bool SkillManager::Init() {
    RegisterBuiltinEffects();
    Reset();
    return true;
}

void SkillManager::Shutdown() {
    m_effectRegistry.clear();
    m_equippedSlots.clear();
    m_slotCooldowns.clear();
    m_equippedGyeonggongId.clear();
    m_gyeonggongCooldown = 0.0f;
    m_unlockedSkills.clear();
    m_devLockedSkills.clear();
    m_passiveCooldowns.clear();
    m_mastery.clear();
    m_activeCast = ActiveSkillCastState{};
    m_inPassiveTrigger = false;
}

void SkillManager::RegisterEffectHandler(const std::string& effectType, SkillEffectHandler handler) {
    m_effectRegistry[effectType] = std::move(handler);
}

bool SkillManager::HasEffectHandler(const std::string& effectType) const {
    return m_effectRegistry.find(effectType) != m_effectRegistry.end();
}

void SkillManager::RegisterBuiltinEffects() {
    m_effectRegistry.clear();
    RegisterEffectHandler("damage_aoe",       [this](const SkillEffectSpec& e, const SkillExecContext& c) { HandleDamageAoe(e, c); });
    RegisterEffectHandler("damage_target",    [this](const SkillEffectSpec& e, const SkillExecContext& c) { HandleDamageTarget(e, c); });
    RegisterEffectHandler("stun",             [this](const SkillEffectSpec& e, const SkillExecContext& c) { HandleStun(e, c); });
    RegisterEffectHandler("heal",             [this](const SkillEffectSpec& e, const SkillExecContext& c) { HandleHeal(e, c); });
    RegisterEffectHandler("shield",           [this](const SkillEffectSpec& e, const SkillExecContext& c) { HandleShield(e, c); });
    RegisterEffectHandler("buff_stat",        [this](const SkillEffectSpec& e, const SkillExecContext& c) { HandleBuffStat(e, c); });
    RegisterEffectHandler("dash_impulse",     [this](const SkillEffectSpec& e, const SkillExecContext& c) { HandleDashImpulse(e, c); });
    RegisterEffectHandler("spawn_projectile", [this](const SkillEffectSpec& e, const SkillExecContext& c) { HandleSpawnProjectile(e, c); });
    RegisterEffectHandler("spawn_zone",       [this](const SkillEffectSpec& e, const SkillExecContext& c) { HandleSpawnZone(e, c); });
    RegisterEffectHandler("vfx",              [this](const SkillEffectSpec& e, const SkillExecContext& c) { HandleVfx(e, c); });
    RegisterEffectHandler("restore_resource", [this](const SkillEffectSpec& e, const SkillExecContext& c) { HandleRestoreResource(e, c); });
    RegisterEffectHandler("disguise",         [this](const SkillEffectSpec& e, const SkillExecContext& c) { HandleDisguise(e, c); });
    RegisterEffectHandler("thunder_rite_strike", [this](const SkillEffectSpec& e, const SkillExecContext& c) { HandleThunderRiteStrike(e, c); });
}

void SkillManager::Reset() {
    const auto& data = GameManager::Get().Data();
    const auto& cfg = data.GetSkillConfig();

    m_unlockedSlotCount = std::clamp(cfg.defaultEquipSlots, 1, std::clamp(cfg.maxEquipSlots, 1, 10));
    m_equippedSlots.assign(static_cast<size_t>(m_unlockedSlotCount), "");
    m_slotCooldowns.assign(static_cast<size_t>(m_unlockedSlotCount), 0.0f);
    m_equippedGyeonggongId.clear();
    m_gyeonggongCooldown = 0.0f;
    m_unlockedSkills.clear();
    m_devLockedSkills.clear();
    m_passiveCooldowns.clear();
    m_mastery.clear();
    m_activeCast = ActiveSkillCastState{};
    m_inPassiveTrigger = false;

    int startLvl = data.GetPlayerSpec().startLevel;
    RefreshUnlocksForLevel(startLvl, false);

    for (size_t i = 0; i < cfg.defaultEquipped.size() && i < m_equippedSlots.size(); ++i) {
        const std::string& sid = cfg.defaultEquipped[i];
        const SkillSpec* spec = data.GetSkillSpec(sid);
        if (spec && spec->kind == SkillKind::Active) {
            UnlockSkill(sid, false);
            m_equippedSlots[i] = sid;
        }
    }
    if (!cfg.defaultGyeonggong.empty()) {
        const SkillSpec* gspec = data.GetSkillSpec(cfg.defaultGyeonggong);
        if (gspec && gspec->kind == SkillKind::Gyeonggong) {
            UnlockSkill(cfg.defaultGyeonggong, false);
            m_equippedGyeonggongId = cfg.defaultGyeonggong;
        }
    }
    GameManager::Get().Entities().RecalculatePlayerStats();
}

int SkillManager::GetMaxSlotCount() const {
    return std::clamp(GameManager::Get().Data().GetSkillConfig().maxEquipSlots, 1, 10);
}

int SkillManager::GetSlotExpandGoldCost() const {
    return GameManager::Get().Data().GetSkillConfig().slotExpandGoldCost;
}

void SkillManager::RefreshUnlocksForLevel(int playerLevel, bool showToast) {
    const auto& data = GameManager::Get().Data();
    for (const auto& s : data.GetAllSkills()) {
        if (s.unlockLevel <= playerLevel) {
            UnlockSkill(s.id, showToast);
        }
    }
}

bool SkillManager::UnlockSkill(const std::string& skillId, bool showToast) {
    const auto& data = GameManager::Get().Data();
    const SkillSpec* spec = data.GetSkillSpec(skillId);
    if (!spec) return false;
    m_devLockedSkills.erase(skillId);
    if (IsSkillUnlocked(skillId)) return false;

    m_unlockedSkills.push_back(skillId);
    if (m_mastery.find(skillId) == m_mastery.end()) {
        m_mastery[skillId] = SkillMasteryState{};
    }
    if (spec->school == SkillSchool::Dosul) {
        GameManager::Get().Entities().UnlockKarmaIfNeeded();
    }
    if (spec->kind == SkillKind::Passive && !spec->passiveBonusStats.empty()) {
        GameManager::Get().Entities().RecalculatePlayerStats();
    }
    if (showToast) {
        const char* toastKey = "toast.skill_unlocked";
        Color toastCol = SKYBLUE;
        if (spec->kind == SkillKind::Passive) {
            toastKey = "toast.passive_unlocked";
            toastCol = GOLD;
        } else if (spec->kind == SkillKind::Gyeonggong) {
            toastKey = "toast.gyeonggong_unlocked";
            toastCol = Color{130, 240, 215, 255};
        }
        GameManager::Get().AddToast(data.FormatText(toastKey, {spec->name}), toastCol, 3.2f);
    }
    return true;
}

bool SkillManager::IsSkillUnlocked(const std::string& skillId) const {
    return std::find(m_unlockedSkills.begin(), m_unlockedSkills.end(), skillId) != m_unlockedSkills.end();
}

bool SkillManager::SetUnlockedSlotCount(int count) {
    int maxSlots = GetMaxSlotCount();
    int clamped = std::clamp(count, 1, maxSlots);
    m_unlockedSlotCount = clamped;
    m_equippedSlots.resize(static_cast<size_t>(m_unlockedSlotCount), "");
    m_slotCooldowns.resize(static_cast<size_t>(m_unlockedSlotCount), 0.0f);
    return true;
}

bool SkillManager::ExpandEquipSlot(bool spendGold, bool showToast) {
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    int maxSlots = GetMaxSlotCount();

    if (m_unlockedSlotCount >= maxSlots) {
        if (showToast) {
            gm.AddToast(data.FormatText("toast.skill_slot_max", {std::to_string(maxSlots)}), ORANGE, 2.2f);
        }
        return false;
    }

    int cost = GetSlotExpandGoldCost();
    if (spendGold && cost > 0) {
        if (gm.Economy().GetGold() < cost) {
            if (showToast) {
                gm.AddToast(data.FormatText("toast.gold_insufficient", {std::to_string(cost)}), RED, 2.2f);
            }
            return false;
        }
        gm.Economy().AddGold(-cost);
    }

    SetUnlockedSlotCount(m_unlockedSlotCount + 1);
    if (showToast) {
        gm.AddToast(data.FormatText("toast.skill_slot_expanded", {
            std::to_string(m_unlockedSlotCount), std::to_string(maxSlots)
        }), GOLD, 2.8f);
    }
    gm.Save().TriggerAutoSave();
    return true;
}

bool SkillManager::EquipSkill(int slotIdx, const std::string& skillId, bool showToast) {
    if (slotIdx < 0 || slotIdx >= m_unlockedSlotCount) return false;
    const auto& data = GameManager::Get().Data();
    const SkillSpec* spec = data.GetSkillSpec(skillId);
    if (!spec || spec->kind != SkillKind::Active || !IsSkillUnlocked(skillId)) return false;

    int existingSlot = FindEquippedSlot(skillId);
    if (existingSlot == slotIdx) return true;

    // Auto-swap if already equipped in another slot
    if (existingSlot >= 0) {
        std::swap(m_equippedSlots[static_cast<size_t>(existingSlot)], m_equippedSlots[static_cast<size_t>(slotIdx)]);
        std::swap(m_slotCooldowns[static_cast<size_t>(existingSlot)], m_slotCooldowns[static_cast<size_t>(slotIdx)]);
    } else {
        m_equippedSlots[static_cast<size_t>(slotIdx)] = skillId;
        m_slotCooldowns[static_cast<size_t>(slotIdx)] = 0.0f;
    }

    if (showToast) {
        GameManager::Get().AddToast(data.FormatText("toast.skill_equipped", {
            std::to_string(slotIdx + 1), spec->name
        }), LIME, 2.0f);
    }
    GameManager::Get().Save().TriggerAutoSave();
    return true;
}

bool SkillManager::UnequipSlot(int slotIdx) {
    if (slotIdx < 0 || slotIdx >= m_unlockedSlotCount) return false;
    m_equippedSlots[static_cast<size_t>(slotIdx)].clear();
    m_slotCooldowns[static_cast<size_t>(slotIdx)] = 0.0f;
    GameManager::Get().Save().TriggerAutoSave();
    return true;
}

const std::string& SkillManager::GetEquippedSkillId(int slotIdx) const {
    static const std::string kEmpty;
    if (slotIdx < 0 || slotIdx >= static_cast<int>(m_equippedSlots.size())) return kEmpty;
    return m_equippedSlots[static_cast<size_t>(slotIdx)];
}

int SkillManager::FindEquippedSlot(const std::string& skillId) const {
    for (size_t i = 0; i < m_equippedSlots.size(); ++i) {
        if (m_equippedSlots[i] == skillId) return static_cast<int>(i);
    }
    return -1;
}

float SkillManager::GetSlotCooldown(int slotIdx) const {
    if (slotIdx < 0 || slotIdx >= static_cast<int>(m_slotCooldowns.size())) return 0.0f;
    return m_slotCooldowns[static_cast<size_t>(slotIdx)];
}

bool SkillManager::EquipGyeonggong(const std::string& skillId, bool showToast) {
    const auto& data = GameManager::Get().Data();
    const SkillSpec* spec = data.GetSkillSpec(skillId);
    if (!spec || spec->kind != SkillKind::Gyeonggong || !IsSkillUnlocked(skillId)) return false;
    if (m_equippedGyeonggongId == skillId) return true;

    m_equippedGyeonggongId = skillId;
    m_gyeonggongCooldown = 0.0f;
    if (showToast) {
        GameManager::Get().AddToast(data.FormatText("toast.gyeonggong_equipped", {spec->name}),
                                    Color{130, 240, 215, 255}, 2.2f);
    }
    GameManager::Get().Save().TriggerAutoSave();
    return true;
}

bool SkillManager::UnequipGyeonggong() {
    m_equippedGyeonggongId.clear();
    m_gyeonggongCooldown = 0.0f;
    GameManager::Get().Save().TriggerAutoSave();
    return true;
}

bool SkillManager::TryCastGyeonggong(bool ignoreCooldown) {
    if (m_equippedGyeonggongId.empty()) return false;
    if (!ignoreCooldown && m_gyeonggongCooldown > 0.0f) return false;

    const SkillSpec* spec = GameManager::Get().Data().GetSkillSpec(m_equippedGyeonggongId);
    if (!spec || spec->kind != SkillKind::Gyeonggong) return false;

    auto& ent = GameManager::Get().Entities();
    auto& player = ent.GetPlayerMutable();
    if (player.hp <= 0) return false;
    if (player.status.IsStunned()) {
        GameManager::Get().AddToast(GameManager::Get().Data().GetText("toast.skill_stunned"), ORANGE, 1.6f);
        return false;
    }

    if (!DeductCost(*spec, true)) return false;

    m_gyeonggongCooldown = spec->cooldown;

    // Gyeonggong glides along current facing direction without forcing an attack swing animation
    SkillExecContext ctx;
    ctx.origin = player.pos;
    ctx.direction = SafeNorm(player.facingVec);
    float perfMult = GetSkillPerformanceMultiplier(spec->id);
    ctx.casterAtk = std::max(1, static_cast<int>(std::round(static_cast<float>(ent.GetEffectivePlayerAtk()) * player.skillPowerMult * perfMult)));
    ctx.fromPlayer = true;
    ExecuteEffects(spec->effects, ctx);
    GameManager::Get().Audio().PlaySfx("sfx_gyeonggong_dash");
    RecordSkillCastMastery(*spec);
    return true;
}

bool SkillManager::CanPayCost(const SkillSpec& spec) const {
    const auto& player = GameManager::Get().Entities().GetPlayer();
    const float needMp = spec.GetTotalCostAmount(SkillCostType::Mp);
    const float needEnergy = spec.GetTotalCostAmount(SkillCostType::Energy);
    const int needHp = static_cast<int>(std::round(spec.GetTotalCostAmount(SkillCostType::Hp)));

    if (needMp > 0.0f && player.mp < needMp) return false;
    if (needEnergy > 0.0f && player.energy < needEnergy) return false;
    if (needHp > 0 && player.hp <= needHp) return false; // Cannot self-kill with HP cost
    return true;
}

void SkillManager::ShowInsufficientCostFeedback(const SkillSpec& spec) const {
    const auto& data = GameManager::Get().Data();
    const auto& player = GameManager::Get().Entities().GetPlayer();
    const float needMp = spec.GetTotalCostAmount(SkillCostType::Mp);
    const float needEnergy = spec.GetTotalCostAmount(SkillCostType::Energy);
    const int needHp = static_cast<int>(std::round(spec.GetTotalCostAmount(SkillCostType::Hp)));

    if (needMp > 0.0f && player.mp < needMp) {
        GameManager::Get().AddToast(
            data.FormatText("toast.skill_insufficient_mp", {std::to_string(static_cast<int>(std::round(needMp)))}),
            SKYBLUE, 1.8f);
        return;
    }
    if (needEnergy > 0.0f && player.energy < needEnergy) {
        GameManager::Get().AddToast(
            data.FormatText("toast.skill_insufficient_energy", {std::to_string(static_cast<int>(std::round(needEnergy)))}),
            GOLD, 1.8f);
        return;
    }
    if (needHp > 0 && player.hp <= needHp) {
        GameManager::Get().AddToast(data.GetText("toast.skill_insufficient_hp"), RED, 1.8f);
        return;
    }
}

bool SkillManager::DeductCost(const SkillSpec& spec, bool showToast) {
    if (!CanPayCost(spec)) {
        if (showToast) ShowInsufficientCostFeedback(spec);
        return false;
    }
    auto& player = GameManager::Get().Entities().GetPlayerMutable();
    const float needMp = spec.GetTotalCostAmount(SkillCostType::Mp);
    const float needEnergy = spec.GetTotalCostAmount(SkillCostType::Energy);
    const int needHp = static_cast<int>(std::round(spec.GetTotalCostAmount(SkillCostType::Hp)));

    if (needMp > 0.0f) player.mp = std::max(0.0f, player.mp - needMp);
    if (needEnergy > 0.0f) player.energy = std::max(0.0f, player.energy - needEnergy);
    if (needHp > 0) player.hp = std::max(1, player.hp - needHp);
    return true;
}

std::string SkillManager::FormatSkillCostText(const SkillSpec& spec) const {
    const auto& data = GameManager::Get().Data();
    auto fmtSec = [](float sec) {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "%.1f", sec);
        return std::string(buf);
    };

    std::vector<std::string> parts;
    const float needMp = spec.GetTotalCostAmount(SkillCostType::Mp);
    const float needEnergy = spec.GetTotalCostAmount(SkillCostType::Energy);
    const int needHp = static_cast<int>(std::round(spec.GetTotalCostAmount(SkillCostType::Hp)));
    const float effCast = spec.GetEffectiveCastTime();

    if (needMp > 0.0f) {
        parts.push_back(data.FormatText("skill.cost_mp_fmt", {std::to_string(static_cast<int>(std::round(needMp)))}));
    }
    if (needEnergy > 0.0f) {
        parts.push_back(data.FormatText("skill.cost_energy_fmt", {std::to_string(static_cast<int>(std::round(needEnergy)))}));
    }
    if (needHp > 0) {
        parts.push_back(data.FormatText("skill.cost_hp_fmt", {std::to_string(needHp)}));
    }
    if (effCast > 0.0f) {
        parts.push_back(data.FormatText("skill.cost_cast_fmt", {fmtSec(effCast)}));
    }

    if (parts.empty()) {
        return data.GetText("skill.cost_none");
    }
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) out += " + ";
        out += parts[i];
    }
    return out;
}

static void TriggerSkillCastVisuals(PlayerEntity& player, const PlayerSpec& pSpec, const SkillSpec& spec, bool playCastAnim) {
    if (playCastAnim) {
        if (spec.school == SkillSchool::Dosul) {
            float dur = std::max(0.1f, pSpec.anim.dosulDuration);
            player.dosulCastTimer = dur;
            player.dosulCastDurationTotal = dur;
            player.attackTimer = 0.0f;
            player.attackHitApplied = true;
            player.animState = AnimState::DosulCast;
            player.animFrame = 0;
            player.animTimer = 0.0f;
        } else {
            player.dosulCastTimer = 0.0f;
            player.attackTimer = pSpec.attackDuration;
            player.attackHitApplied = true;
            player.animState = AnimState::Attack;
            player.animFrame = 0;
            player.animTimer = 0.0f;
        }
    }

    if (!spec.castGlyph.empty()) {
        GameManager::Get().Resources().EnsureGlyphsForText(spec.castGlyph);
        player.dosulHaloGlyph = spec.castGlyph;
        player.dosulHaloColor = spec.castHaloColor;
        player.dosulGlyphColor = spec.castGlyphColor;
        player.dosulHaloDurationTotal = std::max(0.15f, spec.castHaloDuration);
        player.dosulHaloTimer = player.dosulHaloDurationTotal;
    }
}

static SkillExecContext BuildSkillExecContext(const SkillSpec& spec, const EntityManager& ent,
                                              const SkillManager& skills,
                                              Vector2 origin, int hitMonsterId = -1, bool hitBoss = false) {
    const auto& player = ent.GetPlayer();
    const auto& pSpec = GameManager::Get().Data().GetPlayerSpec();
    bool isDosul = (spec.school == SkillSchool::Dosul);
    float perfMult = skills.GetSkillPerformanceMultiplier(spec.id);
    float powerMult = (isDosul ? player.dosulPowerMult : player.skillPowerMult) * perfMult;

    SkillExecContext ctx;
    ctx.origin = origin;
    ctx.direction = SafeNorm(player.facingVec);
    ctx.casterAtk = std::max(1, static_cast<int>(std::round(static_cast<float>(ent.GetEffectivePlayerAtk()) * powerMult)));
    ctx.dosulEffectMult = isDosul
        ? ((1.0f + static_cast<float>(player.totalDoryeok) * pSpec.doryeokDosulPowerPctPerPoint * 0.01f) * perfMult)
        : perfMult;
    ctx.fromPlayer = true;
    ctx.hitMonsterId = hitMonsterId;
    ctx.hitBoss = hitBoss;
    ctx.skillId = spec.id;
    ctx.masteryTier = skills.GetSkillMastery(spec.id).tier;
    ctx.casterGoodKarma = player.goodKarma;
    ctx.execSfxId = spec.execSfxId;
    return ctx;
}

SkillMasteryState SkillManager::GetSkillMastery(const std::string& skillId) const {
    auto it = m_mastery.find(skillId);
    return (it != m_mastery.end()) ? it->second : SkillMasteryState{};
}

void SkillManager::SetSkillMastery(const std::string& skillId, int tier, float masteryPct, int peakStage) {
    const auto& cfg = GameManager::Get().Data().GetSkillConfig();
    SkillMasteryState& st = m_mastery[skillId];
    st.tier = std::clamp(tier, 1, cfg.geukseongTier);
    st.masteryPct = (st.tier >= cfg.geukseongTier) ? 100.0f : std::clamp(masteryPct, 0.0f, 100.0f);
    st.peakTrialStage = std::max(0, peakStage);
    GameManager::Get().Entities().RecalculatePlayerStats();
}

bool SkillManager::AddSkillMastery(const std::string& skillId, float deltaPct, bool showToast) {
    if (skillId.empty() || deltaPct <= 0.0f) return false;
    const auto& data = GameManager::Get().Data();
    const SkillSpec* spec = data.GetSkillSpec(skillId);
    if (!spec) return false;
    const auto& cfg = data.GetSkillConfig();

    SkillMasteryState& st = m_mastery[skillId];
    if (st.tier >= cfg.geukseongTier) {
        st.masteryPct = 100.0f;
        return false;
    }
    bool wasReady = (st.masteryPct >= 99.999f);
    st.masteryPct = std::min(100.0f, st.masteryPct + deltaPct);
    if (!wasReady && st.masteryPct >= 99.999f) {
        st.masteryPct = 100.0f;
        if (showToast) {
            GameManager::Get().AddToast(
                data.FormatText("toast.breakthrough_ready", {spec->name, FormatSkillTierText(st.tier)}),
                GOLD, 3.8f);
        }
    }
    return true;
}

void SkillManager::RecordSkillCastMastery(const SkillSpec& spec) {
    AddSkillMastery(spec.id, spec.masteryGainPerCast, true);
    if (!spec.basePassiveId.empty()) {
        // Base passive rises more slowly when using its linked active skill
        AddSkillMastery(spec.basePassiveId, spec.passiveMasteryGainPerCast, true);
    }
}

bool SkillManager::IsBreakthroughReady(const std::string& skillId) const {
    const auto& cfg = GameManager::Get().Data().GetSkillConfig();
    SkillMasteryState st = GetSkillMastery(skillId);
    return (st.tier < cfg.geukseongTier && st.masteryPct >= 99.999f);
}

bool SkillManager::CanStartBreakthrough(const std::string& skillId, std::string* outBlockReason) const {
    const auto& data = GameManager::Get().Data();
    const auto& cfg = data.GetSkillConfig();
    const SkillSpec* spec = data.GetSkillSpec(skillId);
    if (!spec) return false;
    SkillMasteryState st = GetSkillMastery(skillId);
    if (st.tier >= cfg.geukseongTier) {
        if (outBlockReason) *outBlockReason = data.GetText("toast.breakthrough_max_tier");
        return false;
    }
    if (st.masteryPct < 99.999f) {
        if (outBlockReason) *outBlockReason = data.GetText("toast.breakthrough_not_ready");
        return false;
    }
    // Dosul 12성(대성) -> 극성 requires goodKarma + evilKarma >= threshold
    bool isGeukseongStep = (st.tier == cfg.maxNormalTier);
    if (isGeukseongStep && spec->school == SkillSchool::Dosul) {
        const auto& p = GameManager::Get().Entities().GetPlayer();
        int totalKarma = p.goodKarma + p.evilKarma;
        if (totalKarma < cfg.dosulGeukseongKarmaRequired) {
            if (outBlockReason) {
                *outBlockReason = data.FormatText("toast.breakthrough_karma_short", {
                    std::to_string(cfg.dosulGeukseongKarmaRequired),
                    std::to_string(totalKarma)
                });
            }
            return false;
        }
    }
    return true;
}

bool SkillManager::CompleteSkillBreakthrough(const std::string& skillId, int highestStageCleared) {
    const auto& data = GameManager::Get().Data();
    const auto& cfg = data.GetSkillConfig();
    const SkillSpec* spec = data.GetSkillSpec(skillId);
    if (!spec) return false;
    SkillMasteryState& st = m_mastery[skillId];
    if (st.tier >= cfg.geukseongTier) return false;

    int stageCleared = std::max(1, highestStageCleared);
    st.tier = std::min(cfg.geukseongTier, st.tier + 1);
    st.masteryPct = (st.tier >= cfg.geukseongTier) ? 100.0f : 0.0f;
    st.peakTrialStage = std::max(st.peakTrialStage, stageCleared);
    st.totalTrialWins += stageCleared;

    GameManager::Get().Entities().RecalculatePlayerStats();
    int bonusPct = static_cast<int>(std::round((GetSkillPerformanceMultiplier(skillId) - 1.0f) * 100.0f));
    GameManager::Get().AddToast(
        data.FormatText("toast.breakthrough_complete", {
            spec->name, FormatSkillTierText(st.tier), std::to_string(stageCleared), std::to_string(bonusPct)
        }), GOLD, 4.2f);
    GameManager::Get().Save().TriggerAutoSave();
    return true;
}

std::vector<SystemBreakthroughQuest> SkillManager::GetAvailableBreakthroughQuests() const {
    std::vector<SystemBreakthroughQuest> out;
    const auto& data = GameManager::Get().Data();
    const auto& cfg = data.GetSkillConfig();
    for (const auto& sk : data.GetAllSkills()) {
        bool unlocked = (sk.kind == SkillKind::Passive) ? IsPassiveActive(sk.id) : IsSkillUnlocked(sk.id);
        if (!unlocked) continue;
        SkillMasteryState st = GetSkillMastery(sk.id);
        if (st.tier < cfg.geukseongTier && st.masteryPct >= 99.999f) {
            SystemBreakthroughQuest q;
            q.questId = "sys_bt_" + sk.id;
            q.skillId = sk.id;
            q.fromTier = st.tier;
            q.toTier = st.tier + 1;
            q.isGeukseong = (st.tier == cfg.maxNormalTier);
            q.banPlayerDosul = (q.isGeukseong && sk.school == SkillSchool::Martial);
            q.requiresKarma = (q.isGeukseong && sk.school == SkillSchool::Dosul);
            q.karmaRequired = cfg.dosulGeukseongKarmaRequired;
            out.push_back(std::move(q));
        }
    }
    return out;
}

float SkillManager::GetSkillPerformanceMultiplier(const std::string& skillId) const {
    const auto& cfg = GameManager::Get().Data().GetSkillConfig();
    SkillMasteryState st = GetSkillMastery(skillId);
    float mult = 1.0f
        + static_cast<float>(std::max(0, st.tier - 1)) * (cfg.tierBonusPctPerTier * 0.01f)
        + static_cast<float>(std::max(0, st.peakTrialStage)) * (cfg.peakStageBonusPct * 0.01f);
    if (st.tier >= cfg.geukseongTier) {
        mult += 0.15f;
    }
    return mult;
}

std::string SkillManager::FormatSkillTierText(int tier) const {
    const auto& data = GameManager::Get().Data();
    const auto& cfg = data.GetSkillConfig();
    if (tier >= cfg.geukseongTier) return data.GetText("skill.tier_geukseong");
    if (tier == cfg.maxNormalTier) return data.GetText("skill.tier_daeseong");
    return data.FormatText("skill.tier_fmt", {std::to_string(std::max(1, tier))});
}

bool SkillManager::ExecuteMirrorSkill(const std::string& skillId, Vector2 origin, Vector2 dir, int mirrorAtk, float mirrorDosulMult) {
    const SkillSpec* spec = GameManager::Get().Data().GetSkillSpec(skillId);
    if (!spec || spec->effects.empty()) return false;
    float perfMult = GetSkillPerformanceMultiplier(skillId);
    SkillExecContext ctx;
    ctx.origin = origin;
    ctx.direction = SafeNorm(dir);
    ctx.casterAtk = std::max(1, static_cast<int>(std::round(static_cast<float>(mirrorAtk) * perfMult)));
    ctx.dosulEffectMult = std::max(1.0f, mirrorDosulMult * perfMult);
    ctx.fromPlayer = false;
    ExecuteEffects(spec->effects, ctx);
    return true;
}

static bool SkillHasDisguiseEffect(const SkillSpec& spec) {
    for (const auto& ef : spec.effects) {
        if (ef.type == "disguise") return true;
    }
    return false;
}

float SkillManager::GetCastProgress() const {
    if (!m_activeCast.active || m_activeCast.duration <= 0.001f) return 0.0f;
    return std::clamp(m_activeCast.elapsed / m_activeCast.duration, 0.0f, 1.0f);
}

bool SkillManager::IsCastMoveLocked() const {
    if (!m_activeCast.active) return false;
    const SkillSpec* spec = GameManager::Get().Data().GetSkillSpec(m_activeCast.skillId);
    return spec ? spec->castMoveLocked : true;
}

bool SkillManager::CancelActiveCast(bool dueToStun, bool showFeedback) {
    if (!m_activeCast.active) return false;
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const SkillSpec* spec = data.GetSkillSpec(m_activeCast.skillId);
    std::string skillName = spec ? spec->name : m_activeCast.skillId;

    m_activeCast = ActiveSkillCastState{};
    auto& player = gm.Entities().GetPlayerMutable();
    if (player.animState == AnimState::Meditate ||
        player.animState == AnimState::DosulCast ||
        player.animState == AnimState::ThunderRite) {
        player.animState = AnimState::Idle;
        player.animFrame = 0;
        player.animTimer = 0.0f;
    }

    if (showFeedback) {
        if (dueToStun) {
            gm.Combat().SpawnFloatingText(Vector2{player.pos.x, player.pos.y - 34.0f},
                                          data.GetText("skill.cast_interrupted_float"), RED, 15.0f);
            gm.AddToast(data.FormatText("toast.cast_interrupted_stun", {skillName}), RED, 2.2f);
        } else {
            gm.AddToast(data.FormatText("toast.cast_cancelled", {skillName}), ORANGE, 1.6f);
        }
    }
    return true;
}

void SkillManager::OnPlayerStunned() {
    if (!m_activeCast.active) return;
    const SkillSpec* spec = GameManager::Get().Data().GetSkillSpec(m_activeCast.skillId);
    if (!spec || spec->castCancelOnStun) {
        CancelActiveCast(true, true);
    }
}

bool SkillManager::StartSkillCast(const SkillSpec& spec, int slotIdx, bool ignoreCooldown) {
    if (m_activeCast.active) return false;
    auto& gm = GameManager::Get();
    auto& ent = gm.Entities();
    auto& player = ent.GetPlayerMutable();

    if (!CanPayCost(spec)) {
        ShowInsufficientCostFeedback(spec);
        return false;
    }

    if (!SkillHasDisguiseEffect(spec) && ent.IsPlayerDisguised()) {
        ent.CancelPlayerDisguise(false);
    }

    m_activeCast.active = true;
    m_activeCast.skillId = spec.id;
    m_activeCast.slotIndex = slotIdx;
    m_activeCast.elapsed = 0.0f;
    m_activeCast.duration = std::max(0.05f, spec.GetEffectiveCastTime());
    m_activeCast.ignoreCooldown = ignoreCooldown;
    m_activeCast.sealSfxPlayed = false;

    player.attackTimer = 0.0f;
    player.dashTimer = 0.0f;
    player.dashIsRoll = false;
    player.dosulCastTimer = 0.0f;
    if (spec.castAnim == "meditate") {
        player.animState = AnimState::Meditate;
    } else if (spec.castAnim == "thunder_rite") {
        player.animState = AnimState::ThunderRite;
    } else {
        player.animState = AnimState::DosulCast;
    }
    player.animFrame = 0;
    player.animTimer = 0.0f;
    if (!spec.castSfxId.empty()) {
        if (!GameManager::Get().Audio().PlaySfx(spec.castSfxId)) {
            GameManager::Get().Audio().PlaySfx((spec.castAnim == "meditate") ? "sfx_meditate_cast" : "sfx_dosul_cast");
        }
    } else {
        GameManager::Get().Audio().PlaySfx((spec.castAnim == "meditate") ? "sfx_meditate_cast" : "sfx_dosul_cast");
    }
    return true;
}

bool SkillManager::CompleteSkillExecution(const SkillSpec& spec, int slotIdx, bool ignoreCooldown) {
    auto& gm = GameManager::Get();
    auto& ent = gm.Entities();
    auto& player = ent.GetPlayerMutable();
    if (player.hp <= 0 || player.status.IsStunned()) return false;
    if (!DeductCost(spec, true)) return false;

    if (!SkillHasDisguiseEffect(spec) && ent.IsPlayerDisguised()) {
        ent.CancelPlayerDisguise(false);
    }

    if (slotIdx >= 0 && slotIdx < static_cast<int>(m_slotCooldowns.size()) && !ignoreCooldown) {
        m_slotCooldowns[static_cast<size_t>(slotIdx)] = spec.cooldown;
    }

    const auto& pSpec = gm.Data().GetPlayerSpec();
    bool playPostAnim = (spec.castAnim != "meditate");
    TriggerSkillCastVisuals(player, pSpec, spec, playPostAnim);
    if (!playPostAnim) {
        player.animState = AnimState::Idle;
        player.animFrame = 0;
        player.animTimer = 0.0f;
    }

    SkillExecContext ctx = BuildSkillExecContext(spec, ent, *this, player.pos);
    ExecuteEffects(spec.effects, ctx);
    PlaySkillExecutionSfx(spec);
    RecordSkillCastMastery(spec);
    return true;
}

bool SkillManager::TryCastSlot(int slotIdx) {
    if (slotIdx < 0 || slotIdx >= m_unlockedSlotCount) return false;
    if (m_activeCast.active) return false;
    const std::string& sid = m_equippedSlots[static_cast<size_t>(slotIdx)];
    if (sid.empty()) return false;
    if (m_slotCooldowns[static_cast<size_t>(slotIdx)] > 0.0f) return false;

    const SkillSpec* spec = GameManager::Get().Data().GetSkillSpec(sid);
    if (!spec || spec->kind != SkillKind::Active) return false;

    auto& ent = GameManager::Get().Entities();
    if (spec->school == SkillSchool::Dosul && ent.IsPlayerDosulBanned()) {
        GameManager::Get().AddToast(GameManager::Get().Data().GetText("toast.mindscape_dosul_banned"), RED, 2.2f);
        return false;
    }
    auto& player = ent.GetPlayerMutable();
    if (player.hp <= 0) return false;
    if (player.status.IsStunned()) {
        GameManager::Get().AddToast(GameManager::Get().Data().GetText("toast.skill_stunned"), ORANGE, 1.6f);
        return false;
    }

    if (spec->GetEffectiveCastTime() > 0.0f) {
        return StartSkillCast(*spec, slotIdx, false);
    }
    return CompleteSkillExecution(*spec, slotIdx, false);
}

bool SkillManager::TryCastSkillById(const std::string& skillId, bool ignoreCooldown) {
    const SkillSpec* spec = GameManager::Get().Data().GetSkillSpec(skillId);
    if (!spec) return false;
    auto& ent = GameManager::Get().Entities();
    if (spec->school == SkillSchool::Dosul && ent.IsPlayerDosulBanned()) {
        GameManager::Get().AddToast(GameManager::Get().Data().GetText("toast.mindscape_dosul_banned"), RED, 2.2f);
        return false;
    }
    if (spec->kind == SkillKind::Gyeonggong) {
        if (m_equippedGyeonggongId == skillId) {
            return TryCastGyeonggong(ignoreCooldown);
        }
        const auto& player = ent.GetPlayer();
        if (player.hp <= 0 || player.status.IsStunned()) return false;
        if (!DeductCost(*spec, true)) return false;
        SkillExecContext ctx = BuildSkillExecContext(*spec, ent, *this, player.pos);
        ExecuteEffects(spec->effects, ctx);
        GameManager::Get().Audio().PlaySfx("sfx_gyeonggong_dash");
        RecordSkillCastMastery(*spec);
        return true;
    }
    int slotIdx = FindEquippedSlot(skillId);
    if (slotIdx >= 0 && !ignoreCooldown) {
        return TryCastSlot(slotIdx);
    }
    if (spec->kind != SkillKind::Active) return false;
    if (m_activeCast.active) return false;
    auto& player = ent.GetPlayerMutable();
    if (player.hp <= 0 || player.status.IsStunned()) return false;

    if (spec->GetEffectiveCastTime() > 0.0f) {
        return StartSkillCast(*spec, slotIdx, ignoreCooldown);
    }
    return CompleteSkillExecution(*spec, slotIdx, ignoreCooldown);
}

bool SkillManager::CastSkillFromItem(const std::string& skillId) {
    const SkillSpec* spec = GameManager::Get().Data().GetSkillSpec(skillId);
    if (!spec || spec->effects.empty()) return false;

    auto& ent = GameManager::Get().Entities();
    if (spec->school == SkillSchool::Dosul && ent.IsPlayerDosulBanned()) {
        GameManager::Get().AddToast(GameManager::Get().Data().GetText("toast.mindscape_dosul_banned"), RED, 2.2f);
        return false;
    }
    auto& player = ent.GetPlayerMutable();
    if (player.hp <= 0) return false;
    if (player.status.IsStunned()) {
        GameManager::Get().AddToast(GameManager::Get().Data().GetText("toast.skill_stunned"), ORANGE, 1.6f);
        return false;
    }

    bool isDisguise = SkillHasDisguiseEffect(*spec);
    if (!isDisguise && ent.IsPlayerDisguised()) {
        ent.CancelPlayerDisguise(false);
    }

    const auto& pSpec = GameManager::Get().Data().GetPlayerSpec();
    TriggerSkillCastVisuals(player, pSpec, *spec, !isDisguise);

    SkillExecContext ctx = BuildSkillExecContext(*spec, ent, *this, player.pos);
    ExecuteEffects(spec->effects, ctx);
    PlaySkillExecutionSfx(*spec);
    return true;
}

bool SkillManager::IsPassiveActive(const std::string& skillId) const {
    const SkillSpec* spec = GameManager::Get().Data().GetSkillSpec(skillId);
    if (!spec || spec->kind != SkillKind::Passive) return false;
    if (m_devLockedSkills.find(skillId) != m_devLockedSkills.end()) return false;
    if (IsSkillUnlocked(skillId)) return true;
    return GameManager::Get().Entities().GetPlayer().level >= spec->unlockLevel;
}

std::unordered_map<std::string, float> SkillManager::GetPassiveBonusStats() const {
    std::unordered_map<std::string, float> total;
    const auto& data = GameManager::Get().Data();
    for (const auto& sk : data.GetAllSkills()) {
        if (sk.kind != SkillKind::Passive || sk.passiveBonusStats.empty()) continue;
        if (!IsPassiveActive(sk.id)) continue;
        float perfMult = GetSkillPerformanceMultiplier(sk.id);
        for (const auto& kv : sk.passiveBonusStats) {
            total[kv.first] += kv.second * perfMult;
        }
    }
    return total;
}

float SkillManager::GetPassiveCooldown(const std::string& skillId) const {
    auto it = m_passiveCooldowns.find(skillId);
    return it != m_passiveCooldowns.end() ? std::max(0.0f, it->second) : 0.0f;
}

void SkillManager::ResetPassiveCooldowns() {
    m_passiveCooldowns.clear();
}

void SkillManager::ResetAllCooldowns() {
    for (float& cd : m_slotCooldowns) cd = 0.0f;
    m_gyeonggongCooldown = 0.0f;
    m_passiveCooldowns.clear();
}

void SkillManager::UnlockAllSkills() {
    m_devLockedSkills.clear();
    const auto& allSkills = GameManager::Get().Data().GetAllSkills();
    for (const auto& sk : allSkills) {
        UnlockSkill(sk.id, false);
    }
    SetUnlockedSlotCount(GetMaxSlotCount());
    GameManager::Get().Entities().RecalculatePlayerStats();
}

bool SkillManager::DevSetSkillUnlocked(const std::string& skillId, bool unlocked) {
    const SkillSpec* spec = GameManager::Get().Data().GetSkillSpec(skillId);
    if (!spec) return false;
    if (unlocked) {
        m_devLockedSkills.erase(skillId);
        UnlockSkill(skillId, false);
        GameManager::Get().Entities().RecalculatePlayerStats();
        return true;
    }

    // Lock skill: remove from unlocked list, unequip, cancel active cast, and suppress level-based passive auto-activation
    m_devLockedSkills.insert(skillId);
    m_unlockedSkills.erase(
        std::remove(m_unlockedSkills.begin(), m_unlockedSkills.end(), skillId),
        m_unlockedSkills.end());
    for (size_t i = 0; i < m_equippedSlots.size(); ++i) {
        if (m_equippedSlots[i] == skillId) {
            m_equippedSlots[i].clear();
            m_slotCooldowns[i] = 0.0f;
        }
    }
    if (m_equippedGyeonggongId == skillId) {
        m_equippedGyeonggongId.clear();
        m_gyeonggongCooldown = 0.0f;
    }
    if (m_activeCast.active && m_activeCast.skillId == skillId) {
        CancelActiveCast(false, false);
    }
    GameManager::Get().Entities().RecalculatePlayerStats();
    return true;
}

bool SkillManager::DevAdjustSkillTier(const std::string& skillId, int deltaTier) {
    if (deltaTier == 0) return false;
    const auto& data = GameManager::Get().Data();
    const SkillSpec* spec = data.GetSkillSpec(skillId);
    if (!spec) return false;
    const auto& cfg = data.GetSkillConfig();

    if (deltaTier > 0 && !IsSkillUnlocked(skillId)) {
        DevSetSkillUnlocked(skillId, true);
    }
    SkillMasteryState& st = m_mastery[skillId];
    int oldTier = st.tier;
    int newTier = std::clamp(oldTier + deltaTier, 1, cfg.geukseongTier);
    st.tier = newTier;
    if (newTier >= cfg.geukseongTier) {
        st.masteryPct = 100.0f;
    } else if (oldTier >= cfg.geukseongTier && newTier < cfg.geukseongTier) {
        st.masteryPct = 0.0f;
    }
    GameManager::Get().Entities().RecalculatePlayerStats();
    return true;
}

bool SkillManager::DevAdjustSkillMasteryPct(const std::string& skillId, float deltaPct) {
    if (std::abs(deltaPct) < 1e-4f) return false;
    const auto& data = GameManager::Get().Data();
    const SkillSpec* spec = data.GetSkillSpec(skillId);
    if (!spec) return false;
    const auto& cfg = data.GetSkillConfig();

    if (deltaPct > 0.0f && !IsSkillUnlocked(skillId)) {
        DevSetSkillUnlocked(skillId, true);
    }
    SkillMasteryState& st = m_mastery[skillId];
    if (st.tier >= cfg.geukseongTier) {
        st.masteryPct = 100.0f;
    } else {
        st.masteryPct = std::clamp(st.masteryPct + deltaPct, 0.0f, 100.0f);
    }
    GameManager::Get().Entities().RecalculatePlayerStats();
    return true;
}

void SkillManager::DevSetAllSkillsMastery(int tier, float masteryPct) {
    const auto& data = GameManager::Get().Data();
    const auto& cfg = data.GetSkillConfig();
    int clampedTier = std::clamp(tier, 1, cfg.geukseongTier);
    float clampedPct = (clampedTier >= cfg.geukseongTier) ? 100.0f : std::clamp(masteryPct, 0.0f, 100.0f);
    for (const auto& sk : data.GetAllSkills()) {
        SkillMasteryState& st = m_mastery[sk.id];
        st.tier = clampedTier;
        st.masteryPct = clampedPct;
        if (clampedTier <= 1 && clampedPct <= 0.0f) {
            st.peakTrialStage = 0;
        }
    }
    GameManager::Get().Entities().RecalculatePlayerStats();
}

void SkillManager::DevAdjustAllSkillsTier(int deltaTier) {
    if (deltaTier == 0) return;
    const auto& data = GameManager::Get().Data();
    const auto& cfg = data.GetSkillConfig();
    for (const auto& sk : data.GetAllSkills()) {
        SkillMasteryState& st = m_mastery[sk.id];
        int oldTier = st.tier;
        int newTier = std::clamp(oldTier + deltaTier, 1, cfg.geukseongTier);
        st.tier = newTier;
        if (newTier >= cfg.geukseongTier) {
            st.masteryPct = 100.0f;
        } else if (oldTier >= cfg.geukseongTier && newTier < cfg.geukseongTier) {
            st.masteryPct = 0.0f;
        }
    }
    GameManager::Get().Entities().RecalculatePlayerStats();
}

void SkillManager::DevResetAllSkillsToDefault() {
    Reset();
}

bool SkillManager::DevToggleEquipSkill(const std::string& skillId) {
    const SkillSpec* spec = GameManager::Get().Data().GetSkillSpec(skillId);
    if (!spec) return false;

    if (spec->kind == SkillKind::Gyeonggong) {
        if (m_equippedGyeonggongId == skillId) {
            return UnequipGyeonggong();
        }
        if (!IsSkillUnlocked(skillId)) DevSetSkillUnlocked(skillId, true);
        return EquipGyeonggong(skillId, false);
    }

    if (spec->kind != SkillKind::Active) return false;
    int existingSlot = FindEquippedSlot(skillId);
    if (existingSlot >= 0) {
        return UnequipSlot(existingSlot);
    }
    if (!IsSkillUnlocked(skillId)) DevSetSkillUnlocked(skillId, true);
    int targetSlot = -1;
    for (int i = 0; i < m_unlockedSlotCount; ++i) {
        if (m_equippedSlots[static_cast<size_t>(i)].empty()) {
            targetSlot = i;
            break;
        }
    }
    if (targetSlot < 0 && m_unlockedSlotCount < GetMaxSlotCount()) {
        SetUnlockedSlotCount(m_unlockedSlotCount + 1);
        targetSlot = m_unlockedSlotCount - 1;
    }
    if (targetSlot < 0) {
        targetSlot = std::max(0, m_unlockedSlotCount - 1);
    }
    return EquipSkill(targetSlot, skillId, false);
}

int SkillManager::TriggerPassiveEvent(PassiveTrigger trigger, Vector2 eventPos, int hitMonsterId, bool hitBoss) {
    if (trigger == PassiveTrigger::None || trigger == PassiveTrigger::Always) return 0;
    if (m_inPassiveTrigger) return 0;

    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    auto& ent = gm.Entities();
    const auto& player = ent.GetPlayer();
    if (player.hp <= 0) return 0;

    m_inPassiveTrigger = true;
    int triggeredCount = 0;

    for (const auto& sk : data.GetAllSkills()) {
        if (sk.kind != SkillKind::Passive || sk.passiveTrigger != trigger) continue;
        if (!IsPassiveActive(sk.id)) continue;
        if (GetPassiveCooldown(sk.id) > 0.0f) continue;

        if (trigger == PassiveTrigger::OnLowHp) {
            float hpRatio = static_cast<float>(player.hp) / static_cast<float>(std::max(1, player.maxHp));
            if (hpRatio > sk.passiveThreshold) continue;
        }

        if (sk.passiveChance < 99.99f) {
            int roll = GetRandomValue(1, 1000);
            if (roll > static_cast<int>(std::round(sk.passiveChance * 10.0f))) continue;
        }

        if (sk.school == SkillSchool::Dosul && ent.IsPlayerDosulBanned()) continue;
        if (sk.cooldown > 0.0f) {
            m_passiveCooldowns[sk.id] = sk.cooldown;
        }
        if (!sk.castGlyph.empty()) {
            TriggerSkillCastVisuals(ent.GetPlayerMutable(), data.GetPlayerSpec(), sk, false);
        }

        bool useEventOrigin = (trigger == PassiveTrigger::OnHit || trigger == PassiveTrigger::OnCrit);
        SkillExecContext ctx = BuildSkillExecContext(sk, ent, *this, useEventOrigin ? eventPos : player.pos, hitMonsterId, hitBoss);

        ExecuteEffects(sk.effects, ctx);
        AddSkillMastery(sk.id, sk.passiveMasteryGainPerCast, true);

        gm.Combat().SpawnFloatingText(
            Vector2{player.pos.x, player.pos.y - 44.0f},
            data.FormatText("combat.passive_proc_float", {sk.name}),
            sk.school == SkillSchool::Martial ? GOLD : Color{110, 220, 255, 255}, 14.0f);
        ++triggeredCount;
    }

    m_inPassiveTrigger = false;
    return triggeredCount;
}

std::string SkillManager::FormatSkillSchoolText(SkillSchool school) const {
    const auto& data = GameManager::Get().Data();
    return data.GetText(school == SkillSchool::Dosul ? "skill.school.dosul" : "skill.school.martial");
}

std::string SkillManager::FormatPassiveTriggerText(const SkillSpec& spec) const {
    const auto& data = GameManager::Get().Data();
    switch (spec.passiveTrigger) {
        case PassiveTrigger::Always:    return data.GetText("skill.trigger.always");
        case PassiveTrigger::OnHit:     return data.GetText("skill.trigger.on_hit");
        case PassiveTrigger::OnCrit:    return data.GetText("skill.trigger.on_crit");
        case PassiveTrigger::OnKill:    return data.GetText("skill.trigger.on_kill");
        case PassiveTrigger::OnDamaged: return data.GetText("skill.trigger.on_damaged");
        case PassiveTrigger::OnLowHp: {
            int pct = static_cast<int>(std::round(spec.passiveThreshold * 100.0f));
            return data.FormatText("skill.trigger.on_low_hp_fmt", {std::to_string(pct)});
        }
        case PassiveTrigger::None:      break;
    }
    return "";
}

void SkillManager::Update(float dt) {
    for (float& cd : m_slotCooldowns) {
        if (cd > 0.0f) cd = std::max(0.0f, cd - dt);
    }
    if (m_gyeonggongCooldown > 0.0f) {
        m_gyeonggongCooldown = std::max(0.0f, m_gyeonggongCooldown - dt);
    }
    for (auto& kv : m_passiveCooldowns) {
        if (kv.second > 0.0f) kv.second = std::max(0.0f, kv.second - dt);
    }

    auto& gm = GameManager::Get();
    if (gm.GetScreen() != GameScreen::Playing) return;

    // Advance active skill casting / channeling & check stun/death interruption
    if (m_activeCast.active) {
        const auto& player = gm.Entities().GetPlayer();
        const SkillSpec* spec = gm.Data().GetSkillSpec(m_activeCast.skillId);
        if (!spec || player.hp <= 0) {
            CancelActiveCast(false, false);
        } else if (spec->castCancelOnStun && player.status.IsStunned()) {
            CancelActiveCast(true, true);
        } else {
            m_activeCast.elapsed += dt;
            if (!m_activeCast.sealSfxPlayed && m_activeCast.duration > 0.05f &&
                (m_activeCast.elapsed / m_activeCast.duration) >= 0.84f) {
                m_activeCast.sealSfxPlayed = true;
                if (!spec->sealSfxId.empty()) {
                    gm.Audio().PlaySfx(spec->sealSfxId);
                }
            }
            if (m_activeCast.elapsed >= m_activeCast.duration) {
                std::string finishedId = m_activeCast.skillId;
                int finishedSlot = m_activeCast.slotIndex;
                bool finishedIgnoreCd = m_activeCast.ignoreCooldown;
                m_activeCast = ActiveSkillCastState{};
                if (const SkillSpec* doneSpec = gm.Data().GetSkillSpec(finishedId)) {
                    CompleteSkillExecution(*doneSpec, finishedSlot, finishedIgnoreCd);
                }
            }
        }
    }

    if (gm.UI().IsBlockingGameplayInput()) return;
    if (m_activeCast.active) return;

    const auto& input = gm.Input();
    if (input.IsActionPressed(InputAction::Gyeonggong)) {
        TryCastGyeonggong();
        return;
    }
    for (int i = 0; i < m_unlockedSlotCount && i < 10; ++i) {
        if (input.IsActionPressed(SkillSlotToInputAction(i))) {
            TryCastSlot(i);
            return;
        }
    }

    // Right mouse button casts primary equipped skill (Slot 1)
    if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) && m_unlockedSlotCount > 0) {
        TryCastSlot(0);
    }
}

void SkillManager::ExecuteEffects(const std::vector<SkillEffectSpec>& effects, const SkillExecContext& ctx) {
    for (const auto& ef : effects) {
        auto it = m_effectRegistry.find(ef.type);
        if (it != m_effectRegistry.end()) {
            it->second(ef, ctx);
        } else {
            std::cerr << "[SkillManager] Unknown effect type: " << ef.type << "\n";
        }
    }
}

// =========================================================================
// Atomic Effect Handler Implementations (Reusable Building Blocks)
// =========================================================================

void SkillManager::HandleDamageAoe(const SkillEffectSpec& ef, const SkillExecContext& ctx) {
    auto& ent = GameManager::Get().Entities();
    auto& combat = GameManager::Get().Combat();
    int dmg = std::max(1, static_cast<int>(std::round(ctx.casterAtk * ef.atkMultiplier)) + ef.flatAmount);
    bool useCone = (ef.target == "front_cone");

    if (ctx.fromPlayer) {
        std::vector<size_t> candidates;
        ent.QueryMonstersInRadius(ctx.origin, ef.radius + 32.0f, candidates);
        auto& monsters = ent.GetMonsters();
        for (size_t idx : candidates) {
            if (idx >= monsters.size()) continue;
            auto& m = monsters[idx];
            if (!m.alive) continue;
            float rSum = ef.radius + m.radius;
            bool hit = useCone
                ? IsInsideCone(ctx.origin, ctx.direction, m.pos, rSum, ef.coneAngleDeg)
                : (Dist2(ctx.origin, m.pos) <= rSum * rSum);
            if (hit) {
                combat.ApplyDamageToMonster(m, dmg, ctx.origin, ef.knockback);
            }
        }
        auto& boss = ent.GetBoss();
        if (boss.active && boss.alive) {
            float rSum = ef.radius + boss.radius;
            bool hit = useCone
                ? IsInsideCone(ctx.origin, ctx.direction, boss.pos, rSum, ef.coneAngleDeg)
                : (Dist2(ctx.origin, boss.pos) <= rSum * rSum);
            if (hit) {
                combat.ApplyDamageToBoss(boss, dmg, ctx.origin, ef.knockback * 0.45f);
            }
        }
        auto& mirror = ent.GetMirrorSelfMutable();
        if (mirror.active && mirror.alive) {
            float rSum = ef.radius + mirror.radius;
            bool hit = useCone
                ? IsInsideCone(ctx.origin, ctx.direction, mirror.pos, rSum, ef.coneAngleDeg)
                : (Dist2(ctx.origin, mirror.pos) <= rSum * rSum);
            if (hit) {
                combat.ApplyDamageToMirrorSelf(mirror, dmg, ctx.origin, ef.knockback * 0.7f);
            }
        }
    } else {
        const auto& p = ent.GetPlayer();
        float rSum = ef.radius + p.radius;
        bool hit = useCone
            ? IsInsideCone(ctx.origin, ctx.direction, p.pos, rSum, ef.coneAngleDeg)
            : (Dist2(ctx.origin, p.pos) <= rSum * rSum);
        if (hit) {
            combat.DamagePlayer(dmg, ctx.origin);
        }
    }
}

void SkillManager::HandleDamageTarget(const SkillEffectSpec& ef, const SkillExecContext& ctx) {
    auto& ent = GameManager::Get().Entities();
    auto& combat = GameManager::Get().Combat();
    int dmg = std::max(1, static_cast<int>(std::round(ctx.casterAtk * ef.atkMultiplier)) + ef.flatAmount);

    if (ctx.fromPlayer) {
        if (ctx.hitMonsterId >= 0) {
            for (auto& m : ent.GetMonsters()) {
                if (m.alive && m.instanceId == ctx.hitMonsterId) {
                    combat.ApplyDamageToMonster(m, dmg, ctx.origin, ef.knockback);
                    break;
                }
            }
        }
        if (ctx.hitBoss) {
            auto& boss = ent.GetBoss();
            if (boss.active && boss.alive) {
                combat.ApplyDamageToBoss(boss, dmg, ctx.origin, ef.knockback * 0.45f);
            }
            auto& mirror = ent.GetMirrorSelfMutable();
            if (mirror.active && mirror.alive && (!boss.active || !boss.alive)) {
                combat.ApplyDamageToMirrorSelf(mirror, dmg, ctx.origin, ef.knockback * 0.7f);
            }
        }
    } else {
        combat.DamagePlayer(dmg, ctx.origin);
    }
}

void SkillManager::HandleStun(const SkillEffectSpec& ef, const SkillExecContext& ctx) {
    auto& ent = GameManager::Get().Entities();
    auto& combat = GameManager::Get().Combat();
    float dur = std::max(0.1f, ef.duration);

    if (!ctx.fromPlayer) {
        auto& p = ent.GetPlayerMutable();
        p.status.stunTimer = std::max(p.status.stunTimer, dur);
        combat.SpawnFloatingText(Vector2{p.pos.x, p.pos.y - 28.0f},
                                 GameManager::Get().Data().GetText("combat.stun_float"), YELLOW, 15.0f);
        OnPlayerStunned();
        return;
    }

    if (ef.target == "hit_target") {
        if (ctx.hitMonsterId >= 0) {
            for (auto& m : ent.GetMonsters()) {
                if (m.alive && m.instanceId == ctx.hitMonsterId) {
                    combat.ApplyStunToMonster(m, dur);
                    break;
                }
            }
        }
        if (ctx.hitBoss) {
            auto& boss = ent.GetBoss();
            if (boss.active && boss.alive) {
                combat.ApplyStunToBoss(boss, dur * 0.6f); // Bosses have partial CC resistance
            }
            auto& mirror = ent.GetMirrorSelfMutable();
            if (mirror.active && mirror.alive && (!boss.active || !boss.alive)) {
                combat.ApplyStunToMirrorSelf(mirror, dur * 0.75f);
            }
        }
        return;
    }

    bool useCone = (ef.target == "front_cone");
    std::vector<size_t> candidates;
    ent.QueryMonstersInRadius(ctx.origin, ef.radius + 32.0f, candidates);
    auto& monsters = ent.GetMonsters();
    for (size_t idx : candidates) {
        if (idx >= monsters.size()) continue;
        auto& m = monsters[idx];
        if (!m.alive) continue;
        float rSum = ef.radius + m.radius;
        bool hit = useCone
            ? IsInsideCone(ctx.origin, ctx.direction, m.pos, rSum, ef.coneAngleDeg)
            : (Dist2(ctx.origin, m.pos) <= rSum * rSum);
        if (hit) {
            combat.ApplyStunToMonster(m, dur);
        }
    }
    auto& boss = ent.GetBoss();
    if (boss.active && boss.alive) {
        float rSum = ef.radius + boss.radius;
        bool hit = useCone
            ? IsInsideCone(ctx.origin, ctx.direction, boss.pos, rSum, ef.coneAngleDeg)
            : (Dist2(ctx.origin, boss.pos) <= rSum * rSum);
        if (hit) {
            combat.ApplyStunToBoss(boss, dur * 0.6f);
        }
    }
    auto& mirror = ent.GetMirrorSelfMutable();
    if (mirror.active && mirror.alive) {
        float rSum = ef.radius + mirror.radius;
        bool hit = useCone
            ? IsInsideCone(ctx.origin, ctx.direction, mirror.pos, rSum, ef.coneAngleDeg)
            : (Dist2(ctx.origin, mirror.pos) <= rSum * rSum);
        if (hit) {
            combat.ApplyStunToMirrorSelf(mirror, dur * 0.75f);
        }
    }
}

void SkillManager::HandleHeal(const SkillEffectSpec& ef, const SkillExecContext& ctx) {
    if (!ctx.fromPlayer) {
        auto& mirror = GameManager::Get().Entities().GetMirrorSelfMutable();
        if (!mirror.active || !mirror.alive) return;
        int raw = ef.flatAmount + static_cast<int>(std::round(mirror.maxHp * ef.maxHpRatio));
        int amount = static_cast<int>(std::round(static_cast<float>(raw) * std::max(1.0f, ctx.dosulEffectMult)));
        if (amount <= 0) return;
        mirror.hp = std::min(mirror.maxHp, mirror.hp + amount);
        GameManager::Get().Combat().SpawnFloatingText(
            Vector2{mirror.pos.x, mirror.pos.y - 24.0f},
            GameManager::Get().Data().FormatText("combat.hp_heal_float", {std::to_string(amount)}),
            LIME, 15.0f);
        return;
    }
    auto& p = GameManager::Get().Entities().GetPlayerMutable();
    int raw = ef.flatAmount + static_cast<int>(std::round(p.maxHp * ef.maxHpRatio));
    int amount = static_cast<int>(std::round(static_cast<float>(raw) * std::max(1.0f, ctx.dosulEffectMult)));
    if (amount <= 0) return;

    int healed = std::min(amount, p.maxHp - p.hp);
    p.hp = std::min(p.maxHp, p.hp + amount);
    GameManager::Get().Combat().SpawnFloatingText(
        Vector2{p.pos.x, p.pos.y - 24.0f},
        GameManager::Get().Data().FormatText("combat.hp_heal_float", {std::to_string(std::max(healed, amount))}),
        LIME, 16.0f);
}

void SkillManager::HandleShield(const SkillEffectSpec& ef, const SkillExecContext& ctx) {
    if (!ctx.fromPlayer) {
        auto& mirror = GameManager::Get().Entities().GetMirrorSelfMutable();
        if (!mirror.active || !mirror.alive) return;
        int raw = ef.flatAmount + static_cast<int>(std::round(mirror.maxHp * ef.maxHpRatio));
        int amount = static_cast<int>(std::round(static_cast<float>(raw) * std::max(1.0f, ctx.dosulEffectMult)));
        if (amount <= 0) return;
        mirror.status.shieldHp = std::max(mirror.status.shieldHp, amount);
        mirror.status.shieldMaxHp = std::max(mirror.status.shieldMaxHp, mirror.status.shieldHp);
        mirror.status.shieldTimer = std::max(mirror.status.shieldTimer, std::max(0.5f, ef.duration));
        return;
    }
    auto& p = GameManager::Get().Entities().GetPlayerMutable();
    int raw = ef.flatAmount + static_cast<int>(std::round(p.maxHp * ef.maxHpRatio));
    int amount = static_cast<int>(std::round(static_cast<float>(raw) * std::max(1.0f, ctx.dosulEffectMult)));
    if (amount <= 0) return;

    p.status.shieldHp = std::max(p.status.shieldHp, amount);
    p.status.shieldMaxHp = std::max(p.status.shieldMaxHp, p.status.shieldHp);
    p.status.shieldTimer = std::max(p.status.shieldTimer, std::max(0.5f, ef.duration));
    GameManager::Get().Combat().SpawnFloatingText(
        Vector2{p.pos.x, p.pos.y - 34.0f},
        GameManager::Get().Data().FormatText("combat.shield_gain_float", {std::to_string(amount)}),
        SKYBLUE, 15.0f);
}

void SkillManager::HandleBuffStat(const SkillEffectSpec& ef, const SkillExecContext& ctx) {
    if (!ctx.fromPlayer) {
        auto& mirror = GameManager::Get().Entities().GetMirrorSelfMutable();
        if (!mirror.active || !mirror.alive) return;
        mirror.status.atkBuffMult = std::max(mirror.status.atkBuffMult, ef.atkBuffMult);
        mirror.status.speedBuffMult = std::max(mirror.status.speedBuffMult, ef.speedBuffMult);
        mirror.status.buffTimer = std::max(mirror.status.buffTimer, std::max(0.5f, ef.duration));
        return;
    }
    auto& p = GameManager::Get().Entities().GetPlayerMutable();
    p.status.atkBuffMult = std::max(p.status.atkBuffMult, ef.atkBuffMult);
    p.status.speedBuffMult = std::max(p.status.speedBuffMult, ef.speedBuffMult);
    p.status.buffTimer = std::max(p.status.buffTimer, std::max(0.5f, ef.duration));
    GameManager::Get().Combat().SpawnFloatingText(
        Vector2{p.pos.x, p.pos.y - 30.0f},
        GameManager::Get().Data().GetText("combat.buff_float"), GOLD, 15.0f);
}

void SkillManager::HandleDashImpulse(const SkillEffectSpec& ef, const SkillExecContext& ctx) {
    if (!ctx.fromPlayer) {
        auto& mirror = GameManager::Get().Entities().GetMirrorSelfMutable();
        if (!mirror.active || !mirror.alive) return;
        mirror.dashDir = SafeNorm(ctx.direction);
        mirror.dashTimer = std::max(mirror.dashTimer, std::max(0.08f, ef.duration));
        if (ef.grantInvuln) mirror.invulnTimer = std::max(mirror.invulnTimer, ef.duration + 0.08f);
        return;
    }
    auto& p = GameManager::Get().Entities().GetPlayerMutable();
    p.dashDir = SafeNorm(ctx.direction);
    float dur = std::max(0.08f, ef.duration);
    p.dashTimer = std::max(p.dashTimer, dur);
    p.dashDurationTotal = dur;
    p.dashSpeed = (ef.speed > 1.0f) ? ef.speed : GameManager::Get().Data().GetPlayerSpec().dashSpeed;
    p.dashIsRoll = false;
    if (ef.grantInvuln) {
        p.invulnTimer = std::max(p.invulnTimer, dur + 0.08f);
    }
}

void SkillManager::HandleSpawnProjectile(const SkillEffectSpec& ef, const SkillExecContext& ctx) {
    auto& combat = GameManager::Get().Combat();
    int count = std::max(1, ef.count);
    int dmg = std::max(1, static_cast<int>(std::round(ctx.casterAtk * ef.atkMultiplier)) + ef.flatAmount);
    Vector2 baseDir = SafeNorm(ctx.direction);
    float baseAngle = std::atan2(baseDir.y, baseDir.x);
    float spreadRad = ef.spreadDeg * (PI / 180.0f);

    for (int i = 0; i < count; ++i) {
        float offset = (count == 1) ? 0.0f : (static_cast<float>(i) - (count - 1) * 0.5f) * spreadRad;
        float ang = baseAngle + offset;
        Vector2 vel{std::cos(ang) * ef.speed, std::sin(ang) * ef.speed};
        combat.SpawnProjectile(ctx.origin, vel, dmg, ctx.fromPlayer, ef.artId, ctx.casterAtk, ef.onHitEffects);
    }
}

void SkillManager::HandleSpawnZone(const SkillEffectSpec& ef, const SkillExecContext& ctx) {
    Vector2 pos = ctx.origin;
    if (ef.target == "aim_point") {
        Vector2 dir = SafeNorm(ctx.direction);
        pos.x += dir.x * ef.distance;
        pos.y += dir.y * ef.distance;
    }
    int dmg = std::max(0, static_cast<int>(std::round(ctx.casterAtk * ef.atkMultiplier)) + ef.flatAmount);
    GameManager::Get().Combat().SpawnTelegraphZone(
        pos, ef.radius, std::max(0.1f, ef.telegraphSec), dmg,
        ctx.fromPlayer, ctx.casterAtk, ef.onExplodeEffects);
}

void SkillManager::HandleVfx(const SkillEffectSpec& ef, const SkillExecContext& ctx) {
    float rot = std::atan2(ctx.direction.y, ctx.direction.x) * (180.0f / PI);
    if (ef.artId == 602) rot = 0.0f;
    GameManager::Get().Combat().SpawnVisualEffect(ctx.origin, rot, ef.scale, ef.artId, std::max(0.1f, ef.duration), ef.tint);
}

void SkillManager::HandleRestoreResource(const SkillEffectSpec& ef, const SkillExecContext& ctx) {
    if (!ctx.fromPlayer) {
        auto& mirror = GameManager::Get().Entities().GetMirrorSelfMutable();
        if (!mirror.active || !mirror.alive) return;
        int amt = std::max(0, ef.flatAmount);
        if (ef.resourceType == "mp") mirror.mp = std::min(static_cast<float>(mirror.maxMp), mirror.mp + static_cast<float>(amt));
        else if (ef.resourceType == "energy") mirror.energy = std::min(static_cast<float>(mirror.maxEnergy), mirror.energy + static_cast<float>(amt));
        else if (ef.resourceType == "hp") mirror.hp = std::min(mirror.maxHp, mirror.hp + amt);
        return;
    }
    auto& p = GameManager::Get().Entities().GetPlayerMutable();
    int amt = std::max(0, ef.flatAmount);
    if (amt <= 0) return;

    const auto& data = GameManager::Get().Data();
    auto& combat = GameManager::Get().Combat();
    if (ef.resourceType == "mp") {
        p.mp = std::min(static_cast<float>(p.maxMp), p.mp + static_cast<float>(amt));
        combat.SpawnFloatingText(Vector2{p.pos.x, p.pos.y - 26.0f},
                                 data.FormatText("combat.mp_restore_float", {std::to_string(amt)}),
                                 Color{90, 185, 255, 255}, 14.0f);
    } else if (ef.resourceType == "energy") {
        p.energy = std::min(static_cast<float>(p.maxEnergy), p.energy + static_cast<float>(amt));
        combat.SpawnFloatingText(Vector2{p.pos.x, p.pos.y - 26.0f},
                                 data.FormatText("combat.energy_restore_float", {std::to_string(amt)}),
                                 GOLD, 14.0f);
    } else if (ef.resourceType == "hp") {
        p.hp = std::min(p.maxHp, p.hp + amt);
        combat.SpawnFloatingText(Vector2{p.pos.x, p.pos.y - 26.0f},
                                 data.FormatText("combat.hp_heal_float", {std::to_string(amt)}),
                                 LIME, 14.0f);
    }
}

void SkillManager::HandleDisguise(const SkillEffectSpec& ef, const SkillExecContext& ctx) {
    if (!ctx.fromPlayer) return;
    float dur = (ef.duration > 0.5f) ? ef.duration : 18.0f;
    float rad = (ef.radius > 10.0f) ? ef.radius : 240.0f;
    float fallbackSpeed = (ef.speed > 5.0f) ? ef.speed : 62.0f;
    GameManager::Get().Entities().ActivatePlayerDisguise(dur, rad, fallbackSpeed);
}

void SkillManager::HandleThunderRiteStrike(const SkillEffectSpec& ef, const SkillExecContext& ctx) {
    auto& gm = GameManager::Get();
    auto& combat = gm.Combat();
    const auto& cfg = gm.Data().GetSkillConfig();

    Vector2 dir = SafeNorm(ctx.direction);
    Vector2 perp{-dir.y, dir.x};
    Vector2 aimPos{ctx.origin.x + dir.x * ef.distance, ctx.origin.y + dir.y * ef.distance};

    // Good Karma bonus scaling (선업 비례 신성 천뢰 추가 피해)
    float karmaBonus = 0.0f;
    if (ef.goodKarmaScalePerPoint > 0.0f && ctx.casterGoodKarma > 0) {
        karmaBonus = std::min(ef.goodKarmaMaxBonus,
                              static_cast<float>(ctx.casterGoodKarma) * ef.goodKarmaScalePerPoint);
    }
    int baseTotalDmg = std::max(1, static_cast<int>(std::round(
        static_cast<float>(ctx.casterAtk) * ef.atkMultiplier * (1.0f + karmaBonus)))) + ef.flatAmount;

    const int tier = std::max(1, ctx.masteryTier);
    const std::string strikeSfx = ctx.execSfxId.empty() ? std::string("sfx_thunder_rite_strike") : ctx.execSfxId;

    // Mastery-tier branching:
    //  1성..4성: 1 central sacred thunderbolt directly ahead
    //  5성..8성: 2-direction (left & right) twin thunderbolts
    //  9성..12성(대성) & 13(극성): 4-direction (cardinal 4-way) thunderbolts
    if (tier <= 4) {
        combat.SpawnThunderRiteStrike(
            aimPos, ef.radius, 0.0f, baseTotalDmg, ef.stunDuration, ef.knockback,
            ef.boltPillarArtId, ef.impactRingArtId, ef.screenFlashSec, strikeSfx,
            ctx.fromPlayer, ef.splitDamageByTargets, ef.minSplitRatio);
    } else if (tier <= 8) {
        float off = ef.branchOffset * 0.65f;
        int branchDmg = std::max(1, static_cast<int>(std::round(static_cast<float>(baseTotalDmg) * 0.85f)));
        combat.SpawnThunderRiteStrike(
            Vector2{aimPos.x + perp.x * off, aimPos.y + perp.y * off}, ef.radius, 0.0f, branchDmg,
            ef.stunDuration, ef.knockback, ef.boltPillarArtId, ef.impactRingArtId,
            ef.screenFlashSec, strikeSfx, ctx.fromPlayer, ef.splitDamageByTargets, ef.minSplitRatio);
        combat.SpawnThunderRiteStrike(
            Vector2{aimPos.x - perp.x * off, aimPos.y - perp.y * off}, ef.radius, 0.09f, branchDmg,
            ef.stunDuration, ef.knockback, ef.boltPillarArtId, ef.impactRingArtId,
            0.0f, strikeSfx, ctx.fromPlayer, ef.splitDamageByTargets, ef.minSplitRatio);
    } else {
        float offFwd = ef.branchOffset * 0.55f;
        float offSide = ef.branchOffset * 0.72f;
        int branchDmg = std::max(1, static_cast<int>(std::round(static_cast<float>(baseTotalDmg) * 0.75f)));
        const Vector2 pts[4] = {
            Vector2{aimPos.x + dir.x * offFwd,   aimPos.y + dir.y * offFwd},
            Vector2{aimPos.x - dir.x * offFwd,   aimPos.y - dir.y * offFwd},
            Vector2{aimPos.x + perp.x * offSide, aimPos.y + perp.y * offSide},
            Vector2{aimPos.x - perp.x * offSide, aimPos.y - perp.y * offSide}
        };
        const float delays[4] = {0.0f, 0.06f, 0.12f, 0.18f};
        for (int i = 0; i < 4; ++i) {
            combat.SpawnThunderRiteStrike(
                pts[i], ef.radius, delays[i], branchDmg, ef.stunDuration, ef.knockback,
                ef.boltPillarArtId, ef.impactRingArtId, (i == 0 ? ef.screenFlashSec : 0.0f), strikeSfx,
                ctx.fromPlayer, ef.splitDamageByTargets, ef.minSplitRatio);
        }
    }

    // Geukseong (극성) bonus: electrified sacred barrier shield + combat buff aura for duration
    if (ctx.fromPlayer && tier >= cfg.geukseongTier) {
        auto& p = gm.Entities().GetPlayerMutable();
        int shieldAmt = std::max(1, static_cast<int>(std::round(
            static_cast<float>(ef.geukseongShieldHp) * std::max(1.0f, ctx.dosulEffectMult))));
        p.status.shieldHp = std::max(p.status.shieldHp, shieldAmt);
        p.status.shieldMaxHp = std::max(p.status.shieldMaxHp, p.status.shieldHp);
        p.status.shieldTimer = std::max(p.status.shieldTimer, ef.geukseongBuffDuration);
        p.status.electricShieldTimer = std::max(p.status.electricShieldTimer, ef.geukseongBuffDuration);
        p.status.electricShieldArtId = ef.shieldAuraArtId;
        p.status.atkBuffMult = std::max(p.status.atkBuffMult, ef.geukseongAtkMult);
        p.status.speedBuffMult = std::max(p.status.speedBuffMult, ef.geukseongSpeedMult);
        p.status.buffTimer = std::max(p.status.buffTimer, ef.geukseongBuffDuration);
        combat.SpawnFloatingText(
            Vector2{p.pos.x, p.pos.y - 36.0f},
            gm.Data().FormatText("combat.shield_gain_float", {std::to_string(shieldAmt)}),
            Color{140, 238, 255, 255}, 15.0f);
    }
}

nlohmann::json SkillManager::Serialize() const {
    nlohmann::json masteryObj = nlohmann::json::object();
    for (const auto& kv : m_mastery) {
        masteryObj[kv.first] = {
            {"tier", kv.second.tier},
            {"mastery_pct", kv.second.masteryPct},
            {"peak_stage", kv.second.peakTrialStage},
            {"total_wins", kv.second.totalTrialWins}
        };
    }
    return {
        {"unlocked_slot_count", m_unlockedSlotCount},
        {"equipped_slots", m_equippedSlots},
        {"equipped_gyeonggong", m_equippedGyeonggongId},
        {"unlocked_skills", m_unlockedSkills},
        {"mastery", masteryObj}
    };
}

void SkillManager::Deserialize(const nlohmann::json& j) {
    Reset();
    if (!j.is_object()) return;
    const auto& data = GameManager::Get().Data();
    const auto& cfg = data.GetSkillConfig();

    int slotCount = j.value("unlocked_slot_count", m_unlockedSlotCount);
    SetUnlockedSlotCount(slotCount);

    if (j.contains("unlocked_skills") && j["unlocked_skills"].is_array()) {
        for (const auto& sid : j["unlocked_skills"]) {
            UnlockSkill(sid.get<std::string>(), false);
        }
    }

    if (j.contains("mastery") && j["mastery"].is_object()) {
        for (auto it = j["mastery"].begin(); it != j["mastery"].end(); ++it) {
            if (!it.value().is_object()) continue;
            SkillMasteryState st;
            st.tier = std::clamp(it.value().value("tier", 1), 1, cfg.geukseongTier);
            st.masteryPct = std::clamp(it.value().value("mastery_pct", 0.0f), 0.0f, 100.0f);
            st.peakTrialStage = std::max(0, it.value().value("peak_stage", 0));
            st.totalTrialWins = std::max(0, it.value().value("total_wins", 0));
            m_mastery[it.key()] = st;
        }
    }

    if (j.contains("equipped_slots") && j["equipped_slots"].is_array()) {
        m_equippedSlots.assign(static_cast<size_t>(m_unlockedSlotCount), "");
        m_slotCooldowns.assign(static_cast<size_t>(m_unlockedSlotCount), 0.0f);
        size_t idx = 0;
        for (const auto& sidJson : j["equipped_slots"]) {
            if (idx >= m_equippedSlots.size()) break;
            std::string sid = sidJson.get<std::string>();
            const SkillSpec* spec = sid.empty() ? nullptr : data.GetSkillSpec(sid);
            if (spec && spec->kind == SkillKind::Active) {
                UnlockSkill(sid, false);
                m_equippedSlots[idx] = sid;
            }
            ++idx;
        }
    }

    if (j.contains("equipped_gyeonggong") && j["equipped_gyeonggong"].is_string()) {
        std::string gsid = j["equipped_gyeonggong"].get<std::string>();
        if (gsid.empty()) {
            m_equippedGyeonggongId.clear();
        } else {
            const SkillSpec* gspec = data.GetSkillSpec(gsid);
            if (gspec && gspec->kind == SkillKind::Gyeonggong) {
                UnlockSkill(gsid, false);
                m_equippedGyeonggongId = gsid;
            }
        }
        m_gyeonggongCooldown = 0.0f;
    }
    GameManager::Get().Entities().RecalculatePlayerStats();
}

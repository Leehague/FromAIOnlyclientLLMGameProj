#include "managers/EntityManager.h"
#include "managers/DataManager.h"
#include "managers/ResourceManager.h"
#include "managers/AudioManager.h"
#include "managers/MapManager.h"
#include "managers/CombatManager.h"
#include "managers/EconomyManager.h"
#include "managers/QuestManager.h"
#include "managers/SkillManager.h"
#include "managers/InputManager.h"
#include "managers/SaveManager.h"
#include "managers/UIManager.h"
#include "core/GameManager.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <queue>

static float VecLen(Vector2 v) {
    return std::sqrt(v.x * v.x + v.y * v.y);
}

static Vector2 VecNorm(Vector2 v) {
    float l = VecLen(v);
    if (l < 0.0001f) return {0.0f, 0.0f};
    return {v.x / l, v.y / l};
}

bool EntityManager::Init() {
    ResetPlayerFromSpec();
    LoadBuiltInRLModels();
    return true;
}

void EntityManager::Shutdown() {
    m_npcs.clear();
    m_monsters.clear();
    m_defeatedNamedMonsters.clear();
    m_boss = BossEntity{};
    m_mindscapeTrial = MindscapeTrialState{};
    m_mirrorSelf = MirrorSelfEntity{};
    m_mirrorRLPolicy = nullptr;
    m_bossRLPolicy = nullptr;
    m_mirrorPolicyModel.Clear();
    m_mirrorStageModels.clear();
    m_bossPolicyModels.clear();
}

void EntityManager::LoadBuiltInRLModels() {
    m_mirrorPolicyModel.Clear();
    m_mirrorStageModels.clear();
    m_bossPolicyModels.clear();

    const auto& vfs = GameManager::Get().Vfs();
    const bool headless = GameManager::Get().IsHeadless();

    auto loadModelViaVfs = [&](const std::string& relPath, RLPolicyModel& outModel) -> bool {
        nlohmann::json j;
        if (!vfs.ReadJson(relPath, j)) return false;
        return outModel.LoadFromJson(j);
    };

    if (loadModelViaVfs("data/rl_models/mirror_policy.json", m_mirrorPolicyModel)) {
        if (!headless) {
            std::cout << "[EntityManager] Loaded RL Mirror Policy: " << m_mirrorPolicyModel.Metadata().modelId
                      << " (obs=" << m_mirrorPolicyModel.ObsDim() << ", elo=" << m_mirrorPolicyModel.Metadata().eloRating << ")\n";
        }
    }

    for (int s = 1; s <= 5; ++s) {
        std::string stageRel = "data/rl_models/mirror_stage" + std::to_string(s) + ".json";
        RLPolicyModel m;
        if (loadModelViaVfs(stageRel, m)) {
            m_mirrorStageModels[s] = std::move(m);
        }
    }

    for (const auto& kv : GameManager::Get().Data().GetAllBosses()) {
        const BossSpec& bSpec = kv.second;
        std::string bossRel = !bSpec.rlModelPath.empty()
            ? bSpec.rlModelPath
            : ("data/rl_models/boss_" + bSpec.id + ".json");
        RLPolicyModel bm;
        if (loadModelViaVfs(bossRel, bm)) {
            if (!headless) {
                std::cout << "[EntityManager] Loaded RL Boss Policy (" << bSpec.id << "): "
                          << bm.Metadata().modelId << " (obs=" << bm.ObsDim() << ")\n";
            }
            m_bossPolicyModels[bSpec.id] = std::move(bm);
        }
    }
}

const RLPolicyModel* EntityManager::GetActiveMirrorPolicyModel(int stage) const {
    auto it = m_mirrorStageModels.find(stage);
    if (it != m_mirrorStageModels.end() && it->second.IsLoaded()) {
        return &it->second;
    }
    return m_mirrorPolicyModel.IsLoaded() ? &m_mirrorPolicyModel : nullptr;
}

const RLPolicyModel* EntityManager::GetBossPolicyModel(const std::string& bossId) const {
    auto it = m_bossPolicyModels.find(bossId);
    if (it != m_bossPolicyModels.end() && it->second.IsLoaded()) {
        return &it->second;
    }
    return nullptr;
}

bool EntityManager::HasLoadedMirrorPolicyModel() const {
    return m_mirrorPolicyModel.IsLoaded() || !m_mirrorStageModels.empty();
}

bool EntityManager::HasLoadedBossPolicyModel(const std::string& bossId) const {
    return GetBossPolicyModel(bossId) != nullptr;
}

EntityManager::HazardWallFeatures EntityManager::ComputeHazardAndWallFeatures(Vector2 pos, float radius, bool threatFromPlayer) const {
    HazardWallFeatures hw{};
    const auto& combat = GameManager::Get().Combat();
    const auto& mapMgr = GameManager::Get().Map();

    // 1. Nearest threatening projectile within 320px
    float bestProjDist = 320.0f;
    for (const auto& pr : combat.GetProjectiles()) {
        if (pr.lifetime <= 0.0f || pr.fromPlayer != threatFromPlayer) continue;
        Vector2 d{pr.pos.x - pos.x, pr.pos.y - pos.y};
        float dist = VecLen(d);
        if (dist < bestProjDist) {
            bestProjDist = dist;
            if (dist > 0.001f) {
                hw.projDx = d.x / dist;
                hw.projDy = d.y / dist;
            }
            hw.projProx = std::clamp(1.0f - dist / 320.0f, 0.0f, 1.0f);
            float vLen = VecLen(pr.vel);
            if (vLen > 0.01f && dist > 0.001f) {
                // dot(vel_norm, dir_from_proj_to_self)
                float approach = (pr.vel.x / vLen) * (-hw.projDx) + (pr.vel.y / vLen) * (-hw.projDy);
                hw.projApproaching = std::clamp(approach, 0.0f, 1.0f);
            } else {
                hw.projApproaching = 0.0f;
            }
        }
    }

    // 2. Most urgent active enemy telegraph AoE zone within 260px
    float bestZoneScore = 0.0f;
    for (const auto& tz : combat.GetTelegraphs()) {
        if (tz.triggered || tz.fromPlayer != threatFromPlayer) continue;
        Vector2 d{tz.pos.x - pos.x, tz.pos.y - pos.y};
        float dist = VecLen(d);
        float dangerRad = tz.radius + radius + 6.0f;
        float detectRad = std::max(dangerRad + 128.0f, 260.0f);
        if (dist >= detectRad) continue;
        float urg = std::clamp(1.0f - dist / detectRad, 0.0f, 1.0f);
        if (dist <= dangerRad) {
            urg = std::max(urg, 0.75f + 0.25f * std::clamp(tz.timer / std::max(0.1f, tz.duration), 0.0f, 1.0f));
        }
        if (urg > bestZoneScore) {
            bestZoneScore = urg;
            if (dist > 0.001f) {
                hw.zoneDx = d.x / dist;
                hw.zoneDy = d.y / dist;
            } else {
                hw.zoneDx = 0.0f;
                hw.zoneDy = 0.0f;
            }
            hw.zoneUrgency = urg;
            hw.zoneInDanger = (dist <= dangerRad) ? 1.0f : 0.0f;
        }
    }

    // 3. 4-Way wall & map prop clearance raycast up to 128px (4 tiles)
    auto measureClearance = [&](float dx, float dy) -> float {
        constexpr float kStep = 16.0f;
        constexpr int kMaxSteps = 8; // 128px
        for (int s = 1; s <= kMaxSteps; ++s) {
            Vector2 probe{pos.x + dx * (kStep * s), pos.y + dy * (kStep * s)};
            if (!mapMgr.IsCircleWalkable(probe, radius) || IsBlockedByMapProps(probe, radius)) {
                return static_cast<float>(s - 1) / static_cast<float>(kMaxSteps);
            }
        }
        return 1.0f;
    };
    hw.wallN = measureClearance(0.0f, -1.0f);
    hw.wallS = measureClearance(0.0f,  1.0f);
    hw.wallW = measureClearance(-1.0f, 0.0f);
    hw.wallE = measureClearance(1.0f,  0.0f);
    return hw;
}

void EntityManager::ResetPlayerFromSpec(const std::string& customName) {
    const auto& spec = GameManager::Get().Data().GetPlayerSpec();
    m_player = PlayerEntity{};
    SetPlayerName(customName.empty() ? spec.name : customName);
    m_player.level = spec.startLevel;
    m_player.exp = 0;
    m_player.baseStr = spec.baseStr;
    m_player.baseAgi = spec.baseAgi;
    m_player.baseInt = spec.baseInt;
    m_player.baseLuk = spec.baseLuk;
    m_player.baseDoryeok = spec.baseDoryeok;
    m_player.karmaUnlocked = false;
    m_player.goodKarma = 0;
    m_player.evilKarma = 0;
    m_player.statPoints = spec.startStatPoints;
    m_player.permanentBonusStats.clear();
    m_devBonusStats.clear();
    m_player.dir = Direction8::Down;
    m_player.facingVec = Direction8ToVector(m_player.dir);
    m_player.animState = AnimState::Idle;
    RecalculatePlayerStats();
    m_player.hp = m_player.maxHp;
    m_player.mp = static_cast<float>(m_player.maxMp);
    m_player.energy = static_cast<float>(m_player.maxEnergy);
    m_player.status.Clear();
    m_player.disguise.Clear();
    m_defeatedNamedMonsters.clear();
    m_boss.defeatedOnce = false;
    m_mindscapeTrial = MindscapeTrialState{};
    m_mirrorSelf = MirrorSelfEntity{};
    m_mirrorRLPolicy = nullptr;
}

void EntityManager::SetPlayerName(const std::string& name) {
    const auto& spec = GameManager::Get().Data().GetPlayerSpec();
    m_player.name = name.empty() ? spec.name : name;
    GameManager::Get().Resources().EnsureGlyphsForText(m_player.name);
}

void EntityManager::DevSetPlayerLevel(int newLevel) {
    const auto& spec = GameManager::Get().Data().GetPlayerSpec();
    int clamped = std::clamp(newLevel, 1, spec.maxLevel);
    int delta = clamped - m_player.level;
    m_player.level = clamped;
    m_player.exp = 0;
    if (delta > 0) {
        m_player.statPoints += delta * spec.statPointsPerLevel;
    } else if (delta < 0) {
        m_player.statPoints = std::max(0, m_player.statPoints + delta * spec.statPointsPerLevel);
    }
    GameManager::Get().Skills().RefreshUnlocksForLevel(m_player.level, false);
    RecalculatePlayerStats();
    m_player.hp = m_player.maxHp;
    m_player.mp = static_cast<float>(m_player.maxMp);
    m_player.energy = static_cast<float>(m_player.maxEnergy);
}

void EntityManager::DevAdjustBaseStat(const std::string& statKey, int delta) {
    if (delta == 0) return;
    if (statKey == "str") {
        m_player.baseStr = std::clamp(m_player.baseStr + delta, 0, 999);
    } else if (statKey == "agi") {
        m_player.baseAgi = std::clamp(m_player.baseAgi + delta, 0, 999);
    } else if (statKey == "int") {
        m_player.baseInt = std::clamp(m_player.baseInt + delta, 0, 999);
    } else if (statKey == "luk") {
        m_player.baseLuk = std::clamp(m_player.baseLuk + delta, 0, 999);
    } else if (statKey == "doryeok") {
        m_player.baseDoryeok = std::clamp(m_player.baseDoryeok + delta, 0, 999);
    } else if (statKey == "stat_points") {
        m_player.statPoints = std::clamp(m_player.statPoints + delta, 0, 999);
    } else {
        return;
    }
    RecalculatePlayerStats();
}

void EntityManager::DevAdjustKarma(int goodDelta, int evilDelta) {
    if (goodDelta == 0 && evilDelta == 0) return;
    m_player.goodKarma = std::clamp(m_player.goodKarma + goodDelta, 0, 9999);
    m_player.evilKarma = std::clamp(m_player.evilKarma + evilDelta, 0, 9999);
    if (m_player.goodKarma > 0 || m_player.evilKarma > 0) {
        m_player.karmaUnlocked = true;
    }
}

void EntityManager::DevAdjustCombatStat(const std::string& statKey, float delta) {
    if (statKey.empty() || std::abs(delta) < 1e-5f) return;
    float nextVal = m_devBonusStats[statKey] + delta;
    if (std::abs(nextVal) < 1e-4f) {
        m_devBonusStats.erase(statKey);
    } else {
        m_devBonusStats[statKey] = std::clamp(nextVal, -9999.0f, 99999.0f);
    }
    RecalculatePlayerStats();
}

float EntityManager::GetDevCombatStatBonus(const std::string& statKey) const {
    auto it = m_devBonusStats.find(statKey);
    return (it != m_devBonusStats.end()) ? it->second : 0.0f;
}

void EntityManager::DevResetAllStats() {
    const auto& spec = GameManager::Get().Data().GetPlayerSpec();
    m_player.baseStr = spec.baseStr;
    m_player.baseAgi = spec.baseAgi;
    m_player.baseInt = spec.baseInt;
    m_player.baseLuk = spec.baseLuk;
    m_player.baseDoryeok = spec.baseDoryeok;
    m_player.goodKarma = 0;
    m_player.evilKarma = 0;
    m_player.statPoints = spec.startStatPoints + std::max(0, m_player.level - 1) * spec.statPointsPerLevel;
    m_devBonusStats.clear();
    RecalculatePlayerStats();
    m_player.hp = m_player.maxHp;
    m_player.mp = static_cast<float>(m_player.maxMp);
    m_player.energy = static_cast<float>(m_player.maxEnergy);
}

void EntityManager::DevRespawnCurrentMapEnemies() {
    auto& gm = GameManager::Get();
    const std::string& mapId = gm.Map().GetCurrentMapId();
    int tx = 0, ty = 0;
    gm.Map().WorldToTile(m_player.pos, tx, ty);
    Vector2 savedPos = m_player.pos;
    m_boss.defeatedOnce = false;
    m_defeatedNamedMonsters.clear();
    OnMapChanged(mapId, tx, ty);
    m_player.pos = savedPos;
    RebuildSpatialGrids();
}

void EntityManager::RevivePlayerFull() {
    RecalculatePlayerStats();
    m_player.hp = m_player.maxHp;
    m_player.mp = static_cast<float>(m_player.maxMp);
    m_player.energy = static_cast<float>(m_player.maxEnergy);
    m_player.status.Clear();
    m_player.disguise.Clear();
    m_player.invulnTimer = 1.5f;
    m_player.attackTimer = 0.0f;
    m_player.dashTimer = 0.0f;
    m_player.dashIsRoll = false;
}

int EntityManager::GetEffectivePlayerAtk() const {
    return std::max(1, static_cast<int>(std::round(m_player.atk * m_player.status.atkBuffMult)));
}

void EntityManager::RecalculatePlayerStats() {
    const auto& spec = GameManager::Get().Data().GetPlayerSpec();
    const auto& eco = GameManager::Get().Economy();
    int lvlDelta = m_player.level - 1;
    int oldMax = m_player.maxHp;
    int oldMaxMp = m_player.maxMp;
    int oldMaxEn = m_player.maxEnergy;

    // Aggregate bonus stats from permanent quest rewards + equipped gear / passive relics + always-on passive skills
    std::unordered_map<std::string, float> combinedBonus = m_player.permanentBonusStats;
    for (const auto& kv : eco.GetEquipmentBonusStats()) {
        combinedBonus[kv.first] += kv.second;
    }
    for (const auto& kv : GameManager::Get().Skills().GetPassiveBonusStats()) {
        combinedBonus[kv.first] += kv.second;
    }
    for (const auto& kv : m_devBonusStats) {
        combinedBonus[kv.first] += kv.second;
    }
    auto getBonus = [&](const std::string& k) -> float {
        auto it = combinedBonus.find(k);
        return it != combinedBonus.end() ? it->second : 0.0f;
    };

    m_player.totalStr = std::max(0, m_player.baseStr + static_cast<int>(std::round(getBonus("str"))));
    m_player.totalAgi = std::max(0, m_player.baseAgi + static_cast<int>(std::round(getBonus("agi"))));
    m_player.totalInt = std::max(0, m_player.baseInt + static_cast<int>(std::round(getBonus("int"))));
    m_player.totalLuk = std::max(0, m_player.baseLuk + static_cast<int>(std::round(getBonus("luk"))));
    // Special stat: Doryeok (도력) — never allocatable via level-up points; scales Max Energy (기력) & Dosul Power
    m_player.totalDoryeok = std::max(0, m_player.baseDoryeok + static_cast<int>(std::round(getBonus("doryeok"))));

    // Primary + Special stat scaling + flat bonus stats:
    // STR: +2 ATK, +6 MaxHP | AGI: +0.5 DEF, +2 MaxEnergy, +1.5% MoveSpeed, +0.8% Crit
    // INT: +8 MaxMP (내공), +0.08 MP/s (low natural regen), +2% Martial/SkillPower
    // LUK: +1.2% Crit, +2% CritDmg, +0.6% Evasion, +2% Gold
    // Special DORYEOK (도력): +15 MaxEnergy (기력), +8% Dosul Power
    m_player.maxHp = std::max(10, spec.baseMaxHp + lvlDelta * spec.hpPerLevel + eco.GetEquipmentHpBonus() + m_player.totalStr * 6
                     + static_cast<int>(std::round(getBonus("max_hp"))));
    m_player.maxMp = std::max(10, spec.baseMaxMp + lvlDelta * spec.mpPerLevel + m_player.totalInt * 8
                     + static_cast<int>(std::round(getBonus("max_mp"))));
    m_player.maxEnergy = std::max(10, spec.baseMaxEnergy + lvlDelta * spec.energyPerLevel + m_player.totalAgi * 2
                         + m_player.totalDoryeok * spec.doryeokEnergyPerPoint
                         + static_cast<int>(std::round(getBonus("max_energy"))));
    m_player.atk = std::max(1, spec.baseAtk + lvlDelta * spec.atkPerLevel + eco.GetEquipmentAtkBonus() + m_player.totalStr * 2
                   + static_cast<int>(std::round(getBonus("atk"))));
    m_player.def = std::max(0, spec.baseDef + lvlDelta * spec.defPerLevel + eco.GetEquipmentDefBonus() + (m_player.totalAgi / 2)
                   + static_cast<int>(std::round(getBonus("def"))));

    // Keep both MP (내공) and Energy (기력) natural regeneration intentionally low to reward recovery skills
    m_player.mpRegenPerSec = std::max(0.1f, spec.mpRegenPerSec + static_cast<float>(m_player.totalInt) * 0.08f);
    m_player.energyRegenPerSec = spec.energyRegenPerSec;
    m_player.moveSpeedMult = std::clamp(1.0f + static_cast<float>(m_player.totalAgi) * 0.015f + getBonus("move_speed_pct") * 0.01f, 0.30f, 3.00f);
    m_player.critChancePct = std::clamp(
        static_cast<float>(m_player.totalAgi) * 0.8f + static_cast<float>(m_player.totalLuk) * 1.2f + getBonus("crit_chance"),
        0.0f, 85.0f);
    m_player.critDamageMult = std::max(1.0f, 1.5f + (static_cast<float>(m_player.totalLuk) * 2.0f + getBonus("crit_damage")) * 0.01f);
    m_player.evasionPct = std::clamp(static_cast<float>(m_player.totalLuk) * 0.6f + getBonus("evasion"), 0.0f, 60.0f);
    m_player.lifestealPct = std::clamp(getBonus("lifesteal"), 0.0f, 50.0f);
    m_player.skillPowerMult = std::max(0.10f, 1.0f + (static_cast<float>(m_player.totalInt) * 2.0f + getBonus("skill_power")) * 0.01f);
    m_player.dosulPowerMult = std::max(0.10f, m_player.skillPowerMult
                              + (static_cast<float>(m_player.totalDoryeok) * spec.doryeokDosulPowerPctPerPoint
                                 + getBonus("dosul_power")) * 0.01f);
    m_player.goldBonusPct = std::max(0.0f, static_cast<float>(m_player.totalLuk) * 2.0f + getBonus("gold_bonus"));
    m_player.armorPen = std::max(0, static_cast<int>(std::round(getBonus("armor_pen"))));

    if (m_player.maxHp > oldMax && oldMax > 0) {
        m_player.hp += (m_player.maxHp - oldMax);
    }
    if (m_player.maxMp > oldMaxMp && oldMaxMp > 0) {
        m_player.mp += static_cast<float>(m_player.maxMp - oldMaxMp);
    }
    if (m_player.maxEnergy > oldMaxEn && oldMaxEn > 0) {
        m_player.energy += static_cast<float>(m_player.maxEnergy - oldMaxEn);
    }
    m_player.hp = std::clamp(m_player.hp, 0, m_player.maxHp);
    m_player.mp = std::clamp(m_player.mp, 0.0f, static_cast<float>(m_player.maxMp));
    m_player.energy = std::clamp(m_player.energy, 0.0f, static_cast<float>(m_player.maxEnergy));
}

bool EntityManager::AllocateStatPoint(PrimaryStat stat) {
    if (m_player.statPoints <= 0) return false;
    m_player.statPoints--;
    switch (stat) {
        case PrimaryStat::Strength:     m_player.baseStr++; break;
        case PrimaryStat::Agility:      m_player.baseAgi++; break;
        case PrimaryStat::Intelligence: m_player.baseInt++; break;
        case PrimaryStat::Luck:         m_player.baseLuk++; break;
    }
    RecalculatePlayerStats();
    GameManager::Get().Save().TriggerAutoSave();
    return true;
}

int EntityManager::GetInvestedStatPoints() const {
    const auto& spec = GameManager::Get().Data().GetPlayerSpec();
    return std::max(0, m_player.baseStr - spec.baseStr) +
           std::max(0, m_player.baseAgi - spec.baseAgi) +
           std::max(0, m_player.baseInt - spec.baseInt) +
           std::max(0, m_player.baseLuk - spec.baseLuk);
}

bool EntityManager::ResetAllocatedStats(int goldCost) {
    const auto& data = GameManager::Get().Data();
    const auto& spec = data.GetPlayerSpec();
    int invested = GetInvestedStatPoints();
    if (invested <= 0) {
        GameManager::Get().AddToast(data.GetText("toast.dosa_reset_none"), ORANGE, 2.2f);
        return false;
    }
    if (goldCost > 0 && !GameManager::Get().Economy().SpendGold(goldCost)) {
        GameManager::Get().AddToast(data.FormatText("toast.gold_insufficient", {std::to_string(goldCost)}), RED, 2.0f);
        return false;
    }
    m_player.baseStr = spec.baseStr;
    m_player.baseAgi = spec.baseAgi;
    m_player.baseInt = spec.baseInt;
    m_player.baseLuk = spec.baseLuk;
    m_player.statPoints += invested;
    RecalculatePlayerStats();
    GameManager::Get().AddToast(
        data.FormatText("toast.dosa_reset_ok", {std::to_string(invested)}), SKYBLUE, 3.0f);
    GameManager::Get().Save().TriggerAutoSave();
    return true;
}

bool EntityManager::ApplyInnkeeperMeal(int tier) {
    const auto& data = GameManager::Get().Data();
    int cost = (tier >= 2) ? 70 : 40;
    if (!GameManager::Get().Economy().SpendGold(cost)) {
        GameManager::Get().AddToast(data.FormatText("toast.gold_insufficient", {std::to_string(cost)}), RED, 2.0f);
        return false;
    }
    m_player.hp = m_player.maxHp;
    m_player.mp = static_cast<float>(m_player.maxMp);
    m_player.energy = static_cast<float>(m_player.maxEnergy);
    if (tier >= 2) {
        m_player.status.atkBuffMult = std::max(m_player.status.atkBuffMult, 1.25f);
        m_player.status.speedBuffMult = std::max(m_player.status.speedBuffMult, 1.15f);
        m_player.status.buffTimer = std::max(m_player.status.buffTimer, 120.0f);
        m_player.status.shieldHp = std::max(m_player.status.shieldHp, 60);
        m_player.status.shieldMaxHp = std::max(m_player.status.shieldMaxHp, 60);
        m_player.status.shieldTimer = std::max(m_player.status.shieldTimer, 120.0f);
        GameManager::Get().AddToast(data.GetText("toast.inn_meal2_ok"), GOLD, 3.0f);
    } else {
        m_player.status.atkBuffMult = std::max(m_player.status.atkBuffMult, 1.15f);
        m_player.status.speedBuffMult = std::max(m_player.status.speedBuffMult, 1.10f);
        m_player.status.buffTimer = std::max(m_player.status.buffTimer, 90.0f);
        GameManager::Get().AddToast(data.GetText("toast.inn_meal1_ok"), LIME, 2.8f);
    }
    GameManager::Get().Save().TriggerAutoSave();
    return true;
}

bool EntityManager::ApplyDosaBlessing(int goldCost) {
    const auto& data = GameManager::Get().Data();
    if (goldCost > 0 && !GameManager::Get().Economy().SpendGold(goldCost)) {
        GameManager::Get().AddToast(data.FormatText("toast.gold_insufficient", {std::to_string(goldCost)}), RED, 2.0f);
        return false;
    }
    m_player.mp = static_cast<float>(m_player.maxMp);
    m_player.energy = static_cast<float>(m_player.maxEnergy);
    m_player.status.shieldHp = std::max(m_player.status.shieldHp, 60);
    m_player.status.shieldMaxHp = std::max(m_player.status.shieldMaxHp, 60);
    m_player.status.shieldTimer = std::max(m_player.status.shieldTimer, 120.0f);
    GameManager::Get().AddToast(data.GetText("toast.dosa_blessing_ok"), SKYBLUE, 2.8f);
    GameManager::Get().Save().TriggerAutoSave();
    return true;
}

bool EntityManager::TryGatherNearHerb() {
    auto& mapMgr = GameManager::Get().Map();
    const auto& data = GameManager::Get().Data();
    int tx = 0, ty = 0;
    if (!mapMgr.FindNearestSpecialTile(m_player.pos, "herb", 1.35f, tx, ty)) {
        return false;
    }
    int key = ty * 1000 + tx;
    auto it = m_gatherCooldowns.find(key);
    if (it != m_gatherCooldowns.end() && it->second > 0.0f) {
        GameManager::Get().AddToast(data.GetText("toast.herb_cooldown"), ORANGE, 1.8f);
        return false;
    }
    m_gatherCooldowns[key] = 8.0f;
    Vector2 tileCenter = mapMgr.TileToWorldCenter(tx, ty);
    GameManager::Get().Combat().SpawnFloatingText(
        Vector2{tileCenter.x, tileCenter.y - 14.0f}, data.GetText("combat.herb_gather_float"), LIME, 16.0f);
    GameManager::Get().Quests().NotifyGathered("herb");
    // Bonus small HP/MP recovery from fresh mountain herb fragrance
    m_player.hp = std::min(m_player.maxHp, m_player.hp + 8);
    m_player.mp = std::min(static_cast<float>(m_player.maxMp), m_player.mp + 10.0f);
    return true;
}

bool EntityManager::TryInteractWarp() {
    if (m_player.warpCooldownTimer > 0.0f) return false;
    auto& mapMgr = GameManager::Get().Map();
    if (const WarpSpec* warp = mapMgr.FindNearestInteractableWarp(m_player.pos, MapManager::kWarpInteractRangePx)) {
        std::string blockReason;
        if (mapMgr.IsWarpBlocked(*warp, &blockReason)) {
            if (m_warpBlockToastCooldown <= 0.0f) {
                GameManager::Get().AddToast(blockReason, RED, 3.0f);
                m_warpBlockToastCooldown = 2.0f;
            }
            return false;
        }
        GameManager::Get().ChangeMap(warp->targetMap, warp->targetTileX, warp->targetTileY, true);
        return true;
    }
    return false;
}

void EntityManager::GrantStatPoints(int points, bool showToast) {
    if (points <= 0) return;
    m_player.statPoints += points;
    if (showToast) {
        GameManager::Get().AddToast(
            GameManager::Get().Data().FormatText("toast.stat_point_gain", {std::to_string(points)}),
            GOLD, 2.8f);
    }
}

void EntityManager::UnlockKarmaIfNeeded() {
    if (!m_player.karmaUnlocked) {
        m_player.karmaUnlocked = true;
    }
}

void EntityManager::GrantKarma(int goodDelta, int evilDelta, bool showToast) {
    if (goodDelta == 0 && evilDelta == 0) return;
    m_player.karmaUnlocked = true;
    m_player.goodKarma = std::max(0, m_player.goodKarma + goodDelta);
    m_player.evilKarma = std::max(0, m_player.evilKarma + evilDelta);
    if (showToast) {
        const auto& data = GameManager::Get().Data();
        if (goodDelta > 0) {
            GameManager::Get().AddToast(
                data.FormatText("toast.karma_good_gain", {std::to_string(goodDelta), std::to_string(m_player.goodKarma)}),
                LIME, 3.0f);
        }
        if (evilDelta > 0) {
            GameManager::Get().AddToast(
                data.FormatText("toast.karma_evil_gain", {std::to_string(evilDelta), std::to_string(m_player.evilKarma)}),
                Color{235, 110, 90, 255}, 3.0f);
        }
    }
}

std::string EntityManager::FormatBonusStatsSummary(const std::unordered_map<std::string, float>& bonusStats) const {
    const auto& data = GameManager::Get().Data();
    if (bonusStats.empty()) return data.GetText("stats.source_none");

    static const std::vector<std::string> kOrder = {
        "doryeok", "dosul_power", "max_energy",
        "atk", "def", "max_hp", "max_mp",
        "str", "agi", "int", "luk", "crit_chance", "crit_damage",
        "evasion", "lifesteal", "skill_power", "armor_pen", "gold_bonus", "move_speed_pct"
    };
    auto isPercent = [](const std::string& k) {
        return k == "crit_chance" || k == "crit_damage" || k == "evasion" ||
               k == "lifesteal" || k == "skill_power" || k == "dosul_power" || k == "gold_bonus" || k == "move_speed_pct";
    };

    std::string out;
    auto appendEntry = [&](const std::string& k, float v) {
        if (std::abs(v) < 0.001f) return;
        if (!out.empty()) out += ", ";
        std::string keyName = "stats.extra." + k;
        std::string label = data.GetText(keyName);
        if (label == keyName) label = k;
        char buf[32];
        if (std::abs(v - std::round(v)) < 0.01f) {
            std::snprintf(buf, sizeof(buf), "%+d%s", static_cast<int>(std::round(v)), isPercent(k) ? "%" : "");
        } else {
            std::snprintf(buf, sizeof(buf), "%+.1f%s", v, isPercent(k) ? "%" : "");
        }
        out += label + " " + buf;
    };

    for (const auto& k : kOrder) {
        auto it = bonusStats.find(k);
        if (it != bonusStats.end()) appendEntry(k, it->second);
    }
    for (const auto& kv : bonusStats) {
        if (std::find(kOrder.begin(), kOrder.end(), kv.first) == kOrder.end()) {
            appendEntry(kv.first, kv.second);
        }
    }
    return out.empty() ? data.GetText("stats.source_none") : out;
}

void EntityManager::GrantPermanentBonusStats(const std::unordered_map<std::string, float>& bonusStats, bool showToast) {
    if (bonusStats.empty()) return;
    for (const auto& kv : bonusStats) {
        m_player.permanentBonusStats[kv.first] += kv.second;
    }
    RecalculatePlayerStats();
    if (showToast) {
        GameManager::Get().AddToast(
            GameManager::Get().Data().FormatText("toast.quest_bonus_stats", {FormatBonusStatsSummary(bonusStats)}),
            SKYBLUE, 3.6f);
    }
}

void EntityManager::GainExp(int amount) {
    if (amount <= 0) return;
    const auto& data = GameManager::Get().Data();
    const auto& spec = data.GetPlayerSpec();
    m_player.exp += amount;

    while (m_player.level < spec.maxLevel && m_player.exp >= GetExpToNextLevel()) {
        m_player.exp -= GetExpToNextLevel();
        m_player.level++;
        m_player.statPoints += spec.statPointsPerLevel;
        RecalculatePlayerStats();
        m_player.hp = m_player.maxHp;
        m_player.mp = static_cast<float>(m_player.maxMp);
        m_player.energy = static_cast<float>(m_player.maxEnergy);
        GameManager::Get().Skills().RefreshUnlocksForLevel(m_player.level, true);
        GameManager::Get().Audio().PlaySfx("sfx_level_up");
        std::string lvlStr = std::to_string(m_player.level);
        GameManager::Get().Combat().SpawnFloatingText(
            Vector2{m_player.pos.x, m_player.pos.y - 26.0f},
            data.FormatText("combat.level_up_float", {lvlStr}), GOLD, 22.0f);
        GameManager::Get().AddToast(data.FormatText("toast.level_up", {lvlStr}), GOLD, 3.0f);
        if (spec.statPointsPerLevel > 0) {
            GameManager::Get().AddToast(
                data.FormatText("toast.stat_point_gain", {std::to_string(spec.statPointsPerLevel)}),
                SKYBLUE, 3.0f);
        }
    }
}

void EntityManager::OnMapChanged(const std::string& mapId, int spawnTileX, int spawnTileY) {
    auto& mapMgr = GameManager::Get().Map();
    auto& data = GameManager::Get().Data();

    m_player.pos = mapMgr.TileToWorldCenter(spawnTileX, spawnTileY);
    m_player.warpCooldownTimer = 0.65f;
    m_player.dashTimer = 0.0f;
    m_player.dashIsRoll = false;
    m_player.dosulCastTimer = 0.0f;
    m_player.dosulHaloTimer = 0.0f;
    GameManager::Get().Skills().CancelActiveCast(false, false);
    m_gatherCooldowns.clear();
    m_lootDrops.clear();
    m_relayPulses.clear();
    m_captainAlerted = false;
    m_activatedObjects.clear();
    m_puzzleGroupProgress.clear();
    m_escort = EscortMissionState{};

    // Populate NPCs for this map
    m_npcs.clear();
    for (const auto& ns : data.GetAllNpcs()) {
        if (ns.mapId == mapId) {
            NpcEntity ne;
            ne.specId = ns.id;
            ne.pos = mapMgr.TileToWorldCenter(ns.tileX, ns.tileY);
            m_npcs.push_back(ne);
        }
    }

    // Populate Field Monsters & Stealth Guards
    m_monsters.clear();
    const MapSpec* ms = data.GetMapSpec(mapId);
    if (ms) {
        for (const auto& sp : ms->monsterSpawns) {
            const MonsterSpec* mspec = data.GetMonsterSpec(sp.monsterId);
            if (!mspec) continue;
            if (mspec->isNamed && IsNamedMonsterDefeated(mspec->id)) {
                continue; // Already-defeated named enemy stays permanently defeated
            }
            MonsterEntity me;
            me.instanceId = m_nextMonsterInstanceId++;
            me.specId = mspec->id;
            me.spawnPos = mapMgr.TileToWorldCenter(sp.tileX, sp.tileY);
            me.pos = me.spawnPos;
            me.patrolTarget = me.spawnPos;
            Vector2 fDir = VecNorm(sp.initialFacing);
            me.facingDir = (VecLen(fDir) > 0.1f) ? fDir : Vector2{0.0f, 1.0f};
            for (const auto& pt : sp.patrolTiles) {
                me.patrolWaypoints.push_back(mapMgr.TileToWorldCenter(static_cast<int>(pt.x), static_cast<int>(pt.y)));
            }
            me.hp = mspec->maxHp;
            me.maxHp = mspec->maxHp;
            me.alive = true;
            me.provokedByPlayer = false;
            me.aggroState = EvaluateMonsterAggroState(*mspec, me);
            m_monsters.push_back(std::move(me));
        }

        // Populate Boss
        bool wasDefeated = m_boss.defeatedOnce;
        m_boss = BossEntity{};
        m_boss.defeatedOnce = wasDefeated;
        if (ms->bossSpawn.hasBoss) {
            const BossSpec* bspec = data.GetBossSpec(ms->bossSpawn.bossId);
            if (bspec) {
                m_boss.active = true;
                m_boss.specId = bspec->id;
                m_boss.spawnPos = mapMgr.TileToWorldCenter(ms->bossSpawn.tileX, ms->bossSpawn.tileY);
                m_boss.pos = m_boss.spawnPos;
                m_boss.hp = bspec->maxHp;
                m_boss.maxHp = bspec->maxHp;
                m_boss.alive = (ms->bossSpawn.bossId == "dokkaebi_king") ? !wasDefeated : true;
                m_boss.enraged = false;
                m_boss.fireballTimer = 2.4f;
                m_boss.aoeTimer = 3.8f;
                m_boss.chargeTimer = 5.5f;
                m_boss.actionCooldowns.fill(0.0f);
                m_boss.btDecisionTimer = 0.0f;
                m_boss.summonedCount = 0;
            }
        }
    }

    // Configure & populate AOI SpatialGrids for the newly loaded map dimensions
    float worldW = static_cast<float>(std::max(1, mapMgr.GetWidth() * mapMgr.GetTileSize()));
    float worldH = static_cast<float>(std::max(1, mapMgr.GetHeight() * mapMgr.GetTileSize()));
    m_monsterGrid.Configure(worldW, worldH, kSpatialCellPx);
    m_npcGrid.Configure(worldW, worldH, kSpatialCellPx);
    RebuildSpatialGrids();

    if (mapId != "map_mindscape") {
        m_mirrorSelf = MirrorSelfEntity{};
        if (m_mindscapeTrial.active) {
            m_mindscapeTrial = MindscapeTrialState{};
        }
    }
}

void EntityManager::RebuildSpatialGrids() {
    m_npcGrid.ClearEntries();
    for (size_t i = 0; i < m_npcs.size(); ++i) {
        m_npcGrid.Insert(i, m_npcs[i].pos);
    }
    m_monsterGrid.ClearEntries();
    for (size_t i = 0; i < m_monsters.size(); ++i) {
        if (m_monsters[i].alive) {
            m_monsterGrid.Insert(i, m_monsters[i].pos);
        }
    }
}

void EntityManager::QueryMonstersInRadius(Vector2 center, float radius, std::vector<size_t>& outIndices) const {
    m_monsterGrid.QueryCircle(center, radius, outIndices);
}

void EntityManager::QueryMonstersInRect(Rectangle rect, std::vector<size_t>& outIndices) const {
    m_monsterGrid.QueryRect(rect, outIndices);
}

void EntityManager::QueryNpcsInRadius(Vector2 center, float radius, std::vector<size_t>& outIndices) const {
    m_npcGrid.QueryCircle(center, radius, outIndices);
}

void EntityManager::QueryNpcsInRect(Rectangle rect, std::vector<size_t>& outIndices) const {
    m_npcGrid.QueryRect(rect, outIndices);
}

bool EntityManager::IsBlockedByMapProps(Vector2 worldPos, float radius) const {
    const auto& mapMgr = GameManager::Get().Map();
    const MapSpec* ms = GameManager::Get().Data().GetMapSpec(mapMgr.GetCurrentMapId());
    if (!ms || ms->interactables.empty()) return false;
    for (const auto& obj : ms->interactables) {
        if (obj.collisionRadius <= 0.0f) continue;
        Vector2 p = mapMgr.TileToWorldCenter(obj.tileX, obj.tileY);
        float dx = worldPos.x - p.x;
        float dy = worldPos.y - p.y;
        float minD = radius + obj.collisionRadius;
        if (dx * dx + dy * dy < minD * minD) return true;
    }
    return false;
}

void EntityManager::MoveEntityWithCollision(Vector2& pos, float radius, Vector2 delta) {
    auto& mapMgr = GameManager::Get().Map();
    const MapSpec* ms = GameManager::Get().Data().GetMapSpec(mapMgr.GetCurrentMapId());
    auto isPropBlocked = [&](Vector2 curPos, Vector2 tryPos) -> bool {
        if (!ms || ms->interactables.empty()) return false;
        for (const auto& obj : ms->interactables) {
            if (obj.collisionRadius <= 0.0f) continue;
            Vector2 op = mapMgr.TileToWorldCenter(obj.tileX, obj.tileY);
            float minD = radius + obj.collisionRadius;
            float tdx = tryPos.x - op.x, tdy = tryPos.y - op.y;
            float tryD2 = tdx * tdx + tdy * tdy;
            if (tryD2 < minD * minD) {
                // Allow escaping if already overlapping (never trap entity inside a prop)
                float cdx = curPos.x - op.x, cdy = curPos.y - op.y;
                float curD2 = cdx * cdx + cdy * cdy;
                if (tryD2 <= curD2) return true;
            }
        }
        return false;
    };

    Vector2 tryX{pos.x + delta.x, pos.y};
    if (mapMgr.IsCircleWalkable(tryX, radius) && !isPropBlocked(pos, tryX)) {
        pos.x = tryX.x;
    }
    Vector2 tryY{pos.x, pos.y + delta.y};
    if (mapMgr.IsCircleWalkable(tryY, radius) && !isPropBlocked(pos, tryY)) {
        pos.y = tryY.y;
    }
}

const NpcSpec* EntityManager::FindNearestInteractableNpc(float maxRange) const {
    const auto& data = GameManager::Get().Data();
    const NpcSpec* best = nullptr;
    float bestDistSq = maxRange * maxRange;
    m_npcGrid.QueryCircle(m_player.pos, maxRange + 32.0f, m_queryScratch);
    for (size_t idx : m_queryScratch) {
        if (idx >= m_npcs.size()) continue;
        const auto& npc = m_npcs[idx];
        float dx = npc.pos.x - m_player.pos.x;
        float dy = npc.pos.y - m_player.pos.y;
        float d2 = dx * dx + dy * dy;
        if (d2 <= bestDistSq) {
            bestDistSq = d2;
            best = data.GetNpcSpec(npc.specId);
        }
    }
    return best;
}

void EntityManager::MarkNamedMonsterDefeated(const std::string& monsterId) {
    if (monsterId.empty()) return;
    if (m_defeatedNamedMonsters.insert(monsterId).second) {
        GameManager::Get().Save().TriggerAutoSave();
    }
    GameManager::Get().Audio().SyncBgmImmediate();
}

bool EntityManager::IsNamedMonsterDefeated(const std::string& monsterId) const {
    return !monsterId.empty() && m_defeatedNamedMonsters.count(monsterId) > 0;
}

bool EntityManager::ActivatePlayerDisguise(float duration, float searchRadius, float fixedFallbackSpeed) {
    const auto& data = GameManager::Get().Data();
    const auto& res = GameManager::Get().Resources();
    const auto& mapMgr = GameManager::Get().Map();
    auto& combat = GameManager::Get().Combat();

    float dur = std::max(1.0f, duration);
    float rad = std::max(32.0f, searchRadius);
    float fallbackSpd = std::max(20.0f, fixedFallbackSpeed);

    struct DisguiseCandidate {
        bool valid = false;
        float distSq = 1e30f;
        PlayerDisguiseState state;
    };

    DisguiseCandidate bestInRange;
    DisguiseCandidate bestAny;

    auto consider = [&](float d2, const PlayerDisguiseState& st) {
        if (d2 < bestAny.distSq) {
            bestAny.valid = true;
            bestAny.distSq = d2;
            bestAny.state = st;
        }
        if (d2 <= rad * rad && d2 < bestInRange.distSq) {
            bestInRange.valid = true;
            bestInRange.distSq = d2;
            bestInRange.state = st;
        }
    };

    // 1. Live monsters on current map (inherit monster's actual moveSpeed)
    for (const auto& m : m_monsters) {
        if (!m.alive) continue;
        const MonsterSpec* mSpec = data.GetMonsterSpec(m.specId);
        if (!mSpec || mSpec->artId <= 0) continue;
        float dx = m.pos.x - m_player.pos.x;
        float dy = m.pos.y - m_player.pos.y;
        float d2 = dx * dx + dy * dy;

        PlayerDisguiseState st;
        st.active = true;
        st.targetName = mSpec->name;
        st.sourceKind = "monster";
        st.artId = mSpec->artId;
        st.frameW = std::max(1, mSpec->frameSize);
        st.frameH = std::max(1, mSpec->frameSize);
        st.frames = std::max(1, mSpec->frames);
        float rs = (mSpec->renderSize > 1.0f) ? mSpec->renderSize : static_cast<float>(st.frameW);
        st.renderW = rs;
        st.renderH = rs;
        st.pivotYRatio = 0.62f;
        st.moveSpeed = (mSpec->moveSpeed > 0.1f) ? mSpec->moveSpeed : fallbackSpd;
        consider(d2, st);
    }

    // 2. NPCs on current map (stationary -> assign slow fallback speed)
    for (const auto& npc : m_npcs) {
        const NpcSpec* nSpec = data.GetNpcSpec(npc.specId);
        if (!nSpec || nSpec->artId <= 0) continue;
        float dx = npc.pos.x - m_player.pos.x;
        float dy = npc.pos.y - m_player.pos.y;
        float d2 = dx * dx + dy * dy;

        PlayerDisguiseState st;
        st.active = true;
        st.targetName = nSpec->name;
        st.sourceKind = "npc";
        st.artId = nSpec->artId;
        st.frameW = std::max(1, nSpec->frameSize);
        st.frameH = std::max(1, nSpec->frameSize);
        st.frames = std::max(1, nSpec->frames);
        float rs = (nSpec->renderSize > 1.0f) ? nSpec->renderSize : static_cast<float>(st.frameW);
        st.renderW = rs;
        st.renderH = rs;
        st.pivotYRatio = 0.65f;
        st.moveSpeed = fallbackSpd;
        consider(d2, st);
    }

    // 3. Map Objects / Props on current map (fixed objects -> assign slow fallback speed)
    if (const MapSpec* ms = data.GetMapSpec(mapMgr.GetCurrentMapId())) {
        for (const auto& obj : ms->interactables) {
            if (obj.artId <= 0) continue;
            Vector2 pos = mapMgr.TileToWorldCenter(obj.tileX, obj.tileY);
            float dx = pos.x - m_player.pos.x;
            float dy = pos.y - m_player.pos.y;
            float d2 = dx * dx + dy * dy;

            const Texture2D& tex = res.GetTexture(obj.artId);
            int fCount = std::max(1, obj.frames);

            PlayerDisguiseState st;
            st.active = true;
            st.targetName = !obj.label.empty() ? obj.label : data.GetText("world.disguise_default_prop");
            st.sourceKind = "prop";
            st.artId = obj.artId;
            st.frameW = (tex.width > 0) ? std::max(1, tex.width / fCount) : 64;
            st.frameH = (tex.height > 0) ? std::max(1, tex.height) : 64;
            st.frames = fCount;
            st.renderW = (obj.renderW > 1.0f) ? obj.renderW : 40.0f;
            st.renderH = (obj.renderH > 1.0f) ? obj.renderH : 40.0f;
            st.pivotYRatio = obj.pivotYRatio;
            st.moveSpeed = fallbackSpd;
            consider(d2, st);
        }
    }

    PlayerDisguiseState chosen;
    if (bestInRange.valid) {
        chosen = bestInRange.state;
    } else if (bestAny.valid) {
        chosen = bestAny.state;
    } else {
        // Fallback default prop (Joseon brazier, art_id 701)
        const Texture2D& tex = res.GetTexture(701);
        chosen.active = true;
        chosen.targetName = data.GetText("world.disguise_default_prop");
        chosen.sourceKind = "prop";
        chosen.artId = 701;
        chosen.frameW = (tex.width > 0) ? tex.width : 64;
        chosen.frameH = (tex.height > 0) ? tex.height : 64;
        chosen.frames = 1;
        chosen.renderW = 42.0f;
        chosen.renderH = 42.0f;
        chosen.pivotYRatio = 0.72f;
        chosen.moveSpeed = fallbackSpd;
    }

    chosen.timer = dur;
    chosen.duration = dur;
    chosen.animTimer = 0.0f;
    chosen.animFrame = 0;
    chosen.facingLeft = (m_player.facingVec.x < 0.0f);
    m_player.disguise = chosen;

    GameManager::Get().Resources().EnsureGlyphsForText(m_player.disguise.targetName);
    combat.SpawnVisualEffect(m_player.pos, 0.0f, 1.3f, 602, 0.35f, Color{140, 245, 210, 235});
    GameManager::Get().AddToast(
        data.FormatText("toast.disguise_activated", {
            m_player.disguise.targetName,
            std::to_string(static_cast<int>(std::round(m_player.disguise.moveSpeed))),
            std::to_string(static_cast<int>(std::round(dur)))
        }),
        Color{120, 245, 205, 255}, 3.2f);
    return true;
}

void EntityManager::CancelPlayerDisguise(bool showToast) {
    if (!m_player.disguise.active) return;
    m_player.disguise.Clear();
    GameManager::Get().Combat().SpawnVisualEffect(m_player.pos, 0.0f, 1.0f, 602, 0.28f, Color{190, 225, 215, 200});
    if (showToast) {
        GameManager::Get().AddToast(
            GameManager::Get().Data().GetText("toast.disguise_ended"),
            Color{200, 220, 210, 255}, 2.2f);
    }
}

void EntityManager::Update(float dt) {
    for (auto it = m_relayPulses.begin(); it != m_relayPulses.end();) {
        it->timer -= dt;
        if (it->timer <= 0.0f) it = m_relayPulses.erase(it);
        else ++it;
    }
    UpdatePlayer(dt);
    UpdateNpcs(dt);
    UpdateMonsters(dt);
    UpdateBoss(dt);
    UpdateMirrorSelf(dt);
    UpdateEscortMission(dt);
    UpdateLootDrops(dt);
    RebuildSpatialGrids();
}

void EntityManager::UpdatePlayer(float dt) {
    const auto& spec = GameManager::Get().Data().GetPlayerSpec();
    auto& ui = GameManager::Get().UI();

    if (m_player.invulnTimer > 0.0f) m_player.invulnTimer -= dt;
    if (m_player.hitFlashTimer > 0.0f) m_player.hitFlashTimer -= dt;
    if (m_player.attackCooldownTimer > 0.0f) m_player.attackCooldownTimer -= dt;
    if (m_player.skillCooldownTimer > 0.0f) m_player.skillCooldownTimer -= dt;
    if (m_player.dashCooldownTimer > 0.0f) m_player.dashCooldownTimer -= dt;
    if (m_player.warpCooldownTimer > 0.0f) m_player.warpCooldownTimer -= dt;
    if (m_warpBlockToastCooldown > 0.0f) m_warpBlockToastCooldown = std::max(0.0f, m_warpBlockToastCooldown - dt);
    if (m_player.dosulHaloTimer > 0.0f) {
        m_player.dosulHaloTimer = std::max(0.0f, m_player.dosulHaloTimer - dt);
    }
    if (m_player.disguise.active) {
        m_player.disguise.timer -= dt;
        if (m_player.disguise.timer <= 0.0f) {
            CancelPlayerDisguise(true);
        }
    }
    if (m_player.attackComboWindowTimer > 0.0f) {
        m_player.attackComboWindowTimer = std::max(0.0f, m_player.attackComboWindowTimer - dt);
        if (m_player.attackComboWindowTimer <= 0.0f) {
            m_player.attackComboStep = 0;
        }
    }

    // Tick herb gather tile cooldowns
    for (auto it = m_gatherCooldowns.begin(); it != m_gatherCooldowns.end();) {
        it->second -= dt;
        if (it->second <= 0.0f) it = m_gatherCooldowns.erase(it);
        else ++it;
    }

    // Passive MP (내공) & Energy (기력) regeneration (intentionally kept low to encourage recovery skills)
    m_player.mp = std::min(static_cast<float>(m_player.maxMp), m_player.mp + m_player.mpRegenPerSec * dt);
    m_player.energy = std::min(static_cast<float>(m_player.maxEnergy), m_player.energy + m_player.energyRegenPerSec * dt);
    m_player.status.Update(dt);

    // Block movement/combat inputs while modal UI, headless RL control, player stun, or move-locked skill cast is active
    bool uiBlocking = m_headlessPlayerControlled || ui.IsBlockingGameplayInput();
    bool stunned = m_player.status.IsStunned();
    auto& skillsMgr = GameManager::Get().Skills();
    if (stunned && skillsMgr.IsCasting()) {
        skillsMgr.OnPlayerStunned();
    }
    bool castLocked = skillsMgr.IsCastMoveLocked();
    const auto& input = GameManager::Get().Input();

    // Quick consumable hotkeys (freely assignable 4 slots with 0.4s global cooldown)
    if (!uiBlocking && !stunned) {
        for (int qi = 0; qi < EconomyManager::kQuickItemSlotCount; ++qi) {
            if (input.IsActionPressed(QuickItemSlotToInputAction(qi))) {
                GameManager::Get().Economy().UseQuickItemSlot(qi);
                break;
            }
        }
    }

    // Interact with NPC, map puzzle/clue/stealth/escort object, interact-only warp, or nearby herb tile
    if (!uiBlocking && !stunned && !castLocked && input.IsActionPressed(InputAction::Interact)) {
        if (const NpcSpec* npc = FindNearestInteractableNpc(54.0f)) {
            ui.InteractWithNpc(*npc);
            return;
        }
        if (TryInteractMapObject()) {
            return;
        }
        if (TryInteractWarp()) {
            return;
        }
        if (TryGatherNearHerb()) {
            return;
        }
    }

    // 8-Direction Movement Input (customizable via InputManager)
    float ix = 0.0f;
    float iy = 0.0f;
    if (!uiBlocking && !stunned && !castLocked) {
        if (input.IsActionDown(InputAction::MoveLeft))  ix -= 1.0f;
        if (input.IsActionDown(InputAction::MoveRight)) ix += 1.0f;
        if (input.IsActionDown(InputAction::MoveUp))    iy -= 1.0f;
        if (input.IsActionDown(InputAction::MoveDown))  iy += 1.0f;
    }

    bool moving = (ix != 0.0f || iy != 0.0f);
    if (moving && m_player.dashTimer <= 0.0f) {
        m_player.dir = VectorToDirection8(ix, iy, m_player.dir);
        m_player.facingVec = Direction8ToVector(m_player.dir);
    }

    // Roll Input (뇌려타곤 — short moderate-speed continuous evasion roll with dedicated 8-dir roll animation)
    if (!uiBlocking && !stunned && !castLocked && input.IsActionPressed(InputAction::Dash) && m_player.dashCooldownTimer <= 0.0f && m_player.dashTimer <= 0.0f) {
        m_player.dashTimer = spec.dashDuration;
        m_player.dashDurationTotal = std::max(0.05f, spec.dashDuration);
        m_player.dashCooldownTimer = spec.dashCooldown;
        m_player.dashSpeed = spec.dashSpeed;
        m_player.dashIsRoll = true;
        m_player.invulnTimer = std::max(m_player.invulnTimer, spec.dashDuration + 0.04f);
        m_player.dashDir = moving ? VecNorm(Vector2{ix, iy}) : m_player.facingVec;
        m_player.dir = VectorToDirection8(m_player.dashDir.x, m_player.dashDir.y, m_player.dir);
        m_player.facingVec = Direction8ToVector(m_player.dir);
        m_player.attackTimer = 0.0f;
        m_player.dosulCastTimer = 0.0f;
        m_player.animState = AnimState::Roll;
        m_player.animFrame = 0;
        m_player.animTimer = 0.0f;
        GameManager::Get().Audio().PlaySfx("sfx_roll");
    }

    // Melee Attack Input (customizable key or Left Mouse; blocked mid-roll and mid-cast)
    bool attackPressed = !uiBlocking && !stunned && !castLocked && !(m_player.dashTimer > 0.0f && m_player.dashIsRoll) &&
        (input.IsActionPressed(InputAction::Attack) || (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !ui.IsMouseOverDevPanel()));
    if (attackPressed && m_player.attackCooldownTimer <= 0.0f && m_player.attackTimer <= 0.0f) {
        if (m_player.disguise.active) {
            CancelPlayerDisguise(false);
        }
        // 3-style attack combo: 0=순수 동작(103), 1=검기 포함(105), 2=발도 검기(106; also triggered out of Gyeonggong dash!)
        if (m_player.dashTimer > 0.0f && !m_player.dashIsRoll) {
            m_player.attackComboStep = 2;
        } else if (m_player.attackComboWindowTimer > 0.0f) {
            m_player.attackComboStep = (m_player.attackComboStep + 1) % 3;
        } else {
            m_player.attackComboStep = 0;
        }
        m_player.attackComboWindowTimer = 1.15f;
        m_player.attackTimer = spec.attackDuration;
        m_player.attackCooldownTimer = spec.attackCooldown;
        m_player.attackHitApplied = false;
        m_player.dosulCastTimer = 0.0f;
        m_player.animState = AnimState::Attack;
        m_player.animFrame = 0;
        m_player.animTimer = 0.0f;
    }

    // Movement execution (roll uses spec.dashSpeed; Gyeonggong / dash_impulse skills use their own effect speed)
    if (m_player.dashTimer > 0.0f) {
        m_player.dashTimer -= dt;
        float speed = (m_player.dashSpeed > 1.0f) ? m_player.dashSpeed : spec.dashSpeed;
        Vector2 delta{m_player.dashDir.x * speed * dt, m_player.dashDir.y * speed * dt};
        MoveEntityWithCollision(m_player.pos, m_player.radius, delta);
        if (m_player.dashTimer <= 0.0f) {
            m_player.dashTimer = 0.0f;
            m_player.dashIsRoll = false;
        }
    } else if (moving) {
        Vector2 moveDir = VecNorm(Vector2{ix, iy});
        float moveSpeed = spec.moveSpeed;
        if (m_player.disguise.active) {
            // While disguised, inherit the disguised object's own movement speed (or slow fallback for stationary props/NPCs)
            moveSpeed = m_player.disguise.moveSpeed;
            m_player.disguise.facingLeft = (moveDir.x < -0.05f) ? true : ((moveDir.x > 0.05f) ? false : m_player.disguise.facingLeft);
        } else {
            float speedScale = ((m_player.attackTimer > 0.0f || m_player.dosulCastTimer > 0.0f) ? 0.55f : 1.0f) * m_player.moveSpeedMult * m_player.status.speedBuffMult;
            moveSpeed = spec.moveSpeed * speedScale;
        }
        Vector2 delta{moveDir.x * moveSpeed * dt, moveDir.y * moveSpeed * dt};
        MoveEntityWithCollision(m_player.pos, m_player.radius, delta);
    }

    if (m_player.disguise.active && m_player.disguise.frames > 1) {
        float dFps = moving ? 6.0f : 3.0f;
        m_player.disguise.animTimer += dt * dFps;
        if (m_player.disguise.animTimer >= 1.0f) {
            m_player.disguise.animTimer -= 1.0f;
            m_player.disguise.animFrame = (m_player.disguise.animFrame + 1) % m_player.disguise.frames;
        }
    }

    // Action timers & AnimState priority: ActiveCast(Meditate/ThunderRite/DosulCast) > Roll > DosulCast > Attack > Walk/Idle
    if (skillsMgr.IsCasting()) {
        const SkillSpec* castSpec = GameManager::Get().Data().GetSkillSpec(skillsMgr.GetActiveCast().skillId);
        if (castSpec && castSpec->castAnim == "meditate") {
            m_player.animState = AnimState::Meditate;
        } else if (castSpec && castSpec->castAnim == "thunder_rite") {
            m_player.animState = AnimState::ThunderRite;
        } else {
            m_player.animState = AnimState::DosulCast;
        }
    } else if (m_player.dashTimer > 0.0f && m_player.dashIsRoll) {
        m_player.animState = AnimState::Roll;
    } else if (m_player.dosulCastTimer > 0.0f) {
        m_player.dosulCastTimer = std::max(0.0f, m_player.dosulCastTimer - dt);
        m_player.animState = AnimState::DosulCast;
    } else if (m_player.attackTimer > 0.0f) {
        m_player.attackTimer -= dt;
        if (!m_player.attackHitApplied && m_player.attackTimer <= spec.attackDuration * 0.65f) {
            m_player.attackHitApplied = true;
            GameManager::Get().Combat().PerformPlayerMeleeAttack();
        }
        m_player.animState = AnimState::Attack;
    } else {
        m_player.animState = moving ? AnimState::Walk : AnimState::Idle;
    }

    // 8-Direction Sprite Frame Advancement
    if (m_player.animState == AnimState::ThunderRite && skillsMgr.IsCasting()) {
        // Sync 4 ritual frames directly to cast progress: 0=Jonsang, 1=ThunderGods, 2=Noegukgyeol, 3=Release
        float prog = skillsMgr.GetCastProgress();
        if (prog < 0.28f)      m_player.animFrame = 0;
        else if (prog < 0.58f) m_player.animFrame = 1;
        else if (prog < 0.84f) m_player.animFrame = 2;
        else                   m_player.animFrame = 3;
    } else if (m_player.animState == AnimState::Meditate) {
        float fps = std::max(1.0f, spec.anim.meditateFps);
        m_player.animTimer += dt * fps;
        if (m_player.animTimer >= 1.0f) {
            m_player.animTimer -= 1.0f;
            m_player.animFrame = (m_player.animFrame + 1) % std::max(1, spec.anim.framesPerRow);
        }
    } else if (m_player.animState == AnimState::Roll) {
        float progress = 1.0f - std::clamp(m_player.dashTimer / std::max(0.05f, m_player.dashDurationTotal), 0.0f, 1.0f);
        m_player.animFrame = std::clamp(static_cast<int>(progress * static_cast<float>(spec.anim.framesPerRow)),
                                        0, std::max(0, spec.anim.framesPerRow - 1));
    } else if (m_player.animState == AnimState::DosulCast && !skillsMgr.IsCasting()) {
        float progress = 1.0f - std::clamp(m_player.dosulCastTimer / std::max(0.05f, m_player.dosulCastDurationTotal), 0.0f, 1.0f);
        m_player.animFrame = std::clamp(static_cast<int>(progress * static_cast<float>(spec.anim.framesPerRow)),
                                        0, std::max(0, spec.anim.framesPerRow - 1));
    } else {
        float fps = spec.anim.idleFps;
        if (m_player.animState == AnimState::Walk) fps = spec.anim.walkFps;
        else if (m_player.animState == AnimState::Attack) fps = spec.anim.attackFps;
        else if (m_player.animState == AnimState::DosulCast) fps = spec.anim.dosulFps;

        m_player.animTimer += dt * fps;
        if (m_player.animTimer >= 1.0f) {
            m_player.animTimer -= 1.0f;
            m_player.animFrame = (m_player.animFrame + 1) % spec.anim.framesPerRow;
        }
    }

    // Town Healing Fountain aura & portal warp detection (skipped in headless RL arenas)
    if (m_headlessPlayerControlled) {
        return;
    }
    auto& mapMgr = GameManager::Get().Map();
    bool needsFountain = (m_player.hp < m_player.maxHp) ||
                         (m_player.mp < static_cast<float>(m_player.maxMp)) ||
                         (m_player.energy < static_cast<float>(m_player.maxEnergy));
    if (needsFountain && mapMgr.IsNearSpecialTile(m_player.pos, "heal", 2.0f)) {
        m_player.fountainHealTimer += dt;
        if (m_player.fountainHealTimer >= 0.7f) {
            m_player.fountainHealTimer = 0.0f;
            int heal = std::min(15, m_player.maxHp - m_player.hp);
            m_player.hp += heal;
            m_player.mp = std::min(static_cast<float>(m_player.maxMp), m_player.mp + 20.0f);
            m_player.energy = std::min(static_cast<float>(m_player.maxEnergy), m_player.energy + 25.0f);
            if (heal > 0) {
                GameManager::Get().Combat().SpawnFloatingText(
                    Vector2{m_player.pos.x, m_player.pos.y - 20.0f},
                    GameManager::Get().Data().FormatText("combat.hp_heal_float", {std::to_string(heal)}), LIME, 16.0f);
            }
        }
    }

    // Portal Warp Detection (automatic step-in warps only; interact_only warps use [E] via TryInteractWarp)
    if (m_player.warpCooldownTimer <= 0.0f) {
        if (const WarpSpec* warp = mapMgr.FindWarpAtWorldPos(m_player.pos)) {
            if (!warp->interactOnly) {
                std::string blockReason;
                if (mapMgr.IsWarpBlocked(*warp, &blockReason)) {
                    if (m_warpBlockToastCooldown <= 0.0f) {
                        GameManager::Get().AddToast(blockReason, RED, 3.0f);
                        m_warpBlockToastCooldown = 2.0f;
                    }
                    // Gently push player back from sealed portal barrier
                    Vector2 wc = mapMgr.TileToWorldCenter(warp->tileX, warp->tileY);
                    Vector2 push{m_player.pos.x - wc.x, m_player.pos.y - wc.y};
                    Vector2 pushDir = (VecLen(push) > 1.0f) ? VecNorm(push) : Vector2{-1.0f, 0.0f};
                    MoveEntityWithCollision(m_player.pos, m_player.radius, Vector2{pushDir.x * 16.0f, pushDir.y * 16.0f});
                } else {
                    GameManager::Get().ChangeMap(warp->targetMap, warp->targetTileX, warp->targetTileY, true);
                }
            }
        }
    }
}

void EntityManager::UpdateNpcs(float dt) {
    const auto& data = GameManager::Get().Data();
    m_npcGrid.QueryCircle(m_player.pos, kActiveBubbleRadiusPx, m_queryScratch);
    for (size_t idx : m_queryScratch) {
        if (idx >= m_npcs.size()) continue;
        auto& npc = m_npcs[idx];
        const NpcSpec* spec = data.GetNpcSpec(npc.specId);
        int frames = spec ? spec->frames : 4;
        npc.animTimer += dt * 3.5f;
        if (npc.animTimer >= 1.0f) {
            npc.animTimer -= 1.0f;
            npc.animFrame = (npc.animFrame + 1) % frames;
        }
    }
}

void EntityManager::UpdateMonsters(float dt) {
    const auto& data = GameManager::Get().Data();
    auto& combat = GameManager::Get().Combat();
    const float activeRadiusSq = kActiveBubbleRadiusPx * kActiveBubbleRadiusPx;
    m_lastActiveMonsterCount = 0;
    m_lastSleepingMonsterCount = 0;

    for (size_t idx = 0; idx < m_monsters.size(); ++idx) {
        auto& m = m_monsters[idx];
        const MonsterSpec* spec = data.GetMonsterSpec(m.specId);
        if (!spec) continue;

        if (spec->aiRole == "guard" || spec->aiRole == "captain") {
            UpdateGuardMonster(idx, m, *spec, dt);
            continue;
        }

        if (!m.alive) {
            if (spec->isNamed) continue; // Defeated named monsters never respawn
            m.respawnTimer -= dt;
            if (m.respawnTimer <= 0.0f) {
                m.alive = true;
                m.hp = spec->maxHp;
                m.maxHp = spec->maxHp;
                m.pos = m.spawnPos;
                m.knockbackVel = {0.0f, 0.0f};
                m.path.clear();
                m.repathTimer = 0.0f;
                m.provokedByPlayer = false;
                m.aggroState = EvaluateMonsterAggroState(*spec, m);
            }
            continue;
        }

        // AOI Active Bubble: sleep faraway idle monsters to keep open-world CPU O(local)
        float dxP = m_player.pos.x - m.pos.x;
        float dyP = m_player.pos.y - m.pos.y;
        float distSqP = dxP * dxP + dyP * dyP;
        bool hasTransientState = (m.hitFlashTimer > 0.0f || m.status.IsStunned() || VecLen(m.knockbackVel) > 4.0f);
        if (distSqP > activeRadiusSq && !hasTransientState) {
            ++m_lastSleepingMonsterCount;
            continue;
        }
        ++m_lastActiveMonsterCount;

        if (m.hitFlashTimer > 0.0f) m.hitFlashTimer -= dt;
        if (m.attackCooldownTimer > 0.0f) m.attackCooldownTimer -= dt;
        m.status.Update(dt);

        // Apply knockback decay
        if (VecLen(m.knockbackVel) > 4.0f) {
            MoveEntityWithCollision(m.pos, m.radius, Vector2{m.knockbackVel.x * dt, m.knockbackVel.y * dt});
            m.knockbackVel.x *= std::exp(-9.0f * dt);
            m.knockbackVel.y *= std::exp(-9.0f * dt);
        }

        // Stunned monsters cannot chase or attack
        if (m.status.IsStunned()) {
            continue;
        }

        m.aggroState = EvaluateMonsterAggroState(*spec, m);

        Vector2 toPlayer{m_player.pos.x - m.pos.x, m_player.pos.y - m.pos.y};
        float dist = VecLen(toPlayer);

        if (m.IsAggressive() && dist <= spec->detectRange) {
            m.facingLeft = (toPlayer.x < 0.0f);

            // Ranged skeleton attack at mid-range
            if (spec->ranged && dist > 65.0f && dist < 175.0f && m.attackCooldownTimer <= 0.0f) {
                m.attackCooldownTimer = spec->attackCooldown * 1.45f;
                Vector2 dir = VecNorm(toPlayer);
                combat.SpawnProjectile(m.pos, Vector2{dir.x * 165.0f, dir.y * 165.0f},
                                       spec->atk - 3, false, 603);
            }

            if (dist > spec->attackRange * 0.85f) {
                m.repathTimer -= dt;
                if (m.repathTimer <= 0.0f || m.path.empty()) {
                    m.repathTimer = 0.25f + static_cast<float>(m.instanceId % 5) * 0.02f;
                    m.path = GameManager::Get().Map().FindPath(m.pos, m_player.pos, m.radius);
                }

                while (!m.path.empty() && VecLen(Vector2{m.path.front().x - m.pos.x, m.path.front().y - m.pos.y}) < 10.0f) {
                    m.path.erase(m.path.begin());
                }

                Vector2 moveTarget = m.path.empty() ? m_player.pos : m.path.front();
                Vector2 dir = VecNorm(Vector2{moveTarget.x - m.pos.x, moveTarget.y - m.pos.y});
                m.facingLeft = (dir.x < 0.0f);
                MoveEntityWithCollision(m.pos, m.radius, Vector2{dir.x * spec->moveSpeed * dt, dir.y * spec->moveSpeed * dt});
            }

            if (dist <= spec->attackRange + m_player.radius && m.attackCooldownTimer <= 0.0f) {
                m.attackCooldownTimer = spec->attackCooldown;
                int atkDmg = spec->atk;
                if (spec->critChancePct > 0.0f &&
                    GetRandomValue(1, 1000) <= static_cast<int>(std::round(spec->critChancePct * 10.0f))) {
                    atkDmg = static_cast<int>(std::round(static_cast<float>(atkDmg) * 1.45f));
                }
                combat.DamagePlayer(atkDmg, m.pos);
            }
        } else {
            m.path.clear();
            m.repathTimer = 0.0f;
            // Gentle patrol around spawn
            Vector2 toPatrol{m.patrolTarget.x - m.pos.x, m.patrolTarget.y - m.pos.y};
            if (VecLen(toPatrol) < 6.0f) {
                m.patrolWaitTimer -= dt;
                if (m.patrolWaitTimer <= 0.0f) {
                    m.patrolWaitTimer = 1.5f + static_cast<float>(GetRandomValue(0, 20)) * 0.1f;
                    Vector2 candidate{
                        m.spawnPos.x + static_cast<float>(GetRandomValue(-48, 48)),
                        m.spawnPos.y + static_cast<float>(GetRandomValue(-48, 48))
                    };
                    if (GameManager::Get().Map().IsCircleWalkable(candidate, m.radius)) {
                        m.patrolTarget = candidate;
                    } else {
                        m.patrolTarget = m.spawnPos;
                    }
                }
            } else {
                Vector2 dir = VecNorm(toPatrol);
                m.facingLeft = (dir.x < 0.0f);
                MoveEntityWithCollision(m.pos, m.radius, Vector2{dir.x * spec->moveSpeed * 0.45f * dt, dir.y * spec->moveSpeed * 0.45f * dt});
            }
        }

        m.animTimer += dt * 6.0f;
        if (m.animTimer >= 1.0f) {
            m.animTimer -= 1.0f;
            m.animFrame = (m.animFrame + 1) % spec->frames;
        }
    }
}

MonsterAggroState EntityManager::EvaluateMonsterAggroState(const MonsterSpec& spec, const MonsterEntity& m) const {
    if (spec.defaultAggressive || m.provokedByPlayer) {
        return MonsterAggroState::Aggressive;
    }
    if (!spec.aggroTriggerFlag.empty() && GameManager::Get().Quests().HasWorldFlag(spec.aggroTriggerFlag)) {
        return MonsterAggroState::Aggressive;
    }
    return MonsterAggroState::Passive;
}

void EntityManager::RefreshMonsterAggressionStates() {
    const auto& data = GameManager::Get().Data();
    auto& combat = GameManager::Get().Combat();
    for (auto& m : m_monsters) {
        const MonsterSpec* spec = data.GetMonsterSpec(m.specId);
        if (!spec) continue;
        MonsterAggroState prev = m.aggroState;
        m.aggroState = EvaluateMonsterAggroState(*spec, m);
        if (m.alive && prev == MonsterAggroState::Passive && m.aggroState == MonsterAggroState::Aggressive) {
            if (spec->aiRole == "guard" || spec->aiRole == "captain") {
                combat.SpawnFloatingText(Vector2{m.pos.x, m.pos.y - 34.0f},
                                         data.GetText("world.guard_curfew_float"), ORANGE, 13.0f);
            }
        } else if (prev == MonsterAggroState::Aggressive && m.aggroState == MonsterAggroState::Passive) {
            m.alertState = GuardAlertState::Patrol;
            m.alertRelayed = false;
            m.path.clear();
        }
    }
}

bool EntityManager::HasLineOfSight(Vector2 a, Vector2 b) const {
    const auto& mapMgr = GameManager::Get().Map();
    int ts = std::max(1, mapMgr.GetTileSize());
    float dist = VecLen(Vector2{b.x - a.x, b.y - a.y});
    int steps = std::max(1, static_cast<int>(dist / 12.0f));
    for (int i = 1; i < steps; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(steps);
        float px = a.x + (b.x - a.x) * t;
        float py = a.y + (b.y - a.y) * t;
        int tx = static_cast<int>(std::floor(px / static_cast<float>(ts)));
        int ty = static_cast<int>(std::floor(py / static_cast<float>(ts)));
        if (!mapMgr.IsTileWalkable(tx, ty)) return false;
    }
    return true;
}

int EntityManager::GetAlertedGuardCount() const {
    int cnt = 0;
    const auto& data = GameManager::Get().Data();
    for (const auto& m : m_monsters) {
        if (!m.alive) continue;
        const MonsterSpec* spec = data.GetMonsterSpec(m.specId);
        if (spec && (spec->aiRole == "guard" || spec->aiRole == "captain") &&
            (m.alertState == GuardAlertState::Alerted || m.alertState == GuardAlertState::Combat)) {
            ++cnt;
        }
    }
    return cnt;
}

bool EntityManager::HasChasingGuard() const {
    return GetAlertedGuardCount() > 0;
}

bool EntityManager::IsCaptainAlertActive(const std::string& captainSpecId) const {
    const auto& data = GameManager::Get().Data();
    for (const auto& m : m_monsters) {
        if (!m.alive) continue;
        const MonsterSpec* spec = data.GetMonsterSpec(m.specId);
        if (!spec) continue;
        bool matchesCaptain = captainSpecId.empty() ? (spec->aiRole == "captain") : (m.specId == captainSpecId);
        if (!matchesCaptain) continue;
        if (m_captainAlerted ||
            m.alertState == GuardAlertState::Alerted ||
            m.alertState == GuardAlertState::Combat) {
            return true;
        }
    }
    return false;
}

bool EntityManager::IsBossAliveOnCurrentMap(const std::string& bossId) const {
    if (!m_boss.active || !m_boss.alive) return false;
    return bossId.empty() || m_boss.specId == bossId;
}

void EntityManager::PropagateGuardAlert(size_t sourceIdx) {
    if (sourceIdx >= m_monsters.size()) return;
    const auto& data = GameManager::Get().Data();
    auto& combat = GameManager::Get().Combat();

    std::queue<size_t> q;
    std::vector<bool> visited(m_monsters.size(), false);
    q.push(sourceIdx);
    visited[sourceIdx] = true;

    const MonsterSpec* srcSpec = data.GetMonsterSpec(m_monsters[sourceIdx].specId);
    if (m_monsters[sourceIdx].alertState == GuardAlertState::Patrol ||
        m_monsters[sourceIdx].alertState == GuardAlertState::Suspicious) {
        m_monsters[sourceIdx].alertState = GuardAlertState::Alerted;
        GameManager::Get().Audio().PlaySfx("sfx_guard_alert");
        if (srcSpec) {
            GameManager::Get().AddToast(
                data.FormatText("toast.stealth_guard_spotted", {srcSpec->name}), ORANGE, 2.5f);
        }
        combat.SpawnFloatingText(Vector2{m_monsters[sourceIdx].pos.x, m_monsters[sourceIdx].pos.y - 34.0f},
                                 data.GetText("world.guard_alert_float"), RED, 14.0f);
    }

    bool captainReached = false;
    std::string captainName;
    std::string captainEventId;

    while (!q.empty()) {
        size_t u = q.front();
        q.pop();
        const MonsterSpec* uSpec = data.GetMonsterSpec(m_monsters[u].specId);
        if (!uSpec) continue;
        if (uSpec->aiRole == "captain") {
            captainReached = true;
            captainName = uSpec->name;
            if (!uSpec->alertEventId.empty()) captainEventId = uSpec->alertEventId;
        }

        float relayR = std::max(32.0f, uSpec->relayRange);
        for (size_t v = 0; v < m_monsters.size(); ++v) {
            if (visited[v] || !m_monsters[v].alive) continue;
            const MonsterSpec* vSpec = data.GetMonsterSpec(m_monsters[v].specId);
            if (!vSpec || (vSpec->aiRole != "guard" && vSpec->aiRole != "captain")) continue;
            float d = VecLen(Vector2{m_monsters[v].pos.x - m_monsters[u].pos.x,
                                     m_monsters[v].pos.y - m_monsters[u].pos.y});
            if (d <= relayR) {
                visited[v] = true;
                m_monsters[v].aggroState = MonsterAggroState::Aggressive;
                if (m_monsters[sourceIdx].provokedByPlayer) {
                    m_monsters[v].provokedByPlayer = true;
                }
                if (m_monsters[v].alertState != GuardAlertState::Combat) {
                    m_monsters[v].alertState = GuardAlertState::Alerted;
                }
                m_monsters[v].alertRelayed = true;
                m_relayPulses.push_back(GuardRelayPulse{m_monsters[u].pos, m_monsters[v].pos, 1.35f});
                q.push(v);
            }
        }
    }

    if (captainReached) {
        bool firstTrigger = !m_captainAlerted;
        m_captainAlerted = true;
        for (size_t i = 0; i < m_monsters.size(); ++i) {
            if (!m_monsters[i].alive) continue;
            const MonsterSpec* sp = data.GetMonsterSpec(m_monsters[i].specId);
            if (sp && (sp->aiRole == "guard" || sp->aiRole == "captain") &&
                (visited[i] || m_monsters[i].alertState == GuardAlertState::Alerted)) {
                m_monsters[i].alertState = GuardAlertState::Combat;
            }
        }
        if (firstTrigger) {
            GameManager::Get().Audio().PlaySfx("sfx_guard_alert");
            if (!captainEventId.empty()) {
                GameManager::Get().Quests().NotifyStealthAlerted(captainEventId);
            }
            GameManager::Get().AddToast(
                data.FormatText("toast.stealth_spotted_captain", {captainName}), RED, 3.8f);
        }
    }

    // Immediate zero-delay BGM sync when guard spots player or alert reaches captain
    GameManager::Get().Audio().SyncBgmImmediate();
}

void EntityManager::UpdateGuardMonster(size_t idx, MonsterEntity& m, const MonsterSpec& spec, float dt) {
    auto& combat = GameManager::Get().Combat();
    if (!m.alive) {
        if (spec.isNamed || spec.aiRole == "captain") return; // Defeated named/captain never respawns
        m.respawnTimer -= dt;
        if (m.respawnTimer <= 0.0f) {
            m.alive = true;
            m.hp = spec.maxHp;
            m.maxHp = spec.maxHp;
            m.pos = m.spawnPos;
            m.alertState = GuardAlertState::Patrol;
            m.alertRelayed = false;
            m.provokedByPlayer = false;
            m.aggroState = EvaluateMonsterAggroState(spec, m);
            m.knockbackVel = {0.0f, 0.0f};
            m.path.clear();
        }
        return;
    }

    ++m_lastActiveMonsterCount;
    if (m.hitFlashTimer > 0.0f) m.hitFlashTimer -= dt;
    if (m.attackCooldownTimer > 0.0f) m.attackCooldownTimer -= dt;
    m.status.Update(dt);
    m.aggroState = EvaluateMonsterAggroState(spec, m);

    if (VecLen(m.knockbackVel) > 4.0f) {
        MoveEntityWithCollision(m.pos, m.radius, Vector2{m.knockbackVel.x * dt, m.knockbackVel.y * dt});
        m.knockbackVel.x *= std::exp(-9.0f * dt);
        m.knockbackVel.y *= std::exp(-9.0f * dt);
    }
    if (m.status.IsStunned()) return;

    // Taking damage immediately provokes this guard and propagates alert along guard chain
    if (m.hitFlashTimer > 0.0f && m.alertState != GuardAlertState::Combat) {
        m.provokedByPlayer = true;
        m.aggroState = MonsterAggroState::Aggressive;
        m.alertState = GuardAlertState::Combat;
        PropagateGuardAlert(idx);
    }

    Vector2 toPlayer{m_player.pos.x - m.pos.x, m_player.pos.y - m.pos.y};
    float dist = VecLen(toPlayer);

    // Vision Cone check ONLY runs while guard is in Aggressive (preemptive alert/curfew) state!
    // Disguised players evade normal guard vision cones unless colliding right into the guard.
    bool spottedInVision = false;
    if (m_player.disguise.active) {
        if (m.IsAggressive() && dist <= 18.0f && HasLineOfSight(m.pos, m_player.pos)) {
            CancelPlayerDisguise(true);
            spottedInVision = true;
        }
    } else if (m.IsAggressive() && dist <= spec.visionRange) {
        if (dist <= 28.0f) {
            spottedInVision = HasLineOfSight(m.pos, m_player.pos);
        } else {
            Vector2 dirToP = VecNorm(toPlayer);
            float dot = m.facingDir.x * dirToP.x + m.facingDir.y * dirToP.y;
            float cosHalf = std::cos((spec.visionAngleDeg * 0.5f) * (PI / 180.0f));
            if (dot >= cosHalf && HasLineOfSight(m.pos, m_player.pos)) {
                spottedInVision = true;
            }
        }
    }

    if (spottedInVision) {
        m.facingDir = VecNorm(toPlayer);
        m.facingLeft = (m.facingDir.x < 0.0f);
        if (m.alertState == GuardAlertState::Patrol || m.alertState == GuardAlertState::Suspicious) {
            PropagateGuardAlert(idx);
        }
    }

    if (m.alertState == GuardAlertState::Combat || m.alertState == GuardAlertState::Alerted) {
        m.facingDir = VecNorm(toPlayer);
        m.facingLeft = (m.facingDir.x < 0.0f);
        if (dist > spec.attackRange * 0.85f) {
            m.repathTimer -= dt;
            if (m.repathTimer <= 0.0f || m.path.empty()) {
                m.repathTimer = 0.25f;
                m.path = GameManager::Get().Map().FindPath(m.pos, m_player.pos, m.radius);
            }
            while (!m.path.empty() && VecLen(Vector2{m.path.front().x - m.pos.x, m.path.front().y - m.pos.y}) < 10.0f) {
                m.path.erase(m.path.begin());
            }
            Vector2 moveTarget = m.path.empty() ? m_player.pos : m.path.front();
            Vector2 dir = VecNorm(Vector2{moveTarget.x - m.pos.x, moveTarget.y - m.pos.y});
            MoveEntityWithCollision(m.pos, m.radius, Vector2{dir.x * spec.moveSpeed * dt, dir.y * spec.moveSpeed * dt});
        }
        if (dist <= spec.attackRange + m_player.radius && m.attackCooldownTimer <= 0.0f) {
            m.attackCooldownTimer = spec.attackCooldown;
            int atkDmg = spec.atk;
            if (spec.critChancePct > 0.0f &&
                GetRandomValue(1, 1000) <= static_cast<int>(std::round(spec.critChancePct * 10.0f))) {
                atkDmg = static_cast<int>(std::round(static_cast<float>(atkDmg) * 1.45f));
            }
            combat.DamagePlayer(atkDmg, m.pos);
        }
    } else if (!m.patrolWaypoints.empty()) {
        // Ordered guard patrol along waypoints
        Vector2 wp = m.patrolWaypoints[m.patrolWaypointIdx % m.patrolWaypoints.size()];
        Vector2 toWp{wp.x - m.pos.x, wp.y - m.pos.y};
        if (VecLen(toWp) < 8.0f) {
            m.patrolWaitTimer -= dt;
            if (m.patrolWaitTimer <= 0.0f) {
                m.patrolWaitTimer = 1.2f;
                m.patrolWaypointIdx = (m.patrolWaypointIdx + 1) % m.patrolWaypoints.size();
            }
        } else {
            Vector2 dir = VecNorm(toWp);
            m.facingDir = dir;
            m.facingLeft = (dir.x < 0.0f);
            MoveEntityWithCollision(m.pos, m.radius, Vector2{dir.x * spec.moveSpeed * 0.55f * dt, dir.y * spec.moveSpeed * 0.55f * dt});
        }
    }

    m.animTimer += dt * 5.5f;
    if (m.animTimer >= 1.0f) {
        m.animTimer -= 1.0f;
        m.animFrame = (m.animFrame + 1) % spec.frames;
    }
}

bool EntityManager::TryInteractMapObject() {
    const auto& mapMgr = GameManager::Get().Map();
    const MapSpec* ms = GameManager::Get().Data().GetMapSpec(mapMgr.GetCurrentMapId());
    if (!ms || ms->interactables.empty()) return false;

    const MapInteractableSpec* best = nullptr;
    float bestDistSq = 1e9f;
    for (const auto& obj : ms->interactables) {
        if (obj.kind == "prop") continue; // Pure decorative/collidable prop is non-interactable
        Vector2 pos = mapMgr.TileToWorldCenter(obj.tileX, obj.tileY);
        float dx = pos.x - m_player.pos.x;
        float dy = pos.y - m_player.pos.y;
        float reach = 56.0f + obj.collisionRadius;
        float d2 = dx * dx + dy * dy;
        if (d2 <= reach * reach && d2 < bestDistSq) {
            bestDistSq = d2;
            best = &obj;
        }
    }
    return best ? InteractMapObjectById(best->id) : false;
}

bool EntityManager::InteractMapObjectById(const std::string& objId) {
    const auto& mapMgr = GameManager::Get().Map();
    const auto& data = GameManager::Get().Data();
    const MapSpec* ms = data.GetMapSpec(mapMgr.GetCurrentMapId());
    if (!ms) return false;

    const MapInteractableSpec* obj = nullptr;
    for (const auto& it : ms->interactables) {
        if (it.id == objId) {
            obj = &it;
            break;
        }
    }
    if (!obj || obj->kind == "prop") return false;

    auto& quests = GameManager::Get().Quests();
    if (obj->kind == "puzzle_node") {
        if (!obj->inspectText.empty()) {
            GameManager::Get().AddToast(obj->inspectText, obj->accentColor, 3.2f);
        }
        if (obj->orderIndex > 0) {
            int curStep = m_puzzleGroupProgress[obj->groupId];
            if (curStep >= obj->totalInGroup) return true;
            if (obj->orderIndex == curStep + 1) {
                m_puzzleGroupProgress[obj->groupId] = obj->orderIndex;
                m_activatedObjects.insert(obj->id);
                GameManager::Get().AddToast(
                    data.FormatText("toast.puzzle_step_ok", {
                        std::to_string(obj->orderIndex), std::to_string(obj->totalInGroup), obj->label
                    }), LIME, 2.4f);
                if (obj->orderIndex >= obj->totalInGroup) {
                    GameManager::Get().AddToast(data.FormatText("toast.puzzle_solved", {obj->groupId}), GOLD, 3.2f);
                    quests.NotifyPuzzleSolved(obj->questTargetId);
                }
            } else {
                // Wrong sequence -> reset group so player re-reads poem/clue texts
                m_puzzleGroupProgress[obj->groupId] = 0;
                for (const auto& other : ms->interactables) {
                    if (other.groupId == obj->groupId) m_activatedObjects.erase(other.id);
                }
                GameManager::Get().AddToast(data.GetText("toast.puzzle_wrong_order"), ORANGE, 2.8f);
            }
        } else {
            m_activatedObjects.insert(obj->id);
            int done = 0;
            for (const auto& other : ms->interactables) {
                if (other.groupId == obj->groupId && m_activatedObjects.count(other.id)) ++done;
            }
            if (done >= obj->totalInGroup) {
                GameManager::Get().AddToast(data.FormatText("toast.puzzle_solved", {obj->label}), GOLD, 3.0f);
                quests.NotifyPuzzleSolved(obj->questTargetId);
            }
        }
        return true;
    }
    if (obj->kind == "clue") {
        bool first = (m_activatedObjects.insert(obj->id)).second;
        if (!obj->inspectText.empty()) {
            GameManager::Get().AddToast(obj->inspectText, SKYBLUE, 3.5f);
        }
        if (first) {
            GameManager::Get().AddToast(data.FormatText("toast.clue_found", {obj->label}), LIME, 2.5f);
        }
        quests.NotifyClueFound(obj->questTargetId);
        return true;
    }
    if (obj->kind == "stealth_goal") {
        if (!quests.HasActiveStealthObjective(obj->questTargetId)) {
            GameManager::Get().AddToast(data.GetText("toast.stealth_not_active"), SKYBLUE, 3.0f);
            return true;
        }
        if (m_captainAlerted) {
            GameManager::Get().AddToast(data.GetText("toast.stealth_must_defeat_captain"), RED, 3.0f);
            return true;
        }
        m_activatedObjects.insert(obj->id);
        GameManager::Get().AddToast(data.GetText("toast.stealth_undetected_clear"), LIME, 3.2f);
        quests.NotifyStealthCleared(obj->questTargetId);
        return true;
    }
    if (obj->kind == "escort_start") {
        if (m_escort.active) return true;
        Vector2 startPos = mapMgr.TileToWorldCenter(obj->tileX, obj->tileY);
        Vector2 goalPos = startPos;
        for (const auto& other : ms->interactables) {
            if (other.kind == "escort_goal" && other.groupId == obj->groupId) {
                goalPos = mapMgr.TileToWorldCenter(other.tileX, other.tileY);
                break;
            }
        }
        m_escort = EscortMissionState{};
        m_escort.active = true;
        m_escort.defendingPoint = false;
        m_escort.groupId = obj->groupId;
        m_escort.questTargetId = obj->questTargetId;
        m_escort.allyName = obj->label;
        m_escort.allyPos = startPos;
        m_escort.goalPos = goalPos;
        m_escort.defendDuration = 8.0f;
        m_escort.defendTimer = 0.0f;
        GameManager::Get().AddToast(data.FormatText("toast.escort_start", {obj->label}), GOLD, 3.0f);
        return true;
    }
    return false;
}

void EntityManager::UpdateEscortMission(float dt) {
    if (!m_escort.active) return;
    const auto& data = GameManager::Get().Data();

    if (!m_escort.defendingPoint) {
        // Phase 1: Hybrid Follow-Player Escort (NPC follows player smoothly toward destination)
        Vector2 toPlayer{m_player.pos.x - m_escort.allyPos.x, m_player.pos.y - m_escort.allyPos.y};
        float dP = VecLen(toPlayer);
        if (dP > 28.0f && dP < 340.0f) {
            Vector2 dir = VecNorm(toPlayer);
            MoveEntityWithCollision(m_escort.allyPos, 11.0f, Vector2{dir.x * 125.0f * dt, dir.y * 125.0f * dt});
        }
        float dGoal = VecLen(Vector2{m_escort.goalPos.x - m_escort.allyPos.x, m_escort.goalPos.y - m_escort.allyPos.y});
        if (dGoal <= 42.0f) {
            m_escort.defendingPoint = true;
            m_escort.defendTimer = m_escort.defendDuration;
            GameManager::Get().AddToast(
                data.FormatText("toast.escort_defend_phase", {std::to_string(static_cast<int>(m_escort.defendDuration))}),
                SKYBLUE, 3.2f);
        }
    } else {
        // Phase 2: Fixed-Point Defense Hold
        m_escort.defendTimer -= dt;
        if (m_escort.defendTimer <= 0.0f) {
            m_escort.active = false;
            m_escort.defendingPoint = false;
            GameManager::Get().AddToast(data.GetText("toast.escort_complete"), GOLD, 3.2f);
            GameManager::Get().Quests().NotifyEscortCompleted(m_escort.questTargetId);
        }
    }
}

BossObservation EntityManager::ComputeBossObservation() const {
    BossObservation obs{};
    Vector2 toP{m_player.pos.x - m_boss.pos.x, m_player.pos.y - m_boss.pos.y};
    float dist = VecLen(toP);
    Vector2 dir = (dist > 0.01f) ? Vector2{toP.x / dist, toP.y / dist} : Vector2{0.0f, 1.0f};
    const BossSpec* spec = GameManager::Get().Data().GetBossSpec(m_boss.specId);
    float enrageRatio = spec ? spec->enrageHpRatio : 0.5f;

    obs.features[0]  = std::clamp(static_cast<float>(m_boss.hp) / static_cast<float>(std::max(1, m_boss.maxHp)), 0.0f, 1.0f);
    obs.features[1]  = m_boss.enraged ? 1.0f : 0.0f;
    obs.features[2]  = std::clamp(dist / 360.0f, 0.0f, 1.0f);
    obs.features[3]  = dir.x;
    obs.features[4]  = dir.y;
    obs.features[5]  = std::clamp(static_cast<float>(m_player.hp) / static_cast<float>(std::max(1, m_player.maxHp)), 0.0f, 1.0f);
    obs.features[6]  = (m_player.animState == AnimState::Attack) ? 1.0f : 0.0f;
    obs.features[7]  = (m_player.animState == AnimState::DosulCast) ? 1.0f : 0.0f;
    obs.features[8]  = (m_boss.actionCooldowns[static_cast<size_t>(BossActionId::MeleeSlam)] <= 0.0f) ? 1.0f : 0.0f;
    obs.features[9]  = (m_boss.actionCooldowns[static_cast<size_t>(BossActionId::FireballRing)] <= 0.0f) ? 1.0f : 0.0f;
    obs.features[10] = (m_boss.actionCooldowns[static_cast<size_t>(BossActionId::AoeTelegraph)] <= 0.0f) ? 1.0f : 0.0f;
    obs.features[11] = (m_boss.actionCooldowns[static_cast<size_t>(BossActionId::ChargeDash)] <= 0.0f) ? 1.0f : 0.0f;
    obs.features[12] = (m_boss.actionCooldowns[static_cast<size_t>(BossActionId::SummonMinions)] <= 0.0f && m_boss.summonedCount < 4) ? 1.0f : 0.0f;
    obs.features[13] = (!m_boss.enraged && obs.features[0] <= enrageRatio) ? 1.0f : 0.0f;

    HazardWallFeatures hw = ComputeHazardAndWallFeatures(m_boss.pos, m_boss.radius, true);
    obs.features[14] = hw.projDx;
    obs.features[15] = hw.projDy;
    obs.features[16] = hw.projProx;
    obs.features[17] = hw.projApproaching;
    obs.features[18] = hw.zoneUrgency;
    obs.features[19] = hw.zoneInDanger;
    obs.features[20] = hw.wallN;
    obs.features[21] = hw.wallS;
    obs.features[22] = hw.wallW;
    obs.features[23] = hw.wallE;
    return obs;
}

bool EntityManager::EvaluateBossBTNode(const BossBTNode& node, const BossObservation& obs,
                                       const BossSpec& /*spec*/, const BossBTNode*& outActionNode) const {
    if (node.type == "selector") {
        for (const auto& ch : node.children) {
            if (EvaluateBossBTNode(ch, obs, *GameManager::Get().Data().GetBossSpec(m_boss.specId), outActionNode)) {
                return true;
            }
        }
        return false;
    }
    if (node.type == "sequence") {
        const BossBTNode* chosen = nullptr;
        for (const auto& ch : node.children) {
            if (!EvaluateBossBTNode(ch, obs, *GameManager::Get().Data().GetBossSpec(m_boss.specId), chosen)) {
                return false;
            }
        }
        if (chosen) outActionNode = chosen;
        return true;
    }
    if (node.type == "condition") {
        float distPx = obs.features[2] * 360.0f;
        if (node.condKey == "hp_below")       return obs.features[0] <= node.threshold;
        if (node.condKey == "hp_above")       return obs.features[0] >= node.threshold;
        if (node.condKey == "dist_below")     return distPx <= node.threshold;
        if (node.condKey == "dist_above")     return distPx >= node.threshold;
        if (node.condKey == "enraged")        return m_boss.enraged;
        if (node.condKey == "not_enraged")    return !m_boss.enraged;
        if (node.condKey == "player_casting") return (obs.features[7] > 0.5f);
        if (node.condKey == "cd_ready") {
            size_t ai = static_cast<size_t>(node.actionId);
            return ai < m_boss.actionCooldowns.size() && m_boss.actionCooldowns[ai] <= 0.0f;
        }
        return true;
    }
    if (node.type == "action") {
        size_t ai = static_cast<size_t>(node.actionId);
        if (ai < m_boss.actionCooldowns.size() && m_boss.actionCooldowns[ai] > 0.0f) {
            return false;
        }
        outActionNode = &node;
        return true;
    }
    return false;
}

BossActionId EntityManager::StepBossPolicyDecision(const BossSpec& spec, const BossBTNode*& outActionNode) {
    outActionNode = nullptr;
    BossObservation obs = ComputeBossObservation();
    ++m_boss.rlDecisionSteps;

    // 1. Pluggable External RL Policy callback (MDP: obs -> discrete action space 0..7)
    if (m_bossRLPolicy) {
        BossActionId act = m_bossRLPolicy(obs);
        int ai = std::clamp(static_cast<int>(act), 0, static_cast<int>(BossActionId::Count) - 1);
        return static_cast<BossActionId>(ai);
    }

    // 2. Guaranteed Phase 2 transition trigger when HP drops below enrageHpRatio
    if (!m_boss.enraged && static_cast<float>(m_boss.hp) <= static_cast<float>(m_boss.maxHp) * spec.enrageHpRatio) {
        return BossActionId::EnrageRoar;
    }

    // 3. Built-in Pure C++ MLP Inference Model (loaded from data/rl_models/boss_*.json)
    if (const RLPolicyModel* model = GetBossPolicyModel(spec.id)) {
        if (model->ObsDim() == BossObservation::kDim &&
            model->ActionDim() == static_cast<int>(BossActionId::Count)) {
            auto mask = ComputeBossActionMask();
            int ai = model->SelectAction(obs.features.data(), BossObservation::kDim,
                                         mask.data(), static_cast<int>(BossActionId::Count), 0.10f);
            ai = std::clamp(ai, 0, static_cast<int>(BossActionId::Count) - 1);
            if (!GameManager::Get().IsHeadless()) {
                auto probs = model->ComputeMaskedProbabilities(obs.features.data(), BossObservation::kDim,
                                                               mask.data(), static_cast<int>(BossActionId::Count), 1.0f);
                m_rlDebugSnapshot.valid = true;
                m_rlDebugSnapshot.arena = "boss";
                m_rlDebugSnapshot.modelId = model->Metadata().modelId;
                m_rlDebugSnapshot.eloRating = model->Metadata().eloRating;
                m_rlDebugSnapshot.obsDim = model->ObsDim();
                m_rlDebugSnapshot.chosenAction = ai;
                for (size_t i = 0; i < 8; ++i) {
                    m_rlDebugSnapshot.probs[i] = (i < probs.size()) ? probs[i] : 0.0f;
                    m_rlDebugSnapshot.mask[i] = mask[i];
                }
                m_rlDebugSnapshot.entityPos = m_boss.pos;
                m_rlDebugSnapshot.distPx = obs.features[2] * 360.0f;
                m_rlDebugSnapshot.projDx = obs.features[14];
                m_rlDebugSnapshot.projDy = obs.features[15];
                m_rlDebugSnapshot.projProx = obs.features[16];
                m_rlDebugSnapshot.inZoneDanger = (obs.features[19] > 0.5f);
                m_rlDebugSnapshot.wallN = obs.features[20];
                m_rlDebugSnapshot.wallS = obs.features[21];
                m_rlDebugSnapshot.wallW = obs.features[22];
                m_rlDebugSnapshot.wallE = obs.features[23];
            }
            return static_cast<BossActionId>(ai);
        }
    }

    // 4. Data-Driven Behavior Tree Policy fallback (data/bosses.json -> behavior_tree)
    if (spec.hasBehaviorTree) {
        if (EvaluateBossBTNode(spec.behaviorTree, obs, spec, outActionNode) && outActionNode) {
            return outActionNode->actionId;
        }
    }
    return BossActionId::ChaseAStar;
}

bool EntityManager::ExecuteBossAtomicAction(BossActionId actionId, const BossSpec& spec,
                                            const BossBTNode* paramsNode, float dt) {
    auto& combat = GameManager::Get().Combat();
    const auto& data = GameManager::Get().Data();
    Vector2 toPlayer{m_player.pos.x - m_boss.pos.x, m_player.pos.y - m_boss.pos.y};
    float dist = VecLen(toPlayer);
    size_t ai = static_cast<size_t>(actionId);
    float cdOverride = paramsNode ? paramsNode->cooldown : -1.0f;
    float pMult = paramsNode ? paramsNode->powerMult : 1.0f;

    m_boss.lastAction = actionId;
    m_boss.lastStepReward = 0.0f;

    switch (actionId) {
        case BossActionId::IdleReposition: {
            Vector2 dir = VecNorm(toPlayer);
            Vector2 tangent{-dir.y, dir.x};
            float speed = (m_boss.enraged ? spec.enrageSpeed : spec.moveSpeed) * 0.6f;
            MoveEntityWithCollision(m_boss.pos, m_boss.radius, Vector2{tangent.x * speed * dt, tangent.y * speed * dt});
            return true;
        }
        case BossActionId::ChaseAStar: {
            float speed = m_boss.enraged ? spec.enrageSpeed : spec.moveSpeed;
            if (dist > spec.attackRange * 0.85f) {
                m_boss.repathTimer -= dt;
                if (m_boss.repathTimer <= 0.0f || m_boss.path.empty()) {
                    m_boss.repathTimer = 0.25f;
                    m_boss.path = GameManager::Get().Map().FindPath(m_boss.pos, m_player.pos, m_boss.radius);
                }
                while (!m_boss.path.empty() && VecLen(Vector2{m_boss.path.front().x - m_boss.pos.x, m_boss.path.front().y - m_boss.pos.y}) < 14.0f) {
                    m_boss.path.erase(m_boss.path.begin());
                }
                Vector2 moveTarget = m_boss.path.empty() ? m_player.pos : m_boss.path.front();
                Vector2 dir = VecNorm(Vector2{moveTarget.x - m_boss.pos.x, moveTarget.y - m_boss.pos.y});
                MoveEntityWithCollision(m_boss.pos, m_boss.radius, Vector2{dir.x * speed * dt, dir.y * speed * dt});
            }
            return true;
        }
        case BossActionId::MeleeSlam: {
            if (m_boss.actionCooldowns[ai] > 0.0f) return false;
            m_boss.actionCooldowns[ai] = (cdOverride >= 0.0f) ? cdOverride : (m_boss.enraged ? spec.attackCooldown * 0.8f : spec.attackCooldown);
            if (dist <= spec.attackRange + m_player.radius + 10.0f) {
                int dmg = std::max(1, static_cast<int>(std::round(spec.atk * pMult)));
                combat.DamagePlayer(dmg, m_boss.pos);
                m_boss.lastStepReward += 1.0f;
            }
            return true;
        }
        case BossActionId::FireballRing: {
            if (m_boss.actionCooldowns[ai] > 0.0f) return false;
            m_boss.actionCooldowns[ai] = (cdOverride >= 0.0f) ? cdOverride : (m_boss.enraged ? spec.fireballCooldown * 0.72f : spec.fireballCooldown);
            int count = paramsNode ? paramsNode->count : (m_boss.enraged ? spec.fireballCountP2 : spec.fireballCountP1);
            float spd = paramsNode ? paramsNode->speed : spec.fireballSpeed;
            m_boss.fireballAngleOffset += 0.35f;
            for (int i = 0; i < count; ++i) {
                float angle = m_boss.fireballAngleOffset + (2.0f * PI * i) / static_cast<float>(std::max(1, count));
                Vector2 vel{std::cos(angle) * spd, std::sin(angle) * spd};
                combat.SpawnProjectile(m_boss.pos, vel, std::max(1, static_cast<int>(spec.atk * 0.85f * pMult)), false, 603);
            }
            m_boss.lastStepReward += 0.35f;
            return true;
        }
        case BossActionId::AoeTelegraph: {
            if (m_boss.actionCooldowns[ai] > 0.0f) return false;
            m_boss.actionCooldowns[ai] = (cdOverride >= 0.0f) ? cdOverride : (m_boss.enraged ? spec.aoeCooldown * 0.75f : spec.aoeCooldown);
            float rad = paramsNode ? paramsNode->radius : spec.aoeRadius;
            float tel = paramsNode ? paramsNode->telegraphSec : spec.aoeTelegraph;
            int cnt = paramsNode ? std::clamp(paramsNode->count, 1, 5) : (m_boss.enraged ? 3 : 1);
            combat.SpawnTelegraphZone(m_player.pos, rad, tel, static_cast<int>(spec.atk * 1.35f * pMult));
            for (int extra = 1; extra < cnt; ++extra) {
                Vector2 offPos{
                    m_player.pos.x + static_cast<float>(GetRandomValue(-85, 85)),
                    m_player.pos.y + static_cast<float>(GetRandomValue(-85, 85))
                };
                combat.SpawnTelegraphZone(offPos, rad * 0.85f, tel + 0.22f * extra, static_cast<int>(spec.atk * 1.2f * pMult));
            }
            m_boss.lastStepReward += 0.45f;
            return true;
        }
        case BossActionId::ChargeDash: {
            if (m_boss.actionCooldowns[ai] > 0.0f) return false;
            m_boss.actionCooldowns[ai] = (cdOverride >= 0.0f) ? cdOverride : spec.chargeCooldown;
            m_boss.chargeTelegraphTimer = paramsNode ? paramsNode->telegraphSec : 0.65f;
            m_boss.chargeDir = VecNorm(toPlayer);
            m_boss.path.clear();
            m_boss.repathTimer = 0.0f;
            combat.SpawnFloatingText(Vector2{m_boss.pos.x, m_boss.pos.y - 42.0f},
                                     data.GetText("combat.boss_charge_float"), ORANGE, 18.0f);
            GameManager::Get().Audio().PlaySfx("sfx_boss_roar");
            m_boss.lastStepReward += 0.4f;
            return true;
        }
        case BossActionId::SummonMinions: {
            if (m_boss.actionCooldowns[ai] > 0.0f || m_boss.summonedCount >= 4) return false;
            m_boss.actionCooldowns[ai] = (cdOverride >= 0.0f) ? cdOverride : 12.0f;
            std::string mid = (paramsNode && !paramsNode->summonMonsterId.empty()) ? paramsNode->summonMonsterId : "skeleton";
            const MonsterSpec* mspec = data.GetMonsterSpec(mid);
            if (!mspec) return false;
            int cnt = paramsNode ? std::clamp(paramsNode->count, 1, 2) : 1;
            for (int k = 0; k < cnt && m_boss.summonedCount < 4; ++k) {
                Vector2 sp{m_boss.pos.x + (k == 0 ? -36.0f : 36.0f), m_boss.pos.y + 18.0f};
                if (!GameManager::Get().Map().IsCircleWalkable(sp, 13.0f)) sp = m_boss.pos;
                MonsterEntity me;
                me.instanceId = m_nextMonsterInstanceId++;
                me.specId = mspec->id;
                me.spawnPos = sp;
                me.pos = sp;
                me.patrolTarget = sp;
                me.hp = mspec->maxHp;
                me.maxHp = mspec->maxHp;
                me.alive = true;
                me.provokedByPlayer = false;
                me.aggroState = EvaluateMonsterAggroState(*mspec, me);
                m_monsters.push_back(std::move(me));
                ++m_boss.summonedCount;
            }
            GameManager::Get().AddToast(data.FormatText("toast.boss_summon", {spec.name}), ORANGE, 2.5f);
            m_boss.lastStepReward += 0.5f;
            return true;
        }
        case BossActionId::EnrageRoar: {
            if (m_boss.enraged) return false;
            m_boss.enraged = true;
            m_boss.actionCooldowns[ai] = 999.0f;
            GameManager::Get().AddToast(data.FormatText("toast.boss_enrage", {spec.name}), RED, 3.8f);
            combat.SpawnFloatingText(Vector2{m_boss.pos.x, m_boss.pos.y - 44.0f},
                                     data.GetText("combat.boss_enrage_float"), RED, 24.0f);
            GameManager::Get().Audio().PlaySfx("sfx_boss_roar");
            m_boss.lastStepReward += 0.8f;
            return true;
        }
        default:
            return false;
    }
}

void EntityManager::UpdateBoss(float dt) {
    if (!m_boss.active || !m_boss.alive) return;
    const BossSpec* spec = GameManager::Get().Data().GetBossSpec(m_boss.specId);
    if (!spec) return;

    auto& combat = GameManager::Get().Combat();
    const auto& data = GameManager::Get().Data();

    if (m_boss.hitFlashTimer > 0.0f) m_boss.hitFlashTimer -= dt;
    if (m_boss.attackCooldownTimer > 0.0f) m_boss.attackCooldownTimer -= dt;
    for (float& cd : m_boss.actionCooldowns) {
        if (cd > 0.0f) cd = std::max(0.0f, cd - dt);
    }
    m_boss.status.Update(dt);

    // Apply light knockback
    if (VecLen(m_boss.knockbackVel) > 4.0f) {
        MoveEntityWithCollision(m_boss.pos, m_boss.radius, Vector2{m_boss.knockbackVel.x * dt, m_boss.knockbackVel.y * dt});
        m_boss.knockbackVel.x *= std::exp(-12.0f * dt);
        m_boss.knockbackVel.y *= std::exp(-12.0f * dt);
    }

    if (m_boss.status.IsStunned()) {
        return;
    }

    Vector2 toPlayer{m_player.pos.x - m_boss.pos.x, m_player.pos.y - m_boss.pos.y};
    float dist = VecLen(toPlayer);

    // Ongoing Charge Dash execution
    if (m_boss.chargeTelegraphTimer > 0.0f) {
        m_boss.chargeTelegraphTimer -= dt;
        if (m_boss.chargeTelegraphTimer <= 0.0f) {
            m_boss.chargeActiveTimer = 0.48f;
        }
    } else if (m_boss.chargeActiveTimer > 0.0f) {
        m_boss.chargeActiveTimer -= dt;
        MoveEntityWithCollision(m_boss.pos, m_boss.radius,
                                Vector2{m_boss.chargeDir.x * spec->chargeSpeed * dt,
                                        m_boss.chargeDir.y * spec->chargeSpeed * dt});
        if (dist <= m_boss.radius + m_player.radius + 8.0f) {
            combat.DamagePlayer(static_cast<int>(spec->atk * 1.4f), m_boss.pos);
        }
    } else if (m_bossExternalStepped) {
        // External RL step loop invokes ExecuteBossAtomicAction directly; keep locomotion smooth between sub-steps
        if (m_boss.lastAction == BossActionId::ChaseAStar || m_boss.lastAction == BossActionId::IdleReposition) {
            ExecuteBossAtomicAction(m_boss.lastAction, *spec, nullptr, dt);
        }
    } else if (m_bossRLPolicy || HasLoadedBossPolicyModel(spec->id) || spec->hasBehaviorTree) {
        // Match RL training cadence (0.133s) when running built-in MLP inference so locomotion stays smooth
        const bool usingMLP = (!m_bossRLPolicy && HasLoadedBossPolicyModel(spec->id));
        if (usingMLP) {
            m_bossRLDecisionTimer -= dt;
            if (m_bossRLDecisionTimer <= 0.0f) {
                m_bossRLDecisionTimer = 0.133f;
                const BossBTNode* chosenNode = nullptr;
                BossActionId act = StepBossPolicyDecision(*spec, chosenNode);
                m_boss.lastAction = act;
                if (!ExecuteBossAtomicAction(act, *spec, chosenNode, dt)) {
                    m_boss.lastAction = BossActionId::ChaseAStar;
                    ExecuteBossAtomicAction(BossActionId::ChaseAStar, *spec, nullptr, dt);
                }
            } else if (m_boss.lastAction == BossActionId::ChaseAStar || m_boss.lastAction == BossActionId::IdleReposition) {
                ExecuteBossAtomicAction(m_boss.lastAction, *spec, nullptr, dt);
            }
        } else {
            // Atomic-Action Behavior Tree / External RL Callback Pipeline
            const BossBTNode* chosenNode = nullptr;
            BossActionId act = StepBossPolicyDecision(*spec, chosenNode);
            m_boss.lastAction = act;
            if (!ExecuteBossAtomicAction(act, *spec, chosenNode, dt)) {
                ExecuteBossAtomicAction(BossActionId::ChaseAStar, *spec, nullptr, dt);
            }
            // Keep A* movement flowing smoothly between periodic ranged/AoE casts
            if (act != BossActionId::ChaseAStar && act != BossActionId::IdleReposition && act != BossActionId::ChargeDash) {
                ExecuteBossAtomicAction(BossActionId::ChaseAStar, *spec, nullptr, dt);
            }
        }
    } else {
        // Legacy fallback when a boss has no behavior_tree defined
        if (!m_boss.enraged && static_cast<float>(m_boss.hp) <= static_cast<float>(m_boss.maxHp) * spec->enrageHpRatio) {
            ExecuteBossAtomicAction(BossActionId::EnrageRoar, *spec, nullptr, dt);
        }
        ExecuteBossAtomicAction(BossActionId::ChaseAStar, *spec, nullptr, dt);
        if (dist <= spec->attackRange + m_player.radius) {
            ExecuteBossAtomicAction(BossActionId::MeleeSlam, *spec, nullptr, dt);
        }
        ExecuteBossAtomicAction(BossActionId::FireballRing, *spec, nullptr, dt);
        ExecuteBossAtomicAction(BossActionId::AoeTelegraph, *spec, nullptr, dt);
        if (m_boss.enraged && dist > 60.0f) {
            ExecuteBossAtomicAction(BossActionId::ChargeDash, *spec, nullptr, dt);
        }
    }

    m_boss.animTimer += dt * (m_boss.enraged ? 8.5f : 5.5f);
    if (m_boss.animTimer >= 1.0f) {
        m_boss.animTimer -= 1.0f;
        m_boss.animFrame = (m_boss.animFrame + 1) % spec->frames;
    }
}

// =========================================================================
// Mindscape Skill Breakthrough Trial & RL-Ready Mirror-Self Implementation
// =========================================================================

MirrorRLModelProfile EntityManager::ComputeMirrorRLProfile(int stage) {
    int s = std::max(1, stage);
    MirrorRLModelProfile prof;
    prof.stage = s;
    static constexpr int kEpisodes[5] = {1000, 5000, 20000, 80000, 250000};
    static constexpr int kElos[5]     = {1200, 1450, 1700, 1950, 2200};
    static constexpr float kWins[5]   = {55.0f, 68.0f, 79.0f, 88.0f, 95.0f};
    if (s <= 5) {
        prof.trainingEpisodes = kEpisodes[s - 1];
        prof.eloRating = kElos[s - 1];
        prof.winRatePct = kWins[s - 1];
    } else {
        int extra = s - 5;
        prof.trainingEpisodes = 250000 * (1 << std::min(extra, 6));
        prof.eloRating = 2200 + extra * 150;
        prof.winRatePct = std::min(99.5f, 95.0f + extra * 1.1f);
    }
    // Identical stats to player — higher stages fight SMARTER (faster reactions, sharper combos & evades)
    prof.decisionInterval = std::max(0.11f, 0.44f - static_cast<float>(s - 1) * 0.065f);
    prof.skillUsageProb   = std::min(0.95f, 0.42f + static_cast<float>(s - 1) * 0.13f);
    prof.evadeProb        = std::min(0.85f, 0.22f + static_cast<float>(s - 1) * 0.14f);
    return prof;
}

bool EntityManager::StartMindscapeTrial(const std::string& skillId) {
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    auto& skills = gm.Skills();
    const SkillSpec* spec = data.GetSkillSpec(skillId);
    if (!spec) return false;

    std::string blockReason;
    if (!skills.CanStartBreakthrough(skillId, &blockReason)) {
        if (!blockReason.empty()) gm.AddToast(blockReason, RED, 3.2f);
        return false;
    }
    if (!data.GetMapSpec("map_mindscape")) return false;

    SkillMasteryState st = skills.GetSkillMastery(skillId);
    const auto& cfg = data.GetSkillConfig();

    MindscapeTrialState trial;
    trial.active = true;
    trial.awaitingNextDecision = false;
    trial.targetSkillId = skillId;
    trial.fromTier = st.tier;
    trial.toTier = st.tier + 1;
    trial.isGeukseong = (st.tier == cfg.maxNormalTier);
    trial.banPlayerDosul = (trial.isGeukseong && spec->school == SkillSchool::Martial);
    trial.currentStage = 1;
    trial.highestStageCleared = 0;
    trial.returnMapId = gm.Map().GetCurrentMapId();
    trial.returnPos = m_player.pos;
    if (trial.returnMapId == "map_mindscape" || trial.returnMapId.empty()) {
        trial.returnMapId = data.GetPlayerSpec().startMap;
        trial.returnPos = gm.Map().TileToWorldCenter(data.GetPlayerSpec().startTileX, data.GetPlayerSpec().startTileY);
    }

    gm.UI().CloseAllPanels();
    gm.Combat().ClearTransientEffects();
    if (!gm.ChangeMap("map_mindscape", 7, 9, false)) {
        return false;
    }

    m_mindscapeTrial = trial;
    RevivePlayerFull();
    m_player.invulnTimer = 0.8f;
    m_player.dir = Direction8::Right;
    m_player.facingVec = Direction8ToVector(m_player.dir);

    SpawnMirrorSelfFromPlayer(1);

    std::string targetTierTxt = skills.FormatSkillTierText(trial.toTier);
    gm.AddToast(data.FormatText("toast.mindscape_enter", {spec->name, targetTierTxt}), Color{155, 225, 255, 255}, 4.0f);
    if (trial.banPlayerDosul) {
        gm.AddToast(data.GetText("toast.mindscape_dosul_ban_notice"), ORANGE, 4.5f);
    }
    return true;
}

bool EntityManager::SpawnMirrorSelfFromPlayer(int stage) {
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const auto& pSpec = data.GetPlayerSpec();
    const auto& skills = gm.Skills();
    const auto& mapMgr = gm.Map();

    MirrorSelfEntity ms;
    ms.active = true;
    ms.alive = true;
    std::string baseName = m_player.name.empty() ? pSpec.name : m_player.name;
    ms.displayName = data.FormatText("world.mirror_self_name_fmt", {baseName, std::to_string(std::max(1, stage))});
    ms.pos = mapMgr.TileToWorldCenter(16, 9);
    ms.dir = Direction8::Left;
    ms.facingVec = Direction8ToVector(ms.dir);
    ms.animState = AnimState::Idle;

    // Mirror 100% of current Player combat stats
    ms.maxHp = m_player.maxHp;
    ms.hp = m_player.maxHp;
    ms.maxMp = m_player.maxMp;
    ms.mp = static_cast<float>(m_player.maxMp);
    ms.maxEnergy = m_player.maxEnergy;
    ms.energy = static_cast<float>(m_player.maxEnergy);
    ms.atk = GetEffectivePlayerAtk();
    ms.def = m_player.def;
    ms.moveSpeed = pSpec.moveSpeed * m_player.moveSpeedMult;
    ms.critChancePct = m_player.critChancePct;
    ms.critDamageMult = m_player.critDamageMult;
    ms.skillPowerMult = m_player.skillPowerMult;
    ms.dosulPowerMult = m_player.dosulPowerMult;
    ms.totalDoryeok = m_player.totalDoryeok;
    ms.radius = m_player.radius;

    // Mirror Player's currently equipped active skills
    ms.canUseDosul = true; // Even during Martial Geukseong where player's Dosul is banned, Mirror-Self CAN cast Dosul!
    bool hasDosulSkill = false;
    int slotCnt = skills.GetUnlockedSlotCount();
    for (int i = 0; i < slotCnt; ++i) {
        const std::string& sid = skills.GetEquippedSkillId(i);
        if (sid.empty()) continue;
        const SkillSpec* sk = data.GetSkillSpec(sid);
        if (!sk || sk->kind != SkillKind::Active) continue;
        if (sk->school == SkillSchool::Dosul) hasDosulSkill = true;
        ms.equippedSkillIds.push_back(sid);
    }
    // Guarantee Mirror-Self retains Dosul capability during Martial Geukseong trial (even if player unequipped Dosul)
    if (m_mindscapeTrial.active && m_mindscapeTrial.banPlayerDosul && !hasDosulSkill) {
        for (const auto& sid : skills.GetUnlockedSkillIds()) {
            const SkillSpec* sk = data.GetSkillSpec(sid);
            if (sk && sk->kind == SkillKind::Active && sk->school == SkillSchool::Dosul) {
                ms.equippedSkillIds.push_back(sid);
                hasDosulSkill = true;
                break;
            }
        }
        if (!hasDosulSkill && data.GetSkillSpec("ember_bolt")) {
            ms.equippedSkillIds.push_back("ember_bolt");
        }
    }
    ms.skillCooldowns.assign(ms.equippedSkillIds.size(), 0.35f);
    ms.modelProfile = ComputeMirrorRLProfile(stage);
    if (const RLPolicyModel* trainedModel = GetActiveMirrorPolicyModel(stage)) {
        const auto& meta = trainedModel->Metadata();
        if (meta.trainingEpisodes > 0) ms.modelProfile.trainingEpisodes = meta.trainingEpisodes;
        if (meta.eloRating > 0)        ms.modelProfile.eloRating = meta.eloRating;
        if (meta.winRatePct > 0.0f)    ms.modelProfile.winRatePct = meta.winRatePct;
        // Align decision cadence closely to RL training interval (0.133s at higher stages)
        ms.modelProfile.decisionInterval = std::max(0.133f, 0.28f - static_cast<float>(std::max(1, stage) - 1) * 0.038f);
    }
    ms.decisionTimer = 0.25f;
    ms.strafeSign = (stage % 2 == 0) ? -1.0f : 1.0f;

    m_mirrorSelf = std::move(ms);
    return true;
}

bool EntityManager::AdvanceMindscapeNextStage() {
    if (!m_mindscapeTrial.active || !m_mindscapeTrial.awaitingNextDecision) return false;
    auto& gm = GameManager::Get();
    gm.Combat().ClearTransientEffects();
    m_mindscapeTrial.currentStage += 1;
    m_mindscapeTrial.awaitingNextDecision = false;

    RevivePlayerFull();
    m_player.pos = gm.Map().TileToWorldCenter(7, 9);
    m_player.dir = Direction8::Right;
    m_player.facingVec = Direction8ToVector(m_player.dir);
    m_player.invulnTimer = 0.8f;

    SpawnMirrorSelfFromPlayer(m_mindscapeTrial.currentStage);
    const auto& prof = m_mirrorSelf.modelProfile;
    gm.AddToast(gm.Data().FormatText("toast.mindscape_next_stage", {
        std::to_string(prof.stage), std::to_string(prof.trainingEpisodes), std::to_string(prof.eloRating)
    }), GOLD, 3.6f);
    return true;
}

void EntityManager::FinishMindscapeTrial(bool applyBreakthrough) {
    if (!m_mindscapeTrial.active) return;
    auto& gm = GameManager::Get();
    MindscapeTrialState done = m_mindscapeTrial;
    m_mindscapeTrial = MindscapeTrialState{};
    m_mirrorSelf = MirrorSelfEntity{};
    gm.Combat().ClearTransientEffects();

    if (applyBreakthrough && done.highestStageCleared >= 1) {
        gm.Skills().CompleteSkillBreakthrough(done.targetSkillId, done.highestStageCleared);
    }

    const auto& pSpec = gm.Data().GetPlayerSpec();
    std::string retMap = done.returnMapId.empty() ? pSpec.startMap : done.returnMapId;
    int tx = pSpec.startTileX;
    int ty = pSpec.startTileY;
    if (gm.ChangeMap(retMap, tx, ty, false)) {
        if (gm.Map().IsCircleWalkable(done.returnPos, m_player.radius)) {
            m_player.pos = done.returnPos;
        }
    }
    RevivePlayerFull();
    gm.SnapCameraToPlayer();
}

void EntityManager::OnMirrorSelfDefeated() {
    if (GameManager::Get().IsHeadless()) return;
    if (!m_mindscapeTrial.active) return;
    m_mindscapeTrial.highestStageCleared = std::max(m_mindscapeTrial.highestStageCleared, m_mindscapeTrial.currentStage);
    m_mindscapeTrial.awaitingNextDecision = true;
    const auto& data = GameManager::Get().Data();
    GameManager::Get().AddToast(
        data.FormatText("toast.mindscape_stage_win", {std::to_string(m_mindscapeTrial.currentStage)}),
        LIME, 3.6f);
}

void EntityManager::OnPlayerDefeatedInMindscape() {
    if (GameManager::Get().IsHeadless()) return;
    if (!m_mindscapeTrial.active) return;
    const auto& data = GameManager::Get().Data();
    if (m_mindscapeTrial.highestStageCleared >= 1) {
        GameManager::Get().AddToast(
            data.FormatText("toast.mindscape_defeat_finalize", {std::to_string(m_mindscapeTrial.highestStageCleared)}),
            GOLD, 3.8f);
        FinishMindscapeTrial(true);
    } else {
        GameManager::Get().AddToast(data.GetText("toast.mindscape_defeat_retry"), ORANGE, 3.5f);
        FinishMindscapeTrial(false);
    }
}

MirrorSelfObservation EntityManager::ComputeMirrorObservation() const {
    MirrorSelfObservation obs{};
    Vector2 diff{m_player.pos.x - m_mirrorSelf.pos.x, m_player.pos.y - m_mirrorSelf.pos.y};
    float dist = VecLen(diff);
    Vector2 dir = (dist > 0.001f) ? Vector2{diff.x / dist, diff.y / dist} : Vector2{-1.0f, 0.0f};
    auto mask = ComputeMirrorActionMask();

    obs.features[0]  = std::clamp(static_cast<float>(m_mirrorSelf.hp) / static_cast<float>(std::max(1, m_mirrorSelf.maxHp)), 0.0f, 1.0f);
    obs.features[1]  = std::clamp(m_mirrorSelf.mp / static_cast<float>(std::max(1, m_mirrorSelf.maxMp)), 0.0f, 1.0f);
    obs.features[2]  = std::clamp(m_mirrorSelf.energy / static_cast<float>(std::max(1, m_mirrorSelf.maxEnergy)), 0.0f, 1.0f);
    obs.features[3]  = std::clamp(static_cast<float>(m_mirrorSelf.status.shieldHp) / static_cast<float>(std::max(1, m_mirrorSelf.maxHp)), 0.0f, 1.0f);
    obs.features[4]  = std::clamp(static_cast<float>(m_player.hp) / static_cast<float>(std::max(1, m_player.maxHp)), 0.0f, 1.0f);
    obs.features[5]  = std::clamp(m_player.mp / static_cast<float>(std::max(1, m_player.maxMp)), 0.0f, 1.0f);
    obs.features[6]  = std::clamp(m_player.energy / static_cast<float>(std::max(1, m_player.maxEnergy)), 0.0f, 1.0f);
    obs.features[7]  = std::clamp(dist / 320.0f, 0.0f, 1.0f);
    obs.features[8]  = dir.x;
    obs.features[9]  = dir.y;
    obs.features[10] = (m_player.attackTimer > 0.0f) ? 1.0f : 0.0f;
    obs.features[11] = (m_player.dosulCastTimer > 0.0f) ? 1.0f : 0.0f;
    obs.features[12] = mask[static_cast<size_t>(MirrorSelfActionId::MeleeSlash)] ? 1.0f : 0.0f;
    obs.features[13] = mask[static_cast<size_t>(MirrorSelfActionId::DashEvade)] ? 1.0f : 0.0f;
    obs.features[14] = mask[static_cast<size_t>(MirrorSelfActionId::CastSkill0)] ? 1.0f : 0.0f;
    obs.features[15] = std::clamp(static_cast<float>(m_mirrorSelf.modelProfile.stage) / 6.0f, 0.0f, 1.0f);
    obs.features[16] = mask[static_cast<size_t>(MirrorSelfActionId::CastSkill1)] ? 1.0f : 0.0f;
    obs.features[17] = mask[static_cast<size_t>(MirrorSelfActionId::CastSkill2)] ? 1.0f : 0.0f;

    HazardWallFeatures hw = ComputeHazardAndWallFeatures(m_mirrorSelf.pos, m_mirrorSelf.radius, true);
    obs.features[18] = hw.projDx;
    obs.features[19] = hw.projDy;
    obs.features[20] = hw.projProx;
    obs.features[21] = hw.projApproaching;
    obs.features[22] = hw.zoneDx;
    obs.features[23] = hw.zoneDy;
    obs.features[24] = hw.zoneUrgency;
    obs.features[25] = hw.zoneInDanger;
    obs.features[26] = hw.wallN;
    obs.features[27] = hw.wallS;
    obs.features[28] = hw.wallW;
    obs.features[29] = hw.wallE;
    return obs;
}

MirrorSelfObservation EntityManager::ComputePlayerObservation() const {
    MirrorSelfObservation obs{};
    Vector2 oppPos = m_player.pos;
    float oppHpRatio = 0.0f;
    float oppMpRatio = 0.0f;
    float oppEnRatio = 0.0f;
    bool oppAttacking = false;
    bool oppDosul = false;

    if (m_mirrorSelf.active && m_mirrorSelf.alive) {
        oppPos = m_mirrorSelf.pos;
        oppHpRatio = static_cast<float>(m_mirrorSelf.hp) / static_cast<float>(std::max(1, m_mirrorSelf.maxHp));
        oppMpRatio = m_mirrorSelf.mp / static_cast<float>(std::max(1, m_mirrorSelf.maxMp));
        oppEnRatio = m_mirrorSelf.energy / static_cast<float>(std::max(1, m_mirrorSelf.maxEnergy));
        oppAttacking = (m_mirrorSelf.attackTimer > 0.0f);
        oppDosul = (m_mirrorSelf.dosulCastTimer > 0.0f);
    } else if (m_boss.active && m_boss.alive) {
        oppPos = m_boss.pos;
        oppHpRatio = static_cast<float>(m_boss.hp) / static_cast<float>(std::max(1, m_boss.maxHp));
        oppAttacking = (m_boss.chargeTelegraphTimer > 0.0f || m_boss.chargeActiveTimer > 0.0f);
        oppDosul = m_boss.enraged;
    }

    Vector2 diff{oppPos.x - m_player.pos.x, oppPos.y - m_player.pos.y};
    float dist = VecLen(diff);
    Vector2 dir = (dist > 0.001f) ? Vector2{diff.x / dist, diff.y / dist} : Vector2{1.0f, 0.0f};
    auto mask = ComputePlayerActionMask();

    obs.features[0]  = std::clamp(static_cast<float>(m_player.hp) / static_cast<float>(std::max(1, m_player.maxHp)), 0.0f, 1.0f);
    obs.features[1]  = std::clamp(m_player.mp / static_cast<float>(std::max(1, m_player.maxMp)), 0.0f, 1.0f);
    obs.features[2]  = std::clamp(m_player.energy / static_cast<float>(std::max(1, m_player.maxEnergy)), 0.0f, 1.0f);
    obs.features[3]  = std::clamp(static_cast<float>(m_player.status.shieldHp) / static_cast<float>(std::max(1, m_player.maxHp)), 0.0f, 1.0f);
    obs.features[4]  = std::clamp(oppHpRatio, 0.0f, 1.0f);
    obs.features[5]  = std::clamp(oppMpRatio, 0.0f, 1.0f);
    obs.features[6]  = std::clamp(oppEnRatio, 0.0f, 1.0f);
    obs.features[7]  = std::clamp(dist / 320.0f, 0.0f, 1.0f);
    obs.features[8]  = dir.x;
    obs.features[9]  = dir.y;
    obs.features[10] = oppAttacking ? 1.0f : 0.0f;
    obs.features[11] = oppDosul ? 1.0f : 0.0f;
    obs.features[12] = mask[static_cast<size_t>(MirrorSelfActionId::MeleeSlash)] ? 1.0f : 0.0f;
    obs.features[13] = mask[static_cast<size_t>(MirrorSelfActionId::DashEvade)] ? 1.0f : 0.0f;
    obs.features[14] = mask[static_cast<size_t>(MirrorSelfActionId::CastSkill0)] ? 1.0f : 0.0f;
    obs.features[15] = std::clamp(static_cast<float>(m_player.level) / 30.0f, 0.0f, 1.0f);
    obs.features[16] = mask[static_cast<size_t>(MirrorSelfActionId::CastSkill1)] ? 1.0f : 0.0f;
    obs.features[17] = mask[static_cast<size_t>(MirrorSelfActionId::CastSkill2)] ? 1.0f : 0.0f;

    HazardWallFeatures hw = ComputeHazardAndWallFeatures(m_player.pos, m_player.radius, false);
    obs.features[18] = hw.projDx;
    obs.features[19] = hw.projDy;
    obs.features[20] = hw.projProx;
    obs.features[21] = hw.projApproaching;
    obs.features[22] = hw.zoneDx;
    obs.features[23] = hw.zoneDy;
    obs.features[24] = hw.zoneUrgency;
    obs.features[25] = hw.zoneInDanger;
    obs.features[26] = hw.wallN;
    obs.features[27] = hw.wallS;
    obs.features[28] = hw.wallW;
    obs.features[29] = hw.wallE;
    return obs;
}

std::array<bool, static_cast<size_t>(MirrorSelfActionId::Count)> EntityManager::ComputeMirrorActionMask() const {
    std::array<bool, static_cast<size_t>(MirrorSelfActionId::Count)> mask{};
    mask[static_cast<size_t>(MirrorSelfActionId::IdleStrafe)]  = true;
    mask[static_cast<size_t>(MirrorSelfActionId::ChaseMelee)]  = true;
    mask[static_cast<size_t>(MirrorSelfActionId::RetreatKite)] = true;
    mask[static_cast<size_t>(MirrorSelfActionId::MeleeSlash)]  = (m_mirrorSelf.attackCooldownTimer <= 0.0f);
    mask[static_cast<size_t>(MirrorSelfActionId::DashEvade)]   = (m_mirrorSelf.dashCooldownTimer <= 0.0f && m_mirrorSelf.dashTimer <= 0.0f);

    const auto& data = GameManager::Get().Data();
    for (size_t i = 0; i < 3; ++i) {
        bool valid = false;
        if (i < m_mirrorSelf.equippedSkillIds.size() &&
            (i >= m_mirrorSelf.skillCooldowns.size() || m_mirrorSelf.skillCooldowns[i] <= 0.0f)) {
            const SkillSpec* sk = data.GetSkillSpec(m_mirrorSelf.equippedSkillIds[i]);
            if (sk && (sk->school != SkillSchool::Dosul || m_mirrorSelf.canUseDosul)) {
                bool canPay = true;
                if (sk->costType == SkillCostType::Mp) canPay = (m_mirrorSelf.mp >= static_cast<float>(sk->costAmount));
                else if (sk->costType == SkillCostType::Energy) canPay = (m_mirrorSelf.energy >= static_cast<float>(sk->costAmount));
                else if (sk->costType == SkillCostType::Hp) canPay = (m_mirrorSelf.hp > sk->costAmount);
                valid = canPay;
            }
        }
        mask[static_cast<size_t>(MirrorSelfActionId::CastSkill0) + i] = valid;
    }
    return mask;
}

std::array<bool, static_cast<size_t>(MirrorSelfActionId::Count)> EntityManager::ComputePlayerActionMask() const {
    std::array<bool, static_cast<size_t>(MirrorSelfActionId::Count)> mask{};
    mask[static_cast<size_t>(MirrorSelfActionId::IdleStrafe)]  = true;
    mask[static_cast<size_t>(MirrorSelfActionId::ChaseMelee)]  = true;
    mask[static_cast<size_t>(MirrorSelfActionId::RetreatKite)] = true;
    mask[static_cast<size_t>(MirrorSelfActionId::MeleeSlash)]  =
        (m_player.attackCooldownTimer <= 0.0f && m_player.attackTimer <= 0.0f && !(m_player.dashTimer > 0.0f && m_player.dashIsRoll));
    mask[static_cast<size_t>(MirrorSelfActionId::DashEvade)]   =
        (m_player.dashCooldownTimer <= 0.0f && m_player.dashTimer <= 0.0f);

    const auto& data = GameManager::Get().Data();
    const auto& skills = GameManager::Get().Skills();
    int slots = skills.GetUnlockedSlotCount();
    for (int i = 0; i < 3; ++i) {
        bool valid = false;
        if (i < slots && skills.GetSlotCooldown(i) <= 0.0f) {
            const std::string& sid = skills.GetEquippedSkillId(i);
            if (!sid.empty()) {
                const SkillSpec* sk = data.GetSkillSpec(sid);
                if (sk && sk->kind == SkillKind::Active &&
                    !(sk->school == SkillSchool::Dosul && IsPlayerDosulBanned()) &&
                    skills.CanPayCost(*sk)) {
                    valid = true;
                }
            }
        }
        mask[static_cast<size_t>(MirrorSelfActionId::CastSkill0) + static_cast<size_t>(i)] = valid;
    }
    return mask;
}

std::array<bool, static_cast<size_t>(BossActionId::Count)> EntityManager::ComputeBossActionMask() const {
    std::array<bool, static_cast<size_t>(BossActionId::Count)> mask{};
    mask[static_cast<size_t>(BossActionId::IdleReposition)] = true;
    mask[static_cast<size_t>(BossActionId::ChaseAStar)]     = true;
    const BossSpec* spec = GameManager::Get().Data().GetBossSpec(m_boss.specId);
    if (!spec || !m_boss.active || !m_boss.alive) return mask;

    float dist = VecLen(Vector2{m_player.pos.x - m_boss.pos.x, m_player.pos.y - m_boss.pos.y});
    mask[static_cast<size_t>(BossActionId::MeleeSlam)] =
        (m_boss.actionCooldowns[static_cast<size_t>(BossActionId::MeleeSlam)] <= 0.0f && dist <= spec->attackRange + m_player.radius + 14.0f);
    mask[static_cast<size_t>(BossActionId::FireballRing)] =
        (m_boss.actionCooldowns[static_cast<size_t>(BossActionId::FireballRing)] <= 0.0f);
    mask[static_cast<size_t>(BossActionId::AoeTelegraph)] =
        (m_boss.actionCooldowns[static_cast<size_t>(BossActionId::AoeTelegraph)] <= 0.0f);
    mask[static_cast<size_t>(BossActionId::ChargeDash)] =
        (m_boss.actionCooldowns[static_cast<size_t>(BossActionId::ChargeDash)] <= 0.0f &&
         m_boss.chargeTelegraphTimer <= 0.0f && m_boss.chargeActiveTimer <= 0.0f);
    mask[static_cast<size_t>(BossActionId::SummonMinions)] =
        (m_boss.actionCooldowns[static_cast<size_t>(BossActionId::SummonMinions)] <= 0.0f && m_boss.summonedCount < 4);
    mask[static_cast<size_t>(BossActionId::EnrageRoar)] =
        (!m_boss.enraged && static_cast<float>(m_boss.hp) <= static_cast<float>(m_boss.maxHp) * spec->enrageHpRatio);
    return mask;
}

bool EntityManager::ResetMindscapeRLArena(int stage, int playerLevel, const std::vector<std::string>& equippedSkills, bool banPlayerDosul) {
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    auto& skills = gm.Skills();
    if (!data.GetMapSpec("map_mindscape")) return false;

    gm.Combat().ClearTransientEffects();
    gm.Economy().Reset();
    skills.Reset();
    ResetPlayerFromSpec("RLPlayer");

    int lvl = std::clamp(playerLevel, 1, data.GetPlayerSpec().maxLevel);
    m_player.level = lvl;
    m_player.baseDoryeok = std::max(m_player.baseDoryeok, 3);
    skills.RefreshUnlocksForLevel(lvl, false);
    if (!equippedSkills.empty()) {
        int wantSlots = std::max(3, static_cast<int>(equippedSkills.size()));
        skills.SetUnlockedSlotCount(wantSlots);
        for (size_t i = 0; i < equippedSkills.size(); ++i) {
            skills.UnlockSkill(equippedSkills[i], false);
            skills.EquipSkill(static_cast<int>(i), equippedSkills[i], false);
        }
    }
    RecalculatePlayerStats();
    RevivePlayerFull();
    m_player.invulnTimer = 0.0f;

    if (gm.Map().GetCurrentMapId() != "map_mindscape") {
        if (!gm.ChangeMap("map_mindscape", 7, 10, false)) return false;
    } else {
        m_monsters.clear();
        m_boss = BossEntity{};
        m_player.pos = gm.Map().TileToWorldCenter(7, 10);
        m_player.dir = Direction8::Right;
        m_player.facingVec = Direction8ToVector(m_player.dir);
    }

    m_mindscapeTrial = MindscapeTrialState{};
    m_mindscapeTrial.active = true;
    m_mindscapeTrial.banPlayerDosul = banPlayerDosul;
    m_mindscapeTrial.currentStage = std::max(1, stage);
    m_mindscapeTrial.awaitingNextDecision = false;
    m_playerStrafeSign = 1.0f;

    SpawnMirrorSelfFromPlayer(std::max(1, stage));
    m_mirrorSelf.skillCooldowns.assign(m_mirrorSelf.equippedSkillIds.size(), 0.0f);
    m_mirrorSelf.decisionTimer = 0.0f;
    m_mirrorSelf.lastStepReward = 0.0f;
    RebuildSpatialGrids();
    return true;
}

bool EntityManager::ResetBossRLArena(int playerLevel, const std::vector<std::string>& equippedSkills) {
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    auto& skills = gm.Skills();
    if (!data.GetMapSpec("boss_room")) return false;

    gm.Combat().ClearTransientEffects();
    gm.Economy().Reset();
    skills.Reset();
    ResetPlayerFromSpec("RLPlayer");

    int lvl = std::clamp(playerLevel, 1, data.GetPlayerSpec().maxLevel);
    m_player.level = lvl;
    m_player.baseDoryeok = std::max(m_player.baseDoryeok, 5);
    skills.RefreshUnlocksForLevel(lvl, false);
    if (!equippedSkills.empty()) {
        int wantSlots = std::max(3, static_cast<int>(equippedSkills.size()));
        skills.SetUnlockedSlotCount(wantSlots);
        for (size_t i = 0; i < equippedSkills.size(); ++i) {
            skills.UnlockSkill(equippedSkills[i], false);
            skills.EquipSkill(static_cast<int>(i), equippedSkills[i], false);
        }
    }
    RecalculatePlayerStats();
    RevivePlayerFull();
    m_player.invulnTimer = 0.0f;

    m_mindscapeTrial = MindscapeTrialState{};
    m_mirrorSelf = MirrorSelfEntity{};
    m_playerStrafeSign = 1.0f;

    if (!gm.ChangeMap("boss_room", 11, 13, false)) return false;
    m_player.dir = Direction8::Up;
    m_player.facingVec = Direction8ToVector(m_player.dir);
    m_boss.lastStepReward = 0.0f;
    m_boss.actionCooldowns.fill(0.0f);
    RebuildSpatialGrids();
    return m_boss.active && m_boss.alive;
}

bool EntityManager::ExecutePlayerAtomicAction(MirrorSelfActionId actionId, float dt) {
    if (m_player.hp <= 0 || m_player.status.IsStunned()) return false;
    auto& gm = GameManager::Get();
    const auto& pSpec = gm.Data().GetPlayerSpec();

    Vector2 oppPos = m_player.pos;
    if (m_mirrorSelf.active && m_mirrorSelf.alive) {
        oppPos = m_mirrorSelf.pos;
    } else if (m_boss.active && m_boss.alive) {
        oppPos = m_boss.pos;
    }

    Vector2 toOpp{oppPos.x - m_player.pos.x, oppPos.y - m_player.pos.y};
    float dist = VecLen(toOpp);
    Vector2 dir = (dist > 0.001f) ? Vector2{toOpp.x / dist, toOpp.y / dist} : Vector2{1.0f, 0.0f};
    if (m_player.dashTimer <= 0.0f) {
        m_player.facingVec = dir;
        m_player.dir = VectorToDirection8(dir.x, dir.y, m_player.dir);
    }

    float spd = pSpec.moveSpeed * m_player.moveSpeedMult * m_player.status.speedBuffMult;
    switch (actionId) {
        case MirrorSelfActionId::IdleStrafe: {
            if (m_player.dashTimer > 0.0f) return true;
            Vector2 perp{-dir.y * m_playerStrafeSign, dir.x * m_playerStrafeSign};
            MoveEntityWithCollision(m_player.pos, m_player.radius, Vector2{perp.x * spd * 0.72f * dt, perp.y * spd * 0.72f * dt});
            m_player.animState = AnimState::Walk;
            return true;
        }
        case MirrorSelfActionId::ChaseMelee: {
            if (m_player.dashTimer > 0.0f) return true;
            if (dist > 34.0f) {
                MoveEntityWithCollision(m_player.pos, m_player.radius, Vector2{dir.x * spd * dt, dir.y * spd * dt});
                m_player.animState = AnimState::Walk;
            }
            return true;
        }
        case MirrorSelfActionId::RetreatKite: {
            if (m_player.dashTimer > 0.0f) return true;
            MoveEntityWithCollision(m_player.pos, m_player.radius, Vector2{-dir.x * spd * 0.85f * dt, -dir.y * spd * 0.85f * dt});
            m_player.animState = AnimState::Walk;
            return true;
        }
        case MirrorSelfActionId::DashEvade: {
            if (m_player.dashCooldownTimer > 0.0f || m_player.dashTimer > 0.0f) return false;
            m_player.dashTimer = pSpec.dashDuration;
            m_player.dashDurationTotal = std::max(0.05f, pSpec.dashDuration);
            m_player.dashCooldownTimer = pSpec.dashCooldown;
            m_player.dashSpeed = pSpec.dashSpeed;
            m_player.dashIsRoll = true;
            m_player.invulnTimer = std::max(m_player.invulnTimer, pSpec.dashDuration + 0.04f);
            m_playerStrafeSign = -m_playerStrafeSign;
            m_player.dashDir = VecNorm(Vector2{-dir.y * m_playerStrafeSign - dir.x * 0.45f,
                                               dir.x * m_playerStrafeSign - dir.y * 0.45f});
            m_player.dir = VectorToDirection8(m_player.dashDir.x, m_player.dashDir.y, m_player.dir);
            m_player.facingVec = Direction8ToVector(m_player.dir);
            m_player.attackTimer = 0.0f;
            m_player.dosulCastTimer = 0.0f;
            m_player.animState = AnimState::Roll;
            return true;
        }
        case MirrorSelfActionId::MeleeSlash: {
            if (m_player.attackCooldownTimer > 0.0f || m_player.attackTimer > 0.0f ||
                (m_player.dashTimer > 0.0f && m_player.dashIsRoll)) return false;
            m_player.attackTimer = pSpec.attackDuration;
            m_player.attackCooldownTimer = pSpec.attackCooldown;
            m_player.attackHitApplied = false;
            m_player.dosulCastTimer = 0.0f;
            m_player.animState = AnimState::Attack;
            m_player.animFrame = 0;
            return true;
        }
        case MirrorSelfActionId::CastSkill0:
        case MirrorSelfActionId::CastSkill1:
        case MirrorSelfActionId::CastSkill2: {
            int slotIdx = static_cast<int>(actionId) - static_cast<int>(MirrorSelfActionId::CastSkill0);
            return gm.Skills().TryCastSlot(slotIdx);
        }
        default:
            return false;
    }
}

MirrorSelfActionId EntityManager::StepPlayerHeuristicDecision(const std::string& style) {
    auto mask = ComputePlayerActionMask();
    MirrorSelfObservation obs = ComputePlayerObservation();
    float dist = obs.features[7] * 320.0f;
    float selfHp = obs.features[0];
    bool oppAttacking = (obs.features[10] > 0.5f || obs.features[11] > 0.5f);
    bool projDanger = (obs.features[20] > 0.50f && obs.features[21] > 0.5f);
    bool zoneDanger = (obs.features[25] > 0.5f);
    const bool kiteStyle = (style == "kite" || style == "heuristic_kite");

    // Evade imminent projectiles / telegraph zones / close attacks
    if ((projDanger || zoneDanger || (oppAttacking && dist < 80.0f)) &&
        mask[static_cast<size_t>(MirrorSelfActionId::DashEvade)] &&
        GetRandomValue(1, 100) <= (kiteStyle ? 75 : 45)) {
        return MirrorSelfActionId::DashEvade;
    }

    const auto& data = GameManager::Get().Data();
    const auto& skills = GameManager::Get().Skills();
    for (int i = 0; i < 3; ++i) {
        size_t ai = static_cast<size_t>(MirrorSelfActionId::CastSkill0) + static_cast<size_t>(i);
        if (!mask[ai]) continue;
        const SkillSpec* sk = data.GetSkillSpec(skills.GetEquippedSkillId(i));
        if (!sk) continue;
        bool isDef = false, isRanged = false;
        for (const auto& ef : sk->effects) {
            if (ef.type == "heal" || ef.type == "shield") isDef = true;
            if (ef.type == "spawn_projectile" || ef.type == "spawn_zone") isRanged = true;
        }
        if (isDef && selfHp > (kiteStyle ? 0.72f : 0.65f)) continue;
        if (!isDef && !isRanged && dist > 84.0f) continue;
        if (isRanged && dist > 270.0f) continue;
        return static_cast<MirrorSelfActionId>(ai);
    }

    if (kiteStyle) {
        // Mid-range kiting bot: retreats if opponent gets close, strafes at mid-range, forces opponent to chase!
        if (dist <= 46.0f && mask[static_cast<size_t>(MirrorSelfActionId::MeleeSlash)] && GetRandomValue(1, 100) <= 40) {
            return MirrorSelfActionId::MeleeSlash;
        }
        float minWall = std::min({obs.features[26], obs.features[27], obs.features[28], obs.features[29]});
        if (dist < 135.0f && minWall > 0.18f) {
            return MirrorSelfActionId::RetreatKite;
        }
        if (dist > 220.0f) {
            return MirrorSelfActionId::ChaseMelee;
        }
        return MirrorSelfActionId::IdleStrafe;
    }

    if (dist <= 48.0f && mask[static_cast<size_t>(MirrorSelfActionId::MeleeSlash)]) {
        return MirrorSelfActionId::MeleeSlash;
    }
    if (dist > 44.0f) return MirrorSelfActionId::ChaseMelee;
    return MirrorSelfActionId::IdleStrafe;
}

void EntityManager::RenderRLDebugWorldOverlay() const {
    if (!m_rlDebugOverlayEnabled || !m_rlDebugSnapshot.valid) return;
    bool aliveTarget = (m_rlDebugSnapshot.arena == "boss")
        ? (m_boss.active && m_boss.alive)
        : (m_mirrorSelf.active && m_mirrorSelf.alive);
    if (!aliveTarget) return;

    Vector2 p = (m_rlDebugSnapshot.arena == "boss") ? m_boss.pos : m_mirrorSelf.pos;
    auto drawRay = [&](float dx, float dy, float norm) {
        float len = norm * 128.0f;
        Color col = (norm < 0.25f) ? Color{255, 85, 75, 200} : Color{80, 235, 195, 150};
        DrawLineEx(p, Vector2{p.x + dx * len, p.y + dy * len}, 1.5f, col);
        DrawCircleV(Vector2{p.x + dx * len, p.y + dy * len}, 2.5f, col);
    };
    drawRay(0.0f, -1.0f, m_rlDebugSnapshot.wallN);
    drawRay(0.0f,  1.0f, m_rlDebugSnapshot.wallS);
    drawRay(-1.0f, 0.0f, m_rlDebugSnapshot.wallW);
    drawRay(1.0f,  0.0f, m_rlDebugSnapshot.wallE);

    if (m_rlDebugSnapshot.projProx > 0.05f) {
        float pDist = (1.0f - m_rlDebugSnapshot.projProx) * 320.0f;
        Vector2 target{p.x + m_rlDebugSnapshot.projDx * pDist, p.y + m_rlDebugSnapshot.projDy * pDist};
        DrawLineEx(p, target, 2.0f, Color{255, 195, 55, 225});
    }
    if (m_rlDebugSnapshot.inZoneDanger) {
        DrawCircleLines(static_cast<int>(p.x), static_cast<int>(p.y), 30.0f, Color{255, 65, 65, 235});
    }
}

MirrorSelfActionId EntityManager::StepMirrorPolicyDecision() {
    MirrorSelfObservation obs = ComputeMirrorObservation();
    ++m_mirrorSelf.rlDecisionSteps;
    if (m_mirrorRLPolicy) {
        MirrorSelfActionId act = m_mirrorRLPolicy(obs);
        m_mirrorSelf.lastAction = act;
        return act;
    }

    // Pure C++ MLP Inference Model (loaded from data/rl_models/mirror_stage{N}.json or mirror_policy.json)
    if (const RLPolicyModel* model = GetActiveMirrorPolicyModel(m_mirrorSelf.modelProfile.stage)) {
        if (model->ObsDim() == MirrorSelfObservation::kDim &&
            model->ActionDim() == static_cast<int>(MirrorSelfActionId::Count)) {
            auto mask = ComputeMirrorActionMask();
            // Stage-calibrated softmax temperature: Stage 1 exploratory -> Stage 5+ greedy optimal
            static constexpr float kStageTemps[5] = {0.55f, 0.32f, 0.18f, 0.08f, 0.0f};
            int s = std::clamp(m_mirrorSelf.modelProfile.stage, 1, 5);
            float temp = kStageTemps[s - 1];
            int ai = model->SelectAction(obs.features.data(), MirrorSelfObservation::kDim,
                                         mask.data(), static_cast<int>(MirrorSelfActionId::Count), temp);
            ai = std::clamp(ai, 0, static_cast<int>(MirrorSelfActionId::Count) - 1);
            if (!GameManager::Get().IsHeadless()) {
                auto probs = model->ComputeMaskedProbabilities(obs.features.data(), MirrorSelfObservation::kDim,
                                                               mask.data(), static_cast<int>(MirrorSelfActionId::Count), 1.0f);
                m_rlDebugSnapshot.valid = true;
                m_rlDebugSnapshot.arena = "mindscape";
                m_rlDebugSnapshot.modelId = model->Metadata().modelId;
                m_rlDebugSnapshot.eloRating = model->Metadata().eloRating;
                m_rlDebugSnapshot.obsDim = model->ObsDim();
                m_rlDebugSnapshot.chosenAction = ai;
                for (size_t i = 0; i < 8; ++i) {
                    m_rlDebugSnapshot.probs[i] = (i < probs.size()) ? probs[i] : 0.0f;
                    m_rlDebugSnapshot.mask[i] = mask[i];
                }
                m_rlDebugSnapshot.entityPos = m_mirrorSelf.pos;
                m_rlDebugSnapshot.distPx = obs.features[7] * 320.0f;
                m_rlDebugSnapshot.projDx = obs.features[18];
                m_rlDebugSnapshot.projDy = obs.features[19];
                m_rlDebugSnapshot.projProx = obs.features[20];
                m_rlDebugSnapshot.inZoneDanger = (obs.features[25] > 0.5f);
                m_rlDebugSnapshot.wallN = obs.features[26];
                m_rlDebugSnapshot.wallS = obs.features[27];
                m_rlDebugSnapshot.wallW = obs.features[28];
                m_rlDebugSnapshot.wallE = obs.features[29];
            }
            m_mirrorSelf.lastAction = static_cast<MirrorSelfActionId>(ai);
            return m_mirrorSelf.lastAction;
        }
    }

    // Built-in stage-scaled tactical policy fallback when no trained RL weights file exists
    const auto& prof = m_mirrorSelf.modelProfile;
    float dist = obs.features[7] * 320.0f;
    float selfHp = obs.features[0];
    bool playerSwinging = (obs.features[10] > 0.5f || obs.features[11] > 0.5f);

    if (playerSwinging && dist < 82.0f && m_mirrorSelf.dashCooldownTimer <= 0.0f) {
        if (GetRandomValue(1, 100) <= static_cast<int>(prof.evadeProb * 100.0f)) {
            m_mirrorSelf.lastAction = MirrorSelfActionId::DashEvade;
            return m_mirrorSelf.lastAction;
        }
    }

    const auto& data = GameManager::Get().Data();
    if (GetRandomValue(1, 100) <= static_cast<int>(prof.skillUsageProb * 100.0f)) {
        for (size_t i = 0; i < m_mirrorSelf.equippedSkillIds.size() && i < 3; ++i) {
            if (i < m_mirrorSelf.skillCooldowns.size() && m_mirrorSelf.skillCooldowns[i] > 0.0f) continue;
            const SkillSpec* sk = data.GetSkillSpec(m_mirrorSelf.equippedSkillIds[i]);
            if (!sk) continue;
            if (sk->school == SkillSchool::Dosul && !m_mirrorSelf.canUseDosul) continue;
            if (sk->costType == SkillCostType::Mp && m_mirrorSelf.mp < static_cast<float>(sk->costAmount)) continue;
            if (sk->costType == SkillCostType::Energy && m_mirrorSelf.energy < static_cast<float>(sk->costAmount)) continue;
            if (sk->costType == SkillCostType::Hp && m_mirrorSelf.hp <= sk->costAmount + 10) continue;

            bool isDefensive = false;
            bool isRanged = false;
            for (const auto& ef : sk->effects) {
                if (ef.type == "heal" || ef.type == "shield") isDefensive = true;
                if (ef.type == "spawn_projectile" || ef.type == "spawn_zone") isRanged = true;
            }
            if (isDefensive && selfHp > 0.68f) continue;
            if (!isDefensive && !isRanged && dist > 86.0f) continue;
            if (isRanged && dist > 260.0f) continue;

            m_mirrorSelf.lastAction = static_cast<MirrorSelfActionId>(static_cast<int>(MirrorSelfActionId::CastSkill0) + static_cast<int>(i));
            return m_mirrorSelf.lastAction;
        }
    }

    if (dist <= 48.0f && m_mirrorSelf.attackCooldownTimer <= 0.0f) {
        m_mirrorSelf.lastAction = MirrorSelfActionId::MeleeSlash;
    } else if (selfHp < 0.35f && prof.stage >= 3 && dist < 72.0f) {
        m_mirrorSelf.lastAction = MirrorSelfActionId::RetreatKite;
    } else if (dist > 44.0f) {
        m_mirrorSelf.lastAction = MirrorSelfActionId::ChaseMelee;
    } else {
        m_mirrorSelf.lastAction = MirrorSelfActionId::IdleStrafe;
    }
    return m_mirrorSelf.lastAction;
}

bool EntityManager::ExecuteMirrorAtomicAction(MirrorSelfActionId actionId, float dt) {
    auto& gm = GameManager::Get();
    const auto& data = gm.Data();
    const auto& pSpec = data.GetPlayerSpec();
    auto& combat = gm.Combat();

    Vector2 toPlayer{m_player.pos.x - m_mirrorSelf.pos.x, m_player.pos.y - m_mirrorSelf.pos.y};
    float dist = VecLen(toPlayer);
    Vector2 dir = (dist > 0.001f) ? Vector2{toPlayer.x / dist, toPlayer.y / dist} : Vector2{-1.0f, 0.0f};
    m_mirrorSelf.facingVec = dir;
    m_mirrorSelf.dir = VectorToDirection8(dir.x, dir.y, m_mirrorSelf.dir);
    float spd = m_mirrorSelf.moveSpeed * m_mirrorSelf.status.speedBuffMult;

    switch (actionId) {
        case MirrorSelfActionId::IdleStrafe: {
            Vector2 perp{-dir.y * m_mirrorSelf.strafeSign, dir.x * m_mirrorSelf.strafeSign};
            MoveEntityWithCollision(m_mirrorSelf.pos, m_mirrorSelf.radius, Vector2{perp.x * spd * 0.72f * dt, perp.y * spd * 0.72f * dt});
            m_mirrorSelf.animState = AnimState::Walk;
            return true;
        }
        case MirrorSelfActionId::ChaseMelee: {
            if (dist > 34.0f) {
                MoveEntityWithCollision(m_mirrorSelf.pos, m_mirrorSelf.radius, Vector2{dir.x * spd * dt, dir.y * spd * dt});
                m_mirrorSelf.animState = AnimState::Walk;
            }
            return true;
        }
        case MirrorSelfActionId::RetreatKite: {
            MoveEntityWithCollision(m_mirrorSelf.pos, m_mirrorSelf.radius, Vector2{-dir.x * spd * 0.85f * dt, -dir.y * spd * 0.85f * dt});
            m_mirrorSelf.animState = AnimState::Walk;
            return true;
        }
        case MirrorSelfActionId::DashEvade: {
            if (m_mirrorSelf.dashCooldownTimer > 0.0f) return false;
            m_mirrorSelf.dashCooldownTimer = pSpec.dashCooldown;
            m_mirrorSelf.dashTimer = pSpec.dashDuration;
            m_mirrorSelf.invulnTimer = pSpec.dashDuration + 0.06f;
            m_mirrorSelf.strafeSign = -m_mirrorSelf.strafeSign;
            m_mirrorSelf.dashDir = VecNorm(Vector2{-dir.y * m_mirrorSelf.strafeSign - dir.x * 0.45f,
                                                   dir.x * m_mirrorSelf.strafeSign - dir.y * 0.45f});
            m_mirrorSelf.animState = AnimState::Roll;
            return true;
        }
        case MirrorSelfActionId::MeleeSlash: {
            if (m_mirrorSelf.attackCooldownTimer > 0.0f) return false;
            m_mirrorSelf.attackCooldownTimer = pSpec.attackCooldown * 1.1f;
            m_mirrorSelf.attackTimer = pSpec.attackDuration;
            m_mirrorSelf.animState = AnimState::Attack;
            m_mirrorSelf.animFrame = 0;
            Vector2 hitCenter{m_mirrorSelf.pos.x + dir.x * (pSpec.attackRange * 0.55f),
                              m_mirrorSelf.pos.y + dir.y * (pSpec.attackRange * 0.55f)};
            float angleDeg = std::atan2(dir.y, dir.x) * (180.0f / PI);
            combat.SpawnVisualEffect(hitCenter, angleDeg, 1.35f, 601, 0.22f, Color{150, 210, 255, 235});
            if (dist <= pSpec.attackRange + m_player.radius + 8.0f) {
                int effAtk = std::max(1, static_cast<int>(std::round(m_mirrorSelf.atk * m_mirrorSelf.status.atkBuffMult)));
                combat.DamagePlayer(effAtk, m_mirrorSelf.pos);
                m_mirrorSelf.lastStepReward += 0.5f;
            }
            return true;
        }
        case MirrorSelfActionId::CastSkill0:
        case MirrorSelfActionId::CastSkill1:
        case MirrorSelfActionId::CastSkill2: {
            size_t si = static_cast<size_t>(static_cast<int>(actionId) - static_cast<int>(MirrorSelfActionId::CastSkill0));
            if (si >= m_mirrorSelf.equippedSkillIds.size()) return false;
            if (si < m_mirrorSelf.skillCooldowns.size() && m_mirrorSelf.skillCooldowns[si] > 0.0f) return false;
            const SkillSpec* sk = data.GetSkillSpec(m_mirrorSelf.equippedSkillIds[si]);
            if (!sk) return false;
            if (sk->school == SkillSchool::Dosul && !m_mirrorSelf.canUseDosul) return false;
            if (sk->costType == SkillCostType::Mp) {
                if (m_mirrorSelf.mp < static_cast<float>(sk->costAmount)) return false;
                m_mirrorSelf.mp -= static_cast<float>(sk->costAmount);
            } else if (sk->costType == SkillCostType::Energy) {
                if (m_mirrorSelf.energy < static_cast<float>(sk->costAmount)) return false;
                m_mirrorSelf.energy -= static_cast<float>(sk->costAmount);
            } else if (sk->costType == SkillCostType::Hp) {
                if (m_mirrorSelf.hp <= sk->costAmount) return false;
                m_mirrorSelf.hp -= sk->costAmount;
            }
            m_mirrorSelf.skillCooldowns[si] = sk->cooldown;
            if (sk->school == SkillSchool::Dosul) {
                m_mirrorSelf.dosulCastTimer = std::max(0.15f, pSpec.anim.dosulDuration);
                m_mirrorSelf.animState = AnimState::DosulCast;
                if (!sk->castGlyph.empty()) {
                    m_mirrorSelf.dosulHaloGlyph = sk->castGlyph;
                    m_mirrorSelf.dosulHaloColor = sk->castHaloColor;
                    m_mirrorSelf.dosulGlyphColor = sk->castGlyphColor;
                    m_mirrorSelf.dosulHaloDurationTotal = std::max(0.2f, sk->castHaloDuration);
                    m_mirrorSelf.dosulHaloTimer = m_mirrorSelf.dosulHaloDurationTotal;
                }
            } else {
                m_mirrorSelf.attackTimer = pSpec.attackDuration;
                m_mirrorSelf.animState = AnimState::Attack;
            }
            int effAtk = std::max(1, static_cast<int>(std::round(m_mirrorSelf.atk * m_mirrorSelf.status.atkBuffMult *
                                  (sk->school == SkillSchool::Dosul ? m_mirrorSelf.dosulPowerMult : m_mirrorSelf.skillPowerMult))));
            float dosulMult = 1.0f + static_cast<float>(m_mirrorSelf.totalDoryeok) * pSpec.doryeokDosulPowerPctPerPoint * 0.01f;
            gm.Skills().ExecuteMirrorSkill(sk->id, m_mirrorSelf.pos, dir, effAtk, dosulMult);
            m_mirrorSelf.lastStepReward += 0.35f;
            return true;
        }
        default:
            return false;
    }
}

void EntityManager::UpdateMirrorSelf(float dt) {
    if (!m_mirrorSelf.active || !m_mirrorSelf.alive || m_mindscapeTrial.awaitingNextDecision) return;
    const auto& pSpec = GameManager::Get().Data().GetPlayerSpec();

    if (m_mirrorSelf.hitFlashTimer > 0.0f) m_mirrorSelf.hitFlashTimer = std::max(0.0f, m_mirrorSelf.hitFlashTimer - dt);
    if (m_mirrorSelf.invulnTimer > 0.0f) m_mirrorSelf.invulnTimer = std::max(0.0f, m_mirrorSelf.invulnTimer - dt);
    if (m_mirrorSelf.attackCooldownTimer > 0.0f) m_mirrorSelf.attackCooldownTimer = std::max(0.0f, m_mirrorSelf.attackCooldownTimer - dt);
    if (m_mirrorSelf.dashCooldownTimer > 0.0f) m_mirrorSelf.dashCooldownTimer = std::max(0.0f, m_mirrorSelf.dashCooldownTimer - dt);
    if (m_mirrorSelf.attackTimer > 0.0f) m_mirrorSelf.attackTimer = std::max(0.0f, m_mirrorSelf.attackTimer - dt);
    if (m_mirrorSelf.dosulCastTimer > 0.0f) m_mirrorSelf.dosulCastTimer = std::max(0.0f, m_mirrorSelf.dosulCastTimer - dt);
    if (m_mirrorSelf.dosulHaloTimer > 0.0f) m_mirrorSelf.dosulHaloTimer = std::max(0.0f, m_mirrorSelf.dosulHaloTimer - dt);
    for (float& cd : m_mirrorSelf.skillCooldowns) {
        if (cd > 0.0f) cd = std::max(0.0f, cd - dt);
    }
    m_mirrorSelf.status.Update(dt);

    m_mirrorSelf.mp = std::min(static_cast<float>(m_mirrorSelf.maxMp), m_mirrorSelf.mp + m_player.mpRegenPerSec * dt);
    m_mirrorSelf.energy = std::min(static_cast<float>(m_mirrorSelf.maxEnergy), m_mirrorSelf.energy + m_player.energyRegenPerSec * dt);

    if (VecLen(m_mirrorSelf.knockbackVel) > 4.0f) {
        MoveEntityWithCollision(m_mirrorSelf.pos, m_mirrorSelf.radius,
                                Vector2{m_mirrorSelf.knockbackVel.x * dt, m_mirrorSelf.knockbackVel.y * dt});
        m_mirrorSelf.knockbackVel.x *= std::exp(-10.0f * dt);
        m_mirrorSelf.knockbackVel.y *= std::exp(-10.0f * dt);
    }
    if (m_mirrorSelf.status.IsStunned()) return;

    if (m_mirrorSelf.dashTimer > 0.0f) {
        m_mirrorSelf.dashTimer = std::max(0.0f, m_mirrorSelf.dashTimer - dt);
        MoveEntityWithCollision(m_mirrorSelf.pos, m_mirrorSelf.radius,
                                Vector2{m_mirrorSelf.dashDir.x * pSpec.dashSpeed * dt,
                                        m_mirrorSelf.dashDir.y * pSpec.dashSpeed * dt});
        m_mirrorSelf.animState = AnimState::Roll;
    } else if (m_mirrorExternalStepped) {
        // External RL step loop invokes ExecuteMirrorAtomicAction directly; keep locomotion smooth between sub-steps
        if (m_mirrorSelf.lastAction == MirrorSelfActionId::ChaseMelee ||
            m_mirrorSelf.lastAction == MirrorSelfActionId::IdleStrafe ||
            m_mirrorSelf.lastAction == MirrorSelfActionId::RetreatKite) {
            ExecuteMirrorAtomicAction(m_mirrorSelf.lastAction, dt);
        }
    } else {
        m_mirrorSelf.decisionTimer -= dt;
        if (m_mirrorSelf.decisionTimer <= 0.0f) {
            m_mirrorSelf.decisionTimer = m_mirrorSelf.modelProfile.decisionInterval;
            MirrorSelfActionId act = StepMirrorPolicyDecision();
            if (!ExecuteMirrorAtomicAction(act, dt)) {
                ExecuteMirrorAtomicAction(MirrorSelfActionId::ChaseMelee, dt);
            }
        } else if (m_mirrorSelf.lastAction == MirrorSelfActionId::ChaseMelee ||
                   m_mirrorSelf.lastAction == MirrorSelfActionId::IdleStrafe ||
                   m_mirrorSelf.lastAction == MirrorSelfActionId::RetreatKite) {
            ExecuteMirrorAtomicAction(m_mirrorSelf.lastAction, dt);
        }
    }

    float fps = (m_mirrorSelf.animState == AnimState::Walk) ? pSpec.anim.walkFps : pSpec.anim.idleFps;
    m_mirrorSelf.animTimer += dt * fps;
    if (m_mirrorSelf.animTimer >= 1.0f) {
        m_mirrorSelf.animTimer -= 1.0f;
        m_mirrorSelf.animFrame = (m_mirrorSelf.animFrame + 1) % std::max(1, pSpec.anim.framesPerRow);
    }
}

void EntityManager::RenderMirrorSelf() const {
    if (!m_mirrorSelf.active || !m_mirrorSelf.alive) return;
    const auto& data = GameManager::Get().Data();
    const auto& spec = data.GetPlayerSpec();
    const auto& res = GameManager::Get().Resources();

    DrawCircleGradient(static_cast<int>(m_mirrorSelf.pos.x), static_cast<int>(m_mirrorSelf.pos.y - 4.0f), 26.0f,
                       Color{95, 165, 255, 95}, Color{70, 95, 210, 0});
    DrawEllipse(static_cast<int>(m_mirrorSelf.pos.x), static_cast<int>(m_mirrorSelf.pos.y + 8.0f), 11.0f, 5.0f, Color{18, 28, 60, 130});

    if (m_mirrorSelf.dosulHaloTimer > 0.0f && !m_mirrorSelf.dosulHaloGlyph.empty()) {
        Vector2 center{m_mirrorSelf.pos.x, m_mirrorSelf.pos.y - 27.0f};
        DrawCircleV(center, 22.0f, Color{20, 26, 48, 165});
        DrawRing(center, 21.0f, 24.0f, 0.0f, 360.0f, 32, m_mirrorSelf.dosulHaloColor);
        res.DrawDosulGlyphCentered(m_mirrorSelf.dosulHaloGlyph, center, 22.0f,
                                   m_mirrorSelf.dosulGlyphColor, Color{16, 12, 24, 240}, Color{110, 190, 255, 80});
    }

    int artId = spec.anim.idleArtId;
    if (m_mirrorSelf.animState == AnimState::Roll) artId = spec.anim.rollArtId;
    else if (m_mirrorSelf.animState == AnimState::DosulCast) artId = spec.anim.dosulArtId;
    else if (m_mirrorSelf.animState == AnimState::Walk) artId = spec.anim.walkArtId;
    else if (m_mirrorSelf.animState == AnimState::Attack) artId = spec.anim.attackArtId;

    const Texture2D& tex = res.GetTexture(artId);
    float fw = static_cast<float>(spec.anim.frameWidth);
    float fh = static_cast<float>(spec.anim.frameHeight);
    float rw = (spec.anim.renderWidth > 1.0f) ? spec.anim.renderWidth : fw;
    float rh = (spec.anim.renderHeight > 1.0f) ? spec.anim.renderHeight : fh;
    int row = static_cast<int>(m_mirrorSelf.dir);
    Rectangle src{m_mirrorSelf.animFrame * fw, row * fh, fw, fh};
    Rectangle dst{m_mirrorSelf.pos.x - rw * 0.5f, m_mirrorSelf.pos.y - rh * 0.65f, rw, rh};

    Color tint = (m_mirrorSelf.hitFlashTimer > 0.0f) ? Color{255, 130, 140, 255} : Color{168, 212, 255, 232};
    DrawTexturePro(tex, src, dst, Vector2{0, 0}, 0.0f, tint);

    float nw = res.MeasureTextKR(m_mirrorSelf.displayName, 10.0f);
    res.DrawTextKR(m_mirrorSelf.displayName, m_mirrorSelf.pos.x - nw * 0.5f, m_mirrorSelf.pos.y - 38.0f, 10.0f, Color{170, 225, 255, 255});
    float barW = 36.0f;
    float ratio = std::clamp(static_cast<float>(m_mirrorSelf.hp) / static_cast<float>(std::max(1, m_mirrorSelf.maxHp)), 0.0f, 1.0f);
    DrawRectangle(static_cast<int>(m_mirrorSelf.pos.x - barW * 0.5f), static_cast<int>(m_mirrorSelf.pos.y - 26.0f), static_cast<int>(barW), 4, Color{20, 22, 34, 220});
    DrawRectangle(static_cast<int>(m_mirrorSelf.pos.x - barW * 0.5f), static_cast<int>(m_mirrorSelf.pos.y - 26.0f), static_cast<int>(barW * ratio), 4, Color{110, 195, 255, 255});
    if (m_mirrorSelf.status.IsStunned()) {
        res.DrawTextKR(data.GetText("combat.stun_float"), m_mirrorSelf.pos.x - 14.0f, m_mirrorSelf.pos.y - 50.0f, 10.0f, YELLOW);
    }
}

void EntityManager::RenderPlayerCastingFx(bool foregroundPass) const {
    const auto& skills = GameManager::Get().Skills();
    if (!skills.IsCasting()) return;
    const auto& cast = skills.GetActiveCast();
    const SkillSpec* spec = GameManager::Get().Data().GetSkillSpec(cast.skillId);
    if (!spec) return;

    float prog = skills.GetCastProgress();
    float timeSec = static_cast<float>(GetTime());
    Color fx = spec->castFxColor;
    auto withA = [](Color c, float alpha01) -> Color {
        int a = static_cast<int>(std::round(static_cast<float>(c.a) * std::clamp(alpha01, 0.0f, 1.0f)));
        c.a = static_cast<unsigned char>(std::clamp(a, 0, 255));
        return c;
    };

    Vector2 feet{m_player.pos.x, m_player.pos.y + 6.0f};
    Vector2 core{m_player.pos.x, m_player.pos.y - 4.0f};
    float pulse = 0.5f + 0.5f * std::sin(timeSec * 6.0f);

    if (!foregroundPass) {
        // Background pass: Ground glowing lotus/meridian ring + expanding aura under seated/casting character
        float outerRx = 22.0f + 5.0f * prog + 2.0f * pulse;
        float outerRy = outerRx * 0.48f;
        Color gradInner = withA(fx, 0.36f + 0.24f * prog);
        Color gradOuter{fx.r, fx.g, fx.b, 0};
        DrawCircleGradient(static_cast<int>(core.x), static_cast<int>(core.y), 24.0f + 10.0f * prog + 3.0f * pulse, gradInner, gradOuter);

        DrawEllipse(static_cast<int>(feet.x), static_cast<int>(feet.y), outerRx, outerRy, withA(fx, 0.16f + 0.14f * prog));
        DrawEllipseLines(static_cast<int>(feet.x), static_cast<int>(feet.y), outerRx, outerRy, withA(fx, 0.85f));
        DrawEllipseLines(static_cast<int>(feet.x), static_cast<int>(feet.y), outerRx * 0.68f, outerRy * 0.68f, withA(Color{252, 240, 190, 255}, 0.65f + 0.25f * pulse));

        // 8 rotating meridian petals / rune spokes on the ground ring
        int petals = (spec->castFxStyle == "charge_aura") ? 6 : 8;
        float rot = timeSec * (spec->castFxStyle == "dosul_circle" ? 1.4f : 1.0f);
        for (int i = 0; i < petals; ++i) {
            float ang = rot + static_cast<float>(i) * (2.0f * PI / static_cast<float>(petals));
            Vector2 p0{feet.x + std::cos(ang) * (outerRx * 0.55f), feet.y + std::sin(ang) * (outerRy * 0.55f)};
            Vector2 p1{feet.x + std::cos(ang) * (outerRx * 1.08f), feet.y + std::sin(ang) * (outerRy * 1.08f)};
            DrawLineEx(p0, p1, 1.3f, withA(fx, 0.70f));
            DrawCircleV(p1, 1.8f, withA(Color{255, 248, 220, 255}, 0.78f));
        }

        // Expanding rhythmic qi wave ring
        float wavePhase = std::fmod(timeSec * 1.35f, 1.0f);
        float wRx = 10.0f + wavePhase * 28.0f;
        DrawEllipseLines(static_cast<int>(feet.x), static_cast<int>(feet.y), wRx, wRx * 0.48f, withA(fx, (1.0f - wavePhase) * 0.75f));

        // Sacred Taoist Thunder Rite background ritual visuals: Jonsang dantian sun + 3-stage talisman + rotating ring chant
        const DosulChantSpec* chant = spec->castChantId.empty()
                                          ? nullptr
                                          : GameManager::Get().Data().GetDosulChant(spec->castChantId);
        if (chant || spec->castTalismanArtId > 0) {
            const auto& res = GameManager::Get().Resources();

            // 1) Jonsang (존상): Crimson dantian sun + faint golden Noegong/Jeonmo twin halo arcs behind shoulders
            float jonsangVis = std::clamp(1.15f - prog * 0.55f, 0.25f, 1.0f);
            DrawCircleGradient(static_cast<int>(m_player.pos.x), static_cast<int>(m_player.pos.y + 1.0f),
                               12.0f + 6.0f * prog,
                               withA(Color{255, 92, 52, 215}, jonsangVis * 0.72f),
                               Color{255, 196, 86, 0});
            if (prog >= 0.22f) {
                float deityA = std::min(1.0f, (prog - 0.22f) / 0.25f) * (0.65f + 0.25f * pulse);
                DrawRing(Vector2{m_player.pos.x, m_player.pos.y - 16.0f}, 23.0f, 25.5f, 200.0f, 340.0f, 24,
                         withA(Color{245, 210, 108, 220}, deityA));
                DrawRing(Vector2{m_player.pos.x, m_player.pos.y - 16.0f}, 27.5f, 29.0f, 215.0f, 325.0f, 20,
                         withA(Color{150, 232, 255, 200}, deityA * 0.85f));
            }

            // 2) 3-Stage Vertical Thunder Talisman (부두 -> 부신 -> 부각 -> 파열)
            Vector2 talCenter{m_player.pos.x, m_player.pos.y - 36.0f - 4.0f * std::sin(timeSec * 4.5f)};
            int talFrame = (prog < 0.28f) ? 0 : (prog < 0.65f ? 1 : (prog < 0.90f ? 2 : 3));
            if (spec->castTalismanArtId > 0 && res.HasTexture(spec->castTalismanArtId)) {
                const Texture2D& tTex = res.GetTexture(spec->castTalismanArtId);
                float tfw = static_cast<float>(tTex.width) / 4.0f;
                float tfh = static_cast<float>(tTex.height);
                Rectangle tSrc{talFrame * tfw, 0.0f, tfw, tfh};
                Rectangle tDst{talCenter.x - 16.0f, talCenter.y - 30.0f, 32.0f, 60.0f};
                DrawTexturePro(tTex, tSrc, tDst, Vector2{0.0f, 0.0f}, 0.0f, Color{255, 255, 255, 235});
            } else {
                // High-craft procedural yellow hanji talisman revealing Budu -> Busin -> Bugak top-to-bottom
                Rectangle tr{talCenter.x - 10.0f, talCenter.y - 23.0f, 20.0f, 46.0f};
                DrawRectangleRounded(tr, 0.12f, 4, Color{242, 206, 104, 218});
                DrawRectangleRoundedLinesEx(tr, 0.12f, 4, 1.2f, Color{192, 52, 38, 230});
                // Stage 1: Budu (부두 - 삼구 ✓✓✓)
                for (int h = 0; h < 3; ++h) {
                    float hx = tr.x + 4.5f + h * 5.2f;
                    DrawLineEx(Vector2{hx - 1.8f, tr.y + 5.0f}, Vector2{hx, tr.y + 8.5f}, 1.4f, Color{208, 38, 30, 245});
                    DrawLineEx(Vector2{hx, tr.y + 8.5f}, Vector2{hx + 2.2f, tr.y + 3.5f}, 1.4f, Color{208, 38, 30, 245});
                }
                // Stage 2: Busin (부신 - 운전 & 북두칠성 7점)
                if (talFrame >= 1) {
                    for (int s = 0; s < 5; ++s) {
                        float sy = tr.y + 13.0f + s * 4.2f;
                        float sxOff = (s % 2 == 0) ? -4.5f : 4.5f;
                        DrawLineEx(Vector2{talCenter.x - sxOff, sy}, Vector2{talCenter.x + sxOff, sy + 2.0f},
                                   1.5f, Color{216, 44, 34, 240});
                    }
                    static constexpr Vector2 kDipper[7] = {
                        {-3.5f, -5.0f}, {-1.0f, -3.5f}, {1.5f, -2.0f}, {3.5f, 0.5f},
                        {1.5f, 3.5f}, {-2.0f, 4.0f}, {-3.0f, 1.5f}
                    };
                    for (int d = 0; d < 7; ++d) {
                        DrawCircleV(Vector2{talCenter.x + kDipper[d].x, talCenter.y + kDipper[d].y}, 1.15f,
                                    Color{255, 245, 165, 245});
                    }
                }
                // Stage 3: Bugak (부각 - 뇌국 나선 + 봉인)
                if (talFrame >= 2) {
                    DrawRing(Vector2{talCenter.x, tr.y + tr.height - 9.0f}, 3.0f, 5.2f, 0.0f, 320.0f, 14,
                             Color{208, 36, 32, 245});
                    DrawCircleV(Vector2{talCenter.x, tr.y + tr.height - 9.0f}, 1.8f, Color{255, 224, 110, 250});
                }
                // Stage 4: Pre-discharge cyan-gold lightning crackle
                if (talFrame >= 3) {
                    DrawRectangleRoundedLinesEx(Rectangle{tr.x - 2.0f, tr.y - 2.0f, tr.width + 4.0f, tr.height + 4.0f},
                                                0.16f, 4, 1.8f, Color{150, 240, 255, 245});
                }
            }

            // 3) Rotating Ring Hanja Chant (九天應元雷聲普化天尊) from separated data/dosul_chants.json
            if (chant && !chant->ringHanja.empty()) {
                std::vector<std::string> chars;
                const std::string& s = chant->ringHanja;
                for (size_t i = 0; i < s.size();) {
                    unsigned char c = static_cast<unsigned char>(s[i]);
                    size_t len = (c < 0x80) ? 1 : ((c & 0xE0) == 0xC0 ? 2 : ((c & 0xF0) == 0xE0 ? 3 : 4));
                    if (i + len > s.size()) len = s.size() - i;
                    std::string chStr = s.substr(i, len);
                    if (chStr != " ") chars.push_back(std::move(chStr));
                    i += len;
                }
                if (!chars.empty()) {
                    const float ringRx = 35.0f + 4.0f * prog;
                    const float ringRy = ringRx * 0.56f;
                    const float baseRot = -PI * 0.5f + timeSec * 0.85f;
                    const int litCount = std::clamp(static_cast<int>(std::ceil((prog / 0.65f) * static_cast<float>(chars.size()))),
                                                    1, static_cast<int>(chars.size()));
                    for (int i = 0; i < litCount; ++i) {
                        float ang = baseRot + static_cast<float>(i) * (2.0f * PI / static_cast<float>(chars.size()));
                        Vector2 cp{feet.x + std::cos(ang) * ringRx, feet.y - 4.0f + std::sin(ang) * ringRy};
                        res.DrawDosulGlyphCentered(chars[static_cast<size_t>(i)], cp, 11.5f,
                                                   Color{252, 232, 148, 240}, Color{24, 18, 12, 210},
                                                   Color{120, 224, 255, 165});
                    }
                }
            }
        }
    } else {
        // Foreground pass: 8 inward-spiraling spirit qi orbs flowing into dantian + rising lotus wisps
        for (int k = 0; k < 8; ++k) {
            float phase = std::fmod(timeSec * 1.25f + static_cast<float>(k) * 0.125f, 1.0f);
            float inv = 1.0f - phase; // 1 at outer rim -> 0 at dantian core
            float ang = timeSec * 2.2f + static_cast<float>(k) * (2.0f * PI / 8.0f) + phase * 1.6f;
            float rad = 6.0f + inv * 34.0f;
            Vector2 orb{
                core.x + std::cos(ang) * rad,
                core.y + std::sin(ang) * (rad * 0.52f) + (inv * 8.0f) - phase * 6.0f
            };
            float orbAlpha = std::sin(phase * PI) * (0.65f + 0.35f * prog);
            Color orbCol = (k % 2 == 0) ? fx : Color{250, 242, 200, 255};
            DrawCircleV(orb, 2.8f + 1.4f * (1.0f - inv), withA(orbCol, orbAlpha * 0.40f));
            DrawCircleV(orb, 1.4f + 0.7f * (1.0f - inv), withA(Color{255, 255, 255, 255}, orbAlpha * 0.92f));
        }

        // Vertical flanking Hanja Command Chants (五方萬雷使者 / 急急如律令 + 敕 seal) over forward target zone
        const DosulChantSpec* chant = spec->castChantId.empty()
                                          ? nullptr
                                          : GameManager::Get().Data().GetDosulChant(spec->castChantId);
        if (chant && prog >= 0.38f) {
            const auto& res = GameManager::Get().Resources();
            float aimDist = 96.0f;
            float aimRad = 72.0f;
            for (const auto& ef : spec->effects) {
                if (ef.type == "thunder_rite_strike" || ef.type == "spawn_zone") {
                    if (ef.distance > 1.0f) aimDist = ef.distance;
                    if (ef.radius > 10.0f) aimRad = ef.radius;
                    break;
                }
            }
            Vector2 aimPos{
                m_player.pos.x + m_player.facingVec.x * aimDist,
                m_player.pos.y + m_player.facingVec.y * aimDist
            };
            float vProg = std::clamp((prog - 0.38f) / 0.55f, 0.0f, 1.0f);
            DrawEllipseLines(static_cast<int>(aimPos.x), static_cast<int>(aimPos.y),
                             aimRad * (0.65f + 0.35f * vProg), aimRad * 0.52f * (0.65f + 0.35f * vProg),
                             withA(Color{242, 212, 110, 220}, vProg));

            auto drawVerticalColumn = [&](const std::string& text, float colX, float startY) {
                if (text.empty()) return;
                std::vector<std::string> cols;
                for (size_t i = 0; i < text.size();) {
                    unsigned char c = static_cast<unsigned char>(text[i]);
                    size_t len = (c < 0x80) ? 1 : ((c & 0xE0) == 0xC0 ? 2 : ((c & 0xF0) == 0xE0 ? 3 : 4));
                    if (i + len > text.size()) len = text.size() - i;
                    std::string chStr = text.substr(i, len);
                    if (chStr != " ") cols.push_back(std::move(chStr));
                    i += len;
                }
                int shown = std::clamp(static_cast<int>(std::ceil(vProg * static_cast<float>(cols.size()))),
                                       0, static_cast<int>(cols.size()));
                for (int i = 0; i < shown; ++i) {
                    res.DrawDosulGlyphCentered(cols[static_cast<size_t>(i)],
                                               Vector2{colX, startY + static_cast<float>(i) * 13.5f},
                                               13.0f, Color{250, 246, 226, 245}, Color{24, 18, 12, 220},
                                               Color{130, 232, 255, 190});
                }
            };
            drawVerticalColumn(chant->verticalLeftHanja, aimPos.x - 42.0f, aimPos.y - 44.0f);
            drawVerticalColumn(chant->verticalRightHanja, aimPos.x + 42.0f, aimPos.y - 40.0f);
            if (!chant->sealHanja.empty() && prog >= 0.84f) {
                Vector2 sealPos{aimPos.x + 42.0f, aimPos.y + 34.0f};
                DrawRectangleRounded(Rectangle{sealPos.x - 9.0f, sealPos.y - 9.0f, 18.0f, 18.0f},
                                     0.18f, 4, Color{186, 36, 30, 235});
                DrawRectangleRoundedLinesEx(Rectangle{sealPos.x - 9.0f, sealPos.y - 9.0f, 18.0f, 18.0f},
                                            0.18f, 4, 1.2f, Color{252, 222, 130, 245});
                res.DrawDosulGlyphCentered(chant->sealHanja, sealPos, 13.0f,
                                           Color{255, 246, 220, 255}, Color{80, 12, 10, 220},
                                           Color{255, 120, 90, 180});
            }
        }
    }
}

void EntityManager::RenderPlayerCastBar() const {
    const auto& skills = GameManager::Get().Skills();
    if (!skills.IsCasting()) return;
    const auto& cast = skills.GetActiveCast();
    const auto& data = GameManager::Get().Data();
    const auto& res = GameManager::Get().Resources();
    const SkillSpec* spec = data.GetSkillSpec(cast.skillId);
    if (!spec) return;

    const auto& pSpec = data.GetPlayerSpec();
    float rh = (pSpec.anim.renderHeight > 1.0f) ? pSpec.anim.renderHeight : static_cast<float>(pSpec.anim.frameHeight);
    float prog = skills.GetCastProgress();
    float rem = std::max(0.0f, cast.duration - cast.elapsed);

    char secBuf[16];
    std::snprintf(secBuf, sizeof(secBuf), "%.1f", rem);
    std::string label = data.FormatText("skill.casting_bar_fmt", {spec->name, std::string(secBuf)});

    float barW = 74.0f;
    float barH = 7.0f;
    float bx = m_player.pos.x - barW * 0.5f;
    float by = m_player.pos.y - rh * 0.65f - 14.0f;

    // Label above bar
    float tw = res.MeasureTextKR(label, 9.5f);
    Rectangle lblBg{m_player.pos.x - tw * 0.5f - 4.0f, by - 13.0f, tw + 8.0f, 11.5f};
    DrawRectangleRounded(lblBg, 0.3f, 4, Color{20, 18, 24, 205});
    res.DrawTextKR(label, m_player.pos.x - tw * 0.5f, by - 12.0f, 9.5f, Color{245, 242, 224, 255});

    // Bar track + animated fill
    Rectangle track{bx, by, barW, barH};
    DrawRectangleRounded(track, 0.35f, 4, Color{24, 20, 18, 225});
    if (prog > 0.01f) {
        Rectangle fill{bx + 1.0f, by + 1.0f, std::max(2.0f, (barW - 2.0f) * prog), barH - 2.0f};
        DrawRectangleRounded(fill, 0.35f, 4, spec->castFxColor);
    }
    DrawRectangleRoundedLinesEx(track, 0.35f, 4, 0.9f, Color{236, 204, 128, 235});
}

void EntityManager::RenderPlayerDosulHalo() const {
    if (m_player.dosulHaloTimer <= 0.0f) return;
    const auto& res = GameManager::Get().Resources();

    float total = std::max(0.15f, m_player.dosulHaloDurationTotal);
    float t = std::clamp(1.0f - (m_player.dosulHaloTimer / total), 0.0f, 1.0f);

    // Pop-in scale (ease-out overshoot) + subtle breathing pulse
    float scale = 1.0f;
    if (t < 0.16f) {
        float u = t / 0.16f;
        float ease = 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u);
        scale = 0.42f + 0.62f * ease;
    } else if (t < 0.28f) {
        float u = (t - 0.16f) / 0.12f;
        scale = 1.04f - 0.04f * u;
    } else {
        scale = 1.0f + 0.025f * std::sin((t - 0.28f) * 15.0f);
    }

    // Smooth fade-in and fade-out envelope
    float alpha = 1.0f;
    if (t < 0.10f) {
        alpha = t / 0.10f;
    } else if (t > 0.70f) {
        alpha = std::clamp((1.0f - t) / 0.30f, 0.0f, 1.0f);
    }
    if (alpha <= 0.01f) return;

    auto scaleAlpha = [&](Color c, float mult) -> Color {
        int a = static_cast<int>(std::round(static_cast<float>(c.a) * alpha * mult));
        c.a = static_cast<unsigned char>(std::clamp(a, 0, 255));
        return c;
    };

    // Center behind swordsman's crown & upper shoulders (광배 halo framing so glyph rises clearly above gat hat)
    Vector2 center{m_player.pos.x, m_player.pos.y - 27.0f};
    float R = 27.0f * scale;
    float rotDeg = t * 52.0f;
    float rotRad = rotDeg * (PI / 180.0f);

    Color haloCol = m_player.dosulHaloColor;
    Color glyphCol = m_player.dosulGlyphColor;

    // 1. Soft outer spiritual aura
    DrawCircleGradient(static_cast<int>(center.x), static_cast<int>(center.y), R * 1.28f,
                       scaleAlpha(glyphCol, 0.24f), Color{glyphCol.r, glyphCol.g, glyphCol.b, 0});

    // 2. Sumi-e dark ink translucent disk + warm inner glow
    DrawCircleV(center, R * 0.96f, scaleAlpha(Color{16, 14, 22, 168}, 1.0f));
    DrawCircleGradient(static_cast<int>(center.x), static_cast<int>(center.y), R * 0.76f,
                       scaleAlpha(glyphCol, 0.28f), Color{glyphCol.r, glyphCol.g, glyphCol.b, 0});

    // 3. Outer dark ink rim & gold-leaf filigree concentric rings
    DrawRing(center, R * 0.94f, R * 1.03f, 0.0f, 360.0f, 40, scaleAlpha(Color{16, 14, 20, 235}, 1.0f));
    DrawRing(center, R * 0.88f, R * 0.95f, 0.0f, 360.0f, 40, scaleAlpha(haloCol, 0.96f));
    DrawRing(center, R * 0.64f, R * 0.69f, 0.0f, 360.0f, 36, scaleAlpha(haloCol, 0.90f));
    DrawRing(center, R * 0.60f, R * 0.63f, 0.0f, 360.0f, 32, scaleAlpha(Color{24, 18, 26, 200}, 1.0f));

    // 4. Rotating 8 Bagua Trigrams (팔괘: ☰☱☲☳☴☵☶☷) between inner and outer rings
    static constexpr int kTrigrams[8][3] = {
        {1, 1, 1}, {1, 1, 0}, {1, 0, 1}, {1, 0, 0},
        {0, 1, 1}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}
    };
    Color trigCol = scaleAlpha(haloCol, 0.92f);
    float barHalfLen = R * 0.145f;
    float barGap = R * 0.032f;
    float barThick = std::max(1.1f, R * 0.045f);
    for (int i = 0; i < 8; ++i) {
        float ang = rotRad + static_cast<float>(i) * (PI * 0.25f);
        float ca = std::cos(ang);
        float sa = std::sin(ang);
        float tx = -sa;
        float ty = ca;
        for (int b = 0; b < 3; ++b) {
            float br = R * (0.725f + static_cast<float>(b) * 0.056f);
            float bx = center.x + ca * br;
            float by = center.y + sa * br;
            if (kTrigrams[i][b] == 1) {
                DrawLineEx(Vector2{bx - tx * barHalfLen, by - ty * barHalfLen},
                           Vector2{bx + tx * barHalfLen, by + ty * barHalfLen}, barThick, trigCol);
            } else {
                DrawLineEx(Vector2{bx - tx * barHalfLen, by - ty * barHalfLen},
                           Vector2{bx - tx * barGap, by - ty * barGap}, barThick, trigCol);
                DrawLineEx(Vector2{bx + tx * barGap, by + ty * barGap},
                           Vector2{bx + tx * barHalfLen, by + ty * barHalfLen}, barThick, trigCol);
            }
        }
    }

    // 5. Four rotating cardinal seal diamonds on the outer ring
    for (int k = 0; k < 4; ++k) {
        float ang = -rotRad * 0.7f + (static_cast<float>(k) * 0.5f + 0.25f) * PI;
        Vector2 dp{center.x + std::cos(ang) * (R * 0.93f), center.y + std::sin(ang) * (R * 0.93f)};
        DrawPoly(dp, 4, R * 0.105f, ang * (180.0f / PI), scaleAlpha(haloCol, 0.95f));
        DrawPoly(dp, 4, R * 0.062f, ang * (180.0f / PI), scaleAlpha(glyphCol, 0.95f));
    }

    // 6. Gentle rising spiritual sparks / embers
    for (int s = 0; s < 6; ++s) {
        float phase = std::fmod(t * 1.4f + static_cast<float>(s) * 0.167f, 1.0f);
        float sAng = static_cast<float>(s) * 1.0472f + rotRad * 0.5f;
        float sx = center.x + std::cos(sAng) * (R * (0.85f + 0.22f * phase));
        float sy = center.y + std::sin(sAng) * (R * 0.85f) - phase * (R * 0.55f);
        float sa = (1.0f - phase) * alpha;
        Color spCol = (s % 2 == 0) ? glyphCol : haloCol;
        spCol.a = static_cast<unsigned char>(std::clamp(static_cast<int>(sa * 210.0f), 0, 255));
        DrawCircleV(Vector2{sx, sy}, std::max(0.9f, (1.0f - phase * 0.5f) * 1.9f * scale), spCol);
    }

    // 7. Dynamic JSON-specified Hanja / Hangul glyph rendered centered inside the halo
    if (!m_player.dosulHaloGlyph.empty()) {
        int cpCount = 0;
        const char* p = m_player.dosulHaloGlyph.c_str();
        const char* end = p + m_player.dosulHaloGlyph.size();
        while (p < end) {
            int bytes = 0;
            GetCodepointNext(p, &bytes);
            if (bytes <= 0) break;
            ++cpCount;
            p += bytes;
        }
        float glyphSize = 27.0f * scale;
        if (cpCount == 2) glyphSize = 18.0f * scale;
        else if (cpCount >= 3) glyphSize = std::max(11.0f, 30.0f / static_cast<float>(cpCount)) * scale;

        Color fill = scaleAlpha(glyphCol, 1.0f);
        Color outline = scaleAlpha(Color{16, 10, 14, 245}, 1.0f);
        Color glow = scaleAlpha(glyphCol, 0.42f);
        res.DrawDosulGlyphCentered(m_player.dosulHaloGlyph, Vector2{center.x, center.y - 1.0f},
                                   glyphSize, fill, outline, glow);
    }
}

void EntityManager::RenderPlayerDosulGlyphOverlay() const {
    if (m_player.dosulHaloTimer <= 0.0f || m_player.dosulHaloGlyph.empty()) return;
    const auto& res = GameManager::Get().Resources();

    float total = std::max(0.15f, m_player.dosulHaloDurationTotal);
    float t = std::clamp(1.0f - (m_player.dosulHaloTimer / total), 0.0f, 1.0f);

    float scale = 1.0f;
    if (t < 0.16f) {
        float u = t / 0.16f;
        float ease = 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u);
        scale = 0.42f + 0.62f * ease;
    } else if (t < 0.28f) {
        float u = (t - 0.16f) / 0.12f;
        scale = 1.04f - 0.04f * u;
    } else {
        scale = 1.0f + 0.025f * std::sin((t - 0.28f) * 15.0f);
    }

    float alpha = 1.0f;
    if (t < 0.10f) alpha = t / 0.10f;
    else if (t > 0.70f) alpha = std::clamp((1.0f - t) / 0.30f, 0.0f, 1.0f);
    if (alpha <= 0.01f) return;

    int cpCount = 0;
    const char* p = m_player.dosulHaloGlyph.c_str();
    const char* end = p + m_player.dosulHaloGlyph.size();
    while (p < end) {
        int bytes = 0;
        GetCodepointNext(p, &bytes);
        if (bytes <= 0) break;
        ++cpCount;
        p += bytes;
    }
    float glyphSize = 27.0f * scale;
    if (cpCount == 2) glyphSize = 18.0f * scale;
    else if (cpCount >= 3) glyphSize = std::max(11.0f, 30.0f / static_cast<float>(cpCount)) * scale;

    Vector2 center{m_player.pos.x, m_player.pos.y - 28.0f};
    Color glyphCol = m_player.dosulGlyphColor;
    Color fill{
        static_cast<unsigned char>(std::min(255, static_cast<int>(glyphCol.r) + 35)),
        static_cast<unsigned char>(std::min(255, static_cast<int>(glyphCol.g) + 35)),
        static_cast<unsigned char>(std::min(255, static_cast<int>(glyphCol.b) + 25)),
        static_cast<unsigned char>(std::clamp(static_cast<int>(alpha * 82.0f), 0, 255))
    };
    Color glow{
        glyphCol.r, glyphCol.g, glyphCol.b,
        static_cast<unsigned char>(std::clamp(static_cast<int>(alpha * 38.0f), 0, 255))
    };
    res.DrawDosulGlyphCentered(m_player.dosulHaloGlyph, center, glyphSize, fill, Color{0, 0, 0, 0}, glow);
}

int EntityManager::ResolvePlayerMeditateArtId() const {
    const auto& data = GameManager::Get().Data();
    const auto& res = GameManager::Get().Resources();
    const auto& skills = GameManager::Get().Skills();
    const auto& anim = data.GetPlayerSpec().anim;
    const auto& cfg = data.GetSkillConfig();

    std::string activeSkillId = "inner_breath_meditation";
    const SkillSpec* cSpec = nullptr;
    if (skills.IsCasting() && !skills.GetActiveCast().skillId.empty()) {
        activeSkillId = skills.GetActiveCast().skillId;
        cSpec = data.GetSkillSpec(activeSkillId);
    }

    // 1. Geukseong (극성, tier >= 13) -> C variant (Art ID 110)
    SkillMasteryState st = skills.GetSkillMastery(activeSkillId);
    if (st.tier >= cfg.geukseongTier && anim.meditateGeukseongArtId > 0 && res.HasTexture(anim.meditateGeukseongArtId)) {
        return anim.meditateGeukseongArtId;
    }

    // 2. Breakthrough Ready (각 성취 단계 돌파 가능 상태: 숙련도 10할) -> B variant (Art ID 109)
    if (skills.IsBreakthroughReady(activeSkillId) && anim.meditateBreakthroughArtId > 0 && res.HasTexture(anim.meditateBreakthroughArtId)) {
        return anim.meditateBreakthroughArtId;
    }

    // 3. Skill explicit override or Default Meditate (기본 모션) -> A variant (Art ID 108)
    if (cSpec && cSpec->castAnimArtId > 0 && res.HasTexture(cSpec->castAnimArtId)) {
        return cSpec->castAnimArtId;
    }
    if (anim.meditateArtId > 0 && res.HasTexture(anim.meditateArtId)) {
        return anim.meditateArtId;
    }
    return anim.dosulArtId;
}

void EntityManager::RenderPlayer() const {
    const auto& data = GameManager::Get().Data();
    const auto& spec = data.GetPlayerSpec();
    const auto& res = GameManager::Get().Resources();
    const auto& eco = GameManager::Get().Economy();

    if (m_player.disguise.active) {
        const auto& d = m_player.disguise;
        float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(GetTime()) * 4.5f);

        // Ground shadow & subtle jade transformation aura
        DrawEllipse(static_cast<int>(m_player.pos.x), static_cast<int>(m_player.pos.y + 6.0f),
                    std::max(10.0f, d.renderW * 0.34f), std::max(4.5f, d.renderW * 0.14f), Color{0, 0, 0, 115});
        DrawCircleGradient(static_cast<int>(m_player.pos.x), static_cast<int>(m_player.pos.y + 2.0f),
                           std::max(18.0f, d.renderW * 0.45f) + pulse * 3.0f,
                           Color{110, 240, 200, static_cast<unsigned char>(42 + static_cast<int>(pulse * 22.0f))},
                           Color{110, 240, 200, 0});

        if (m_player.dosulHaloTimer > 0.0f) {
            RenderPlayerDosulHalo();
        }

        const Texture2D& dTex = res.GetTexture(d.artId);
        int fCount = std::max(1, d.frames);
        int fi = std::clamp(d.animFrame, 0, fCount - 1);
        float fw = static_cast<float>(std::max(1, d.frameW));
        float fh = static_cast<float>(std::max(1, d.frameH));
        bool flipX = (d.facingLeft && d.sourceKind == "monster");
        Rectangle dSrc{fi * fw, 0.0f, flipX ? -fw : fw, fh};
        Rectangle dDst{
            m_player.pos.x - d.renderW * 0.5f,
            m_player.pos.y - d.renderH * d.pivotYRatio,
            d.renderW,
            d.renderH
        };
        Color dTint = (m_player.hitFlashTimer > 0.0f) ? Color{255, 110, 110, 255} : Color{238, 255, 248, 245};
        DrawTexturePro(dTex, dSrc, dDst, Vector2{0, 0}, 0.0f, dTint);

        if (m_player.dosulHaloTimer > 0.0f) {
            RenderPlayerDosulGlyphOverlay();
        }

        int secLeft = std::max(1, static_cast<int>(std::ceil(d.timer)));
        std::string tag = data.FormatText("world.disguise_tag_fmt", {d.targetName, std::to_string(secLeft)});
        float tw = res.MeasureTextKR(tag, 10.0f);
        float ty = dDst.y - 16.0f;
        DrawRectangleRounded(Rectangle{m_player.pos.x - tw * 0.5f - 5.0f, ty - 2.0f, tw + 10.0f, 14.5f},
                             0.35f, 4, Color{10, 24, 22, 210});
        DrawRectangleRoundedLinesEx(Rectangle{m_player.pos.x - tw * 0.5f - 5.0f, ty - 2.0f, tw + 10.0f, 14.5f},
                                    0.35f, 4, 1.0f, Color{110, 235, 195, 200});
        res.DrawTextKR(tag, m_player.pos.x - tw * 0.5f, ty, 10.0f, Color{140, 250, 215, 255});
        return;
    }

    const ItemSpec* eqWeapon = eco.GetEquippedWeaponId().empty() ? nullptr : data.GetItemSpec(eco.GetEquippedWeaponId());
    const ItemSpec* eqArmor  = eco.GetEquippedArmorId().empty()  ? nullptr : data.GetItemSpec(eco.GetEquippedArmorId());
    const ItemVisualSpec* armorVis  = eqArmor  ? &eqArmor->visual  : nullptr;
    const ItemVisualSpec* weaponVis = eqWeapon ? &eqWeapon->visual : nullptr;

    const auto& skills = GameManager::Get().Skills();
    int artId = spec.anim.idleArtId;
    if (m_player.animState == AnimState::Meditate) {
        artId = ResolvePlayerMeditateArtId();
    } else if (m_player.animState == AnimState::ThunderRite) {
        artId = res.HasTexture(spec.anim.thunderRiteArtId) ? spec.anim.thunderRiteArtId : spec.anim.dosulArtId;
    } else if (m_player.animState == AnimState::Roll) artId = spec.anim.rollArtId;
    else if (m_player.animState == AnimState::DosulCast) artId = spec.anim.dosulArtId;
    else if (m_player.animState == AnimState::Walk) artId = spec.anim.walkArtId;
    else if (m_player.animState == AnimState::Attack) {
        if (m_player.attackComboStep == 1 && spec.anim.attackKiArtId > 0) {
            artId = spec.anim.attackKiArtId;
        } else if (m_player.attackComboStep == 2 && spec.anim.attackDrawArtId > 0) {
            artId = spec.anim.attackDrawArtId;
        } else {
            artId = spec.anim.attackArtId;
        }
    }

    const Texture2D& tex = res.GetTexture(artId);
    float fw = static_cast<float>(spec.anim.frameWidth);
    float fh = static_cast<float>(spec.anim.frameHeight);
    float rw = (spec.anim.renderWidth > 1.0f) ? spec.anim.renderWidth : fw;
    float rh = (spec.anim.renderHeight > 1.0f) ? spec.anim.renderHeight : fh;

    // Row = Direction8 (0..7), Col = animFrame (0..3)
    int row = static_cast<int>(m_player.dir);
    Rectangle src{m_player.animFrame * fw, row * fh, fw, fh};
    Rectangle dst{m_player.pos.x - rw * 0.5f, m_player.pos.y - rh * 0.65f, rw, rh};

    // Ground shadow & status auras (Armor Aura / Shield / Buff)
    DrawEllipse(static_cast<int>(m_player.pos.x), static_cast<int>(m_player.pos.y + 8.0f), 11.0f, 5.0f, Color{0, 0, 0, 110});

    if (armorVis && armorVis->hasAura) {
        float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(GetTime()) * 3.4f);
        Color inner = armorVis->auraColor;
        inner.a = static_cast<unsigned char>(std::clamp(static_cast<int>(inner.a * (0.65f + 0.35f * pulse)), 0, 255));
        Color outer{inner.r, inner.g, inner.b, 0};
        DrawCircleGradient(static_cast<int>(m_player.pos.x), static_cast<int>(m_player.pos.y + 2.0f),
                           18.0f + pulse * 4.0f, inner, outer);
    }

    // Background casting / meditation FX (ground meridian ring & rising qi aura)
    if (skills.IsCasting()) {
        RenderPlayerCastingFx(false);
    }

    // Dynamic behind-character circular Dosul halo FX with JSON-specified Hanja/Hangul glyph
    if (m_player.dosulHaloTimer > 0.0f) {
        RenderPlayerDosulHalo();
    }

    // 2D Hand-Socket Weapon Attachment helper (8-dir anchor, Z-order behind/front, attack sweep & glow)
    struct WeaponSocketPose {
        float dx = 0.0f;
        float dy = 0.0f;
        float angleDeg = 0.0f;
        bool drawBehind = false;
    };
    auto computeWeaponSocket = [&]() -> WeaponSocketPose {
        // 1. Prefer human-authored per-sheet 8-dir x 4-frame hand socket from data/weapon_sockets.json
        WeaponSocketFrame jsonSock;
        int sockFw = 96;
        int sockFh = 96;
        if (data.GetWeaponSocket(artId, m_player.dir, m_player.animFrame, jsonSock, &sockFw, &sockFh)) {
            float worldX = dst.x + (jsonSock.x / static_cast<float>(sockFw)) * rw;
            float worldY = dst.y + (jsonSock.y / static_cast<float>(sockFh)) * rh;
            return WeaponSocketPose{
                worldX - m_player.pos.x,
                worldY - m_player.pos.y,
                jsonSock.angleDeg,
                jsonSock.drawBehind
            };
        }

        // 2. Fallback procedural socket pose if sheet has no custom entry
        // Matches Direction8 rows: 0:S, 1:SW, 2:W, 3:NW, 4:N, 5:NE, 6:E, 7:SE
        static constexpr WeaponSocketPose kCarry[8] = {
            {-8.0f,  1.0f,  125.0f, false}, // 0 Down (S)
            {-9.0f,  0.0f,  155.0f, false}, // 1 DownLeft (SW)
            {-8.0f, -1.0f,  205.0f, false}, // 2 Left (W)
            { 6.0f, -4.0f, -110.0f, true},  // 3 UpLeft (NW)
            { 8.0f, -4.0f,  -75.0f, true},  // 4 Up (N)
            { 8.0f, -3.0f,  -40.0f, true},  // 5 UpRight (NE)
            { 8.0f,  0.0f,   18.0f, false}, // 6 Right (E)
            { 6.0f,  2.0f,   58.0f, false}, // 7 DownRight (SE)
        };
        int dIdx = std::clamp(row, 0, 7);
        WeaponSocketPose pose = kCarry[dIdx];

        if (m_player.animState == AnimState::Walk) {
            static constexpr float kBobY[4] = {0.0f, -1.5f, 0.0f, -1.5f};
            static constexpr float kSwing[4] = {0.0f, 6.0f, 0.0f, -6.0f};
            int fi = std::clamp(m_player.animFrame, 0, 3);
            pose.dy += kBobY[fi];
            pose.angleDeg += kSwing[fi];
        } else if (m_player.animState == AnimState::Idle) {
            pose.dy += (m_player.animFrame == 1 || m_player.animFrame == 2) ? -0.8f : 0.0f;
        } else if (m_player.animState == AnimState::Attack) {
            // Sweeping slash arc aligned with 4-frame attack animation
            static constexpr float kAttackSweep[4] = {-68.0f, -18.0f, 44.0f, 76.0f};
            int fi = std::clamp(m_player.animFrame, 0, 3);
            float facingDeg = std::atan2(m_player.facingVec.y, m_player.facingVec.x) * (180.0f / PI);
            pose.angleDeg = facingDeg + kAttackSweep[fi];
            float rad = pose.angleDeg * (PI / 180.0f);
            pose.dx = std::cos(rad) * 8.5f;
            pose.dy = -2.0f + std::sin(rad) * 7.5f;
            pose.drawBehind = (m_player.facingVec.y < -0.55f && fi == 0);
        }
        return pose;
    };

    bool showSocketWeapon = (eqWeapon != nullptr && weaponVis != nullptr &&
                             weaponVis->weaponArtId > 0 &&
                             m_player.animState != AnimState::Roll &&
                             m_player.animState != AnimState::DosulCast &&
                             m_player.animState != AnimState::Meditate &&
                             m_player.animState != AnimState::ThunderRite);
    WeaponSocketPose weaponPose = showSocketWeapon ? computeWeaponSocket() : WeaponSocketPose{};

    auto drawSocketWeapon = [&](Color bodyTint) {
        if (!showSocketWeapon) return;
        const Texture2D& wTex = res.GetTexture(weaponVis->weaponArtId);
        float wScale = weaponVis->weaponScale;
        float wDstW = static_cast<float>(wTex.width) * wScale;
        float wDstH = static_cast<float>(wTex.height) * wScale;
        Vector2 pivot{wDstW * 0.24f, wDstH * 0.76f}; // Hilt origin (weapon sprites point -45 deg top-right)
        Rectangle wSrc{0.0f, 0.0f, static_cast<float>(wTex.width), static_cast<float>(wTex.height)};
        Rectangle wDst{m_player.pos.x + weaponPose.dx, m_player.pos.y + weaponPose.dy, wDstW, wDstH};
        float rotDeg = weaponPose.angleDeg + 45.0f;

        if (weaponVis->hasWeaponGlow) {
            float gScale = 1.16f;
            Rectangle gDst{wDst.x, wDst.y, wDstW * gScale, wDstH * gScale};
            Vector2 gPivot{gDst.width * 0.24f, gDst.height * 0.76f};
            Color gCol = weaponVis->weaponGlowColor;
            gCol.a = static_cast<unsigned char>((static_cast<int>(gCol.a) * static_cast<int>(bodyTint.a)) / 255);
            DrawTexturePro(wTex, wSrc, gDst, gPivot, rotDeg, gCol);
        }
        DrawTexturePro(wTex, wSrc, wDst, pivot, rotDeg, bodyTint);
    };

    // Roll ground dust trail vs Gyeonggong wind-glide afterimages
    if (m_player.dashTimer > 0.0f) {
        if (m_player.dashIsRoll) {
            Vector2 dust1{m_player.pos.x - m_player.dashDir.x * 10.0f, m_player.pos.y + 7.0f - m_player.dashDir.y * 6.0f};
            Vector2 dust2{m_player.pos.x - m_player.dashDir.x * 18.0f, m_player.pos.y + 8.0f - m_player.dashDir.y * 11.0f};
            DrawCircleV(dust1, 4.5f, Color{214, 198, 170, 150});
            DrawCircleV(dust2, 3.0f, Color{234, 222, 198, 105});
        } else {
            bool shAfter = res.BeginPlayerPaletteShader(armorVis, weaponVis);
            for (int ghost = 2; ghost >= 1; --ghost) {
                float off = static_cast<float>(ghost) * 11.0f;
                Rectangle gDst{dst.x - m_player.dashDir.x * off, dst.y - m_player.dashDir.y * off, dst.width, dst.height};
                unsigned char ga = (ghost == 1) ? 130 : 75;
                DrawTexturePro(tex, src, gDst, Vector2{0, 0}, 0.0f, Color{135, 240, 225, ga});
            }
            if (shAfter) res.EndPlayerPaletteShader();
        }
    }

    if (m_player.status.buffTimer > 0.0f) {
        DrawCircleLines(static_cast<int>(m_player.pos.x), static_cast<int>(m_player.pos.y - 2.0f), 19.0f, Color{255, 210, 70, 190});
    }
    if (m_player.status.shieldHp > 0) {
        DrawCircle(static_cast<int>(m_player.pos.x), static_cast<int>(m_player.pos.y - 4.0f), 17.0f, Color{80, 200, 255, 55});
        DrawCircleLines(static_cast<int>(m_player.pos.x), static_cast<int>(m_player.pos.y - 4.0f), 17.0f, Color{120, 235, 255, 220});
    }

    Color tint = WHITE;
    if (m_player.hitFlashTimer > 0.0f) tint = RED;
    else if (m_player.dashTimer > 0.0f && !m_player.dashIsRoll) tint = Color{165, 248, 235, 225};
    else if (m_player.dashTimer > 0.0f && m_player.dashIsRoll) tint = Color{248, 242, 230, 245};
    else if (m_player.invulnTimer > 0.0f && static_cast<int>(m_player.invulnTimer * 18.0f) % 2 == 0) {
        tint = Color{255, 255, 255, 140};
    }

    // Z-Order pass 1: weapon behind body when facing north/away
    if (showSocketWeapon && weaponPose.drawBehind) {
        drawSocketWeapon(tint);
    }

    // Body pass with Armor Palette Swap + Built-in Attack Slash Recolor shader
    bool shaderActive = res.BeginPlayerPaletteShader(armorVis, weaponVis);
    DrawTexturePro(tex, src, dst, Vector2{0, 0}, 0.0f, tint);
    if (shaderActive) {
        res.EndPlayerPaletteShader();
    }

    // Z-Order pass 2: weapon in front of body when facing south/side
    if (showSocketWeapon && !weaponPose.drawBehind) {
        drawSocketWeapon(tint);
    }

    // Subtle pass-2 ethereal rim glow so any lower glyph strokes behind the hat brim remain legible
    if (m_player.dosulHaloTimer > 0.0f && !m_player.dosulHaloGlyph.empty()) {
        RenderPlayerDosulGlyphOverlay();
    }

    // Geukseong Thunder Rite crackling electric barrier shield aura (Art ID 609 if promoted, plus live electric arcs)
    if (m_player.status.electricShieldTimer > 0.0f && m_player.status.shieldHp > 0) {
        float tNow = static_cast<float>(GetTime());
        Vector2 sc{m_player.pos.x, m_player.pos.y - 6.0f};
        if (m_player.status.electricShieldArtId > 0 && res.HasTexture(m_player.status.electricShieldArtId)) {
            const Texture2D& sTex = res.GetTexture(m_player.status.electricShieldArtId);
            int sFrame = static_cast<int>(tNow * 8.0f) % 4;
            float sfw = static_cast<float>(sTex.width) / 4.0f;
            float sfh = static_cast<float>(sTex.height);
            Rectangle sSrc{sFrame * sfw, 0.0f, sfw, sfh};
            Rectangle sDst{sc.x - 28.0f, sc.y - 28.0f, 56.0f, 56.0f};
            DrawTexturePro(sTex, sSrc, sDst, Vector2{0.0f, 0.0f}, 0.0f, Color{255, 255, 255, 225});
        } else {
            float pulse = 0.5f + 0.5f * std::sin(tNow * 9.0f);
            DrawCircleGradient(static_cast<int>(sc.x), static_cast<int>(sc.y), 25.0f + 2.5f * pulse,
                               Color{120, 232, 255, 42}, Color{245, 215, 110, 0});
            DrawRing(sc, 21.0f, 23.0f, 0.0f, 360.0f, 24, Color{242, 212, 108, 185});
            DrawRing(sc, 19.0f, 20.5f, 0.0f, 360.0f, 24, Color{135, 236, 255, 215});
        }
        // Always layer 3 live crackling cyan-white electric filaments orbiting the shield
        for (int a = 0; a < 3; ++a) {
            float ang0 = tNow * 3.8f + static_cast<float>(a) * (2.0f * PI / 3.0f);
            float ang1 = ang0 + 0.65f;
            Vector2 p0{sc.x + std::cos(ang0) * 22.0f, sc.y + std::sin(ang0) * 19.0f};
            Vector2 pm{sc.x + std::cos((ang0 + ang1) * 0.5f) * (25.5f + 2.0f * std::sin(tNow * 24.0f + a)),
                       sc.y + std::sin((ang0 + ang1) * 0.5f) * 22.0f};
            Vector2 p1{sc.x + std::cos(ang1) * 22.0f, sc.y + std::sin(ang1) * 19.0f};
            DrawLineEx(p0, pm, 1.8f, Color{140, 242, 255, 235});
            DrawLineEx(pm, p1, 1.5f, Color{255, 248, 200, 235});
        }
    }

    // Foreground casting particles + overhead casting progress bar
    if (skills.IsCasting()) {
        RenderPlayerCastingFx(true);
        RenderPlayerCastBar();
    }

    // Show herb gather prompt when standing on/near an available herb patch with active gather quest
    if (GameManager::Get().Quests().HasActiveGatherObjective("herb") && !FindNearestInteractableNpc(54.0f)) {
        int htx = 0, hty = 0;
        if (GameManager::Get().Map().FindNearestSpecialTile(m_player.pos, "herb", 1.35f, htx, hty)) {
            int key = hty * 1000 + htx;
            if (m_gatherCooldowns.find(key) == m_gatherCooldowns.end()) {
                const std::string& hint = GameManager::Get().Data().GetText("world.hint_gather_herb");
                float hw = res.MeasureTextKR(hint, 10.0f);
                DrawRectangleRounded(Rectangle{m_player.pos.x - hw * 0.5f - 4.0f, m_player.pos.y - 42.0f, hw + 8.0f, 14.0f},
                                     0.3f, 4, Color{12, 24, 16, 210});
                res.DrawTextKR(hint, m_player.pos.x - hw * 0.5f, m_player.pos.y - 40.0f, 10.0f, LIME);
            }
        }
    }
}

void EntityManager::RenderNpc(const NpcEntity& npc) const {
    const auto& data = GameManager::Get().Data();
    const auto& res = GameManager::Get().Resources();
    const auto& quests = GameManager::Get().Quests();
    const NpcSpec* spec = data.GetNpcSpec(npc.specId);
    if (!spec) return;

    const Texture2D& tex = res.GetTexture(spec->artId);
    float fs = static_cast<float>(spec->frameSize);
    float rs = (spec->renderSize > 1.0f) ? spec->renderSize : fs;
    Rectangle src{npc.animFrame * fs, 0.0f, fs, fs};
    Rectangle dst{npc.pos.x - rs * 0.5f, npc.pos.y - rs * 0.65f, rs, rs};

    DrawEllipse(static_cast<int>(npc.pos.x), static_cast<int>(npc.pos.y + 8.0f), 11.0f, 5.0f, Color{0, 0, 0, 110});
    DrawTexturePro(tex, src, dst, Vector2{0, 0}, 0.0f, WHITE);

    // Nameplate
    float nameW = res.MeasureTextKR(spec->name, 10.0f);
    res.DrawTextKR(spec->name, npc.pos.x - nameW * 0.5f, npc.pos.y - 34.0f, 10.0f, Color{255, 240, 180, 255});

    // Quest badge above ANY NPC who has turn-in, available offer, or active talk objective
    if (quests.NpcHasReadyTurnIn(spec->id)) {
        res.DrawTextKR(data.GetText("world.marker_quest_ready"), npc.pos.x - 4.0f, npc.pos.y - 50.0f, 16.0f, GOLD);
    } else if (quests.NpcHasAvailableOffer(spec->id)) {
        res.DrawTextKR(data.GetText("world.marker_quest_offer"), npc.pos.x - 3.0f, npc.pos.y - 50.0f, 16.0f, YELLOW);
    } else if (quests.NpcIsActiveTalkTarget(spec->id)) {
        res.DrawTextKR(data.GetText("world.marker_quest_talk"), npc.pos.x - 6.0f, npc.pos.y - 50.0f, 14.0f, SKYBLUE);
    }

    // Proximity interact hint
    float dx = npc.pos.x - m_player.pos.x;
    float dy = npc.pos.y - m_player.pos.y;
    if (dx * dx + dy * dy <= 54.0f * 54.0f) {
        std::string hintKey = "npc.hint_talk";
        if (spec->role == "shop") hintKey = "npc.hint_shop";
        else if (spec->role == "healer") hintKey = "npc.hint_heal";
        else if (spec->role == "blacksmith") hintKey = "npc.hint_blacksmith";
        else if (spec->role == "innkeeper") hintKey = "npc.hint_innkeeper";
        else if (spec->role == "dosa") hintKey = "npc.hint_dosa";
        const std::string& hint = data.GetText(hintKey);
        float hw = res.MeasureTextKR(hint, 10.0f);
        DrawRectangleRounded(Rectangle{npc.pos.x - hw * 0.5f - 4, npc.pos.y + 12, hw + 8, 14}, 0.3f, 4, Color{10, 12, 20, 200});
        res.DrawTextKR(hint, npc.pos.x - hw * 0.5f, npc.pos.y + 14.0f, 10.0f, SKYBLUE);
    }
}

void EntityManager::RenderMonster(const MonsterEntity& m) const {
    if (!m.alive) return;
    const auto& data = GameManager::Get().Data();
    const auto& res = GameManager::Get().Resources();
    const MonsterSpec* spec = data.GetMonsterSpec(m.specId);
    if (!spec) return;

    const Texture2D& tex = res.GetTexture(spec->artId);
    float fs = static_cast<float>(spec->frameSize);
    float rs = (spec->renderSize > 1.0f) ? spec->renderSize : fs;
    Rectangle src{m.animFrame * fs, 0.0f, m.facingLeft ? -fs : fs, fs};
    Rectangle dst{m.pos.x - rs * 0.5f, m.pos.y - rs * 0.62f, rs, rs};

    DrawEllipse(static_cast<int>(m.pos.x), static_cast<int>(m.pos.y + 8.0f), 11.0f, 5.0f, Color{0, 0, 0, 110});
    Color tint = (m.hitFlashTimer > 0.0f) ? Color{255, 110, 110, 255} : WHITE;
    DrawTexturePro(tex, src, dst, Vector2{0, 0}, 0.0f, tint);

    // Overhead mini HP bar (hidden for peaceful non-aggressive monsters at full HP to distinguish non-hostile state)
    if (m.IsAggressive() || m.hp < m.maxHp) {
        float barW = 28.0f;
        float barH = 4.0f;
        float ratio = std::clamp(static_cast<float>(m.hp) / static_cast<float>(m.maxHp), 0.0f, 1.0f);
        DrawRectangle(static_cast<int>(m.pos.x - barW * 0.5f), static_cast<int>(m.pos.y - 26.0f), static_cast<int>(barW), static_cast<int>(barH), Color{20, 20, 25, 220});
        DrawRectangle(static_cast<int>(m.pos.x - barW * 0.5f), static_cast<int>(m.pos.y - 26.0f), static_cast<int>(barW * ratio), static_cast<int>(barH), Color{220, 55, 55, 255});
    }

    if (m.status.IsStunned()) {
        DrawCircleLines(static_cast<int>(m.pos.x), static_cast<int>(m.pos.y - 32.0f), 6.0f, YELLOW);
        res.DrawTextKR(data.GetText("combat.stun_float"), m.pos.x - 14.0f, m.pos.y - 44.0f, 10.0f, YELLOW);
    }
}

void EntityManager::RenderBoss() const {
    if (!m_boss.active || !m_boss.alive) return;
    const auto& data = GameManager::Get().Data();
    const auto& res = GameManager::Get().Resources();
    const BossSpec* spec = data.GetBossSpec(m_boss.specId);
    if (!spec) return;

    // Charge telegraph line
    if (m_boss.chargeTelegraphTimer > 0.0f) {
        Vector2 endPos{m_boss.pos.x + m_boss.chargeDir.x * 160.0f, m_boss.pos.y + m_boss.chargeDir.y * 160.0f};
        DrawLineEx(m_boss.pos, endPos, 18.0f, Color{255, 60, 30, 95});
    }

    // Fiery enrage aura
    if (m_boss.enraged) {
        DrawCircleGradient(static_cast<int>(m_boss.pos.x), static_cast<int>(m_boss.pos.y), 44.0f,
                           Color{255, 70, 20, 110}, Color{255, 30, 0, 0});
    }

    const Texture2D& tex = res.GetTexture(spec->artId);
    float fs = static_cast<float>(spec->frameSize);
    float rs = (spec->renderSize > 1.0f) ? spec->renderSize : fs;
    int row = m_boss.enraged ? 1 : 0;
    Rectangle src{m_boss.animFrame * fs, row * fs, fs, fs};
    Rectangle dst{m_boss.pos.x - rs * 0.5f, m_boss.pos.y - rs * 0.6f, rs, rs};

    DrawEllipse(static_cast<int>(m_boss.pos.x), static_cast<int>(m_boss.pos.y + 20.0f), 26.0f, 10.0f, Color{0, 0, 0, 140});
    Color tint = (m_boss.hitFlashTimer > 0.0f) ? Color{255, 120, 120, 255} : WHITE;
    DrawTexturePro(tex, src, dst, Vector2{0, 0}, 0.0f, tint);

    if (m_boss.status.IsStunned()) {
        DrawCircleLines(static_cast<int>(m_boss.pos.x), static_cast<int>(m_boss.pos.y - 44.0f), 10.0f, YELLOW);
        res.DrawTextKR(data.GetText("combat.stun_float"), m_boss.pos.x - 18.0f, m_boss.pos.y - 60.0f, 13.0f, YELLOW);
    }
}

void EntityManager::RenderGuardVisionAndRelays() const {
    const auto& data = GameManager::Get().Data();
    for (const auto& m : m_monsters) {
        if (!m.alive || !m.IsAggressive()) continue;
        const MonsterSpec* spec = data.GetMonsterSpec(m.specId);
        if (!spec || (spec->aiRole != "guard" && spec->aiRole != "captain")) continue;

        float baseDeg = std::atan2(m.facingDir.y, m.facingDir.x) * (180.0f / PI);
        float half = spec->visionAngleDeg * 0.5f;
        Color coneCol = (m.alertState == GuardAlertState::Patrol)
            ? Color{250, 210, 75, 48}
            : Color{240, 58, 48, 76};
        DrawCircleSector(m.pos, spec->visionRange, baseDeg - half, baseDeg + half, 18, coneCol);
        DrawCircleSectorLines(m.pos, spec->visionRange, baseDeg - half, baseDeg + half, 18,
                              Color{coneCol.r, coneCol.g, coneCol.b, 145});
    }
    for (const auto& rp : m_relayPulses) {
        unsigned char a = static_cast<unsigned char>(std::clamp(static_cast<int>(rp.timer * 190.0f), 0, 255));
        DrawLineEx(rp.from, rp.to, 3.0f, Color{255, 72, 48, a});
        DrawCircleV(rp.to, 8.0f, Color{255, 195, 65, static_cast<unsigned char>(a / 2)});
    }
}

void EntityManager::RenderMapObject(const MapInteractableSpec& obj) const {
    const auto& mapMgr = GameManager::Get().Map();
    const auto& data = GameManager::Get().Data();
    const auto& res = GameManager::Get().Resources();

    Vector2 pos = mapMgr.TileToWorldCenter(obj.tileX, obj.tileY);
    bool isProp = (obj.kind == "prop");
    bool lit = !isProp && (m_activatedObjects.count(obj.id) > 0);
    Color col = lit ? Color{110, 245, 150, 235} : obj.accentColor;
    float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(GetTime()) * 4.0f);

    float topY = pos.y - 22.0f;
    if (obj.artId > 0) {
        int useArt = (lit && obj.litArtId > 0) ? obj.litArtId : obj.artId;
        const Texture2D& tex = res.GetTexture(useArt);
        int fCount = std::max(1, obj.frames);
        int fi = (fCount > 1) ? (static_cast<int>(GetTime() * 5.0) % fCount) : 0;
        float fw = static_cast<float>(tex.width) / static_cast<float>(fCount);
        float fh = static_cast<float>(tex.height);
        Rectangle src{fi * fw, 0.0f, fw, fh};
        Rectangle dst{
            pos.x - obj.renderW * 0.5f,
            pos.y - obj.renderH * obj.pivotYRatio,
            obj.renderW,
            obj.renderH
        };
        topY = dst.y - 12.0f;

        // Ground base shadow scaled to object width
        DrawEllipse(static_cast<int>(pos.x), static_cast<int>(pos.y + 3.0f),
                    obj.renderW * 0.36f, std::max(5.0f, obj.renderW * 0.14f), Color{0, 0, 0, 115});

        // Interactive glow halo behind sprite (omitted for pure decorative props)
        if (!isProp) {
            float glowR = std::max(obj.renderW, obj.renderH) * 0.45f + pulse * 3.0f;
            DrawCircleGradient(static_cast<int>(pos.x), static_cast<int>(pos.y - obj.renderH * 0.25f), glowR,
                               Color{col.r, col.g, col.b, lit ? static_cast<unsigned char>(135) : static_cast<unsigned char>(62)},
                               Color{col.r, col.g, col.b, 0});
        }

        Color tint = (lit && obj.litArtId <= 0) ? Color{255, 250, 215, 255} : WHITE;
        DrawTexturePro(tex, src, dst, Vector2{0, 0}, 0.0f, tint);
    } else {
        // Legacy vector diamond fallback when art_id == 0
        DrawCircleGradient(static_cast<int>(pos.x), static_cast<int>(pos.y), 14.0f + pulse * 3.0f,
                           Color{col.r, col.g, col.b, lit ? static_cast<unsigned char>(130) : static_cast<unsigned char>(78)},
                           Color{col.r, col.g, col.b, 0});
        DrawPoly(pos, 4, lit ? 8.0f : 6.5f, 45.0f, col);
        DrawPolyLinesEx(pos, 4, lit ? 9.5f : 8.0f, 45.0f, 1.4f, Color{24, 18, 14, 220});
    }

    if (obj.showLabel && !obj.label.empty()) {
        float lw = res.MeasureTextKR(obj.label, 9.5f);
        res.DrawTextKR(obj.label, pos.x - lw * 0.5f, topY, 9.5f, isProp ? Color{238, 228, 206, 220} : col);
    }

    if (!isProp) {
        float dx = pos.x - m_player.pos.x;
        float dy = pos.y - m_player.pos.y;
        float reach = 56.0f + obj.collisionRadius;
        if (dx * dx + dy * dy <= reach * reach) {
            std::string hint = data.FormatText("world.interact_object_fmt", {obj.label});
            float hw = res.MeasureTextKR(hint, 9.5f);
            DrawRectangleRounded(Rectangle{pos.x - hw * 0.5f - 4.0f, pos.y + 10.0f, hw + 8.0f, 13.5f},
                                 0.3f, 4, Color{12, 16, 24, 215});
            res.DrawTextKR(hint, pos.x - hw * 0.5f, pos.y + 11.5f, 9.5f, GOLD);
        }
    }
}

void EntityManager::RenderMapInteractables() const {
    const auto& mapMgr = GameManager::Get().Map();
    const auto& data = GameManager::Get().Data();
    const MapSpec* ms = data.GetMapSpec(mapMgr.GetCurrentMapId());
    if (!ms || ms->interactables.empty()) return;

    // Ground-level pass: only draw flat/non-Y-sorted objects here; Y-sorted sprite objects draw in Render()
    for (const auto& obj : ms->interactables) {
        if (obj.ySort && obj.artId > 0) continue;
        RenderMapObject(obj);
    }
}

void EntityManager::RenderEscortAlly() const {
    if (!m_escort.active) return;
    const auto& data = GameManager::Get().Data();
    const auto& res = GameManager::Get().Resources();

    // Draw destination ring
    DrawCircleLines(static_cast<int>(m_escort.goalPos.x), static_cast<int>(m_escort.goalPos.y),
                    24.0f, m_escort.defendingPoint ? LIME : GOLD);
    // Draw escorted ally sprite (uses Merchant/NPC art 402)
    const Texture2D& tex = res.GetTexture(402);
    float fs = static_cast<float>(tex.height);
    Rectangle src{0.0f, 0.0f, fs, fs};
    Rectangle dst{m_escort.allyPos.x - 20.0f, m_escort.allyPos.y - 26.0f, 40.0f, 40.0f};
    DrawEllipse(static_cast<int>(m_escort.allyPos.x), static_cast<int>(m_escort.allyPos.y + 8.0f), 11.0f, 5.0f, Color{0, 0, 0, 110});
    DrawTexturePro(tex, src, dst, Vector2{0, 0}, 0.0f, WHITE);

    std::string tag = m_escort.defendingPoint
        ? data.FormatText("world.escort_defend_fmt", {std::to_string(static_cast<int>(std::ceil(m_escort.defendTimer)))})
        : data.GetText("world.escort_ally_label");
    float tw = res.MeasureTextKR(tag, 10.0f);
    res.DrawTextKR(tag, m_escort.allyPos.x - tw * 0.5f, m_escort.allyPos.y - 36.0f, 10.0f, LIME);
}

void EntityManager::Render() {
    // Ground-level overlays: Guard Vision Cones / Alert Relay pulses, Interactables, Escort Ally, Ground Loot
    RenderGuardVisionAndRelays();
    RenderMapInteractables();
    RenderEscortAlly();
    RenderLootDrops();

    // Camera Frustum Culling via SpatialGrid + Y-sorted draw list
    Rectangle vis = GameManager::Get().Map().GetVisibleWorldRect(64.0f);
    auto inRect = [&](Vector2 p) {
        return p.x >= vis.x && p.x <= vis.x + vis.width && p.y >= vis.y && p.y <= vis.y + vis.height;
    };

    struct DrawItem {
        float y;
        int kind; // 0=player, 1=npc, 2=monster, 3=boss, 4=map_object/prop
        size_t idx;
    };
    std::vector<DrawItem> list;
    list.reserve(40);
    list.push_back({m_player.pos.y, 0, 0});

    const auto& mapMgr = GameManager::Get().Map();
    const MapSpec* curMapSpec = GameManager::Get().Data().GetMapSpec(mapMgr.GetCurrentMapId());
    if (curMapSpec) {
        for (size_t i = 0; i < curMapSpec->interactables.size(); ++i) {
            const auto& obj = curMapSpec->interactables[i];
            if (!obj.ySort || obj.artId <= 0) continue;
            Vector2 p = mapMgr.TileToWorldCenter(obj.tileX, obj.tileY);
            if (inRect(p)) {
                list.push_back({p.y, 4, i});
            }
        }
    }

    m_npcGrid.QueryRect(vis, m_queryScratch);
    for (size_t idx : m_queryScratch) {
        if (idx < m_npcs.size() && inRect(m_npcs[idx].pos)) {
            list.push_back({m_npcs[idx].pos.y, 1, idx});
        }
    }

    m_monsterGrid.QueryRect(vis, m_queryScratch);
    for (size_t idx : m_queryScratch) {
        if (idx < m_monsters.size() && m_monsters[idx].alive && inRect(m_monsters[idx].pos)) {
            list.push_back({m_monsters[idx].pos.y, 2, idx});
        }
    }

    if (m_boss.active && m_boss.alive && inRect(m_boss.pos)) {
        list.push_back({m_boss.pos.y, 3, 0});
    }
    if (m_mirrorSelf.active && m_mirrorSelf.alive && inRect(m_mirrorSelf.pos)) {
        list.push_back({m_mirrorSelf.pos.y, 5, 0});
    }

    std::sort(list.begin(), list.end(), [](const DrawItem& a, const DrawItem& b) {
        return a.y < b.y;
    });

    m_lastRenderedEntityCount = static_cast<int>(list.size());
    for (const auto& item : list) {
        switch (item.kind) {
            case 0: RenderPlayer(); break;
            case 1: RenderNpc(m_npcs[item.idx]); break;
            case 2: RenderMonster(m_monsters[item.idx]); break;
            case 3: RenderBoss(); break;
            case 4:
                if (curMapSpec && item.idx < curMapSpec->interactables.size()) {
                    RenderMapObject(curMapSpec->interactables[item.idx]);
                }
                break;
            case 5: RenderMirrorSelf(); break;
        }
    }
    RenderLootPickupPrompt();
}

void EntityManager::SpawnLootDrop(const std::string& itemId, int count, Vector2 originPos, float pickupDelay) {
    if (itemId.empty() || count <= 0) return;
    const auto& data = GameManager::Get().Data();
    if (!data.GetItemSpec(itemId)) return;

    WorldLootDrop drop;
    drop.instanceId = m_nextLootInstanceId++;
    drop.itemId = itemId;
    drop.count = count;
    drop.pos = originPos;
    float angle = static_cast<float>(GetRandomValue(0, 359)) * (PI / 180.0f);
    float speed = static_cast<float>(GetRandomValue(52, 95));
    drop.vel = {std::cos(angle) * speed, std::sin(angle) * speed};
    drop.bobTimer = static_cast<float>(GetRandomValue(0, 100)) * 0.05f;
    drop.lifetime = 90.0f;
    drop.pickupDelay = std::max(0.0f, pickupDelay);
    m_lootDrops.push_back(std::move(drop));
}

void EntityManager::SpawnMonsterLootDrops(const MonsterSpec& spec, Vector2 originPos) {
    for (const auto& entry : spec.dropTable) {
        if (entry.itemId.empty() || entry.chance <= 0.0f) continue;
        float roll = static_cast<float>(GetRandomValue(0, 10000)) / 10000.0f;
        if (roll <= entry.chance) {
            int qty = (entry.maxCount > entry.minCount)
                ? GetRandomValue(entry.minCount, entry.maxCount)
                : entry.minCount;
            SpawnLootDrop(entry.itemId, std::max(1, qty), originPos);
        }
    }
}

void EntityManager::SpawnBossLootDrops(const BossSpec& spec, Vector2 originPos) {
    for (const auto& entry : spec.dropTable) {
        if (entry.itemId.empty() || entry.chance <= 0.0f) continue;
        float roll = static_cast<float>(GetRandomValue(0, 10000)) / 10000.0f;
        if (roll <= entry.chance) {
            int qty = (entry.maxCount > entry.minCount)
                ? GetRandomValue(entry.minCount, entry.maxCount)
                : entry.minCount;
            SpawnLootDrop(entry.itemId, std::max(1, qty), originPos);
        }
    }
}

bool EntityManager::CollectLootDropAt(size_t idx) {
    if (idx >= m_lootDrops.size()) return false;
    WorldLootDrop drop = m_lootDrops[idx];
    const auto& data = GameManager::Get().Data();
    const ItemSpec* item = data.GetItemSpec(drop.itemId);
    GameManager::Get().Economy().AddItem(drop.itemId, drop.count);

    std::string itemName = item ? item->name : drop.itemId;
    GameManager::Get().Combat().SpawnFloatingText(
        Vector2{drop.pos.x, drop.pos.y - 18.0f},
        data.FormatText("world.loot_float", {itemName, std::to_string(drop.count)}),
        GOLD, 12.0f);
    GameManager::Get().AddToast(
        data.FormatText("toast.loot_collected", {itemName, std::to_string(drop.count)}),
        GOLD, 2.0f);
    GameManager::Get().Audio().PlaySfx("sfx_loot_pickup");

    m_lootDrops.erase(m_lootDrops.begin() + static_cast<ptrdiff_t>(idx));
    return true;
}

bool EntityManager::TryPickupNearestLoot(float maxRadius) {
    if (m_lootDrops.empty()) return false;
    size_t bestIdx = m_lootDrops.size();
    float bestDist = maxRadius;
    for (size_t i = 0; i < m_lootDrops.size(); ++i) {
        float d = VecLen(Vector2{m_lootDrops[i].pos.x - m_player.pos.x,
                                 m_lootDrops[i].pos.y - m_player.pos.y});
        if (d <= bestDist) {
            bestDist = d;
            bestIdx = i;
        }
    }
    if (bestIdx < m_lootDrops.size()) {
        return CollectLootDropAt(bestIdx);
    }
    return false;
}

void EntityManager::UpdateLootDrops(float dt) {
    if (m_lootDrops.empty()) return;
    auto& input = GameManager::Get().Input();
    auto& ui = GameManager::Get().UI();
    const bool autoLoot = input.IsAutoLootEnabled();
    const bool uiBlocked = m_headlessPlayerControlled || ui.IsBlockingGameplayInput();

    constexpr float kMagnetRadius = 74.0f;
    constexpr float kAutoCollectRadius = 34.0f;
    constexpr float kManualCollectRadius = 66.0f;

    for (size_t i = 0; i < m_lootDrops.size();) {
        auto& d = m_lootDrops[i];
        d.bobTimer += dt;
        d.lifetime -= dt;
        if (d.pickupDelay > 0.0f) d.pickupDelay = std::max(0.0f, d.pickupDelay - dt);

        if (d.lifetime <= 0.0f) {
            m_lootDrops.erase(m_lootDrops.begin() + static_cast<ptrdiff_t>(i));
            continue;
        }

        // Initial pop-out slide with wall collision
        if (VecLen(d.vel) > 3.0f) {
            MoveEntityWithCollision(d.pos, 7.0f, Vector2{d.vel.x * dt, d.vel.y * dt});
            float damp = std::exp(-7.5f * dt);
            d.vel.x *= damp;
            d.vel.y *= damp;
        }

        // Auto-loot mode: gently magnet-pull nearby ground items and collect automatically on contact
        if (autoLoot && d.pickupDelay <= 0.0f && m_player.hp > 0) {
            Vector2 toP{m_player.pos.x - d.pos.x, m_player.pos.y - d.pos.y};
            float dist = VecLen(toP);
            if (dist <= kAutoCollectRadius) {
                CollectLootDropAt(i);
                continue;
            }
            if (dist <= kMagnetRadius && dist > 1.0f) {
                float pullSpeed = 165.0f + (1.0f - dist / kMagnetRadius) * 140.0f;
                d.pos.x += (toP.x / dist) * pullSpeed * dt;
                d.pos.y += (toP.y / dist) * pullSpeed * dt;
            }
        }
        ++i;
    }

    // Manual-loot mode: collect nearest ground item when pressing the configured LootPickup key
    if (!autoLoot && !uiBlocked && m_player.hp > 0 && input.IsActionPressed(InputAction::LootPickup)) {
        TryPickupNearestLoot(kManualCollectRadius);
    }
}

void EntityManager::RenderLootDrops() const {
    if (m_lootDrops.empty()) return;
    const auto& data = GameManager::Get().Data();
    const auto& res = GameManager::Get().Resources();
    Rectangle vis = GameManager::Get().Map().GetVisibleWorldRect(48.0f);

    for (const auto& d : m_lootDrops) {
        if (d.pos.x < vis.x || d.pos.x > vis.x + vis.width ||
            d.pos.y < vis.y || d.pos.y > vis.y + vis.height) {
            continue;
        }
        const ItemSpec* item = data.GetItemSpec(d.itemId);
        float bobY = std::sin(d.bobTimer * 4.5f) * 2.8f;
        float pulse = 0.5f + 0.5f * std::sin(d.bobTimer * 5.2f);

        Color auraCol = Color{245, 208, 92, static_cast<unsigned char>(55 + pulse * 55)};
        if (item && (item->type == ItemType::Weapon || item->type == ItemType::Armor)) {
            auraCol = Color{115, 210, 255, static_cast<unsigned char>(65 + pulse * 60)};
        } else if (item && item->type == ItemType::Quest) {
            auraCol = Color{255, 130, 235, static_cast<unsigned char>(70 + pulse * 60)};
        }

        // Ground shadow & glowing aura ring
        DrawEllipse(static_cast<int>(d.pos.x), static_cast<int>(d.pos.y + 8.0f), 10.0f, 4.5f, Color{0, 0, 0, 110});
        DrawCircleV(Vector2{d.pos.x, d.pos.y + bobY}, 12.5f + pulse * 2.0f, auraCol);

        const float sz = 22.0f;
        if (item && res.HasTexture(item->artId)) {
            const Texture2D& tex = res.GetTexture(item->artId);
            Rectangle src{0.0f, 0.0f, static_cast<float>(tex.width), static_cast<float>(tex.height)};
            Rectangle dst{d.pos.x - sz * 0.5f, d.pos.y - sz * 0.5f + bobY, sz, sz};
            DrawTexturePro(tex, src, dst, Vector2{0.0f, 0.0f}, 0.0f, WHITE);
        } else {
            DrawCircleV(Vector2{d.pos.x, d.pos.y + bobY}, 7.0f, GOLD);
            DrawCircleLines(static_cast<int>(d.pos.x), static_cast<int>(d.pos.y + bobY), 7.5f, WHITE);
        }

        if (d.count > 1) {
            std::string qtyStr = "x" + std::to_string(d.count);
            res.DrawTextKR(qtyStr, d.pos.x + 5.0f, d.pos.y + 2.0f + bobY, 9.5f, WHITE);
        }
    }
}

void EntityManager::RenderLootPickupPrompt() const {
    if (m_lootDrops.empty()) return;
    const auto& input = GameManager::Get().Input();
    if (input.IsAutoLootEnabled()) return; // Auto-loot collects automatically without needing a key prompt

    const auto& data = GameManager::Get().Data();
    const auto& res = GameManager::Get().Resources();

    size_t bestIdx = m_lootDrops.size();
    float bestDist = 70.0f;
    for (size_t i = 0; i < m_lootDrops.size(); ++i) {
        float dist = VecLen(Vector2{m_lootDrops[i].pos.x - m_player.pos.x,
                                    m_lootDrops[i].pos.y - m_player.pos.y});
        if (dist <= bestDist) {
            bestDist = dist;
            bestIdx = i;
        }
    }
    if (bestIdx >= m_lootDrops.size()) return;

    const auto& d = m_lootDrops[bestIdx];
    const ItemSpec* item = data.GetItemSpec(d.itemId);
    std::string keyName = InputManager::GetKeyDisplayName(input.GetPrimaryKey(InputAction::LootPickup));
    std::string itemName = item ? item->name : d.itemId;
    std::string prompt = (d.count > 1)
        ? data.FormatText("world.loot_pickup_prompt_qty", {keyName, itemName, std::to_string(d.count)})
        : data.FormatText("world.loot_pickup_prompt", {keyName, itemName});

    float tw = res.MeasureTextKR(prompt, 11.0f);
    Rectangle pill{d.pos.x - tw * 0.5f - 6.0f, d.pos.y - 29.0f, tw + 12.0f, 17.0f};
    DrawRectangleRounded(pill, 0.25f, 4, Color{18, 20, 30, 215});
    DrawRectangleRoundedLinesEx(pill, 0.25f, 4, 1.0f, GOLD);
    res.DrawTextKR(prompt, pill.x + 6.0f, pill.y + 3.0f, 11.0f, GOLD);
}

nlohmann::json EntityManager::SerializePlayer() const {
    nlohmann::json bonusObj = nlohmann::json::object();
    for (const auto& kv : m_player.permanentBonusStats) {
        bonusObj[kv.first] = kv.second;
    }
    return {
        {"name", m_player.name},
        {"x", m_player.pos.x},
        {"y", m_player.pos.y},
        {"dir", static_cast<int>(m_player.dir)},
        {"level", m_player.level},
        {"exp", m_player.exp},
        {"hp", m_player.hp},
        {"mp", m_player.mp},
        {"energy", m_player.energy},
        {"base_str", m_player.baseStr},
        {"base_agi", m_player.baseAgi},
        {"base_int", m_player.baseInt},
        {"base_luk", m_player.baseLuk},
        {"base_doryeok", m_player.baseDoryeok},
        {"karma_unlocked", m_player.karmaUnlocked},
        {"good_karma", m_player.goodKarma},
        {"evil_karma", m_player.evilKarma},
        {"stat_points", m_player.statPoints},
        {"permanent_bonus_stats", bonusObj}
    };
}

nlohmann::json EntityManager::SerializeWorld() const {
    nlohmann::json defeatedNamed = nlohmann::json::array();
    for (const auto& id : m_defeatedNamedMonsters) {
        defeatedNamed.push_back(id);
    }
    return {
        {"boss_defeated_once", m_boss.defeatedOnce},
        {"defeated_named_monsters", defeatedNamed}
    };
}

void EntityManager::DeserializeWorld(const nlohmann::json& j) {
    m_defeatedNamedMonsters.clear();
    if (!j.is_object()) return;
    m_boss.defeatedOnce = j.value("boss_defeated_once", false);
    if (j.contains("defeated_named_monsters") && j["defeated_named_monsters"].is_array()) {
        for (const auto& entry : j["defeated_named_monsters"]) {
            if (entry.is_string() && !entry.get<std::string>().empty()) {
                m_defeatedNamedMonsters.insert(entry.get<std::string>());
            }
        }
    }
}

void EntityManager::DeserializePlayer(const nlohmann::json& j) {
    if (!j.is_object()) return;
    const auto& spec = GameManager::Get().Data().GetPlayerSpec();

    SetPlayerName(j.value("name", spec.name));
    m_player.level = std::clamp(j.value("level", spec.startLevel), 1, spec.maxLevel);
    m_player.exp = std::max(0, j.value("exp", 0));
    m_player.baseStr = std::max(1, j.value("base_str", spec.baseStr));
    m_player.baseAgi = std::max(1, j.value("base_agi", spec.baseAgi));
    m_player.baseInt = std::max(1, j.value("base_int", spec.baseInt));
    m_player.baseLuk = std::max(1, j.value("base_luk", spec.baseLuk));
    m_player.baseDoryeok = std::max(0, j.value("base_doryeok", spec.baseDoryeok));
    m_player.karmaUnlocked = j.value("karma_unlocked", false);
    m_player.goodKarma = std::max(0, j.value("good_karma", 0));
    m_player.evilKarma = std::max(0, j.value("evil_karma", 0));
    m_player.statPoints = std::max(0, j.value("stat_points", spec.startStatPoints));
    m_player.permanentBonusStats.clear();
    if (j.contains("permanent_bonus_stats") && j["permanent_bonus_stats"].is_object()) {
        for (auto it = j["permanent_bonus_stats"].begin(); it != j["permanent_bonus_stats"].end(); ++it) {
            m_player.permanentBonusStats[it.key()] = it.value().get<float>();
        }
    }
    int dirInt = std::clamp(j.value("dir", 0), 0, 7);
    m_player.dir = static_cast<Direction8>(dirInt);
    m_player.facingVec = Direction8ToVector(m_player.dir);
    m_player.animState = AnimState::Idle;

    // Recalculate derived maxHp/maxMp/maxEnergy/atk/def from level + restored equipment
    RecalculatePlayerStats();
    int savedHp = j.value("hp", m_player.maxHp);
    m_player.hp = std::clamp(savedHp, 1, m_player.maxHp);
    float savedMp = j.value("mp", static_cast<float>(m_player.maxMp));
    m_player.mp = std::clamp(savedMp, 0.0f, static_cast<float>(m_player.maxMp));
    float savedEn = j.value("energy", static_cast<float>(m_player.maxEnergy));
    m_player.energy = std::clamp(savedEn, 0.0f, static_cast<float>(m_player.maxEnergy));
    m_player.status.Clear();

    // Restore exact position only if walkable on the loaded map (safe against map edits)
    if (j.contains("x") && j.contains("y")) {
        Vector2 savedPos{j["x"].get<float>(), j["y"].get<float>()};
        if (GameManager::Get().Map().IsCircleWalkable(savedPos, m_player.radius)) {
            m_player.pos = savedPos;
        }
    }
    m_player.warpCooldownTimer = 0.65f;
}

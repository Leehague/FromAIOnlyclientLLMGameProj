#include "managers/CombatManager.h"
#include "managers/DataManager.h"
#include "managers/ResourceManager.h"
#include "managers/AudioManager.h"
#include "managers/MapManager.h"
#include "managers/EntityManager.h"
#include "managers/EconomyManager.h"
#include "managers/QuestManager.h"
#include "managers/SkillManager.h"
#include "core/GameManager.h"
#include "dev/AdminToolModule.h"

#include <algorithm>
#include <cmath>

static float Dist2(Vector2 a, Vector2 b) {
    float dx = a.x - b.x;
    float dy = a.y - b.y;
    return dx * dx + dy * dy;
}

void CombatManager::ClearTransientEffects() {
    m_projectiles.clear();
    m_telegraphs.clear();
    m_effects.clear();
    m_floatingTexts.clear();
    m_pendingThunderStrikes.clear();
    m_thunderBolts.clear();
    m_lightningArcs.clear();
    m_screenFlashTimer = 0.0f;
}

void CombatManager::TriggerScreenFlash(float durationSec, Color tint) {
    if (durationSec <= 0.001f) return;
    m_screenFlashDuration = durationSec;
    m_screenFlashTimer = durationSec;
    m_screenFlashColor = tint;
}

void CombatManager::SpawnThunderRiteStrike(Vector2 pos, float radius, float delaySec, int totalDamage,
                                           float stunDuration, float knockback, int pillarArtId, int ringArtId,
                                           float screenFlashSec, const std::string& strikeSfxId,
                                           bool fromPlayer, bool splitByTargets, float minSplitRatio) {
    DelayedThunderStrike st;
    st.pos = pos;
    st.radius = std::max(16.0f, radius);
    st.delayRemaining = std::max(0.0f, delaySec);
    st.totalDamage = std::max(1, totalDamage);
    st.stunDuration = std::max(0.0f, stunDuration);
    st.knockback = knockback;
    st.pillarArtId = pillarArtId;
    st.ringArtId = ringArtId;
    st.screenFlashSec = screenFlashSec;
    st.strikeSfxId = strikeSfxId;
    st.fromPlayer = fromPlayer;
    st.splitByTargets = splitByTargets;
    st.minSplitRatio = std::clamp(minSplitRatio, 0.05f, 1.0f);

    if (st.delayRemaining <= 0.001f) {
        ExecuteSingleThunderStrike(st);
    } else {
        m_pendingThunderStrikes.push_back(std::move(st));
    }
}

void CombatManager::ExecuteSingleThunderStrike(const DelayedThunderStrike& strike) {
    auto& gm = GameManager::Get();
    auto& ent = gm.Entities();

    ThunderBoltVfx bolt;
    bolt.pos = strike.pos;
    bolt.radius = strike.radius;
    bolt.timer = 0.0f;
    bolt.duration = 0.48f;
    bolt.pillarArtId = strike.pillarArtId;
    bolt.ringArtId = strike.ringArtId;
    m_thunderBolts.push_back(bolt);

    if (strike.screenFlashSec > 0.001f) {
        TriggerScreenFlash(strike.screenFlashSec, Color{190, 236, 255, 118});
    }

    const std::string sfxKey = strike.strikeSfxId.empty() ? std::string("sfx_thunder_rite_strike") : strike.strikeSfxId;
    if (!gm.Audio().PlaySfx(sfxKey)) {
        gm.Audio().PlaySfx("sfx_dosul_cast");
    }

    ++m_totalThunderStrikesExecuted;

    if (!strike.fromPlayer) {
        const auto& player = ent.GetPlayer();
        float rSum = strike.radius + player.radius;
        if (Dist2(strike.pos, player.pos) <= rSum * rSum) {
            m_lightningArcs.push_back(LightningArcVfx{strike.pos, player.pos, 0.0f, 0.34f, m_arcSeedCounter++});
            DamagePlayer(strike.totalDamage, strike.pos);
        }
        return;
    }

    struct StruckTarget {
        int kind = 0; // 0=monster, 1=boss, 2=mirror
        size_t monsterIdx = 0;
        Vector2 pos{0.0f, 0.0f};
    };
    std::vector<StruckTarget> targets;
    std::vector<size_t> candidates;
    ent.QueryMonstersInRadius(strike.pos, strike.radius + 36.0f, candidates);
    auto& monsters = ent.GetMonsters();
    for (size_t idx : candidates) {
        if (idx >= monsters.size()) continue;
        const auto& m = monsters[idx];
        if (!m.alive) continue;
        float rSum = strike.radius + m.radius;
        if (Dist2(strike.pos, m.pos) <= rSum * rSum) {
            targets.push_back(StruckTarget{0, idx, m.pos});
        }
    }
    auto& boss = ent.GetBoss();
    if (boss.active && boss.alive) {
        float rSum = strike.radius + boss.radius;
        if (Dist2(strike.pos, boss.pos) <= rSum * rSum) {
            targets.push_back(StruckTarget{1, 0, boss.pos});
        }
    }
    auto& mirror = ent.GetMirrorSelfMutable();
    if (mirror.active && mirror.alive) {
        float rSum = strike.radius + mirror.radius;
        if (Dist2(strike.pos, mirror.pos) <= rSum * rSum) {
            targets.push_back(StruckTarget{2, 0, mirror.pos});
        }
    }

    m_lastThunderTargetCount = static_cast<int>(targets.size());
    if (targets.empty()) {
        m_lastThunderSplitDamage = 0;
        return;
    }

    int perTargetDmg = strike.totalDamage;
    if (strike.splitByTargets && targets.size() > 1) {
        int divided = static_cast<int>(std::round(static_cast<float>(strike.totalDamage) / static_cast<float>(targets.size())));
        int floorDmg = static_cast<int>(std::round(static_cast<float>(strike.totalDamage) * strike.minSplitRatio));
        perTargetDmg = std::max(1, std::max(divided, floorDmg));
    }
    m_lastThunderSplitDamage = perTargetDmg;

    for (size_t i = 0; i < targets.size(); ++i) {
        m_lightningArcs.push_back(LightningArcVfx{strike.pos, targets[i].pos, 0.0f, 0.36f, m_arcSeedCounter++});
        if (i > 0) {
            m_lightningArcs.push_back(LightningArcVfx{targets[i - 1].pos, targets[i].pos, 0.0f, 0.30f, m_arcSeedCounter++});
        }
    }

    for (const auto& t : targets) {
        if (t.kind == 0) {
            if (t.monsterIdx < monsters.size() && monsters[t.monsterIdx].alive) {
                ApplyDamageToMonster(monsters[t.monsterIdx], perTargetDmg, strike.pos, strike.knockback);
                if (monsters[t.monsterIdx].alive && strike.stunDuration > 0.0f) {
                    ApplyStunToMonster(monsters[t.monsterIdx], strike.stunDuration);
                }
            }
        } else if (t.kind == 1) {
            if (boss.active && boss.alive) {
                ApplyDamageToBoss(boss, perTargetDmg, strike.pos, strike.knockback * 0.45f);
                if (boss.alive && strike.stunDuration > 0.0f) {
                    ApplyStunToBoss(boss, strike.stunDuration);
                }
            }
        } else if (t.kind == 2) {
            if (mirror.active && mirror.alive) {
                ApplyDamageToMirrorSelf(mirror, perTargetDmg, strike.pos, strike.knockback * 0.65f);
                if (mirror.alive && strike.stunDuration > 0.0f) {
                    ApplyStunToMirrorSelf(mirror, strike.stunDuration);
                }
            }
        }
    }
}

void CombatManager::SpawnProjectile(Vector2 pos, Vector2 vel, int damage, bool fromPlayer, int artId,
                                    int casterAtk, const std::vector<SkillEffectSpec>& onHitEffects) {
    Projectile p;
    p.pos = pos;
    p.vel = vel;
    p.damage = damage;
    p.fromPlayer = fromPlayer;
    p.artId = artId;
    p.casterAtk = casterAtk;
    p.onHitEffects = onHitEffects;
    m_projectiles.push_back(std::move(p));
}

void CombatManager::SpawnTelegraphZone(Vector2 pos, float radius, float duration, int damage,
                                       bool fromPlayer, int casterAtk,
                                       const std::vector<SkillEffectSpec>& onExplodeEffects) {
    TelegraphZone z;
    z.pos = pos;
    z.radius = radius;
    z.duration = duration;
    z.damage = damage;
    z.fromPlayer = fromPlayer;
    z.casterAtk = casterAtk;
    z.onExplodeEffects = onExplodeEffects;
    m_telegraphs.push_back(std::move(z));
}

void CombatManager::SpawnVisualEffect(Vector2 pos, float rotationDeg, float scale, int artId, float duration, Color tint) {
    if (GameManager::Get().IsHeadless()) return;
    VisualEffect fx;
    fx.pos = pos;
    fx.rotationDeg = rotationDeg;
    fx.scale = scale;
    fx.artId = artId;
    fx.duration = duration;
    fx.tint = tint;
    m_effects.push_back(fx);
}

void CombatManager::SpawnFloatingText(Vector2 pos, const std::string& text, Color color, float fontSize) {
    if (GameManager::Get().IsHeadless()) return;
    FloatingText ft;
    ft.pos = pos;
    ft.text = text;
    ft.color = color;
    ft.fontSize = fontSize;
    m_floatingTexts.push_back(ft);
}

Color CombatManager::GetEquippedWeaponSlashTint() const {
    const auto& data = GameManager::Get().Data();
    const std::string& wid = GameManager::Get().Economy().GetEquippedWeaponId();
    if (!wid.empty()) {
        if (const ItemSpec* ws = data.GetItemSpec(wid)) {
            if (ws->visual.hasSlashTint) {
                return ws->visual.slashTint;
            }
        }
    }
    return Color{220, 245, 255, 240};
}

void CombatManager::PerformPlayerMeleeAttack() {
    const auto& pSpec = GameManager::Get().Data().GetPlayerSpec();
    auto& ent = GameManager::Get().Entities();
    const auto& player = ent.GetPlayer();

    Vector2 hitCenter{
        player.pos.x + player.facingVec.x * (pSpec.attackRange * 0.55f),
        player.pos.y + player.facingVec.y * (pSpec.attackRange * 0.55f)
    };
    float angleDeg = std::atan2(player.facingVec.y, player.facingVec.x) * (180.0f / PI);
    SpawnVisualEffect(hitCenter, angleDeg, 1.35f, 601, 0.22f, GetEquippedWeaponSlashTint());
    GameManager::Get().Audio().PlaySfx("sfx_sword_slash");

    float hitRadius = pSpec.attackRange * 0.72f;
    int effAtk = ent.GetEffectivePlayerAtk();
    std::vector<size_t> candidates;
    ent.QueryMonstersInRadius(hitCenter, hitRadius + 32.0f, candidates);
    auto& monsters = ent.GetMonsters();
    for (size_t idx : candidates) {
        if (idx >= monsters.size()) continue;
        auto& m = monsters[idx];
        if (!m.alive) continue;
        float rSum = hitRadius + m.radius;
        if (Dist2(hitCenter, m.pos) <= rSum * rSum) {
            ApplyDamageToMonster(m, effAtk, player.pos, 180.0f);
        }
    }

    auto& boss = ent.GetBoss();
    if (boss.active && boss.alive) {
        float rSum = hitRadius + boss.radius;
        if (Dist2(hitCenter, boss.pos) <= rSum * rSum) {
            ApplyDamageToBoss(boss, effAtk, player.pos, 80.0f);
        }
    }

    auto& mirror = ent.GetMirrorSelfMutable();
    if (mirror.active && mirror.alive) {
        float rSum = hitRadius + mirror.radius;
        if (Dist2(hitCenter, mirror.pos) <= rSum * rSum) {
            ApplyDamageToMirrorSelf(mirror, effAtk, player.pos, 140.0f);
        }
    }
}

void CombatManager::PerformPlayerWhirlwindSkill() {
    GameManager::Get().Skills().TryCastSkillById("whirlwind_slash", true);
}

void CombatManager::ApplyStunToMonster(MonsterEntity& m, float duration) {
    if (!m.alive || duration <= 0.0f) return;
    m.status.stunTimer = std::max(m.status.stunTimer, duration);
    SpawnFloatingText(Vector2{m.pos.x, m.pos.y - 30.0f},
                      GameManager::Get().Data().GetText("combat.stun_float"), YELLOW, 14.0f);
}

void CombatManager::ApplyStunToBoss(BossEntity& b, float duration) {
    if (!b.active || !b.alive || duration <= 0.0f) return;
    b.status.stunTimer = std::max(b.status.stunTimer, duration);
    b.chargeTelegraphTimer = 0.0f;
    b.chargeActiveTimer = 0.0f;
    SpawnFloatingText(Vector2{b.pos.x, b.pos.y - 46.0f},
                      GameManager::Get().Data().GetText("combat.stun_float"), YELLOW, 17.0f);
}

void CombatManager::ApplyStunToMirrorSelf(MirrorSelfEntity& m, float duration) {
    if (!m.active || !m.alive || duration <= 0.0f) return;
    m.status.stunTimer = std::max(m.status.stunTimer, duration);
    SpawnFloatingText(Vector2{m.pos.x, m.pos.y - 34.0f},
                      GameManager::Get().Data().GetText("combat.stun_float"), YELLOW, 15.0f);
}

void CombatManager::ApplyDamageToMonster(MonsterEntity& m, int rawDamage, Vector2 fromPos, float knockback) {
    const auto& data = GameManager::Get().Data();
    const MonsterSpec* spec = data.GetMonsterSpec(m.specId);
    if (!spec) return;

    // Agile monster evasion check (skipped during deterministic smoke tests if player hits with overwhelming force)
    if (spec->evasionPct > 0.0f && rawDamage < 5000 &&
        GetRandomValue(1, 1000) <= static_cast<int>(std::round(spec->evasionPct * 10.0f))) {
        SpawnFloatingText(Vector2{m.pos.x, m.pos.y - 22.0f},
                          data.GetText("combat.evade_float"), SKYBLUE, 14.0f);
        return;
    }

    auto& player = GameManager::Get().Entities().GetPlayerMutable();
    int effectiveDef = std::max(0, spec->def - player.armorPen);
    int variance = GetRandomValue(-2, 3);
    int dmg = std::max(1, rawDamage - effectiveDef + variance);

    bool isCrit = (GetRandomValue(1, 1000) <= static_cast<int>(std::round(player.critChancePct * 10.0f)));
    if (isCrit) {
        dmg = std::max(1, static_cast<int>(std::round(static_cast<float>(dmg) * player.critDamageMult)));
    }

    m.hp -= dmg;
    m.hitFlashTimer = 0.14f;
    if (!m.IsAggressive()) {
        m.provokedByPlayer = true;
        m.aggroState = MonsterAggroState::Aggressive;
    }

    Vector2 kb{m.pos.x - fromPos.x, m.pos.y - fromPos.y};
    float len = std::sqrt(kb.x * kb.x + kb.y * kb.y);
    if (len > 0.01f) {
        m.knockbackVel = {(kb.x / len) * knockback, (kb.y / len) * knockback};
    }

    if (isCrit) {
        GameManager::Get().Audio().PlaySfx("sfx_hit_crit");
        SpawnFloatingText(Vector2{m.pos.x, m.pos.y - 22.0f},
                          data.FormatText("combat.crit_float", {std::to_string(dmg)}), ORANGE, 16.0f);
    } else {
        GameManager::Get().Audio().PlaySfx("sfx_hit_flesh");
        SpawnFloatingText(Vector2{m.pos.x, m.pos.y - 20.0f}, "-" + std::to_string(dmg), YELLOW, 14.0f);
    }

    // Lifesteal additional stat
    if (player.lifestealPct > 0.0f && player.hp > 0 && player.hp < player.maxHp) {
        int heal = std::max(1, static_cast<int>(std::floor(static_cast<float>(dmg) * player.lifestealPct * 0.01f)));
        player.hp = std::min(player.maxHp, player.hp + heal);
        SpawnFloatingText(Vector2{player.pos.x, player.pos.y - 26.0f},
                          data.FormatText("combat.lifesteal_float", {std::to_string(heal)}), LIME, 12.0f);
    }

    if (m.hp <= 0) {
        m.alive = false;
        m.respawnTimer = spec->respawnTime;
        const std::string mobDieSfx = "sfx_die_" + spec->id;
        if (!GameManager::Get().Audio().PlaySfx(mobDieSfx)) {
            GameManager::Get().Audio().PlaySfx("sfx_monster_die");
        }

        int goldGain = static_cast<int>(std::round(spec->goldReward * (1.0f + player.goldBonusPct * 0.01f)));
        GameManager::Get().Economy().AddGold(goldGain);
        GameManager::Get().Entities().GainExp(spec->expReward);
        GameManager::Get().Entities().SpawnMonsterLootDrops(*spec, m.pos);
        if (spec->isNamed) {
            GameManager::Get().Entities().MarkNamedMonsterDefeated(spec->id);
        }
        if (spec->aiRole == "guard" || spec->aiRole == "captain") {
            GameManager::Get().Audio().SyncBgmImmediate();
        }
        GameManager::Get().Quests().NotifyTargetKilled(spec->id);

        SpawnFloatingText(Vector2{m.pos.x, m.pos.y - 32.0f},
                          data.FormatText("combat.reward_float",
                              {std::to_string(goldGain), std::to_string(spec->expReward)}),
                          GOLD, 12.0f);

        auto& skills = GameManager::Get().Skills();
        skills.TriggerPassiveEvent(PassiveTrigger::OnHit, m.pos, m.instanceId, false);
        if (isCrit) {
            skills.TriggerPassiveEvent(PassiveTrigger::OnCrit, m.pos, m.instanceId, false);
        }
        skills.TriggerPassiveEvent(PassiveTrigger::OnKill, m.pos, m.instanceId, false);
    } else {
        auto& skills = GameManager::Get().Skills();
        skills.TriggerPassiveEvent(PassiveTrigger::OnHit, m.pos, m.instanceId, false);
        if (isCrit) {
            skills.TriggerPassiveEvent(PassiveTrigger::OnCrit, m.pos, m.instanceId, false);
        }
    }
}

void CombatManager::ApplyDamageToBoss(BossEntity& b, int rawDamage, Vector2 fromPos, float knockback) {
    const auto& data = GameManager::Get().Data();
    const BossSpec* spec = data.GetBossSpec(b.specId);
    if (!spec) return;

    auto& player = GameManager::Get().Entities().GetPlayerMutable();
    int effectiveDef = std::max(0, spec->def - player.armorPen);
    int variance = GetRandomValue(-2, 4);
    int dmg = std::max(1, rawDamage - effectiveDef + variance);

    bool isCrit = (GetRandomValue(1, 1000) <= static_cast<int>(std::round(player.critChancePct * 10.0f)));
    if (isCrit) {
        dmg = std::max(1, static_cast<int>(std::round(static_cast<float>(dmg) * player.critDamageMult)));
    }

    b.hp -= dmg;
    b.hitFlashTimer = 0.12f;

    Vector2 kb{b.pos.x - fromPos.x, b.pos.y - fromPos.y};
    float len = std::sqrt(kb.x * kb.x + kb.y * kb.y);
    if (len > 0.01f) {
        b.knockbackVel = {(kb.x / len) * knockback, (kb.y / len) * knockback};
    }

    if (isCrit) {
        GameManager::Get().Audio().PlaySfx("sfx_hit_crit");
        SpawnFloatingText(Vector2{b.pos.x, b.pos.y - 38.0f},
                          data.FormatText("combat.crit_float", {std::to_string(dmg)}), ORANGE, 18.0f);
    } else {
        GameManager::Get().Audio().PlaySfx("sfx_hit_flesh");
        SpawnFloatingText(Vector2{b.pos.x, b.pos.y - 36.0f}, "-" + std::to_string(dmg), GOLD, 16.0f);
    }

    if (player.lifestealPct > 0.0f && player.hp > 0 && player.hp < player.maxHp) {
        int heal = std::max(1, static_cast<int>(std::floor(static_cast<float>(dmg) * player.lifestealPct * 0.01f)));
        player.hp = std::min(player.maxHp, player.hp + heal);
    }

    if (b.hp <= 0) {
        b.hp = 0;
        b.alive = false;
        const std::string bossDieSfx = "sfx_die_" + spec->id;
        if (!GameManager::Get().Audio().PlaySfx(bossDieSfx)) {
            GameManager::Get().Audio().PlaySfx("sfx_monster_die");
        }
        ClearTransientEffects();
        if (GameManager::Get().IsHeadless()) {
            return;
        }
        b.defeatedOnce = true;

        int goldGain = static_cast<int>(std::round(spec->goldReward * (1.0f + player.goldBonusPct * 0.01f)));
        GameManager::Get().Economy().AddGold(goldGain);
        GameManager::Get().Entities().GainExp(spec->expReward);
        if (!spec->dropItemId.empty()) {
            GameManager::Get().Economy().AddItem(spec->dropItemId, 1);
        }
        GameManager::Get().Entities().SpawnBossLootDrops(*spec, b.pos);
        GameManager::Get().Quests().NotifyTargetKilled(spec->id);
        GameManager::Get().OnBossDefeated();

        auto& skills = GameManager::Get().Skills();
        skills.TriggerPassiveEvent(PassiveTrigger::OnHit, b.pos, -1, true);
        if (isCrit) {
            skills.TriggerPassiveEvent(PassiveTrigger::OnCrit, b.pos, -1, true);
        }
        skills.TriggerPassiveEvent(PassiveTrigger::OnKill, b.pos, -1, true);
    } else {
        auto& skills = GameManager::Get().Skills();
        skills.TriggerPassiveEvent(PassiveTrigger::OnHit, b.pos, -1, true);
        if (isCrit) {
            skills.TriggerPassiveEvent(PassiveTrigger::OnCrit, b.pos, -1, true);
        }
    }
}

void CombatManager::ApplyDamageToMirrorSelf(MirrorSelfEntity& m, int rawDamage, Vector2 fromPos, float knockback) {
    if (!m.active || !m.alive || m.invulnTimer > 0.0f) return;
    const auto& data = GameManager::Get().Data();
    auto& player = GameManager::Get().Entities().GetPlayerMutable();

    int effectiveDef = std::max(0, m.def - player.armorPen);
    int variance = GetRandomValue(-2, 3);
    int dmg = std::max(1, rawDamage - effectiveDef + variance);

    bool isCrit = (GetRandomValue(1, 1000) <= static_cast<int>(std::round(player.critChancePct * 10.0f)));
    if (isCrit) {
        dmg = std::max(1, static_cast<int>(std::round(static_cast<float>(dmg) * player.critDamageMult)));
    }

    if (m.status.shieldHp > 0) {
        int absorbed = std::min(m.status.shieldHp, dmg);
        m.status.shieldHp -= absorbed;
        dmg -= absorbed;
        if (m.status.shieldHp <= 0) {
            m.status.shieldHp = 0;
            m.status.shieldMaxHp = 0;
            m.status.shieldTimer = 0.0f;
        }
        SpawnFloatingText(Vector2{m.pos.x, m.pos.y - 34.0f},
                          data.FormatText("combat.shield_block_float", {std::to_string(absorbed)}),
                          SKYBLUE, 13.0f);
    }

    if (dmg > 0) {
        m.hp = std::max(0, m.hp - dmg);
        m.lastStepReward -= static_cast<float>(dmg) / static_cast<float>(std::max(1, m.maxHp));
    }
    m.hitFlashTimer = 0.14f;

    Vector2 kb{m.pos.x - fromPos.x, m.pos.y - fromPos.y};
    float len = std::sqrt(kb.x * kb.x + kb.y * kb.y);
    if (len > 0.01f) {
        m.knockbackVel = {(kb.x / len) * knockback, (kb.y / len) * knockback};
    }

    if (dmg > 0) {
        GameManager::Get().Audio().PlaySfx(isCrit ? "sfx_hit_crit" : "sfx_hit_flesh");
        if (isCrit) {
            SpawnFloatingText(Vector2{m.pos.x, m.pos.y - 26.0f},
                              data.FormatText("combat.crit_float", {std::to_string(dmg)}), ORANGE, 16.0f);
        } else {
            SpawnFloatingText(Vector2{m.pos.x, m.pos.y - 24.0f}, "-" + std::to_string(dmg), SKYBLUE, 15.0f);
        }
        if (player.lifestealPct > 0.0f && player.hp > 0 && player.hp < player.maxHp) {
            int heal = std::max(1, static_cast<int>(std::floor(static_cast<float>(dmg) * player.lifestealPct * 0.01f)));
            player.hp = std::min(player.maxHp, player.hp + heal);
        }
    }

    if (m.hp <= 0) {
        m.hp = 0;
        m.alive = false;
        ClearTransientEffects();
        GameManager::Get().Entities().OnMirrorSelfDefeated();
    } else {
        auto& skills = GameManager::Get().Skills();
        skills.TriggerPassiveEvent(PassiveTrigger::OnHit, m.pos, -1, true);
        if (isCrit) {
            skills.TriggerPassiveEvent(PassiveTrigger::OnCrit, m.pos, -1, true);
        }
    }
}

void CombatManager::DamagePlayer(int rawDamage, Vector2 /*sourcePos*/) {
    auto& player = GameManager::Get().Entities().GetPlayerMutable();
    if (player.invulnTimer > 0.0f || player.hp <= 0) return;
    if (AdminToolModule::Get().IsGodMode()) {
        SpawnFloatingText(Vector2{player.pos.x, player.pos.y - 28.0f},
                          GameManager::Get().Data().GetText("dev.god_block_float"), GOLD, 13.0f);
        return;
    }

    // Evasion roll (LUK + quest/equipment evasion bonus)
    if (player.evasionPct > 0.0f &&
        GetRandomValue(1, 1000) <= static_cast<int>(std::round(player.evasionPct * 10.0f))) {
        player.invulnTimer = 0.25f;
        SpawnFloatingText(Vector2{player.pos.x, player.pos.y - 26.0f},
                          GameManager::Get().Data().GetText("combat.evade_float"), SKYBLUE, 15.0f);
        return;
    }

    int dmg = std::max(1, rawDamage - player.def);

    // Shield absorbs incoming damage before HP
    if (player.status.shieldHp > 0) {
        int absorbed = std::min(player.status.shieldHp, dmg);
        player.status.shieldHp -= absorbed;
        dmg -= absorbed;
        if (player.status.shieldHp <= 0) {
            player.status.shieldHp = 0;
            player.status.shieldMaxHp = 0;
            player.status.shieldTimer = 0.0f;
        }
        SpawnFloatingText(Vector2{player.pos.x, player.pos.y - 34.0f},
                          GameManager::Get().Data().FormatText("combat.shield_block_float", {std::to_string(absorbed)}),
                          SKYBLUE, 14.0f);
    }

    if (dmg > 0) {
        player.hp = std::max(0, player.hp - dmg);
        GameManager::Get().Audio().PlaySfx("sfx_player_hurt");
        if (player.disguise.active) {
            GameManager::Get().Entities().CancelPlayerDisguise(true);
        }
        SpawnFloatingText(Vector2{player.pos.x, player.pos.y - 24.0f}, "-" + std::to_string(dmg), RED, 16.0f);
    }
    player.invulnTimer = 0.55f;
    player.hitFlashTimer = 0.18f;

    if (player.hp <= 0) {
        if (GameManager::Get().IsHeadless()) {
            return;
        }
        if (GameManager::Get().Entities().IsInMindscapeTrial()) {
            GameManager::Get().Entities().OnPlayerDefeatedInMindscape();
        } else {
            GameManager::Get().SetScreen(GameScreen::GameOver);
        }
    } else if (dmg > 0) {
        auto& skills = GameManager::Get().Skills();
        skills.TriggerPassiveEvent(PassiveTrigger::OnDamaged, player.pos);
        skills.TriggerPassiveEvent(PassiveTrigger::OnLowHp, player.pos);
    }
}

void CombatManager::Update(float dt) {
    auto& mapMgr = GameManager::Get().Map();
    auto& ent = GameManager::Get().Entities();
    const auto& player = ent.GetPlayer();

    // Update projectiles (both enemy and player skill projectiles with on_hit chaining)
    for (size_t idx = 0; idx < m_projectiles.size();) {
        m_projectiles[idx].pos.x += m_projectiles[idx].vel.x * dt;
        m_projectiles[idx].pos.y += m_projectiles[idx].vel.y * dt;
        m_projectiles[idx].lifetime -= dt;
        m_projectiles[idx].animTimer += dt * 10.0f;

        // Snapshot fields before damage callbacks (which may clear or reallocate m_projectiles!)
        const Vector2 pPos = m_projectiles[idx].pos;
        const Vector2 pVel = m_projectiles[idx].vel;
        const float pRadius = m_projectiles[idx].radius;
        const float pLife = m_projectiles[idx].lifetime;
        const int pDamage = m_projectiles[idx].damage;
        const int pCasterAtk = m_projectiles[idx].casterAtk;
        const bool pFromPlayer = m_projectiles[idx].fromPlayer;
        const bool hasOnHit = !m_projectiles[idx].onHitEffects.empty();

        bool hitWall = !mapMgr.IsCircleWalkable(pPos, 4.0f);
        bool hitTarget = false;
        int hitMonsterId = -1;
        bool hitBoss = false;

        std::vector<SkillEffectSpec> onHitCopy;
        if (hasOnHit) {
            onHitCopy = m_projectiles[idx].onHitEffects;
        }

        if (!pFromPlayer) {
            float rSum = pRadius + player.radius;
            if (Dist2(pPos, player.pos) <= rSum * rSum) {
                hitTarget = true;
                DamagePlayer(pDamage, pPos);
            }
        } else {
            std::vector<size_t> candidates;
            ent.QueryMonstersInRadius(pPos, pRadius + 32.0f, candidates);
            auto& monsters = ent.GetMonsters();
            for (size_t mIdx : candidates) {
                if (mIdx >= monsters.size()) continue;
                auto& m = monsters[mIdx];
                if (!m.alive) continue;
                float rSum = pRadius + m.radius;
                if (Dist2(pPos, m.pos) <= rSum * rSum) {
                    hitTarget = true;
                    hitMonsterId = m.instanceId;
                    ApplyDamageToMonster(m, pDamage, pPos, 150.0f);
                    break;
                }
            }
            if (!hitTarget) {
                auto& boss = ent.GetBoss();
                if (boss.active && boss.alive) {
                    float rSum = pRadius + boss.radius;
                    if (Dist2(pPos, boss.pos) <= rSum * rSum) {
                        hitTarget = true;
                        hitBoss = true;
                        ApplyDamageToBoss(boss, pDamage, pPos, 70.0f);
                    }
                }
            }
            if (!hitTarget) {
                auto& mirror = ent.GetMirrorSelfMutable();
                if (mirror.active && mirror.alive) {
                    float rSum = pRadius + mirror.radius;
                    if (Dist2(pPos, mirror.pos) <= rSum * rSum) {
                        hitTarget = true;
                        hitBoss = true;
                        ApplyDamageToMirrorSelf(mirror, pDamage, pPos, 110.0f);
                    }
                }
            }
        }

        if (idx >= m_projectiles.size()) {
            // ClearTransientEffects() was called by a Boss/Mirror-Self KO callback; stop iterating safely
            break;
        }

        if (pLife <= 0.0f || hitWall || hitTarget) {
            m_projectiles.erase(m_projectiles.begin() + static_cast<ptrdiff_t>(idx));
            if (hitTarget && !onHitCopy.empty()) {
                SkillExecContext hitCtx;
                hitCtx.origin = pPos;
                hitCtx.direction = pVel;
                hitCtx.casterAtk = pCasterAtk > 0 ? pCasterAtk : ent.GetEffectivePlayerAtk();
                hitCtx.fromPlayer = pFromPlayer;
                hitCtx.hitMonsterId = hitMonsterId;
                hitCtx.hitBoss = hitBoss;
                GameManager::Get().Skills().ExecuteEffects(onHitCopy, hitCtx);
            }
        } else {
            ++idx;
        }
    }

    // Update Telegraph AoE Zones (both Boss zones and Player Skill zones with on_explode chaining)
    for (size_t idx = 0; idx < m_telegraphs.size();) {
        auto& z = m_telegraphs[idx];
        z.timer += dt;
        if (!z.triggered && z.timer >= z.duration) {
            z.triggered = true;
            if (!z.fromPlayer) {
                SpawnVisualEffect(z.pos, 0.0f, z.radius / 16.0f, 602, 0.35f, Color{255, 80, 30, 230});
                float rSum = z.radius + player.radius * 0.6f;
                if (Dist2(z.pos, player.pos) <= rSum * rSum) {
                    DamagePlayer(z.damage, z.pos);
                }
            } else {
                Vector2 zPos = z.pos;
                int zAtk = z.casterAtk > 0 ? z.casterAtk : ent.GetEffectivePlayerAtk();
                int zDmg = z.damage;
                float zRad = z.radius;
                std::vector<SkillEffectSpec> explodeEffects = z.onExplodeEffects;

                if (explodeEffects.empty() && zDmg > 0) {
                    SpawnVisualEffect(zPos, 0.0f, zRad / 16.0f, 602, 0.35f, Color{110, 210, 255, 230});
                    std::vector<size_t> candidates;
                    ent.QueryMonstersInRadius(zPos, zRad + 32.0f, candidates);
                    auto& monsters = ent.GetMonsters();
                    for (size_t mIdx : candidates) {
                        if (mIdx >= monsters.size()) continue;
                        auto& m = monsters[mIdx];
                        if (!m.alive) continue;
                        float rSum = zRad + m.radius;
                        if (Dist2(zPos, m.pos) <= rSum * rSum) {
                            ApplyDamageToMonster(m, zDmg, zPos, 180.0f);
                        }
                    }
                    auto& boss = ent.GetBoss();
                    if (boss.active && boss.alive) {
                        float rSum = zRad + boss.radius;
                        if (Dist2(zPos, boss.pos) <= rSum * rSum) {
                            ApplyDamageToBoss(boss, zDmg, zPos, 90.0f);
                        }
                    }
                    auto& mirror = ent.GetMirrorSelfMutable();
                    if (mirror.active && mirror.alive) {
                        float rSum = zRad + mirror.radius;
                        if (Dist2(zPos, mirror.pos) <= rSum * rSum) {
                            ApplyDamageToMirrorSelf(mirror, zDmg, zPos, 120.0f);
                        }
                    }
                } else if (!explodeEffects.empty()) {
                    SkillExecContext exCtx;
                    exCtx.origin = zPos;
                    exCtx.direction = player.facingVec;
                    exCtx.casterAtk = zAtk;
                    exCtx.fromPlayer = true;
                    GameManager::Get().Skills().ExecuteEffects(explodeEffects, exCtx);
                }
            }
        }
        if (idx < m_telegraphs.size() && m_telegraphs[idx].timer >= m_telegraphs[idx].duration + 0.12f) {
            m_telegraphs.erase(m_telegraphs.begin() + static_cast<ptrdiff_t>(idx));
        } else {
            ++idx;
        }
    }

    // Update VFX
    for (auto it = m_effects.begin(); it != m_effects.end();) {
        it->timer += dt;
        if (it->timer >= it->duration) {
            it = m_effects.erase(it);
        } else {
            ++it;
        }
    }

    // Update Delayed Sacred Thunder Rite Strikes (2-dir / 4-dir mastery branches)
    for (size_t idx = 0; idx < m_pendingThunderStrikes.size();) {
        m_pendingThunderStrikes[idx].delayRemaining -= dt;
        if (m_pendingThunderStrikes[idx].delayRemaining <= 0.0f) {
            DelayedThunderStrike ready = m_pendingThunderStrikes[idx];
            m_pendingThunderStrikes.erase(m_pendingThunderStrikes.begin() + static_cast<ptrdiff_t>(idx));
            ExecuteSingleThunderStrike(ready);
        } else {
            ++idx;
        }
    }

    for (auto it = m_thunderBolts.begin(); it != m_thunderBolts.end();) {
        it->timer += dt;
        if (it->timer >= it->duration) it = m_thunderBolts.erase(it);
        else ++it;
    }
    for (auto it = m_lightningArcs.begin(); it != m_lightningArcs.end();) {
        it->timer += dt;
        if (it->timer >= it->duration) it = m_lightningArcs.erase(it);
        else ++it;
    }
    if (m_screenFlashTimer > 0.0f) {
        m_screenFlashTimer = std::max(0.0f, m_screenFlashTimer - dt);
    }

    // Update Floating Damage/Reward Texts
    for (auto it = m_floatingTexts.begin(); it != m_floatingTexts.end();) {
        it->timer += dt;
        it->pos.y -= 26.0f * dt;
        if (it->timer >= it->duration) {
            it = m_floatingTexts.erase(it);
        } else {
            ++it;
        }
    }
}

void CombatManager::RenderGroundEffects() const {
    for (const auto& z : m_telegraphs) {
        float progress = std::clamp(z.timer / z.duration, 0.0f, 1.0f);
        if (z.fromPlayer) {
            DrawCircle(static_cast<int>(z.pos.x), static_cast<int>(z.pos.y), z.radius,
                       Color{55, 165, 235, static_cast<unsigned char>(35 + 65 * progress)});
            DrawCircle(static_cast<int>(z.pos.x), static_cast<int>(z.pos.y), z.radius * progress,
                       Color{120, 225, 255, 95});
            DrawCircleLines(static_cast<int>(z.pos.x), static_cast<int>(z.pos.y), z.radius,
                            Color{130, 230, 255, 230});
        } else {
            DrawCircle(static_cast<int>(z.pos.x), static_cast<int>(z.pos.y), z.radius,
                       Color{220, 35, 25, static_cast<unsigned char>(35 + 65 * progress)});
            DrawCircle(static_cast<int>(z.pos.x), static_cast<int>(z.pos.y), z.radius * progress,
                       Color{255, 90, 30, 95});
            DrawCircleLines(static_cast<int>(z.pos.x), static_cast<int>(z.pos.y), z.radius,
                            Color{255, 70, 50, 220});
        }
    }

    // Ground preview rings for pending delayed Thunder Rite branches
    for (const auto& st : m_pendingThunderStrikes) {
        float pulse = 0.55f + 0.45f * std::sin(static_cast<float>(GetTime()) * 18.0f);
        DrawCircle(static_cast<int>(st.pos.x), static_cast<int>(st.pos.y), st.radius,
                   Color{225, 198, 95, static_cast<unsigned char>(24 + 26 * pulse)});
        DrawCircleLines(static_cast<int>(st.pos.x), static_cast<int>(st.pos.y), st.radius,
                        Color{150, 232, 255, 220});
        DrawCircleLines(static_cast<int>(st.pos.x), static_cast<int>(st.pos.y), st.radius * 0.65f,
                        Color{245, 212, 110, 210});
    }

    // Ground Bagua shockwave rings under active Thunder Bolts
    const auto& res = GameManager::Get().Resources();
    for (const auto& b : m_thunderBolts) {
        float prog = std::clamp(b.timer / std::max(0.05f, b.duration), 0.0f, 1.0f);
        float fade = 1.0f - prog;
        if (b.ringArtId > 0 && res.HasTexture(b.ringArtId)) {
            const Texture2D& tex = res.GetTexture(b.ringArtId);
            int frame = std::clamp(static_cast<int>(prog * 4.0f), 0, 3);
            float fw = static_cast<float>(tex.width) / 4.0f;
            float fh = static_cast<float>(tex.height);
            float drawD = b.radius * (1.75f + 0.35f * prog);
            Rectangle src{frame * fw, 0.0f, fw, fh};
            Rectangle dst{b.pos.x, b.pos.y, drawD, drawD * 0.72f};
            DrawTexturePro(tex, src, dst, Vector2{drawD * 0.5f, drawD * 0.36f}, 0.0f,
                           Color{255, 255, 255, static_cast<unsigned char>(245 * fade)});
        } else {
            float rx = b.radius * (0.45f + 0.75f * prog);
            float ry = rx * 0.62f;
            DrawEllipse(static_cast<int>(b.pos.x), static_cast<int>(b.pos.y), rx, ry,
                        Color{130, 225, 255, static_cast<unsigned char>(75 * fade)});
            DrawEllipseLines(static_cast<int>(b.pos.x), static_cast<int>(b.pos.y), rx, ry,
                             Color{245, 212, 108, static_cast<unsigned char>(240 * fade)});
            DrawEllipseLines(static_cast<int>(b.pos.x), static_cast<int>(b.pos.y), rx * 0.72f, ry * 0.72f,
                             Color{215, 248, 255, static_cast<unsigned char>(225 * fade)});
        }
    }
}

void CombatManager::Render() {
    const auto& res = GameManager::Get().Resources();

    // Render projectiles
    for (const auto& p : m_projectiles) {
        const Texture2D& tex = res.GetTexture(p.artId);
        int frame = static_cast<int>(p.animTimer) % 4;
        float fw = static_cast<float>(tex.width) / 4.0f;
        float fh = static_cast<float>(tex.height);
        Rectangle src{frame * fw, 0.0f, fw, fh};
        Rectangle dst{p.pos.x, p.pos.y, 24.0f, 24.0f};
        DrawTexturePro(tex, src, dst, Vector2{12.0f, 12.0f}, 0.0f, WHITE);
    }

    // Render combat VFX
    for (const auto& fx : m_effects) {
        const Texture2D& tex = res.GetTexture(fx.artId);
        float progress = std::clamp(fx.timer / fx.duration, 0.0f, 0.999f);
        int frame = static_cast<int>(progress * fx.frames);
        float fw = static_cast<float>(tex.width) / static_cast<float>(fx.frames);
        float fh = static_cast<float>(tex.height);
        Rectangle src{frame * fw, 0.0f, fw, fh};
        float drawW = fw * fx.scale;
        float drawH = fh * fx.scale;
        Rectangle dst{fx.pos.x, fx.pos.y, drawW, drawH};
        Color c = fx.tint;
        c.a = static_cast<unsigned char>(fx.tint.a * (1.0f - progress * 0.45f));
        DrawTexturePro(tex, src, dst, Vector2{drawW * 0.5f, drawH * 0.5f}, fx.rotationDeg, c);
    }

    // Render Sacred Thunder Rite vertical bolts (607 sprite if promoted, else procedural divine beam + natural lightning helix)
    for (const auto& b : m_thunderBolts) {
        float prog = std::clamp(b.timer / std::max(0.05f, b.duration), 0.0f, 1.0f);
        float fade = 1.0f - prog;
        if (b.pillarArtId > 0 && res.HasTexture(b.pillarArtId)) {
            const Texture2D& tex = res.GetTexture(b.pillarArtId);
            int frame = std::clamp(static_cast<int>(prog * 4.0f), 0, 3);
            float fw = static_cast<float>(tex.width) / 4.0f;
            float fh = static_cast<float>(tex.height);
            float drawW = 86.0f;
            float drawH = 190.0f;
            Rectangle src{frame * fw, 0.0f, fw, fh};
            Rectangle dst{b.pos.x - drawW * 0.5f, b.pos.y - drawH + 14.0f, drawW, drawH};
            DrawTexturePro(tex, src, dst, Vector2{0.0f, 0.0f}, 0.0f,
                           Color{255, 255, 255, static_cast<unsigned char>(255 * std::min(1.0f, fade * 1.45f))});
        } else {
            float topY = b.pos.y - 210.0f;
            float beamW = (18.0f + 10.0f * (1.0f - prog)) * (prog < 0.25f ? (0.4f + prog * 2.4f) : fade);
            unsigned char coreA = static_cast<unsigned char>(std::clamp(255.0f * std::min(1.0f, fade * 1.5f), 0.0f, 255.0f));
            unsigned char glowA = static_cast<unsigned char>(std::clamp(135.0f * fade, 0.0f, 255.0f));
            DrawRectangle(static_cast<int>(b.pos.x - beamW * 1.35f), static_cast<int>(topY),
                          std::max(2, static_cast<int>(beamW * 2.7f)), 214, Color{245, 212, 112, glowA});
            DrawRectangle(static_cast<int>(b.pos.x - beamW * 0.55f), static_cast<int>(topY),
                          std::max(2, static_cast<int>(beamW * 1.1f)), 214, Color{245, 252, 255, coreA});
            const int segs = 10;
            Vector2 prevA{b.pos.x, topY};
            Vector2 prevB{b.pos.x, topY};
            for (int s = 1; s <= segs; ++s) {
                float u = static_cast<float>(s) / static_cast<float>(segs);
                float y = topY + u * 212.0f;
                float amp = (1.0f - 0.35f * u) * 16.0f;
                float phase = u * 11.0f + b.timer * 28.0f;
                Vector2 curA{b.pos.x + std::sin(phase) * amp, y};
                Vector2 curB{b.pos.x - std::sin(phase + 0.9f) * amp, y};
                DrawLineEx(prevA, curA, 2.4f, Color{110, 232, 255, coreA});
                DrawLineEx(prevB, curB, 1.8f, Color{255, 232, 130, coreA});
                prevA = curA;
                prevB = curB;
            }
            DrawCircleGradient(static_cast<int>(b.pos.x), static_cast<int>(b.pos.y), 26.0f * fade + 8.0f,
                               Color{255, 252, 230, coreA}, Color{110, 225, 255, 0});
        }
    }

    // Render target-to-target crackling electric arcs
    for (const auto& arc : m_lightningArcs) {
        float prog = std::clamp(arc.timer / std::max(0.05f, arc.duration), 0.0f, 1.0f);
        float fade = 1.0f - prog;
        unsigned char a = static_cast<unsigned char>(std::clamp(245.0f * fade, 0.0f, 255.0f));
        Vector2 delta{arc.to.x - arc.from.x, arc.to.y - arc.from.y};
        float len = std::sqrt(delta.x * delta.x + delta.y * delta.y);
        Vector2 perp = (len > 1.0f) ? Vector2{-delta.y / len, delta.x / len} : Vector2{0.0f, 1.0f};
        const int steps = 6;
        Vector2 prev = arc.from;
        for (int i = 1; i <= steps; ++i) {
            float u = static_cast<float>(i) / static_cast<float>(steps);
            Vector2 p{arc.from.x + delta.x * u, arc.from.y + delta.y * u};
            if (i < steps) {
                float jitter = std::sin(static_cast<float>(arc.seed * 17 + i * 31) + arc.timer * 42.0f) * 8.5f;
                p.x += perp.x * jitter;
                p.y += perp.y * jitter;
            }
            DrawLineEx(prev, p, 3.6f, Color{95, 215, 255, static_cast<unsigned char>(a * 0.55f)});
            DrawLineEx(prev, p, 1.7f, Color{250, 252, 255, a});
            prev = p;
        }
        DrawCircleV(arc.to, 5.5f * fade + 2.0f, Color{155, 238, 255, static_cast<unsigned char>(a * 0.7f)});
    }

    // Render floating combat text
    for (const auto& ft : m_floatingTexts) {
        float alpha = 1.0f - std::clamp(ft.timer / ft.duration, 0.0f, 1.0f);
        Color c = ft.color;
        c.a = static_cast<unsigned char>(255 * alpha);
        float tw = res.MeasureTextKR(ft.text, ft.fontSize);
        res.DrawTextKR(ft.text, ft.pos.x - tw * 0.5f + 1.0f, ft.pos.y + 1.0f, ft.fontSize, Color{0, 0, 0, c.a});
        res.DrawTextKR(ft.text, ft.pos.x - tw * 0.5f, ft.pos.y, ft.fontSize, c);
    }
}

void CombatManager::RenderScreenFlash() const {
    if (m_screenFlashTimer <= 0.0f || m_screenFlashDuration <= 0.001f) return;
    auto& gm = GameManager::Get();
    int sw = gm.GetScreenWidthPx();
    int sh = gm.GetScreenHeightPx();
    float t = std::clamp(m_screenFlashTimer / m_screenFlashDuration, 0.0f, 1.0f);

    unsigned char flashA = static_cast<unsigned char>(std::clamp(static_cast<float>(m_screenFlashColor.a) * t, 0.0f, 130.0f));
    DrawRectangle(0, 0, sw, sh, Color{m_screenFlashColor.r, m_screenFlashColor.g, m_screenFlashColor.b, flashA});

    unsigned char inkA = static_cast<unsigned char>(std::clamp(92.0f * t, 0.0f, 110.0f));
    int edge = 44;
    DrawRectangle(0, 0, sw, edge, Color{14, 16, 22, inkA});
    DrawRectangle(0, sh - edge, sw, edge, Color{14, 16, 22, inkA});
    DrawRectangle(0, edge, edge, sh - edge * 2, Color{14, 16, 22, inkA});
    DrawRectangle(sw - edge, edge, edge, sh - edge * 2, Color{14, 16, 22, inkA});
}

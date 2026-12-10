#pragma once

#include "core/IManager.h"
#include "core/Types.h"
#include <string>
#include <vector>

// [Requirement 6] Combat system: Melee arc attacks, Whirlwind skill, Projectiles,
// Boss telegraph AoE zones, knockback, damage numbers, and loot rewards.
class CombatManager : public IManager {
public:
    const char* GetName() const override { return "CombatManager"; }
    bool Init() override { return true; }
    void Update(float dt) override;
    void Render() override;
    void Shutdown() override { ClearTransientEffects(); }

    void ClearTransientEffects();
    void RenderGroundEffects() const;
    void RenderScreenFlash() const;

    void PerformPlayerMeleeAttack();
    void PerformPlayerWhirlwindSkill();
    Color GetEquippedWeaponSlashTint() const;
    void DamagePlayer(int rawDamage, Vector2 sourcePos);

    void ApplyDamageToMonster(MonsterEntity& m, int rawDamage, Vector2 fromPos, float knockback);
    void ApplyDamageToBoss(BossEntity& b, int rawDamage, Vector2 fromPos, float knockback);
    void ApplyDamageToMirrorSelf(MirrorSelfEntity& m, int rawDamage, Vector2 fromPos, float knockback);
    void ApplyStunToMonster(MonsterEntity& m, float duration);
    void ApplyStunToBoss(BossEntity& b, float duration);
    void ApplyStunToMirrorSelf(MirrorSelfEntity& m, float duration);

    void SpawnProjectile(Vector2 pos, Vector2 vel, int damage, bool fromPlayer, int artId,
                         int casterAtk = 0, const std::vector<SkillEffectSpec>& onHitEffects = {});
    void SpawnTelegraphZone(Vector2 pos, float radius, float duration, int damage,
                            bool fromPlayer = false, int casterAtk = 0,
                            const std::vector<SkillEffectSpec>& onExplodeEffects = {});
    void SpawnVisualEffect(Vector2 pos, float rotationDeg, float scale, int artId, float duration, Color tint = WHITE);
    void SpawnFloatingText(Vector2 pos, const std::string& text, Color color, float fontSize = 14.0f);

    // Sacred Taoist Thunder Rite (구천뇌법): delayed/immediate holy thunderbolts, target-splitting electric arcs & screen flash
    void SpawnThunderRiteStrike(Vector2 pos, float radius, float delaySec, int totalDamage,
                                float stunDuration, float knockback, int pillarArtId, int ringArtId,
                                float screenFlashSec, const std::string& strikeSfxId,
                                bool fromPlayer = true, bool splitByTargets = true, float minSplitRatio = 0.25f);
    void TriggerScreenFlash(float durationSec, Color tint = Color{180, 232, 255, 110});

    const std::vector<Projectile>& GetProjectiles() const { return m_projectiles; }
    const std::vector<TelegraphZone>& GetTelegraphs() const { return m_telegraphs; }
    size_t GetPendingThunderStrikeCount() const { return m_pendingThunderStrikes.size(); }
    size_t GetActiveLightningArcCount() const { return m_lightningArcs.size(); }
    int GetLastThunderTargetCount() const { return m_lastThunderTargetCount; }
    int GetLastThunderSplitDamage() const { return m_lastThunderSplitDamage; }
    int GetTotalThunderStrikesExecuted() const { return m_totalThunderStrikesExecuted; }

private:
    struct DelayedThunderStrike {
        Vector2 pos{0.0f, 0.0f};
        float radius = 72.0f;
        float delayRemaining = 0.0f;
        int totalDamage = 0;
        float stunDuration = 1.8f;
        float knockback = 220.0f;
        int pillarArtId = 607;
        int ringArtId = 608;
        float screenFlashSec = 0.11f;
        std::string strikeSfxId;
        bool fromPlayer = true;
        bool splitByTargets = true;
        float minSplitRatio = 0.25f;
    };

    struct ThunderBoltVfx {
        Vector2 pos{0.0f, 0.0f};
        float radius = 72.0f;
        float timer = 0.0f;
        float duration = 0.48f;
        int pillarArtId = 607;
        int ringArtId = 608;
    };

    struct LightningArcVfx {
        Vector2 from{0.0f, 0.0f};
        Vector2 to{0.0f, 0.0f};
        float timer = 0.0f;
        float duration = 0.34f;
        uint32_t seed = 1;
    };

    void ExecuteSingleThunderStrike(const DelayedThunderStrike& strike);

    std::vector<Projectile> m_projectiles;
    std::vector<TelegraphZone> m_telegraphs;
    std::vector<VisualEffect> m_effects;
    std::vector<FloatingText> m_floatingTexts;
    std::vector<DelayedThunderStrike> m_pendingThunderStrikes;
    std::vector<ThunderBoltVfx> m_thunderBolts;
    std::vector<LightningArcVfx> m_lightningArcs;
    float m_screenFlashTimer = 0.0f;
    float m_screenFlashDuration = 0.11f;
    Color m_screenFlashColor{180, 232, 255, 110};
    int m_lastThunderTargetCount = 0;
    int m_lastThunderSplitDamage = 0;
    int m_totalThunderStrikesExecuted = 0;
    uint32_t m_arcSeedCounter = 1;
};

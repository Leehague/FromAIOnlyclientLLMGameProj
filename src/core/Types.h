#pragma once

#include <raylib.h>
#include <array>
#include <string>
#include <vector>
#include <unordered_map>

// 8-direction movement & animation enum (matches row index in player sprite sheets)
enum class Direction8 : int {
    Down = 0,       // S  (↓)
    DownLeft = 1,   // SW (↙)
    Left = 2,       // W  (←)
    UpLeft = 3,     // NW (↖)
    Up = 4,         // N  (↑)
    UpRight = 5,    // NE (↗)
    Right = 6,      // E  (→)
    DownRight = 7   // SE (↘)
};

enum class AnimState {
    Idle,
    Walk,
    Attack,
    Roll,
    DosulCast,
    Meditate,
    ThunderRite
};

enum class GameScreen {
    Title,
    Playing,
    GameOver,
    Victory
};

enum class ItemType {
    Consumable,
    Weapon,
    Armor,
    Quest
};

enum class QuestStatus {
    NotStarted,
    Active,
    ReadyToTurnIn,
    Completed
};

enum class InputAction : int {
    MoveUp = 0,
    MoveDown,
    MoveLeft,
    MoveRight,
    Attack,
    Dash,
    Gyeonggong,
    Interact,
    LootPickup,
    Skill1,
    Skill2,
    Skill3,
    Skill4,
    Skill5,
    Skill6,
    Skill7,
    Skill8,
    Skill9,
    Skill10,
    SkillBook,
    CharacterStats,
    Potion1,
    Potion2,
    Potion3,
    Potion4,
    Inventory,
    QuestLog,
    WorldMap,
    QuickSave,
    Settings,
    Count
};

inline InputAction SkillSlotToInputAction(int slotIndex) {
    return static_cast<InputAction>(static_cast<int>(InputAction::Skill1) + slotIndex);
}

inline InputAction QuickItemSlotToInputAction(int slotIndex) {
    return static_cast<InputAction>(static_cast<int>(InputAction::Potion1) + slotIndex);
}

enum class SkillCostType {
    None,
    Mp,
    Energy,
    Hp,
    Cast
};

struct SkillCostEntry {
    SkillCostType type = SkillCostType::None;
    float amount = 0.0f; // MP/Energy/HP amount, or Cast duration in seconds
};

enum class SkillSchool {
    Martial, // 무술 ("martial")
    Dosul    // 도술 ("dosul")
};

enum class SkillKind {
    Active,     // 액티브 초식 ("active")
    Passive,    // 패시브 심법 ("passive")
    Gyeonggong  // 경공 보법 ("gyeonggong", 전용 슬롯/키 발동)
};

enum class PassiveTrigger {
    None,      // 액티브용 ("none")
    Always,    // 상시 발동 ("always")
    OnHit,     // 공격 적중 시 ("on_hit")
    OnCrit,    // 치명타 적중 시 ("on_crit")
    OnKill,    // 적 처치 시 ("on_kill")
    OnDamaged, // 피격 시 ("on_damaged")
    OnLowHp    // 생명력 위기 시 ("on_low_hp")
};

struct DosulChantSpec {
    std::string id;
    std::string name;
    std::string ringHanja;          // Rotating circular chant around caster (e.g. 九天應元雷聲普化天尊)
    std::string verticalLeftHanja;  // Left vertical calligraphy chant (e.g. 五方萬雷使者)
    std::string verticalRightHanja; // Right vertical calligraphy chant (e.g. 急急如律令)
    std::string sealHanja;          // Vermilion stamp seal character (e.g. 敕)
    std::string hangulSubtitle;     // Optional Korean reading subtitle
};

struct SkillEffectSpec {
    std::string type;          // e.g. "damage_aoe", "damage_target", "stun", "heal", "shield", "thunder_rite_strike", ...
    std::string target;        // "self", "caster_aoe", "front_cone", "aim_point", "hit_target", "hit_point"
    std::string resourceType;  // "mp", "energy", "hp" (used by restore_resource)
    float radius = 64.0f;
    float coneAngleDeg = 95.0f;
    float distance = 70.0f;
    float atkMultiplier = 1.0f;
    int flatAmount = 0;
    float maxHpRatio = 0.0f;
    float knockback = 180.0f;
    float duration = 1.0f;
    float speed = 240.0f;
    int count = 1;
    float spreadDeg = 20.0f;
    float telegraphSec = 0.6f;
    float atkBuffMult = 1.0f;
    float speedBuffMult = 1.0f;
    bool grantInvuln = false;
    int artId = 602;
    float scale = 1.6f;
    Color tint = WHITE;

    // Thunder Rite / Split-Target / Karma-Scaling / Mastery-Branching parameters
    bool splitDamageByTargets = false;      // Divides total damage across all targets in radius (1 target = max burst)
    float minSplitRatio = 0.25f;            // Minimum damage floor per target when hitting many enemies
    float goodKarmaScalePerPoint = 0.0f;    // Bonus damage multiplier per 1 goodKarma (e.g. 0.008 = +0.8%/pt)
    float goodKarmaMaxBonus = 0.60f;        // Cap on goodKarma bonus multiplier (e.g. 0.60 = +60%)
    float stunDuration = 1.8f;              // Shock stun duration applied to struck targets
    int boltPillarArtId = 607;              // Vertical holy thunder pillar sprite Art ID (fallback procedural)
    int impactRingArtId = 608;              // Ground Bagua thunder impact ring Art ID (fallback procedural)
    int shieldAuraArtId = 609;              // Geukseong electric shield aura Art ID (fallback procedural)
    int geukseongShieldHp = 90;             // Geukseong mastery bonus shield HP
    float geukseongBuffDuration = 6.5f;     // Geukseong electric shield + buff duration
    float geukseongAtkMult = 1.25f;         // Geukseong bonus ATK multiplier
    float geukseongSpeedMult = 1.15f;       // Geukseong bonus speed multiplier
    float branchOffset = 52.0f;             // Spatial offset for 2-direction / 4-direction mastery thunder branches
    float screenFlashSec = 0.11f;           // Brief sumi-e lightning screen flash duration on main bolt impact

    std::vector<SkillEffectSpec> onHitEffects;
    std::vector<SkillEffectSpec> onExplodeEffects;
};

struct SkillSpec {
    std::string id;
    std::string name;
    std::string description;
    SkillSchool school = SkillSchool::Martial;
    SkillKind kind = SkillKind::Active;
    PassiveTrigger passiveTrigger = PassiveTrigger::None;
    float passiveThreshold = 0.35f; // Used by OnLowHp (0.0..1.0)
    float passiveChance = 100.0f;   // 0..100% chance for conditional triggers
    std::unordered_map<std::string, float> passiveBonusStats; // Used by Always-on passives
    int iconArtId = 602;
    SkillCostType costType = SkillCostType::Mp;
    int costAmount = 0;
    std::vector<SkillCostEntry> costs;       // Simultaneous multi-cost entries (e.g. MP + HP + Cast)
    float castTime = 0.0f;                   // Casting / channeling duration in seconds (0 = instant)
    std::string castAnim;                    // "" | "meditate" | "dosul"
    int castAnimArtId = 0;                   // Optional explicit sprite sheet Art ID override during cast
    std::string castFxStyle = "qi_gather";   // "qi_gather" | "dosul_circle" | "charge_aura"
    Color castFxColor{105, 222, 245, 225};   // Animated casting FX color
    bool castCancelOnStun = true;            // Interrupts cast & cancels skill when stunned
    bool castMoveLocked = true;              // Locks movement/attack during cast
    float cooldown = 3.0f;
    int unlockLevel = 1;
    std::string castGlyph; // Optional Hanja/Hangul glyph shown inside circular Dosul halo behind player
    std::string castChantId;       // Optional ID in data/dosul_chants.json (ring & vertical Hanja chants)
    int castTalismanArtId = 0;     // Optional 4-frame vertical talisman scroll Art ID (e.g. 606 Budu/Busin/Bugak)
    std::string castSfxId;         // Optional explicit SFX on cast start (e.g. sfx_thunder_rite_cast)
    std::string sealSfxId;         // Optional explicit SFX near cast release (e.g. sfx_thunder_rite_seal)
    std::string execSfxId;         // Optional explicit SFX on skill execution (e.g. sfx_thunder_rite_strike)
    Color castHaloColor{218, 176, 78, 255};
    Color castGlyphColor{238, 66, 44, 255};
    float castHaloDuration = 0.75f;
    std::string basePassiveId;             // Foundation passive skill that slowly gains mastery when this active skill is cast
    float masteryGainPerCast = 8.0f;       // Mastery % gained by this skill per cast (0..100%)
    float passiveMasteryGainPerCast = 2.0f;// Slower mastery % gained by basePassiveId per cast
    std::vector<SkillEffectSpec> effects;

    float GetTotalCostAmount(SkillCostType type) const {
        if (!costs.empty()) {
            float total = 0.0f;
            for (const auto& c : costs) {
                if (c.type == type && c.amount > 0.0f) {
                    total += c.amount;
                }
            }
            if (total > 0.0f || type != SkillCostType::Cast) {
                return total;
            }
        }
        if (type == SkillCostType::Cast) {
            if (castTime > 0.0f) return castTime;
            if (costType == SkillCostType::Cast) {
                return (costAmount > 0) ? static_cast<float>(costAmount) : 1.5f;
            }
            return 0.0f;
        }
        if (costType == type && costAmount > 0) {
            return static_cast<float>(costAmount);
        }
        return 0.0f;
    }

    float GetEffectiveCastTime() const {
        float fromCosts = 0.0f;
        for (const auto& c : costs) {
            if (c.type == SkillCostType::Cast && c.amount > 0.0f) {
                fromCosts += c.amount;
            }
        }
        if (fromCosts > 0.0f) return fromCosts;
        if (castTime > 0.0f) return castTime;
        if (costType == SkillCostType::Cast) {
            return (costAmount > 0) ? static_cast<float>(costAmount) : 1.5f;
        }
        return 0.0f;
    }
};

struct ActiveSkillCastState {
    bool active = false;
    std::string skillId;
    int slotIndex = -1; // >=0 active slot, -1 direct cast, -2 gyeonggong
    float elapsed = 0.0f;
    float duration = 0.0f;
    bool ignoreCooldown = false;
    bool sealSfxPlayed = false;
};

struct SkillMasteryState {
    int tier = 1;            // 1..12 (1성..12성 대성), 13 = 극성 (Geukseong)
    float masteryPct = 0.0f; // 0.0..100.0%
    int peakTrialStage = 0;  // Highest Mindscape mirror-self stage cleared for this skill
    int totalTrialWins = 0;
};

struct SystemBreakthroughQuest {
    std::string questId;
    std::string skillId;
    int fromTier = 1;
    int toTier = 2;
    bool isGeukseong = false;
    bool banPlayerDosul = false; // Martial 12성(대성)->극성: player Dosul banned, mirror can still cast Dosul
    bool requiresKarma = false;  // Dosul 12성(대성)->극성: requires goodKarma + evilKarma >= karmaRequired
    int karmaRequired = 100;
};

struct SkillSystemConfig {
    int defaultEquipSlots = 3;
    int maxEquipSlots = 10;
    int slotExpandGoldCost = 100;
    int maxNormalTier = 12;                // 12성 (대성)
    int geukseongTier = 13;                // 극성
    int dosulGeukseongKarmaRequired = 100; // 선업 + 악업 합계 요구치
    float tierBonusPctPerTier = 6.0f;      // +6% skill performance per tier above 1성
    float peakStageBonusPct = 4.0f;        // +4% extra skill performance per Mindscape peak stage
    std::vector<std::string> defaultEquipped;
    std::string defaultGyeonggong;
};

struct SkillExecContext {
    Vector2 origin{0.0f, 0.0f};
    Vector2 direction{0.0f, 1.0f};
    int casterAtk = 16;
    float dosulEffectMult = 1.0f; // Scales Dosul heal/shield power from special stat Doryeok
    bool fromPlayer = true;
    int hitMonsterId = -1;
    bool hitBoss = false;
    std::string skillId;          // Source skill ID (for mastery-tier branching like Thunder Rite)
    int masteryTier = 1;          // 1..12 normal, 13 = Geukseong
    int casterGoodKarma = 0;      // Player goodKarma for karma-scaled sacred Dosul effects
    std::string execSfxId;        // Optional per-skill execution SFX override
};

struct StatusEffectState {
    float stunTimer = 0.0f;
    int shieldHp = 0;
    int shieldMaxHp = 0;
    float shieldTimer = 0.0f;
    float electricShieldTimer = 0.0f; // Geukseong Thunder Rite crackling electric shield aura timer
    int electricShieldArtId = 609;
    float atkBuffMult = 1.0f;
    float speedBuffMult = 1.0f;
    float buffTimer = 0.0f;

    bool IsStunned() const { return stunTimer > 0.0f; }

    void Update(float dt) {
        if (stunTimer > 0.0f) {
            stunTimer = (stunTimer > dt) ? (stunTimer - dt) : 0.0f;
        }
        if (electricShieldTimer > 0.0f) {
            electricShieldTimer = (electricShieldTimer > dt) ? (electricShieldTimer - dt) : 0.0f;
        }
        if (shieldTimer > 0.0f) {
            shieldTimer -= dt;
            if (shieldTimer <= 0.0f) {
                shieldTimer = 0.0f;
                shieldHp = 0;
                shieldMaxHp = 0;
                electricShieldTimer = 0.0f;
            }
        }
        if (buffTimer > 0.0f) {
            buffTimer -= dt;
            if (buffTimer <= 0.0f) {
                buffTimer = 0.0f;
                atkBuffMult = 1.0f;
                speedBuffMult = 1.0f;
            }
        }
    }

    void Clear() {
        stunTimer = 0.0f;
        shieldHp = 0;
        shieldMaxHp = 0;
        shieldTimer = 0.0f;
        electricShieldTimer = 0.0f;
        atkBuffMult = 1.0f;
        speedBuffMult = 1.0f;
        buffTimer = 0.0f;
    }
};

struct KeyBindingEntry {
    InputAction action = InputAction::MoveUp;
    std::string actionId;
    std::string labelKey;
    int primaryKey = 0;
    int secondaryKey = 0;
};

// ---------------- Data Spec Structs (Loaded from JSON) ----------------

struct TileSpec {
    int id = 0;
    std::string key;
    std::string name;
    int artId = 0;
    bool walkable = true;
    std::string special; // "none", "solid", "water", "lava", "heal", "portal"
    std::string conceptDesc;
};

enum class PrimaryStat {
    Strength = 0,
    Agility,
    Intelligence,
    Luck
};

struct ItemVisualSpec {
    // Armor palette-swap colors (remaps base blue dopo & crimson sash across all player animations)
    bool hasPaletteSwap = false;
    Color robeMid{52, 104, 178, 255};
    Color robeHi{94, 152, 224, 255};
    Color robeDark{32, 68, 128, 255};
    Color sashColor{188, 42, 48, 255};

    // Optional subtle equipment aura around player
    bool hasAura = false;
    Color auraColor{0, 0, 0, 0};

    // Weapon 2D hand-socket sprite attachment & melee slash tint
    int weaponArtId = 0; // 0 falls back to ItemSpec::artId for Weapon items
    float weaponScale = 0.70f;
    bool hasSlashTint = false;
    Color slashTint{220, 245, 255, 240};
    bool hasWeaponGlow = false;
    Color weaponGlowColor{0, 0, 0, 0};
};

struct ItemSpec {
    std::string id;
    std::string name;
    ItemType type = ItemType::Consumable;
    int price = 0;
    int healHp = 0;
    int atkBonus = 0;
    int defBonus = 0;
    int hpBonus = 0;
    bool passiveRelic = false;
    std::unordered_map<std::string, float> bonusStats;
    int artId = 0;
    std::string useSkillId; // Optional: consumable item casts this skill (e.g. "dosul_disguise") without needing unlock/cost
    std::string description;
    ItemVisualSpec visual;
};

struct WeaponSocketFrame {
    float x = 48.0f;       // Pixel X inside source sprite cell (0..frameWidth)
    float y = 62.4f;       // Pixel Y inside source sprite cell (0..frameHeight)
    float angleDeg = 0.0f; // Weapon aim angle in degrees (before +45 deg hilt diagonal offset)
    bool drawBehind = false;
};

struct WeaponSocketSheet {
    int artId = 0;
    std::string name;
    int frameWidth = 96;
    int frameHeight = 96;
    int frames = 4;
    int directions = 8;
    std::array<std::array<WeaponSocketFrame, 4>, 8> sockets{};
    std::array<std::array<bool, 4>, 8> hasFrame{};
};

struct PlayerAnimSpec {
    int idleArtId = 101;
    int walkArtId = 102;
    int attackArtId = 103;      // 공격 1타 / 순수 동작 (Pure Slash)
    int attackKiArtId = 105;    // 공격 2타 / 검기 포함 (Ki Slash)
    int attackDrawArtId = 106;  // 공격 3타 / 발도 검기 (Draw Cleave)
    int rollArtId = 104;
    int dosulArtId = 107;                // 도술 시전 모션 (Two-finger Taoist mudra cast)
    int meditateArtId = 108;             // 운기조식 기본 가부좌 명상 (v1_A)
    int meditateBreakthroughArtId = 109; // 운기조식 10할 돌파 대기 상태 (v1_B)
    int meditateGeukseongArtId = 110;    // 운기조식 대성->극성 도달 상태 (v1_C)
    int thunderRiteArtId = 111;          // 구천뇌법 존상·뇌국결 시전 8방향 시트 (fallback -> dosulArtId 107)
    int frameWidth = 48;
    int frameHeight = 48;
    float renderWidth = 48.0f;  // World-space display size (decoupled from source texture pixel resolution)
    float renderHeight = 48.0f;
    int framesPerRow = 4;
    int directions = 8;
    float idleFps = 4.5f;
    float walkFps = 10.0f;
    float attackFps = 15.0f;
    float rollFps = 13.5f;
    float dosulFps = 10.5f;
    float dosulDuration = 0.38f;
    float meditateFps = 5.0f;
};

struct StartItemEntry {
    std::string itemId;
    int count = 1;
};

struct PlayerSpec {
    std::string name;
    std::string startMap = "town";
    int startTileX = 11;
    int startTileY = 13;
    int startLevel = 1;
    int maxLevel = 10;
    int baseMaxHp = 120;
    int baseMaxMp = 100;
    int baseMaxEnergy = 100;
    int baseAtk = 16;
    int baseDef = 4;
    int hpPerLevel = 25;
    int mpPerLevel = 15;
    int energyPerLevel = 10;
    float mpRegenPerSec = 5.5f;
    float energyRegenPerSec = 18.0f;
    int atkPerLevel = 4;
    int defPerLevel = 2;
    int baseStr = 5;
    int baseAgi = 5;
    int baseInt = 5;
    int baseLuk = 5;
    int baseDoryeok = 0;                     // Special stat: cannot be raised via level-up stat points
    int doryeokEnergyPerPoint = 15;          // +Max Energy (기력) per 1 Doryeok
    float doryeokDosulPowerPctPerPoint = 8.0f; // +% Dosul power per 1 Doryeok
    int startStatPoints = 3;
    int statPointsPerLevel = 5;
    float moveSpeed = 145.0f;
    float dashSpeed = 390.0f;
    float dashDuration = 0.22f;
    float dashCooldown = 1.6f;
    float attackRange = 46.0f;
    float attackCooldown = 0.34f;
    float attackDuration = 0.26f;
    std::string skillName;
    float skillRadius = 72.0f;
    float skillMultiplier = 1.85f;
    float skillCooldown = 3.8f;
    int startGold = 60;
    std::vector<StartItemEntry> startItems;
    PlayerAnimSpec anim;
};

struct LootDropEntry {
    std::string itemId;
    float chance = 0.25f; // 0.0 .. 1.0
    int minCount = 1;
    int maxCount = 1;
};

struct WorldLootDrop {
    int instanceId = 0;
    std::string itemId;
    int count = 1;
    Vector2 pos{0.0f, 0.0f};
    Vector2 vel{0.0f, 0.0f};
    float bobTimer = 0.0f;
    float lifetime = 90.0f;
    float pickupDelay = 0.28f;
};

struct MonsterSpec {
    std::string id;
    std::string name;
    int maxHp = 50;
    int atk = 10;
    int def = 2;
    float moveSpeed = 65.0f;
    float detectRange = 160.0f;
    float attackRange = 30.0f;
    float attackCooldown = 1.2f;
    int expReward = 30;
    int goldReward = 20;
    float respawnTime = 12.0f;
    int artId = 201;
    int frameSize = 40;
    float renderSize = 40.0f;
    int frames = 4;
    bool ranged = false;

    // Stealth Guard / Alert Propagation fields ("monster", "guard", "captain")
    std::string aiRole = "monster";
    float visionRange = 135.0f;
    float visionAngleDeg = 72.0f;
    float relayRange = 190.0f;      // Max inter-guard distance to relay enemy sighting
    std::string alertEventId;       // Event fired when alert reaches a "captain"

    // Preemptive Aggression Disposition (data-driven)
    bool defaultAggressive = true;  // true: preemptively chases/attacks on sight; false: peaceful/non-hostile until triggered or provoked
    std::string aggroTriggerFlag;   // Optional world trigger flag (e.g. "hanyang_curfew_alert") that shifts this monster into Aggressive state

    // Named / Unique Monster Persistence (defeat recorded permanently in world save & retroactively clears quests)
    bool isNamed = false;

    // Level & Distinct Stat Archetype Profile (balanced per-region via Designer Tool)
    int level = 1;
    std::string archetype = "balanced"; // "bruiser", "agile", "mystic", "tank", "balanced"
    int statStr = 5;
    int statAgi = 5;
    int statInt = 5;
    int statLuk = 5;
    float critChancePct = 5.0f;
    float evasionPct = 0.0f;
    std::vector<LootDropEntry> dropTable;
};

// Discrete RL MDP Action Space & Atomic Boss Behavior Tree definitions
enum class BossActionId : int {
    IdleReposition = 0,
    ChaseAStar     = 1,
    MeleeSlam      = 2,
    FireballRing   = 3,
    AoeTelegraph   = 4,
    ChargeDash     = 5,
    SummonMinions  = 6,
    EnrageRoar     = 7,
    Count          = 8
};

struct BossObservation {
    static constexpr int kDim = 24;
    // [0] hp_ratio, [1] enraged, [2] dist_norm, [3] dir_x, [4] dir_y,
    // [5] player_hp_ratio, [6] player_attacking, [7] player_dosul_cast,
    // [8] cd_melee, [9] cd_fireball, [10] cd_aoe, [11] cd_charge,
    // [12] cd_summon_ready, [13] can_enrage_roar,
    // [14] proj_dx, [15] proj_dy, [16] proj_proximity, [17] proj_approaching,
    // [18] zone_urgency, [19] zone_in_danger,
    // [20] wall_n, [21] wall_s, [22] wall_w, [23] wall_e
    std::array<float, kDim> features{};
};

struct BossBTNode {
    std::string type = "action";    // "selector", "sequence", "condition", "action"
    std::string name;
    std::string condKey;            // "hp_below", "hp_above", "dist_below", "dist_above", "enraged", "not_enraged", "cd_ready", "player_casting"
    float threshold = 0.5f;
    BossActionId actionId = BossActionId::ChaseAStar;
    float cooldown = 2.0f;
    float powerMult = 1.0f;
    int count = 8;
    float speed = 155.0f;
    float radius = 54.0f;
    float telegraphSec = 1.0f;
    std::string summonMonsterId;
    std::vector<BossBTNode> children;
};

struct BossSpec {
    std::string id;
    std::string name;
    std::string title;
    int maxHp = 750;
    int atk = 30;
    int def = 9;
    float moveSpeed = 76.0f;
    float enrageSpeed = 106.0f;
    float enrageHpRatio = 0.5f;
    float attackRange = 52.0f;
    float attackCooldown = 1.15f;
    float fireballCooldown = 4.0f;
    int fireballCountP1 = 8;
    int fireballCountP2 = 12;
    float fireballSpeed = 155.0f;
    float aoeCooldown = 5.2f;
    float aoeRadius = 54.0f;
    float aoeTelegraph = 1.15f;
    float chargeCooldown = 6.5f;
    float chargeSpeed = 310.0f;
    int expReward = 500;
    int goldReward = 500;
    std::string dropItemId;
    std::vector<LootDropEntry> dropTable;
    int artId = 301;
    int frameSize = 80;
    float renderSize = 80.0f;
    int frames = 4;
    bool hasBehaviorTree = false;
    BossBTNode behaviorTree;
    std::string rlModelPath; // Optional pure C++ MLP weights JSON (e.g. data/rl_models/boss_dokkaebi_king.json)
};

struct NpcSpec {
    std::string id;
    std::string name;
    std::string role; // "quest", "shop", "healer", "blacksmith", "innkeeper", "dosa"
    std::string mapId;
    int tileX = 0;
    int tileY = 0;
    int artId = 401;
    int frameSize = 40;
    float renderSize = 40.0f;
    int frames = 4;
    std::string greeting;
    std::vector<std::string> shopItems;
};

struct DialogueLineSpec {
    std::string speaker;     // Speaker display name (e.g. "윤서진", "$PLAYER")
    int portraitArtId = 0;   // Art ID for portrait (0 = auto-resolve: player 101 or NPC artId)
    std::string text;        // Dialogue line text
};

struct DialogueReplyChoiceSpec {
    std::string label;                       // Player response choice text
    std::vector<DialogueLineSpec> replyTurns; // Follow-up lines inserted when chosen
};

struct DialogueTurnSpec {
    std::string speaker;     // Speaker display name (e.g. "윤서진", "$PLAYER")
    int portraitArtId = 0;   // Art ID for portrait (0 = auto-resolve: player 101 or NPC artId)
    std::string text;        // Dialogue line text
    std::vector<DialogueReplyChoiceSpec> choices; // Optional interactive player response choices
};

struct QuestObjectiveSpec {
    std::string type = "kill"; // "kill", "talk", "gather", "deliver", "stealth", "puzzle", "escort", "clue"
    std::string targetId;
    std::string targetName;
    int requiredCount = 1;
    std::string altKillTargetId; // For "stealth": if spotted & relayed to captain, defeating this ID completes the branch
    std::string alertEventId;    // Links "stealth" objective to a captain alert event
    std::string talkPrompt;      // Optional selectable topic question shown in NPC dialogue choice hub
    std::vector<DialogueTurnSpec> talkTurns; // Optional multi-turn dialogue played when interacting with a "talk" target NPC
    std::string rewardItemId;    // Optional immediate item gift awarded upon completing this objective
    int rewardItemCount = 0;
};

struct QuestChoiceSpec {
    std::string id;
    std::string label;
    std::string resultText;
    int goodKarmaDelta = 0;
    int evilKarmaDelta = 0;
    int bonusGold = 0;
};

struct QuestSpec {
    std::string id;
    std::string title;
    std::string description;
    std::string prereqQuestId;
    std::string giverNpcId;
    std::string turnInNpcId;   // Optional separate turn-in NPC (empty -> defaults to giverNpcId)
    bool autoComplete = false; // If true, auto-completes immediately when all objectives finish
    bool systemIssued = false; // True for NPC-less system quests
    const std::string& GetTurnInNpcId() const { return turnInNpcId.empty() ? giverNpcId : turnInNpcId; }
    std::vector<QuestObjectiveSpec> objectives;
    int rewardGold = 0;
    int rewardExp = 0;
    std::string rewardItemId;
    int rewardItemCount = 0;
    int rewardStatPoints = 0;
    std::unordered_map<std::string, float> rewardBonusStats;
    std::vector<QuestChoiceSpec> choices; // Moral resolution choices (선업/악업 분기)
    std::string dialogueOffer;
    std::string dialogueProgress;
    std::string dialogueComplete;
    std::vector<DialogueTurnSpec> dialogueOfferTurns;
    std::vector<DialogueTurnSpec> dialogueProgressTurns;
    std::vector<DialogueTurnSpec> dialogueCompleteTurns;
    std::string onAcceptWorldFlag;   // Optional world trigger flag activated when accepting this quest
    std::string onCompleteWorldFlag; // Optional world trigger flag activated when completing this quest
    std::string worldFlagToastKey;   // Optional strings.json toast key shown when world flag is newly triggered
};

struct WarpSpec {
    int tileX = 0;
    int tileY = 0;
    std::string targetMap;
    int targetTileX = 0;
    int targetTileY = 0;
    std::string label;
    bool interactOnly = false; // If true, requires Interact key ([E]) instead of automatic step-in warp
    std::string blockOnAlertEvent;        // Optional stealth alert event ID that seals this warp
    std::string blockUntilQuestCompleted; // Optional quest ID whose completion lifts the seal (or gates warp if alert empty)
    std::string blockToastKey;            // Optional strings.json toast key shown when blocked
};

struct MonsterSpawnSpec {
    std::string monsterId;
    int tileX = 0;
    int tileY = 0;
    std::vector<Vector2> patrolTiles; // Optional ordered patrol waypoints (in tile coords)
    Vector2 initialFacing{0.0f, 1.0f};
};

struct MapInteractableSpec {
    std::string id;
    std::string kind = "puzzle_node"; // "prop" (decorative/collidable), "puzzle_node", "stealth_goal", "clue", "escort_start", "escort_goal"
    std::string groupId;
    std::string label;
    std::string inspectText;
    int tileX = 0;
    int tileY = 0;
    int orderIndex = 0;     // 1..N for ordered sequence puzzles, 0 for unordered
    int totalInGroup = 1;
    std::string questTargetId;
    Color accentColor{235, 195, 95, 255};

    // Map Object / Prop Sprite & Collision extensions (supports oversized non-square Y-sorted props!)
    int artId = 0;              // 0 = vector marker fallback, >0 = PNG sprite from art_mapping.txt (e.g. props 701..799)
    int litArtId = 0;           // Optional sprite swap after activation/ignition (0 = keep artId + glow)
    int frames = 1;             // Horizontal frame count for animated props (1 = static PNG)
    float renderW = 48.0f;      // World display width in px (non-square supported)
    float renderH = 48.0f;      // World display height in px (non-square supported)
    float pivotYRatio = 0.85f;  // Base/feet anchor ratio [0..1] used for Y-sorting & collision center
    float collisionRadius = 0.0f; // >0 blocks entity movement around base while allowing walking behind tall tops
    bool ySort = true;          // If true & artId > 0, sorted by base Y with player/NPCs/monsters
    bool showLabel = true;      // Defaults false for kind=="prop", true for interactive objects
};

struct BossSpawnSpec {
    bool hasBoss = false;
    std::string bossId;
    int tileX = 0;
    int tileY = 0;
};

struct MapRegionSpec {
    std::string id;
    std::string name;
    std::string type = "field"; // "town", "field", "boss"
    bool safeZone = false;
    int expectedLevel = 1; // Regional expected average player/monster level (used by Designer Tool balance engine)
    Color ambientTint = WHITE;
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;

    bool ContainsTile(int tx, int ty) const {
        return tx >= x && tx < x + width && ty >= y && ty < y + height;
    }
};

struct WorldMapPinSpec {
    bool show = false;
    float x = 0.5f;             // Normalized [0..1] longitude on Korean Peninsula canvas
    float y = 0.5f;             // Normalized [0..1] latitude on Korean Peninsula canvas
    int order = 0;              // Main journey order (1..8, 0 for side/dungeon maps)
    std::string province;       // e.g. "한성부", "강원도", "함경도 갑산부"
    std::string subtitle;       // Short regional flavor note
    std::string parentMapId;    // For interior maps, resolves player pin to parent overworld map
};

struct MapSpec {
    std::string id;
    std::string name;
    std::string type; // "town", "field", "boss"
    std::string txtPath;
    bool safeZone = false;
    int expectedLevel = 1; // Regional expected average player/monster level (used by Designer Tool balance engine)
    Color ambientTint = WHITE;
    WorldMapPinSpec worldMap;
    std::vector<MapRegionSpec> regions;
    std::vector<WarpSpec> warps;
    std::vector<MonsterSpawnSpec> monsterSpawns;
    std::vector<MapInteractableSpec> interactables;
    BossSpawnSpec bossSpawn;
};

// ---------------- Data-Driven UI Layout Specs (data/ui_layout.json) ----------------

struct LobbyElementSpec {
    std::string id;
    std::string label;
    std::string type;   // "sprite", "text", "guide_card", "button", "panel"
    std::string action; // e.g. "start_game"
    bool visible = true;
    float x = 0.0f;
    float y = 0.0f;
    float width = 100.0f;
    float height = 40.0f;
    int artId = 0;
    int frameW = 0;
    int frameH = 0;
    std::string textKey;
    std::string text; // Optional direct text override
    std::vector<std::string> textKeys;
    float fontSize = 18.0f;
    std::string align = "center"; // "left", "center", "right"
    Color color = WHITE;
    Color bgColor = Color{15, 18, 28, 210};
    Color hoverColor = Color{185, 65, 55, 255};
    Color borderColor = Color{160, 140, 95, 200};
};

struct LobbyLayoutSpec {
    Color bgTopColor = Color{18, 22, 34, 255};
    Color bgBottomColor = Color{38, 20, 26, 255};
    std::vector<LobbyElementSpec> elements;
};

struct HudWidgetSpec {
    std::string id;
    std::string label;
    std::string group = "hud"; // "hud" or "popup"
    bool visible = true;
    float x = 0.0f;
    float y = 0.0f;
    float width = 200.0f;
    float height = 100.0f;
    Color bgColor = Color{14, 16, 24, 215};
    Color borderColor = Color{130, 118, 92, 220};
    Color accentColor = GOLD;
    float cellSize = 5.0f; // used by minimap
};

struct UILayoutSpec {
    int refWidth = 1280;
    int refHeight = 720;
    LobbyLayoutSpec lobby;
    std::vector<HudWidgetSpec> hudWidgets;
    std::unordered_map<std::string, size_t> hudWidgetIndex;
};

// ---------------- Audio / Dynamic BGM Routing Specs (data/audio.json) ----------------

struct AudioDefaultsSpec {
    float masterVolume = 0.8f;
    float bgmVolume = 0.7f;
    float sfxVolume = 0.85f;
    float uiSfxVolume = 0.85f;
    float bgmFadeSec = 0.0f;
};

struct AudioTrackSpec {
    std::string id;
    std::string category = "bgm";       // "bgm", "sfx", "ambient"
    std::string koreanName;
    std::string filename;
    std::string path;
    std::string format = "ogg";
    float volume = 0.8f;
    bool loop = true;
    std::string targetType = "unassigned"; // "unassigned", "map", "state", "boss", "combat", "cutscene", "ui"
    std::vector<std::string> targetIds;
    std::string description;

    // Optional SFX / UI playback controls (preserved from GameAudioForge jangbaek_audio_v1)
    std::string bus;                    // "bgm", "sfx", "ui", "ambience"
    std::string variantOf;              // Shared SFX group ID (e.g. "sfx_sword_slash", "sfx_hit_flesh")
    float pitchMin = 1.0f;
    float pitchMax = 1.0f;
    float cooldownSec = 0.0f;
    int maxVoices = 4;
};

struct AudioRoutingRuleSpec {
    std::string id;
    std::string label;
    int priority = 50;
    std::string condition = "map_default"; // "captain_alerted", "guard_chasing", "world_flag", "world_flag_absent", "boss_active", "screen", "map_default"
    std::string screen = "playing";        // "playing", "title", "gameover", "victory", "any"
    std::vector<std::string> mapIds;       // Empty = applies to any map
    std::string worldFlag;                 // Required/checked world flag (e.g. "hanyang_curfew_alert")
    std::string targetMonsterId;           // Optional captain/boss ID (e.g. "hanyang_podu_captain")
    std::string trackId;                   // Empty = explicit silence
    float transitionSec = 0.0f;            // 0.0 = instant zero-delay switch; > 0 = parallel crossfade
    bool enabled = true;
    std::string description;
};

struct AudioConfigSpec {
    AudioDefaultsSpec defaults;
    std::vector<AudioTrackSpec> tracks;
    std::vector<AudioRoutingRuleSpec> routing; // Kept sorted by priority descending
};

struct AudioBgmDecision {
    std::string ruleId;
    std::string trackId;
    float transitionSec = 0.0f;
};

// ---------------- Runtime Entity & Effect Structs ----------------

struct PlayerDisguiseState {
    bool active = false;
    std::string targetName;
    std::string sourceKind; // "monster", "npc", "prop"
    int artId = 0;
    int frameW = 48;
    int frameH = 48;
    int frames = 1;
    float renderW = 48.0f;
    float renderH = 48.0f;
    float pivotYRatio = 0.72f;
    float moveSpeed = 62.0f; // Inherits target's moveSpeed, or slow fallback speed for stationary objects
    float timer = 0.0f;
    float duration = 18.0f;
    float animTimer = 0.0f;
    int animFrame = 0;
    bool facingLeft = false;

    void Clear() {
        *this = PlayerDisguiseState{};
    }
};

struct PlayerEntity {
    std::string name;
    Vector2 pos{0.0f, 0.0f};
    Vector2 facingVec{0.0f, 1.0f};
    Direction8 dir = Direction8::Down;
    AnimState animState = AnimState::Idle;
    float animTimer = 0.0f;
    int animFrame = 0;

    int level = 1;
    int exp = 0;
    int hp = 120;
    int maxHp = 120;
    float mp = 100.0f;
    int maxMp = 100;
    float energy = 100.0f;
    int maxEnergy = 100;
    int atk = 16;
    int def = 4;

    // 4 Primary Stats (base invested + total including equipment/quest bonuses)
    int baseStr = 5;
    int baseAgi = 5;
    int baseInt = 5;
    int baseLuk = 5;
    int totalStr = 5;
    int totalAgi = 5;
    int totalInt = 5;
    int totalLuk = 5;
    int statPoints = 0;

    // Special Stat: 도력 (道力) — cannot be allocated with level-up points; gained via story/quests/relics
    int baseDoryeok = 0;
    int totalDoryeok = 0;

    // Karma System (업 시스템): unlocked alongside Dosul; goodKarma + evilKarma gates Dosul Geukseong breakthrough
    bool karmaUnlocked = false;
    int goodKarma = 0; // 선업 (善業)
    int evilKarma = 0; // 악업 (惡業)

    // Permanent additional stats gained from quests / special content
    std::unordered_map<std::string, float> permanentBonusStats;

    // Derived combat & additional stats (primary scaling + permanent + equipment/relic bonuses)
    float critChancePct = 5.0f;
    float critDamageMult = 1.5f;
    float evasionPct = 0.0f;
    float lifestealPct = 0.0f;
    float skillPowerMult = 1.0f;
    float dosulPowerMult = 1.0f;
    float goldBonusPct = 0.0f;
    float moveSpeedMult = 1.0f;
    float mpRegenPerSec = 1.2f;
    float energyRegenPerSec = 1.5f;
    int armorPen = 0;

    StatusEffectState status;

    float invulnTimer = 0.0f;
    float hitFlashTimer = 0.0f;

    float attackTimer = 0.0f;
    float attackCooldownTimer = 0.0f;
    bool attackHitApplied = false;

    float skillCooldownTimer = 0.0f;
    float dashTimer = 0.0f;
    float dashDurationTotal = 0.30f;
    float dashCooldownTimer = 0.0f;
    float dashSpeed = 235.0f;
    bool dashIsRoll = false;
    Vector2 dashDir{0.0f, 1.0f};
    int attackComboStep = 0;            // 0: 순수 동작(103), 1: 검기 포함(105), 2: 발도 검기(106)
    float attackComboWindowTimer = 0.0f;

    // Dosul cast animation & dynamic behind-character circular glyph halo FX
    float dosulCastTimer = 0.0f;
    float dosulCastDurationTotal = 0.38f;
    float dosulHaloTimer = 0.0f;
    float dosulHaloDurationTotal = 0.75f;
    std::string dosulHaloGlyph;
    Color dosulHaloColor{218, 176, 78, 255};
    Color dosulGlyphColor{238, 66, 44, 255};

    float warpCooldownTimer = 0.0f;
    float fountainHealTimer = 0.0f;
    float radius = 11.0f;
    PlayerDisguiseState disguise;
};

struct NpcEntity {
    std::string specId;
    Vector2 pos{0.0f, 0.0f};
    float animTimer = 0.0f;
    int animFrame = 0;
    float radius = 13.0f;
};

enum class GuardAlertState : int {
    Patrol = 0,
    Suspicious,
    Alerted,
    Combat
};

enum class MonsterAggroState : int {
    Passive = 0,    // Non-hostile: patrols peacefully, does not preemptively spot/chase/attack
    Aggressive = 1  // Preemptive hostile: actively detects, chases, attacks, and relays guard alerts
};

struct GuardRelayPulse {
    Vector2 from{0.0f, 0.0f};
    Vector2 to{0.0f, 0.0f};
    float timer = 0.0f;
};

struct EscortMissionState {
    bool active = false;
    bool defendingPoint = false; // false: Follow-player move escort; true: Hold & defend fixed point
    std::string groupId;
    std::string questTargetId;
    std::string allyName;
    Vector2 allyPos{0.0f, 0.0f};
    Vector2 goalPos{0.0f, 0.0f};
    int allyHp = 160;
    int allyMaxHp = 160;
    float defendTimer = 0.0f;
    float defendDuration = 8.0f;
};

struct MonsterEntity {
    int instanceId = 0;
    std::string specId;
    Vector2 spawnPos{0.0f, 0.0f};
    Vector2 pos{0.0f, 0.0f};
    Vector2 knockbackVel{0.0f, 0.0f};
    Vector2 patrolTarget{0.0f, 0.0f};
    float patrolWaitTimer = 0.0f;
    std::vector<Vector2> path;
    float repathTimer = 0.0f;

    // Guard vision / alert relay & preemptive aggression runtime state
    Vector2 facingDir{0.0f, 1.0f};
    MonsterAggroState aggroState = MonsterAggroState::Aggressive;
    bool provokedByPlayer = false;
    GuardAlertState alertState = GuardAlertState::Patrol;
    float suspicionTimer = 0.0f;
    bool alertRelayed = false;
    std::vector<Vector2> patrolWaypoints;
    size_t patrolWaypointIdx = 0;

    bool IsAggressive() const { return aggroState == MonsterAggroState::Aggressive; }

    int hp = 50;
    int maxHp = 50;
    bool alive = true;
    float respawnTimer = 0.0f;
    float attackCooldownTimer = 0.0f;
    float hitFlashTimer = 0.0f;
    float animTimer = 0.0f;
    int animFrame = 0;
    bool facingLeft = false;
    float radius = 13.0f;
    StatusEffectState status;
};

struct BossEntity {
    bool active = false;
    std::string specId;
    Vector2 spawnPos{0.0f, 0.0f};
    Vector2 pos{0.0f, 0.0f};
    Vector2 knockbackVel{0.0f, 0.0f};
    std::vector<Vector2> path;
    float repathTimer = 0.0f;

    int hp = 750;
    int maxHp = 750;
    bool alive = false;
    bool defeatedOnce = false;
    bool enraged = false;

    float attackCooldownTimer = 0.0f;
    float fireballTimer = 2.5f;
    float aoeTimer = 4.0f;
    float chargeTimer = 5.5f;
    float chargeTelegraphTimer = 0.0f;
    float chargeActiveTimer = 0.0f;
    Vector2 chargeDir{0.0f, 1.0f};
    float fireballAngleOffset = 0.0f;

    // Atomic-action Behavior Tree & RL MDP state
    std::array<float, static_cast<size_t>(BossActionId::Count)> actionCooldowns{};
    float btDecisionTimer = 0.0f;
    BossActionId lastAction = BossActionId::ChaseAStar;
    float lastStepReward = 0.0f;
    int rlDecisionSteps = 0;
    int summonedCount = 0;

    float hitFlashTimer = 0.0f;
    float animTimer = 0.0f;
    int animFrame = 0;
    float radius = 26.0f;
    StatusEffectState status;
};

// ---------------- Mindscape Breakthrough Trial & RL-Ready Mirror-Self Types ----------------

enum class MirrorSelfActionId : int {
    IdleStrafe  = 0,
    ChaseMelee  = 1,
    MeleeSlash  = 2,
    DashEvade   = 3,
    CastSkill0  = 4,
    CastSkill1  = 5,
    CastSkill2  = 6,
    RetreatKite = 7,
    Count       = 8
};

struct MirrorSelfObservation {
    static constexpr int kDim = 30;
    // [0] self_hp, [1] self_mp, [2] self_en, [3] self_shield,
    // [4] opp_hp, [5] opp_mp, [6] opp_en,
    // [7] dist_norm, [8] dir_x, [9] dir_y,
    // [10] opp_attacking, [11] opp_dosul_casting,
    // [12] melee_ready, [13] dash_ready, [14] skill0_ready, [15] stage_or_level_norm,
    // [16] skill1_ready, [17] skill2_ready,
    // [18] proj_dx, [19] proj_dy, [20] proj_proximity, [21] proj_approaching,
    // [22] zone_dx, [23] zone_dy, [24] zone_urgency, [25] zone_in_danger,
    // [26] wall_n, [27] wall_s, [28] wall_w, [29] wall_e
    std::array<float, kDim> features{};
};

struct MirrorRLModelProfile {
    int stage = 1;                  // 1단계, 2단계, 3단계...
    int trainingEpisodes = 1000;    // RL training episodes count (학습 횟수)
    int eloRating = 1200;           // Quantified RL model skill rating (성적 수치화)
    float winRatePct = 55.0f;       // Evaluation win rate %
    float decisionInterval = 0.42f; // Faster decisions at higher stages
    float skillUsageProb = 0.45f;   // Smarter skill combos at higher stages
    float evadeProb = 0.25f;        // Smarter dodge reactions at higher stages
};

struct MirrorSelfEntity {
    bool active = false;
    bool alive = false;
    std::string displayName;
    Vector2 pos{0.0f, 0.0f};
    Vector2 facingVec{0.0f, 1.0f};
    Direction8 dir = Direction8::Down;
    AnimState animState = AnimState::Idle;
    float animTimer = 0.0f;
    int animFrame = 0;

    // Exact snapshot of player's current stats & skills
    int hp = 120;
    int maxHp = 120;
    float mp = 100.0f;
    int maxMp = 100;
    float energy = 100.0f;
    int maxEnergy = 100;
    int atk = 16;
    int def = 4;
    float moveSpeed = 145.0f;
    float critChancePct = 5.0f;
    float critDamageMult = 1.5f;
    float skillPowerMult = 1.0f;
    float dosulPowerMult = 1.0f;
    int totalDoryeok = 0;
    float radius = 12.0f;

    std::vector<std::string> equippedSkillIds;
    std::vector<float> skillCooldowns;
    bool canUseDosul = true;

    Vector2 knockbackVel{0.0f, 0.0f};
    float attackTimer = 0.0f;
    float attackCooldownTimer = 0.0f;
    float dashTimer = 0.0f;
    float dashCooldownTimer = 0.0f;
    Vector2 dashDir{0.0f, 1.0f};
    float dosulCastTimer = 0.0f;
    float dosulHaloTimer = 0.0f;
    float dosulHaloDurationTotal = 0.75f;
    std::string dosulHaloGlyph;
    Color dosulHaloColor{218, 176, 78, 255};
    Color dosulGlyphColor{238, 66, 44, 255};
    float hitFlashTimer = 0.0f;
    float invulnTimer = 0.0f;
    StatusEffectState status;

    MirrorRLModelProfile modelProfile;
    float decisionTimer = 0.0f;
    MirrorSelfActionId lastAction = MirrorSelfActionId::ChaseMelee;
    int rlDecisionSteps = 0;
    float lastStepReward = 0.0f;
    float strafeSign = 1.0f;
};

struct MindscapeTrialState {
    bool active = false;
    bool awaitingNextDecision = false;
    std::string targetSkillId;
    int fromTier = 1;
    int toTier = 2;
    bool isGeukseong = false;
    bool banPlayerDosul = false;
    int currentStage = 1;
    int highestStageCleared = 0;
    std::string returnMapId;
    Vector2 returnPos{0.0f, 0.0f};
};

struct Projectile {
    Vector2 pos{0.0f, 0.0f};
    Vector2 vel{0.0f, 0.0f};
    int damage = 15;
    float radius = 9.0f;
    float lifetime = 3.5f;
    bool fromPlayer = false;
    int artId = 603;
    float animTimer = 0.0f;
    int casterAtk = 0;
    std::vector<SkillEffectSpec> onHitEffects;
};

struct TelegraphZone {
    Vector2 pos{0.0f, 0.0f};
    float radius = 50.0f;
    float timer = 0.0f;
    float duration = 1.15f;
    int damage = 35;
    bool triggered = false;
    bool fromPlayer = false;
    int casterAtk = 0;
    std::vector<SkillEffectSpec> onExplodeEffects;
};

struct VisualEffect {
    Vector2 pos{0.0f, 0.0f};
    float rotationDeg = 0.0f;
    float scale = 1.0f;
    int artId = 601;
    int frames = 4;
    float timer = 0.0f;
    float duration = 0.28f;
    Color tint = WHITE;
};

struct FloatingText {
    Vector2 pos{0.0f, 0.0f};
    std::string text;
    Color color = WHITE;
    float timer = 0.0f;
    float duration = 0.85f;
    float fontSize = 18.0f;
};

struct InventorySlot {
    std::string itemId;
    int count = 0;
};

struct QuestProgress {
    std::string questId;
    QuestStatus status = QuestStatus::NotStarted;
    std::vector<int> counts;
};

inline Vector2 Direction8ToVector(Direction8 d) {
    constexpr float kDiag = 0.70710678f;
    switch (d) {
        case Direction8::Down:      return { 0.0f,  1.0f };
        case Direction8::DownLeft:  return { -kDiag, kDiag };
        case Direction8::Left:      return { -1.0f, 0.0f };
        case Direction8::UpLeft:    return { -kDiag, -kDiag };
        case Direction8::Up:        return { 0.0f, -1.0f };
        case Direction8::UpRight:   return {  kDiag, -kDiag };
        case Direction8::Right:     return {  1.0f, 0.0f };
        case Direction8::DownRight: return {  kDiag,  kDiag };
    }
    return { 0.0f, 1.0f };
}

inline Direction8 VectorToDirection8(float dx, float dy, Direction8 fallback) {
    if (dx == 0.0f && dy == 0.0f) return fallback;
    if (dx == 0.0f && dy > 0.0f) return Direction8::Down;
    if (dx < 0.0f && dy > 0.0f)  return Direction8::DownLeft;
    if (dx < 0.0f && dy == 0.0f) return Direction8::Left;
    if (dx < 0.0f && dy < 0.0f)  return Direction8::UpLeft;
    if (dx == 0.0f && dy < 0.0f) return Direction8::Up;
    if (dx > 0.0f && dy < 0.0f)  return Direction8::UpRight;
    if (dx > 0.0f && dy == 0.0f) return Direction8::Right;
    return Direction8::DownRight;
}

inline const char* Direction8Key(Direction8 d) {
    switch (d) {
        case Direction8::Down:      return "dir.down";
        case Direction8::DownLeft:  return "dir.down_left";
        case Direction8::Left:      return "dir.left";
        case Direction8::UpLeft:    return "dir.up_left";
        case Direction8::Up:        return "dir.up";
        case Direction8::UpRight:   return "dir.up_right";
        case Direction8::Right:     return "dir.right";
        case Direction8::DownRight: return "dir.down_right";
    }
    return "dir.down";
}

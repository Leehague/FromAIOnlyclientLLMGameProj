#pragma once

#include "core/IManager.h"
#include "core/RLPolicyModel.h"
#include "core/SpatialGrid.h"
#include "core/Types.h"
#include <functional>
#include <nlohmann/json.hpp>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// [Requirement 5, 7] Manages Player (8-dir movement & animation), NPCs, Field Monsters, and Boss Monster.
// Open-World Ready: Uniform SpatialGrid AOI (Active Bubble AI Sleep/Wake, Fast Neighbor Queries & Frustum Culling).
class EntityManager : public IManager {
public:
    static constexpr float kSpatialCellPx = 512.0f;       // 16x16 tiles per AOI sector
    static constexpr float kActiveBubbleRadiusPx = 768.0f; // ~24 tiles around player (AI wake radius)

    const char* GetName() const override { return "EntityManager"; }
    bool Init() override;
    void Update(float dt) override;
    void Render() override;
    void Shutdown() override;

    void ResetPlayerFromSpec(const std::string& customName = "");
    void SetPlayerName(const std::string& name);
    void RevivePlayerFull();
    void RecalculatePlayerStats();
    void GainExp(int amount);
    void DevSetPlayerLevel(int newLevel);
    void DevAdjustBaseStat(const std::string& statKey, int delta);
    void DevAdjustKarma(int goodDelta, int evilDelta);
    void DevAdjustCombatStat(const std::string& statKey, float delta);
    float GetDevCombatStatBonus(const std::string& statKey) const;
    void DevResetAllStats();
    void DevRespawnCurrentMapEnemies();
    bool AllocateStatPoint(PrimaryStat stat);
    bool ResetAllocatedStats(int goldCost = 100);
    int GetInvestedStatPoints() const;
    bool ApplyInnkeeperMeal(int tier);
    bool ApplyDosaBlessing(int goldCost = 50);
    bool TryGatherNearHerb();
    bool TryInteractWarp();
    bool TryInteractMapObject();
    bool InteractMapObjectById(const std::string& objId);

    // Guard Vision / Inter-Guard Alert Propagation & Preemptive Aggression API
    bool HasLineOfSight(Vector2 a, Vector2 b) const;
    void PropagateGuardAlert(size_t sourceIdx);
    int GetAlertedGuardCount() const;
    bool HasChasingGuard() const;
    bool IsCaptainAlertActive(const std::string& captainSpecId = "") const;
    bool IsBossAliveOnCurrentMap(const std::string& bossId = "") const;
    bool WasCaptainAlerted() const { return m_captainAlerted; }
    MonsterAggroState EvaluateMonsterAggroState(const MonsterSpec& spec, const MonsterEntity& m) const;
    void RefreshMonsterAggressionStates();
    const EscortMissionState& GetEscortState() const { return m_escort; }
    bool IsBlockedByMapProps(Vector2 worldPos, float radius) const;

    // Atomic-Action Boss Behavior Tree & RL MDP Interface
    using BossRLPolicyFn = std::function<BossActionId(const BossObservation&)>;
    void SetBossRLPolicy(BossRLPolicyFn policyFn) { m_bossRLPolicy = std::move(policyFn); }
    void ClearBossRLPolicy() { m_bossRLPolicy = nullptr; }
    BossObservation ComputeBossObservation() const;
    BossActionId StepBossPolicyDecision(const BossSpec& spec, const BossBTNode*& outActionNode);
    bool ExecuteBossAtomicAction(BossActionId actionId, const BossSpec& spec, const BossBTNode* paramsNode, float dt);

    void GrantStatPoints(int points, bool showToast = true);
    void GrantPermanentBonusStats(const std::unordered_map<std::string, float>& bonusStats, bool showToast = true);
    void UnlockKarmaIfNeeded();
    void GrantKarma(int goodDelta, int evilDelta, bool showToast = true);
    std::string FormatBonusStatsSummary(const std::unordered_map<std::string, float>& bonusStats) const;
    void OnMapChanged(const std::string& mapId, int spawnTileX, int spawnTileY);

    // Named Monster Persistent Defeat State API
    void MarkNamedMonsterDefeated(const std::string& monsterId);
    bool IsNamedMonsterDefeated(const std::string& monsterId) const;
    const std::unordered_set<std::string>& GetDefeatedNamedMonsters() const { return m_defeatedNamedMonsters; }

    // Disguise (둔갑술) Runtime Transform API
    bool ActivatePlayerDisguise(float duration = 18.0f, float searchRadius = 240.0f, float fixedFallbackSpeed = 62.0f);
    void CancelPlayerDisguise(bool showToast = true);
    bool IsPlayerDisguised() const { return m_player.disguise.active; }

    // Mindscape Skill Breakthrough Trial & RL-Ready Mirror-Self API
    using MirrorRLPolicyFn = std::function<MirrorSelfActionId(const MirrorSelfObservation&)>;
    static MirrorRLModelProfile ComputeMirrorRLProfile(int stage);
    bool StartMindscapeTrial(const std::string& skillId);
    bool SpawnMirrorSelfFromPlayer(int stage);
    bool AdvanceMindscapeNextStage();
    void FinishMindscapeTrial(bool applyBreakthrough);
    void OnMirrorSelfDefeated();
    void OnPlayerDefeatedInMindscape();
    bool IsInMindscapeTrial() const { return m_mindscapeTrial.active; }
    bool IsPlayerDosulBanned() const { return m_mindscapeTrial.active && m_mindscapeTrial.banPlayerDosul; }
    const MindscapeTrialState& GetMindscapeTrial() const { return m_mindscapeTrial; }
    const MirrorSelfEntity& GetMirrorSelf() const { return m_mirrorSelf; }
    MirrorSelfEntity& GetMirrorSelfMutable() { return m_mirrorSelf; }
    void SetMirrorRLPolicy(MirrorRLPolicyFn policyFn) { m_mirrorRLPolicy = std::move(policyFn); }
    void ClearMirrorRLPolicy() { m_mirrorRLPolicy = nullptr; }
    MirrorSelfObservation ComputeMirrorObservation() const;
    MirrorSelfObservation ComputePlayerObservation() const;
    std::array<bool, static_cast<size_t>(MirrorSelfActionId::Count)> ComputeMirrorActionMask() const;
    std::array<bool, static_cast<size_t>(MirrorSelfActionId::Count)> ComputePlayerActionMask() const;
    std::array<bool, static_cast<size_t>(BossActionId::Count)> ComputeBossActionMask() const;
    MirrorSelfActionId StepMirrorPolicyDecision();
    bool ExecuteMirrorAtomicAction(MirrorSelfActionId actionId, float dt);

    // Pure C++ MLP RL Policy Inference Models (loaded from data/rl_models/*.json)
    struct RLDebugSnapshot {
        bool valid = false;
        std::string arena;
        std::string modelId;
        int eloRating = 1200;
        int obsDim = 0;
        int chosenAction = 0;
        std::array<float, 8> probs{};
        std::array<bool, 8> mask{};
        Vector2 entityPos{0.0f, 0.0f};
        float wallN = 1.0f, wallS = 1.0f, wallW = 1.0f, wallE = 1.0f;
        float projDx = 0.0f, projDy = 0.0f, projProx = 0.0f;
        bool inZoneDanger = false;
        float distPx = 0.0f;
    };
    void LoadBuiltInRLModels();
    const RLPolicyModel* GetActiveMirrorPolicyModel(int stage) const;
    const RLPolicyModel* GetBossPolicyModel(const std::string& bossId) const;
    bool HasLoadedMirrorPolicyModel() const;
    bool HasLoadedBossPolicyModel(const std::string& bossId) const;
    const RLDebugSnapshot& GetRLDebugSnapshot() const { return m_rlDebugSnapshot; }
    bool IsRLDebugOverlayEnabled() const { return m_rlDebugOverlayEnabled; }
    void ToggleRLDebugOverlay() { m_rlDebugOverlayEnabled = !m_rlDebugOverlayEnabled; }
    void SetRLDebugOverlayEnabled(bool enabled) { m_rlDebugOverlayEnabled = enabled; }
    void RenderRLDebugWorldOverlay() const;

    // Headless RL Arena & Dual-Agent (Self-Play) Control Hooks
    void SetHeadlessPlayerControlled(bool enabled) { m_headlessPlayerControlled = enabled; }
    bool IsHeadlessPlayerControlled() const { return m_headlessPlayerControlled; }
    void SetExternalRLStepControl(bool mirrorExternal, bool bossExternal) {
        m_mirrorExternalStepped = mirrorExternal;
        m_bossExternalStepped = bossExternal;
    }
    bool ResetMindscapeRLArena(int stage, int playerLevel, const std::vector<std::string>& equippedSkills, bool banPlayerDosul);
    bool ResetBossRLArena(int playerLevel, const std::vector<std::string>& equippedSkills);
    bool ExecutePlayerAtomicAction(MirrorSelfActionId actionId, float dt);
    MirrorSelfActionId StepPlayerHeuristicDecision(const std::string& style = "rush");

    const PlayerEntity& GetPlayer() const { return m_player; }
    PlayerEntity& GetPlayerMutable() { return m_player; }
    const std::vector<NpcEntity>& GetNpcs() const { return m_npcs; }
    std::vector<MonsterEntity>& GetMonsters() { return m_monsters; }
    const std::vector<MonsterEntity>& GetMonsters() const { return m_monsters; }
    BossEntity& GetBoss() { return m_boss; }
    const BossEntity& GetBoss() const { return m_boss; }

    // World Ground Loot Drop & Auto/Manual Looting API
    void SpawnLootDrop(const std::string& itemId, int count, Vector2 originPos, float pickupDelay = 0.28f);
    void SpawnMonsterLootDrops(const MonsterSpec& spec, Vector2 originPos);
    void SpawnBossLootDrops(const BossSpec& spec, Vector2 originPos);
    bool TryPickupNearestLoot(float maxRadius = 64.0f);
    void ClearLootDrops() { m_lootDrops.clear(); }
    const std::vector<WorldLootDrop>& GetLootDrops() const { return m_lootDrops; }

    const NpcSpec* FindNearestInteractableNpc(float maxRange = 54.0f) const;
    void QueryMonstersInRadius(Vector2 center, float radius, std::vector<size_t>& outIndices) const;
    void QueryMonstersInRect(Rectangle rect, std::vector<size_t>& outIndices) const;
    void QueryNpcsInRadius(Vector2 center, float radius, std::vector<size_t>& outIndices) const;
    void QueryNpcsInRect(Rectangle rect, std::vector<size_t>& outIndices) const;
    void RebuildSpatialGrids();

    int GetLastActiveMonsterCount() const { return m_lastActiveMonsterCount; }
    int GetLastSleepingMonsterCount() const { return m_lastSleepingMonsterCount; }
    int GetLastRenderedEntityCount() const { return m_lastRenderedEntityCount; }

    int GetExpToNextLevel() const { return m_player.level * 100; }
    int GetEffectivePlayerAtk() const;
    int ResolvePlayerMeditateArtId() const;

    // Memento / Snapshot serialization
    nlohmann::json SerializePlayer() const;
    nlohmann::json SerializeWorld() const;
    void DeserializePlayer(const nlohmann::json& j);
    void DeserializeWorld(const nlohmann::json& j);

private:
    void UpdatePlayer(float dt);
    void UpdateNpcs(float dt);
    void UpdateMonsters(float dt);
    void UpdateGuardMonster(size_t idx, MonsterEntity& m, const MonsterSpec& spec, float dt);
    void UpdateBoss(float dt);
    void UpdateMirrorSelf(float dt);
    void UpdateEscortMission(float dt);
    struct HazardWallFeatures {
        float projDx = 0.0f;
        float projDy = 0.0f;
        float projProx = 0.0f;
        float projApproaching = 0.0f;
        float zoneDx = 0.0f;
        float zoneDy = 0.0f;
        float zoneUrgency = 0.0f;
        float zoneInDanger = 0.0f;
        float wallN = 1.0f;
        float wallS = 1.0f;
        float wallW = 1.0f;
        float wallE = 1.0f;
    };
    HazardWallFeatures ComputeHazardAndWallFeatures(Vector2 pos, float radius, bool threatFromPlayer) const;

    bool EvaluateBossBTNode(const BossBTNode& node, const BossObservation& obs, const BossSpec& spec, const BossBTNode*& outActionNode) const;
    void MoveEntityWithCollision(Vector2& pos, float radius, Vector2 delta);

    void RenderPlayer() const;
    void RenderPlayerCastingFx(bool foregroundPass) const;
    void RenderPlayerCastBar() const;
    void RenderPlayerDosulHalo() const;
    void RenderPlayerDosulGlyphOverlay() const;
    void RenderNpc(const NpcEntity& npc) const;
    void RenderMonster(const MonsterEntity& m) const;
    void RenderBoss() const;
    void RenderMirrorSelf() const;
    void RenderGuardVisionAndRelays() const;
    void RenderMapInteractables() const;
    void RenderMapObject(const MapInteractableSpec& obj) const;
    void RenderEscortAlly() const;
    void UpdateLootDrops(float dt);
    void RenderLootDrops() const;
    void RenderLootPickupPrompt() const;
    bool CollectLootDropAt(size_t idx);

    PlayerEntity m_player;
    std::unordered_map<std::string, float> m_devBonusStats;
    std::vector<NpcEntity> m_npcs;
    std::vector<MonsterEntity> m_monsters;
    BossEntity m_boss;
    std::vector<WorldLootDrop> m_lootDrops;
    int m_nextLootInstanceId = 1;
    int m_nextMonsterInstanceId = 1;
    std::unordered_map<int, float> m_gatherCooldowns;
    float m_warpBlockToastCooldown = 0.0f;

    // Guard Alert Propagation & Interactive Puzzle / Escort runtime state
    std::vector<GuardRelayPulse> m_relayPulses;
    bool m_captainAlerted = false;
    std::unordered_set<std::string> m_activatedObjects;
    std::unordered_set<std::string> m_defeatedNamedMonsters;
    std::unordered_map<std::string, int> m_puzzleGroupProgress;
    EscortMissionState m_escort;
    BossRLPolicyFn m_bossRLPolicy;
    MindscapeTrialState m_mindscapeTrial;
    MirrorSelfEntity m_mirrorSelf;
    MirrorRLPolicyFn m_mirrorRLPolicy;
    RLPolicyModel m_mirrorPolicyModel;
    std::unordered_map<int, RLPolicyModel> m_mirrorStageModels;
    std::unordered_map<std::string, RLPolicyModel> m_bossPolicyModels;
    RLDebugSnapshot m_rlDebugSnapshot;
    bool m_rlDebugOverlayEnabled = false;
    float m_bossRLDecisionTimer = 0.0f;
    bool m_headlessPlayerControlled = false;
    bool m_mirrorExternalStepped = false;
    bool m_bossExternalStepped = false;
    float m_playerStrafeSign = 1.0f;

    // Lightweight Uniform Spatial Grid AOI (reused each frame with zero per-frame allocations)
    SpatialGrid m_monsterGrid;
    SpatialGrid m_npcGrid;
    mutable std::vector<size_t> m_queryScratch;
    int m_lastActiveMonsterCount = 0;
    int m_lastSleepingMonsterCount = 0;
    int m_lastRenderedEntityCount = 0;
};

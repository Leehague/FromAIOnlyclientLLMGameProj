#pragma once

#include "core/IManager.h"
#include "core/SpatialGrid.h"
#include "core/Types.h"
#include <nlohmann/json.hpp>
#include <string>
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
    bool AllocateStatPoint(PrimaryStat stat);
    bool ResetAllocatedStats(int goldCost = 100);
    int GetInvestedStatPoints() const;
    bool ApplyInnkeeperMeal(int tier);
    bool ApplyDosaBlessing(int goldCost = 50);
    bool TryGatherNearHerb();
    bool TryInteractWarp();
    void GrantStatPoints(int points, bool showToast = true);
    void GrantPermanentBonusStats(const std::unordered_map<std::string, float>& bonusStats, bool showToast = true);
    std::string FormatBonusStatsSummary(const std::unordered_map<std::string, float>& bonusStats) const;
    void OnMapChanged(const std::string& mapId, int spawnTileX, int spawnTileY);

    const PlayerEntity& GetPlayer() const { return m_player; }
    PlayerEntity& GetPlayerMutable() { return m_player; }
    const std::vector<NpcEntity>& GetNpcs() const { return m_npcs; }
    std::vector<MonsterEntity>& GetMonsters() { return m_monsters; }
    const std::vector<MonsterEntity>& GetMonsters() const { return m_monsters; }
    BossEntity& GetBoss() { return m_boss; }
    const BossEntity& GetBoss() const { return m_boss; }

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

    // Memento / Snapshot serialization
    nlohmann::json SerializePlayer() const;
    nlohmann::json SerializeWorld() const;
    void DeserializePlayer(const nlohmann::json& j);
    void DeserializeWorld(const nlohmann::json& j);

private:
    void UpdatePlayer(float dt);
    void UpdateNpcs(float dt);
    void UpdateMonsters(float dt);
    void UpdateBoss(float dt);
    void MoveEntityWithCollision(Vector2& pos, float radius, Vector2 delta);

    void RenderPlayer() const;
    void RenderPlayerDosulHalo() const;
    void RenderPlayerDosulGlyphOverlay() const;
    void RenderNpc(const NpcEntity& npc) const;
    void RenderMonster(const MonsterEntity& m) const;
    void RenderBoss() const;

    PlayerEntity m_player;
    std::vector<NpcEntity> m_npcs;
    std::vector<MonsterEntity> m_monsters;
    BossEntity m_boss;
    int m_nextMonsterInstanceId = 1;
    std::unordered_map<int, float> m_gatherCooldowns;

    // Lightweight Uniform Spatial Grid AOI (reused each frame with zero per-frame allocations)
    SpatialGrid m_monsterGrid;
    SpatialGrid m_npcGrid;
    mutable std::vector<size_t> m_queryScratch;
    int m_lastActiveMonsterCount = 0;
    int m_lastSleepingMonsterCount = 0;
    int m_lastRenderedEntityCount = 0;
};

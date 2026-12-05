#pragma once

#include "core/IManager.h"
#include "core/Types.h"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

// Open-World Ready Tilemap Manager:
// - Camera frustum culling + lazy 16x16 tile chunk RenderTexture2D caching (with LRU cap)
// - Baked 1px-per-tile minimap Texture2D (single draw call)
// - Bounded Local 8-dir A* with zero-allocation generation-stamped scratch buffers
// - Seamless Region/Biome volume tracking with smooth ambient tint interpolation
class MapManager : public IManager {
public:
    static constexpr int kChunkTiles = 16;
    static constexpr size_t kMaxCachedChunks = 36;
    static constexpr float kWarpInteractRangePx = 46.0f;
    static constexpr float kWarpLabelRangePx = 108.0f;

    const char* GetName() const override { return "MapManager"; }
    bool Init() override;
    void Update(float dt) override;
    void PrepareVisibleChunks(); // Call BEFORE BeginDrawing() so RenderTexture2D baking never resets BeginMode2D
    void Render() override;
    void RenderWarpLabels() const; // Draw proximity warp nameplates & [E] prompts above entities in world space
    void Shutdown() override;

    bool LoadMap(const std::string& mapId);

    const std::string& GetCurrentMapId() const { return m_currentMapId; }
    const MapSpec* GetCurrentMapSpec() const { return m_currentMapSpec; }
    int GetWidth() const { return m_width; }
    int GetHeight() const { return m_height; }
    int GetTileSize() const { return m_tileSize; }
    int GetTileAt(int tx, int ty) const;

    bool IsTileWalkable(int tx, int ty) const;
    bool IsCircleWalkable(Vector2 worldPos, float radius) const;
    Vector2 TileToWorldCenter(int tx, int ty) const;
    void WorldToTile(Vector2 worldPos, int& outTx, int& outTy) const;

    // Camera frustum helper shared by MapManager & EntityManager
    Rectangle GetVisibleWorldRect(float marginPx = 64.0f) const;

    // Seamless Open-World Region / Biome queries
    const MapRegionSpec* GetRegionAtTile(int tx, int ty) const;
    const MapRegionSpec* GetRegionAtWorldPos(Vector2 worldPos) const;
    const MapRegionSpec* GetActiveRegion() const { return m_activeRegion; }
    void SyncActiveRegionImmediate(Vector2 worldPos);
    bool IsSafeZoneAt(Vector2 worldPos) const;
    Color GetCurrentAmbientTint() const { return m_currentAmbientTint; }

    // Baked minimap texture (1px per tile, POINT filtered)
    bool HasMinimapTexture() const { return m_minimapValid; }
    const Texture2D& GetMinimapTexture() const { return m_minimapTex; }
    static Color GetMinimapTileColor(int tileId);
    static bool BuildTerrainPreviewTexture(const std::string& txtRelPath, Texture2D& outTex, int& outW, int& outH);

    // Bounded Local 8-direction A* pathfinding with corner-cut prevention, clearance & reusable scratch buffers
    std::vector<Vector2> FindPath(Vector2 startWorld, Vector2 goalWorld, float entityRadius = 13.0f,
                                  int maxExpandedNodes = 600, int searchPaddingTiles = 24) const;

    const WarpSpec* FindWarpAtWorldPos(Vector2 worldPos) const;
    const WarpSpec* FindNearestInteractableWarp(Vector2 worldPos, float maxRangePx = kWarpInteractRangePx) const;
    bool IsWarpBlocked(const WarpSpec& warp, std::string* outReason = nullptr) const;
    bool IsNearSpecialTile(Vector2 worldPos, const std::string& specialType, float rangeTiles = 1.7f) const;
    bool FindNearestSpecialTile(Vector2 worldPos, const std::string& specialType, float rangeTiles, int& outTx, int& outTy) const;

    // Telemetry for verification & profiling
    int GetLastDrawnChunkCount() const { return m_lastDrawnChunkCount; }
    int GetLastVisibleTileCount() const { return m_lastVisibleTileCount; }
    size_t GetCachedChunkCount() const { return m_chunkCache.size(); }

private:
    struct TileChunkCache {
        RenderTexture2D rt{};
        int cx = 0;
        int cy = 0;
        int tilesW = 0;
        int tilesH = 0;
        uint64_t lastUsedFrame = 0;
        bool valid = false;
    };

    void UnloadRenderCaches();
    void RebuildMinimapTexture();
    TileChunkCache* GetOrBakeChunk(int cx, int cy);
    void EvictOldestChunkIfNeeded();
    void RenderAnimatedTileOverlays(int minTx, int maxTx, int minTy, int maxTy) const;

    std::string m_currentMapId;
    const MapSpec* m_currentMapSpec = nullptr;
    int m_width = 0;
    int m_height = 0;
    int m_tileSize = 32;
    std::vector<std::vector<int>> m_grid;
    float m_animTime = 0.0f;

    // Seamless region & smooth ambient tint state
    const MapRegionSpec* m_activeRegion = nullptr;
    std::string m_activeRegionId;
    Color m_currentAmbientTint = WHITE;

    // Chunk render cache (16x16 tiles per RenderTexture2D) + baked minimap texture
    std::unordered_map<uint64_t, TileChunkCache> m_chunkCache;
    uint64_t m_renderFrameCounter = 0;
    Texture2D m_minimapTex{};
    bool m_minimapValid = false;
    int m_lastDrawnChunkCount = 0;
    int m_lastVisibleTileCount = 0;

    // Reusable generation-stamped A* buffers (zero per-call heap allocation)
    mutable std::vector<int> m_astarGScore;
    mutable std::vector<int> m_astarCameFrom;
    mutable std::vector<uint32_t> m_astarVisitedGen;
    mutable std::vector<uint32_t> m_astarClosedGen;
    mutable uint32_t m_astarGenCounter = 0;
};

#include "managers/MapManager.h"
#include "managers/DataManager.h"
#include "managers/ResourceManager.h"
#include "managers/EntityManager.h"
#include "managers/InputManager.h"
#include "managers/QuestManager.h"
#include "core/GameManager.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <limits>
#include <queue>
#include <sstream>

static uint64_t MakeChunkKey(int cx, int cy) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(cy)) << 32) |
           static_cast<uint64_t>(static_cast<uint32_t>(cx));
}

static unsigned char LerpByte(unsigned char a, unsigned char b, float t) {
    float v = static_cast<float>(a) + (static_cast<float>(b) - static_cast<float>(a)) * std::clamp(t, 0.0f, 1.0f);
    return static_cast<unsigned char>(std::clamp(static_cast<int>(std::round(v)), 0, 255));
}

bool MapManager::Init() {
    m_tileSize = GameManager::Get().Data().GetTileSize();
    return true;
}

void MapManager::UnloadRenderCaches() {
    for (auto& kv : m_chunkCache) {
        if (kv.second.valid && kv.second.rt.id != 0) {
            UnloadRenderTexture(kv.second.rt);
        }
    }
    m_chunkCache.clear();
    if (m_minimapValid && m_minimapTex.id != 0) {
        UnloadTexture(m_minimapTex);
    }
    m_minimapTex = Texture2D{};
    m_minimapValid = false;
    m_lastDrawnChunkCount = 0;
    m_lastVisibleTileCount = 0;
}

void MapManager::Shutdown() {
    UnloadRenderCaches();
    m_grid.clear();
    m_astarGScore.clear();
    m_astarCameFrom.clear();
    m_astarVisitedGen.clear();
    m_astarClosedGen.clear();
    m_astarGenCounter = 0;
    m_activeRegion = nullptr;
    m_activeRegionId.clear();
    m_currentMapSpec = nullptr;
    m_currentMapId.clear();
}

Color MapManager::GetMinimapTileColor(int tid) {
    if (tid == 1) return Color{210, 188, 142, 255};                          // ochre dirt path
    if (tid == 2) return Color{226, 214, 188, 255};                          // hanok stone plaza
    if (tid == 3) return Color{154, 146, 132, 255};                          // cave slate
    if (tid == 4) return Color{176, 68, 56, 255};                            // altar carpet
    if (tid == 5) return Color{166, 122, 74, 255};                           // wooden bridge
    if (tid == 6 || tid == 7 || tid == 8 || tid == 9) return Color{72, 62, 50, 255}; // trees/walls/giwa
    if (tid == 16 || tid == 17) return Color{176, 138, 72, 255};             // thatched cottage
    if (tid == 10) return Color{84, 146, 162, 255};                          // celadon stream
    if (tid == 11) return Color{196, 74, 38, 255};                           // lava
    if (tid == 12) return Color{118, 166, 98, 255};                          // herb flower grass
    if (tid == 13) return Color{72, 168, 182, 255};                          // healing well
    if (tid == 14) return Color{54, 118, 168, 255};                          // jangseung portal
    if (tid == 15) return Color{198, 42, 38, 255};                           // boss barrier
    if (tid == 18) return Color{216, 200, 164, 255};                         // Hanyang stone lantern road
    if (tid == 19) return Color{138, 128, 102, 255};                         // Pocheon stone cairn
    if (tid == 20) return Color{66, 68, 76, 255};                            // Cheorwon basalt cliff
    if (tid == 21) return Color{162, 158, 146, 255};                         // Cheollyeong stele & lantern
    if (tid == 22) return Color{218, 198, 152, 255};                         // Hamheung plaza
    if (tid == 23) return Color{226, 232, 240, 255};                         // Gapsan snow & brazier
    if (tid == 24) return Color{178, 112, 62, 255};                          // Hyesan timber beacon
    return Color{178, 184, 144, 255};                                        // sage parchment grass
}

bool MapManager::BuildTerrainPreviewTexture(const std::string& txtRelPath, Texture2D& outTex, int& outW, int& outH) {
    outTex = Texture2D{};
    outW = 0;
    outH = 0;
    if (!IsWindowReady()) return false;

    std::string mapText;
    if (!GameManager::Get().Vfs().ReadText(txtRelPath, mapText)) return false;
    std::istringstream file(mapText);

    std::vector<std::vector<int>> grid;
    std::string line;
    while (std::getline(file, line)) {
        size_t first = line.find_first_not_of(" \t\r\n");
        if (first == std::string::npos || line[first] == '#') continue;
        std::istringstream iss(line.substr(first));
        std::vector<int> row;
        int tileId = 0;
        while (iss >> tileId) row.push_back(tileId);
        if (!row.empty()) grid.push_back(std::move(row));
    }
    if (grid.empty() || grid[0].empty()) return false;

    int h = static_cast<int>(grid.size());
    int w = static_cast<int>(grid[0].size());
    Image img = GenImageColor(w, h, Color{178, 184, 144, 255});
    for (int ty = 0; ty < h; ++ty) {
        int rowW = static_cast<int>(grid[ty].size());
        for (int tx = 0; tx < w && tx < rowW; ++tx) {
            ImageDrawPixel(&img, tx, ty, GetMinimapTileColor(grid[ty][tx]));
        }
    }
    Texture2D tex = LoadTextureFromImage(img);
    UnloadImage(img);
    if (tex.id == 0) return false;
    SetTextureFilter(tex, TEXTURE_FILTER_POINT);
    outTex = tex;
    outW = w;
    outH = h;
    return true;
}

void MapManager::RebuildMinimapTexture() {
    if (m_minimapValid && m_minimapTex.id != 0) {
        UnloadTexture(m_minimapTex);
        m_minimapTex = Texture2D{};
        m_minimapValid = false;
    }
    if (m_width <= 0 || m_height <= 0 || GameManager::Get().IsHeadless() || !IsWindowReady()) return;

    Image img = GenImageColor(m_width, m_height, Color{178, 184, 144, 255});
    for (int ty = 0; ty < m_height; ++ty) {
        for (int tx = 0; tx < m_width; ++tx) {
            ImageDrawPixel(&img, tx, ty, GetMinimapTileColor(GetTileAt(tx, ty)));
        }
    }
    m_minimapTex = LoadTextureFromImage(img);
    UnloadImage(img);
    if (m_minimapTex.id != 0) {
        SetTextureFilter(m_minimapTex, TEXTURE_FILTER_POINT);
        m_minimapValid = true;
    }
}

bool MapManager::LoadMap(const std::string& mapId) {
    const MapSpec* spec = GameManager::Get().Data().GetMapSpec(mapId);
    if (!spec) {
        std::cerr << "[MapManager] Unknown map ID: " << mapId << "\n";
        return false;
    }

    std::string mapText;
    if (!GameManager::Get().Vfs().ReadText(spec->txtPath, mapText)) {
        std::cerr << "[MapManager] Cannot read map txt file: " << spec->txtPath << "\n";
        return false;
    }
    std::istringstream file(mapText);

    std::vector<std::vector<int>> parsedGrid;
    std::string line;
    while (std::getline(file, line)) {
        size_t first = line.find_first_not_of(" \t\r\n");
        if (first == std::string::npos || line[first] == '#') continue;

        std::istringstream iss(line.substr(first));
        std::vector<int> row;
        int tileId = 0;
        while (iss >> tileId) {
            row.push_back(tileId);
        }
        if (!row.empty()) {
            parsedGrid.push_back(std::move(row));
        }
    }

    if (parsedGrid.empty()) {
        std::cerr << "[MapManager] Empty tilemap in: " << spec->txtPath << "\n";
        return false;
    }

    UnloadRenderCaches();
    m_grid = std::move(parsedGrid);
    m_height = static_cast<int>(m_grid.size());
    m_width = static_cast<int>(m_grid[0].size());
    m_currentMapId = mapId;
    m_currentMapSpec = spec;
    m_activeRegion = nullptr;
    m_activeRegionId.clear();
    m_currentAmbientTint = spec->ambientTint;

    // Preallocate reusable A* scratch buffers once per map load
    const size_t totalNodes = static_cast<size_t>(m_width) * static_cast<size_t>(m_height);
    m_astarGScore.assign(totalNodes, std::numeric_limits<int>::max());
    m_astarCameFrom.assign(totalNodes, -1);
    m_astarVisitedGen.assign(totalNodes, 0);
    m_astarClosedGen.assign(totalNodes, 0);
    m_astarGenCounter = 0;

    RebuildMinimapTexture();
    return true;
}

void MapManager::SyncActiveRegionImmediate(Vector2 worldPos) {
    if (!m_currentMapSpec) return;
    m_activeRegion = GetRegionAtWorldPos(worldPos);
    m_activeRegionId = m_activeRegion ? m_activeRegion->id : "";
    m_currentAmbientTint = m_activeRegion ? m_activeRegion->ambientTint : m_currentMapSpec->ambientTint;
}

void MapManager::Update(float dt) {
    m_animTime += dt;
    if (!m_currentMapSpec) return;

    auto& gm = GameManager::Get();
    if (gm.GetScreen() != GameScreen::Playing) return;

    const auto& player = gm.Entities().GetPlayer();
    const MapRegionSpec* curRegion = GetRegionAtWorldPos(player.pos);
    std::string newRegionId = curRegion ? curRegion->id : "";

    if (newRegionId != m_activeRegionId) {
        m_activeRegion = curRegion;
        m_activeRegionId = newRegionId;
        if (curRegion) {
            gm.AddToast(gm.Data().FormatText("toast.enter_map", {curRegion->name}), SKYBLUE, 2.2f);
        }
    }

    // Smoothly interpolate ambient tint when walking across seamless open-world regions
    Color targetTint = m_activeRegion ? m_activeRegion->ambientTint : m_currentMapSpec->ambientTint;
    float blend = 1.0f - std::exp(-5.0f * dt);
    m_currentAmbientTint.r = LerpByte(m_currentAmbientTint.r, targetTint.r, blend);
    m_currentAmbientTint.g = LerpByte(m_currentAmbientTint.g, targetTint.g, blend);
    m_currentAmbientTint.b = LerpByte(m_currentAmbientTint.b, targetTint.b, blend);
    m_currentAmbientTint.a = 255;
}

int MapManager::GetTileAt(int tx, int ty) const {
    if (ty < 0 || ty >= m_height || tx < 0 || tx >= m_width) return -1;
    if (tx >= static_cast<int>(m_grid[ty].size())) return -1;
    return m_grid[ty][tx];
}

bool MapManager::IsTileWalkable(int tx, int ty) const {
    int tid = GetTileAt(tx, ty);
    if (tid < 0) return false;
    const TileSpec* ts = GameManager::Get().Data().GetTileSpec(tid);
    return ts ? ts->walkable : false;
}

bool MapManager::IsCircleWalkable(Vector2 worldPos, float radius) const {
    const float samples[4][2] = {
        { worldPos.x - radius, worldPos.y - radius },
        { worldPos.x + radius, worldPos.y - radius },
        { worldPos.x - radius, worldPos.y + radius },
        { worldPos.x + radius, worldPos.y + radius }
    };
    for (int i = 0; i < 4; ++i) {
        int tx = static_cast<int>(std::floor(samples[i][0] / static_cast<float>(m_tileSize)));
        int ty = static_cast<int>(std::floor(samples[i][1] / static_cast<float>(m_tileSize)));
        if (!IsTileWalkable(tx, ty)) return false;
    }
    return true;
}

Vector2 MapManager::TileToWorldCenter(int tx, int ty) const {
    return Vector2{
        (tx + 0.5f) * static_cast<float>(m_tileSize),
        (ty + 0.5f) * static_cast<float>(m_tileSize)
    };
}

void MapManager::WorldToTile(Vector2 worldPos, int& outTx, int& outTy) const {
    outTx = static_cast<int>(std::floor(worldPos.x / static_cast<float>(m_tileSize)));
    outTy = static_cast<int>(std::floor(worldPos.y / static_cast<float>(m_tileSize)));
}

Rectangle MapManager::GetVisibleWorldRect(float marginPx) const {
    const auto& gm = GameManager::Get();
    const Camera2D& cam = gm.GetCamera();
    float zoom = std::max(0.25f, cam.zoom);
    float halfW = (static_cast<float>(gm.GetScreenWidthPx()) * 0.5f) / zoom + marginPx;
    float halfH = (static_cast<float>(gm.GetScreenHeightPx()) * 0.5f) / zoom + marginPx;
    return Rectangle{
        cam.target.x - halfW,
        cam.target.y - halfH,
        halfW * 2.0f,
        halfH * 2.0f
    };
}

const MapRegionSpec* MapManager::GetRegionAtTile(int tx, int ty) const {
    if (!m_currentMapSpec) return nullptr;
    for (const auto& r : m_currentMapSpec->regions) {
        if (r.ContainsTile(tx, ty)) return &r;
    }
    return nullptr;
}

const MapRegionSpec* MapManager::GetRegionAtWorldPos(Vector2 worldPos) const {
    int tx = 0, ty = 0;
    WorldToTile(worldPos, tx, ty);
    return GetRegionAtTile(tx, ty);
}

bool MapManager::IsSafeZoneAt(Vector2 worldPos) const {
    if (const MapRegionSpec* r = GetRegionAtWorldPos(worldPos)) {
        return r->safeZone;
    }
    return m_currentMapSpec ? m_currentMapSpec->safeZone : false;
}

std::vector<Vector2> MapManager::FindPath(Vector2 startWorld, Vector2 goalWorld, float entityRadius,
                                          int maxExpandedNodes, int searchPaddingTiles) const {
    std::vector<Vector2> result;
    if (m_width <= 0 || m_height <= 0) return result;

    const size_t totalNodes = static_cast<size_t>(m_width) * static_cast<size_t>(m_height);
    if (m_astarVisitedGen.size() != totalNodes) {
        m_astarGScore.assign(totalNodes, std::numeric_limits<int>::max());
        m_astarCameFrom.assign(totalNodes, -1);
        m_astarVisitedGen.assign(totalNodes, 0);
        m_astarClosedGen.assign(totalNodes, 0);
        m_astarGenCounter = 0;
    }

    const bool useRadiusClearance = (entityRadius >= static_cast<float>(m_tileSize) * 0.5f);
    auto isPassable = [&](int tx, int ty, bool strictClearance) -> bool {
        if (!IsTileWalkable(tx, ty)) return false;
        if (!strictClearance) return true;
        return IsCircleWalkable(TileToWorldCenter(tx, ty), entityRadius);
    };

    auto findNearestPassable = [&](int& tx, int& ty, bool strictClearance) -> bool {
        tx = std::clamp(tx, 0, m_width - 1);
        ty = std::clamp(ty, 0, m_height - 1);
        if (isPassable(tx, ty, strictClearance)) return true;

        for (int r = 1; r <= 3; ++r) {
            int bestX = -1, bestY = -1;
            int bestD2 = std::numeric_limits<int>::max();
            for (int dy = -r; dy <= r; ++dy) {
                for (int dx = -r; dx <= r; ++dx) {
                    int nx = tx + dx;
                    int ny = ty + dy;
                    if (nx < 0 || nx >= m_width || ny < 0 || ny >= m_height) continue;
                    if (!isPassable(nx, ny, strictClearance)) continue;
                    int d2 = dx * dx + dy * dy;
                    if (d2 < bestD2) {
                        bestD2 = d2;
                        bestX = nx;
                        bestY = ny;
                    }
                }
            }
            if (bestX >= 0) {
                tx = bestX;
                ty = bestY;
                return true;
            }
        }
        return false;
    };

    auto nextGeneration = [&]() -> uint32_t {
        ++m_astarGenCounter;
        if (m_astarGenCounter == 0) {
            std::fill(m_astarVisitedGen.begin(), m_astarVisitedGen.end(), 0);
            std::fill(m_astarClosedGen.begin(), m_astarClosedGen.end(), 0);
            m_astarGenCounter = 1;
        }
        return m_astarGenCounter;
    };

    auto runAStar = [&](bool strictClearance) -> std::vector<Vector2> {
        std::vector<Vector2> path;
        int sx = 0, sy = 0, gx = 0, gy = 0;
        WorldToTile(startWorld, sx, sy);
        WorldToTile(goalWorld, gx, gy);

        if (!findNearestPassable(sx, sy, strictClearance)) return path;
        if (!findNearestPassable(gx, gy, strictClearance)) return path;

        if (sx == gx && sy == gy) {
            path.push_back(goalWorld);
            return path;
        }

        // Bounded local search window so large open worlds remain O(1) bounded per repath
        int pad = std::max(8, searchPaddingTiles);
        int minBx = std::max(0, std::min(sx, gx) - pad);
        int maxBx = std::min(m_width - 1, std::max(sx, gx) + pad);
        int minBy = std::max(0, std::min(sy, gy) - pad);
        int maxBy = std::min(m_height - 1, std::max(sy, gy) + pad);
        int nodeCap = std::max(64, maxExpandedNodes);

        const uint32_t gen = nextGeneration();
        const int startIdx = sy * m_width + sx;
        const int goalIdx = gy * m_width + gx;

        struct OpenNode {
            int f;
            int g;
            int idx;
            bool operator>(const OpenNode& o) const {
                return (f != o.f) ? (f > o.f) : (g > o.g);
            }
        };

        auto octileHeuristic = [&](int x, int y) -> int {
            int dx = std::abs(x - gx);
            int dy = std::abs(y - gy);
            return 10 * (dx + dy) + (14 - 20) * std::min(dx, dy);
        };

        std::priority_queue<OpenNode, std::vector<OpenNode>, std::greater<OpenNode>> open;
        m_astarVisitedGen[static_cast<size_t>(startIdx)] = gen;
        m_astarGScore[static_cast<size_t>(startIdx)] = 0;
        m_astarCameFrom[static_cast<size_t>(startIdx)] = -1;
        open.push(OpenNode{octileHeuristic(sx, sy), 0, startIdx});

        static constexpr int kDirs[8][3] = {
            { 0, -1, 10}, { 1,  0, 10}, { 0,  1, 10}, {-1,  0, 10},
            { 1, -1, 14}, { 1,  1, 14}, {-1,  1, 14}, {-1, -1, 14}
        };

        bool found = false;
        int expanded = 0;
        int bestFallbackIdx = startIdx;
        int bestFallbackH = octileHeuristic(sx, sy);

        while (!open.empty()) {
            OpenNode cur = open.top();
            open.pop();
            size_t uIdx = static_cast<size_t>(cur.idx);
            if (m_astarClosedGen[uIdx] == gen) continue;
            m_astarClosedGen[uIdx] = gen;

            if (cur.idx == goalIdx) {
                found = true;
                break;
            }

            int cx = cur.idx % m_width;
            int cy = cur.idx / m_width;
            int ch = octileHeuristic(cx, cy);
            if (ch < bestFallbackH) {
                bestFallbackH = ch;
                bestFallbackIdx = cur.idx;
            }

            if (++expanded >= nodeCap) {
                break;
            }

            for (int d = 0; d < 8; ++d) {
                int dx = kDirs[d][0];
                int dy = kDirs[d][1];
                int stepCost = kDirs[d][2];
                int nx = cx + dx;
                int ny = cy + dy;

                if (nx < minBx || nx > maxBx || ny < minBy || ny > maxBy) continue;
                int nIdx = ny * m_width + nx;
                size_t unIdx = static_cast<size_t>(nIdx);
                if (m_astarClosedGen[unIdx] == gen) continue;
                if (!isPassable(nx, ny, strictClearance)) continue;

                // Prevent diagonal corner cutting across solid tile edges
                if (dx != 0 && dy != 0) {
                    if (!isPassable(cx + dx, cy, strictClearance) ||
                        !isPassable(cx, cy + dy, strictClearance)) {
                        continue;
                    }
                }

                int tentativeG = cur.g + stepCost;
                bool notVisited = (m_astarVisitedGen[unIdx] != gen);
                if (notVisited || tentativeG < m_astarGScore[unIdx]) {
                    m_astarVisitedGen[unIdx] = gen;
                    m_astarGScore[unIdx] = tentativeG;
                    m_astarCameFrom[unIdx] = cur.idx;
                    int f = tentativeG + octileHeuristic(nx, ny);
                    open.push(OpenNode{f, tentativeG, nIdx});
                }
            }
        }

        int endIdx = found ? goalIdx : (expanded >= nodeCap ? bestFallbackIdx : -1);
        if (endIdx < 0 || endIdx == startIdx) return path;

        // Reconstruct tile centers (excluding starting tile)
        std::vector<int> revIndices;
        int trace = endIdx;
        while (trace != -1 && trace != startIdx) {
            revIndices.push_back(trace);
            trace = m_astarCameFrom[static_cast<size_t>(trace)];
        }
        std::reverse(revIndices.begin(), revIndices.end());

        path.reserve(revIndices.size());
        for (int idx : revIndices) {
            path.push_back(TileToWorldCenter(idx % m_width, idx / m_width));
        }
        if (found && !path.empty() && IsCircleWalkable(goalWorld, entityRadius)) {
            path.back() = goalWorld;
        }
        return path;
    };

    result = runAStar(useRadiusClearance);
    if (result.empty() && useRadiusClearance) {
        // Fallback to standard single-tile walkability if tight space prevents wide clearance
        result = runAStar(false);
    }
    return result;
}

const WarpSpec* MapManager::FindWarpAtWorldPos(Vector2 worldPos) const {
    if (!m_currentMapSpec) return nullptr;
    int tx = static_cast<int>(std::floor(worldPos.x / static_cast<float>(m_tileSize)));
    int ty = static_cast<int>(std::floor(worldPos.y / static_cast<float>(m_tileSize)));
    for (const auto& w : m_currentMapSpec->warps) {
        if (w.tileX == tx && w.tileY == ty) {
            return &w;
        }
    }
    return nullptr;
}

const WarpSpec* MapManager::FindNearestInteractableWarp(Vector2 worldPos, float maxRangePx) const {
    if (!m_currentMapSpec || maxRangePx <= 0.0f) return nullptr;
    const WarpSpec* best = nullptr;
    float bestDistSq = maxRangePx * maxRangePx;
    for (const auto& w : m_currentMapSpec->warps) {
        if (!w.interactOnly) continue;
        Vector2 c = TileToWorldCenter(w.tileX, w.tileY);
        float dx = c.x - worldPos.x;
        float dy = c.y - worldPos.y;
        float d2 = dx * dx + dy * dy;
        if (d2 <= bestDistSq) {
            bestDistSq = d2;
            best = &w;
        }
    }
    return best;
}

bool MapManager::IsWarpBlocked(const WarpSpec& warp, std::string* outReason) const {
    const auto& quests = GameManager::Get().Quests();
    const auto& data = GameManager::Get().Data();
    bool blocked = false;
    if (!warp.blockOnAlertEvent.empty()) {
        if (quests.IsStealthAlertTriggered(warp.blockOnAlertEvent)) {
            bool questDone = !warp.blockUntilQuestCompleted.empty() &&
                             quests.GetQuestStatus(warp.blockUntilQuestCompleted) == QuestStatus::Completed;
            // Also unseal if the quest's named alt-kill target (e.g. Podu Captain) is already permanently defeated
            bool namedAltAlreadyDead = false;
            if (!questDone && !warp.blockUntilQuestCompleted.empty()) {
                if (const QuestSpec* qSpec = data.GetQuestSpec(warp.blockUntilQuestCompleted)) {
                    const auto& ent = GameManager::Get().Entities();
                    for (const auto& obj : qSpec->objectives) {
                        if (obj.type == "stealth" && !obj.altKillTargetId.empty() &&
                            ent.IsNamedMonsterDefeated(obj.altKillTargetId)) {
                            namedAltAlreadyDead = true;
                            break;
                        }
                    }
                }
            }
            if (!questDone && !namedAltAlreadyDead) {
                blocked = true;
            }
        }
    } else if (!warp.blockUntilQuestCompleted.empty()) {
        if (quests.GetQuestStatus(warp.blockUntilQuestCompleted) != QuestStatus::Completed) {
            blocked = true;
        }
    }
    if (blocked && outReason) {
        *outReason = !warp.blockToastKey.empty()
            ? data.GetText(warp.blockToastKey)
            : data.GetText("toast.warp_blocked_default");
    }
    return blocked;
}

bool MapManager::FindNearestSpecialTile(Vector2 worldPos, const std::string& specialType, float rangeTiles, int& outTx, int& outTy) const {
    int cx = static_cast<int>(std::floor(worldPos.x / static_cast<float>(m_tileSize)));
    int cy = static_cast<int>(std::floor(worldPos.y / static_cast<float>(m_tileSize)));
    float maxDistPx = rangeTiles * static_cast<float>(m_tileSize);
    float bestDistSq = maxDistPx * maxDistPx;
    int r = static_cast<int>(std::ceil(rangeTiles)) + 1;
    bool found = false;

    for (int ty = cy - r; ty <= cy + r; ++ty) {
        for (int tx = cx - r; tx <= cx + r; ++tx) {
            int tid = GetTileAt(tx, ty);
            if (tid < 0) continue;
            const TileSpec* ts = GameManager::Get().Data().GetTileSpec(tid);
            if (ts && ts->special == specialType) {
                Vector2 c = TileToWorldCenter(tx, ty);
                float dx = c.x - worldPos.x;
                float dy = c.y - worldPos.y;
                float d2 = dx * dx + dy * dy;
                if (d2 <= bestDistSq) {
                    bestDistSq = d2;
                    outTx = tx;
                    outTy = ty;
                    found = true;
                }
            }
        }
    }
    return found;
}

bool MapManager::IsNearSpecialTile(Vector2 worldPos, const std::string& specialType, float rangeTiles) const {
    int tx = 0, ty = 0;
    return FindNearestSpecialTile(worldPos, specialType, rangeTiles, tx, ty);
}

void MapManager::EvictOldestChunkIfNeeded() {
    while (m_chunkCache.size() >= kMaxCachedChunks) {
        auto oldestIt = m_chunkCache.end();
        for (auto it = m_chunkCache.begin(); it != m_chunkCache.end(); ++it) {
            if (oldestIt == m_chunkCache.end() || it->second.lastUsedFrame < oldestIt->second.lastUsedFrame) {
                oldestIt = it;
            }
        }
        if (oldestIt == m_chunkCache.end()) break;
        if (oldestIt->second.valid && oldestIt->second.rt.id != 0) {
            UnloadRenderTexture(oldestIt->second.rt);
        }
        m_chunkCache.erase(oldestIt);
    }
}

MapManager::TileChunkCache* MapManager::GetOrBakeChunk(int cx, int cy) {
    uint64_t key = MakeChunkKey(cx, cy);
    auto it = m_chunkCache.find(key);
    if (it != m_chunkCache.end() && it->second.valid) {
        it->second.lastUsedFrame = m_renderFrameCounter;
        return &it->second;
    }

    if (!IsWindowReady()) return nullptr;
    EvictOldestChunkIfNeeded();

    int startTx = cx * kChunkTiles;
    int startTy = cy * kChunkTiles;
    int tilesW = std::min(kChunkTiles, m_width - startTx);
    int tilesH = std::min(kChunkTiles, m_height - startTy);
    if (tilesW <= 0 || tilesH <= 0) return nullptr;

    RenderTexture2D rt = LoadRenderTexture(tilesW * m_tileSize, tilesH * m_tileSize);
    if (rt.id == 0) return nullptr;
    SetTextureFilter(rt.texture, TEXTURE_FILTER_POINT);

    auto& data = GameManager::Get().Data();
    auto& res = GameManager::Get().Resources();

    // Bake static tile textures untinted (WHITE) so dynamic region ambient tint applies at draw time without re-baking
    BeginTextureMode(rt);
    ClearBackground(BLANK);
    for (int ly = 0; ly < tilesH; ++ly) {
        for (int lx = 0; lx < tilesW; ++lx) {
            int tid = GetTileAt(startTx + lx, startTy + ly);
            const TileSpec* ts = data.GetTileSpec(tid);
            if (!ts) continue;
            const Texture2D& tex = res.GetTexture(ts->artId);
            Rectangle src{0.0f, 0.0f, static_cast<float>(tex.width), static_cast<float>(tex.height)};
            Rectangle dst{
                static_cast<float>(lx * m_tileSize),
                static_cast<float>(ly * m_tileSize),
                static_cast<float>(m_tileSize),
                static_cast<float>(m_tileSize)
            };
            DrawTexturePro(tex, src, dst, Vector2{0, 0}, 0.0f, WHITE);
        }
    }
    EndTextureMode();

    TileChunkCache entry;
    entry.rt = rt;
    entry.cx = cx;
    entry.cy = cy;
    entry.tilesW = tilesW;
    entry.tilesH = tilesH;
    entry.lastUsedFrame = m_renderFrameCounter;
    entry.valid = true;

    auto inserted = m_chunkCache.emplace(key, entry);
    return &inserted.first->second;
}

void MapManager::RenderAnimatedTileOverlays(int minTx, int maxTx, int minTy, int maxTy) const {
    const auto& data = GameManager::Get().Data();
    for (int ty = minTy; ty <= maxTy; ++ty) {
        for (int tx = minTx; tx <= maxTx; ++tx) {
            int tid = m_grid[ty][tx];
            const TileSpec* ts = data.GetTileSpec(tid);
            if (!ts) continue;

            float px = static_cast<float>(tx * m_tileSize);
            float py = static_cast<float>(ty * m_tileSize);

            if (ts->special == "portal") {
                float pulse = 0.5f + 0.5f * std::sin(m_animTime * 4.5f + tx + ty);
                Color glow = (tid == 15)
                    ? Color{255, 70, 60, static_cast<unsigned char>(50 + 55 * pulse)}
                    : Color{70, 190, 255, static_cast<unsigned char>(50 + 55 * pulse)};
                DrawCircleLines(static_cast<int>(px + m_tileSize * 0.5f),
                                static_cast<int>(py + m_tileSize * 0.5f),
                                9.0f + pulse * 4.0f, glow);
            } else if (ts->special == "lava") {
                float pulse = 0.5f + 0.5f * std::sin(m_animTime * 3.0f + tx * 0.7f + ty * 1.1f);
                DrawRectangle(static_cast<int>(px), static_cast<int>(py), m_tileSize, m_tileSize,
                              Color{255, 120, 20, static_cast<unsigned char>(25 * pulse)});
            } else if (ts->special == "heal") {
                float pulse = 0.5f + 0.5f * std::sin(m_animTime * 3.5f);
                DrawCircleLines(static_cast<int>(px + m_tileSize * 0.5f),
                                static_cast<int>(py + m_tileSize * 0.5f),
                                10.0f + pulse * 4.0f, Color{90, 235, 255, 110});
            }
        }
    }
}

void MapManager::PrepareVisibleChunks() {
    if (!m_currentMapSpec || m_width <= 0 || m_height <= 0 || !IsWindowReady()) return;

    ++m_renderFrameCounter;
    Rectangle vis = GetVisibleWorldRect(static_cast<float>(m_tileSize * 2));
    int minTx = std::clamp(static_cast<int>(std::floor(vis.x / static_cast<float>(m_tileSize))), 0, m_width - 1);
    int maxTx = std::clamp(static_cast<int>(std::floor((vis.x + vis.width) / static_cast<float>(m_tileSize))), 0, m_width - 1);
    int minTy = std::clamp(static_cast<int>(std::floor(vis.y / static_cast<float>(m_tileSize))), 0, m_height - 1);
    int maxTy = std::clamp(static_cast<int>(std::floor((vis.y + vis.height) / static_cast<float>(m_tileSize))), 0, m_height - 1);

    int minCx = minTx / kChunkTiles;
    int maxCx = maxTx / kChunkTiles;
    int minCy = minTy / kChunkTiles;
    int maxCy = maxTy / kChunkTiles;

    for (int cy = minCy; cy <= maxCy; ++cy) {
        for (int cx = minCx; cx <= maxCx; ++cx) {
            GetOrBakeChunk(cx, cy);
        }
    }
}

void MapManager::Render() {
    if (!m_currentMapSpec || m_width <= 0 || m_height <= 0) return;

    // Frustum culling: compute only visible tiles inside camera viewport (+ 2-tile safety margin)
    Rectangle vis = GetVisibleWorldRect(static_cast<float>(m_tileSize * 2));
    int minTx = std::clamp(static_cast<int>(std::floor(vis.x / static_cast<float>(m_tileSize))), 0, m_width - 1);
    int maxTx = std::clamp(static_cast<int>(std::floor((vis.x + vis.width) / static_cast<float>(m_tileSize))), 0, m_width - 1);
    int minTy = std::clamp(static_cast<int>(std::floor(vis.y / static_cast<float>(m_tileSize))), 0, m_height - 1);
    int maxTy = std::clamp(static_cast<int>(std::floor((vis.y + vis.height) / static_cast<float>(m_tileSize))), 0, m_height - 1);

    m_lastVisibleTileCount = (maxTx - minTx + 1) * (maxTy - minTy + 1);
    m_lastDrawnChunkCount = 0;

    int minCx = minTx / kChunkTiles;
    int maxCx = maxTx / kChunkTiles;
    int minCy = minTy / kChunkTiles;
    int maxCy = maxTy / kChunkTiles;

    Color tint = m_currentAmbientTint;
    bool allChunksRendered = true;

    for (int cy = minCy; cy <= maxCy; ++cy) {
        for (int cx = minCx; cx <= maxCx; ++cx) {
            uint64_t key = MakeChunkKey(cx, cy);
            auto it = m_chunkCache.find(key);
            if (it == m_chunkCache.end() || !it->second.valid) {
                allChunksRendered = false;
                continue;
            }
            TileChunkCache* chunk = &it->second;
            chunk->lastUsedFrame = m_renderFrameCounter;
            float wx = static_cast<float>(cx * kChunkTiles * m_tileSize);
            float wy = static_cast<float>(cy * kChunkTiles * m_tileSize);
            // OpenGL RenderTexture2D is Y-flipped; negative source height flips right-side up
            Rectangle src{
                0.0f, 0.0f,
                static_cast<float>(chunk->rt.texture.width),
                -static_cast<float>(chunk->rt.texture.height)
            };
            Rectangle dst{
                wx, wy,
                static_cast<float>(chunk->tilesW * m_tileSize),
                static_cast<float>(chunk->tilesH * m_tileSize)
            };
            DrawTexturePro(chunk->rt.texture, src, dst, Vector2{0, 0}, 0.0f, tint);
            ++m_lastDrawnChunkCount;
        }
    }

    // Fallback direct frustum-culled tile rendering if RenderTexture2D could not be allocated
    if (!allChunksRendered) {
        auto& data = GameManager::Get().Data();
        auto& res = GameManager::Get().Resources();
        for (int ty = minTy; ty <= maxTy; ++ty) {
            for (int tx = minTx; tx <= maxTx; ++tx) {
                int tid = m_grid[ty][tx];
                const TileSpec* ts = data.GetTileSpec(tid);
                if (!ts) continue;
                const Texture2D& tex = res.GetTexture(ts->artId);
                Rectangle src{0.0f, 0.0f, static_cast<float>(tex.width), static_cast<float>(tex.height)};
                Rectangle dst{
                    static_cast<float>(tx * m_tileSize),
                    static_cast<float>(ty * m_tileSize),
                    static_cast<float>(m_tileSize),
                    static_cast<float>(m_tileSize)
                };
                DrawTexturePro(tex, src, dst, Vector2{0, 0}, 0.0f, tint);
            }
        }
    }

    // Draw animated overlays (portals, lava pulse, healing well shimmer) only inside visible frustum
    RenderAnimatedTileOverlays(minTx, maxTx, minTy, maxTy);
}

void MapManager::RenderWarpLabels() const {
    if (!m_currentMapSpec || m_currentMapSpec->warps.empty()) return;

    const auto& data = GameManager::Get().Data();
    const auto& res = GameManager::Get().Resources();
    const auto& entities = GameManager::Get().Entities();
    const auto& input = GameManager::Get().Input();

    const Vector2 playerPos = entities.GetPlayer().pos;
    const bool npcHasPriority = (entities.FindNearestInteractableNpc(54.0f) != nullptr);
    const std::string interactKeyName = InputManager::GetKeyDisplayName(input.GetPrimaryKey(InputAction::Interact));

    // Group contiguous/nearby multi-tile warps sharing (targetMap, label, interactOnly) so 2-tile gates draw 1 centered label
    struct WarpCluster {
        const WarpSpec* rep = nullptr;
        float sumX = 0.0f;
        float minTopY = 0.0f;
        int count = 0;
        float minDistPx = std::numeric_limits<float>::max();
        int repTileId = 0;
        std::vector<std::pair<int, int>> tiles;
    };

    std::vector<WarpCluster> clusters;
    clusters.reserve(m_currentMapSpec->warps.size());

    for (const auto& w : m_currentMapSpec->warps) {
        Vector2 c = TileToWorldCenter(w.tileX, w.tileY);
        float dx = c.x - playerPos.x;
        float dy = c.y - playerPos.y;
        float distPx = std::sqrt(dx * dx + dy * dy);
        if (distPx > kWarpLabelRangePx) continue;

        float topY = static_cast<float>(w.tileY * m_tileSize);
        int tid = GetTileAt(w.tileX, w.tileY);

        WarpCluster* matched = nullptr;
        for (auto& cl : clusters) {
            if (cl.rep->targetMap == w.targetMap &&
                cl.rep->label == w.label &&
                cl.rep->interactOnly == w.interactOnly) {
                for (const auto& t : cl.tiles) {
                    if (std::abs(t.first - w.tileX) <= 2 && std::abs(t.second - w.tileY) <= 2) {
                        matched = &cl;
                        break;
                    }
                }
                if (matched) break;
            }
        }

        if (matched) {
            matched->sumX += c.x;
            matched->minTopY = std::min(matched->minTopY, topY);
            matched->count += 1;
            matched->minDistPx = std::min(matched->minDistPx, distPx);
            matched->tiles.emplace_back(w.tileX, w.tileY);
        } else {
            WarpCluster cl;
            cl.rep = &w;
            cl.sumX = c.x;
            cl.minTopY = topY;
            cl.count = 1;
            cl.minDistPx = distPx;
            cl.repTileId = tid;
            cl.tiles.emplace_back(w.tileX, w.tileY);
            clusters.push_back(std::move(cl));
        }
    }

    auto scaleAlpha = [](Color c, float factor) -> Color {
        c.a = static_cast<unsigned char>(std::clamp(static_cast<int>(std::round(c.a * factor)), 0, 255));
        return c;
    };

    for (const auto& cl : clusters) {
        float fadeStart = kWarpLabelRangePx * 0.68f;
        float alphaFactor = (cl.minDistPx <= fadeStart)
            ? 1.0f
            : std::clamp((kWarpLabelRangePx - cl.minDistPx) / (kWarpLabelRangePx - fadeStart), 0.0f, 1.0f);
        if (alphaFactor <= 0.02f) continue;

        std::string title = cl.rep->label;
        if (title.empty()) {
            if (const MapSpec* targetSpec = data.GetMapSpec(cl.rep->targetMap)) {
                title = targetSpec->name;
            } else {
                title = data.GetText("world.warp_enter_fallback");
            }
        }

        bool blocked = IsWarpBlocked(*cl.rep);
        bool canInteractNow = !blocked &&
                              cl.rep->interactOnly &&
                              (cl.minDistPx <= kWarpInteractRangePx) &&
                              !npcHasPriority;

        std::string displayText = blocked
            ? data.FormatText("world.warp_blocked_fmt", {title})
            : (canInteractNow
                ? data.FormatText("world.warp_interact_fmt", {interactKeyName, title})
                : title);

        float fontSize = (canInteractNow || blocked) ? 11.0f : 10.0f;
        float textW = res.MeasureTextKR(displayText, fontSize);
        float padX = 7.0f;
        float pillW = textW + padX * 2.0f;
        float pillH = (canInteractNow || blocked) ? 18.0f : 16.0f;
        float centerX = cl.sumX / static_cast<float>(cl.count);
        float bobY = std::sin(m_animTime * (canInteractNow ? 4.2f : 2.6f)) * (canInteractNow ? 1.8f : 1.0f);
        float pillX = centerX - pillW * 0.5f;
        float pillY = cl.minTopY - pillH - 6.0f + bobY;

        Color bgColor{16, 18, 26, 212};
        Color borderColor{115, 195, 235, 210};
        Color textColor{195, 240, 255, 255};

        if (blocked) {
            bgColor = Color{46, 12, 14, 236};
            borderColor = Color{245, 78, 66, 245};
            textColor = Color{255, 206, 198, 255};
        } else if (canInteractNow) {
            bgColor = Color{28, 22, 14, 232};
            borderColor = Color{242, 202, 112, 245};
            textColor = Color{255, 240, 178, 255};
        } else if (cl.rep->interactOnly) {
            bgColor = Color{22, 19, 16, 208};
            borderColor = Color{192, 168, 122, 195};
            textColor = Color{245, 232, 198, 255};
        } else if (cl.repTileId == 15) {
            bgColor = Color{28, 14, 16, 216};
            borderColor = Color{238, 108, 92, 220};
            textColor = Color{255, 198, 182, 255};
        }

        // Visual threshold glow (red seal barrier when blocked, or warm ring for interact_only doorways)
        if (blocked) {
            float pulse = 0.5f + 0.5f * std::sin(m_animTime * 5.2f);
            Color sealCol = scaleAlpha(Color{245, 68, 56, static_cast<unsigned char>(150 + 80 * pulse)}, alphaFactor);
            for (const auto& t : cl.tiles) {
                Vector2 tc = TileToWorldCenter(t.first, t.second);
                DrawCircleLines(static_cast<int>(tc.x), static_cast<int>(tc.y), 12.0f + pulse * 2.5f, sealCol);
                DrawLineEx(Vector2{tc.x - 8.0f, tc.y - 8.0f}, Vector2{tc.x + 8.0f, tc.y + 8.0f}, 2.0f, sealCol);
                DrawLineEx(Vector2{tc.x + 8.0f, tc.y - 8.0f}, Vector2{tc.x - 8.0f, tc.y + 8.0f}, 2.0f, sealCol);
            }
        } else if (cl.rep->interactOnly) {
            float pulse = 0.5f + 0.5f * std::sin(m_animTime * 4.0f);
            Color ringColor = canInteractNow
                ? scaleAlpha(Color{255, 220, 120, static_cast<unsigned char>(135 + 75 * pulse)}, alphaFactor)
                : scaleAlpha(Color{230, 200, 135, static_cast<unsigned char>(65 + 45 * pulse)}, alphaFactor);
            for (const auto& t : cl.tiles) {
                Vector2 tc = TileToWorldCenter(t.first, t.second);
                DrawCircleLines(static_cast<int>(tc.x), static_cast<int>(tc.y),
                                9.0f + pulse * 2.5f, ringColor);
            }
        }

        Rectangle pill{pillX, pillY, pillW, pillH};
        DrawRectangleRounded(pill, 0.35f, 4, scaleAlpha(bgColor, alphaFactor));
        DrawRectangleRoundedLinesEx(pill, 0.35f, 4, 1.0f, scaleAlpha(borderColor, alphaFactor));

        // Downward pointer notch towards the portal/doorway
        Vector2 v1{centerX - 3.5f, pillY + pillH};
        Vector2 v2{centerX + 3.5f, pillY + pillH};
        Vector2 v3{centerX, pillY + pillH + 3.5f};
        DrawTriangle(v1, v3, v2, scaleAlpha(borderColor, alphaFactor));

        res.DrawTextKR(displayText,
                       pillX + padX,
                       pillY + (pillH - fontSize) * 0.5f - 0.5f,
                       fontSize,
                       scaleAlpha(textColor, alphaFactor));
    }
}

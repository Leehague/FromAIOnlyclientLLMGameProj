#pragma once

#include "raylib.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

// Lightweight 2D Uniform Spatial Grid for Open-World AOI (Active Bubble & Fast Neighbor Queries).
// Reuses preallocated bucket capacities across frames for zero per-frame heap churn.
class SpatialGrid {
public:
    void Configure(float worldWidthPx, float worldHeightPx, float cellSizePx = 512.0f) {
        m_cellSize = std::max(64.0f, cellSizePx);
        m_cols = std::max(1, static_cast<int>(std::ceil(std::max(1.0f, worldWidthPx) / m_cellSize)));
        m_rows = std::max(1, static_cast<int>(std::ceil(std::max(1.0f, worldHeightPx) / m_cellSize)));
        m_cells.assign(static_cast<size_t>(m_cols * m_rows), {});
        m_totalInserted = 0;
    }

    void ClearEntries() {
        for (auto& bucket : m_cells) {
            bucket.clear();
        }
        m_totalInserted = 0;
    }

    void Insert(size_t index, Vector2 pos) {
        if (m_cells.empty()) return;
        int cx = std::clamp(static_cast<int>(std::floor(pos.x / m_cellSize)), 0, m_cols - 1);
        int cy = std::clamp(static_cast<int>(std::floor(pos.y / m_cellSize)), 0, m_rows - 1);
        m_cells[static_cast<size_t>(cy * m_cols + cx)].push_back(index);
        ++m_totalInserted;
    }

    void QueryRect(Rectangle rect, std::vector<size_t>& outIndices) const {
        outIndices.clear();
        if (m_cells.empty()) return;
        int minCx = std::clamp(static_cast<int>(std::floor(rect.x / m_cellSize)), 0, m_cols - 1);
        int maxCx = std::clamp(static_cast<int>(std::floor((rect.x + rect.width) / m_cellSize)), 0, m_cols - 1);
        int minCy = std::clamp(static_cast<int>(std::floor(rect.y / m_cellSize)), 0, m_rows - 1);
        int maxCy = std::clamp(static_cast<int>(std::floor((rect.y + rect.height) / m_cellSize)), 0, m_rows - 1);

        for (int cy = minCy; cy <= maxCy; ++cy) {
            for (int cx = minCx; cx <= maxCx; ++cx) {
                const auto& bucket = m_cells[static_cast<size_t>(cy * m_cols + cx)];
                outIndices.insert(outIndices.end(), bucket.begin(), bucket.end());
            }
        }
    }

    void QueryCircle(Vector2 center, float radius, std::vector<size_t>& outIndices) const {
        float r = std::max(0.0f, radius);
        QueryRect(Rectangle{center.x - r, center.y - r, r * 2.0f, r * 2.0f}, outIndices);
    }

    int GetCols() const { return m_cols; }
    int GetRows() const { return m_rows; }
    float GetCellSize() const { return m_cellSize; }
    size_t GetTotalInserted() const { return m_totalInserted; }

private:
    float m_cellSize = 512.0f;
    int m_cols = 0;
    int m_rows = 0;
    size_t m_totalInserted = 0;
    std::vector<std::vector<size_t>> m_cells;
};

#pragma once

// A* patrol pathfinding over the city level, built on MicroPather (vendored
// verbatim from tmp/apocalyx/micropather/ — Lee Thomason's small
// dependency-free A* solver) and CollisionSystem::pointInside() (already
// in scene/Collision.hpp, unused until now — odd-parity ray test, tells us
// whether a point sits inside solid geometry or out in the open).
//
// CityGraph turns the level into a 2D walkability grid, sampled ONCE at
// startup (pointInside() per cell center, not a raycast per graph edge per
// frame — geometry is static, so this is correct forever, no Reset()
// needed). MicroPather::Solve() then finds a route between any two
// reachable cells; find_path() below is the convenience wrapper game code
// actually calls, snapping hand-picked world positions (spawn points,
// patrol waypoints — coordinates nobody actually verified against the real
// level geometry) onto the nearest walkable cell instead of trusting them
// blind, which is exactly what caused enemies to walk through walls before
// this existed.
//
// Deliberately game-local (see main.cpp's own doc comments on why enemy AI
// stays engine-primitive-only) — this is not a general engine navmesh
// feature, just this level's own graph.

#include "micropather.h"
#include "scene/Collision.hpp"
#include <cstdint>
#include <vector>

class CityGraph : public micropather::Graph
{
public:
    // Samples worldCollision.pointInside() at height `sampleY` over
    // `bounds`'s XZ extent (levelMesh->bounds()) at `cellSize` spacing.
    void build(const CollisionSystem& col, const BoundingBox& bounds, float cellSize, float sampleY)
    {
        m_cellSize = cellSize;
        m_origin = Vec3(bounds.min.x, sampleY, bounds.min.z);
        m_w = (int)((bounds.max.x - bounds.min.x) / cellSize) + 1;
        m_h = (int)((bounds.max.z - bounds.min.z) / cellSize) + 1;
        if (m_w < 1) m_w = 1;
        if (m_h < 1) m_h = 1;

        m_walkable.assign((size_t)m_w * (size_t)m_h, false);
        m_walkableCount = 0;
        for (int cz = 0; cz < m_h; ++cz)
        {
            for (int cx = 0; cx < m_w; ++cx)
            {
                bool open = !col.pointInside(cellCenter(cx, cz));
                m_walkable[(size_t)cz * (size_t)m_w + (size_t)cx] = open;
                if (open) ++m_walkableCount;
            }
        }
    }

    int cellCount() const { return m_w * m_h; }
    int walkableCount() const { return m_walkableCount; }

    bool worldToCell(const Vec3& pos, int& cx, int& cz) const
    {
        cx = (int)floorf((pos.x - m_origin.x) / m_cellSize);
        cz = (int)floorf((pos.z - m_origin.z) / m_cellSize);
        return inBounds(cx, cz);
    }

    Vec3 cellCenter(int cx, int cz) const
    {
        return Vec3(m_origin.x + ((float)cx + 0.5f) * m_cellSize, m_origin.y,
                    m_origin.z + ((float)cz + 0.5f) * m_cellSize);
    }

    bool inBounds(int cx, int cz) const { return cx >= 0 && cx < m_w && cz >= 0 && cz < m_h; }

    bool isWalkable(int cx, int cz) const
    {
        return inBounds(cx, cz) && m_walkable[(size_t)cz * (size_t)m_w + (size_t)cx];
    }

    void* stateOf(int cx, int cz) const { return (void*)(intptr_t)((intptr_t)cz * (intptr_t)m_w + (intptr_t)cx); }

    void cellOf(void* state, int& cx, int& cz) const
    {
        intptr_t idx = (intptr_t)state;
        cx = (int)(idx % m_w);
        cz = (int)(idx / m_w);
    }

    // BFS ring search outward from `pos`'s cell to the nearest walkable
    // one — spawn points/waypoints get snapped onto the graph instead of
    // silently starting off it.
    bool nearestWalkable(const Vec3& pos, int& outCx, int& outCz) const
    {
        int cx = (int)floorf((pos.x - m_origin.x) / m_cellSize);
        int cz = (int)floorf((pos.z - m_origin.z) / m_cellSize);
        if (cx < 0) cx = 0;
        if (cx >= m_w) cx = m_w - 1;
        if (cz < 0) cz = 0;
        if (cz >= m_h) cz = m_h - 1;

        if (isWalkable(cx, cz))
        {
            outCx = cx;
            outCz = cz;
            return true;
        }

        int maxRadius = m_w > m_h ? m_w : m_h;
        for (int radius = 1; radius <= maxRadius; ++radius)
        {
            for (int dz = -radius; dz <= radius; ++dz)
            {
                for (int dx = -radius; dx <= radius; ++dx)
                {
                    // ring only — interior of this radius was already checked
                    if (dx > -radius && dx < radius && dz > -radius && dz < radius) continue;
                    if (isWalkable(cx + dx, cz + dz))
                    {
                        outCx = cx + dx;
                        outCz = cz + dz;
                        return true;
                    }
                }
            }
        }
        return false;
    }

    float LeastCostEstimate(void* a, void* b) override
    {
        int ax, az, bx, bz;
        cellOf(a, ax, az);
        cellOf(b, bx, bz);
        float dx = (float)(ax - bx), dz = (float)(az - bz);
        return sqrtf(dx * dx + dz * dz);
    }

    void AdjacentCost(void* state, std::vector<micropather::StateCost>* adj) override
    {
        int cx, cz;
        cellOf(state, cx, cz);
        for (int dz = -1; dz <= 1; ++dz)
        {
            for (int dx = -1; dx <= 1; ++dx)
            {
                if (dx == 0 && dz == 0) continue;
                int nx = cx + dx, nz = cz + dz;
                if (!isWalkable(nx, nz)) continue; // omit blocked/out-of-range neighbors entirely
                float cost = (dx != 0 && dz != 0) ? 1.41421356f : 1.f;
                adj->push_back({stateOf(nx, nz), cost});
            }
        }
    }

private:
    int m_w = 0, m_h = 0;
    float m_cellSize = 2.f;
    Vec3 m_origin;
    std::vector<bool> m_walkable;
    int m_walkableCount = 0;
};

// Snaps `from`/`to` onto their nearest walkable cells, runs one Solve(),
// and converts the resulting state list back to world-space cell centers.
// false (outPath left empty) on no route, no reachable endpoint, or start
// and end snapping to the same cell.
inline bool find_path(micropather::MicroPather& pather, CityGraph& graph, const Vec3& from,
                      const Vec3& to, std::vector<Vec3>& outPath)
{
    outPath.clear();
    int fx, fz, tx, tz;
    if (!graph.nearestWalkable(from, fx, fz)) return false;
    if (!graph.nearestWalkable(to, tx, tz)) return false;

    std::vector<void*> path;
    float cost = 0.f;
    int result = pather.Solve(graph.stateOf(fx, fz), graph.stateOf(tx, tz), &path, &cost);
    if (result != micropather::MicroPather::SOLVED) return false;

    outPath.reserve(path.size());
    for (void* s : path)
    {
        int cx, cz;
        graph.cellOf(s, cx, cz);
        outPath.push_back(graph.cellCenter(cx, cz));
    }
    return true;
}

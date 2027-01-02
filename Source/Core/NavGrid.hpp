#pragma once

#include "Core/Scene.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace Pi {

struct NavGridConfig {
    float halfExtent = 60.0f;
    float cellSize = 1.5f;
    float maxSlope = 0.65f;
    float agentRadius = 0.65f;
    std::string heightmapPngPath;
    float minY = 0.0f;
    float maxY = 24.0f;
};

struct NavGridStats {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t walkableCells = 0;
    uint32_t blockedCells = 0;
};

class NavGrid {
public:
    bool Bake(const Scene& scene, const NavGridConfig& cfg, std::string& outError);
    bool FindPath(
        const std::array<float, 3>& start,
        const std::array<float, 3>& goal,
        std::vector<std::array<float, 3>>& outPath) const;

    // Runtime dynamic obstacle updates (e.g. moving doors, vehicles, dropped crates)
    void SetObstacleCircle(float worldX, float worldZ, float radius, bool blocked = true);
    void SetObstacleBox(float minX, float minZ, float maxX, float maxZ, bool blocked = true);
    bool IsPointWalkable(float worldX, float worldZ) const;

    const NavGridStats& Stats() const { return stats_; }
    bool IsBaked() const { return baked_; }
    void Clear();

private:
    bool InBounds(int gx, int gz) const;
    bool IsWalkable(int gx, int gz) const;
    bool HasLineOfSight(int x0, int z0, int x1, int z1) const;
    std::array<float, 3> CellToWorld(int gx, int gz) const;
    std::pair<int, int> WorldToCell(float wx, float wz) const;
    bool SnapToWalkable(int& gx, int& gz, int maxRadius = 8) const;

    NavGridConfig cfg_{};
    NavGridStats stats_{};
    std::vector<uint8_t> walkable_;
    std::vector<float> heights_;
    bool baked_ = false;
};

} // namespace Pi

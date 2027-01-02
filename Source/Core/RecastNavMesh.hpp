#pragma once

#include <array>
#include <cstdint>
#include <vector>

class dtNavMesh;
class dtNavMeshQuery;

namespace Pi {

struct RecastConfig {
    float cellSize = 0.3f;
    float cellHeight = 0.2f;
    float agentHeight = 1.8f;
    float agentRadius = 0.4f;
    float agentMaxClimb = 0.5f;
    float agentMaxSlope = 45.0f;
};

// Phase 4: Recast & Detour 3D NavMesh builder + A* pathfinder.
class RecastNavMesh {
public:
    RecastNavMesh() = default;
    ~RecastNavMesh();

    RecastNavMesh(const RecastNavMesh&) = delete;
    RecastNavMesh& operator=(const RecastNavMesh&) = delete;

    // Builds a 3D NavMesh from world-space triangle soup (positions: x,y,z).
    bool Build(
        const std::vector<float>& verticesXYZ,
        const std::vector<int>& indices,
        const RecastConfig& cfg = RecastConfig{});

    bool IsBuilt() const { return navMesh_ != nullptr && navQuery_ != nullptr; }

    // Finds a 3D path across the built NavMesh.
    bool FindPath(
        const std::array<float, 3>& start,
        const std::array<float, 3>& end,
        std::vector<std::array<float, 3>>& outWaypoints) const;

    void Clear();

private:
    dtNavMesh* navMesh_ = nullptr;
    dtNavMeshQuery* navQuery_ = nullptr;
};

} // namespace Pi

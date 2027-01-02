#include "Core/NavGrid.hpp"
#include "Core/ImageIO.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>

namespace Pi {

namespace {

float SampleImageBilinear(const ImageRGBA& img, float u, float v) {
    u = std::clamp(u, 0.0f, 1.0f);
    v = std::clamp(v, 0.0f, 1.0f);
    const float fx = u * static_cast<float>(img.width - 1);
    const float fy = v * static_cast<float>(img.height - 1);
    const uint32_t x0 = static_cast<uint32_t>(std::floor(fx));
    const uint32_t y0 = static_cast<uint32_t>(std::floor(fy));
    const uint32_t x1 = std::min(x0 + 1u, img.width - 1u);
    const uint32_t y1 = std::min(y0 + 1u, img.height - 1u);
    const float tx = fx - static_cast<float>(x0);
    const float ty = fy - static_cast<float>(y0);
    auto at = [&](uint32_t x, uint32_t y) -> float {
        const size_t idx = (static_cast<size_t>(y) * img.width + x) * 4u;
        return static_cast<float>(img.pixels[idx]) / 255.0f;
    };
    const float c0 = at(x0, y0) + (at(x1, y0) - at(x0, y0)) * tx;
    const float c1 = at(x0, y1) + (at(x1, y1) - at(x0, y1)) * tx;
    return c0 + (c1 - c0) * ty;
}

} // namespace

void NavGrid::Clear() {
    walkable_.clear();
    heights_.clear();
    stats_ = NavGridStats{};
    baked_ = false;
}

bool NavGrid::InBounds(int gx, int gz) const {
    return gx >= 0 && gz >= 0 && gx < static_cast<int>(stats_.width) && gz < static_cast<int>(stats_.height);
}

bool NavGrid::IsWalkable(int gx, int gz) const {
    if (!InBounds(gx, gz)) return false;
    return walkable_[static_cast<size_t>(gz) * stats_.width + static_cast<size_t>(gx)] != 0;
}

std::array<float, 3> NavGrid::CellToWorld(int gx, int gz) const {
    const float wx = -cfg_.halfExtent + (static_cast<float>(gx) + 0.5f) * cfg_.cellSize;
    const float wz = -cfg_.halfExtent + (static_cast<float>(gz) + 0.5f) * cfg_.cellSize;
    const float wy = InBounds(gx, gz) ? heights_[static_cast<size_t>(gz) * stats_.width + static_cast<size_t>(gx)] : 0.0f;
    return {wx, wy, wz};
}

std::pair<int, int> NavGrid::WorldToCell(float wx, float wz) const {
    const int gx = static_cast<int>(std::floor((wx + cfg_.halfExtent) / cfg_.cellSize));
    const int gz = static_cast<int>(std::floor((wz + cfg_.halfExtent) / cfg_.cellSize));
    return {std::clamp(gx, 0, static_cast<int>(stats_.width) - 1),
            std::clamp(gz, 0, static_cast<int>(stats_.height) - 1)};
}

bool NavGrid::SnapToWalkable(int& gx, int& gz, int maxRadius) const {
    if (IsWalkable(gx, gz)) return true;
    int bestX = gx, bestZ = gz;
    int bestD2 = std::numeric_limits<int>::max();
    for (int r = 1; r <= maxRadius; ++r) {
        for (int dz = -r; dz <= r; ++dz) {
            for (int dx = -r; dx <= r; ++dx) {
                if (std::abs(dx) != r && std::abs(dz) != r) continue;
                const int nx = gx + dx, nz = gz + dz;
                if (IsWalkable(nx, nz)) {
                    const int d2 = dx * dx + dz * dz;
                    if (d2 < bestD2) {
                        bestD2 = d2;
                        bestX = nx;
                        bestZ = nz;
                    }
                }
            }
        }
        if (bestD2 < std::numeric_limits<int>::max()) {
            gx = bestX;
            gz = bestZ;
            return true;
        }
    }
    return false;
}

bool NavGrid::Bake(const Scene& scene, const NavGridConfig& cfg, std::string& outError) {
    Clear();
    cfg_ = cfg;
    cfg_.halfExtent = std::max(4.0f, cfg_.halfExtent);
    cfg_.cellSize = std::max(0.25f, cfg_.cellSize);
    cfg_.agentRadius = std::max(0.0f, cfg_.agentRadius);

    const uint32_t dim = static_cast<uint32_t>(std::clamp(
        static_cast<int>(std::ceil((cfg_.halfExtent * 2.0f) / cfg_.cellSize)), 4, 256));
    cfg_.cellSize = (cfg_.halfExtent * 2.0f) / static_cast<float>(dim);
    stats_.width = dim;
    stats_.height = dim;
    const size_t total = static_cast<size_t>(dim) * dim;
    walkable_.assign(total, 1u);
    heights_.assign(total, 0.0f);

    bool hasHm = false;
    ImageRGBA hm;
    if (!cfg_.heightmapPngPath.empty()) {
        std::string err;
        if (ImageIO::LoadPng(cfg_.heightmapPngPath, hm, err) && hm.width > 1 && hm.height > 1) {
            hasHm = true;
        } else {
            outError = "NavGrid failed to load heightmap: " + cfg_.heightmapPngPath;
            return false;
        }
    }

    const float span = cfg_.halfExtent * 2.0f;
    const float hRange = std::max(cfg_.maxY - cfg_.minY, 0.1f);
    for (uint32_t gz = 0; gz < dim; ++gz) {
        const float wz = -cfg_.halfExtent + (static_cast<float>(gz) + 0.5f) * cfg_.cellSize;
        for (uint32_t gx = 0; gx < dim; ++gx) {
            const float wx = -cfg_.halfExtent + (static_cast<float>(gx) + 0.5f) * cfg_.cellSize;
            const size_t idx = static_cast<size_t>(gz) * dim + gx;
            if (hasHm) {
                const float u = wx / span + 0.5f;
                const float v = wz / span + 0.5f;
                const float h01 = SampleImageBilinear(hm, u, v);
                heights_[idx] = cfg_.minY + h01 * hRange;

                const float stepUv = 2.0f / static_cast<float>(hm.width);
                const float hL = SampleImageBilinear(hm, u - stepUv, v);
                const float hR = SampleImageBilinear(hm, u + stepUv, v);
                const float hD = SampleImageBilinear(hm, u, v - stepUv);
                const float hU = SampleImageBilinear(hm, u, v + stepUv);
                const float worldStep = std::max(2.0f * span * stepUv, 0.01f);
                const float slope = std::hypot(hR - hL, hU - hD) * hRange / worldStep;
                if (slope > cfg_.maxSlope) {
                    walkable_[idx] = 0u;
                }
            }
        }
    }

    // Collect water bodies (block underwater cells so agents route around lakes/rivers).
    struct WaterRect { float minX, maxX, minZ, maxZ, y; };
    std::vector<WaterRect> waters;
    for (const Entity& e : scene.Entities()) {
        if (!scene.IsWorldVisible(e.id) || !e.material.isWater) continue;
        const TransformComponent wt = scene.ComputeWorldTransform(e.id);
        const float hx = std::max(0.5f, std::fabs(wt.scale[0]) * 0.5f);
        const float hz = std::max(0.5f, std::fabs(wt.scale[2]) * 0.5f);
        waters.push_back({wt.position[0] - hx, wt.position[0] + hx, wt.position[2] - hz, wt.position[2] + hz, wt.position[1]});
    }
    if (!waters.empty()) {
        for (uint32_t gz = 0; gz < dim; ++gz) {
            const float wz = -cfg_.halfExtent + (static_cast<float>(gz) + 0.5f) * cfg_.cellSize;
            for (uint32_t gx = 0; gx < dim; ++gx) {
                const float wx = -cfg_.halfExtent + (static_cast<float>(gx) + 0.5f) * cfg_.cellSize;
                const size_t idx = static_cast<size_t>(gz) * dim + gx;
                if (walkable_[idx] == 0u) continue;
                for (const auto& w : waters) {
                    if (wx >= w.minX && wx <= w.maxX && wz >= w.minZ && wz <= w.maxZ && heights_[idx] < w.y + 0.25f) {
                        walkable_[idx] = 0u;
                        break;
                    }
                }
            }
        }
    }

    // Rasterize static physics obstacles (trees, rocks, walls, crates), skipping planes and huge terrain meshes.
    for (const Entity& e : scene.Entities()) {
        if (!scene.IsWorldVisible(e.id) || !e.physics.enabled || e.physics.motionType != PhysicsMotionType::Static) continue;
        if (e.primitive == PrimitiveType::Plane || e.primitive == PrimitiveType::Empty) continue;
        if (e.physics.shapeType == PhysicsShapeType::TriangleMesh) continue;
        if (e.material.isWater) continue;

        const TransformComponent wt = scene.ComputeWorldTransform(e.id);
        const float hx = std::max(0.25f, std::fabs(wt.scale[0]) * 0.5f);
        const float hz = std::max(0.25f, std::fabs(wt.scale[2]) * 0.5f);
        if (hx > 20.0f || hz > 20.0f) continue; // skip huge ground/terrain slabs

        const float rx = (e.physics.shapeType == PhysicsShapeType::Cylinder ? std::min(hx, 0.7f) : hx) + cfg_.agentRadius;
        const float rz = (e.physics.shapeType == PhysicsShapeType::Cylinder ? std::min(hz, 0.7f) : hz) + cfg_.agentRadius;
        const auto [x0, z0] = WorldToCell(wt.position[0] - rx, wt.position[2] - rz);
        const auto [x1, z1] = WorldToCell(wt.position[0] + rx, wt.position[2] + rz);
        for (int gz = z0; gz <= z1; ++gz) {
            for (int gx = x0; gx <= x1; ++gx) {
                walkable_[static_cast<size_t>(gz) * dim + static_cast<size_t>(gx)] = 0u;
            }
        }
    }

    for (uint8_t v : walkable_) {
        if (v != 0u) ++stats_.walkableCells;
        else ++stats_.blockedCells;
    }
    baked_ = true;
    return true;
}

bool NavGrid::HasLineOfSight(int x0, int z0, int x1, int z1) const {
    const int dx = std::abs(x1 - x0);
    const int dz = std::abs(z1 - z0);
    const int sx = (x0 < x1) ? 1 : -1;
    const int sz = (z0 < z1) ? 1 : -1;
    int err = dx - dz;
    int x = x0, z = z0;
    while (true) {
        if (!IsWalkable(x, z)) return false;
        if (x == x1 && z == z1) return true;
        const int e2 = err * 2;
        if (e2 > -dz) { err -= dz; x += sx; }
        if (e2 < dx)  { err += dx; z += sz; }
    }
}

bool NavGrid::FindPath(
    const std::array<float, 3>& start,
    const std::array<float, 3>& goal,
    std::vector<std::array<float, 3>>& outPath) const {
    outPath.clear();
    if (!baked_ || stats_.width == 0 || stats_.height == 0) return false;

    auto [sx, sz] = WorldToCell(start[0], start[2]);
    auto [gx, gz] = WorldToCell(goal[0], goal[2]);
    if (!SnapToWalkable(sx, sz) || !SnapToWalkable(gx, gz)) return false;

    const int W = static_cast<int>(stats_.width);
    const int N = W * static_cast<int>(stats_.height);
    const int startIdx = sz * W + sx;
    const int goalIdx = gz * W + gx;

    if (startIdx == goalIdx) {
        outPath.push_back(CellToWorld(sx, sz));
        return true;
    }

    constexpr float kInf = std::numeric_limits<float>::infinity();
    std::vector<float> gScore(static_cast<size_t>(N), kInf);
    std::vector<int> parent(static_cast<size_t>(N), -1);
    std::vector<uint8_t> closed(static_cast<size_t>(N), 0u);

    auto heuristic = [gx, gz](int x, int z) -> float {
        const float dx = static_cast<float>(std::abs(x - gx));
        const float dz = static_cast<float>(std::abs(z - gz));
        return (dx + dz) + (1.41421356f - 2.0f) * std::min(dx, dz);
    };

    struct OpenNode {
        float f;
        int idx;
        bool operator>(const OpenNode& o) const { return f > o.f; }
    };
    std::priority_queue<OpenNode, std::vector<OpenNode>, std::greater<OpenNode>> open;

    gScore[static_cast<size_t>(startIdx)] = 0.0f;
    open.push({heuristic(sx, sz), startIdx});

    static constexpr int kDirs[8][2]{{1,0},{-1,0},{0,1},{0,-1},{1,1},{1,-1},{-1,1},{-1,-1}};
    bool found = false;

    while (!open.empty()) {
        const OpenNode cur = open.top();
        open.pop();
        if (closed[static_cast<size_t>(cur.idx)]) continue;
        closed[static_cast<size_t>(cur.idx)] = 1u;

        if (cur.idx == goalIdx) { found = true; break; }

        const int cx = cur.idx % W;
        const int cz = cur.idx / W;
        for (const auto& d : kDirs) {
            const int nx = cx + d[0];
            const int nz = cz + d[1];
            if (!IsWalkable(nx, nz)) continue;
            // Prevent diagonal corner cutting
            if (d[0] != 0 && d[1] != 0) {
                if (!IsWalkable(cx + d[0], cz) || !IsWalkable(cx, cz + d[1])) continue;
            }
            const int nIdx = nz * W + nx;
            if (closed[static_cast<size_t>(nIdx)]) continue;
            const float stepCost = (d[0] != 0 && d[1] != 0) ? 1.41421356f : 1.0f;
            const float tentativeG = gScore[static_cast<size_t>(cur.idx)] + stepCost;
            if (tentativeG < gScore[static_cast<size_t>(nIdx)]) {
                gScore[static_cast<size_t>(nIdx)] = tentativeG;
                parent[static_cast<size_t>(nIdx)] = cur.idx;
                open.push({tentativeG + heuristic(nx, nz), nIdx});
            }
        }
    }

    if (!found) return false;

    std::vector<std::pair<int, int>> rawCells;
    for (int idx = goalIdx; idx != -1; idx = parent[static_cast<size_t>(idx)]) {
        rawCells.emplace_back(idx % W, idx / W);
    }
    std::reverse(rawCells.begin(), rawCells.end());

    // Line-of-sight string-pulling smoothing
    outPath.push_back(CellToWorld(rawCells.front().first, rawCells.front().second));
    size_t anchor = 0;
    while (anchor + 1 < rawCells.size()) {
        size_t furthest = anchor + 1;
        for (size_t probe = rawCells.size() - 1; probe > anchor + 1; --probe) {
            if (HasLineOfSight(rawCells[anchor].first, rawCells[anchor].second,
                               rawCells[probe].first, rawCells[probe].second)) {
                furthest = probe;
                break;
            }
        }
        outPath.push_back(CellToWorld(rawCells[furthest].first, rawCells[furthest].second));
        anchor = furthest;
    }
    return !outPath.empty();
}

void NavGrid::SetObstacleCircle(float worldX, float worldZ, float radius, bool blocked) {
    if (!baked_ || stats_.width == 0 || stats_.height == 0 || radius <= 0.0f) return;
    const float r = radius + std::max(0.0f, cfg_.agentRadius);
    const float r2 = r * r;
    const auto [minX, minZ] = WorldToCell(worldX - r, worldZ - r);
    const auto [maxX, maxZ] = WorldToCell(worldX + r, worldZ + r);
    const uint8_t newVal = blocked ? 0u : 1u;
    const int W = static_cast<int>(stats_.width);
    for (int gz = std::max(0, minZ); gz <= std::min(static_cast<int>(stats_.height) - 1, maxZ); ++gz) {
        for (int gx = std::max(0, minX); gx <= std::min(W - 1, maxX); ++gx) {
            const auto wp = CellToWorld(gx, gz);
            const float dx = wp[0] - worldX;
            const float dz = wp[2] - worldZ;
            if (dx * dx + dz * dz <= r2) {
                const size_t idx = static_cast<size_t>(gz * W + gx);
                if (walkable_[idx] != newVal) {
                    walkable_[idx] = newVal;
                    if (newVal == 0u) {
                        if (stats_.walkableCells > 0) --stats_.walkableCells;
                        ++stats_.blockedCells;
                    } else {
                        if (stats_.blockedCells > 0) --stats_.blockedCells;
                        ++stats_.walkableCells;
                    }
                }
            }
        }
    }
}

void NavGrid::SetObstacleBox(float minX, float minZ, float maxX, float maxZ, bool blocked) {
    if (!baked_ || stats_.width == 0 || stats_.height == 0) return;
    if (minX > maxX) std::swap(minX, maxX);
    if (minZ > maxZ) std::swap(minZ, maxZ);
    const float pad = std::max(0.0f, cfg_.agentRadius);
    const auto [c0x, c0z] = WorldToCell(minX - pad, minZ - pad);
    const auto [c1x, c1z] = WorldToCell(maxX + pad, maxZ + pad);
    const uint8_t newVal = blocked ? 0u : 1u;
    const int W = static_cast<int>(stats_.width);
    for (int gz = std::max(0, c0z); gz <= std::min(static_cast<int>(stats_.height) - 1, c1z); ++gz) {
        for (int gx = std::max(0, c0x); gx <= std::min(W - 1, c1x); ++gx) {
            const size_t idx = static_cast<size_t>(gz * W + gx);
            if (walkable_[idx] != newVal) {
                walkable_[idx] = newVal;
                if (newVal == 0u) {
                    if (stats_.walkableCells > 0) --stats_.walkableCells;
                    ++stats_.blockedCells;
                } else {
                    if (stats_.blockedCells > 0) --stats_.blockedCells;
                    ++stats_.walkableCells;
                }
            }
        }
    }
}

bool NavGrid::IsPointWalkable(float worldX, float worldZ) const {
    if (!baked_) return false;
    const auto [gx, gz] = WorldToCell(worldX, worldZ);
    return IsWalkable(gx, gz);
}

} // namespace Pi

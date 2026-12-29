#pragma once

#include "Core/Mesh.hpp"

#include <memory>
#include <string>

namespace Pi {

class ModelLoader {
public:
    // Dispatches by extension: .obj, .gltf, .glb, .fbx, .abc, .drc, .uasset, .usd/.usda/.usdc/.usdz
    // Supports optional "#mat=N" suffix for multi-material glTF/GLB sub-mesh extraction.
    static bool LoadFromFile(const std::string& filePath, MeshData& outMesh, std::string& outError);

    // Cached loader shared by renderers, Camera ray-picking, and NVIDIA PhysX 5 PhysicsWorld.
    static std::shared_ptr<const MeshData> LoadCached(const std::string& filePath, std::string& outError);
    static void ClearCache();

    // Dedicated format entry points.
    static bool LoadObj(const std::string& filePath, MeshData& outMesh, std::string& outError);
    static bool LoadGltf(const std::string& filePath, MeshData& outMesh, std::string& outError);
    static bool LoadGlb(const std::string& filePath, MeshData& outMesh, std::string& outError);
    static bool LoadFbx(const std::string& filePath, MeshData& outMesh, std::string& outError);
    static bool LoadAlembic(const std::string& filePath, MeshData& outMesh, std::string& outError);
    static bool LoadUasset(const std::string& filePath, MeshData& outMesh, std::string& outError);
    static bool LoadUsd(const std::string& filePath, MeshData& outMesh, std::string& outError);
};

} // namespace Pi

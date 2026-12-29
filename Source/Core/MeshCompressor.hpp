#pragma once

#include "Core/Mesh.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace Pi {

struct DracoStats {
    size_t rawBytes = 0;
    size_t compressedBytes = 0;
    uint32_t vertexCount = 0;
    uint32_t triangleCount = 0;
};

class MeshCompressor {
public:
    static bool CompressMesh(
        const MeshData& mesh,
        std::vector<uint8_t>& outBytes,
        DracoStats& outStats,
        std::string& outError,
        int quantPosBits = 14,
        int quantNormalBits = 10,
        int quantUvBits = 12,
        int speed = 5);

    static bool DecompressMesh(
        const uint8_t* bytes,
        size_t size,
        MeshData& outMesh,
        std::string& outError);

    static bool SaveDracoFile(
        const MeshData& mesh,
        const std::string& filePath,
        DracoStats& outStats,
        std::string& outError);

    static bool LoadDracoFile(
        const std::string& filePath,
        MeshData& outMesh,
        std::string& outError);
};

} // namespace Pi

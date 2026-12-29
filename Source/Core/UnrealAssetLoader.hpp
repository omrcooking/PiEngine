#pragma once

#include "Core/ImageIO.hpp"
#include "Core/Mesh.hpp"

#include <cstdint>
#include <string>

namespace Pi {

struct UassetPackageInfo {
    bool valid = false;
    int32_t legacyFileVersion = 0;
    int32_t ue4Version = 0;
    int32_t ue5Version = 0;
    uint32_t packageFlags = 0;
    int32_t nameCount = 0;
    int32_t exportCount = 0;
    int32_t importCount = 0;
    std::string assetClass; // StaticMesh, Texture2D, Material, MaterialInstanceConstant, SkeletalMesh, etc.
    std::string assetName;
    std::string pixelFormat; // For Texture2D: PF_B8G8R8A8, PF_DXT1, PF_DXT5, PF_BC5, PF_G8, PF_R8G8B8A8, etc.
};

class UnrealAssetLoader {
public:
    static bool InspectUasset(const std::string& path, UassetPackageInfo& outInfo, std::string& outError);

    static bool LoadStaticMesh(const std::string& uassetPath, MeshData& outMesh, std::string& outError);

    static bool LoadTexture2D(const std::string& uassetPath, ImageRGBA& outImage, std::string& outError);

    static bool ExtractTexture2DToPng(
        const std::string& uassetPath,
        const std::string& outPngPath,
        std::string& outError);
};

} // namespace Pi

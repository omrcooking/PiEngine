#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Pi {

// v2027.1.0f16 wrappers backed by Brotli, Clipper2, LibYAML, and double-conversion.
class Phase16Toolkit {
public:
    // Brotli compression (high ratio for asset/shader caches).
    static bool CompressBrotli(const std::vector<uint8_t>& src, std::vector<uint8_t>& outDst, int quality = 5);
    static bool DecompressBrotli(const std::vector<uint8_t>& src, std::vector<uint8_t>& outDst);

    // Clipper2 polygon offset (inflate/deflate 2D polygon).
    static bool InflatePolygon2D(
        const std::vector<std::array<double, 2>>& polygon,
        double delta,
        std::vector<std::array<double, 2>>& outPolygon);

    // LibYAML syntax validator.
    static bool ValidateYaml(const std::string& yamlText, std::string& outError);

    // double-conversion exact shortest-roundtrip formatting & parsing.
    static std::string DoubleToShortestString(double value);
    static bool StringToDouble(const std::string& text, double& outValue);
};

} // namespace Pi

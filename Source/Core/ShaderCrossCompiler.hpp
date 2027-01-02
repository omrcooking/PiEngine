#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Pi {

// Phase 1: Cross-compile SPIR-V bytecode to GLSL, HLSL, or Metal MSL via SPIRV-Cross.
class ShaderCrossCompiler {
public:
    static bool SpirvToGlsl(
        const uint32_t* words,
        size_t wordCount,
        std::string& outGlsl,
        std::string* outError = nullptr,
        uint32_t version = 450,
        bool es = false);

    static bool SpirvToHlsl(
        const uint32_t* words,
        size_t wordCount,
        std::string& outHlsl,
        std::string* outError = nullptr,
        uint32_t shaderModel = 60);

    static bool SpirvToMsl(
        const uint32_t* words,
        size_t wordCount,
        std::string& outMsl,
        std::string* outError = nullptr);
};

} // namespace Pi

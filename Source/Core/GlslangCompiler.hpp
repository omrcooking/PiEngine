#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Pi {

enum class ShaderStage {
    Vertex,
    Fragment,
    Compute
};

// Phase 1: Runtime GLSL -> SPIR-V compiler backed by Khronos glslang.
// Pairs with ShaderCrossCompiler (SPIRV-Cross) for single-source GLSL/HLSL/MSL output.
class GlslangCompiler {
public:
    static bool CompileGlslToSpirv(
        ShaderStage stage,
        const std::string& glslSource,
        std::vector<uint32_t>& outSpirv,
        std::string* outError = nullptr);
};

} // namespace Pi

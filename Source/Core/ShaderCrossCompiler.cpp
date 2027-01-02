#include "Core/ShaderCrossCompiler.hpp"

#include "spirv_glsl.hpp"
#include "spirv_hlsl.hpp"
#include "spirv_msl.hpp"

#include <exception>

namespace Pi {

bool ShaderCrossCompiler::SpirvToGlsl(
    const uint32_t* words,
    size_t wordCount,
    std::string& outGlsl,
    std::string* outError,
    uint32_t version,
    bool es) {
    outGlsl.clear();
    if (!words || wordCount < 5) {
        if (outError) *outError = "Invalid SPIR-V buffer";
        return false;
    }
    try {
        spirv_cross::CompilerGLSL glsl(words, wordCount);
        spirv_cross::CompilerGLSL::Options opts;
        opts.version = version;
        opts.es = es;
        glsl.set_common_options(opts);
        outGlsl = glsl.compile();
        return !outGlsl.empty();
    } catch (const std::exception& e) {
        if (outError) *outError = e.what();
        return false;
    }
}

bool ShaderCrossCompiler::SpirvToHlsl(
    const uint32_t* words,
    size_t wordCount,
    std::string& outHlsl,
    std::string* outError,
    uint32_t shaderModel) {
    outHlsl.clear();
    if (!words || wordCount < 5) {
        if (outError) *outError = "Invalid SPIR-V buffer";
        return false;
    }
    try {
        spirv_cross::CompilerHLSL hlsl(words, wordCount);
        spirv_cross::CompilerHLSL::Options opts;
        opts.shader_model = shaderModel;
        hlsl.set_hlsl_options(opts);
        outHlsl = hlsl.compile();
        return !outHlsl.empty();
    } catch (const std::exception& e) {
        if (outError) *outError = e.what();
        return false;
    }
}

bool ShaderCrossCompiler::SpirvToMsl(
    const uint32_t* words,
    size_t wordCount,
    std::string& outMsl,
    std::string* outError) {
    outMsl.clear();
    if (!words || wordCount < 5) {
        if (outError) *outError = "Invalid SPIR-V buffer";
        return false;
    }
    try {
        spirv_cross::CompilerMSL msl(words, wordCount);
        outMsl = msl.compile();
        return !outMsl.empty();
    } catch (const std::exception& e) {
        if (outError) *outError = e.what();
        return false;
    }
}

} // namespace Pi

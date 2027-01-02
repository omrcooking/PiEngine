#include "Core/GlslangCompiler.hpp"

#include "glslang/Public/ResourceLimits.h"
#include "glslang/Public/ShaderLang.h"
#include "SPIRV/GlslangToSpv.h"

#include <mutex>

namespace Pi {

namespace {

std::once_flag gGlslangInitFlag;

EShLanguage ToEShLanguage(ShaderStage stage) {
    switch (stage) {
        case ShaderStage::Vertex:   return EShLangVertex;
        case ShaderStage::Fragment: return EShLangFragment;
        case ShaderStage::Compute:  return EShLangCompute;
    }
    return EShLangVertex;
}

} // namespace

bool GlslangCompiler::CompileGlslToSpirv(
    ShaderStage stage,
    const std::string& glslSource,
    std::vector<uint32_t>& outSpirv,
    std::string* outError) {
    outSpirv.clear();
    if (glslSource.empty()) {
        if (outError) *outError = "Empty GLSL source";
        return false;
    }

    std::call_once(gGlslangInitFlag, []() {
        glslang::InitializeProcess();
    });

    const EShLanguage lang = ToEShLanguage(stage);
    glslang::TShader shader(lang);
    const char* srcPtr = glslSource.c_str();
    shader.setStrings(&srcPtr, 1);
    shader.setEnvInput(glslang::EShSourceGlsl, lang, glslang::EShClientVulkan, 100);
    shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_2);
    shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_5);

    const TBuiltInResource* resources = GetDefaultResources();
    const EShMessages messages = static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules);

    if (!shader.parse(resources, 450, false, messages)) {
        if (outError) *outError = shader.getInfoLog();
        return false;
    }

    glslang::TProgram program;
    program.addShader(&shader);
    if (!program.link(messages)) {
        if (outError) *outError = program.getInfoLog();
        return false;
    }

    const glslang::TIntermediate* intermediate = program.getIntermediate(lang);
    if (!intermediate) {
        if (outError) *outError = "Missing glslang intermediate";
        return false;
    }

    spv::SpvBuildLogger logger;
    glslang::SpvOptions spvOptions;
    spvOptions.disableOptimizer = true;
    glslang::GlslangToSpv(*intermediate, outSpirv, &logger, &spvOptions);
    if (outSpirv.empty()) {
        if (outError) *outError = logger.getAllMessages();
        return false;
    }
    return true;
}

} // namespace Pi

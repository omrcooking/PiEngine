# Generates build/generated/DX12ShadersGenerated.hpp from Source/Shaders/DX12/*.hlsl
set(SHADER_LIST
    "kShadowShaderSource:Shadow.hlsl"
    "kMeshShaderSource:MeshPbr.hlsl"
    "kSkyShaderSource:Sky.hlsl"
    "kParticleShaderSource:Particle.hlsl"
    "kRainShaderSource:Rain.hlsl"
    "kGrassShaderSource:Grass.hlsl"
    "kFullscreenVsSource:FullscreenVS.hlsl"
    "kPostProcessPsSource:PostProcessPS.hlsl"
    "kInfiniteGridShaderSource:InfiniteGrid.hlsl"
    "kSpriteShaderSource:Sprite.hlsl"
    "kRtCompositePsSource:RtCompositePS.hlsl"
)

set(OUT_CONTENT "#pragma once\n// Auto-generated from Source/Shaders/DX12/*.hlsl by cmake/EmbedDX12Shaders.cmake\nnamespace Pi {\n\n")

foreach(PAIR IN LISTS SHADER_LIST)
    string(REPLACE ":" ";" PARTS "${PAIR}")
    list(GET PARTS 0 SYM_NAME)
    list(GET PARTS 1 FILE_NAME)
    file(READ "${DX12_SHADER_DIR}/${FILE_NAME}" HLSL_SRC)
    string(APPEND OUT_CONTENT "constexpr const char* ${SYM_NAME} = R\"PI_HLSL(\n${HLSL_SRC}\n)PI_HLSL\";\n\n")
endforeach()

string(APPEND OUT_CONTENT "} // namespace Pi\n")

get_filename_component(OUT_DIR "${OUT_HEADER}" DIRECTORY)
file(MAKE_DIRECTORY "${OUT_DIR}")
file(WRITE "${OUT_HEADER}" "${OUT_CONTENT}")

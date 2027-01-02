#version 450

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNrm;
layout(location = 2) in vec2 inUv;

layout(location = 0) out vec3 vWPos;
layout(location = 1) out vec3 vWNrm;
layout(location = 2) out vec2 vUv;
layout(location = 3) out vec4 vShadowPos;

layout(set = 0, binding = 0) uniform FrameUBO {
    mat4 uViewProj;
    mat4 uInvViewProj;
    vec4 uCamPosTime;
    vec4 uSunDirInt;
    vec4 uSunColorAmb;
    vec4 uBgFog;
    vec4 uCloudParams;
    vec4 uLightCount;
    vec4 uLightPosRange[8];
    vec4 uLightColInt[8];
    mat4 uLightViewProj;
} u;

layout(push_constant) uniform ObjPC {
    mat4 uModel;
    vec4 uBaseColorRough;
    vec4 uMetalFlags; // x=metallic, y=hasTex, z=selected, w=emissiveInt
    vec4 uEmissive;
} pc;

void main() {
    vec4 wp = pc.uModel * vec4(inPos, 1.0);
    vWPos = wp.xyz;
    vWNrm = normalize(mat3(pc.uModel) * inNrm);
    vUv = inUv;
    vShadowPos = u.uLightViewProj * wp;
    gl_Position = u.uViewProj * wp;
}

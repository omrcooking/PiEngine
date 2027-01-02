#version 450

layout(location = 0) in vec3 inPos;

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
    vec4 uMetalFlags;
    vec4 uEmissive;
} pc;

void main() {
    gl_Position = u.uLightViewProj * pc.uModel * vec4(inPos, 1.0);
}

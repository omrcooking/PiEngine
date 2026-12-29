#version 450

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inCol;
layout(location = 0) out vec3 vCol;

layout(set = 0, binding = 0) uniform FrameUBO {
    mat4 uViewProj;
} u;

void main() {
    gl_Position = u.uViewProj * vec4(inPos, 1.0);
    vCol = inCol;
}

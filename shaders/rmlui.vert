#version 450

layout(location = 0) in vec2 inPosition;
layout(location = 1) in vec4 inColor;
layout(location = 2) in vec2 inUV;

layout(push_constant) uniform RmlPushConstants {
    mat4 orthoProj;
    vec2 translation;
    vec2 _padding;
} pc;

layout(location = 0) out vec4 vColor;
layout(location = 1) out vec2 vUV;

void main() {
    vec2 pos = inPosition + pc.translation;
    gl_Position = pc.orthoProj * vec4(pos, 0.0, 1.0);
    vColor = inColor;
    vUV = inUV;
}

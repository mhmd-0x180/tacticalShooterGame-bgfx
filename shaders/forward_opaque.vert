#version 450

// -----------------------------------------------------------------------------
// Vertex Attributes (Matching 5-attribute Vertex layout)
// -----------------------------------------------------------------------------
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUV;
layout(location = 3) in vec2 inUV2;
layout(location = 4) in vec4 inColor;

// -----------------------------------------------------------------------------
// Push Constants (Shared Pipeline Layout - 256 bytes)
// -----------------------------------------------------------------------------
layout(push_constant) uniform ScenePushConstants {
    mat4  viewProjMatrix;   // 64 bytes (0 .. 63)
    mat4  modelMatrix;      // 64 bytes (64 .. 127)
    mat4  viewMatrix;       // 64 bytes (128 .. 191)
    vec4  ambientColor;     // 16 bytes (192 .. 207) - rgb: ambient, a: intensity
    vec4  sunDirection;     // 16 bytes (208 .. 223) - xyz: view-space dir to sun, w: intensity
    vec4  sunColor;         // 16 bytes (224 .. 239) - rgb: color, a: specularFactor
    float zNear;            // 4 bytes  (240 .. 243)
    float zFar;             // 4 bytes  (244 .. 247)
    uint  gridDimPackedX;   // 4 bytes  (248 .. 251) - dimX | (dimY << 16)
    uint  gridDimPackedZ;   // 4 bytes  (252 .. 255) - dimZ
} pc;

// -----------------------------------------------------------------------------
// Outputs to Fragment Shader
// -----------------------------------------------------------------------------
layout(location = 0) out vec3 vViewPos;    // Surface position in View Space
layout(location = 1) out vec3 vViewNormal; // Surface normal in View Space
layout(location = 2) out vec2 vUV;         // Primary Diffuse Texture coordinates
layout(location = 3) out vec2 vUV2;        // Normal Map coordinates
layout(location = 4) out vec4 vColor;      // Interpolated vertex color

void main() {
    // World space position
    const vec4 worldPos = pc.modelMatrix * vec4(inPosition, 1.0);

    // View space position
    const vec4 viewPos = pc.viewMatrix * worldPos;
    vViewPos = viewPos.xyz;

    // View space normal transformation (normal matrix = mat3(viewMatrix * modelMatrix))
    const mat3 normalMatrix = mat3(pc.viewMatrix * pc.modelMatrix);
    vViewNormal = normalize(normalMatrix * inNormal);

    vUV    = inUV;
    vUV2   = inUV2;
    vColor = inColor;

    // Clip space output position
    gl_Position = pc.viewProjMatrix * worldPos;
}

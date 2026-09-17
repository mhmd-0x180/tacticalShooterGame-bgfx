#version 450

// -----------------------------------------------------------------------------
// Vertex Attributes (Matching VertexPosNormCol layout)
// -----------------------------------------------------------------------------
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUV;
layout(location = 3) in vec4 inColor;

// -----------------------------------------------------------------------------
// Push Constants (Shared Pipeline Layout)
// -----------------------------------------------------------------------------
layout(push_constant) uniform ScenePushConstants {
    mat4  viewProjMatrix;   // Camera View * Projection
    mat4  modelMatrix;      // Object World Transform
    mat4  viewMatrix;       // Camera View Matrix (World to View)
    vec4  ambientColor;     // Ambient light color (RGB) + intensity (A)
    vec2  screenResolution; // Screen dimensions in pixels (width, height)
    float zNear;            // Near clipping plane
    float zFar;             // Far clipping plane
    uvec3 gridDimensions;   // Clustered grid dimensions (dimX, dimY, dimZ)
} pc;

// -----------------------------------------------------------------------------
// Outputs to Fragment Shader
// -----------------------------------------------------------------------------
layout(location = 0) out vec3 vViewPos;    // Surface position in View Space
layout(location = 1) out vec3 vViewNormal; // Surface normal in View Space
layout(location = 2) out vec2 vUV;         // Texture coordinates
layout(location = 3) out vec4 vColor;      // Interpolated vertex color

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
    vColor = inColor;

    // Clip space output position
    gl_Position = pc.viewProjMatrix * worldPos;
}

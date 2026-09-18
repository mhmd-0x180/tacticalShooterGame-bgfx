#version 450
#extension GL_EXT_scalar_block_layout : enable

// -----------------------------------------------------------------------------
// Fragment Inputs (Interpolated from Vertex Shader)
// -----------------------------------------------------------------------------
layout(location = 0) in vec3 vViewPos;    // View-space surface position
layout(location = 1) in vec3 vViewNormal; // View-space surface normal
layout(location = 2) in vec2 vUV;         // UV coordinates
layout(location = 3) in vec4 vColor;      // Vertex RGBA color

// -----------------------------------------------------------------------------
// Fragment Output (MSAA 4x Render Target)
// -----------------------------------------------------------------------------
layout(location = 0) out vec4 outColor;

// -----------------------------------------------------------------------------
// Push Constants (Matching Vertex Shader - 256 bytes)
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
// Clustered Forward+ SSBO Structures (std430)
// -----------------------------------------------------------------------------
struct PointLight {
    vec3  position;  // World-space coordinates
    float radius;    // Light bounding radius
    vec3  color;     // RGB radiance
    float intensity; // Intensity multiplier
};

struct LightGrid {
    uint offset; // Starting index in globalLightIndexList
    uint count;  // Number of lights affecting this cluster
};

// -----------------------------------------------------------------------------
// Descriptor Bindings
// Set 1: Clustered Forward+ SSBO Structures
// -----------------------------------------------------------------------------
layout(std430, set = 1, binding = 1) readonly buffer LightBuffer {
    PointLight lights[];
};

layout(std430, set = 1, binding = 2) readonly buffer LightGridBuffer {
    LightGrid lightGrid[];
};

layout(std430, set = 1, binding = 3) readonly buffer GlobalLightIndexList {
    uint globalLightIndexList[];
};

// -----------------------------------------------------------------------------
// Set 2: Material Albedo Map
// -----------------------------------------------------------------------------
layout(set = 2, binding = 0) uniform sampler2D uAlbedoMap;

void main() {
    // Unpack Clustered Grid Dimensions
    const uint gridDimX = pc.gridDimPackedX & 0xFFFFu;
    const uint gridDimY = (pc.gridDimPackedX >> 16u) & 0xFFFFu;
    const uint gridDimZ = pc.gridDimPackedZ;

    // 1. Calculate Screen-Space Tile Coordinate (X, Y) using 16x16 pixel tiles
    const uvec2 tileCoord = uvec2(gl_FragCoord.xy / 16.0);
    const uint tileX = min(tileCoord.x, gridDimX - 1u);
    const uint tileY = min(tileCoord.y, gridDimY - 1u);

    // 2. Calculate Logarithmic Depth Slice (Z) from view-space depth
    const float viewDepth = clamp(abs(vViewPos.z), pc.zNear, pc.zFar);
    const float depthRatio = log(viewDepth / pc.zNear) / log(pc.zFar / pc.zNear);
    const uint zSlice = clamp(uint(floor(depthRatio * float(gridDimZ))), 0u, gridDimZ - 1u);

    // 3. Compute 1D Flattened Cluster Grid Index
    const uint clusterIndex = tileX +
                             (tileY   * gridDimX) +
                             (zSlice * gridDimX * gridDimY);

    // 4. Fetch LightGrid Range for this cluster
    const LightGrid gridEntry = lightGrid[clusterIndex];

    // Fetch Albedo from Material Texture Map (Set 2) and modulate with vertex color
    const vec4 texColor  = texture(uAlbedoMap, vUV);
    const vec4 baseColor = vColor * texColor;

    // 5. Baseline Ambient Term (Sky Fill Light)
    const vec3 ambientLight = pc.ambientColor.rgb * (pc.ambientColor.a * 0.15);
    vec3 accumulatedLight   = ambientLight * baseColor.rgb;

    const vec3 N = normalize(vViewNormal);

    // 6. Directional Sun Light Evaluation (View Space)
    const float sunIntensity = pc.sunDirection.w;
    if (sunIntensity > 0.001) {
        const vec3 L_sun = normalize(pc.sunDirection.xyz);
        const float NdotL = max(dot(N, L_sun), 0.0);

        // Soft half-lambert wrap (NdotL * 0.85 + 0.15) for smooth light-to-shadow gradient
        const float wrapDiff = clamp(NdotL * 0.85 + 0.15, 0.0, 1.0);
        const vec3 diffuseSun = pc.sunColor.rgb * (sunIntensity * wrapDiff);

        // Blinn-Phong Specular Highlight
        const vec3 V = normalize(-vViewPos);
        const vec3 H = normalize(L_sun + V);
        const float NdotH = max(dot(N, H), 0.0);
        const float specFactor = pow(NdotH, 32.0) * pc.sunColor.a * step(0.01, NdotL);

        accumulatedLight += (baseColor.rgb * diffuseSun) + (pc.sunColor.rgb * specFactor);
    }

    // 7. Evaluate Dynamic Clustered Point Lights
    const uint maxGlobalIndices = gridDimX * gridDimY * gridDimZ * 64u;
    const uint lightCount = min(gridEntry.count, 64u);
    for (uint i = 0u; i < lightCount; ++i) {
        const uint listIdx = gridEntry.offset + i;
        if (listIdx >= maxGlobalIndices) break;
        const uint lightIndex = globalLightIndexList[listIdx];
        if (lightIndex >= 256u) continue;
        const PointLight light = lights[lightIndex];

        // Transform light world position into View Space
        const vec3 lightViewPos = (pc.viewMatrix * vec4(light.position, 1.0)).xyz;
        const vec3 toLight      = lightViewPos - vViewPos;
        const float dist        = length(toLight);

        if (dist < light.radius && dist > 0.0001) {
            const vec3 L = toLight / dist;

            // Standard Lambertian diffuse factor
            const float NdotL = max(dot(N, L), 0.0);

            if (NdotL > 0.0) {
                // Smooth windowed inverse-square distance attenuation
                const float distRatio = dist / light.radius;
                const float window    = clamp(1.0 - (distRatio * distRatio * distRatio * distRatio), 0.0, 1.0);
                const float attenuation = (window * window) / (dist * dist + 1.0);

                const vec3 lightContribution = light.color * (light.intensity * NdotL * attenuation);
                accumulatedLight += baseColor.rgb * lightContribution;
            }
        }
    }

    // Output final lit color (MSAA 4x resolved downstream)
    outColor = vec4(accumulatedLight, baseColor.a);
}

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
// Push Constants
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
// Descriptor Bindings (Set 0)
// -----------------------------------------------------------------------------
// Binding 1: Dynamic PointLight list
layout(std430, set = 0, binding = 1) readonly buffer LightBuffer {
    PointLight lights[];
};

// Binding 2: LightGrid array mapping cluster index to light range
layout(std430, set = 0, binding = 2) readonly buffer LightGridBuffer {
    LightGrid lightGrid[];
};

// Binding 3: Global flattened list of light indices
layout(std430, set = 0, binding = 3) readonly buffer GlobalLightIndexListBuffer {
    uint globalLightIndexList[];
};

void main() {
    // 1. Calculate Screen-Space Tile Coordinate (X, Y) using 16x16 pixel tiles
    const uvec2 tileCoord = uvec2(gl_FragCoord.xy / 16.0);
    const uint tileX = min(tileCoord.x, pc.gridDimensions.x - 1u);
    const uint tileY = min(tileCoord.y, pc.gridDimensions.y - 1u);

    // 2. Calculate Logarithmic Depth Slice (Z) from view-space depth
    // Formula: zSlice = floor(log(depth / zNear) / log(zFar / zNear) * NumSlices)
    const float viewDepth = clamp(abs(vViewPos.z), pc.zNear, pc.zFar);
    const float depthRatio = log(viewDepth / pc.zNear) / log(pc.zFar / pc.zNear);
    const uint zSlice = clamp(uint(floor(depthRatio * float(pc.gridDimensions.z))), 0u, pc.gridDimensions.z - 1u);

    // 3. Compute 1D Flattened Cluster Grid Index
    const uint clusterIndex = tileX +
                             (tileY   * pc.gridDimensions.x) +
                             (zSlice * pc.gridDimensions.x * pc.gridDimensions.y);

    // 4. Fetch LightGrid Range for this cluster
    const LightGrid grid = lightGrid[clusterIndex];

    // 5. Ambient Term (Flat baseline ambient contribution)
    const vec3 ambientLight = pc.ambientColor.rgb * (pc.ambientColor.a * 0.15);
    vec3 accumulatedLight   = ambientLight * vColor.rgb;

    const vec3 N = normalize(vViewNormal);

    // 6. Evaluate Dynamic Clustered Point Lights
    for (uint i = 0; i < grid.count; ++i) {
        const uint lightIndex = globalLightIndexList[grid.offset + i];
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
                accumulatedLight += vColor.rgb * lightContribution;
            }
        }
    }

    // Output final lit color (MSAA 4x resolved downstream)
    outColor = vec4(accumulatedLight, vColor.a);
}

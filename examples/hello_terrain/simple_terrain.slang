// RFE SDK Example 2: Minimal Procedural CDLOD Mountain Terrain Shader
import rfe_atmosphere;

struct VSIn {
    float3 pos : POSITION;
};

struct VSOut {
    float4 clipPos  : SV_Position;
    float3 worldPos : TEXCOORD0;
    float3 normal   : TEXCOORD1;
};

struct TerrainExampleUBO {
    float4x4 viewProj;
    float4   camPos;
    float4   sunDir;
    float4   demParams; // xy = originNorm, z = worldSize, w = minElev
    float4   demExtra;  // x = elevSpan
};

struct TerrainNodePC {
    float4 nodeOffsetScale; // xy = world XZ min, z = nodeSize, w = morphStart
    float4 nodeLodInfo;     // x = morphEnd, y = gridDim, z = lod
};

[[vk::push_constant]]
TerrainNodePC pc;

[[vk::binding(0, 0)]]
ConstantBuffer<TerrainExampleUBO> ubo;

[[vk::binding(1, 0)]]
Sampler2D uHeightmap;

float sampleDem(float2 xz) {
    float2 uv = clamp(ubo.demParams.xy + xz / ubo.demParams.z, float2(0.001, 0.001), float2(0.999, 0.999));
    return ubo.demParams.w + uHeightmap.SampleLevel(uv, 0.0).r * ubo.demExtra.x;
}

[shader("vertex")]
VSOut vertMain(VSIn input) {
    float2 xz = pc.nodeOffsetScale.xy + input.pos.xz * pc.nodeOffsetScale.z;
    float y = sampleDem(xz);
    float eps = max(6.0, pc.nodeOffsetScale.z * 0.04);
    float hL = sampleDem(xz - float2(eps, 0.0));
    float hR = sampleDem(xz + float2(eps, 0.0));
    float hD = sampleDem(xz - float2(0.0, eps));
    float hU = sampleDem(xz + float2(0.0, eps));
    float3 n = normalize(float3(hL - hR, 2.0 * eps, hD - hU));

    VSOut o;
    o.worldPos = float3(xz.x, y, xz.y);
    o.normal = n;
    o.clipPos = mul(ubo.viewProj, float4(o.worldPos, 1.0));
    return o;
}

[shader("fragment")]
float4 fragMain(VSOut input) : SV_Target {
    float3 n = normalize(input.normal);
    float3 sun = normalize(ubo.sunDir.xyz);
    float ndl = max(dot(n, sun), 0.0);
    float snowMask = smoothstep(0.45, 0.78, n.y) * smoothstep(2800.0, 3800.0, input.worldPos.y);
    float3 rockCol = float3(0.24, 0.25, 0.28);
    float3 snowCol = float3(0.92, 0.95, 1.00);
    float3 albedo = lerp(rockCol, snowCol, snowMask);

    float3 col = albedo * (0.22 + 0.92 * ndl * float3(1.05, 0.96, 0.86));
    float dist = length(input.worldPos - ubo.camPos.xyz);
    float fog = 1.0 - exp(-dist * 0.000045);
    float3 sky = rfeEvalBrunetonSky(normalize(input.worldPos - ubo.camPos.xyz), sun, ubo.camPos.y,
                                    0.0, float3(0.15, 0.20, 0.30), float3(0.55, 0.68, 0.85), 0.0, float3(0, 1, 0));
    col = lerp(col, sky * 0.65, clamp(fog, 0.0, 0.85));
    col = col / (1.0 + col);
    return float4(pow(clamp(col, 0.0, 1.0), float3(1.0 / 2.2)), 1.0);
}

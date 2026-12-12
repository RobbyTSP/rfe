// RFE SDK Example 1: Minimal Slang Triangle Shader (compiled via rfe_compile_slang_shaders)
struct VSOut {
    float4 clipPos : SV_Position;
    float3 color   : TEXCOORD0;
};

struct TriPC {
    float angle;
    float aspect;
};

[[vk::push_constant]]
TriPC pc;

[shader("vertex")]
VSOut vertMain(uint vid : SV_VertexID) {
    float2 verts[3] = {
        float2( 0.0,  0.62),
        float2( 0.56, -0.44),
        float2(-0.56, -0.44)
    };
    float3 cols[3] = {
        float3(1.0, 0.35, 0.15),
        float3(0.18, 0.88, 0.65),
        float3(0.24, 0.52, 1.0)
    };
    float c = cos(pc.angle);
    float s = sin(pc.angle);
    float2 p = verts[vid];
    float2 rot = float2(p.x * c - p.y * s, p.x * s + p.y * c);
    rot.x /= max(pc.aspect, 0.25);

    VSOut o;
    o.clipPos = float4(rot, 0.0, 1.0);
    o.color = cols[vid];
    return o;
}

[shader("fragment")]
float4 fragMain(VSOut input) : SV_Target {
    return float4(input.color, 1.0);
}

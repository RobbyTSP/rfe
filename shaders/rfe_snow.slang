// RFE Engine 0.4.2 - Artifact-Free Integer-Hashed Noise & RDR2-Style Deep Snow Layer / 3D Footprints
module rfe_snow;

// Bit-exact integer lattice hash (eliminates GPU FMA rounding jumps at large world coordinates)
public float rfeHash2i(int2 ip) {
    uint h = uint(ip.x) * 374761393u + uint(ip.y) * 668265263u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h = h ^ (h >> 16u);
    return float(h & 0x00FFFFFFu) * (1.0 / 16777216.0);
}

public float rfeHash21(float2 p) {
    return rfeHash2i(int2(floor(p)));
}

public float rfeNoise2(float2 p) {
    float2 fl = floor(p);
    int2 i = int2(fl);
    float2 f = p - fl;
    // Quintic C^2 Hermite curve + bit-exact int2 lattice hash (zero straight-line artifacts)
    float2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    return lerp(
        lerp(rfeHash2i(i + int2(0, 0)), rfeHash2i(i + int2(1, 0)), u.x),
        lerp(rfeHash2i(i + int2(0, 1)), rfeHash2i(i + int2(1, 1)), u.x),
        u.y
    );
}

public float rfeFbm4(float2 p) {
    float v = 0.0;
    float a = 0.5;
    float2x2 rot = float2x2(0.80, 0.60, -0.60, 0.80);
    for (int i = 0; i < 4; ++i) {
        v += a * rfeNoise2(p);
        p = mul(rot, p) * 2.04;
        a *= 0.5;
    }
    return v;
}

// Signed distance to a rounded mountaineering boot sole in local space (lx = forward, lz = lateral)
public float rfeBootSoleSdf(float lx, float lz) {
    float archT = lx / 0.048;
    float archPinch = exp(-(archT * archT)) * 0.015;
    float toeTaper  = smoothstep(0.05, 0.15, lx) * 0.016;
    float heelTaper = (1.0 - smoothstep(-0.15, -0.06, lx)) * 0.012;
    float halfW = max(0.066 - archPinch - toeTaper - heelTaper, 0.025);
    float cornerR = 0.034;
    float2 q = abs(float2(lx, lz)) - float2(0.145 - cornerR, max(halfW - cornerR, 0.005));
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - cornerR;
}

// RFE 0.6.8: Signed distance to a wide carved downhill snow-slide trench capsule (lx = along slide, lz = across)
public float rfeSlideTrenchSdf(float lx, float lz) {
    float2 p = float2(lx - clamp(lx, -0.18, 0.18), lz);
    return length(p) - 0.18;
}

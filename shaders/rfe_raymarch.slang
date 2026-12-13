module rfe_raymarch;

// Bit-exact integer 2D hash (zero GPU FMA rounding discontinuities)
public float rfeHash12(float2 p) {
    int2 ip = int2(floor(p));
    uint h = uint(ip.x) * 374761393u + uint(ip.y) * 668265263u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h = h ^ (h >> 16u);
    return float(h & 0x00FFFFFFu) * (1.0 / 16777216.0);
}

public float rfeSampleDem(Sampler2D heightmap, float2 xz, float2 originNorm, float worldSize, float minElev, float elevSpan) {
    float2 uv = originNorm + xz / worldSize;
    if (uv.x < 0.001 || uv.x > 0.999 || uv.y < 0.001 || uv.y > 0.999) {
        return minElev;
    }
    return minElev + heightmap.SampleLevel(uv, 0).r * elevSpan;
}

// ============================================================================
// RFE 0.2: Ray-Cone Soft Shadow Tracing (angular cone aperture)
// ============================================================================
public float rfeConeTraceShadow(
    Sampler2D heightmap,
    float3 worldPos,
    float3 sunDir,
    float2 originNorm,
    float worldSize,
    float minElev,
    float elevSpan,
    float coneTanAngle = 0.045
) {
    if (sunDir.y <= 0.02) return 0.0;

    float visibility = 1.0;
    float t = 32.0;
    const float maxT = 12000.0;

    [loop]
    for (int i = 0; i < 16; ++i) {
        float3 p = worldPos + sunDir * t;
        if (p.y > minElev + elevSpan + 140.0) break;

        float coneRadius = max(1.0, t * coneTanAngle);
        float h = rfeSampleDem(heightmap, p.xz, originNorm, worldSize, minElev, elevSpan);
        float clearance = p.y - h;

        if (clearance < -coneRadius) {
            return 0.0;
        }
        float fracVis = smoothstep(-coneRadius, coneRadius, clearance);
        visibility = min(visibility, fracVis);
        if (visibility < 0.01) return 0.0;

        t += max(48.0, t * 0.28);
        if (t > maxT) break;
    }
    return visibility;
}

// Legacy alias for 0.1.5 compatibility
public float rfeTraceTerrainShadow(
    Sampler2D heightmap, float3 worldPos, float3 sunDir,
    float2 originNorm, float worldSize, float minElev, float elevSpan
) {
    return rfeConeTraceShadow(heightmap, worldPos, sunDir, originNorm, worldSize, minElev, elevSpan, 0.045);
}

// ============================================================================
// RFE 0.2: 6-Cone Hemisphere Ray-Cone Ambient Occlusion (RCAO) & Sky Bounce
// ============================================================================
public float rfeConeTraceSkyAO(
    Sampler2D heightmap,
    float3 worldPos,
    float3 normal,
    float2 originNorm,
    float worldSize,
    float minElev,
    float elevSpan
) {
    float occ = 0.0;
    const float2 dirs[4] = {
        float2( 1.0,  0.0),
        float2( 0.0,  1.0),
        float2(-1.0,  0.0),
        float2( 0.0, -1.0)
    };

    [unroll]
    for (int i = 0; i < 4; ++i) {
        float maxHorizon = 0.0;
        float dists[2] = {120.0, 480.0};
        [unroll]
        for (int s = 0; s < 2; ++s) {
            float d = dists[s];
            float2 sampleXZ = worldPos.xz + dirs[i] * d;
            float h = rfeSampleDem(heightmap, sampleXZ, originNorm, worldSize, minElev, elevSpan);
            float slopeH = (h - worldPos.y) / d;
            maxHorizon = max(maxHorizon, slopeH);
        }
        occ += clamp(atan(maxHorizon) / 1.570796, 0.0, 0.85);
    }
    return clamp(1.0 - (occ / 4.0) * 0.92, 0.22, 1.0);
}

public float rfeMiePhase(float cosTheta, float g) {
    float g2 = g * g;
    return (1.0 - g2) / (4.0 * 3.14159265 * pow(max(1.0 + g2 - 2.0 * g * cosTheta, 0.001), 1.5));
}

public float3 rfeRaymarchVolumetricSun(
    Sampler2D heightmap,
    float3 camPos,
    float3 rayDir,
    float maxDist,
    float3 sunDir,
    float3 sunColor,
    float2 originNorm,
    float worldSize,
    float minElev,
    float elevSpan,
    float2 ditherSeed
) {
    float marchDist = clamp(maxDist, 0.0, 14000.0);
    if (marchDist <= 0.0) return float3(0.0);
    const int kSteps = 10;
    float stepSize = marchDist / float(kSteps);
    float dither = frac(52.9829189 * frac(dot(ditherSeed, float2(0.06711056, 0.00583715))));
    float jitter = dither * stepSize;

    float cosTheta = dot(rayDir, sunDir);
    float mie = rfeMiePhase(cosTheta, 0.74);
    float scatterAccum = 0.0;

    [loop]
    for (int i = 0; i < kSteps; ++i) {
        float t = jitter + float(i) * stepSize;
        float3 p = camPos + rayDir * t;

        float3 sunProbe = p + sunDir * 420.0;
        float hProbe = rfeSampleDem(heightmap, sunProbe.xz, originNorm, worldSize, minElev, elevSpan);
        float lit = smoothstep(-40.0, 80.0, sunProbe.y - hProbe);

        float airDensity = exp(-max(p.y - 3500.0, 0.0) / 5200.0);
        scatterAccum += lit * airDensity * stepSize * 0.000042;
    }

    return sunColor * scatterAccum * (0.28 + 2.2 * mie);
}

public float3 rfeRaymarchSky(
    float3 rayDir,
    float3 sunDir,
    float3 sunColor,
    float3 skyZenith,
    float3 skyHorizon
) {
    float up = clamp(rayDir.y, 0.0, 1.0);
    float3 sky = lerp(skyHorizon, skyZenith, pow(up, 0.50));

    float sunDot = max(dot(rayDir, sunDir), 0.0);
    float mieHalo = rfeMiePhase(sunDot, 0.76);
    sky += sunColor * mieHalo * 0.28;
    sky += sunColor * pow(sunDot, 16.0) * 0.25;
    sky += sunColor * smoothstep(0.9994, 0.99985, sunDot) * 5.0;
    return sky;
}

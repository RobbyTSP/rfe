module rfe_raymarch;

public float rfeHash12(float2 p) {
    float3 p3 = frac(float3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return frac((p3.x + p3.y) * p3.z);
}

public float rfeSampleDem(Sampler2D heightmap, float2 xz, float2 originNorm, float worldSize, float minElev, float elevSpan) {
    float2 uv = originNorm + xz / worldSize;
    if (uv.x < 0.001 || uv.x > 0.999 || uv.y < 0.001 || uv.y > 0.999) {
        return minElev;
    }
    return minElev + heightmap.SampleLevel(uv, 0).r * elevSpan;
}

// Raytraced 1:1 soft terrain shadow marching toward sunDir
public float rfeTraceTerrainShadow(
    Sampler2D heightmap,
    float3 worldPos,
    float3 sunDir,
    float2 originNorm,
    float worldSize,
    float minElev,
    float elevSpan
) {
    if (sunDir.y <= 0.02) return 0.0;

    float shadow = 1.0;
    float t = 35.0;
    const float maxT = 11000.0;
    const float kPenumbra = 10.0;

    [loop]
    for (int i = 0; i < 28; ++i) {
        float3 p = worldPos + sunDir * t;
        if (p.y > minElev + elevSpan + 120.0) break;

        float h = rfeSampleDem(heightmap, p.xz, originNorm, worldSize, minElev, elevSpan);
        float diff = p.y - h;
        if (diff < -1.0) {
            return 0.0;
        }
        shadow = min(shadow, clamp(kPenumbra * diff / t, 0.0, 1.0));
        if (shadow < 0.01) return 0.0;

        t += max(35.0, t * 0.18);
        if (t > maxT) break;
    }
    return shadow;
}

// Henyey-Greenstein phase function for Mie forward scattering (sunbeams)
public float rfeMiePhase(float cosTheta, float g) {
    float g2 = g * g;
    return (1.0 - g2) / (4.0 * 3.14159265 * pow(max(1.0 + g2 - 2.0 * g * cosTheta, 0.001), 1.5));
}

// Volumetric sunlight & atmospheric god-ray raymarcher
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
    float marchDist = min(maxDist, 14000.0);
    const int kSteps = 16;
    float stepSize = marchDist / float(kSteps);
    float jitter = rfeHash12(ditherSeed) * stepSize;

    float cosTheta = dot(rayDir, sunDir);
    float mie = rfeMiePhase(cosTheta, 0.74);
    float scatterAccum = 0.0;

    [loop]
    for (int i = 0; i < kSteps; ++i) {
        float t = jitter + float(i) * stepSize;
        float3 p = camPos + rayDir * t;

        // Check if this air parcel is lit by the sun (single-step shadow probe)
        float3 sunProbe = p + sunDir * 420.0;
        float hProbe = rfeSampleDem(heightmap, sunProbe.xz, originNorm, worldSize, minElev, elevSpan);
        float lit = smoothstep(-40.0, 80.0, sunProbe.y - hProbe);

        float airDensity = exp(-max(p.y - 3500.0, 0.0) / 5200.0);
        scatterAccum += lit * airDensity * stepSize * 0.000042;
    }

    return sunColor * scatterAccum * (0.28 + 2.2 * mie);
}

// Physically-inspired Rayleigh + Mie sky scattering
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
    sky += sunColor * smoothstep(0.9994, 0.99985, sunDot) * 5.0; // Crisp solar disc
    return sky;
}

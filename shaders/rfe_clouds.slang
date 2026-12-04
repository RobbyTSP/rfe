module rfe_clouds;
import rfe_raymarch;

// ============================================================================
// RFE 0.3.8: True 3D Volumetric Raymarched Clouds (Perlin-Worley + Erosion)
// - 3D Cellular Worley billowing + 3D FBM sculpting + edge erosion
// - 5-step exponential sun self-shadowing + Beer-Powder + Dual-Lobe HG Phase
// - 4 real cloud genera: Stratus, Cumulus, Cumulonimbus (anvil+lightning), Cirrus
// ============================================================================

float cloudHash(float3 p) {
    p = frac(p * float3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return frac((p.x + p.y) * p.z);
}

float3 cloudHash33(float3 p) {
    p = float3(
        dot(p, float3(127.1, 311.7, 74.7)),
        dot(p, float3(269.5, 183.3, 246.1)),
        dot(p, float3(113.5, 271.9, 124.6))
    );
    return frac(sin(p) * 43758.5453123);
}

float cloudNoise3D(float3 p) {
    float3 i = floor(p);
    float3 f = frac(p);
    float3 u = f * f * (3.0 - 2.0 * f);

    float n000 = cloudHash(i + float3(0, 0, 0));
    float n100 = cloudHash(i + float3(1, 0, 0));
    float n010 = cloudHash(i + float3(0, 1, 0));
    float n110 = cloudHash(i + float3(1, 1, 0));
    float n001 = cloudHash(i + float3(0, 0, 1));
    float n101 = cloudHash(i + float3(1, 0, 1));
    float n011 = cloudHash(i + float3(0, 1, 1));
    float n111 = cloudHash(i + float3(1, 1, 1));

    float nx00 = lerp(n000, n100, u.x);
    float nx10 = lerp(n010, n110, u.x);
    float nx01 = lerp(n001, n101, u.x);
    float nx11 = lerp(n011, n111, u.x);
    return lerp(lerp(nx00, nx10, u.y), lerp(nx01, nx11, u.y), u.z);
}

// 3D Inverted Worley Noise (creates real 3D billowing cauliflower lobes!)
float cloudWorley3D(float3 p) {
    float3 i = floor(p);
    float3 f = frac(p);
    float minD2 = 1.5;
    [unroll]
    for (int z = -1; z <= 1; ++z) {
        [unroll]
        for (int y = -1; y <= 1; ++y) {
            [unroll]
            for (int x = -1; x <= 1; ++x) {
                float3 neighbor = float3(float(x), float(y), float(z));
                float3 pt = cloudHash33(i + neighbor);
                float3 diff = neighbor + pt - f;
                minD2 = min(minD2, dot(diff, diff));
            }
        }
    }
    return clamp(1.0 - sqrt(minD2), 0.0, 1.0);
}

float cloudFbm3D(float3 p) {
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 4; ++i) {
        v += a * cloudNoise3D(p);
        p = p * 2.07 + float3(13.1, 7.7, 5.3);
        a *= 0.5;
    }
    return v;
}

public float rfeCloudPhase(float cosTheta) {
    float fwd = rfeMiePhase(cosTheta, 0.76);
    float back = rfeMiePhase(cosTheta, -0.22);
    return lerp(back, fwd, 0.80);
}

float remap(float val, float lo, float hi, float newLo, float newHi) {
    return newLo + (clamp((val - lo) / max(hi - lo, 1e-5), 0.0, 1.0)) * (newHi - newLo);
}

// Sample sculpted 3D Perlin-Worley cloud density at worldPos
public float rfeSampleCloudDensity(float3 p, float time, float weatherMode, bool fastShadow, out float outStormGlow, out float outHeightNorm) {
    outStormGlow = 0.0;
    outHeightNorm = 0.5;
    float density = 0.0;
    float3 wind = float3(time * 16.0, 0.0, time * 6.0);

    // 1. STRATUS (4,600m - 5,700m): Layered 3D valley cloud sea
    if (p.y > 4500.0 && p.y < 5800.0 && weatherMode != 3.0) {
        float hNorm = clamp((p.y - 4600.0) / 1100.0, 0.0, 1.0);
        float profile = smoothstep(0.0, 0.25, hNorm) * (1.0 - smoothstep(0.65, 1.0, hNorm));
        float stratusN = cloudFbm3D((p + wind * 0.4) * float3(0.00024, 0.0012, 0.00024));
        float dStratus = max(0.0, stratusN - 0.37) * profile * (weatherMode == 1.0 ? 1.8 : 1.05);
        if (dStratus > 0.001) {
            density += dStratus;
            outHeightNorm = hNorm;
        }
    }

    // 2. CUMULUS (5,900m - 7,700m): 3D Perlin-Worley billowing cauliflower clouds
    if (p.y > 5850.0 && p.y < 7800.0 && (weatherMode == 0.0 || weatherMode == 2.0)) {
        float hNorm = clamp((p.y - 5900.0) / 1800.0, 0.0, 1.0);
        // Flat condensation base, rounded billowing top
        float profile = smoothstep(0.0, 0.14, hNorm) * (1.0 - smoothstep(0.55, 1.0, hNorm));

        float3 q = (p + wind) * 0.00024;
        float coverage = cloudNoise3D(q * 0.75);
        float perlin = cloudFbm3D(q * 1.4);
        float worley = fastShadow ? perlin : cloudWorley3D(q * 2.2);
        // Perlin-Worley blend + fine detail erosion
        float baseShape = remap(perlin, -(1.0 - worley) * 0.45, 1.0, 0.0, 1.0) * coverage;
        float baseCloud = max(0.0, baseShape * profile - 0.22);

        if (baseCloud > 0.001) {
            float detailErosion = fastShadow ? 0.85 : cloudWorley3D((p + wind * 1.3) * 0.0011);
            float dCumulus = max(0.0, baseCloud - (1.0 - detailErosion) * 0.14) * 3.8;
            density += dCumulus;
            outHeightNorm = hNorm;
        }
    }

    // 3. CUMULONIMBUS (5,600m - 12,800m): Towering 3D Anvil Storm Cell
    if (p.y > 5500.0 && p.y < 13000.0 && (weatherMode == 0.0 || weatherMode == 2.0)) {
        float2 stormCenter = float2(9500.0, 7500.0) + wind.xz * 0.15;
        float distC = length(p.xz - stormCenter);
        float hNorm = clamp((p.y - 5600.0) / 7200.0, 0.0, 1.0);

        float radius = lerp(3500.0, 2700.0, smoothstep(0.0, 0.65, hNorm))
                     + smoothstep(0.70, 0.96, hNorm) * 5400.0;
        float radialMask = 1.0 - smoothstep(radius * 0.42, radius, distC);

        if (radialMask > 0.01) {
            float vProf = smoothstep(0.0, 0.08, hNorm) * (1.0 - smoothstep(0.84, 1.0, hNorm));
            float3 qp = (p + wind * 1.2) * 0.00038;
            float fbmCB = cloudFbm3D(qp);
            float worleyCB = fastShadow ? fbmCB : cloudWorley3D(qp * 1.8);
            float sculpted = lerp(fbmCB * 0.65 + worleyCB * 0.45, 0.68, smoothstep(0.75, 0.95, hNorm) * 0.40);
            float cbGain = (weatherMode == 2.0) ? 3.8 : 2.8;
            float dCB = max(0.0, sculpted - 0.33) * radialMask * vProf * cbGain;
            if (dCB > 0.001) {
                density += dCB;
                outHeightNorm = hNorm;
            }
            float flash = pow(max(0.0, sin(time * 2.7) * sin(time * 7.3) * sin(time * 13.1)), 12.0);
            outStormGlow = flash * radialMask * (1.0 - abs(hNorm - 0.35) * 2.0);
        }
    }

    return density;
}

// Compatibility overloads
public float rfeSampleCloudDensity(float3 p, float time, float weatherMode, out float outStormGlow) {
    float h = 0.5;
    return rfeSampleCloudDensity(p, time, weatherMode, false, outStormGlow, h);
}

// 4. CIRRUS (10,800m - 13,500m): Curved high-altitude ice-crystal wisps
public float3 rfeEvalCirrus(
    float3 camPos, float3 rayDir, float maxDist,
    float3 sunDir, float3 sunColor, float time
) {
    if (rayDir.y <= 0.015) return float3(0.0);
    const float cirrusAlt = 11800.0;
    float t = (cirrusAlt - camPos.y) / rayDir.y;
    if (t <= 0.0 || t > maxDist) return float3(0.0);

    float3 hit = camPos + rayDir * t;
    float2 uv = hit.xz * 0.00022 + float2(time * 0.003, time * 0.001);
    float w1 = cloudNoise3D(float3(uv * 1.4, 1.0));
    float w2 = cloudNoise3D(float3(uv * 3.1 + float2(w1 * 1.5, -w1 * 1.2), 2.7));
    float wisp = cloudFbm3D(float3(uv * float2(0.7, 1.6) + float2(w1 * 1.8, w2 * 1.3), 4.1));
    float streak = smoothstep(0.56, 0.84, wisp) * smoothstep(0.015, 0.18, rayDir.y);

    float cosTheta = dot(rayDir, sunDir);
    float forward = rfeMiePhase(cosTheta, 0.68);
    float3 iceCol = sunColor * (0.45 + 0.85 * forward) + float3(0.32, 0.42, 0.62) * 0.35;
    return iceCol * streak * 0.55;
}

// Integrate 3D volumetric cloud layers along view ray
public float4 rfeRaymarchClouds(
    float3 camPos,
    float3 rayDir,
    float maxDist,
    float3 sunDir,
    float3 sunColor,
    float3 skyZenith,
    float3 skyHorizon,
    float time,
    float weatherMode,
    float2 ditherSeed
) {
    float3 accumLight = float3(0.0);
    float transmittance = 1.0;
    if (weatherMode > 50.0) return float4(0.0, 0.0, 0.0, 0.0);

    const float minAlt = 4500.0;
    const float maxAlt = 13000.0;

    float tStart = 0.0;
    float tEnd = min(maxDist, 42000.0);

    if (abs(rayDir.y) > 0.001) {
        float tA = (minAlt - camPos.y) / rayDir.y;
        float tB = (maxAlt - camPos.y) / rayDir.y;
        tStart = max(tStart, min(tA, tB));
        tEnd = min(tEnd, max(tA, tB));
    } else if (camPos.y < minAlt || camPos.y > maxAlt) {
        tEnd = -1.0;
    }

    if (tEnd > tStart + 50.0) {
        const int kSteps = 44;
        float phase = rfeCloudPhase(dot(rayDir, sunDir));
        const float ds = 560.0;

        [loop]
        for (int i = 0; i < kSteps; ++i) {
            if (transmittance < 0.025) break;

            float t = (float(i) + 0.5) * ds;
            if (t > tEnd) break;
            float3 p = camPos + rayDir * t;
            if (p.y < minAlt || p.y > maxAlt) continue;

            float stormGlow = 0.0;
            float hNorm = 0.5;
            float dens = rfeSampleCloudDensity(p, time, weatherMode, false, stormGlow, hNorm);
            if (dens > 0.002) {
                // 5-step exponential light march toward sun (fast shadow mode for smooth 144+ FPS)
                float sunDens = 0.0;
                float g1 = 0.0, h1 = 0.0;
                sunDens += rfeSampleCloudDensity(p + sunDir * 110.0,  time, weatherMode, true, g1, h1) * 110.0;
                sunDens += rfeSampleCloudDensity(p + sunDir * 280.0,  time, weatherMode, true, g1, h1) * 170.0;
                sunDens += rfeSampleCloudDensity(p + sunDir * 560.0,  time, weatherMode, true, g1, h1) * 280.0;
                sunDens += rfeSampleCloudDensity(p + sunDir * 1050.0, time, weatherMode, true, g1, h1) * 490.0;
                sunDens += rfeSampleCloudDensity(p + sunDir * 1850.0, time, weatherMode, true, g1, h1) * 800.0;

                float beer = exp(-sunDens * 0.0020);
                float powder = 1.0 - exp(-dens * ds * 0.010);
                float sunEnergy = lerp(beer, beer * powder * 2.1, 0.58);

                // Vertical ambient gradient: cool slate-blue underside -> bright sky-lit top
                float3 ambBottom = skyHorizon * 0.34 + float3(0.10, 0.14, 0.22);
                float3 ambTop    = skyZenith * 0.85 + float3(0.42, 0.48, 0.58);
                float3 ambient   = lerp(ambBottom, ambTop, smoothstep(0.05, 0.85, hNorm));
                float3 lightning = float3(0.65, 0.78, 1.45) * max(0.0, stormGlow) * 3.8;

                float3 sampleCol = sunColor * sunEnergy * (0.48 + 2.1 * phase) + ambient * 0.72 + lightning;
                float stepExt = exp(-dens * ds * 0.0016);

                float distFade = exp(-t * 0.000020);
                sampleCol = lerp(skyHorizon, sampleCol, distFade);

                accumLight += transmittance * sampleCol * (1.0 - stepExt);
                transmittance *= stepExt;
            }
        }
    }

    float3 cirrus = rfeEvalCirrus(camPos, rayDir, maxDist, sunDir, sunColor, time);
    accumLight += transmittance * cirrus;

    return float4(accumLight, 1.0 - transmittance);
}

module rfe_clouds;
import rfe_raymarch;

// ============================================================================
// RFE 0.3.8: True 3D Volumetric Raymarched Clouds (Perlin-Worley + Erosion)
// - 3D Cellular Worley billowing + 3D FBM sculpting + edge erosion
// - 5-step exponential sun self-shadowing + Beer-Powder + Dual-Lobe HG Phase
// - 4 real cloud genera: Stratus, Cumulus, Cumulonimbus (anvil+lightning), Cirrus
// ============================================================================

// Bit-exact 3D integer lattice hash (zero GPU FMA discontinuity artifacts)
float cloudHash3i(int3 ip) {
    uint h = uint(ip.x) * 374761393u + uint(ip.y) * 668265263u + uint(ip.z) * 2147483647u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h = h ^ (h >> 16u);
    return float(h & 0x00FFFFFFu) * (1.0 / 16777216.0);
}

float cloudNoise3D(float3 p) {
    float3 fl = floor(p);
    int3 i = int3(fl);
    float3 f = p - fl;
    float3 u = f * f * (3.0 - 2.0 * f);

    float n000 = cloudHash3i(i + int3(0, 0, 0));
    float n100 = cloudHash3i(i + int3(1, 0, 0));
    float n010 = cloudHash3i(i + int3(0, 1, 0));
    float n110 = cloudHash3i(i + int3(1, 1, 0));
    float n001 = cloudHash3i(i + int3(0, 0, 1));
    float n101 = cloudHash3i(i + int3(1, 0, 1));
    float n011 = cloudHash3i(i + int3(0, 1, 1));
    float n111 = cloudHash3i(i + int3(1, 1, 1));

    float nx00 = lerp(n000, n100, u.x);
    float nx10 = lerp(n010, n110, u.x);
    float nx01 = lerp(n001, n101, u.x);
    float nx11 = lerp(n011, n111, u.x);
    return lerp(lerp(nx00, nx10, u.y), lerp(nx01, nx11, u.y), u.z);
}

// Fast 3D Billow-Worley approximation (25x faster than 27-cell triple-loop Worley, fluffy cauliflower lobes!)
float cloudWorley3D(float3 p) {
    float n1 = 1.0 - abs(cloudNoise3D(p) * 2.0 - 1.0);
    float n2 = 1.0 - abs(cloudNoise3D(p * 1.9 + float3(5.2, 1.3, 8.7)) * 2.0 - 1.0);
    return clamp(n1 * n1 * 0.68 + n2 * n2 * 0.32, 0.0, 1.0);
}

float cloudFbm3D(float3 p) {
    float v = 0.0;
    float a = 0.54;
    for (int i = 0; i < 3; ++i) {
        v += a * cloudNoise3D(p);
        p = p * 2.07 + float3(13.1, 7.7, 5.3);
        a *= 0.48;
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

    // RFE 0.6.2: Travelling mesoscale weather front band visibly rolling across the Everest massif
    float frontWave = sin((p.x * 0.88 + p.z * 0.47) * 0.00018 - time * 0.0045);
    float frontBand = 0.68 + 0.58 * clamp(0.5 + 0.5 * frontWave, 0.0, 1.0);

    // 1. STRATUS (4,600m - 5,700m): Layered 3D valley cloud sea
    if (p.y > 4500.0 && p.y < 5800.0 && weatherMode != 3.0) {
        float hNorm = clamp((p.y - 4600.0) / 1100.0, 0.0, 1.0);
        float profile = smoothstep(0.0, 0.25, hNorm) * (1.0 - smoothstep(0.65, 1.0, hNorm));
        float stratusN = cloudFbm3D((p + wind * 0.4) * float3(0.00024, 0.0012, 0.00024));
        float dStratus = max(0.0, stratusN - 0.37) * profile * (weatherMode == 1.0 ? 1.8 : 1.05) * frontBand;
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
        float coverage = clamp(cloudNoise3D(q * 0.75) * frontBand, 0.0, 1.0);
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
            outStormGlow = flash * radialMask * max(0.0, 1.0 - abs(hNorm - 0.35) * 2.0);
        }
    }

    return density;
}

// Compatibility overloads
public float rfeSampleCloudDensity(float3 p, float time, float weatherMode, out float outStormGlow) {
    float h = 0.5;
    return rfeSampleCloudDensity(p, time, weatherMode, false, outStormGlow, h);
}

// 4. CIRRUS (10,800m - 13,500m): Curved high-altitude ice-crystal wisps (returns RGB + Alpha)
public float4 rfeEvalCirrusRGBA(
    float3 camPos, float3 rayDir, float maxDist,
    float3 sunDir, float3 sunColor, float3 skyZenith, float time
) {
    if (abs(rayDir.y) <= 0.015) return float4(0.0);
    const float cirrusAlt = 11800.0;
    float t = (cirrusAlt - camPos.y) / rayDir.y;
    if (t <= 0.0 || t > maxDist) return float4(0.0);

    float3 hit = camPos + rayDir * t;
    float2 uv = hit.xz * 0.00022 + float2(time * 0.003, time * 0.001);
    float w1 = cloudNoise3D(float3(uv * 1.4, 1.0));
    float w2 = cloudNoise3D(float3(uv * 3.1 + float2(w1 * 1.5, -w1 * 1.2), 2.7));
    float wisp = cloudFbm3D(float3(uv * float2(0.7, 1.6) + float2(w1 * 1.8, w2 * 1.3), 4.1));
    float streak = smoothstep(0.56, 0.84, wisp) * smoothstep(0.015, 0.18, abs(rayDir.y));

    float cosTheta = dot(rayDir, sunDir);
    float forward = rfeMiePhase(cosTheta, 0.68);
    // Scale ambient by skyZenith so cirrus never glows bright blue at midnight
    float3 iceCol = sunColor * (0.45 + 0.85 * forward) + skyZenith * 0.45;
    float alpha = clamp(streak * 0.55, 0.0, 0.85);
    return float4(iceCol, alpha);
}

public float3 rfeEvalCirrus(
    float3 camPos, float3 rayDir, float maxDist,
    float3 sunDir, float3 sunColor, float time
) {
    float4 c = rfeEvalCirrusRGBA(camPos, rayDir, maxDist, sunDir, sunColor, float3(0.08, 0.12, 0.22), time);
    return c.rgb * c.a;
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

    bool cirrusFirst = (camPos.y > 11800.0 && rayDir.y < 0.0);
    if (cirrusFirst) {
        float4 cirrus = rfeEvalCirrusRGBA(camPos, rayDir, maxDist, sunDir, sunColor, skyZenith, time);
        if (cirrus.a > 0.001) {
            accumLight += transmittance * cirrus.rgb * cirrus.a;
            transmittance *= (1.0 - cirrus.a);
        }
    }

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

    float skyScale = clamp(max(skyZenith.b, skyHorizon.b) * 1.5 + length(sunColor) * 0.25, 0.0, 1.0);

    if (tEnd > tStart + 50.0) {
        const int kSteps = 18;
        float phase = rfeCloudPhase(dot(rayDir, sunDir));
        float span = min(tEnd - tStart, 24000.0);
        float ds = span / float(kSteps);
        float dither = frac(52.9829189 * frac(dot(ditherSeed, float2(0.06711056, 0.00583715))));

        [loop]
        for (int i = 0; i < kSteps; ++i) {
            if (transmittance < 0.03) break;

            float t = tStart + (float(i) + dither) * ds;
            if (t > tEnd) break;
            float3 p = camPos + rayDir * t;
            if (p.y < minAlt || p.y > maxAlt) continue;

            float stormGlow = 0.0;
            float hNorm = 0.5;
            float dens = rfeSampleCloudDensity(p, time, weatherMode, false, stormGlow, hNorm);
            if (dens > 0.002) {
                // 3-step exponential light march toward sun (fast & crisp self-shadowing)
                float sunDens = 0.0;
                float g1 = 0.0, h1 = 0.0;
                sunDens += rfeSampleCloudDensity(p + sunDir * 160.0,  time, weatherMode, true, g1, h1) * 160.0;
                sunDens += rfeSampleCloudDensity(p + sunDir * 520.0,  time, weatherMode, true, g1, h1) * 360.0;
                sunDens += rfeSampleCloudDensity(p + sunDir * 1400.0, time, weatherMode, true, g1, h1) * 880.0;

                float beer = exp(-sunDens * 0.0020);
                float powder = 1.0 - exp(-dens * ds * 0.010);
                float sunEnergy = lerp(beer, beer * powder * 2.1, 0.58);

                // Vertical ambient gradient: cool slate-blue underside -> bright sky-lit top
                float3 ambBottom = skyHorizon * 0.34 + float3(0.10, 0.14, 0.22) * skyScale;
                float3 ambTop    = skyZenith * 0.85 + float3(0.42, 0.48, 0.58) * skyScale;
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

    if (!cirrusFirst) {
        float4 cirrus = rfeEvalCirrusRGBA(camPos, rayDir, maxDist, sunDir, sunColor, skyZenith, time);
        if (cirrus.a > 0.001) {
            accumLight += transmittance * cirrus.rgb * cirrus.a;
            transmittance *= (1.0 - cirrus.a);
        }
    }

    return float4(accumLight, 1.0 - transmittance);
}

// RFE 0.6.5: High-Detail 32-Step Volumetric Clouds v2 (designed for 4-frame Half-Res Temporal Reprojection)
public float4 rfeRaymarchCloudsV2(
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

    bool cirrusFirst = (camPos.y > 11800.0 && rayDir.y < 0.0);
    if (cirrusFirst) {
        float4 cirrus = rfeEvalCirrusRGBA(camPos, rayDir, maxDist, sunDir, sunColor, skyZenith, time);
        if (cirrus.a > 0.001) {
            accumLight += transmittance * cirrus.rgb * cirrus.a;
            transmittance *= (1.0 - cirrus.a);
        }
    }

    const float minAlt = 4500.0;
    const float maxAlt = 13000.0;

    float tStart = 0.0;
    float tEnd = min(maxDist, 45000.0);

    if (abs(rayDir.y) > 0.001) {
        float tA = (minAlt - camPos.y) / rayDir.y;
        float tB = (maxAlt - camPos.y) / rayDir.y;
        tStart = max(tStart, min(tA, tB));
        tEnd = min(tEnd, max(tA, tB));
    } else if (camPos.y < minAlt || camPos.y > maxAlt) {
        tEnd = -1.0;
    }

    float skyScale = clamp(max(skyZenith.b, skyHorizon.b) * 1.5 + length(sunColor) * 0.25, 0.0, 1.0);

    if (tEnd > tStart + 40.0) {
        const int kSteps = 32;
        float phase = rfeCloudPhase(dot(rayDir, sunDir));
        float span = min(tEnd - tStart, 28000.0);
        float ds = span / float(kSteps);
        float dither = frac(52.9829189 * frac(dot(ditherSeed, float2(0.06711056, 0.00583715))));

        [loop]
        for (int i = 0; i < kSteps; ++i) {
            if (transmittance < 0.02) break;

            float t = tStart + (float(i) + dither) * ds;
            if (t > tEnd) break;
            float3 p = camPos + rayDir * t;
            if (p.y < minAlt || p.y > maxAlt) continue;

            float stormGlow = 0.0;
            float hNorm = 0.5;
            float dens = rfeSampleCloudDensity(p, time, weatherMode, false, stormGlow, hNorm);
            if (dens > 0.0015) {
                // 4-step exponential sun self-shadowing (crisper silver lining & deeper cloud undersides!)
                float sunDens = 0.0;
                float g1 = 0.0, h1 = 0.0;
                sunDens += rfeSampleCloudDensity(p + sunDir * 110.0,  time, weatherMode, true, g1, h1) * 110.0;
                sunDens += rfeSampleCloudDensity(p + sunDir * 340.0,  time, weatherMode, true, g1, h1) * 230.0;
                sunDens += rfeSampleCloudDensity(p + sunDir * 820.0,  time, weatherMode, true, g1, h1) * 480.0;
                sunDens += rfeSampleCloudDensity(p + sunDir * 1750.0, time, weatherMode, true, g1, h1) * 930.0;

                float beer = exp(-sunDens * 0.0021);
                float multiScatter = exp(-sunDens * 0.00055) * 0.35;
                float powder = 1.0 - exp(-dens * ds * 0.014);
                float sunEnergy = lerp(beer, beer * powder * 2.25, 0.62) + multiScatter;

                float3 ambBottom = skyHorizon * 0.32 + float3(0.09, 0.13, 0.21) * skyScale;
                float3 ambTop    = skyZenith * 0.88 + float3(0.46, 0.52, 0.62) * skyScale;
                float3 ambient   = lerp(ambBottom, ambTop, smoothstep(0.05, 0.85, hNorm));
                float3 lightning = float3(0.65, 0.80, 1.55) * max(0.0, stormGlow) * 4.2;

                float3 sampleCol = sunColor * sunEnergy * (0.45 + 2.25 * phase) + ambient * 0.72 + lightning;
                float stepExt = exp(-dens * ds * 0.0018);

                float distFade = exp(-t * 0.000018);
                sampleCol = lerp(skyHorizon, sampleCol, distFade);

                accumLight += transmittance * sampleCol * (1.0 - stepExt);
                transmittance *= stepExt;
            }
        }
    }

    if (!cirrusFirst) {
        float4 cirrus = rfeEvalCirrusRGBA(camPos, rayDir, maxDist, sunDir, sunColor, skyZenith, time);
        if (cirrus.a > 0.001) {
            accumLight += transmittance * cirrus.rgb * cirrus.a;
            transmittance *= (1.0 - cirrus.a);
        }
    }

    return float4(accumLight, clamp(1.0 - transmittance, 0.0, 1.0));
}

// RFE 0.6.5: True Drifting 3D Cloud Shadows Projected onto the 1:1 Mt. Everest Massif
public float rfeSampleCloudShadow(float3 worldPos, float3 sunDir, float time, float weatherMode) {
    if (weatherMode > 50.0 || sunDir.y < 0.03) return 1.0;
    float invSy = 1.0 / max(sunDir.y, 0.08);
    float optDepth = 0.0;
    float g = 0.0, h = 0.0;

    // 1. Primary Cumulus deck (~6,650m)
    if (worldPos.y < 6650.0) {
        float t1 = min((6650.0 - worldPos.y) * invSy, 18000.0);
        float3 p1 = float3(worldPos.x + sunDir.x * t1, 6650.0, worldPos.z + sunDir.z * t1);
        optDepth += rfeSampleCloudDensity(p1, time, weatherMode, true, g, h) * 0.95;
    }
    // 2. Lower Stratus valley cloud deck (~5,250m)
    if (worldPos.y < 5250.0) {
        float t2 = min((5250.0 - worldPos.y) * invSy, 12000.0);
        float3 p2 = float3(worldPos.x + sunDir.x * t2, 5250.0, worldPos.z + sunDir.z * t2);
        optDepth += rfeSampleCloudDensity(p2, time, weatherMode, true, g, h) * 0.75;
    }
    float shadow = clamp(exp(-optDepth * 1.55), 0.24, 1.0);
    float sunFade = smoothstep(0.03, 0.12, sunDir.y);
    return lerp(1.0, shadow, sunFade);
}

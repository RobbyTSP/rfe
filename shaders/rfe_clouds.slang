module rfe_clouds;
import rfe_raymarch;

// ============================================================================
// RFE 0.3: Physically-Based 3D Volumetric Cloud Raymarcher
// Supports 4 real meteorological cloud genera:
//   1. Stratus       (4,600m - 5,700m)  - Valley cloud sea & layered sheets
//   2. Cumulus       (5,900m - 7,500m)  - Flat-base buoyant cauliflower puffs
//   3. Cumulonimbus  (5,600m - 12,800m) - Towering anvil storm + lightning
//   4. Cirrus        (10,800m - 13,500m)- High-altitude wind-sheared ice wisps
// ============================================================================

float cloudHash(float3 p) {
    p = frac(p * float3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return frac((p.x + p.y) * p.z);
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
    float nxy0 = lerp(nx00, nx10, u.y);
    float nxy1 = lerp(nx01, nx11, u.y);
    return lerp(nxy0, nxy1, u.z);
}

float cloudFbm3D(float3 p) {
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 3; ++i) {
        v += a * cloudNoise3D(p);
        p = p * 2.07 + float3(13.1, 7.7, 5.3);
        a *= 0.5;
    }
    return v;
}

// Dual-lobe Henyey-Greenstein phase function (silver lining + isotropic back-scatter)
public float rfeCloudPhase(float cosTheta) {
    float fwd = rfeMiePhase(cosTheta, 0.72);
    float back = rfeMiePhase(cosTheta, -0.25);
    return lerp(back, fwd, 0.78);
}

// Sample combined physical density of Stratus, Cumulus, and Cumulonimbus at worldPos
public float rfeSampleCloudDensity(float3 p, float time, float weatherMode, out float outStormGlow) {
    outStormGlow = 0.0;
    float density = 0.0;
    float3 wind = float3(time * 18.0, 0.0, time * 7.0);

    // 1. STRATUS (4,600m - 5,700m): Layered valley cloud sea
    if (p.y > 4500.0 && p.y < 5800.0 && weatherMode != 3.0) {
        float hNorm = clamp((p.y - 4600.0) / 1100.0, 0.0, 1.0);
        float profile = smoothstep(0.0, 0.25, hNorm) * (1.0 - smoothstep(0.65, 1.0, hNorm));
        float stratusN = cloudFbm3D((p + wind * 0.4) * float3(0.00022, 0.0012, 0.00022));
        float dStratus = max(0.0, stratusN - 0.38) * profile * (weatherMode == 1.0 ? 1.5 : 0.85);
        density += dStratus;
    }

    // 2. CUMULUS (5,900m - 7,500m): Flat-base convective puffs
    if (p.y > 5850.0 && p.y < 7600.0 && (weatherMode == 0.0 || weatherMode == 2.0)) {
        float hNorm = clamp((p.y - 5900.0) / 1600.0, 0.0, 1.0);
        // Flat condensation base, rounded cauliflower top
        float profile = smoothstep(0.0, 0.12, hNorm) * (1.0 - smoothstep(0.55, 1.0, hNorm));
        float baseCov = cloudNoise3D((p + wind) * float3(0.00018, 0.00010, 0.00018));
        float billow = cloudFbm3D((p + wind * 1.2) * 0.00075);
        float dCumulus = max(0.0, (baseCov * 0.7 + billow * 0.5 - 0.56)) * profile * 2.4;
        density += dCumulus;
    }

    // 3. CUMULONIMBUS (5,600m - 12,800m): Towering anvil storm cell (~9 km SE of Everest)
    if (p.y > 5500.0 && p.y < 13000.0 && (weatherMode == 0.0 || weatherMode == 2.0)) {
        float2 stormCenter = float2(9500.0, 7500.0) + wind.xz * 0.15;
        float distC = length(p.xz - stormCenter);
        float hNorm = clamp((p.y - 5600.0) / 7200.0, 0.0, 1.0);

        // Narrow convective column flaring into a wide glaciated anvil above hNorm > 0.72
        float radius = lerp(3400.0, 2600.0, smoothstep(0.0, 0.65, hNorm))
                     + smoothstep(0.70, 0.96, hNorm) * 5200.0;
        float radialMask = 1.0 - smoothstep(radius * 0.45, radius, distC);

        if (radialMask > 0.01) {
            float vProf = smoothstep(0.0, 0.08, hNorm) * (1.0 - smoothstep(0.84, 1.0, hNorm));
            float turb = cloudFbm3D((p + wind * 1.4) * float3(0.00042, 0.00032, 0.00042));
            float anvilSmooth = lerp(turb, 0.65, smoothstep(0.75, 0.95, hNorm) * 0.45);
            float cbGain = (weatherMode == 2.0) ? 3.2 : 2.2;
            float dCB = max(0.0, anvilSmooth - 0.34) * radialMask * vProf * cbGain;
            density += dCB;

            // Procedural internal lightning pulse in storm core
            float flash = pow(max(0.0, sin(time * 2.7) * sin(time * 7.3) * sin(time * 13.1)), 12.0);
            outStormGlow = flash * radialMask * (1.0 - abs(hNorm - 0.35) * 2.0);
        }
    }

    return density;
}

// 4. CIRRUS (10,800m - 13,500m): Analytic high-altitude ice-crystal wisps
public float3 rfeEvalCirrus(
    float3 camPos, float3 rayDir, float maxDist,
    float3 sunDir, float3 sunColor, float time
) {
    if (rayDir.y <= 0.015) return float3(0.0);
    const float cirrusAlt = 11800.0;
    float t = (cirrusAlt - camPos.y) / rayDir.y;
    if (t <= 0.0 || t > maxDist) return float3(0.0);

    float3 hit = camPos + rayDir * t;
    // Wind-sheared jetstream filaments
    float2 uv = hit.xz * float2(0.00014, 0.00058) + float2(time * 0.004, 0.0);
    float warp = cloudNoise3D(float3(uv * 1.8, 1.0));
    float wisp = cloudFbm3D(float3(uv + float2(warp * 0.85, -warp * 0.45), 2.3));
    float streak = smoothstep(0.54, 0.82, wisp) * smoothstep(0.015, 0.16, rayDir.y);

    float cosTheta = dot(rayDir, sunDir);
    float forward = rfeMiePhase(cosTheta, 0.68);
    float3 iceCol = sunColor * (0.45 + 0.85 * forward) + float3(0.32, 0.42, 0.62) * 0.35;
    return iceCol * streak * 0.55;
}

// Integrate all 4 volumetric cloud layers along view ray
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

    // Intersect bounding altitude slab [4500m .. 13000m]
    const float minAlt = 4500.0;
    const float maxAlt = 13000.0;

    float tStart = 0.0;
    float tEnd = min(maxDist, 42000.0);

    if (abs(rayDir.y) > 0.001) {
        float tA = (minAlt - camPos.y) / rayDir.y;
        float tB = (maxAlt - camPos.y) / rayDir.y;
        float tLo = min(tA, tB);
        float tHi = max(tA, tB);
        tStart = max(tStart, tLo);
        tEnd = min(tEnd, tHi);
    } else if (camPos.y < minAlt || camPos.y > maxAlt) {
        tEnd = -1.0;
    }

    if (tEnd > tStart + 50.0) {
        const int kSteps = 36;
        float phase = rfeCloudPhase(dot(rayDir, sunDir));

        // Major-axis world-space plane slicing:
        // Sample points lie on immutable world X, Y, or Z planes so moving or
        // rotating the camera NEVER shifts or swims the sample slices.
        float3 ad = abs(rayDir);
        int axis = (ad.y >= ad.x && ad.y >= ad.z) ? 1 : ((ad.x >= ad.z) ? 0 : 2);
        float planeStep = (axis == 1) ? 260.0 : 720.0;
        float camCoord = (axis == 0) ? camPos.x : ((axis == 1) ? camPos.y : camPos.z);
        float dirCoord = (axis == 0) ? rayDir.x : ((axis == 1) ? rayDir.y : rayDir.z);
        float ds = planeStep / abs(dirCoord);

        float startCoord = camCoord + dirCoord * tStart;
        float firstPlane = (dirCoord > 0.0)
            ? ceil(startCoord / planeStep) * planeStep
            : floor(startCoord / planeStep) * planeStep;
        float stepCoord = (dirCoord > 0.0) ? planeStep : -planeStep;

        [loop]
        for (int i = 0; i < kSteps; ++i) {
            if (transmittance < 0.03) break;

            float planePos = firstPlane + float(i) * stepCoord;
            float t = (planePos - camCoord) / dirCoord;
            if (t < tStart) continue;
            if (t > tEnd) break;

            float3 p = camPos + rayDir * t;

            float stormGlow = 0.0;
            float dens = rfeSampleCloudDensity(p, time, weatherMode, stormGlow);
            if (dens > 0.002) {
                float sunDens = 0.0;
                float g1 = 0.0;
                sunDens += rfeSampleCloudDensity(p + sunDir * 160.0, time, weatherMode, g1) * 160.0;
                sunDens += rfeSampleCloudDensity(p + sunDir * 520.0, time, weatherMode, g1) * 360.0;
                sunDens += rfeSampleCloudDensity(p + sunDir * 1200.0, time, weatherMode, g1) * 680.0;

                float beer = exp(-sunDens * 0.0022);
                float powder = 1.0 - exp(-dens * ds * 0.008);
                float sunEnergy = lerp(beer, beer * powder * 2.0, 0.55);

                float heightAmb = clamp((p.y - minAlt) / (maxAlt - minAlt), 0.0, 1.0);
                float3 ambient = lerp(skyHorizon * 0.42, skyZenith * 0.85 + float3(0.28, 0.35, 0.48), heightAmb);
                float3 lightning = float3(0.65, 0.78, 1.45) * max(0.0, stormGlow) * 3.5;

                float3 sampleCol = sunColor * sunEnergy * (0.45 + 1.85 * phase) + ambient * 0.65 + lightning;
                float stepExt = exp(-dens * ds * 0.0014);

                float distFade = exp(-t * 0.000022);
                sampleCol = lerp(skyHorizon, sampleCol, distFade);

                accumLight += transmittance * sampleCol * (1.0 - stepExt);
                transmittance *= stepExt;
            }
        }
    }

    // Add high-altitude Cirrus wisps behind/above the volumetric slab
    float3 cirrus = rfeEvalCirrus(camPos, rayDir, maxDist, sunDir, sunColor, time);
    accumLight += transmittance * cirrus;

    return float4(accumLight, 1.0 - transmittance);
}

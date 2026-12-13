module rfe_weather;
import rfe_raymarch;

// ============================================================================
// RFE 0.4: Raymarched Volumetric Weather, Precipitation & 3D Lightning
// - Raymarched 3D Rain Curtains, Sleet, Snowfall, Snowstorm & Blizzard Whiteout
// - 3D Forked Lightning Bolts & Volumetric Storm Flash Illumination
// ============================================================================

// Bit-exact 3D integer lattice hash (zero GPU FMA straight-line artifacts at large world coordinates)
float wHash3i(int3 ip) {
    uint h = uint(ip.x) * 374761393u + uint(ip.y) * 668265263u + uint(ip.z) * 2147483647u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h = h ^ (h >> 16u);
    return float(h & 0x00FFFFFFu) * (1.0 / 16777216.0);
}

float wNoise3(float3 p) {
    float3 fl = floor(p);
    int3 i = int3(fl);
    float3 f = p - fl;
    float3 u = f * f * (3.0 - 2.0 * f);
    return lerp(
        lerp(lerp(wHash3i(i + int3(0,0,0)), wHash3i(i + int3(1,0,0)), u.x),
             lerp(wHash3i(i + int3(0,1,0)), wHash3i(i + int3(1,1,0)), u.x), u.y),
        lerp(lerp(wHash3i(i + int3(0,0,1)), wHash3i(i + int3(1,0,1)), u.x),
             lerp(wHash3i(i + int3(0,1,1)), wHash3i(i + int3(1,1,1)), u.x), u.y),
        u.z
    );
}

float wFbm3(float3 p) {
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 3; ++i) {
        v += a * wNoise3(p);
        p = p * 2.09 + float3(5.1, 2.7, 8.3);
        a *= 0.5;
    }
    return v;
}

// 3D Raymarched Forked Lightning Bolt in the sky
public float3 rfeEvalLightningBolt(
    float3 rayDir,
    float3 boltDir,
    float flashIntensity,
    float seed
) {
    if (flashIntensity < 0.02) return float3(0.0);

    float cosA = dot(rayDir, boltDir);
    if (cosA < 0.90) return float3(0.0);

    float3 upRef = (abs(boltDir.y) < 0.95) ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
    float3 bRight = normalize(cross(upRef, boltDir));
    float3 bUp = normalize(cross(boltDir, bRight));

    float dx = dot(rayDir, bRight);
    float dy = dot(rayDir, bUp);

    // Jagged multi-frequency lightning path descending from cloud base
    float jag = (wNoise3(float3(dy * 26.0, seed, 1.0)) - 0.5) * 0.032
              + (wNoise3(float3(dy * 95.0, seed * 2.1, 3.0)) - 0.5) * 0.010;
    float distMain = abs(dx - jag);

    // Secondary fork branch
    float forkMask = step(-0.12, dy) * step(dy, 0.08);
    float forkJag = jag + (dy - 0.08) * 0.42 + (wNoise3(float3(dy * 45.0, seed + 5.0, 2.0)) - 0.5) * 0.015;
    float distFork = abs(dx - forkJag);

    float vertMask = smoothstep(-0.22, -0.14, dy) * (1.0 - smoothstep(0.06, 0.18, dy));
    float core = exp(-distMain * 1400.0) * 6.5 + exp(-distMain * 180.0) * 0.85;
    float fork = (exp(-distFork * 1800.0) * 3.8 + exp(-distFork * 220.0) * 0.45) * forkMask;

    float3 boltCol = float3(0.72, 0.84, 1.35) * (core + fork) * vertMask * flashIntensity;
    // Wide storm-cloud illumination halo around bolt
    float halo = exp(-acos(clamp(cosA, -1.0, 1.0)) * 9.0) * 0.65 * flashIntensity;
    return boltCol + float3(0.45, 0.58, 1.05) * halo;
}

// Raymarched 3D Volumetric Rain, Snow, Snowstorm & Blizzard Curtains
public float4 rfeRaymarchWeather(
    float3 camPos,
    float3 rayDir,
    float maxDist,
    float rainIntensity,
    float snowIntensity,
    float windSpeed,
    float fogDensity,
    float3 sunColor,
    float3 skyHorizon,
    float flashIntensity,
    float time
) {
    float totalPrecip = rainIntensity + snowIntensity + fogDensity;
    if (totalPrecip < 0.01) return float4(0.0, 0.0, 0.0, 0.0);

    float3 accum = float3(0.0);
    float trans = 1.0;

    // March 14 volumetric precipitation shells from tStart=2m out to min(maxDist, 180m)
    const int kSteps = 14;
    const float tStart = 2.0;
    float marchMax = min(maxDist, 180.0);
    if (marchMax <= tStart) return float4(0.0, 0.0, 0.0, 0.0);
    float ds = (marchMax - tStart) / float(kSteps);

    float3 lightCol = sunColor * 0.45 + skyHorizon * 0.65 + float3(0.55, 0.70, 1.25) * flashIntensity * 2.2;

    [loop]
    for (int i = 0; i < kSteps; ++i) {
        if (trans < 0.05) break;
        float t = tStart + (float(i) + 0.5) * ds;
        if (t > marchMax) break;

        float3 p = camPos + rayDir * t;

        // 1. Raymarched 3D Rain Curtains (fast, wind-slanted streaks)
        float rainDens = 0.0;
        if (rainIntensity > 0.01) {
            float3 rainP = p;
            rainP.x += p.y * (windSpeed * 0.025);
            rainP.y += time * 24.0;
            rainP.x -= time * windSpeed * 0.65;
            float rStreak = wNoise3(rainP * float3(1.8, 0.14, 1.8));
            float rCurtain = wFbm3(p * 0.035 + float3(-time * windSpeed * 0.15, time * 1.8, 0.0));
            rainDens = smoothstep(0.68, 0.94, rStreak) * (0.35 + 0.85 * rCurtain) * rainIntensity * 0.018;
        }

        // 2. Raymarched 3D Snowfall / Blizzard Spindrift Vortices
        float snowDens = 0.0;
        if (snowIntensity > 0.01) {
            float3 snowP = p;
            snowP.x -= time * windSpeed * 0.55;
            snowP.y += time * (2.6 + windSpeed * 0.08);
            snowP.z -= time * windSpeed * 0.22;
            float flakes = wNoise3(snowP * float3(1.1, 0.75, 1.1));
            float gustWave = wFbm3(p * 0.028 + float3(-time * windSpeed * 0.22, time * 0.6, time * 0.15));
            float flakeMask = smoothstep(0.64 - min(0.18, snowIntensity * 0.08), 0.92, flakes);
            snowDens = (flakeMask * 0.022 + gustWave * gustWave * fogDensity * 0.014) * snowIntensity;
        }

        // 3. Blizzard / Storm Ground-to-Sky Whiteout Mist
        float mistDens = fogDensity * 0.0045 * exp(-max(p.y - camPos.y, 0.0) * 0.008);

        float d = rainDens + snowDens + mistDens;
        if (d > 0.0001) {
            float stepExt = exp(-d * ds);
            float3 col = lightCol;
            if (snowDens > rainDens) {
                float3 snowLit = float3(0.92, 0.95, 1.00) * (length(lightCol) * 0.85 + 0.015);
                col = lerp(col, snowLit, 0.55);
            }
            accum += trans * col * (1.0 - stepExt);
            trans *= stepExt;
        }
    }

    return float4(accum, 1.0 - trans);
}

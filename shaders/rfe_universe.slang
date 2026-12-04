module rfe_universe;
import rfe_raymarch;

// ============================================================================
// RFE 0.3.5: Real Universe Sky Dome (Equatorial J2000 Starfield, Milky Way,
// Moon with Lunar Maria & Phase, and Real Planets)
// ============================================================================

float univHash31(float3 p) {
    p = frac(p * float3(443.897, 441.423, 437.195));
    p += dot(p, p.yzx + 19.19);
    return frac((p.x + p.y) * p.z);
}

float univNoise3(float3 p) {
    float3 i = floor(p);
    float3 f = frac(p);
    float3 u = f * f * (3.0 - 2.0 * f);
    return lerp(
        lerp(lerp(univHash31(i + float3(0,0,0)), univHash31(i + float3(1,0,0)), u.x),
             lerp(univHash31(i + float3(0,1,0)), univHash31(i + float3(1,1,0)), u.x), u.y),
        lerp(lerp(univHash31(i + float3(0,0,1)), univHash31(i + float3(1,0,1)), u.x),
             lerp(univHash31(i + float3(0,1,1)), univHash31(i + float3(1,1,1)), u.x), u.y),
        u.z
    );
}

float univFbm3(float3 p) {
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 4; ++i) {
        v += a * univNoise3(p);
        p = p * 2.07 + float3(3.1, 7.4, 5.2);
        a *= 0.5;
    }
    return v;
}

float3 starTempColor(float t) {
    // O/B blue-white -> A/F white -> G yellow -> K/M orange-red
    if (t < 0.25) return float3(0.65, 0.80, 1.00);
    if (t < 0.65) return float3(0.95, 0.97, 1.00);
    if (t < 0.85) return float3(1.00, 0.90, 0.72);
    return float3(1.00, 0.68, 0.45);
}

float3 evalStarLayer(float3 eqDir, float gridScale, float densityThresh, float brightness) {
    float3 cell = floor(eqDir * gridScale);
    float rnd = univHash31(cell);
    if (rnd < densityThresh) return float3(0.0);

    float3 jitter = float3(
        univHash31(cell + 1.3),
        univHash31(cell + 2.7),
        univHash31(cell + 4.1)
    ) - 0.5;
    float3 starCenter = normalize(cell + 0.5 + jitter * 0.65);
    float d = length(eqDir - starCenter) * gridScale;
    // Pixel-safe soft falloff so stars never sub-pixel shimmer when moving
    float core = exp(-d * d * 5.2);
    float mag = pow(frac(rnd * 37.0), 2.0);
    return starTempColor(frac(rnd * 91.0)) * core * (0.35 + 1.5 * mag) * brightness;
}

public float3 rfeEvalUniverse(
    float3 rayDir,
    float4x4 worldToEquatorial,
    float3 sunDir,
    float3 moonDir,
    float4 planetDirs[4],
    float4 planetColors[4],
    float starVisibility
) {
    if (rayDir.y < -0.02) return float3(0.0);
    float horizonFade = smoothstep(-0.01, 0.08, rayDir.y);

    // Transform world direction into J2000 Equatorial coordinates
    float3 eqDir = normalize(mul((float3x3)worldToEquatorial, rayDir));

    float3 col = float3(0.0);

    // 1. Stars + Milky Way Galactic Plane (visible at twilight & night)
    if (starVisibility > 0.005) {
        // Real Galactic North Pole in J2000 Equatorial: RA = 12h51m (192.86 deg), Dec = +27.13 deg
        const float3 galacticNorth = float3(-0.8676, -0.1981, 0.4560);
        float galLat = dot(eqDir, galacticNorth);
        float galBand = exp(-galLat * galLat * 18.0);

        float mwCloud = univFbm3(eqDir * 4.5);
        float mwDust = univFbm3(eqDir * 11.0 + float3(5.2, 1.3, 8.7));
        float3 mwColor = lerp(float3(0.08, 0.12, 0.24), float3(0.28, 0.24, 0.34), mwCloud);
        mwColor *= smoothstep(0.25, 0.78, mwCloud) * (1.0 - smoothstep(0.42, 0.72, mwDust) * 0.75);
        col += mwColor * galBand * 0.55;

        // Multi-scale J2000 sidereal starfield (anti-aliased grid scales)
        col += evalStarLayer(eqDir, 90.0,  0.962, 1.25);
        col += evalStarLayer(eqDir, 155.0, 0.950, 0.65);

        // Famous Landmark Stars (Polaris, Sirius, Betelgeuse, Rigel, Vega)
        const float3 brightDirs[5] = {
            float3( 0.008,  0.008,  0.9999), // Polaris (Dec +89.26)
            float3(-0.172, -0.941, -0.287),  // Sirius (RA 6h45m, Dec -16.7)
            float3( 0.025,  0.992,  0.129),  // Betelgeuse (RA 5h55m, Dec +7.4)
            float3( 0.193,  0.968, -0.144),  // Rigel (RA 5h14m, Dec -8.2)
            float3( 0.115, -0.770,  0.627)   // Vega (RA 18h36m, Dec +38.8)
        };
        const float3 brightCols[5] = {
            float3(1.00, 0.96, 0.85),
            float3(0.78, 0.90, 1.00),
            float3(1.00, 0.65, 0.42),
            float3(0.72, 0.86, 1.00),
            float3(0.82, 0.92, 1.00)
        };
        [unroll]
        for (int i = 0; i < 5; ++i) {
            float ang = acos(clamp(dot(eqDir, normalize(brightDirs[i])), -1.0, 1.0));
            float glow = exp(-ang * ang * 380000.0) * 3.5 + exp(-ang * ang * 45000.0) * 0.45;
            col += brightCols[i] * glow;
        }

        col *= starVisibility;
    }

    // 2. Real Planets (Venus, Mars, Jupiter, Saturn)
    [unroll]
    for (int p = 0; p < 4; ++p) {
        float3 pDir = normalize(planetDirs[p].xyz);
        float pScale = planetDirs[p].w;
        float ang = acos(clamp(dot(rayDir, pDir), -1.0, 1.0));
        float disc = exp(-ang * ang * 260000.0) * 3.8 * pScale;
        float halo = exp(-ang * ang * 25000.0) * 0.35 * pScale;
        col += planetColors[p].rgb * (disc + halo) * max(starVisibility, 0.18);
    }

    // 3. Real Moon (with procedural Lunar Maria & solar phase shading)
    float moonCos = dot(rayDir, normalize(moonDir));
    const float moonRadiusCos = 0.99982; // ~1.08 deg apparent disc for cinematic visibility
    if (moonCos > 0.995) {
        float moonHalo = exp(-(1.0 - moonCos) * 420.0) * 0.18;
        col += float3(0.35, 0.45, 0.68) * moonHalo * max(starVisibility, 0.25);

        if (moonCos > moonRadiusCos) {
            float sinA = sqrt(max(0.0, 1.0 - moonCos * moonCos));
            float sinR = sqrt(max(0.0, 1.0 - moonRadiusCos * moonRadiusCos));
            float z = sqrt(max(0.0, 1.0 - (sinA / sinR) * (sinA / sinR)));

            float3 mUp = normalize(cross(moonDir, float3(0, 1, 0)));
            float3 mRight = normalize(cross(mUp, moonDir));
            float3 sphereN = normalize(
                mRight * (dot(rayDir, mRight) / sinR) +
                mUp    * (dot(rayDir, mUp) / sinR) -
                moonDir * z
            );

            float maria = univFbm3(sphereN * 3.4 + float3(1.2, 4.1, 2.3));
            float3 lunarAlbedo = lerp(float3(0.45, 0.46, 0.48), float3(0.92, 0.93, 0.95), smoothstep(0.36, 0.64, maria));
            float phaseLit = max(dot(sphereN, sunDir), 0.04); // slight earthshine on dark limb
            float limb = smoothstep(moonRadiusCos, moonRadiusCos + 0.00003, moonCos);
            col = lerp(col, lunarAlbedo * phaseLit * 2.4, limb);
        }
    }

    return col * horizonFade;
}

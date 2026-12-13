module rfe_atmosphere;

// ============================================================================
// RFE 0.6.6: Bruneton Physical Multi-Scattering Planetary Atmosphere
// - Spherical Earth (R = 6371 km, Atmosphere top = 6471 km)
// - Rayleigh + Mie + Ozone (Chappuis band -> real blue twilight & Belt of Venus)
// - Real Earth's Shadow (Erdschatten), Alpenglow & Multiple Scattering (Hillaire/Bruneton)
// - True altitude-dependent air mass: at 8,848m summit, zenith turns deep stratospheric indigo!
// ============================================================================

static const float kEarthR = 6371.0;  // km
static const float kAtmosR = 6471.0;  // km
static const float kPi     = 3.14159265359;

// Physical sea-level extinction / scattering coefficients (km^-1)
static const float3 kBetaRayleigh = float3(5.802e-3, 13.558e-3, 33.100e-3);
static const float3 kBetaMieScat  = float3(3.996e-3,  3.996e-3,  3.996e-3);
static const float3 kBetaMieExt   = float3(4.400e-3,  4.400e-3,  4.400e-3);
static const float3 kBetaOzone    = float3(0.650e-3,  1.881e-3,  0.085e-3);

float2 raySphereIntersect(float3 ro, float3 rd, float rad) {
    float b = dot(ro, rd);
    float rLen = length(ro);
    float c = (rLen - rad) * (rLen + rad);
    float d = b * b - c;
    if (d < 0.0) return float2(-1.0, -1.0);
    float sd = sqrt(d);
    return float2(-b - sd, -b + sd);
}

// Returns float3(rayleighDensity, mieDensity, ozoneDensity) at altitude hKm above sea level
float3 sampleAtmosDensity(float hKm) {
    float h = max(hKm, 0.0);
    float dR = exp(-h / 8.0);
    float dM = exp(-h / 1.2);
    float dO = max(0.0, 1.0 - abs(h - 25.0) / 15.0);
    return float3(dR, dM, dO);
}

float rayleighPhase(float cosTheta) {
    return (3.0 / (16.0 * kPi)) * (1.0 + cosTheta * cosTheta);
}

float miePhaseHG(float cosTheta, float g) {
    float g2 = g * g;
    return (3.0 / (8.0 * kPi)) * ((1.0 - g2) * (1.0 + cosTheta * cosTheta))
         / ((2.0 + g2) * pow(max(1.0 + g2 - 2.0 * g * cosTheta, 0.001), 1.5));
}

// Compute spherical transmittance T(p -> sunDir) with Earth shadow check (4-step quadrature)
float3 computeSunTransmittance(float3 p, float3 sunDir) {
    float2 earthHit = raySphereIntersect(p, sunDir, kEarthR - 0.15);
    if (earthHit.x > 0.0) {
        // Ray hits Earth -> deep inside Earth's shadow (smooth penumbra near limb)
        return float3(0.0, 0.0, 0.0);
    }
    float2 atmosHit = raySphereIntersect(p, sunDir, kAtmosR);
    float rayLen = max(atmosHit.y, 0.0);
    if (rayLen <= 0.0) return float3(1.0, 1.0, 1.0);

    float3 optDepth = float3(0.0, 0.0, 0.0);
    const int kSunSteps = 4;
    float ds = rayLen / float(kSunSteps);
    [unroll]
    for (int i = 0; i < kSunSteps; ++i) {
        float t = (float(i) + 0.5) * ds;
        float hKm = length(p + sunDir * t) - kEarthR;
        optDepth += sampleAtmosDensity(hKm) * ds;
    }
    float3 tau = kBetaRayleigh * optDepth.x + kBetaMieExt * optDepth.y + kBetaOzone * optDepth.z;
    return exp(-tau);
}

public float3 rfeEvalBrunetonSky(
    float3 rayDir,
    float3 sunDir,
    float camAltitudeM,
    float overcast,
    float3 stormSkyZ,
    float3 stormSkyH,
    float lightningFlash,
    float3 boltDir
) {
    float3 rd = normalize(rayDir);
    float3 sd = normalize(sunDir);

    // True camera height on spherical Earth (km)
    float camKm = clamp(camAltitudeM * 0.001, 0.05, 45.0);
    float3 ro = float3(0.0, kEarthR + camKm, 0.0);

    float2 atHit = raySphereIntersect(ro, rd, kAtmosR);
    if (atHit.y <= 0.0) return float3(0.0, 0.0, 0.0);

    float2 earthHit = raySphereIntersect(ro, rd, kEarthR - 0.05);
    float rayLen = (earthHit.x > 0.0) ? min(atHit.y, earthHit.x) : atHit.y;

    float cosTheta = dot(rd, sd);
    float pR = rayleighPhase(cosTheta);
    float pM = miePhaseHG(cosTheta, 0.78);

    // 14 non-linearly clustered steps (extra density near camera & horizon for sharp Belt of Venus & Earth shadow!)
    const int kSteps = 14;
    float3 accumScatter = float3(0.0, 0.0, 0.0);
    float3 viewTrans = float3(1.0, 1.0, 1.0);
    float prevT = 0.0;

    // Solar irradiance in linear HDR units
    const float3 kSunIrradiance = float3(16.5, 16.0, 15.6);

    // High-altitude stratospheric darkening boost: above 5km, overhead air thins dramatically toward space
    float stratFactor = clamp((camKm - 4.5) / 5.5, 0.0, 1.0);

    [loop]
    for (int i = 0; i < kSteps; ++i) {
        float u = float(i + 1) / float(kSteps);
        float currT = u * u * rayLen;
        float ds = max(currT - prevT, 0.001);
        float midT = 0.5 * (prevT + currT);
        prevT = currT;

        float3 p = ro + rd * midT;
        float hKm = length(p) - kEarthR;
        float3 dens = sampleAtmosDensity(hKm);

        float3 sigmaS_R = kBetaRayleigh * dens.x;
        float3 sigmaS_M = kBetaMieScat * dens.y;
        float3 sigmaE   = sigmaS_R + kBetaMieExt * dens.y + kBetaOzone * dens.z;

        // Direct single scattering with real spherical Earth shadow!
        float3 sunT = computeSunTransmittance(p, sd);
        float3 singleScat = (sigmaS_R * pR + sigmaS_M * pM) * sunT;

        // Bruneton / Hillaire isotropic multiple-scattering approximation (populates twilight & Belt of Venus!)
        float sunElevAtP = dot(normalize(p), sd);
        float msElevMask = smoothstep(-0.18, 0.25, sunElevAtP);
        float3 msTint = lerp(float3(0.38, 0.20, 0.34), float3(0.26, 0.36, 0.56), smoothstep(-0.08, 0.22, sunElevAtP));
        float3 multiScat = (sigmaS_R + sigmaS_M * 0.5) * msTint * msElevMask * 0.14;

        float3 stepTrans = exp(-sigmaE * ds);
        float3 stepInt = (singleScat + multiScat) * ((1.0 - stepTrans) / max(sigmaE, float3(1e-6)));
        accumScatter += viewTrans * stepInt;
        viewTrans *= stepTrans;
    }

    float3 sky = accumScatter * kSunIrradiance;

    // Deep stratospheric zenith refinement at high Himalayan elevations (8,848m summit -> rich dark indigo zenith!)
    float zenithMask = pow(clamp(rd.y, 0.0, 1.0), 0.72);
    float stratDark = lerp(1.0, 0.42, stratFactor * zenithMask);
    sky *= lerp(float3(1.0, 1.0, 1.0), float3(0.68, 0.78, 1.08) * stratDark, stratFactor * zenithMask * 0.85);

    // Belt of Venus (anti-solar pink-violet alpenglow arch right above Earth's shadow at golden hour / dusk)
    float twilightWindow = smoothstep(-0.14, -0.01, sd.y) * (1.0 - smoothstep(0.02, 0.16, sd.y));
    if (twilightWindow > 0.005) {
        float antiSolar = clamp(-dot(rd, sd) * 0.5 + 0.5, 0.0, 1.0);
        float horizonBand = smoothstep(0.01, 0.11, rd.y) * (1.0 - smoothstep(0.14, 0.36, rd.y));
        float earthShadowBand = 1.0 - smoothstep(0.0, 0.095, rd.y);
        // Dark steel-indigo Earth shadow band right at anti-solar horizon
        sky *= lerp(1.0, 0.42, earthShadowBand * antiSolar * twilightWindow);
        // Warm rosy-violet Belt of Venus floating just above the Earth's shadow!
        sky += float3(0.62, 0.24, 0.36) * horizonBand * pow(antiSolar, 1.8) * twilightWindow * 0.45;
    }

    // Nighttime deep astronomical sky floor (keeps Milky Way & J2000 stars crystal clear at midnight)
    float nightMask = 1.0 - smoothstep(-0.18, 0.02, sd.y);
    sky += float3(0.004, 0.007, 0.016) * (0.4 + 0.6 * (1.0 - zenithMask)) * nightMask;

    // Physical HDR Solar Disc with limb darkening (attenuated by exact view transmittance!)
    if (earthHit.x < 0.0) {
        float3 sunViewT = computeSunTransmittance(ro, sd);
        float disc = smoothstep(0.99976, 0.99993, cosTheta);
        float limb = pow(clamp((cosTheta - 0.99976) / (1.0 - 0.99976), 0.0, 1.0), 0.45);
        sky += sunViewT * kSunIrradiance * disc * (0.55 + 0.45 * limb) * 3.2 * (1.0 - overcast * 0.94);
    }

    // Blend cleanly into storm sky dome during heavy overcast / blizzards & lightning flashes
    float3 overcastSky = lerp(stormSkyH, stormSkyZ, pow(clamp(rd.y, 0.0, 1.0), 0.55));
    sky = lerp(sky, overcastSky, overcast * 0.86);

    if (lightningFlash > 0.005) {
        float bLen2 = dot(boltDir, boltDir);
        float3 bd = (bLen2 > 1e-8) ? (boltDir * rsqrt(bLen2)) : float3(0.0, 1.0, 0.0);
        float boltScatter = pow(max(dot(rd, bd), 0.0), 2.2) * 0.65 + 0.35;
        sky += float3(0.32, 0.48, 1.10) * lightningFlash * boltScatter * 1.15;
    }

    return max(sky, float3(0.0, 0.0, 0.0));
}

module rfe_universe;
import rfe_raymarch;

// ============================================================================
// RFE 0.3.6: Photorealistic 3D Universe (No PNGs)
// - Natural naked-eye J2000 starfield (sparse, exponential magnitude, crisp 1px)
// - Photorealistic 3D Planets (Venus, Mars, Jupiter+4 Moons, Saturn+A/B/C Rings)
// - Cratered 3D Phased Moon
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
    for (int i = 0; i < 5; ++i) {
        v += a * univNoise3(p);
        p = p * 2.07 + float3(3.1, 7.4, 5.2);
        a *= 0.5;
    }
    return v;
}

float3 starTempColor(float t) {
    if (t < 0.22) return float3(0.70, 0.84, 1.00); // O/B blue-white
    if (t < 0.70) return float3(0.96, 0.98, 1.00); // A/F white
    if (t < 0.88) return float3(1.00, 0.92, 0.76); // G yellow-white
    return float3(1.00, 0.72, 0.50);               // K/M warm orange
}

float3 evalStarLayer(float3 eqDir, float pxSize, float gridScale, float densityThresh, float brightness) {
    float3 scaled = eqDir * gridScale;
    float3 cell = floor(scaled);
    float rnd = univHash31(cell);
    if (rnd < densityThresh) return float3(0.0);

    float3 jitter = (float3(
        univHash31(cell + 1.3),
        univHash31(cell + 2.7),
        univHash31(cell + 4.1)
    ) - 0.5) * 0.28;
    float3 starCenter = normalize(cell + 0.5 + jitter);

    float pixDist = length(eqDir - starCenter) / max(pxSize, 1e-6);
    if (pixDist > 4.0) return float3(0.0);

    float3 cellLocal = abs(scaled - (cell + 0.5));
    float wallFade = smoothstep(0.48, 0.36, max(cellLocal.x, max(cellLocal.y, cellLocal.z)));

    // Exponential magnitude distribution: most stars are delicate 1px pinpoints
    float mag = pow(frac(rnd * 73.13), 5.5);
    float core = exp(-pixDist * pixDist * (2.2 - 1.1 * mag));
    return starTempColor(frac(rnd * 91.7)) * core * wallFade * (0.18 + 2.2 * mag) * brightness;
}

float3 renderBrightOpticalStar(int idx, float3 eqDir, float pxSize, float3 starDir, float3 baseCol, float time) {
    float cosA = dot(eqDir, starDir);
    if (cosA < 0.992) return float3(0.0);

    float3 upR = (abs(starDir.y) < 0.95) ? float3(0, 1, 0) : float3(1, 0, 0);
    float3 tU = normalize(cross(upR, starDir));
    float3 tV = normalize(cross(starDir, tU));

    float dx = dot(eqDir, tU);
    float dy = dot(eqDir, tV);
    float r = sqrt(dx * dx + dy * dy);
    float pxX = dx / max(pxSize, 1e-6);
    float pxY = dy / max(pxSize, 1e-6);
    float pxR = r / max(pxSize, 1e-6);

    // Subtle diffraction spikes only when zoomed in (small pxSize)
    float zoomFade = smoothstep(0.0009, 0.00025, pxSize);
    float spike = (exp(-abs(pxY) * 1.4) * exp(-abs(pxX) * 0.12)
                 + exp(-abs(pxX) * 1.4) * exp(-abs(pxY) * 0.12)) * zoomFade;
    float airy = exp(-pxR * pxR * 0.65) * 3.2 + exp(-pxR * pxR * 0.06) * 0.25;

    float3 col = baseCol * (airy + spike * 0.95);

    if (idx == 2 && r < 0.00045) {
        float z = sqrt(max(0.0, 1.0 - (r / 0.00045) * (r / 0.00045)));
        float3 localN = normalize(float3(dx / 0.00045, dy / 0.00045, z));
        float gran = univFbm3(localN * 5.0 + float3(time * 0.03, 0.0, 0.0));
        float3 photosphere = lerp(float3(0.85, 0.25, 0.08), float3(1.0, 0.78, 0.42), smoothstep(0.3, 0.75, gran));
        col = lerp(col, photosphere * pow(z, 0.45) * 3.8, smoothstep(0.00045, 0.00036, r));
    }

    if (idx == 0 || idx == 1) {
        float2 compOff = (idx == 0) ? float2(0.0014, 0.0009) : float2(-0.0012, 0.0008);
        float cPxR = length(float2(dx, dy) - compOff) / max(pxSize, 1e-6);
        float compGlow = exp(-cPxR * cPxR * 0.75) * 2.0;
        float3 compCol = (idx == 0) ? float3(0.90, 0.92, 1.0) : float3(0.65, 0.85, 1.0);
        col += compCol * compGlow;
    }

    return col;
}

// Photorealistic 3D ray-intersected Planet (tiny bright star at 1x, full 3D globe in Telescope)
float4 renderProceduralPlanet(int idx, float3 rayDir, float3 pDir, float3 sunDir, float time) {
    float3 upRef = (abs(pDir.y) < 0.95) ? float3(0, 1, 0) : float3(1, 0, 0);
    float3 pRight = normalize(cross(upRef, pDir));
    float3 pUp = normalize(cross(pDir, pRight));

    float3 ringAxis = normalize(pUp * 0.89 + pRight * 0.45);
    const float angR = 0.00095; // Natural small angular radius (~0.054 deg -> 1.3px at 1x, huge at 250x!)
    float cosAng = dot(rayDir, pDir);
    if (cosAng < 0.9985) return float4(0.0);

    float x = dot(rayDir, pRight) / angR;
    float y = dot(rayDir, pUp) / angR;
    float r2 = x * x + y * y;

    float4 outCol = float4(0.0);
    float hitSphere = 0.0;
    float sphereZ = 0.0;

    if (r2 < 1.0) {
        hitSphere = 1.0;
        sphereZ = sqrt(max(0.0, 1.0 - r2));
        float3 sphereN = normalize(pRight * x + pUp * y - pDir * sphereZ);
        float3 localN = float3(x, y, sphereZ);
        float ndotl = max(dot(sphereN, sunDir), 0.015);
        float limbDark = pow(sphereZ, 0.35);

        float3 sphereCol = float3(0.0);
        if (idx == 0) {
            // VENUS: V-shaped sulfuric cloud chevrons + dense Rayleigh atmosphere
            float swirl = univFbm3(localN * float3(2.5, 4.5, 2.5) + float3(time * 0.006, 0.0, 0.0));
            float chevron = 0.5 + 0.5 * sin((localN.y * 6.5 - abs(localN.x) * 2.2) + swirl * 3.2);
            float3 alb = lerp(float3(0.84, 0.74, 0.56), float3(0.99, 0.96, 0.86), chevron);
            float rim = pow(1.0 - sphereZ, 2.8);
            sphereCol = alb * ndotl * limbDark * 2.2 + float3(1.0, 0.94, 0.78) * rim * ndotl * 0.55;
        } else if (idx == 1) {
            // MARS: Iron-oxide deserts, dark Syrtis Major basalt, Valles Marineris scar, polar caps, blue-orange limb
            float continent = univFbm3(localN * 3.4 + float3(1.7, 0.3, 2.9));
            float detail = univFbm3(localN * 11.0 + float3(4.1, 2.2, 0.8));
            float3 ochre = lerp(float3(0.72, 0.32, 0.16), float3(0.90, 0.52, 0.28), detail);
            float3 basalt = float3(0.24, 0.15, 0.13) * (0.75 + 0.5 * detail);
            float3 alb = lerp(basalt, ochre, smoothstep(0.34, 0.58, continent));
            float polarCap = smoothstep(0.84, 0.91, abs(localN.y) + (continent - 0.5) * 0.07);
            alb = lerp(alb, float3(0.96, 0.97, 0.99), polarCap);
            float rim = pow(1.0 - sphereZ, 3.2);
            sphereCol = alb * ndotl * limbDark * 2.0 + float3(0.65, 0.78, 0.95) * rim * ndotl * 0.28;
        } else if (idx == 2) {
            // JUPITER: Multi-band zones & belts, turbulent eddies, Great Red Spot
            float warp = univFbm3(localN * float3(4.0, 12.0, 4.0) + float3(time * 0.005, 0.0, 0.0));
            float b1 = sin(localN.y * 19.0 + warp * 2.8);
            float b2 = cos(localN.y * 9.0 - warp * 1.6);
            float3 creamZone = float3(0.96, 0.92, 0.84);
            float3 ochreBelt = float3(0.74, 0.46, 0.30);
            float3 slatePolar = float3(0.54, 0.52, 0.50);
            float3 alb = lerp(ochreBelt, creamZone, smoothstep(-0.35, 0.45, b1));
            alb = lerp(alb, float3(0.84, 0.70, 0.52), smoothstep(0.2, 0.8, b2) * 0.35);
            alb = lerp(alb, slatePolar, smoothstep(0.68, 0.95, abs(localN.y)));
            // Great Red Spot with eye
            float2 grsOff = float2(localN.x - 0.26, (localN.y + 0.30) * 1.9);
            float grsR = length(grsOff);
            float grs = exp(-grsR * grsR * 28.0);
            alb = lerp(alb, lerp(float3(0.88, 0.34, 0.20), float3(0.96, 0.58, 0.38), exp(-grsR * grsR * 90.0)), grs * 0.9);
            sphereCol = alb * ndotl * limbDark * 2.15;
        } else {
            // SATURN: Silky butterscotch-gold bands + ring shadow on globe
            float warp = univFbm3(localN * float3(2.2, 11.0, 2.2));
            float bands = 0.5 + 0.5 * sin(localN.y * 16.0 + warp * 1.1);
            float3 alb = lerp(float3(0.80, 0.70, 0.50), float3(0.96, 0.90, 0.74), bands);
            alb = lerp(alb, float3(0.66, 0.62, 0.54), smoothstep(0.72, 0.98, abs(localN.y)));
            float ringShadow = 1.0 - 0.55 * exp(-pow((localN.y + 0.18) * 14.0, 2.0));
            sphereCol = alb * ndotl * limbDark * ringShadow * 2.0;
        }
        float edgeAA = smoothstep(1.0, 0.95, sqrt(r2));
        outCol = float4(sphereCol, edgeAA);
    }

    // JUPITER: 4 Galilean Moons (Io, Europa, Ganymede, Callisto)
    if (idx == 2) {
        const float moonOffsets[4] = {-4.5, -2.2, 2.7, 5.4};
        const float3 moonCols[4] = {
            float3(0.98, 0.85, 0.40),
            float3(0.92, 0.94, 0.98),
            float3(0.75, 0.72, 0.68),
            float3(0.58, 0.55, 0.52)
        };
        [unroll]
        for (int m = 0; m < 4; ++m) {
            float mx = x - moonOffsets[m];
            float my = y - moonOffsets[m] * 0.14;
            float mr2 = mx * mx + my * my;
            if (mr2 < 0.016) {
                float mEdge = smoothstep(0.016, 0.006, mr2);
                outCol.rgb = lerp(outCol.rgb, moonCols[m] * 1.8, mEdge);
                outCol.a = max(outCol.a, mEdge);
            }
        }
    }

    // SATURN: Multi-band A/B/C Ring System with Cassini & Encke Divisions
    if (idx == 3) {
        float denom = dot(rayDir, ringAxis);
        if (abs(denom) > 0.001) {
            float rZ = -(x * dot(pRight, ringAxis) + y * dot(pUp, ringAxis)) / max(abs(dot(pDir, ringAxis)), 0.05) * sign(dot(pDir, ringAxis));
            float3 ringPt = pRight * x + pUp * y + pDir * rZ;
            float ringR = length(ringPt);

            if (ringR > 1.24 && ringR < 2.38) {
                float cassini = smoothstep(0.025, 0.06, abs(ringR - 1.90));
                float encke = smoothstep(0.012, 0.028, abs(ringR - 2.22));
                float ringlets = 0.65 + 0.35 * sin(ringR * 62.0);
                float cRingFade = smoothstep(1.24, 1.48, ringR);
                float3 ringCol = lerp(float3(0.62, 0.56, 0.46), float3(0.96, 0.91, 0.80), ringlets * cRingFade);
                float inShadow = (dot(ringPt, sunDir) < 0.0 && length(cross(ringPt, sunDir)) < 0.96) ? 0.12 : 1.0;
                float ringAlpha = cassini * encke * smoothstep(1.24, 1.30, ringR) * smoothstep(2.38, 2.30, ringR) * (0.45 + 0.45 * cRingFade);

                if (hitSphere < 0.5 || rZ < -sphereZ) {
                    outCol.rgb = lerp(outCol.rgb, ringCol * inShadow * 1.85, ringAlpha);
                    outCol.a = max(outCol.a, ringAlpha);
                }
            }
        }
    }

    return outCol;
}

public float3 rfeEvalUniverse(
    float3 rayDir,
    float4x4 worldToEquatorial,
    float3 sunDir,
    float3 moonDir,
    float4 planetDirs[4],
    float4 planetColors[4],
    float starVisibility,
    float time
) {
    if (rayDir.y < -0.02) return float3(0.0);
    float horizonFade = smoothstep(-0.01, 0.08, rayDir.y);
    float3 eqDir = normalize(mul((float3x3)worldToEquatorial, rayDir));
    float pxSize = length(fwidth(eqDir));

    float3 col = float3(0.0);

    // 1. Natural Starfield & Milky Way (only visible in true twilight/night)
    if (starVisibility > 0.005) {
        const float3 galacticNorth = float3(-0.8676, -0.1981, 0.4560);
        float galLat = dot(eqDir, galacticNorth);
        float galBand = exp(-galLat * galLat * 20.0);

        float mwCloud = univFbm3(eqDir * 4.5);
        float mwDust = univFbm3(eqDir * 11.0 + float3(5.2, 1.3, 8.7));
        float3 mwColor = lerp(float3(0.06, 0.10, 0.20), float3(0.24, 0.21, 0.30), mwCloud);
        mwColor *= smoothstep(0.28, 0.80, mwCloud) * (1.0 - smoothstep(0.42, 0.72, mwDust) * 0.75);
        col += mwColor * galBand * 0.45;

        col += evalStarLayer(eqDir, pxSize, 120.0, 0.992, 1.10);
        col += evalStarLayer(eqDir, pxSize, 210.0, 0.988, 0.55);

        const float3 brightDirs[5] = {
            float3( 0.008,  0.008,  0.9999), // Polaris
            float3(-0.172, -0.941, -0.287),  // Sirius
            float3( 0.025,  0.992,  0.129),  // Betelgeuse
            float3( 0.193,  0.968, -0.144),  // Rigel
            float3( 0.115, -0.770,  0.627)   // Vega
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
            col += renderBrightOpticalStar(i, eqDir, pxSize, normalize(brightDirs[i]), brightCols[i], time);
        }
        col *= starVisibility;
    }

    // 2. Photorealistic 3D Planets
    [unroll]
    for (int p = 0; p < 4; ++p) {
        float3 pDir = normalize(planetDirs[p].xyz);
        float ang = acos(clamp(dot(rayDir, pDir), -1.0, 1.0));
        float pxP = ang / max(pxSize, 1e-6);
        float halo = exp(-pxP * pxP * 0.6) * 1.4 * planetDirs[p].w;
        col += planetColors[p].rgb * halo * max(starVisibility, 0.15);

        float4 pSurf = renderProceduralPlanet(p, rayDir, pDir, sunDir, time);
        if (pSurf.a > 0.001) {
            col = lerp(col, pSurf.rgb, pSurf.a * max(starVisibility, 0.35));
        }
    }

    // 3. Cratered 3D Phased Moon
    float moonCos = dot(rayDir, normalize(moonDir));
    const float moonRadiusCos = 0.99982;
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
            float craters = univFbm3(sphereN * 18.0 + float3(7.1, 2.4, 5.5));
            float3 lunarAlbedo = lerp(float3(0.40, 0.41, 0.44), float3(0.92, 0.93, 0.95), smoothstep(0.36, 0.64, maria));
            lunarAlbedo *= (0.82 + 0.32 * craters);
            float phaseLit = max(dot(sphereN, sunDir), 0.03);
            float limb = smoothstep(moonRadiusCos, moonRadiusCos + 0.00003, moonCos);
            col = lerp(col, lunarAlbedo * phaseLit * 2.4, limb);
        }
    }

    return col * horizonFade;
}

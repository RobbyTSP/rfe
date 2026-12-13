module rfe_universe;
import rfe_raymarch;

// ============================================================================
// RFE 0.3.6.1: Photorealistic 3D Universe (No PNGs)
// - Planets & Dwarf Planets: Venus, Mars, Jupiter, Saturn, Ceres, Pluto, Eris, Makemake
// - All Major Moons: Moon, Phobos/Deimos, Io/Europa/Ganymede/Callisto,
//   Mimas/Enceladus/Tethys/Dione/Rhea/Titan/Iapetus, Charon, Dysnomia
// - True 27.4 deg Tilted Saturn A/B/C/F Rings with Cassini & Encke Divisions
// ============================================================================

// Bit-exact 3D integer lattice hash (zero GPU FMA rounding discontinuities)
float univHash3i(int3 ip) {
    uint h = uint(ip.x) * 374761393u + uint(ip.y) * 668265263u + uint(ip.z) * 2147483647u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h = h ^ (h >> 16u);
    return float(h & 0x00FFFFFFu) * (1.0 / 16777216.0);
}

float univHash31(float3 p) {
    return univHash3i(int3(floor(p)));
}

float univNoise3(float3 p) {
    float3 fl = floor(p);
    int3 i = int3(fl);
    float3 f = p - fl;
    float3 u = f * f * (3.0 - 2.0 * f);
    return lerp(
        lerp(lerp(univHash3i(i + int3(0,0,0)), univHash3i(i + int3(1,0,0)), u.x),
             lerp(univHash3i(i + int3(0,1,0)), univHash3i(i + int3(1,1,0)), u.x), u.y),
        lerp(lerp(univHash3i(i + int3(0,0,1)), univHash3i(i + int3(1,0,1)), u.x),
             lerp(univHash3i(i + int3(0,1,1)), univHash3i(i + int3(1,1,1)), u.x), u.y),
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
    if (t < 0.22) return float3(0.70, 0.84, 1.00);
    if (t < 0.70) return float3(0.96, 0.98, 1.00);
    if (t < 0.88) return float3(1.00, 0.92, 0.76);
    return float3(1.00, 0.72, 0.50);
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
    float wallFade = 1.0 - smoothstep(0.36, 0.48, max(cellLocal.x, max(cellLocal.y, cellLocal.z)));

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

    float zoomFade = 1.0 - smoothstep(0.00025, 0.0009, pxSize);
    float spike = (exp(-abs(pxY) * 1.4) * exp(-abs(pxX) * 0.12)
                 + exp(-abs(pxX) * 1.4) * exp(-abs(pxY) * 0.12)) * zoomFade;
    float airy = exp(-pxR * pxR * 0.65) * 3.2 + exp(-pxR * pxR * 0.06) * 0.25;

    float3 col = baseCol * (airy + spike * 0.95);

    if (idx == 2 && r < 0.00045) {
        float z = sqrt(max(0.0, 1.0 - (r / 0.00045) * (r / 0.00045)));
        float3 localN = normalize(float3(dx / 0.00045, dy / 0.00045, z));
        float gran = univFbm3(localN * 5.0 + float3(time * 0.03, 0.0, 0.0));
        float3 photosphere = lerp(float3(0.85, 0.25, 0.08), float3(1.0, 0.78, 0.42), smoothstep(0.3, 0.75, gran));
        col = lerp(col, photosphere * pow(max(z, 1e-4), 0.45) * 3.8, 1.0 - smoothstep(0.00036, 0.00045, r));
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

// Helper to draw a small orbiting moon in local planet-radius coordinates
void drawMoonDot(float x, float y, float mx, float my, float mr, float3 mCol, inout float4 outCol) {
    float dx = x - mx;
    float dy = y - my;
    float d2 = dx * dx + dy * dy;
    float r2 = mr * mr;
    if (d2 < r2) {
        float z = sqrt(max(0.0, 1.0 - d2 / r2));
        float shade = 0.55 + 0.45 * z;
        float edge = 1.0 - smoothstep(r2 * 0.45, r2, d2);
        outCol.rgb = lerp(outCol.rgb, mCol * shade * 1.9, edge);
        outCol.a = max(outCol.a, edge);
    }
}

float4 renderProceduralPlanet(int idx, float3 rayDir, float3 pDir, float3 sunDir, float time) {
    float3 upRef = (abs(pDir.y) < 0.95) ? float3(0, 1, 0) : float3(1, 0, 0);
    float3 pRight = normalize(cross(upRef, pDir));
    float3 pUp = normalize(cross(pDir, pRight));

    // Dwarf planets (idx >= 4) have smaller physical disc than gas giants
    float angR = (idx >= 4) ? 0.00052 : 0.00095;
    float cosAng = dot(rayDir, pDir);
    if (cosAng < 0.9965) return float4(0.0);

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
        float ndotl = max(dot(sphereN, sunDir), 0.02);
        float limbDark = pow(sphereZ, 0.35);

        float3 sphereCol = float3(0.0);
        if (idx == 0) {
            // VENUS
            float swirl = univFbm3(localN * float3(2.5, 4.5, 2.5) + float3(time * 0.006, 0.0, 0.0));
            float chevron = 0.5 + 0.5 * sin((localN.y * 6.5 - abs(localN.x) * 2.2) + swirl * 3.2);
            float3 alb = lerp(float3(0.84, 0.74, 0.56), float3(0.99, 0.96, 0.86), chevron);
            float rim = pow(1.0 - sphereZ, 2.8);
            sphereCol = alb * ndotl * limbDark * 2.2 + float3(1.0, 0.94, 0.78) * rim * ndotl * 0.55;
        } else if (idx == 1) {
            // MARS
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
            // JUPITER
            float warp = univFbm3(localN * float3(4.0, 12.0, 4.0) + float3(time * 0.005, 0.0, 0.0));
            float b1 = sin(localN.y * 19.0 + warp * 2.8);
            float b2 = cos(localN.y * 9.0 - warp * 1.6);
            float3 alb = lerp(float3(0.74, 0.46, 0.30), float3(0.96, 0.92, 0.84), smoothstep(-0.35, 0.45, b1));
            alb = lerp(alb, float3(0.84, 0.70, 0.52), smoothstep(0.2, 0.8, b2) * 0.35);
            alb = lerp(alb, float3(0.54, 0.52, 0.50), smoothstep(0.68, 0.95, abs(localN.y)));
            float2 grsOff = float2(localN.x - 0.26, (localN.y + 0.30) * 1.9);
            float grsR = length(grsOff);
            float grs = exp(-grsR * grsR * 28.0);
            alb = lerp(alb, lerp(float3(0.88, 0.34, 0.20), float3(0.96, 0.58, 0.38), exp(-grsR * grsR * 90.0)), grs * 0.9);
            sphereCol = alb * ndotl * limbDark * 2.15;
        } else if (idx == 3) {
            // SATURN
            float warp = univFbm3(localN * float3(2.2, 11.0, 2.2));
            float bands = 0.5 + 0.5 * sin(localN.y * 16.0 + warp * 1.1);
            float3 alb = lerp(float3(0.80, 0.70, 0.50), float3(0.96, 0.90, 0.74), bands);
            alb = lerp(alb, float3(0.66, 0.62, 0.54), smoothstep(0.72, 0.98, abs(localN.y)));
            float rsT = (localN.y + 0.22) * 12.0;
            float ringShadow = 1.0 - 0.50 * exp(-(rsT * rsT));
            sphereCol = alb * ndotl * limbDark * ringShadow * 2.05;
        } else if (idx == 4) {
            // CERES: Cratered slate dwarf planet + bright Occator Crater salt spots
            float cr = univFbm3(localN * 7.5 + float3(2.1, 4.3, 1.7));
            float3 alb = lerp(float3(0.32, 0.33, 0.35), float3(0.58, 0.59, 0.61), cr);
            float occator = exp(-dot(localN.xy - float2(0.18, 0.12), localN.xy - float2(0.18, 0.12)) * 95.0);
            alb = lerp(alb, float3(0.98, 0.99, 1.0), occator * 0.85);
            sphereCol = alb * ndotl * limbDark * 2.0;
        } else if (idx == 5) {
            // PLUTO: Reddish-tan tholins + bright Tombaugh Regio ("Heart") nitrogen ice
            float ter = univFbm3(localN * 4.5 + float3(3.3, 1.1, 2.7));
            float3 alb = lerp(float3(0.45, 0.28, 0.22), float3(0.84, 0.72, 0.62), ter);
            float2 hPos = localN.xy - float2(0.12, -0.05);
            float heart = exp(-dot(hPos * float2(1.1, 1.4), hPos * float2(1.1, 1.4)) * 18.0);
            alb = lerp(alb, float3(0.96, 0.94, 0.90), smoothstep(0.35, 0.72, heart));
            sphereCol = alb * ndotl * limbDark * 2.1;
        } else if (idx == 6) {
            // ERIS: Bright high-albedo methane-ice Kuiper dwarf planet
            float ice = univFbm3(localN * 5.0);
            float3 alb = lerp(float3(0.82, 0.85, 0.90), float3(0.98, 0.99, 1.00), ice);
            sphereCol = alb * ndotl * limbDark * 2.2;
        } else {
            // MAKEMAKE: Reddish-brown tholin-rich dwarf planet
            float ter = univFbm3(localN * 5.5 + float3(0.5, 2.2, 4.1));
            float3 alb = lerp(float3(0.62, 0.34, 0.22), float3(0.88, 0.56, 0.38), ter);
            sphereCol = alb * ndotl * limbDark * 2.0;
        }
        float edgeAA = 1.0 - smoothstep(0.95, 1.0, sqrt(r2));
        outCol = float4(sphereCol, edgeAA);
    }

    // MOONS FOR MARS (Phobos & Deimos)
    if (idx == 1) {
        drawMoonDot(x, y, -1.75, 0.35, 0.08, float3(0.62, 0.58, 0.55), outCol); // Phobos
        drawMoonDot(x, y,  2.85, -0.48, 0.06, float3(0.68, 0.64, 0.60), outCol); // Deimos
    }
    // MOONS FOR JUPITER (Io, Europa, Ganymede, Callisto)
    if (idx == 2) {
        drawMoonDot(x, y, -4.6, -0.60, 0.11, float3(0.98, 0.85, 0.40), outCol); // Io
        drawMoonDot(x, y, -2.2, -0.28, 0.10, float3(0.92, 0.94, 0.98), outCol); // Europa
        drawMoonDot(x, y,  2.7,  0.36, 0.13, float3(0.75, 0.72, 0.68), outCol); // Ganymede
        drawMoonDot(x, y,  5.5,  0.72, 0.12, float3(0.58, 0.55, 0.52), outCol); // Callisto
    }
    // MOONS FOR PLUTO (Charon) & ERIS (Dysnomia)
    if (idx == 5) {
        drawMoonDot(x, y, -2.4, 0.65, 0.42, float3(0.72, 0.70, 0.72), outCol); // Charon (large binary!)
    }
    if (idx == 6) {
        drawMoonDot(x, y, 2.6, -0.55, 0.22, float3(0.68, 0.70, 0.76), outCol); // Dysnomia
    }

    // SATURN: True 27.4 deg Tilted 3D Ring System + All 7 Major Saturnian Moons!
    if (idx == 3) {
        // Local tilted ring normal in (pRight, pUp, -pDir) basis
        // az = +0.46 tilts the northern ring face 27.4 deg toward the viewer!
        float3 localRingAxis = normalize(float3(0.18, 0.87, 0.46));
        float z = -(x * localRingAxis.x + y * localRingAxis.y) / localRingAxis.z;
        float3 ringPt = float3(x, y, z);
        float ringR = length(ringPt);

        if (ringR > 1.23 && ringR < 2.34) {
            // Ring bands: C (1.23-1.52), B (1.52-1.95), Cassini (1.95-2.03), A (2.03-2.27), Encke (2.21), F (2.32)
            float cassini = smoothstep(0.015, 0.038, abs(ringR - 1.99));
            float encke = smoothstep(0.008, 0.020, abs(ringR - 2.21));
            float fT = (ringR - 2.32) * 80.0;
            float fRing = exp(-(fT * fT)) * 0.65;

            float fineRinglets = 0.72 + 0.28 * sin(ringR * 95.0) * cos(ringR * 37.0);
            float bRingBoost = smoothstep(1.50, 1.54, ringR) * (1.0 - smoothstep(1.94, 1.97, ringR));
            float cRingAlpha = smoothstep(1.23, 1.30, ringR) * (1.0 - smoothstep(1.50, 1.54, ringR)) * 0.28;
            float aRingAlpha = smoothstep(2.01, 2.05, ringR) * (1.0 - smoothstep(2.24, 2.28, ringR)) * 0.74;
            float ringAlpha = max(cRingAlpha, max(bRingBoost * 0.94, max(aRingAlpha, fRing))) * cassini * encke;

            float3 cCol = float3(0.45, 0.42, 0.40);
            float3 bCol = float3(0.98, 0.93, 0.80);
            float3 aCol = float3(0.84, 0.79, 0.69);
            float3 ringCol = lerp(cCol, bCol, bRingBoost);
            ringCol = lerp(ringCol, aCol, smoothstep(1.98, 2.04, ringR));
            ringCol *= fineRinglets;

            // Saturn's curved shadow cast onto the back of its rings
            float3 localSun = float3(dot(sunDir, pRight), dot(sunDir, pUp), dot(sunDir, -pDir));
            float sunProj = dot(ringPt, localSun);
            float shadowDist = length(ringPt - localSun * sunProj);
            float planetShadow = (sunProj < 0.0) ? smoothstep(0.94, 1.03, shadowDist) : 1.0;

            float3 litRing = ringCol * (0.08 + 1.85 * planetShadow);

            // Proper depth sorting: z > sphereZ is IN FRONT of Saturn's globe, z < sphereZ is BEHIND semi-transparent limb
            if (hitSphere < 0.5) {
                outCol.rgb = litRing;
                outCol.a = ringAlpha;
            } else if (z >= sphereZ) {
                outCol.rgb = lerp(outCol.rgb, litRing, ringAlpha);
                outCol.a = max(outCol.a, ringAlpha);
            } else {
                float backA = ringAlpha * (1.0 - outCol.a);
                float totalA = outCol.a + backA;
                if (totalA > 1e-5) {
                    outCol.rgb = (outCol.rgb * outCol.a + litRing * backA) / totalA;
                    outCol.a = totalA;
                }
            }
        }

        // Saturn's 7 Major Moons (Mimas, Enceladus, Tethys, Dione, Rhea, Titan, Iapetus)
        drawMoonDot(x, y, -2.55,  0.42, 0.06, float3(0.82, 0.84, 0.86), outCol); // Mimas
        drawMoonDot(x, y,  2.85, -0.45, 0.07, float3(0.96, 0.98, 1.00), outCol); // Enceladus (icy bright!)
        drawMoonDot(x, y, -3.30,  0.54, 0.08, float3(0.88, 0.89, 0.90), outCol); // Tethys
        drawMoonDot(x, y,  3.80, -0.60, 0.08, float3(0.85, 0.84, 0.82), outCol); // Dione
        drawMoonDot(x, y, -4.45,  0.72, 0.09, float3(0.80, 0.80, 0.78), outCol); // Rhea
        drawMoonDot(x, y,  5.60, -0.88, 0.16, float3(0.95, 0.72, 0.36), outCol); // Titan (orange haze!)
        drawMoonDot(x, y, -6.50,  1.25, 0.09, float3(0.68, 0.64, 0.58), outCol); // Iapetus
    }

    return outCol;
}

public float3 rfeEvalUniverse(
    float3 rayDir,
    float4x4 worldToEquatorial,
    float3 sunDir,
    float3 moonDir,
    float4 planetDirs[8],
    float4 planetColors[8],
    float starVisibility,
    float time
) {
    // Compute quad derivatives before any non-uniform early return
    float3 eqDir = normalize(mul((float3x3)worldToEquatorial, rayDir));
    float pxSize = length(fwidth(eqDir));
    if (rayDir.y < -0.02) return float3(0.0);
    float horizonFade = smoothstep(-0.01, 0.08, rayDir.y);

    float3 col = float3(0.0);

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
            float3( 0.008,  0.008,  0.9999),
            float3(-0.187,  0.939, -0.288),
            float3( 0.025,  0.992,  0.129),
            float3( 0.193,  0.968, -0.144),
            float3( 0.115, -0.770,  0.627)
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

    // 2. All 8 Planets & Dwarf Planets + their Moons
    [unroll]
    for (int p = 0; p < 8; ++p) {
        float pLen2 = dot(planetDirs[p].xyz, planetDirs[p].xyz);
        if (pLen2 < 1e-8) continue;
        float3 pDir = planetDirs[p].xyz * rsqrt(pLen2);
        float ang = 2.0 * asin(clamp(0.5 * length(rayDir - pDir), 0.0, 1.0));
        float pxP = ang / max(pxSize, 1e-6);
        float halo = exp(-pxP * pxP * 0.6) * 1.4 * planetDirs[p].w;
        col += planetColors[p].rgb * halo * max(starVisibility, 0.15);

        float4 pSurf = renderProceduralPlanet(p, rayDir, pDir, sunDir, time);
        if (pSurf.a > 0.001) {
            col = lerp(col, pSurf.rgb, pSurf.a * max(starVisibility, 0.35));
        }
    }

    // 3. Cratered 3D Phased Earth's Moon (zenith-safe orthonormal basis + normalized mDir)
    float moonLen2 = dot(moonDir, moonDir);
    if (moonLen2 > 1e-8) {
        float3 mDir = moonDir * rsqrt(moonLen2);
        float moonCos = dot(rayDir, mDir);
        const float moonRadiusCos = 0.99982;
        if (moonCos > 0.995) {
            float moonHalo = exp(-(1.0 - moonCos) * 420.0) * 0.18;
            col += float3(0.35, 0.45, 0.68) * moonHalo * max(starVisibility, 0.25);

            if (moonCos > moonRadiusCos) {
                float sinA = sqrt(max(0.0, 1.0 - moonCos * moonCos));
                float sinR = sqrt(max(0.0, 1.0 - moonRadiusCos * moonRadiusCos));
                float z = sqrt(max(0.0, 1.0 - (sinA / sinR) * (sinA / sinR)));

                float3 mRef = (abs(mDir.y) < 0.95) ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
                float3 mRight = normalize(cross(mRef, mDir));
                float3 mUp = normalize(cross(mDir, mRight));
                float3 sphereN = normalize(
                    mRight * (dot(rayDir, mRight) / sinR) +
                    mUp    * (dot(rayDir, mUp) / sinR) -
                    mDir   * z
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
    }

    return col * horizonFade;
}

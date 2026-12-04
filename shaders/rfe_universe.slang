module rfe_universe;
import rfe_raymarch;

// ============================================================================
// RFE 0.3.5.2: Real 3D Procedural Universe (No PNGs)
// - Equatorially-locked J2000 Starfield & Milky Way
// - Ray-sphere & Ray-ring 3D Planets (Venus, Mars, Jupiter + 4 Moons, Saturn + Rings)
// - Phased 3D Moon with Lunar Maria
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
    if (t < 0.25) return float3(0.65, 0.80, 1.00);
    if (t < 0.65) return float3(0.95, 0.97, 1.00);
    if (t < 0.85) return float3(1.00, 0.90, 0.72);
    return float3(1.00, 0.68, 0.45);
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

    // Distance in SCREEN PIXELS (so stars stay crisp 1.5px points even at 250x Telescope zoom!)
    float3 diff = eqDir - starCenter;
    float angDist = length(diff);
    float pixDist = angDist / max(pxSize, 1e-6);
    if (pixDist > 6.5) return float3(0.0);

    // Guarantee star never touches cube-cell wall
    float3 cellLocal = abs(scaled - (cell + 0.5));
    float wallFade = smoothstep(0.48, 0.36, max(cellLocal.x, max(cellLocal.y, cellLocal.z)));

    float mag = pow(frac(rnd * 37.0), 2.2);
    float core = exp(-pixDist * pixDist * (0.85 - 0.35 * mag));
    float halo = exp(-pixDist * pixDist * 0.14) * 0.18 * mag;

    // Subtle 4-way optical diffraction spikes in screen pixels for brightest stars
    float3 upR = (abs(starCenter.y) < 0.95) ? float3(0, 1, 0) : float3(1, 0, 0);
    float3 tU = normalize(cross(upR, starCenter));
    float3 tV = normalize(cross(starCenter, tU));
    float pxX = dot(diff, tU) / max(pxSize, 1e-6);
    float pxY = dot(diff, tV) / max(pxSize, 1e-6);
    float spike = (exp(-abs(pxY) * 1.4) * exp(-abs(pxX) * 0.35) +
                   exp(-abs(pxX) * 1.4) * exp(-abs(pxY) * 0.35)) * 0.35 * mag;

    return starTempColor(frac(rnd * 91.0)) * (core + halo + spike) * wallFade * (0.45 + 1.8 * mag) * brightness;
}

// High-detail optical star with Airy disc, 4-way telescope diffraction spikes,
// and resolved photosphere / binary companions when zoomed in!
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

    // Optical diffraction spikes in screen pixels (crisp at every zoom level!)
    float spike = exp(-abs(pxY) * 1.2) * exp(-abs(pxX) * 0.08)
                + exp(-abs(pxX) * 1.2) * exp(-abs(pxY) * 0.08);
    // Crisp Airy core in screen pixels + soft glow
    float airy = exp(-pxR * pxR * 0.38) * 3.8 + exp(-pxR * pxR * 0.03) * 0.45;

    float3 col = baseCol * (airy + spike * 1.15);

    // Resolved supergiant photosphere (Betelgeuse idx=2) at high telescope zoom
    if (idx == 2 && r < 0.00055) {
        float z = sqrt(max(0.0, 1.0 - (r / 0.00055) * (r / 0.00055)));
        float3 localN = normalize(float3(dx / 0.00055, dy / 0.00055, z));
        float gran = univFbm3(localN * 5.0 + float3(time * 0.03, 0.0, 0.0));
        float3 photosphere = lerp(float3(0.85, 0.25, 0.08), float3(1.0, 0.78, 0.42), smoothstep(0.3, 0.75, gran));
        float limbDark = pow(z, 0.45);
        col = lerp(col, photosphere * limbDark * 3.8, smoothstep(0.00055, 0.00045, r));
    }

    // Resolved binary companions (Polaris B idx=0, Sirius B idx=1)
    if (idx == 0 || idx == 1) {
        float2 compOff = (idx == 0) ? float2(0.0014, 0.0009) : float2(-0.0012, 0.0008);
        float cPxR = length(float2(dx, dy) - compOff) / max(pxSize, 1e-6);
        float compGlow = exp(-cPxR * cPxR * 0.55) * 2.2;
        float3 compCol = (idx == 0) ? float3(0.90, 0.92, 1.0) : float3(0.65, 0.85, 1.0);
        col += compCol * compGlow;
    }

    return col;
}

// Ray-intersect a 3D procedural planet in angular sky space
// Planet center is at unit distance `pDir` with angular radius `angR`
float4 renderProceduralPlanet(int idx, float3 rayDir, float3 pDir, float3 sunDir, float time) {
    // Basis for planet local space
    float3 upRef = (abs(pDir.y) < 0.95) ? float3(0, 1, 0) : float3(1, 0, 0);
    float3 pRight = normalize(cross(upRef, pDir));
    float3 pUp = normalize(cross(pDir, pRight));

    // Tilt Saturn's ring axis ~26.7 deg
    float3 ringAxis = normalize(pUp * 0.89 + pRight * 0.45);
    float3 ringU = normalize(cross(ringAxis, pDir));
    float3 ringV = normalize(cross(ringAxis, ringU));

    // Angular radius (tiny point to naked eye, full 3D globe in Telescope!)
    const float angR = 0.0022;
    float cosAng = dot(rayDir, pDir);
    if (cosAng < 0.996) return float4(0.0);

    // Local 2D sky offset in planet-radius units
    float x = dot(rayDir, pRight) / angR;
    float y = dot(rayDir, pUp) / angR;
    float r2 = x * x + y * y;

    float4 outCol = float4(0.0);

    // Sphere hit (r2 <= 1.0)
    float hitSphere = 0.0;
    float sphereZ = 0.0;
    float3 sphereN = float3(0.0);
    float3 sphereCol = float3(0.0);

    if (r2 < 1.0) {
        hitSphere = 1.0;
        sphereZ = sqrt(max(0.0, 1.0 - r2));
        sphereN = normalize(pRight * x + pUp * y - pDir * sphereZ);
        float3 localN = float3(x, y, sphereZ);
        float ndotl = max(dot(sphereN, sunDir), 0.03);

        if (idx == 0) {
            // VENUS: Creamy-gold sulfuric acid cloud chevrons + thick atmosphere
            float swirl = univFbm3(localN * 3.5 + float3(time * 0.01, localN.y * 2.0, 0.0));
            float bands = 0.5 + 0.5 * sin(localN.y * 8.0 + swirl * 3.0);
            float3 alb = lerp(float3(0.86, 0.76, 0.55), float3(1.00, 0.95, 0.82), bands);
            float rim = pow(1.0 - sphereZ, 2.5);
            sphereCol = alb * ndotl * 2.1 + float3(1.0, 0.92, 0.72) * rim * 0.35;
        } else if (idx == 1) {
            // MARS: Rusty deserts, dark basalt maria, white polar ice caps
            float terrain = univFbm3(localN * 4.2 + float3(1.7, 0.3, 2.9));
            float3 rust = lerp(float3(0.68, 0.28, 0.14), float3(0.88, 0.46, 0.24), smoothstep(0.35, 0.70, terrain));
            float3 darkBasalt = float3(0.28, 0.16, 0.12);
            float3 alb = lerp(darkBasalt, rust, smoothstep(0.28, 0.52, terrain));
            float polarCap = smoothstep(0.82, 0.90, abs(localN.y) + (terrain - 0.5) * 0.08);
            alb = lerp(alb, float3(0.95, 0.96, 0.98), polarCap);
            float rim = pow(1.0 - sphereZ, 3.0);
            sphereCol = alb * ndotl * 1.9 + float3(0.95, 0.55, 0.32) * rim * 0.25;
        } else if (idx == 2) {
            // JUPITER: Turbulent cloud belts, zones, and Great Red Spot
            float turb = univFbm3(localN * float3(3.0, 9.0, 3.0) + float3(time * 0.008, 0.0, 0.0));
            float belt = sin(localN.y * 16.0 + turb * 2.4);
            float3 zoneCol = float3(0.96, 0.91, 0.82);
            float3 beltCol = float3(0.72, 0.48, 0.32);
            float3 alb = lerp(beltCol, zoneCol, smoothstep(-0.4, 0.5, belt));
            // Great Red Spot
            float2 grsOff = float2(localN.x - 0.28, (localN.y + 0.32) * 1.8);
            float grs = exp(-dot(grsOff, grsOff) * 26.0);
            alb = lerp(alb, float3(0.85, 0.30, 0.18), grs * 0.85);
            sphereCol = alb * ndotl * 2.0;
        } else {
            // SATURN: Smooth pale-gold banded gas giant
            float turb = univFbm3(localN * float3(2.5, 10.0, 2.5));
            float bands = 0.5 + 0.5 * sin(localN.y * 14.0 + turb * 1.2);
            float3 alb = lerp(float3(0.82, 0.72, 0.52), float3(0.96, 0.90, 0.72), bands);
            sphereCol = alb * ndotl * 1.9;
        }
        float edgeAA = smoothstep(1.0, 0.94, sqrt(r2));
        outCol = float4(sphereCol, edgeAA);
    }

    // JUPITER: 4 Galilean Moons (Io, Europa, Ganymede, Callisto)
    if (idx == 2) {
        const float moonOffsets[4] = {-4.2, -2.1, 2.6, 5.1};
        const float3 moonCols[4] = {
            float3(0.98, 0.85, 0.40), // Io (sulfur yellow)
            float3(0.92, 0.94, 0.98), // Europa (icy white)
            float3(0.75, 0.72, 0.68), // Ganymede
            float3(0.58, 0.55, 0.52)  // Callisto
        };
        [unroll]
        for (int m = 0; m < 4; ++m) {
            float mx = x - moonOffsets[m];
            float my = y - moonOffsets[m] * 0.14;
            float mr2 = mx * mx + my * my;
            if (mr2 < 0.018) {
                float mEdge = smoothstep(0.018, 0.008, mr2);
                outCol.rgb = lerp(outCol.rgb, moonCols[m] * 1.8, mEdge);
                outCol.a = max(outCol.a, mEdge);
            }
        }
    }

    // SATURN: Ray-plane intersected 3D Ring System with Cassini Division
    if (idx == 3) {
        float denom = dot(rayDir, ringAxis);
        if (abs(denom) > 0.001) {
            // Plane passes through pDir at distance 1.0 along pDir
            // Offset from planet center in planet-radius units:
            float3 rayRel = (rayDir - pDir * dot(rayDir, pDir)) / angR;
            // Approximate intersection in local 3D frame (cam at -pDir * (1/angR))
            float tRing = -dot(pRight * x + pUp * y, ringAxis) / denom;
            float3 hitLocal = (pRight * x + pUp * y) + rayDir * (tRing / 1.0);
            // Better: project ray onto ring plane in normalized planet-radius coords
            float3 camToCenter = pDir;
            float3 ro = -pDir;
            // Ray in local units: p(s) = float3(x, y, -2.0) + normalize(pDir) * s -> simpler exact solve:
            // Since rayDir is nearly parallel to pDir, z-depth along pDir at ring hit is:
            float rZ = -(x * dot(pRight, ringAxis) + y * dot(pUp, ringAxis)) / max(abs(dot(pDir, ringAxis)), 0.05) * sign(dot(pDir, ringAxis));
            float3 ringPt = pRight * x + pUp * y + pDir * rZ;
            float ringR = length(ringPt);

            if (ringR > 1.32 && ringR < 2.38) {
                // Cassini Division gap around ringR = 1.92
                float cassini = smoothstep(0.03, 0.07, abs(ringR - 1.92));
                float ringlets = 0.65 + 0.35 * sin(ringR * 48.0);
                float3 ringCol = lerp(float3(0.68, 0.62, 0.50), float3(0.95, 0.90, 0.78), ringlets);
                // Planet shadow on ring
                float inShadow = (dot(ringPt, sunDir) < 0.0 && length(cross(ringPt, sunDir)) < 0.95) ? 0.15 : 1.0;
                float ringAlpha = cassini * smoothstep(1.32, 1.38, ringR) * smoothstep(2.38, 2.30, ringR) * 0.88;

                // Depth sort: rZ < 0 is in front of planet center (-pDir faces camera)
                if (hitSphere < 0.5 || rZ < -sphereZ) {
                    outCol.rgb = lerp(outCol.rgb, ringCol * inShadow * 1.75, ringAlpha);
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

    // 1. Stars + Milky Way Galactic Plane
    if (starVisibility > 0.005) {
        const float3 galacticNorth = float3(-0.8676, -0.1981, 0.4560);
        float galLat = dot(eqDir, galacticNorth);
        float galBand = exp(-galLat * galLat * 18.0);

        float mwCloud = univFbm3(eqDir * 4.5);
        float mwDust = univFbm3(eqDir * 11.0 + float3(5.2, 1.3, 8.7));
        float3 mwColor = lerp(float3(0.08, 0.12, 0.24), float3(0.28, 0.24, 0.34), mwCloud);
        mwColor *= smoothstep(0.25, 0.78, mwCloud) * (1.0 - smoothstep(0.42, 0.72, mwDust) * 0.75);
        col += mwColor * galBand * 0.55;

        col += evalStarLayer(eqDir, pxSize, 90.0,  0.962, 1.25);
        col += evalStarLayer(eqDir, pxSize, 155.0, 0.950, 0.65);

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

    // 2. Real 3D Procedural Planets (zoomable with Telescope!)
    [unroll]
    for (int p = 0; p < 4; ++p) {
        float3 pDir = normalize(planetDirs[p].xyz);
        float ang = acos(clamp(dot(rayDir, pDir), -1.0, 1.0));
        // Subtle naked-eye star-like halo
        float halo = exp(-ang * ang * 180000.0) * 2.4 * planetDirs[p].w;
        col += planetColors[p].rgb * halo * max(starVisibility, 0.20);

        float4 pSurf = renderProceduralPlanet(p, rayDir, pDir, sunDir, time);
        if (pSurf.a > 0.001) {
            col = lerp(col, pSurf.rgb, pSurf.a * max(starVisibility, 0.35));
        }
    }

    // 3. Real 3D Phased Moon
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
            float3 lunarAlbedo = lerp(float3(0.45, 0.46, 0.48), float3(0.92, 0.93, 0.95), smoothstep(0.36, 0.64, maria));
            float phaseLit = max(dot(sphereN, sunDir), 0.04);
            float limb = smoothstep(moonRadiusCos, moonRadiusCos + 0.00003, moonCos);
            col = lerp(col, lunarAlbedo * phaseLit * 2.4, limb);
        }
    }

    return col * horizonFade;
}

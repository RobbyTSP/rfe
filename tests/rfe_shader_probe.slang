// RFE Beta 0.9.6: Automated GPU Shader Regression Probe covering ALL 8 Engine Slang Modules
//   Tests Bruneton Atmosphere, Volumetric Clouds v2, J2000 Universe, Weather/Lightning,
//   Sky IBL/Fresnel, DEM Cone-Trace Raymarch/Volumetric Sun, Snow FBM/SDF & FXAA 3.11 + CAS.
import rfe_raymarch;
import rfe_clouds;
import rfe_universe;
import rfe_weather;
import rfe_snow;
import rfe_atmosphere;
import rfe_ibl;
import rfe_aa;

struct VSOut {
    float4 clipPos : SV_Position;
    float2 uv      : TEXCOORD0;
};

struct ProbePC {
    uint  mode;        // 0..7 engine shader test scenarios
    float time;        // animation timestamp
    float paramA;      // scenario sweep parameter (altitude / sunY / overcast / roughness)
    float paramB;      // scenario secondary parameter (weatherMode / flash / sharpness)
    float2 invRes;     // 1.0 / targetExtent
    float2 pad;
};

[[vk::push_constant]]
ProbePC pc;

[[vk::binding(0, 0)]]
Sampler2D uDemTex;

[[vk::binding(1, 0)]]
Sampler2D uHdrTestTex;

[shader("vertex")]
VSOut vertMain(uint vid : SV_VertexID) {
    float2 pos[6] = {
        float2(-1.0, -1.0), float2( 1.0, -1.0), float2( 1.0,  1.0),
        float2(-1.0, -1.0), float2( 1.0,  1.0), float2(-1.0,  1.0)
    };
    VSOut o;
    o.clipPos = float4(pos[vid], 0.0, 1.0);
    o.uv = pos[vid] * 0.5 + 0.5;
    return o;
}

float3 uvToHemisphereDir(float2 uv) {
    float az = (uv.x - 0.5) * 6.2831853;
    // Sweep from slightly below horizon (-0.12) all the way to exact zenith (+1.0)
    float el = lerp(-0.12, 1.56, uv.y);
    return normalize(float3(cos(el) * cos(az), sin(el), cos(el) * sin(az)));
}

[shader("fragment")]
float4 fragMain(VSOut input) : SV_Target {
    float2 uv = input.uv;
    float3 rd = uvToHemisphereDir(uv);
    float3 sunDir = normalize(float3(0.55, pc.paramA, -0.62));
    float3 moonDir = normalize(float3(-0.48, 0.36, 0.72));
    float3 boltDir = normalize(float3(0.18, 0.22, -0.95));
    float3 skyZenith = float3(0.10, 0.24, 0.56);
    float3 skyHorizon = float3(0.58, 0.70, 0.86);
    float3 sunCol = float3(1.15, 0.96, 0.78);
    float3 camPos = float3(0.0, 5400.0 + pc.paramA * 3400.0, 0.0);

    float3 outRgb = float3(0.0);

    if (pc.mode == 0u) {
        // 0: Bruneton Multi-Scattering Atmosphere + Alpenglow + Stratosphere + Lightning
        outRgb = rfeEvalBrunetonSky(
            rd, sunDir, 5400.0 + pc.paramB * 3450.0, 0.25,
            float3(0.14, 0.17, 0.24), float3(0.35, 0.39, 0.48),
            0.45, boltDir
        );
    } else if (pc.mode == 1u) {
        // 1: Volumetric Clouds v2 (32-step) + Volumetric Cloud Shadow
        float4 c = rfeRaymarchCloudsV2(
            camPos, rd, 32000.0, sunDir, sunCol,
            skyZenith, skyHorizon, pc.time, pc.paramB, uv * 512.0
        );
        float sh = rfeSampleCloudShadow(camPos + rd * 800.0, sunDir, pc.time, pc.paramB);
        outRgb = c.rgb + float3(sh * 0.25, c.a * 0.25, 0.08);
    } else if (pc.mode == 2u) {
        // 2: J2000 Procedural Universe (Milky Way, Starfield, 8 Planets, Lunar Phase)
        float4x4 idMat = float4x4(
            1, 0, 0, 0,
            0, 1, 0, 0,
            0, 0, 1, 0,
            0, 0, 0, 1
        );
        float4 pDirs[8];
        float4 pCols[8];
        [unroll]
        for (int i = 0; i < 8; ++i) {
            float a = float(i) * 0.72 + 0.2;
            pDirs[i] = float4(normalize(float3(cos(a), 0.25 + 0.06 * float(i), sin(a))), 0.008);
            pCols[i] = float4(0.85, 0.80, 0.72, 1.2);
        }
        outRgb = rfeEvalUniverse(rd, idMat, sunDir, moonDir, pDirs, pCols, 1.0, pc.time);
    } else if (pc.mode == 3u) {
        // 3: Volumetric Weather Curtains + Forked 3D Lightning Bolt
        float4 w = rfeRaymarchWeather(
            camPos, rd, 180.0, 0.35, 0.85, 28.0, 0.0025,
            sunCol, skyHorizon, pc.paramB, pc.time
        );
        float3 bolt = rfeEvalLightningBolt(rd, boltDir, pc.paramB, 17.3);
        outRgb = w.rgb + bolt + float3(0.05, 0.06, 0.08);
    } else if (pc.mode == 4u) {
        // 4: Dynamic Sky IBL + Schlick Fresnel across roughness 0..1 & grazing angles
        float rough = clamp(uv.x, 0.02, 1.0);
        float3 ibl = rfeSampleSkyIBL(rd, sunDir, sunCol, skyZenith, skyHorizon, 0.30, 0.25, boltDir, rough);
        float3 fres = rfeFresnelSchlick(clamp(uv.y, 0.0, 1.0), float3(0.04, 0.04, 0.04));
        outRgb = ibl * (0.35 + fres);
    } else if (pc.mode == 5u) {
        // 5: DEM Cone-Trace Terrain Shadow + Sky AO + Volumetric Sun Shafts
        float3 wp = float3((uv.x - 0.5) * 14000.0, 5200.0, (uv.y - 0.5) * 14000.0);
        float sh = rfeConeTraceShadow(uDemTex, wp, sunDir, float2(0.5, 0.5), 34560.0, 3400.0, 5400.0, 1.0);
        float ao = rfeConeTraceSkyAO(uDemTex, wp, float3(0.0, 1.0, 0.0), float2(0.5, 0.5), 34560.0, 3400.0, 5400.0);
        float3 vol = rfeRaymarchVolumetricSun(
            uDemTex, camPos, rd, 12000.0, sunDir, sunCol,
            float2(0.5, 0.5), 34560.0, 3400.0, 5400.0, uv * 512.0
        );
        outRgb = float3(sh, ao, 0.35) * 0.5 + vol;
    } else if (pc.mode == 6u) {
        // 6: Procedural Snow FBM + Boot-Sole & Slide-Trench SDF
        float fbm = rfeFbm4(uv * 24.0 + float2(pc.time * 0.1, 0.0));
        float boot = abs(rfeBootSoleSdf((uv.x - 0.5) * 1.2, (uv.y - 0.5) * 1.2));
        float trench = abs(rfeSlideTrenchSdf((uv.x - 0.5) * 2.0, (uv.y - 0.5) * 2.0));
        outRgb = float3(fbm, clamp(boot, 0.0, 2.0) * 0.5, clamp(trench, 0.0, 2.0) * 0.5);
    } else {
        // 7: FXAA 3.11 Luma Edge Anti-Aliasing + Contrast Adaptive Sharpening (CAS)
        outRgb = rfeApplyFxaaAndCas(uHdrTestTex, uv, pc.invRes, pc.paramB);
    }

    return float4(outRgb, 1.0);
}

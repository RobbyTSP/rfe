// RFE Beta 0.6.8: Reusable Anti-Aliasing & Contrast Adaptive Sharpening Module (FXAA 3.11 + FidelityFX-style CAS)
module rfe_aa;

// Perceptual luma on Reinhard-compressed HDR (prevents super-bright sun/lantern peaks from biasing edge detection)
public float rfeCalcHdrLuma(float3 c) {
    float3 sc = max(c, float3(0.0));
    float3 t = sc / (1.0 + sc);
    return dot(t, float3(0.299, 0.587, 0.114));
}

// Combined single-pass FXAA 3.11 Luma Edge Anti-Aliasing + Contrast Adaptive Sharpening (CAS)
// Eliminates jagged thin silhouettes (tent poles, guy-lines, ridges) while preserving crisp 4K snow/rock/ice micro-detail.
public float3 rfeApplyFxaaAndCas(Sampler2D hdrTex, float2 uv, float2 invScreenSize, float sharpness) {
    float2 px = invScreenSize;
    float3 hdrC = max(hdrTex.SampleLevel(uv, 0.0).rgb, 0.0);
    float3 hdrN = max(hdrTex.SampleLevel(uv + float2(0.0, -px.y), 0.0).rgb, 0.0);
    float3 hdrS = max(hdrTex.SampleLevel(uv + float2(0.0,  px.y), 0.0).rgb, 0.0);
    float3 hdrW = max(hdrTex.SampleLevel(uv + float2(-px.x, 0.0), 0.0).rgb, 0.0);
    float3 hdrE = max(hdrTex.SampleLevel(uv + float2( px.x, 0.0), 0.0).rgb, 0.0);

    float lC = rfeCalcHdrLuma(hdrC);
    float lN = rfeCalcHdrLuma(hdrN);
    float lS = rfeCalcHdrLuma(hdrS);
    float lW = rfeCalcHdrLuma(hdrW);
    float lE = rfeCalcHdrLuma(hdrE);

    float lMin = min(lC, min(min(lN, lS), min(lW, lE)));
    float lMax = max(lC, max(max(lN, lS), max(lW, lE)));
    float lRange = lMax - lMin;

    if (lRange > max(0.035, lMax * 0.11)) {
        // FXAA 3.11 directional edge span blend
        float3 hdrNW = max(hdrTex.SampleLevel(uv + float2(-px.x, -px.y), 0.0).rgb, 0.0);
        float3 hdrNE = max(hdrTex.SampleLevel(uv + float2( px.x, -px.y), 0.0).rgb, 0.0);
        float3 hdrSW = max(hdrTex.SampleLevel(uv + float2(-px.x,  px.y), 0.0).rgb, 0.0);
        float3 hdrSE = max(hdrTex.SampleLevel(uv + float2( px.x,  px.y), 0.0).rgb, 0.0);
        float lNW = rfeCalcHdrLuma(hdrNW), lNE = rfeCalcHdrLuma(hdrNE);
        float lSW = rfeCalcHdrLuma(hdrSW), lSE = rfeCalcHdrLuma(hdrSE);
        lMin = min(lMin, min(min(lNW, lNE), min(lSW, lSE)));
        lMax = max(lMax, max(max(lNW, lNE), max(lSW, lSE)));

        float2 dir;
        dir.x = -((lNW + lNE) - (lSW + lSE));
        dir.y =  ((lNW + lSW) - (lNE + lSE));
        float dirReduce = max((lNW + lNE + lSW + lSE) * 0.03125, 0.0078125);
        float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
        dir = clamp(dir * rcpDirMin, float2(-3.5, -3.5), float2(3.5, 3.5)) * px;

        float3 rgbA = 0.5 * (
            max(hdrTex.SampleLevel(uv + dir * (1.0 / 3.0 - 0.5), 0.0).rgb, 0.0) +
            max(hdrTex.SampleLevel(uv + dir * (2.0 / 3.0 - 0.5), 0.0).rgb, 0.0)
        );
        float3 rgbB = rgbA * 0.5 + 0.25 * (
            max(hdrTex.SampleLevel(uv + dir * -0.5, 0.0).rgb, 0.0) +
            max(hdrTex.SampleLevel(uv + dir *  0.5, 0.0).rgb, 0.0)
        );
        float lB = rfeCalcHdrLuma(rgbB);
        return (lB < lMin || lB > lMax) ? rgbA : rgbB;
    }

    sharpness = clamp(sharpness, 0.0, 1.0);
    if (sharpness > 0.01 && lMax < 0.85) {
        // Contrast Adaptive Sharpening (CAS) on textured 4K snow/rock/ice surfaces
        float amp = clamp(min(lMin, max(1.0 - lMax, 0.0)) / max(lMax, 1e-4), 0.0, 1.0);
        float wCas = sqrt(amp) * (-0.165 * sharpness);
        float3 sum4 = hdrN + hdrS + hdrW + hdrE;
        return max((hdrC + sum4 * wCas) / max(1.0 + 4.0 * wCas, 0.25), float3(0.0));
    }

    return hdrC;
}

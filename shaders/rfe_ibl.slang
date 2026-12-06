module rfe_ibl;

// ============================================================================
// RFE 0.6.4: Dynamic Analytical Sky Cubemap / IBL & Fresnel Environment Reflections
// - Adapts in real time to solar elevation, alpenglow, overcast fronts & lightning flash
// - Roughness-controlled glossy reflections for glacier ice, wet rock, nylon & metal
// ============================================================================

public float3 rfeFresnelSchlick(float cosTheta, float3 F0) {
    float f = pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
    return F0 + (1.0 - F0) * f;
}

public float3 rfeSampleSkyIBL(
    float3 dir,
    float3 sunDir,
    float3 sunCol,
    float3 skyZenith,
    float3 skyHorizon,
    float overcast,
    float lightningFlash,
    float3 boltDir,
    float roughness
) {
    float3 d = normalize(dir);
    float up = clamp(d.y, -1.0, 1.0);

    // Upper hemisphere: smooth sky dome gradient blurred by roughness
    float horizPow = lerp(3.4, 1.2, roughness);
    float hMask = pow(1.0 - clamp(abs(up), 0.0, 1.0), horizPow);
    float3 skyEnv = lerp(skyZenith, skyHorizon, clamp(hMask + roughness * 0.25, 0.0, 1.0));

    // Solar reflection / alpenglow lobe on the sky dome
    float sunAlign = max(dot(d, normalize(sunDir)), 0.0);
    float lobeExp = lerp(96.0, 5.0, roughness * roughness);
    float sunLobe = pow(sunAlign, lobeExp) * lerp(1.65, 0.28, roughness) * (1.0 - overcast * 0.80);
    skyEnv += sunCol * sunLobe * clamp(sunDir.y * 4.0 + 0.35, 0.0, 1.0);

    // Lower hemisphere: snow-covered Himalayan valley ground bounce
    float3 groundBounce = lerp(skyHorizon * 0.42, float3(0.28, 0.34, 0.44) * max(sunDir.y + 0.15, 0.08), 0.5);
    float3 env = lerp(groundBounce, skyEnv, smoothstep(-0.18 - roughness * 0.2, 0.12 + roughness * 0.2, up));

    // Electric-blue lightning sky dome flash reflected across ice, wet rock & metallic surfaces
    if (lightningFlash > 0.005) {
        float boltAlign = max(dot(d, normalize(boltDir)), 0.0);
        float boltLobe = pow(boltAlign, lerp(24.0, 3.0, roughness));
        env += float3(0.55, 0.78, 1.55) * lightningFlash * (0.45 + 1.85 * boltLobe);
    }

    return max(env, float3(0.0, 0.0, 0.0));
}

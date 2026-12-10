#include "rfe/AudioEngine.hpp"
#include "rfe/Logger.hpp"

#include <AL/al.h>
#include <AL/alc.h>
#include <AL/alext.h>
#include <AL/efx.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace rfe {
namespace {

// OpenAL EFX function pointers (loaded dynamically from OpenAL Soft)
LPALGENEFFECTS pAlGenEffects = nullptr;
LPALDELETEEFFECTS pAlDeleteEffects = nullptr;
LPALEFFECTI pAlEffecti = nullptr;
LPALEFFECTF pAlEffectf = nullptr;
LPALGENAUXILIARYEFFECTSLOTS pAlGenAuxSlots = nullptr;
LPALDELETEAUXILIARYEFFECTSLOTS pAlDeleteAuxSlots = nullptr;
LPALAUXILIARYEFFECTSLOTI pAlAuxSloti = nullptr;
LPALAUXILIARYEFFECTSLOTF pAlAuxSlotf = nullptr;
LPALGENFILTERS pAlGenFilters = nullptr;
LPALDELETEFILTERS pAlDeleteFilters = nullptr;
LPALFILTERI pAlFilteri = nullptr;
LPALFILTERF pAlFilterf = nullptr;

bool loadEfxFunctions() {
    pAlGenEffects     = reinterpret_cast<LPALGENEFFECTS>(alGetProcAddress("alGenEffects"));
    pAlDeleteEffects  = reinterpret_cast<LPALDELETEEFFECTS>(alGetProcAddress("alDeleteEffects"));
    pAlEffecti        = reinterpret_cast<LPALEFFECTI>(alGetProcAddress("alEffecti"));
    pAlEffectf        = reinterpret_cast<LPALEFFECTF>(alGetProcAddress("alEffectf"));
    pAlGenAuxSlots    = reinterpret_cast<LPALGENAUXILIARYEFFECTSLOTS>(alGetProcAddress("alGenAuxiliaryEffectSlots"));
    pAlDeleteAuxSlots = reinterpret_cast<LPALDELETEAUXILIARYEFFECTSLOTS>(alGetProcAddress("alDeleteAuxiliaryEffectSlots"));
    pAlAuxSloti       = reinterpret_cast<LPALAUXILIARYEFFECTSLOTI>(alGetProcAddress("alAuxiliaryEffectSloti"));
    pAlAuxSlotf       = reinterpret_cast<LPALAUXILIARYEFFECTSLOTF>(alGetProcAddress("alAuxiliaryEffectSlotf"));
    pAlGenFilters     = reinterpret_cast<LPALGENFILTERS>(alGetProcAddress("alGenFilters"));
    pAlDeleteFilters  = reinterpret_cast<LPALDELETEFILTERS>(alGetProcAddress("alDeleteFilters"));
    pAlFilteri        = reinterpret_cast<LPALFILTERI>(alGetProcAddress("alFilteri"));
    pAlFilterf        = reinterpret_cast<LPALFILTERF>(alGetProcAddress("alFilterf"));
    return pAlGenEffects && pAlDeleteEffects && pAlEffecti && pAlEffectf
        && pAlGenAuxSlots && pAlDeleteAuxSlots && pAlAuxSloti && pAlAuxSlotf
        && pAlGenFilters && pAlDeleteFilters && pAlFilteri && pAlFilterf;
}

constexpr int kSampleRate = 44100;
constexpr float kTwoPi = 6.28318530718f;

inline int16_t floatToPcm16(float x) {
    float c = std::clamp(x, -1.0f, 1.0f);
    return static_cast<int16_t>(c * 32767.0f);
}

inline float xorshiftNoise(uint32_t& state) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return (static_cast<float>(state & 0xFFFFu) / 32767.5f) - 1.0f;
}

// Smooth crossfade loop boundary so looping buffers never click
void crossfadeLoop(std::vector<float>& buf, int fadeSamples) {
    int n = static_cast<int>(buf.size());
    if (fadeSamples <= 0 || fadeSamples * 2 >= n) return;
    for (int i = 0; i < fadeSamples; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(fadeSamples);
        buf[i] = buf[i] * t + buf[n - fadeSamples + i] * (1.0f - t);
    }
    buf.resize(static_cast<size_t>(n - fadeSamples));
}

std::vector<int16_t> toPcm16(const std::vector<float>& fbuf) {
    std::vector<int16_t> out(fbuf.size());
    for (size_t i = 0; i < fbuf.size(); ++i) out[i] = floatToPcm16(fbuf[i]);
    return out;
}

std::vector<int16_t> synthWindLow(uint32_t seed) {
    constexpr int kFade = 8820;
    const int n = kSampleRate * 8 + kFade;
    std::vector<float> buf(n, 0.0f);
    float lp1 = 0.0f, lp2 = 0.0f, lp3 = 0.0f;
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float nz = xorshiftNoise(seed);
        // Slow organic mountain air swell (no fast rhythmic pulsing)
        float swell = 0.78f + 0.16f * std::sin(kTwoPi * t / 8.0f) + 0.08f * std::sin(kTwoPi * 3.0f * t / 8.0f + 1.3f);
        lp1 += 0.024f * (nz - lp1);
        lp2 += 0.009f * (lp1 - lp2);
        lp3 += 0.004f * (lp2 - lp3);
        buf[i] = (lp2 * 0.85f + lp3 * 1.35f) * swell * 0.80f;
    }
    crossfadeLoop(buf, kFade);
    return toPcm16(buf);
}

std::vector<int16_t> synthWindHowl(uint32_t seed) {
    constexpr int kFade = 4410;
    const int n = kSampleRate * 6 + kFade;
    std::vector<float> buf(n, 0.0f);
    float bp1 = 0.0f, bp2 = 0.0f;
    float bp3 = 0.0f, bp4 = 0.0f;
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float nz = xorshiftNoise(seed);
        float mod = 0.5f + 0.5f * std::sin(kTwoPi * t / 6.0f + 0.7f);
        float f1 = 0.055f + 0.032f * mod;
        bp1 += f1 * (nz * 0.35f - bp2 - 0.14f * bp1);
        bp2 += f1 * bp1;
        float f2 = 0.11f + 0.04f * std::sin(kTwoPi * 2.0f * t / 6.0f);
        bp3 += f2 * (nz * 0.22f - bp4 - 0.16f * bp3);
        bp4 += f2 * bp3;
        buf[i] = (bp1 * 0.85f + bp3 * 0.45f) * (0.65f + 0.35f * mod);
    }
    crossfadeLoop(buf, kFade);
    return toPcm16(buf);
}

std::vector<int16_t> synthRain(uint32_t seed) {
    constexpr int kFade = 3000;
    const int n = kSampleRate * 4 + kFade;
    std::vector<float> buf(n, 0.0f);
    float lp = 0.0f;
    for (int i = 0; i < n; ++i) {
        float nz = xorshiftNoise(seed);
        lp += 0.28f * (nz - lp);
        float hp = nz - lp;
        float drop = ((seed & 0x1FFu) == 0u) ? 0.55f : 0.0f;
        buf[i] = (hp * 0.38f + lp * 0.12f + drop) * 0.85f;
    }
    crossfadeLoop(buf, kFade);
    return toPcm16(buf);
}

std::vector<int16_t> synthTentFlap(uint32_t seed) {
    constexpr int kFade = 6615;
    const int n = kSampleRate * 6 + kFade;
    std::vector<float> buf(n, 0.0f);
    float lp = 0.0f, lpEnv = 0.0f;
    for (int i = 0; i < n; ++i) {
        float nz = xorshiftNoise(seed);
        float envNz = xorshiftNoise(seed);
        // Organic aperiodic wind-driven nylon rustle (eliminates rhythmic 3Hz/5Hz "train" chugging!)
        lpEnv += 0.00035f * (std::abs(envNz) - lpEnv);
        float gustEnv = std::clamp(lpEnv * 2.4f, 0.10f, 1.0f);
        lp += 0.045f * (nz - lp);
        float softRustle = lp * gustEnv * 0.55f;
        buf[i] = softRustle;
    }
    crossfadeLoop(buf, kFade);
    return toPcm16(buf);
}

std::vector<int16_t> synthHeartbeat() {
    const int n = static_cast<int>(kSampleRate * 1.0f);
    std::vector<float> buf(n, 0.0f);
    for (int i = 0; i < n; ++i) {
        float p = static_cast<float>(i) / static_cast<float>(n);
        float d1 = (p - 0.12f) * 26.0f;
        float d2 = (p - 0.28f) * 30.0f;
        float lub = std::exp(-(d1 * d1));
        float dub = std::exp(-(d2 * d2)) * 0.72f;
        buf[i] = std::sin(p * kTwoPi * 52.0f) * (lub + dub) * 0.85f;
    }
    return toPcm16(buf);
}

std::vector<int16_t> synthFootstepSnow(uint32_t seed) {
    const int n = static_cast<int>(kSampleRate * 0.34f);
    std::vector<float> buf(n, 0.0f);
    float lp = 0.0f;
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(n);
        float nz = xorshiftNoise(seed);
        // Crisp snow-crystal compression crunch + muffled heel thump
        float attack = std::min(1.0f, t / 0.08f);
        float decay = std::exp(-t * 6.5f);
        float crunch = (0.65f + 0.35f * std::sin(t * 55.0f));
        lp += 0.18f * (nz - lp);
        float thump = std::sin(t * kTwoPi * 22.0f) * std::exp(-t * 14.0f) * 0.35f;
        buf[i] = (nz * 0.42f + lp * 0.65f) * attack * decay * crunch + thump;
    }
    return toPcm16(buf);
}

// Crampon metal bite + sharp brittle glacier ice crackle
std::vector<int16_t> synthFootstepIce(uint32_t seed) {
    const int n = static_cast<int>(kSampleRate * 0.28f);
    std::vector<float> buf(n, 0.0f);
    float lp = 0.0f;
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float nz = xorshiftNoise(seed);
        lp += 0.35f * (nz - lp);
        float hp = nz - lp;
        float bite = std::exp(-t * 22.0f) * (hp * 0.85f + std::sin(kTwoPi * 2450.0f * t) * 0.22f);
        float crackle = ((seed & 0x7Fu) == 0u) ? (nz * std::exp(-t * 9.0f) * 0.65f) : 0.0f;
        buf[i] = std::clamp(bite + crackle, -0.95f, 0.95f);
    }
    return toPcm16(buf);
}

// Exposed Himalayan granite grit scrape + firm heel tap
std::vector<int16_t> synthFootstepRock(uint32_t seed) {
    const int n = static_cast<int>(kSampleRate * 0.24f);
    std::vector<float> buf(n, 0.0f);
    float lp = 0.0f;
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float nz = xorshiftNoise(seed);
        lp += 0.14f * (nz - lp);
        float tap = std::sin(kTwoPi * 165.0f * t) * std::exp(-t * 32.0f) * 0.45f;
        float grit = (nz - lp) * std::exp(-t * 16.0f) * 0.55f;
        buf[i] = std::clamp(tap + grit, -0.95f, 0.95f);
    }
    return toPcm16(buf);
}

// Organic high-altitude inhale/exhale breathing loop (2.4s cycle)
std::vector<int16_t> synthBreath(uint32_t seed) {
    constexpr int kFade = 2205;
    const int n = static_cast<int>(kSampleRate * 2.4f) + kFade;
    std::vector<float> buf(n, 0.0f);
    float bp1 = 0.0f, bp2 = 0.0f;
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float phase = std::fmod(t, 2.4f) / 2.4f;
        float nz = xorshiftNoise(seed);
        // Smooth inhale (0.05..0.42) + slightly deeper exhale (0.50..0.92)
        float inhale = (phase > 0.05f && phase < 0.42f)
            ? std::sin((phase - 0.05f) / 0.37f * 3.14159265f) : 0.0f;
        float exhale = (phase > 0.50f && phase < 0.92f)
            ? std::sin((phase - 0.50f) / 0.42f * 3.14159265f) * 1.15f : 0.0f;
        float fCenter = (inhale > 0.0f) ? 0.11f : 0.075f;
        bp1 += fCenter * (nz * 0.45f - bp2 - 0.25f * bp1);
        bp2 += fCenter * bp1;
        buf[i] = bp1 * (inhale + exhale) * 0.65f;
    }
    crossfadeLoop(buf, kFade);
    return toPcm16(buf);
}

// Pressurized oxygen regulator hiss + deep relief inhale ([E])
std::vector<int16_t> synthO2Mask(uint32_t seed) {
    const int n = static_cast<int>(kSampleRate * 1.1f);
    std::vector<float> buf(n, 0.0f);
    float lp = 0.0f;
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float nz = xorshiftNoise(seed);
        lp += 0.38f * (nz - lp);
        float hiss = (nz - lp) * std::min(1.0f, t / 0.06f) * std::exp(-std::max(0.0f, t - 0.35f) * 3.8f);
        float valveClick = std::sin(kTwoPi * 1100.0f * t) * std::exp(-t * 55.0f) * 0.35f;
        buf[i] = std::clamp(hiss * 0.55f + valveClick, -0.95f, 0.95f);
    }
    return toPcm16(buf);
}

// Warm thermos cap click + hot tea pour/gulp ([Q])
std::vector<int16_t> synthThermos(uint32_t seed) {
    const int n = static_cast<int>(kSampleRate * 0.95f);
    std::vector<float> buf(n, 0.0f);
    float lp = 0.0f;
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float nz = xorshiftNoise(seed);
        lp += 0.09f * (nz - lp);
        float cap = std::sin(kTwoPi * 920.0f * t) * std::exp(-t * 42.0f) * 0.28f;
        float pourEnv = (t > 0.12f) ? std::min(1.0f, (t - 0.12f) / 0.08f) * std::exp(-std::max(0.0f, t - 0.45f) * 4.5f) : 0.0f;
        float bubble = std::sin(kTwoPi * (260.0f + 120.0f * std::sin(t * 24.0f)) * t) * 0.18f;
        buf[i] = std::clamp(cap + (lp * 0.55f + bubble) * pourEnv, -0.95f, 0.95f);
    }
    return toPcm16(buf);
}

std::vector<int16_t> synthIceAxe(uint32_t seed) {
    const int n = static_cast<int>(kSampleRate * 0.42f);
    std::vector<float> buf(n, 0.0f);
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float nz = xorshiftNoise(seed);
        float env = std::exp(-t * 9.5f);
        float ring = std::sin(kTwoPi * 1680.0f * t) * 0.45f
                   + std::sin(kTwoPi * 4050.0f * t) * 0.28f;
        float shatter = nz * std::exp(-t * 18.0f) * 0.55f;
        buf[i] = (ring * env + shatter) * 0.85f;
    }
    return toPcm16(buf);
}

std::vector<int16_t> synthThunder(uint32_t seed) {
    const int n = static_cast<int>(kSampleRate * 5.0f);
    std::vector<float> buf(n, 0.0f);
    float lp1 = 0.0f, lp2 = 0.0f;
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float nz = xorshiftNoise(seed);
        float crack = nz * std::exp(-t * 14.0f) * 0.85f;
        lp1 += 0.012f * (nz - lp1);
        lp2 += 0.0045f * (lp1 - lp2);
        float rumbleMod = 0.72f + 0.28f * std::sin(t * 4.5f) * std::cos(t * 2.1f);
        float rumble = lp2 * 3.8f * std::exp(-t * 0.65f) * rumbleMod;
        buf[i] = std::clamp(crack + rumble, -0.98f, 0.98f);
    }
    return toPcm16(buf);
}

// RFE 0.5.4: Distant glacial crevasse fracture snap + deep resonant ice-shelf groan (~1.85s)
std::vector<int16_t> synthGlacierCrack(uint32_t seed) {
    const int n = static_cast<int>(kSampleRate * 1.85f);
    std::vector<float> buf(n, 0.0f);
    float lp = 0.0f;
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float nz = xorshiftNoise(seed);
        lp += 0.018f * (nz - lp);
        // Sharp whip-crack fracture impulse + secondary stress snaps
        float snap1 = (nz - lp) * std::exp(-t * 28.0f) * 0.95f;
        float snap2 = (t > 0.14f) ? (nz - lp) * std::exp(-(t - 0.14f) * 34.0f) * 0.65f : 0.0f;
        // Deep resonant ice-column pitch-drop groan (140Hz -> 55Hz)
        float freq = 55.0f + 95.0f * std::exp(-t * 2.2f);
        float groan = std::sin(kTwoPi * freq * t) * std::exp(-t * 1.85f) * 0.55f;
        // High crystalline ice-ring harmonics
        float crystal = std::sin(kTwoPi * 2180.0f * t) * std::exp(-t * 11.0f) * 0.25f;
        buf[i] = std::clamp(snap1 + snap2 + groan + crystal + lp * std::exp(-t * 2.4f) * 0.6f, -0.98f, 0.98f);
    }
    return toPcm16(buf);
}

// RFE 0.5.4: Distant Himalayan avalanche cascade — deep rolling snow/ice rumble (~6.0s)
std::vector<int16_t> synthAvalanche(uint32_t seed) {
    const int n = static_cast<int>(kSampleRate * 6.0f);
    std::vector<float> buf(n, 0.0f);
    float lp1 = 0.0f, lp2 = 0.0f, lp3 = 0.0f;
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float nz = xorshiftNoise(seed);
        lp1 += 0.032f * (nz - lp1);
        lp2 += 0.010f * (lp1 - lp2);
        lp3 += 0.004f * (lp2 - lp3);
        // Swells up as the slab breaks loose, rolls down the couloir, then settles
        float rise = std::min(1.0f, t / 1.15f);
        float tail = std::exp(-std::max(0.0f, t - 2.0f) * 0.62f);
        float surge = 0.72f + 0.28f * std::sin(t * 2.7f) * std::cos(t * 1.3f + 0.6f);
        float debris = (lp1 - lp2) * 1.35f + lp3 * 4.4f;
        buf[i] = std::clamp(debris * rise * tail * surge, -0.98f, 0.98f);
    }
    return toPcm16(buf);
}

// RFE 0.5.4: 3D Emergency Camp Radio Transponder Beacon (3.2s loop: crisp twin-beep + faint VHF carrier)
std::vector<int16_t> synthCampBeacon(uint32_t seed) {
    constexpr int kFade = 1102;
    const int n = static_cast<int>(kSampleRate * 3.2f) + kFade;
    std::vector<float> buf(n, 0.0f);
    float lp = 0.0f;
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float cyc = std::fmod(t, 3.2f);
        float nz = xorshiftNoise(seed);
        lp += 0.25f * (nz - lp);
        auto pulseEnv = [](float x, float start, float dur) -> float {
            if (x < start || x > start + dur) return 0.0f;
            float u = (x - start) / dur;
            float a = std::min(1.0f, u / 0.12f);
            float r = std::min(1.0f, (1.0f - u) / 0.16f);
            return a * r;
        };
        float p1 = pulseEnv(cyc, 0.10f, 0.13f);
        float p2 = pulseEnv(cyc, 0.30f, 0.13f);
        float env = std::max(p1, p2);
        // 1840 Hz rescue transponder tone with gentle 2nd harmonic + tiny squelch tail
        float tone = (std::sin(kTwoPi * 1840.0f * t) * 0.78f
                    + std::sin(kTwoPi * 3680.0f * t) * 0.12f) * env;
        float squelch = pulseEnv(cyc, 0.07f, 0.44f) * (nz - lp) * 0.07f;
        buf[i] = std::clamp(tone * 0.72f + squelch, -0.95f, 0.95f);
    }
    crossfadeLoop(buf, kFade);
    return toPcm16(buf);
}

// RFE 0.5.4: Handheld VHF Emergency Radio PTT click + short static burst ([B])
std::vector<int16_t> synthRadioClick(uint32_t seed) {
    const int n = static_cast<int>(kSampleRate * 0.32f);
    std::vector<float> buf(n, 0.0f);
    float lp = 0.0f;
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float nz = xorshiftNoise(seed);
        lp += 0.32f * (nz - lp);
        float click = std::sin(kTwoPi * 1450.0f * t) * std::exp(-t * 65.0f) * 0.45f;
        float burst = (nz - lp) * std::min(1.0f, t / 0.02f) * std::exp(-std::max(0.0f, t - 0.09f) * 14.0f) * 0.40f;
        float roger = (t > 0.14f && t < 0.24f) ? std::sin(kTwoPi * 1950.0f * t) * 0.28f : 0.0f;
        buf[i] = std::clamp(click + burst + roger, -0.95f, 0.95f);
    }
    return toPcm16(buf);
}

// RFE 0.5.5: Crisp metallic tent entrance zipper zip + nylon fabric rustle ([E] at tent door)
std::vector<int16_t> synthTentZipper(uint32_t seed) {
    const int n = static_cast<int>(kSampleRate * 0.48f);
    std::vector<float> buf(n, 0.0f);
    float lp = 0.0f;
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float nz = xorshiftNoise(seed);
        lp += 0.35f * (nz - lp);
        // Rapid rising zipper-tooth modulation (75 Hz -> 145 Hz) + crisp metallic resonance
        float toothRate = 75.0f + 140.0f * (t / 0.48f);
        float teeth = 0.5f + 0.5f * std::sin(kTwoPi * toothRate * t);
        float env = std::min(1.0f, t / 0.04f) * std::min(1.0f, (0.48f - t) / 0.08f);
        float metal = std::sin(kTwoPi * 3150.0f * t) * 0.18f + (nz - lp) * 0.72f;
        buf[i] = std::clamp(metal * teeth * env * 0.85f, -0.95f, 0.95f);
    }
    return toPcm16(buf);
}

// RFE 0.5.7: Gentle cozy pressurized butane camp stove hiss (loops softly inside expedition tents)
std::vector<int16_t> synthStoveHiss(uint32_t seed) {
    constexpr int kFade = 2205;
    const int n = kSampleRate * 4 + kFade;
    std::vector<float> buf(n, 0.0f);
    float lp1 = 0.0f, lp2 = 0.0f;
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float nz = xorshiftNoise(seed);
        lp1 += 0.24f * (nz - lp1);
        lp2 += 0.03f * (nz - lp2);
        float hiss = (lp1 - lp2) * 0.55f + lp2 * 0.45f;
        float gentleBurn = 0.90f + 0.10f * std::sin(kTwoPi * t * 1.5f);
        buf[i] = std::clamp(hiss * gentleBurn * 0.42f, -0.95f, 0.95f);
    }
    crossfadeLoop(buf, kFade);
    return toPcm16(buf);
}

// RFE 0.6.1: Crisp tactile headlamp switch click ([X])
std::vector<int16_t> synthHeadlampClick(uint32_t seed) {
    const int n = static_cast<int>(kSampleRate * 0.09f);
    std::vector<float> buf(n, 0.0f);
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float nz = xorshiftNoise(seed);
        float snap = std::sin(kTwoPi * 2650.0f * t) * std::exp(-t * 110.0f) * 0.55f
                   + nz * std::exp(-t * 140.0f) * 0.45f;
        float latch = (t > 0.025f) ? std::sin(kTwoPi * 1950.0f * (t - 0.025f)) * std::exp(-(t - 0.025f) * 95.0f) * 0.35f : 0.0f;
        buf[i] = std::clamp(snap + latch, -0.95f, 0.95f);
    }
    return toPcm16(buf);
}

// RFE 0.6.1: Pyrotechnic rescue flare strike pop + fierce magnesium sizzle ([J])
std::vector<int16_t> synthFlareIgnite(uint32_t seed) {
    const int n = static_cast<int>(kSampleRate * 2.2f);
    std::vector<float> buf(n, 0.0f);
    float lp = 0.0f;
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float nz = xorshiftNoise(seed);
        lp += 0.22f * (nz - lp);
        float pop = (nz * 0.8f + std::sin(kTwoPi * 240.0f * t) * 0.5f) * std::exp(-t * 38.0f);
        float sizzleEnv = std::min(1.0f, t / 0.06f) * std::exp(-std::max(0.0f, t - 0.35f) * 1.15f);
        float crackle = ((seed & 0x3Fu) == 0u) ? nz * 0.55f : 0.0f;
        float burn = ((nz - lp) * 0.68f + lp * 0.35f + crackle) * sizzleEnv;
        buf[i] = std::clamp(pop * 0.85f + burn * 0.72f, -0.96f, 0.96f);
    }
    return toPcm16(buf);
}

} // namespace

AudioEngine::~AudioEngine() { shutdown(); }

float AudioEngine::nextRandF() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return static_cast<float>(rng_ & 0xFFFFu) / 65535.0f;
}

uint32_t AudioEngine::createMonoBuffer(const std::vector<int16_t>& samples, int sampleRate) {
    ALuint buf = 0;
    alGenBuffers(1, &buf);
    alBufferData(buf, AL_FORMAT_MONO16, samples.data(),
                 static_cast<ALsizei>(samples.size() * sizeof(int16_t)), sampleRate);
    return static_cast<uint32_t>(buf);
}

bool AudioEngine::init() {
    shutdown();

    ALCdevice* dev = alcOpenDevice(nullptr);
    if (!dev) {
        RFE_LOG("Audio", "OpenAL device unavailable (running silent)");
        return false;
    }

    // Request OpenAL Soft HRTF for true 3D binaural headphone/speaker immersion
    ALCint attrs[] = {
        ALC_HRTF_SOFT, ALC_TRUE,
        0
    };
    ALCcontext* ctx = alcCreateContext(dev, attrs);
    if (!ctx) {
        ctx = alcCreateContext(dev, nullptr);
    }
    if (!ctx || !alcMakeContextCurrent(ctx)) {
        if (ctx) alcDestroyContext(ctx);
        alcCloseDevice(dev);
        RFE_LOG("Audio", "OpenAL context creation failed (running silent)");
        return false;
    }

    device_ = dev;
    context_ = ctx;
    initialized_ = true;

    ALCint hrtfStatus = 0;
    alcGetIntegerv(dev, ALC_HRTF_STATUS_SOFT, 1, &hrtfStatus);
    hrtfActive_ = (hrtfStatus == ALC_HRTF_ENABLED_SOFT || hrtfStatus == ALC_HRTF_HEADPHONES_DETECTED_SOFT);

    alDistanceModel(AL_INVERSE_DISTANCE_CLAMPED);
    alDopplerFactor(1.0f);
    alSpeedOfSound(331.3f); // Cold Himalayan air

    // Synthesize all procedural mono buffers for 3D spatialization
    bufWindLow_      = createMonoBuffer(synthWindLow(0x11223344u), kSampleRate);
    bufWindHowl_     = createMonoBuffer(synthWindHowl(0x55667788u), kSampleRate);
    bufRain_         = createMonoBuffer(synthRain(0x99AABBCCu), kSampleRate);
    bufTentFlap_     = createMonoBuffer(synthTentFlap(0xDDEEFF11u), kSampleRate);
    bufCampBeacon_   = createMonoBuffer(synthCampBeacon(0xBEEF1234u), kSampleRate);
    bufHeartbeat_    = createMonoBuffer(synthHeartbeat(), kSampleRate);
    bufBreath_       = createMonoBuffer(synthBreath(0x77119933u), kSampleRate);
    bufStoveHiss_    = createMonoBuffer(synthStoveHiss(0xC024C024u), kSampleRate);
    bufFootstep_     = createMonoBuffer(synthFootstepSnow(0x2468ACE0u), kSampleRate);
    bufFootstepIce_  = createMonoBuffer(synthFootstepIce(0x31415926u), kSampleRate);
    bufFootstepRock_ = createMonoBuffer(synthFootstepRock(0x27182818u), kSampleRate);
    bufIceAxe_       = createMonoBuffer(synthIceAxe(0x13579BDFu), kSampleRate);
    bufThunder_      = createMonoBuffer(synthThunder(0xCAFEBABEu), kSampleRate);
    bufGlacierCrack_ = createMonoBuffer(synthGlacierCrack(0x88442211u), kSampleRate);
    bufAvalanche_    = createMonoBuffer(synthAvalanche(0x55AA33CCu), kSampleRate);
    bufRadioClick_   = createMonoBuffer(synthRadioClick(0x10203040u), kSampleRate);
    bufTentZipper_   = createMonoBuffer(synthTentZipper(0x55117733u), kSampleRate);
    bufHeadlampClick_= createMonoBuffer(synthHeadlampClick(0x61616161u), kSampleRate);
    bufFlareIgnite_  = createMonoBuffer(synthFlareIgnite(0xF1A2E061u), kSampleRate);
    bufO2Mask_       = createMonoBuffer(synthO2Mask(0x42424242u), kSampleRate);
    bufThermos_      = createMonoBuffer(synthThermos(0x77777777u), kSampleRate);
    {
        // RFE 0.9.1: Procedural 3-blade Alpine Rescue Helicopter (H125) rotor blade-slap + turbine whine (seamless 2.0s loop)
        const int n = kSampleRate * 2;
        std::vector<float> hbuf(n, 0.0f);
        uint32_t seed = 0x4E11091u;
        float lp = 0.0f;
        for (int i = 0; i < n; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
            float nz = xorshiftNoise(seed);
            lp += 0.14f * (nz - lp);
            // 18 Hz rhythmic 3-blade chop envelope (exact integer cycles in 2.0s for seamless loop!)
            float bladeWave = 0.5f + 0.5f * std::sin(kTwoPi * 18.0f * t);
            float slap = std::pow(bladeWave, 3.2f);
            float thump = std::sin(kTwoPi * 36.0f * t) * slap * 0.52f;
            float airChop = lp * (0.28f + 0.72f * slap) * 0.70f;
            float turbine = (std::sin(kTwoPi * 420.0f * t) * 0.09f + std::sin(kTwoPi * 840.0f * t) * 0.04f);
            hbuf[i] = std::clamp(thump + airChop + turbine, -0.95f, 0.95f);
        }
        bufHeliRotor_ = createMonoBuffer(toPcm16(hbuf), kSampleRate);
    }
    // RFE 0.9.4: Procedural Yellow-billed Alpine Chough ("kree-kree!") & Himalayan Bearded Vulture soaring calls
    {
        // Alpine Chough: bright, crisp double-syllable echoing mountain whistle-trill (~0.62s)
        const int nC = static_cast<int>(kSampleRate * 0.62f);
        std::vector<float> cbuf(nC, 0.0f);
        uint32_t seed = 0xC0C4094u;
        float ph1 = 0.0f, ph2 = 0.0f;
        for (int i = 0; i < nC; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
            float env1 = (t < 0.22f) ? std::sin((t / 0.22f) * 3.14159265f) : 0.0f;
            float env2 = (t >= 0.28f && t < 0.56f) ? std::sin(((t - 0.28f) / 0.28f) * 3.14159265f) : 0.0f;
            float env = std::max(env1, env2 * 0.88f);
            float localT = (t < 0.25f) ? (t / 0.22f) : ((t - 0.28f) / 0.28f);
            float baseF = 1680.0f + 560.0f * std::sin(std::clamp(localT, 0.0f, 1.0f) * 3.14159265f)
                        + 95.0f * std::sin(kTwoPi * 36.0f * t);
            ph1 += kTwoPi * baseF / static_cast<float>(kSampleRate);
            ph2 += kTwoPi * (baseF * 1.98f) / static_cast<float>(kSampleRate);
            float rasp = xorshiftNoise(seed) * 0.10f;
            float s = (std::sin(ph1) * 0.62f + std::sin(ph2) * 0.26f + rasp) * env * 0.78f;
            cbuf[i] = std::clamp(s, -0.95f, 0.95f);
        }
        bufChoughCall_ = createMonoBuffer(toPcm16(cbuf), kSampleRate);

        // Himalayan Bearded Vulture: resonant high-altitude soaring raptor cry (~0.95s descending whistle)
        const int nV = static_cast<int>(kSampleRate * 0.95f);
        std::vector<float> vbuf(nV, 0.0f);
        seed = 0xBA479E1Eu;
        ph1 = 0.0f;
        ph2 = 0.0f;
        float lp = 0.0f;
        for (int i = 0; i < nV; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
            float u = t / 0.95f;
            float env = std::min(1.0f, u / 0.14f) * std::pow(std::max(0.0f, 1.0f - u), 1.35f);
            float f = 2250.0f * std::exp(-0.52f * u) + 55.0f * std::sin(kTwoPi * 14.0f * t);
            ph1 += kTwoPi * f / static_cast<float>(kSampleRate);
            ph2 += kTwoPi * (f * 1.50f) / static_cast<float>(kSampleRate);
            float nz = xorshiftNoise(seed);
            lp += 0.22f * (nz - lp);
            float s = (std::sin(ph1) * 0.54f + std::sin(ph2) * 0.22f + lp * 0.28f) * env * 0.80f;
            vbuf[i] = std::clamp(s, -0.95f, 0.95f);
        }
        bufVultureCall_ = createMonoBuffer(toPcm16(vbuf), kSampleRate);
    }

    auto makeLoopSrc = [](uint32_t buf, bool relative, float refDist, float maxDist, float rolloff) -> uint32_t {
        ALuint s = 0;
        alGenSources(1, &s);
        alSourcei(s, AL_BUFFER, static_cast<ALint>(buf));
        alSourcei(s, AL_LOOPING, AL_TRUE);
        alSourcei(s, AL_SOURCE_RELATIVE, relative ? AL_TRUE : AL_FALSE);
        alSourcef(s, AL_REFERENCE_DISTANCE, refDist);
        alSourcef(s, AL_MAX_DISTANCE, maxDist);
        alSourcef(s, AL_ROLLOFF_FACTOR, rolloff);
        alSourcef(s, AL_GAIN, 0.0f);
        alSourcePlay(s);
        return static_cast<uint32_t>(s);
    };

    srcWind3D_    = makeLoopSrc(bufWindLow_,   false, 12.0f, 120.0f, 0.35f);
    srcHowl3D_    = makeLoopSrc(bufWindHowl_,  false, 10.0f, 100.0f, 0.45f);
    srcRain3D_    = makeLoopSrc(bufRain_,      false, 8.0f,  80.0f,  0.40f);
    srcHeartbeat_ = makeLoopSrc(bufHeartbeat_, true,  1.0f,  10.0f,  0.0f);
    srcBreath_    = makeLoopSrc(bufBreath_,    true,  1.0f,  10.0f,  0.0f);
    srcStoveHiss_ = makeLoopSrc(bufStoveHiss_, true,  1.0f,  10.0f,  0.0f);
    srcHeliRotor_ = makeLoopSrc(bufHeliRotor_, false, 65.0f, 1800.0f, 0.65f);

    auto makeOneShotSrc = [](uint32_t buf, float refDist, float maxDist, float rolloff) -> uint32_t {
        ALuint s = 0;
        alGenSources(1, &s);
        alSourcei(s, AL_BUFFER, static_cast<ALint>(buf));
        alSourcei(s, AL_LOOPING, AL_FALSE);
        alSourcei(s, AL_SOURCE_RELATIVE, AL_FALSE);
        alSourcef(s, AL_REFERENCE_DISTANCE, refDist);
        alSourcef(s, AL_MAX_DISTANCE, maxDist);
        alSourcef(s, AL_ROLLOFF_FACTOR, rolloff);
        return static_cast<uint32_t>(s);
    };

    srcFootstep_ = makeOneShotSrc(bufFootstep_, 1.5f, 25.0f, 1.0f);
    srcIceAxe_   = makeOneShotSrc(bufIceAxe_,   2.0f, 40.0f, 1.0f);
    srcThunder_  = makeOneShotSrc(bufThunder_, 180.0f, 4000.0f, 0.35f);
    srcEventA_   = makeOneShotSrc(bufGlacierCrack_, 120.0f, 3500.0f, 0.45f);
    srcEventB_   = makeOneShotSrc(bufAvalanche_,    160.0f, 4200.0f, 0.40f);
    srcBird_     = makeOneShotSrc(bufChoughCall_,    32.0f,  750.0f, 0.65f);
    {
        ALuint gs = 0;
        alGenSources(1, &gs);
        alSourcei(gs, AL_LOOPING, AL_FALSE);
        alSourcei(gs, AL_SOURCE_RELATIVE, AL_TRUE);
        alSource3f(gs, AL_POSITION, 0.0f, -0.15f, -0.25f);
        srcGear_ = static_cast<uint32_t>(gs);
    }

    // RFE 0.5.2: Initialize OpenAL EFX Mountain Reverb & Dynamic Valley Echo
    efxActive_ = false;
    if (alcIsExtensionPresent(dev, "ALC_EXT_EFX") && loadEfxFunctions()) {
        ALuint eff = 0, slot = 0;
        pAlGenEffects(1, &eff);
        pAlGenAuxSlots(1, &slot);
        if (eff && slot) {
            pAlEffecti(eff, AL_EFFECT_TYPE, AL_EFFECT_EAXREVERB);
            if (alGetError() == AL_NO_ERROR) {
                pAlEffectf(eff, AL_EAXREVERB_DENSITY, 0.72f);
                pAlEffectf(eff, AL_EAXREVERB_DIFFUSION, 0.85f);
                pAlEffectf(eff, AL_EAXREVERB_GAIN, 0.42f);
                pAlEffectf(eff, AL_EAXREVERB_GAINHF, 0.65f);
                pAlEffectf(eff, AL_EAXREVERB_DECAY_TIME, 2.4f);
                pAlEffectf(eff, AL_EAXREVERB_DECAY_HFRATIO, 0.56f);
                pAlEffectf(eff, AL_EAXREVERB_REFLECTIONS_GAIN, 0.35f);
                pAlEffectf(eff, AL_EAXREVERB_REFLECTIONS_DELAY, 0.032f);
                pAlEffectf(eff, AL_EAXREVERB_LATE_REVERB_GAIN, 0.55f);
                pAlEffectf(eff, AL_EAXREVERB_LATE_REVERB_DELAY, 0.068f);
                pAlEffectf(eff, AL_EAXREVERB_AIR_ABSORPTION_GAINHF, 0.96f);
                pAlAuxSloti(slot, AL_EFFECTSLOT_EFFECT, static_cast<ALint>(eff));
                pAlAuxSlotf(slot, AL_EFFECTSLOT_GAIN, 0.65f);

                reverbEffect_ = static_cast<uint32_t>(eff);
                reverbSlot_ = static_cast<uint32_t>(slot);
                efxActive_ = true;

                // Route 3D world sources into the Himalayan mountain reverb slot (heartbeat & breath stay dry!)
                ALuint worldSrcs[] = {srcWind3D_, srcHowl3D_, srcFootstep_, srcIceAxe_, srcThunder_, srcEventA_, srcEventB_, srcBird_};
                for (ALuint s : worldSrcs) {
                    if (s) alSource3i(s, AL_AUXILIARY_SEND_FILTER, static_cast<ALint>(reverbSlot_), 0, AL_FILTER_NULL);
                }

                // RFE 0.5.3 & 0.5.9.2: Low-pass occlusion filter for leeward sheltering & cozy tent interior
                ALuint wf = 0;
                pAlGenFilters(1, &wf);
                if (wf) {
                    pAlFilteri(wf, AL_FILTER_TYPE, AL_FILTER_LOWPASS);
                    pAlFilterf(wf, AL_LOWPASS_GAIN, 1.0f);
                    pAlFilterf(wf, AL_LOWPASS_GAINHF, 1.0f);
                    windFilter_ = static_cast<uint32_t>(wf);
                    // Route BOTH direct path AND reverb aux send through windFilter_ so outdoor storm never leaks bright reverb into tents!
                    ALuint outdoorSrcs[] = {srcWind3D_, srcHowl3D_, srcRain3D_, srcThunder_, srcEventA_, srcEventB_, srcBird_};
                    for (ALuint s : outdoorSrcs) {
                        if (!s) continue;
                        alSourcei(s, AL_DIRECT_FILTER, static_cast<ALint>(windFilter_));
                        if (reverbSlot_) {
                            alSource3i(s, AL_AUXILIARY_SEND_FILTER, static_cast<ALint>(reverbSlot_), 0, static_cast<ALint>(windFilter_));
                        }
                    }
                }
            } else {
                pAlDeleteEffects(1, &eff);
                pAlDeleteAuxSlots(1, &slot);
            }
        }
    }

    RFE_LOG("Audio", "OpenAL Soft 3D Spatial Audio initialized (HRTF=%s, EFX=%s, 44.1kHz)",
            hrtfActive_ ? "ENABLED" : "STEREO-3D", efxActive_ ? "MOUNTAIN-REVERB" : "OFF");
    return true;
}

void AudioEngine::shutdown() {
    if (!initialized_) return;
    delayedEvents_.clear();
    clearCampEmitters();

    ALuint srcs[] = {srcWind3D_, srcHowl3D_, srcRain3D_, srcHeartbeat_, srcBreath_, srcStoveHiss_, srcHeliRotor_,
                     srcFootstep_, srcIceAxe_, srcThunder_, srcEventA_, srcEventB_, srcGear_, srcBird_};
    for (ALuint s : srcs) {
        if (s) {
            alSourceStop(s);
            if (efxActive_) {
                alSourcei(s, AL_DIRECT_FILTER, AL_FILTER_NULL);
                alSource3i(s, AL_AUXILIARY_SEND_FILTER, AL_EFFECTSLOT_NULL, 0, AL_FILTER_NULL);
            }
            alDeleteSources(1, &s);
        }
    }
    srcWind3D_ = srcHowl3D_ = srcRain3D_ = srcHeartbeat_ = srcBreath_ = srcStoveHiss_ = srcHeliRotor_ = 0;
    srcFootstep_ = srcIceAxe_ = srcThunder_ = srcEventA_ = srcEventB_ = srcGear_ = srcBird_ = 0;

    if (efxActive_) {
        ALuint wf = static_cast<ALuint>(windFilter_);
        if (wf) pAlDeleteFilters(1, &wf);
        windFilter_ = 0;
        ALuint slot = static_cast<ALuint>(reverbSlot_);
        ALuint eff = static_cast<ALuint>(reverbEffect_);
        if (slot) {
            pAlAuxSloti(slot, AL_EFFECTSLOT_EFFECT, AL_EFFECT_NULL);
            pAlDeleteAuxSlots(1, &slot);
        }
        if (eff) pAlDeleteEffects(1, &eff);
        reverbSlot_ = 0;
        reverbEffect_ = 0;
        efxActive_ = false;
    }

    ALuint bufs[] = {
        bufWindLow_, bufWindHowl_, bufRain_, bufTentFlap_, bufCampBeacon_, bufHeartbeat_, bufBreath_, bufStoveHiss_,
        bufFootstep_, bufFootstepIce_, bufFootstepRock_, bufIceAxe_, bufThunder_,
        bufGlacierCrack_, bufAvalanche_, bufRadioClick_, bufTentZipper_, bufHeadlampClick_, bufFlareIgnite_, bufO2Mask_, bufThermos_, bufHeliRotor_,
        bufChoughCall_, bufVultureCall_
    };
    for (ALuint b : bufs) {
        if (b) alDeleteBuffers(1, &b);
    }
    bufWindLow_ = bufWindHowl_ = bufRain_ = bufTentFlap_ = bufCampBeacon_ = bufHeartbeat_ = bufBreath_ = bufStoveHiss_ = 0;
    bufFootstep_ = bufFootstepIce_ = bufFootstepRock_ = bufIceAxe_ = bufThunder_ = 0;
    bufGlacierCrack_ = bufAvalanche_ = bufRadioClick_ = bufTentZipper_ = bufHeadlampClick_ = bufFlareIgnite_ = bufO2Mask_ = bufThermos_ = bufHeliRotor_ = 0;
    bufChoughCall_ = bufVultureCall_ = 0;

    alcMakeContextCurrent(nullptr);
    if (context_) {
        alcDestroyContext(static_cast<ALCcontext*>(context_));
        context_ = nullptr;
    }
    if (device_) {
        alcCloseDevice(static_cast<ALCdevice*>(device_));
        device_ = nullptr;
    }
    initialized_ = false;
    hrtfActive_ = false;
}

void AudioEngine::setListener(const glm::vec3& pos, const glm::vec3& vel,
                              const glm::vec3& forward, const glm::vec3& up) {
    if (!initialized_) return;
    listenerPos_ = pos;
    listenerVel_ = vel;
    alListener3f(AL_POSITION, pos.x, pos.y, pos.z);
    alListener3f(AL_VELOCITY, vel.x, vel.y, vel.z);
    float ori[6] = {forward.x, forward.y, forward.z, up.x, up.y, up.z};
    alListenerfv(AL_ORIENTATION, ori);
}

void AudioEngine::registerCampEmitter(const glm::vec3& worldPos) {
    if (!initialized_ || !bufTentFlap_) return;
    ALuint s = 0;
    alGenSources(1, &s);
    alSourcei(s, AL_BUFFER, static_cast<ALint>(bufTentFlap_));
    alSourcei(s, AL_LOOPING, AL_TRUE);
    alSourcei(s, AL_SOURCE_RELATIVE, AL_FALSE);
    alSource3f(s, AL_POSITION, worldPos.x, worldPos.y, worldPos.z);
    alSourcef(s, AL_REFERENCE_DISTANCE, 12.0f);
    alSourcef(s, AL_MAX_DISTANCE, 160.0f);
    alSourcef(s, AL_ROLLOFF_FACTOR, 1.35f);
    alSourcef(s, AL_GAIN, 0.35f);
    alSourcef(s, AL_PITCH, 0.92f + nextRandF() * 0.16f);

    // RFE 0.5.4: Paired 3D emergency camp audio beacon (long-range audible guide in whiteout blizzards)
    ALuint bs = 0;
    if (bufCampBeacon_) {
        alGenSources(1, &bs);
        alSourcei(bs, AL_BUFFER, static_cast<ALint>(bufCampBeacon_));
        alSourcei(bs, AL_LOOPING, AL_TRUE);
        alSourcei(bs, AL_SOURCE_RELATIVE, AL_FALSE);
        alSource3f(bs, AL_POSITION, worldPos.x, worldPos.y + 2.2f, worldPos.z);
        alSourcef(bs, AL_REFERENCE_DISTANCE, 24.0f);
        alSourcef(bs, AL_MAX_DISTANCE, 950.0f);
        alSourcef(bs, AL_ROLLOFF_FACTOR, 0.72f);
        alSourcef(bs, AL_GAIN, 0.0f);
        // Distinct pitch & phase offset per camp so simultaneous beacons never phase-lock
        alSourcef(bs, AL_PITCH, 0.92f + static_cast<float>(campSources_.size() % 5) * 0.045f);
        alSourcef(bs, AL_SEC_OFFSET, std::fmod(static_cast<float>(campSources_.size()) * 0.73f, 3.1f));
    }

    uint32_t cf = 0;
    if (efxActive_) {
        if (reverbSlot_) {
            alSource3i(s, AL_AUXILIARY_SEND_FILTER, static_cast<ALint>(reverbSlot_), 0, AL_FILTER_NULL);
            if (bs) alSource3i(bs, AL_AUXILIARY_SEND_FILTER, static_cast<ALint>(reverbSlot_), 0, AL_FILTER_NULL);
        }
        ALuint flt = 0;
        pAlGenFilters(1, &flt);
        if (flt) {
            pAlFilteri(flt, AL_FILTER_TYPE, AL_FILTER_LOWPASS);
            pAlFilterf(flt, AL_LOWPASS_GAIN, 1.0f);
            pAlFilterf(flt, AL_LOWPASS_GAINHF, 1.0f);
            alSourcei(s, AL_DIRECT_FILTER, static_cast<ALint>(flt));
            if (bs) alSourcei(bs, AL_DIRECT_FILTER, static_cast<ALint>(flt));
            cf = static_cast<uint32_t>(flt);
        }
    }
    alSourcePlay(s);
    if (bs) alSourcePlay(bs);
    campSources_.push_back(static_cast<uint32_t>(s));
    campBeaconSources_.push_back(static_cast<uint32_t>(bs));
    campFilters_.push_back(cf);
}

void AudioEngine::setEnvironmentReverb(float valleyEnclosure) {
    if (!initialized_ || !efxActive_ || !reverbEffect_ || !reverbSlot_) return;
    float target = std::clamp(valleyEnclosure, 0.0f, 1.0f);
    valleyEnclosure_ += (target - valleyEnclosure_) * 0.12f;

    // Open ridge/summit (0.0): short crisp air decay (1.1s); Deep glacial valley (1.0): huge canyon echo (4.8s!)
    float decayTime   = 1.10f + valleyEnclosure_ * 3.70f;
    float lateGain    = 0.22f + valleyEnclosure_ * 0.85f;
    float lateDelay   = 0.032f + valleyEnclosure_ * 0.062f;
    float reflGain    = 0.15f + valleyEnclosure_ * 0.55f;
    float slotGain    = (0.32f + valleyEnclosure_ * 0.58f) * (1.0f - tentShelter_ * 0.80f);

    ALuint eff = static_cast<ALuint>(reverbEffect_);
    pAlEffectf(eff, AL_EAXREVERB_DECAY_TIME, decayTime);
    pAlEffectf(eff, AL_EAXREVERB_LATE_REVERB_GAIN, lateGain);
    pAlEffectf(eff, AL_EAXREVERB_LATE_REVERB_DELAY, lateDelay);
    pAlEffectf(eff, AL_EAXREVERB_REFLECTIONS_GAIN, reflGain);
    pAlAuxSloti(static_cast<ALuint>(reverbSlot_), AL_EFFECTSLOT_EFFECT, static_cast<ALint>(eff));
    pAlAuxSlotf(static_cast<ALuint>(reverbSlot_), AL_EFFECTSLOT_GAIN, std::max(0.05f, slotGain));
}

void AudioEngine::setWindOcclusion(float occlusion01) {
    if (!initialized_) return;
    float target = std::clamp(occlusion01, 0.0f, 1.0f);
    windOcclusion_ += (target - windOcclusion_) * 0.15f;
}

void AudioEngine::setInsideTent(bool insideTent, bool flapClosed) {
    insideTent_ = insideTent;
    tentFlapClosed_ = flapClosed;
}

void AudioEngine::setMasterVolume(float volume01) {
    masterVolume_ = std::clamp(volume01, 0.0f, 1.5f);
    if (initialized_) {
        alListenerf(AL_GAIN, masterVolume_);
    }
}

void AudioEngine::setHelicopterAudio(const glm::vec3& worldPos, const glm::vec3& velocityMs, bool active) {
    if (!initialized_ || !srcHeliRotor_) return;
    alSource3f(srcHeliRotor_, AL_POSITION, worldPos.x, worldPos.y, worldPos.z);
    alSource3f(srcHeliRotor_, AL_VELOCITY, velocityMs.x, velocityMs.y, velocityMs.z);
    float gain = active ? (0.82f * (1.0f - tentShelter_ * 0.68f)) : 0.0f;
    alSourcef(srcHeliRotor_, AL_GAIN, gain);
    if (efxActive_ && windFilter_) {
        alSourcei(srcHeliRotor_, AL_DIRECT_FILTER, (tentShelter_ > 0.05f) ? static_cast<ALint>(windFilter_) : AL_FILTER_NULL);
        if (reverbSlot_) {
            alSource3i(srcHeliRotor_, AL_AUXILIARY_SEND_FILTER, static_cast<ALint>(reverbSlot_), 0, AL_FILTER_NULL);
        }
    }
}

void AudioEngine::setCampOcclusion(size_t campIndex, float occlusion01) {
    if (!initialized_ || !efxActive_ || campIndex >= campFilters_.size()) return;
    uint32_t cf = campFilters_[campIndex];
    if (!cf) return;
    float occ = std::clamp(std::max(occlusion01, tentShelter_ * 0.92f), 0.0f, 1.0f);
    pAlFilterf(static_cast<ALuint>(cf), AL_LOWPASS_GAIN,   1.0f - occ * 0.65f);
    pAlFilterf(static_cast<ALuint>(cf), AL_LOWPASS_GAINHF, 1.0f - occ * 0.94f);
    alSourcei(campSources_[campIndex], AL_DIRECT_FILTER, static_cast<ALint>(cf));
    if (campIndex < campBeaconSources_.size() && campBeaconSources_[campIndex]) {
        alSourcei(campBeaconSources_[campIndex], AL_DIRECT_FILTER, static_cast<ALint>(cf));
    }
}

void AudioEngine::setCampBeaconIntensity(float intensity01) {
    if (!initialized_) return;
    float target = std::clamp(intensity01, 0.0f, 1.0f);
    campBeaconIntensity_ += (target - campBeaconIntensity_) * 0.15f;
    float gain = campBeaconIntensity_ * 0.58f;
    for (uint32_t bs : campBeaconSources_) {
        if (bs) alSourcef(bs, AL_GAIN, gain);
    }
}

void AudioEngine::clearCampEmitters() {
    auto stopAndDelete = [&](std::vector<uint32_t>& list) {
        for (uint32_t s : list) {
            if (s) {
                alSourceStop(s);
                if (efxActive_) {
                    alSourcei(s, AL_DIRECT_FILTER, AL_FILTER_NULL);
                    alSource3i(s, AL_AUXILIARY_SEND_FILTER, AL_EFFECTSLOT_NULL, 0, AL_FILTER_NULL);
                }
                alDeleteSources(1, &s);
            }
        }
        list.clear();
    };
    stopAndDelete(campSources_);
    stopAndDelete(campBeaconSources_);
    if (efxActive_) {
        for (uint32_t f : campFilters_) {
            if (f) {
                ALuint flt = static_cast<ALuint>(f);
                pAlDeleteFilters(1, &flt);
            }
        }
    }
    campFilters_.clear();
}

void AudioEngine::playEventNow(const DelayedEvent& ev) {
    if (!initialized_ || !ev.buffer) return;
    uint32_t src = 0;
    if (ev.useThunderSrc) {
        src = srcThunder_;
    } else {
        src = useEventB_ ? srcEventB_ : srcEventA_;
        useEventB_ = !useEventB_;
    }
    if (!src) return;
    alSourceStop(src);
    alSourcei(src, AL_BUFFER, static_cast<ALint>(ev.buffer));
    alSource3f(src, AL_POSITION, ev.worldPos.x, ev.worldPos.y, ev.worldPos.z);
    alSourcef(src, AL_REFERENCE_DISTANCE, ev.refDist);
    alSourcef(src, AL_MAX_DISTANCE, ev.maxDist);
    alSourcef(src, AL_ROLLOFF_FACTOR, ev.rolloff);
    alSourcef(src, AL_GAIN, ev.gain);
    alSourcef(src, AL_PITCH, ev.pitch);
    alSourcePlay(src);
}

void AudioEngine::update(float dt) {
    if (!initialized_) return;

    // RFE 0.5.7 & 0.5.9.2: Smoothly blend cozy tent shelter acoustics (stronger when flap is zipped shut!)
    float targetShelter = insideTent_ ? (tentFlapClosed_ ? 1.0f : 0.68f) : 0.0f;
    tentShelter_ += (targetShelter - tentShelter_) * std::min(1.0f, dt * 6.0f);
    if (srcStoveHiss_) {
        alSourcef(srcStoveHiss_, AL_GAIN, (insideTent_ ? 1.0f : tentShelter_) * tentShelter_ * 0.22f);
    }

    // Update EFX low-pass filter EVERY frame on both direct & aux reverb paths (unmistakable cozy muffling!)
    if (efxActive_ && windFilter_) {
        float effOcc = std::max(windOcclusion_, tentShelter_);
        float gain   = std::clamp(1.0f - windOcclusion_ * 0.40f - tentShelter_ * 0.68f, 0.16f, 1.0f);
        float gainHF = std::clamp(1.0f - effOcc * 0.85f - tentShelter_ * 0.13f, 0.025f, 1.0f);
        ALuint wf = static_cast<ALuint>(windFilter_);
        pAlFilterf(wf, AL_LOWPASS_GAIN,   gain);
        pAlFilterf(wf, AL_LOWPASS_GAINHF, gainHF);
        ALuint outdoorSrcs[] = {srcWind3D_, srcHowl3D_, srcRain3D_, srcThunder_, srcEventA_, srcEventB_};
        for (ALuint s : outdoorSrcs) {
            if (!s) continue;
            alSourcei(s, AL_DIRECT_FILTER, static_cast<ALint>(windFilter_));
            if (reverbSlot_) {
                alSource3i(s, AL_AUXILIARY_SEND_FILTER, static_cast<ALint>(reverbSlot_), 0, static_cast<ALint>(windFilter_));
            }
        }
        if (reverbSlot_) {
            float slotGain = (0.32f + valleyEnclosure_ * 0.58f) * (1.0f - tentShelter_ * 0.82f);
            pAlAuxSlotf(static_cast<ALuint>(reverbSlot_), AL_EFFECTSLOT_GAIN, std::max(0.04f, slotGain));
        }
    }

    if (delayedEvents_.empty()) return;
    for (size_t i = 0; i < delayedEvents_.size(); ) {
        delayedEvents_[i].remainingSec -= dt;
        if (delayedEvents_[i].remainingSec <= 0.0f) {
            playEventNow(delayedEvents_[i]);
            delayedEvents_.erase(delayedEvents_.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
}

void AudioEngine::setState(float altitudeM, float speedMs, float oxygenPct, bool wingsuit,
                           float rainIntensity, float stormWindMs, float staminaPct) {
    if (!initialized_) return;

    float stormNorm = std::clamp((stormWindMs - 6.0f) / 40.0f, 0.0f, 1.0f);
    float altFactor = std::clamp((altitudeM - 5200.0f) / 4500.0f, 0.0f, 1.0f);
    float speedFactor = std::clamp(speedMs / (wingsuit ? 65.0f : 12.0f), 0.0f, 1.5f);

    // RFE 0.5.9.2: Direct gain attenuation inside cozy tent (layered on top of EFX low-pass cutoff!)
    float tentCut = 1.0f - tentShelter_ * 0.72f;
    float howlCut = 1.0f - tentShelter_ * 0.88f;
    float rainCut = 1.0f - tentShelter_ * 0.70f;

    // Position 3D katabatic wind upwind (-X/-Z diagonal) & match listenerVel_ (no fake Doppler wobble on ambient wind!)
    glm::vec3 upwind = listenerPos_ + glm::vec3(-12.0f, 3.0f, -6.5f);
    alSource3f(srcWind3D_, AL_POSITION, upwind.x, upwind.y, upwind.z);
    alSource3f(srcWind3D_, AL_VELOCITY, listenerVel_.x, listenerVel_.y, listenerVel_.z);
    float windGain = std::clamp(0.08f + 0.12f * altFactor + 0.48f * stormNorm + (wingsuit ? 0.38f * speedFactor : 0.03f * speedFactor), 0.05f, 0.90f) * tentCut;
    alSourcef(srcWind3D_, AL_GAIN, windGain);
    alSourcef(srcWind3D_, AL_PITCH, std::clamp(0.88f + 0.25f * stormNorm + (wingsuit ? 0.35f * speedFactor : 0.0f), 0.80f, 1.65f));

    glm::vec3 ridgeHowl = listenerPos_ + glm::vec3(-9.0f, 5.5f, -5.0f);
    alSource3f(srcHowl3D_, AL_POSITION, ridgeHowl.x, ridgeHowl.y, ridgeHowl.z);
    alSource3f(srcHowl3D_, AL_VELOCITY, listenerVel_.x, listenerVel_.y, listenerVel_.z);
    float howlGain = std::clamp(stormNorm * 0.48f + (wingsuit ? 0.42f * speedFactor : 0.0f), 0.0f, 0.72f) * howlCut;
    alSourcef(srcHowl3D_, AL_GAIN, howlGain);
    alSourcef(srcHowl3D_, AL_PITCH, std::clamp(0.92f + 0.35f * speedFactor + stormNorm * 0.28f, 0.85f, 1.85f));

    glm::vec3 rainPos = listenerPos_ + glm::vec3(0.0f, 6.0f, 0.0f);
    alSource3f(srcRain3D_, AL_POSITION, rainPos.x, rainPos.y, rainPos.z);
    alSource3f(srcRain3D_, AL_VELOCITY, listenerVel_.x, listenerVel_.y, listenerVel_.z);
    alSourcef(srcRain3D_, AL_GAIN, std::clamp(rainIntensity * 0.50f, 0.0f, 0.72f) * rainCut);

    // Gentle nylon breeze in CLEAR weather, rising naturally during storms/blizzards (soft cozy rustle inside tent!)
    float tentGain = std::clamp(0.04f + stormNorm * 0.42f, 0.04f, 0.50f) * (1.0f - tentShelter_ * 0.55f);
    float tentPitch = std::clamp(0.88f + stormNorm * 0.32f, 0.85f, 1.25f);
    for (uint32_t cs : campSources_) {
        alSourcef(cs, AL_GAIN, tentGain);
        alSourcef(cs, AL_PITCH, tentPitch);
    }

    // Head-relative hypoxia heartbeat
    if (oxygenPct < 65.0f) {
        float intensity = std::clamp((65.0f - oxygenPct) / 45.0f, 0.0f, 1.0f);
        float bpmScale = (75.0f + (65.0f - oxygenPct) * 1.4f) / 60.0f;
        alSourcef(srcHeartbeat_, AL_GAIN, intensity * 0.65f);
        alSourcef(srcHeartbeat_, AL_PITCH, std::clamp(bpmScale, 1.0f, 2.4f));
    } else {
        alSourcef(srcHeartbeat_, AL_GAIN, 0.0f);
    }

    // RFE 0.5.3: High-altitude / low-stamina breathing exertion
    float exertion = std::max(
        std::clamp((55.0f - staminaPct) / 55.0f, 0.0f, 1.0f),
        std::clamp((78.0f - oxygenPct) / 55.0f, 0.0f, 1.0f)
    );
    float altBreath = std::clamp((altitudeM - 7200.0f) / 1800.0f, 0.0f, 0.45f);
    float breathAmt = std::clamp(std::max(exertion, altBreath), 0.0f, 1.0f);
    if (breathAmt > 0.04f && !wingsuit) {
        alSourcef(srcBreath_, AL_GAIN, breathAmt * 0.34f);
        alSourcef(srcBreath_, AL_PITCH, 0.85f + breathAmt * 0.55f);
    } else {
        alSourcef(srcBreath_, AL_GAIN, 0.0f);
    }
}

void AudioEngine::triggerFootstepAt(const glm::vec3& worldPos, SurfaceMaterial mat) {
    if (!initialized_ || !srcFootstep_) return;
    alSourceStop(srcFootstep_);
    uint32_t buf = (mat == SurfaceMaterial::Ice) ? bufFootstepIce_
                 : (mat == SurfaceMaterial::Rock) ? bufFootstepRock_ : bufFootstep_;
    alSourcei(srcFootstep_, AL_BUFFER, static_cast<ALint>(buf));
    alSource3f(srcFootstep_, AL_POSITION, worldPos.x, worldPos.y, worldPos.z);
    alSourcef(srcFootstep_, AL_GAIN, (mat == SurfaceMaterial::Ice) ? 0.60f : 0.52f);
    alSourcef(srcFootstep_, AL_PITCH, 0.90f + nextRandF() * 0.22f);
    alSourcePlay(srcFootstep_);
}

void AudioEngine::triggerO2Mask() {
    if (!initialized_ || !srcGear_ || !bufO2Mask_) return;
    alSourceStop(srcGear_);
    alSourcei(srcGear_, AL_BUFFER, static_cast<ALint>(bufO2Mask_));
    alSourcef(srcGear_, AL_GAIN, 0.72f);
    alSourcef(srcGear_, AL_PITCH, 0.96f + nextRandF() * 0.08f);
    alSourcePlay(srcGear_);
}

void AudioEngine::triggerThermos() {
    if (!initialized_ || !srcGear_ || !bufThermos_) return;
    alSourceStop(srcGear_);
    alSourcei(srcGear_, AL_BUFFER, static_cast<ALint>(bufThermos_));
    alSourcef(srcGear_, AL_GAIN, 0.68f);
    alSourcef(srcGear_, AL_PITCH, 0.96f + nextRandF() * 0.08f);
    alSourcePlay(srcGear_);
}

void AudioEngine::triggerIceAxeAt(const glm::vec3& worldPos) {
    if (!initialized_ || !srcIceAxe_) return;
    alSourceStop(srcIceAxe_);
    alSource3f(srcIceAxe_, AL_POSITION, worldPos.x, worldPos.y, worldPos.z);
    alSourcef(srcIceAxe_, AL_GAIN, 0.72f);
    alSourcef(srcIceAxe_, AL_PITCH, 0.94f + nextRandF() * 0.14f);
    alSourcePlay(srcIceAxe_);
}

void AudioEngine::triggerThunderAt(const glm::vec3& worldPos, bool useSoundDelay) {
    if (!initialized_ || !srcThunder_ || !bufThunder_) return;
    DelayedEvent ev;
    ev.worldPos = worldPos;
    ev.buffer = bufThunder_;
    ev.gain = 0.95f;
    ev.pitch = 0.85f + nextRandF() * 0.22f;
    ev.refDist = 180.0f;
    ev.maxDist = 4000.0f;
    ev.rolloff = 0.35f;
    ev.useThunderSrc = true;
    if (useSoundDelay) {
        float dist = glm::distance(listenerPos_, worldPos);
        ev.remainingSec = std::clamp(dist / 331.3f, 0.0f, 10.0f);
        if (ev.remainingSec > 0.05f && delayedEvents_.size() < 16) {
            delayedEvents_.push_back(ev);
            return;
        }
    }
    playEventNow(ev);
}

void AudioEngine::triggerGlacierCrackAt(const glm::vec3& worldPos) {
    if (!initialized_ || !bufGlacierCrack_) return;
    DelayedEvent ev;
    ev.worldPos = worldPos;
    ev.buffer = bufGlacierCrack_;
    ev.gain = 0.82f;
    ev.pitch = 0.88f + nextRandF() * 0.24f;
    ev.refDist = 120.0f;
    ev.maxDist = 3200.0f;
    ev.rolloff = 0.45f;
    float dist = glm::distance(listenerPos_, worldPos);
    ev.remainingSec = std::clamp(dist / 331.3f, 0.0f, 10.0f);
    if (ev.remainingSec > 0.05f && delayedEvents_.size() < 16) {
        delayedEvents_.push_back(ev);
    } else {
        playEventNow(ev);
    }
}

void AudioEngine::triggerAvalancheAt(const glm::vec3& worldPos) {
    if (!initialized_ || !bufAvalanche_) return;
    DelayedEvent ev;
    ev.worldPos = worldPos;
    ev.buffer = bufAvalanche_;
    ev.gain = 0.92f;
    ev.pitch = 0.86f + nextRandF() * 0.22f;
    ev.refDist = 180.0f;
    ev.maxDist = 4200.0f;
    ev.rolloff = 0.38f;
    float dist = glm::distance(listenerPos_, worldPos);
    ev.remainingSec = std::clamp(dist / 331.3f, 0.0f, 12.0f);
    if (ev.remainingSec > 0.05f && delayedEvents_.size() < 16) {
        delayedEvents_.push_back(ev);
    } else {
        playEventNow(ev);
    }
}

void AudioEngine::triggerRadioClick() {
    if (!initialized_ || !srcGear_ || !bufRadioClick_) return;
    alSourceStop(srcGear_);
    alSourcei(srcGear_, AL_BUFFER, static_cast<ALint>(bufRadioClick_));
    alSourcef(srcGear_, AL_GAIN, 0.65f);
    alSourcef(srcGear_, AL_PITCH, 0.98f + nextRandF() * 0.04f);
    alSourcePlay(srcGear_);
}

void AudioEngine::triggerTentZipper() {
    if (!initialized_ || !srcGear_ || !bufTentZipper_) return;
    alSourceStop(srcGear_);
    alSourcei(srcGear_, AL_BUFFER, static_cast<ALint>(bufTentZipper_));
    alSourcef(srcGear_, AL_GAIN, 0.72f);
    alSourcef(srcGear_, AL_PITCH, 0.94f + nextRandF() * 0.12f);
    alSourcePlay(srcGear_);
}

void AudioEngine::triggerHeadlampClick() {
    if (!initialized_ || !srcGear_ || !bufHeadlampClick_) return;
    alSourceStop(srcGear_);
    alSourcei(srcGear_, AL_BUFFER, static_cast<ALint>(bufHeadlampClick_));
    alSourcef(srcGear_, AL_GAIN, 0.65f);
    alSourcef(srcGear_, AL_PITCH, 0.96f + nextRandF() * 0.08f);
    alSourcePlay(srcGear_);
}

void AudioEngine::triggerFlareIgnite(const glm::vec3& worldPos) {
    if (!initialized_ || !bufFlareIgnite_) return;
    DelayedEvent ev;
    ev.worldPos = worldPos;
    ev.buffer = bufFlareIgnite_;
    ev.gain = 0.85f;
    ev.pitch = 0.95f + nextRandF() * 0.10f;
    ev.refDist = 8.0f;
    ev.maxDist = 180.0f;
    ev.rolloff = 0.85f;
    playEventNow(ev);
}

void AudioEngine::triggerBirdCallAt(const glm::vec3& worldPos, const glm::vec3& velocityMs, bool isVulture) {
    if (!initialized_ || !srcBird_) return;
    uint32_t buf = isVulture ? bufVultureCall_ : bufChoughCall_;
    if (!buf) return;
    ALint state = AL_STOPPED;
    alGetSourcei(srcBird_, AL_SOURCE_STATE, &state);
    if (state == AL_PLAYING) return; // Don't cut off an active bird cry mid-syllable
    alSourcei(srcBird_, AL_BUFFER, static_cast<ALint>(buf));
    alSource3f(srcBird_, AL_POSITION, worldPos.x, worldPos.y, worldPos.z);
    alSource3f(srcBird_, AL_VELOCITY, velocityMs.x, velocityMs.y, velocityMs.z);
    alSourcef(srcBird_, AL_REFERENCE_DISTANCE, isVulture ? 55.0f : 28.0f);
    alSourcef(srcBird_, AL_MAX_DISTANCE, isVulture ? 750.0f : 420.0f);
    alSourcef(srcBird_, AL_ROLLOFF_FACTOR, isVulture ? 0.55f : 0.72f);
    float tentCut = 1.0f - tentShelter_ * 0.78f;
    alSourcef(srcBird_, AL_GAIN, (isVulture ? 0.58f : 0.48f) * tentCut);
    alSourcef(srcBird_, AL_PITCH, (isVulture ? 0.90f : 0.92f) + nextRandF() * 0.18f);
    alSourcePlay(srcBird_);
}

void AudioEngine::triggerFootstep() {
    triggerFootstepAt(listenerPos_ + glm::vec3(0.0f, -1.6f, 0.0f));
}

void AudioEngine::triggerIceAxe() {
    triggerIceAxeAt(listenerPos_ + glm::vec3(0.0f, -0.4f, 0.0f));
}

void AudioEngine::triggerThunder() {
    triggerThunderAt(listenerPos_ + glm::vec3(120.0f, 80.0f, 60.0f));
}

// RFE 0.5.5: Crisp metallic tent entrance zipper zip + nylon fabric rustle ([E] at tent door)
std::vector<int16_t> synthTentZipper(uint32_t seed) {
    const int n = static_cast<int>(kSampleRate * 0.48f);
    std::vector<float> buf(n, 0.0f);
    float lp = 0.0f;
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float nz = xorshiftNoise(seed);
        lp += 0.35f * (nz - lp);
        // Rapid rising zipper-tooth modulation (75 Hz -> 145 Hz) + crisp metallic resonance
        float toothRate = 75.0f + 140.0f * (t / 0.48f);
        float teeth = 0.5f + 0.5f * std::sin(kTwoPi * toothRate * t);
        float env = std::min(1.0f, t / 0.04f) * std::min(1.0f, (0.48f - t) / 0.08f);
        float metal = std::sin(kTwoPi * 3150.0f * t) * 0.18f + (nz - lp) * 0.72f;
        buf[i] = std::clamp(metal * teeth * env * 0.85f, -0.95f, 0.95f);
    }
    return toPcm16(buf);
}

// RFE 0.5.7: Gentle cozy pressurized butane camp stove hiss (loops softly inside expedition tents)
std::vector<int16_t> synthStoveHiss(uint32_t seed) {
    constexpr int kFade = 2205;
    const int n = kSampleRate * 4 + kFade;
    std::vector<float> buf(n, 0.0f);
    float lp1 = 0.0f, lp2 = 0.0f;
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float nz = xorshiftNoise(seed);
        lp1 += 0.24f * (nz - lp1);
        lp2 += 0.03f * (nz - lp2);
        float hiss = (lp1 - lp2) * 0.55f + lp2 * 0.45f;
        float gentleBurn = 0.90f + 0.10f * std::sin(kTwoPi * t * 1.5f);
        buf[i] = std::clamp(hiss * gentleBurn * 0.42f, -0.95f, 0.95f);
    }
    crossfadeLoop(buf, kFade);
    return toPcm16(buf);
}

// RFE 0.6.1: Crisp tactile headlamp switch click ([X])
std::vector<int16_t> synthHeadlampClick(uint32_t seed) {
    const int n = static_cast<int>(kSampleRate * 0.09f);
    std::vector<float> buf(n, 0.0f);
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float nz = xorshiftNoise(seed);
        float snap = std::sin(kTwoPi * 2650.0f * t) * std::exp(-t * 110.0f) * 0.55f
                   + nz * std::exp(-t * 140.0f) * 0.45f;
        float latch = (t > 0.025f) ? std::sin(kTwoPi * 1950.0f * (t - 0.025f)) * std::exp(-(t - 0.025f) * 95.0f) * 0.35f : 0.0f;
        buf[i] = std::clamp(snap + latch, -0.95f, 0.95f);
    }
    return toPcm16(buf);
}

// RFE 0.6.1: Pyrotechnic rescue flare strike pop + fierce magnesium sizzle ([J])
std::vector<int16_t> synthFlareIgnite(uint32_t seed) {
    const int n = static_cast<int>(kSampleRate * 2.2f);
    std::vector<float> buf(n, 0.0f);
    float lp = 0.0f;
    for (int i = 0; i < n; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float nz = xorshiftNoise(seed);
        lp += 0.22f * (nz - lp);
        float pop = (nz * 0.8f + std::sin(kTwoPi * 240.0f * t) * 0.5f) * std::exp(-t * 38.0f);
        float sizzleEnv = std::min(1.0f, t / 0.06f) * std::exp(-std::max(0.0f, t - 0.35f) * 1.15f);
        float crackle = ((seed & 0x3Fu) == 0u) ? nz * 0.55f : 0.0f;
        float burn = ((nz - lp) * 0.68f + lp * 0.35f + crackle) * sizzleEnv;
        buf[i] = std::clamp(pop * 0.85f + burn * 0.72f, -0.96f, 0.96f);
    }
    return toPcm16(buf);
}

} // namespace rfe

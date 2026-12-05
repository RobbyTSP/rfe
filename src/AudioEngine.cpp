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

bool loadEfxFunctions() {
    pAlGenEffects     = reinterpret_cast<LPALGENEFFECTS>(alGetProcAddress("alGenEffects"));
    pAlDeleteEffects  = reinterpret_cast<LPALDELETEEFFECTS>(alGetProcAddress("alDeleteEffects"));
    pAlEffecti        = reinterpret_cast<LPALEFFECTI>(alGetProcAddress("alEffecti"));
    pAlEffectf        = reinterpret_cast<LPALEFFECTF>(alGetProcAddress("alEffectf"));
    pAlGenAuxSlots    = reinterpret_cast<LPALGENAUXILIARYEFFECTSLOTS>(alGetProcAddress("alGenAuxiliaryEffectSlots"));
    pAlDeleteAuxSlots = reinterpret_cast<LPALDELETEAUXILIARYEFFECTSLOTS>(alGetProcAddress("alDeleteAuxiliaryEffectSlots"));
    pAlAuxSloti       = reinterpret_cast<LPALAUXILIARYEFFECTSLOTI>(alGetProcAddress("alAuxiliaryEffectSloti"));
    pAlAuxSlotf       = reinterpret_cast<LPALAUXILIARYEFFECTSLOTF>(alGetProcAddress("alAuxiliaryEffectSlotf"));
    return pAlGenEffects && pAlDeleteEffects && pAlEffecti && pAlEffectf
        && pAlGenAuxSlots && pAlDeleteAuxSlots && pAlAuxSloti && pAlAuxSlotf;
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

    // Synthesize all 8 procedural mono buffers for 3D spatialization
    bufWindLow_   = createMonoBuffer(synthWindLow(0x11223344u), kSampleRate);
    bufWindHowl_  = createMonoBuffer(synthWindHowl(0x55667788u), kSampleRate);
    bufRain_      = createMonoBuffer(synthRain(0x99AABBCCu), kSampleRate);
    bufTentFlap_  = createMonoBuffer(synthTentFlap(0xDDEEFF11u), kSampleRate);
    bufHeartbeat_ = createMonoBuffer(synthHeartbeat(), kSampleRate);
    bufFootstep_  = createMonoBuffer(synthFootstepSnow(0x2468ACE0u), kSampleRate);
    bufIceAxe_    = createMonoBuffer(synthIceAxe(0x13579BDFu), kSampleRate);
    bufThunder_   = createMonoBuffer(synthThunder(0xCAFEBABEu), kSampleRate);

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

                // Route 3D world sources into the Himalayan mountain reverb slot (heartbeat stays dry!)
                ALuint worldSrcs[] = {srcWind3D_, srcHowl3D_, srcFootstep_, srcIceAxe_, srcThunder_};
                for (ALuint s : worldSrcs) {
                    if (s) alSource3i(s, AL_AUXILIARY_SEND_FILTER, static_cast<ALint>(reverbSlot_), 0, AL_FILTER_NULL);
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
    clearCampEmitters();

    ALuint srcs[] = {srcWind3D_, srcHowl3D_, srcRain3D_, srcHeartbeat_, srcFootstep_, srcIceAxe_, srcThunder_};
    for (ALuint s : srcs) {
        if (s) {
            alSourceStop(s);
            if (efxActive_) {
                alSource3i(s, AL_AUXILIARY_SEND_FILTER, AL_EFFECTSLOT_NULL, 0, AL_FILTER_NULL);
            }
            alDeleteSources(1, &s);
        }
    }
    srcWind3D_ = srcHowl3D_ = srcRain3D_ = srcHeartbeat_ = srcFootstep_ = srcIceAxe_ = srcThunder_ = 0;

    if (efxActive_) {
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

    ALuint bufs[] = {bufWindLow_, bufWindHowl_, bufRain_, bufTentFlap_, bufHeartbeat_, bufFootstep_, bufIceAxe_, bufThunder_};
    for (ALuint b : bufs) {
        if (b) alDeleteBuffers(1, &b);
    }
    bufWindLow_ = bufWindHowl_ = bufRain_ = bufTentFlap_ = bufHeartbeat_ = bufFootstep_ = bufIceAxe_ = bufThunder_ = 0;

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
    if (efxActive_ && reverbSlot_) {
        alSource3i(s, AL_AUXILIARY_SEND_FILTER, static_cast<ALint>(reverbSlot_), 0, AL_FILTER_NULL);
    }
    alSourcePlay(s);
    campSources_.push_back(static_cast<uint32_t>(s));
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
    float slotGain    = 0.32f + valleyEnclosure_ * 0.58f;

    ALuint eff = static_cast<ALuint>(reverbEffect_);
    pAlEffectf(eff, AL_EAXREVERB_DECAY_TIME, decayTime);
    pAlEffectf(eff, AL_EAXREVERB_LATE_REVERB_GAIN, lateGain);
    pAlEffectf(eff, AL_EAXREVERB_LATE_REVERB_DELAY, lateDelay);
    pAlEffectf(eff, AL_EAXREVERB_REFLECTIONS_GAIN, reflGain);
    pAlAuxSloti(static_cast<ALuint>(reverbSlot_), AL_EFFECTSLOT_EFFECT, static_cast<ALint>(eff));
    pAlAuxSlotf(static_cast<ALuint>(reverbSlot_), AL_EFFECTSLOT_GAIN, slotGain);
}

void AudioEngine::clearCampEmitters() {
    for (uint32_t s : campSources_) {
        if (s) {
            alSourceStop(s);
            alDeleteSources(1, &s);
        }
    }
    campSources_.clear();
}

void AudioEngine::setState(float altitudeM, float speedMs, float oxygenPct, bool wingsuit,
                           float rainIntensity, float stormWindMs) {
    if (!initialized_) return;

    float stormNorm = std::clamp((stormWindMs - 6.0f) / 40.0f, 0.0f, 1.0f);
    float altFactor = std::clamp((altitudeM - 5200.0f) / 4500.0f, 0.0f, 1.0f);
    float speedFactor = std::clamp(speedMs / (wingsuit ? 65.0f : 12.0f), 0.0f, 1.5f);

    // Position 3D katabatic wind upwind (-X/-Z diagonal) & match listenerVel_ (no fake Doppler wobble on ambient wind!)
    glm::vec3 upwind = listenerPos_ + glm::vec3(-12.0f, 3.0f, -6.5f);
    alSource3f(srcWind3D_, AL_POSITION, upwind.x, upwind.y, upwind.z);
    alSource3f(srcWind3D_, AL_VELOCITY, listenerVel_.x, listenerVel_.y, listenerVel_.z);
    float windGain = std::clamp(0.08f + 0.12f * altFactor + 0.48f * stormNorm + (wingsuit ? 0.38f * speedFactor : 0.03f * speedFactor), 0.05f, 0.90f);
    alSourcef(srcWind3D_, AL_GAIN, windGain);
    alSourcef(srcWind3D_, AL_PITCH, std::clamp(0.88f + 0.25f * stormNorm + (wingsuit ? 0.35f * speedFactor : 0.0f), 0.80f, 1.65f));

    glm::vec3 ridgeHowl = listenerPos_ + glm::vec3(-9.0f, 5.5f, -5.0f);
    alSource3f(srcHowl3D_, AL_POSITION, ridgeHowl.x, ridgeHowl.y, ridgeHowl.z);
    alSource3f(srcHowl3D_, AL_VELOCITY, listenerVel_.x, listenerVel_.y, listenerVel_.z);
    float howlGain = std::clamp(stormNorm * 0.48f + (wingsuit ? 0.42f * speedFactor : 0.0f), 0.0f, 0.72f);
    alSourcef(srcHowl3D_, AL_GAIN, howlGain);
    alSourcef(srcHowl3D_, AL_PITCH, std::clamp(0.92f + 0.35f * speedFactor + stormNorm * 0.28f, 0.85f, 1.85f));

    glm::vec3 rainPos = listenerPos_ + glm::vec3(0.0f, 6.0f, 0.0f);
    alSource3f(srcRain3D_, AL_POSITION, rainPos.x, rainPos.y, rainPos.z);
    alSource3f(srcRain3D_, AL_VELOCITY, listenerVel_.x, listenerVel_.y, listenerVel_.z);
    alSourcef(srcRain3D_, AL_GAIN, std::clamp(rainIntensity * 0.50f, 0.0f, 0.72f));

    // Gentle nylon breeze in CLEAR weather, rising naturally during storms/blizzards
    float tentGain = std::clamp(0.04f + stormNorm * 0.42f, 0.04f, 0.50f);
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
}

void AudioEngine::triggerFootstepAt(const glm::vec3& worldPos) {
    if (!initialized_ || !srcFootstep_) return;
    alSourceStop(srcFootstep_);
    alSource3f(srcFootstep_, AL_POSITION, worldPos.x, worldPos.y, worldPos.z);
    alSourcef(srcFootstep_, AL_GAIN, 0.55f);
    alSourcef(srcFootstep_, AL_PITCH, 0.90f + nextRandF() * 0.22f);
    alSourcePlay(srcFootstep_);
}

void AudioEngine::triggerIceAxeAt(const glm::vec3& worldPos) {
    if (!initialized_ || !srcIceAxe_) return;
    alSourceStop(srcIceAxe_);
    alSource3f(srcIceAxe_, AL_POSITION, worldPos.x, worldPos.y, worldPos.z);
    alSourcef(srcIceAxe_, AL_GAIN, 0.72f);
    alSourcef(srcIceAxe_, AL_PITCH, 0.94f + nextRandF() * 0.14f);
    alSourcePlay(srcIceAxe_);
}

void AudioEngine::triggerThunderAt(const glm::vec3& worldPos) {
    if (!initialized_ || !srcThunder_) return;
    alSourceStop(srcThunder_);
    alSource3f(srcThunder_, AL_POSITION, worldPos.x, worldPos.y, worldPos.z);
    alSourcef(srcThunder_, AL_GAIN, 0.95f);
    alSourcef(srcThunder_, AL_PITCH, 0.85f + nextRandF() * 0.22f);
    alSourcePlay(srcThunder_);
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

} // namespace rfe

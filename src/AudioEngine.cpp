#include "rfe/AudioEngine.hpp"
#include <SDL2/SDL.h>
#include <algorithm>
#include <cmath>

namespace rfe {
namespace {
constexpr float kSampleRate = 44100.0f;
constexpr float kTwoPi = 6.28318530718f;
}

AudioEngine::~AudioEngine() { shutdown(); }

bool AudioEngine::init() {
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) < 0) return false;
    SDL_AudioSpec want{};
    want.freq = static_cast<int>(kSampleRate);
    want.format = AUDIO_F32SYS;
    want.channels = 2;
    want.samples = 512;
    want.callback = &AudioEngine::audioCallback;
    want.userdata = this;

    deviceId_ = SDL_OpenAudioDevice(nullptr, 0, &want, nullptr, 0);
    if (deviceId_ == 0) return false;
    SDL_PauseAudioDevice(deviceId_, 0);
    return true;
}

void AudioEngine::shutdown() {
    if (deviceId_ != 0) {
        SDL_CloseAudioDevice(deviceId_);
        deviceId_ = 0;
    }
}

void AudioEngine::setState(float altitudeM, float speedMs, float oxygenPct, bool wingsuit) {
    altitude_.store(altitudeM, std::memory_order_relaxed);
    speed_.store(speedMs, std::memory_order_relaxed);
    oxygen_.store(oxygenPct, std::memory_order_relaxed);
    wingsuit_.store(wingsuit, std::memory_order_relaxed);
}

void AudioEngine::triggerFootstep() { footstepEnv_.store(1.0f, std::memory_order_relaxed); }
void AudioEngine::triggerIceAxe() { iceAxeEnv_.store(1.0f, std::memory_order_relaxed); }

void AudioEngine::audioCallback(void* userdata, uint8_t* stream, int len) {
    auto* self = static_cast<AudioEngine*>(userdata);
    self->generate(reinterpret_cast<float*>(stream), len / (2 * static_cast<int>(sizeof(float))));
}

void AudioEngine::generate(float* out, int frames) {
    float alt = altitude_.load(std::memory_order_relaxed);
    float spd = speed_.load(std::memory_order_relaxed);
    float oxy = oxygen_.load(std::memory_order_relaxed);
    bool wing = wingsuit_.load(std::memory_order_relaxed);

    float altFactor = std::clamp((alt - 4500.0f) / 4500.0f, 0.1f, 1.0f);
    float speedFactor = std::clamp(spd / (wing ? 65.0f : 12.0f), 0.0f, 1.5f);

    float footEnv = footstepEnv_.exchange(0.0f, std::memory_order_relaxed);
    static float sFootEnv = 0.0f;
    if (footEnv > 0.0f) sFootEnv = footEnv;

    float axeEnv = iceAxeEnv_.exchange(0.0f, std::memory_order_relaxed);
    static float sAxeEnv = 0.0f;
    if (axeEnv > 0.0f) { sAxeEnv = axeEnv; axePhase_ = 0.0f; }

    for (int i = 0; i < frames; ++i) {
        rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5;
        float noise = (static_cast<float>(rng_ & 0xFFFF) / 32767.5f) - 1.0f;

        gustPhase_ += kTwoPi * 0.14f / kSampleRate;
        if (gustPhase_ > kTwoPi) gustPhase_ -= kTwoPi;
        float gust = 0.65f + 0.35f * std::sin(gustPhase_) + 0.15f * std::sin(gustPhase_ * 2.3f);

        float cutoff = std::clamp(0.02f + 0.06f * altFactor + 0.14f * speedFactor, 0.02f, 0.35f);
        lpWind_ += cutoff * (noise - lpWind_);

        float fCenter = 0.045f + 0.025f * gust + (wing ? 0.04f : 0.0f);
        bpWind1_ += fCenter * (noise * 0.35f - bpWind2_ - 0.18f * bpWind1_);
        bpWind2_ += fCenter * bpWind1_;

        float windGain = (0.10f + 0.18f * altFactor) * gust + (wing ? 0.28f * speedFactor : 0.03f * speedFactor);
        float windSample = (lpWind_ * 0.85f + bpWind1_ * 0.45f) * windGain;

        float footSample = 0.0f;
        if (sFootEnv > 0.001f) { footSample = noise * sFootEnv * 0.28f; sFootEnv *= 0.9991f; }

        float axeSample = 0.0f;
        if (sAxeEnv > 0.001f) {
            axePhase_ += kTwoPi * 1680.0f / kSampleRate;
            float ring = std::sin(axePhase_) * 0.6f + std::sin(axePhase_ * 2.41f) * 0.4f;
            axeSample = (ring + noise * 0.25f) * sAxeEnv * 0.24f;
            sAxeEnv *= 0.9994f;
        }

        float heartSample = 0.0f;
        if (oxy < 65.0f) {
            float bpm = 75.0f + (65.0f - oxy) * 1.4f;
            heartPhase_ += (bpm / 60.0f) / kSampleRate;
            if (heartPhase_ >= 1.0f) heartPhase_ -= 1.0f;
            float lub = std::exp(-std::pow((heartPhase_ - 0.10f) * 28.0f, 2.0f));
            float dub = std::exp(-std::pow((heartPhase_ - 0.26f) * 32.0f, 2.0f)) * 0.7f;
            float intensity = std::clamp((65.0f - oxy) / 45.0f, 0.0f, 1.0f);
            heartSample = std::sin(heartPhase_ * kTwoPi * 48.0f) * (lub + dub) * intensity * 0.28f;
        }

        out[i * 2 + 0] = std::clamp(windSample + footSample + axeSample + heartSample, -0.9f, 0.9f);
        out[i * 2 + 1] = std::clamp(windSample * 0.96f + footSample + axeSample + heartSample, -0.9f, 0.9f);
    }
}

} // namespace rfe

#include "rfe/AudioEngine.hpp"
#include "rfe/Logger.hpp"
#include <alsa/asoundlib.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace rfe {
namespace {
constexpr float kSampleRate = 44100.0f;
constexpr float kTwoPi = 6.28318530718f;
}

AudioEngine::~AudioEngine() { shutdown(); }

bool AudioEngine::init() {
    shutdown();
    activeFootEnv_ = 0.0f;
    activeAxeEnv_ = 0.0f;
    activeThunderEnv_ = 0.0f;
    snd_pcm_t* pcm = nullptr;
    if (snd_pcm_open(&pcm, "default", SND_PCM_STREAM_PLAYBACK, 0) < 0) {
        RFE_LOG("Audio", "ALSA default device unavailable (running silent)");
        return false;
    }
    if (snd_pcm_set_params(pcm,
                           SND_PCM_FORMAT_FLOAT_LE,
                           SND_PCM_ACCESS_RW_INTERLEAVED,
                           2,
                           static_cast<unsigned int>(kSampleRate),
                           1,
                           25000) < 0) {
        snd_pcm_close(pcm);
        RFE_LOG("Audio", "ALSA set_params failed (running silent)");
        return false;
    }
    pcmHandle_ = pcm;
    running_.store(true, std::memory_order_release);
    audioThread_ = std::thread(&AudioEngine::audioLoop, this);
    RFE_LOG("Audio", "Native ALSA 44.1 kHz stereo procedural audio initialized");
    return true;
}

void AudioEngine::shutdown() {
    running_.store(false, std::memory_order_release);
    if (audioThread_.joinable()) {
        audioThread_.join();
    }
    if (pcmHandle_) {
        auto* pcm = static_cast<snd_pcm_t*>(pcmHandle_);
        snd_pcm_drop(pcm);
        snd_pcm_close(pcm);
        pcmHandle_ = nullptr;
    }
}

void AudioEngine::setState(float altitudeM, float speedMs, float oxygenPct, bool wingsuit,
                           float rainIntensity, float stormWindMs) {
    altitude_.store(altitudeM, std::memory_order_relaxed);
    speed_.store(speedMs, std::memory_order_relaxed);
    oxygen_.store(oxygenPct, std::memory_order_relaxed);
    wingsuit_.store(wingsuit, std::memory_order_relaxed);
    rainIntensity_.store(rainIntensity, std::memory_order_relaxed);
    stormWind_.store(stormWindMs, std::memory_order_relaxed);
}

void AudioEngine::triggerFootstep() { footstepEnv_.store(1.0f, std::memory_order_relaxed); }
void AudioEngine::triggerIceAxe() { iceAxeEnv_.store(1.0f, std::memory_order_relaxed); }
void AudioEngine::triggerThunder() { thunderEnv_.store(1.0f, std::memory_order_relaxed); }

void AudioEngine::audioLoop() {
    auto* pcm = static_cast<snd_pcm_t*>(pcmHandle_);
    constexpr int kPeriodFrames = 512;
    std::vector<float> buf(kPeriodFrames * 2, 0.0f);
    while (running_.load(std::memory_order_acquire)) {
        generate(buf.data(), kPeriodFrames);
        snd_pcm_sframes_t written = snd_pcm_writei(pcm, buf.data(), kPeriodFrames);
        if (written < 0) {
            if (snd_pcm_recover(pcm, static_cast<int>(written), 1) < 0) {
                RFE_LOG("Audio", "ALSA unrecoverable error (%ld), stopping audio thread", written);
                break;
            }
        }
    }
}

void AudioEngine::generate(float* out, int frames) {
    float alt = altitude_.load(std::memory_order_relaxed);
    float spd = speed_.load(std::memory_order_relaxed);
    float oxy = oxygen_.load(std::memory_order_relaxed);
    bool wing = wingsuit_.load(std::memory_order_relaxed);
    float rain = rainIntensity_.load(std::memory_order_relaxed);
    float stormW = stormWind_.load(std::memory_order_relaxed);

    float altFactor = std::clamp((alt - 4500.0f) / 4500.0f + (stormW / 45.0f), 0.1f, 1.8f);
    float speedFactor = std::clamp(spd / (wing ? 65.0f : 12.0f), 0.0f, 1.5f);

    float footEnv = footstepEnv_.exchange(0.0f, std::memory_order_relaxed);
    if (footEnv > 0.0f) activeFootEnv_ = footEnv;

    float axeEnv = iceAxeEnv_.exchange(0.0f, std::memory_order_relaxed);
    if (axeEnv > 0.0f) { activeAxeEnv_ = axeEnv; axePhase_ = 0.0f; }

    float thEnv = thunderEnv_.exchange(0.0f, std::memory_order_relaxed);
    if (thEnv > 0.0f) activeThunderEnv_ = thEnv;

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
        if (activeFootEnv_ > 0.001f) { footSample = noise * activeFootEnv_ * 0.28f; activeFootEnv_ *= 0.9991f; }

        float axeSample = 0.0f;
        if (activeAxeEnv_ > 0.001f) {
            axePhase_ += kTwoPi * 1680.0f / kSampleRate;
            float ring = std::sin(axePhase_) * 0.6f + std::sin(axePhase_ * 2.41f) * 0.4f;
            axeSample = (ring + noise * 0.25f) * activeAxeEnv_ * 0.24f;
            activeAxeEnv_ *= 0.9994f;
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

        // Rain patter (high-passed hiss + droplet pops)
        float rainSample = 0.0f;
        if (rain > 0.01f) {
            lpRain_ += 0.25f * (noise - lpRain_);
            float hpRain = noise - lpRain_;
            float drop = ((rng_ & 0x3FFu) == 0u) ? 0.45f : 0.0f;
            rainSample = (hpRain * 0.22f + drop) * std::min(rain, 1.4f);
        }

        // Rolling sub-bass thunderclap
        float thunderSample = 0.0f;
        if (activeThunderEnv_ > 0.002f) {
            lpThunder_ += 0.0065f * (noise - lpThunder_);
            thunderSample = lpThunder_ * activeThunderEnv_ * 1.85f;
            activeThunderEnv_ *= 0.999935f;
        }

        out[i * 2 + 0] = std::clamp(windSample + footSample + axeSample + heartSample + rainSample + thunderSample, -0.92f, 0.92f);
        out[i * 2 + 1] = std::clamp(windSample * 0.96f + footSample + axeSample + heartSample + rainSample * 0.94f + thunderSample, -0.92f, 0.92f);
    }
}

} // namespace rfe

#pragma once
#include <atomic>
#include <cstdint>
#include <thread>

namespace rfe {

class AudioEngine {
public:
    AudioEngine() = default;
    ~AudioEngine();

    bool init();
    void shutdown();

    void setState(float altitudeM, float speedMs, float oxygenPct, bool wingsuit,
                  float rainIntensity = 0.0f, float stormWindMs = 6.0f);
    void triggerFootstep();
    void triggerIceAxe();
    void triggerThunder();

private:
    void* pcmHandle_ = nullptr;
    std::atomic<bool> running_{false};
    std::thread audioThread_;
    std::atomic<float> altitude_{5364.0f};
    std::atomic<float> speed_{0.0f};
    std::atomic<float> oxygen_{100.0f};
    std::atomic<bool> wingsuit_{false};
    std::atomic<float> rainIntensity_{0.0f};
    std::atomic<float> stormWind_{6.0f};
    std::atomic<float> footstepEnv_{0.0f};
    std::atomic<float> iceAxeEnv_{0.0f};
    std::atomic<float> thunderEnv_{0.0f};

    uint32_t rng_ = 0x12345678u;
    float lpWind_ = 0.0f;
    float bpWind1_ = 0.0f;
    float bpWind2_ = 0.0f;
    float lpRain_ = 0.0f;
    float lpThunder_ = 0.0f;
    float gustPhase_ = 0.0f;
    float heartPhase_ = 0.0f;
    float axePhase_ = 0.0f;
    float activeFootEnv_ = 0.0f;
    float activeAxeEnv_ = 0.0f;
    float activeThunderEnv_ = 0.0f;

    void audioLoop();
    void generate(float* out, int frames);
};

} // namespace rfe

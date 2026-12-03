#pragma once
#include <atomic>
#include <cstdint>

namespace rfe {

class AudioEngine {
public:
    AudioEngine() = default;
    ~AudioEngine();

    bool init();
    void shutdown();

    void setState(float altitudeM, float speedMs, float oxygenPct, bool wingsuit);
    void triggerFootstep();
    void triggerIceAxe();

private:
    uint32_t deviceId_ = 0;
    std::atomic<float> altitude_{5364.0f};
    std::atomic<float> speed_{0.0f};
    std::atomic<float> oxygen_{100.0f};
    std::atomic<bool> wingsuit_{false};
    std::atomic<float> footstepEnv_{0.0f};
    std::atomic<float> iceAxeEnv_{0.0f};

    uint32_t rng_ = 0x12345678u;
    float lpWind_ = 0.0f;
    float bpWind1_ = 0.0f;
    float bpWind2_ = 0.0f;
    float gustPhase_ = 0.0f;
    float heartPhase_ = 0.0f;
    float axePhase_ = 0.0f;

    static void audioCallback(void* userdata, uint8_t* stream, int len);
    void generate(float* out, int frames);
};

} // namespace rfe

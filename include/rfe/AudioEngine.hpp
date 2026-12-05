#pragma once
#include <glm/glm.hpp>
#include <cstdint>
#include <vector>

namespace rfe {

enum class SurfaceMaterial : uint8_t {
    Snow = 0,
    Ice  = 1,
    Rock = 2
};

// RFE Beta 0.5.3: True 3D Spatial OpenAL Soft Audio Engine (HRTF + Doppler + EFX Reverb/Occlusion + Material & Gear SFX)
class AudioEngine {
public:
    AudioEngine() = default;
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    bool init();
    void shutdown();

    // Updates 3D OpenAL listener transform (HRTF orientation & Doppler velocity)
    void setListener(const glm::vec3& pos, const glm::vec3& vel,
                     const glm::vec3& forward, const glm::vec3& up);

    // Registers a persistent 3D spatial camp emitter (flapping expedition tents in wind)
    void registerCampEmitter(const glm::vec3& worldPos);
    void clearCampEmitters();

    // Updates continuous ambient & weather 3D audio sources
    void setState(float altitudeM, float speedMs, float oxygenPct, bool wingsuit,
                  float rainIntensity = 0.0f, float stormWindMs = 6.0f, float staminaPct = 100.0f);

    // RFE 0.5.2: Dynamic OpenAL EFX mountain reverb (0.0 = open ridge/summit, 1.0 = deep enclosed glacial valley)
    void setEnvironmentReverb(float valleyEnclosure);

    // RFE 0.5.3: 3D terrain sound occlusion (wind leeward sheltering + per-camp mountain occlusion)
    void setWindOcclusion(float occlusion01);
    void setCampOcclusion(size_t campIndex, float occlusion01);

    // 3D positional one-shot sound triggers
    void triggerFootstepAt(const glm::vec3& worldPos, SurfaceMaterial mat = SurfaceMaterial::Snow);
    void triggerIceAxeAt(const glm::vec3& worldPos);
    void triggerThunderAt(const glm::vec3& worldPos);
    void triggerO2Mask();
    void triggerThermos();

    // Convenience overloads (played at listener position)
    void triggerFootstep();
    void triggerIceAxe();
    void triggerThunder();

    bool isInitialized() const { return initialized_; }
    bool isHrtfActive() const { return hrtfActive_; }
    bool isEfxActive() const { return efxActive_; }
    float valleyEnclosure() const { return valleyEnclosure_; }
    float windOcclusion() const { return windOcclusion_; }
    size_t campEmitterCount() const { return campSources_.size(); }

private:
    void* device_ = nullptr;   // ALCdevice*
    void* context_ = nullptr;  // ALCcontext*
    bool initialized_ = false;
    bool hrtfActive_ = false;
    bool efxActive_ = false;
    float valleyEnclosure_ = 0.35f;
    float windOcclusion_ = 0.0f;
    uint32_t reverbEffect_ = 0;
    uint32_t reverbSlot_ = 0;
    uint32_t windFilter_ = 0;

    glm::vec3 listenerPos_{0.0f};
    glm::vec3 listenerVel_{0.0f};
    uint32_t rng_ = 0x9E3779B9u;

    // Procedural PCM OpenAL buffers
    uint32_t bufWindLow_ = 0;
    uint32_t bufWindHowl_ = 0;
    uint32_t bufRain_ = 0;
    uint32_t bufTentFlap_ = 0;
    uint32_t bufHeartbeat_ = 0;
    uint32_t bufBreath_ = 0;
    uint32_t bufFootstep_ = 0;
    uint32_t bufFootstepIce_ = 0;
    uint32_t bufFootstepRock_ = 0;
    uint32_t bufIceAxe_ = 0;
    uint32_t bufThunder_ = 0;
    uint32_t bufO2Mask_ = 0;
    uint32_t bufThermos_ = 0;

    // Continuous 3D / relative OpenAL sources
    uint32_t srcWind3D_ = 0;
    uint32_t srcHowl3D_ = 0;
    uint32_t srcRain3D_ = 0;
    uint32_t srcHeartbeat_ = 0;
    uint32_t srcBreath_ = 0;

    // One-shot 3D / gear sources
    uint32_t srcFootstep_ = 0;
    uint32_t srcIceAxe_ = 0;
    uint32_t srcThunder_ = 0;
    uint32_t srcGear_ = 0;

    // Persistent 3D world-space camp tent emitters + per-camp occlusion filters
    std::vector<uint32_t> campSources_;
    std::vector<uint32_t> campFilters_;

    float nextRandF();
    uint32_t createMonoBuffer(const std::vector<int16_t>& samples, int sampleRate);
};

} // namespace rfe

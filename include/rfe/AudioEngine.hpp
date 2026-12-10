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

// RFE Beta 0.5.4: True 3D Spatial OpenAL Soft Audio Engine (HRTF + Doppler + EFX Reverb/Occlusion + 331m/s Delayed Events & Beacons)
class AudioEngine {
public:
    AudioEngine() = default;
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    bool init();
    void shutdown();

    // RFE 0.5.4: Advances 331.3 m/s acoustic propagation queue (glacier cracks, avalanches, thunder)
    void update(float dt);

    // Updates 3D OpenAL listener transform (HRTF orientation & Doppler velocity)
    void setListener(const glm::vec3& pos, const glm::vec3& vel,
                     const glm::vec3& forward, const glm::vec3& up);

    // Registers a persistent 3D spatial camp emitter (flapping expedition tents + emergency radio beacon)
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

    // RFE 0.5.4: 3D emergency camp audio beacons (auto-active in whiteout/blizzard or manual [B] radio)
    void setCampBeaconIntensity(float intensity01);

    // RFE 0.5.7 & 0.5.9.2: Cozy tent interior acoustics (deep EFX low-pass on direct+reverb + gain cut + soft gas stove hiss)
    void setInsideTent(bool insideTent, bool flapClosed = true);

    // RFE 0.8.5: Live master gain control for In-Engine Debug-UI & settings
    void setMasterVolume(float volume01);
    float masterVolume() const { return masterVolume_; }

    // RFE 0.9.1: 3D Alpine Rescue Helicopter Rotor with real OpenAL Doppler velocity & mountain reverb
    void setHelicopterAudio(const glm::vec3& worldPos, const glm::vec3& velocityMs, bool active);

    // RFE 0.9.4: 3D Alpine Chough & Himalayan Bearded Vulture valley calls (with Doppler & EFX echo)
    void triggerBirdCallAt(const glm::vec3& worldPos, const glm::vec3& velocityMs, bool isVulture);

    // 3D positional one-shot sound triggers
    void triggerFootstepAt(const glm::vec3& worldPos, SurfaceMaterial mat = SurfaceMaterial::Snow);
    void triggerIceAxeAt(const glm::vec3& worldPos);
    void triggerThunderAt(const glm::vec3& worldPos, bool useSoundDelay = true);
    void triggerGlacierCrackAt(const glm::vec3& worldPos);
    void triggerAvalancheAt(const glm::vec3& worldPos);
    void triggerRadioClick();
    void triggerTentZipper();
    void triggerHeadlampClick();
    void triggerFlareIgnite(const glm::vec3& worldPos);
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
    float tentShelter() const { return tentShelter_; }
    float campBeaconIntensity() const { return campBeaconIntensity_; }
    size_t campEmitterCount() const { return campSources_.size(); }
    size_t pendingDelayedEvents() const { return delayedEvents_.size(); }

private:
    struct DelayedEvent {
        float remainingSec = 0.0f;
        glm::vec3 worldPos{0.0f};
        uint32_t buffer = 0;
        float gain = 1.0f;
        float pitch = 1.0f;
        float refDist = 120.0f;
        float maxDist = 4000.0f;
        float rolloff = 0.45f;
        bool useThunderSrc = false;
    };

    void* device_ = nullptr;   // ALCdevice*
    void* context_ = nullptr;  // ALCcontext*
    bool initialized_ = false;
    bool hrtfActive_ = false;
    bool efxActive_ = false;
    float valleyEnclosure_ = 0.35f;
    float windOcclusion_ = 0.0f;
    float tentShelter_ = 0.0f;
    bool insideTent_ = false;
    bool tentFlapClosed_ = true;
    float masterVolume_ = 1.0f;
    float campBeaconIntensity_ = 0.0f;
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
    uint32_t bufCampBeacon_ = 0;
    uint32_t bufHeartbeat_ = 0;
    uint32_t bufBreath_ = 0;
    uint32_t bufStoveHiss_ = 0;
    uint32_t bufFootstep_ = 0;
    uint32_t bufFootstepIce_ = 0;
    uint32_t bufFootstepRock_ = 0;
    uint32_t bufIceAxe_ = 0;
    uint32_t bufThunder_ = 0;
    uint32_t bufGlacierCrack_ = 0;
    uint32_t bufAvalanche_ = 0;
    uint32_t bufRadioClick_ = 0;
    uint32_t bufTentZipper_ = 0;
    uint32_t bufHeadlampClick_ = 0;
    uint32_t bufFlareIgnite_ = 0;
    uint32_t bufO2Mask_ = 0;
    uint32_t bufThermos_ = 0;
    uint32_t bufHeliRotor_ = 0;
    uint32_t bufChoughCall_ = 0;
    uint32_t bufVultureCall_ = 0;

    // Continuous 3D / relative OpenAL sources
    uint32_t srcWind3D_ = 0;
    uint32_t srcHowl3D_ = 0;
    uint32_t srcRain3D_ = 0;
    uint32_t srcHeartbeat_ = 0;
    uint32_t srcBreath_ = 0;
    uint32_t srcStoveHiss_ = 0;
    uint32_t srcHeliRotor_ = 0;

    // One-shot 3D / gear / environmental event sources
    uint32_t srcFootstep_ = 0;
    uint32_t srcIceAxe_ = 0;
    uint32_t srcThunder_ = 0;
    uint32_t srcEventA_ = 0;
    uint32_t srcEventB_ = 0;
    bool useEventB_ = false;
    uint32_t srcGear_ = 0;
    uint32_t srcBird_ = 0;

    // Persistent 3D world-space camp tent emitters + emergency beacons + per-camp occlusion filters
    std::vector<uint32_t> campSources_;
    std::vector<uint32_t> campBeaconSources_;
    std::vector<uint32_t> campFilters_;
    std::vector<DelayedEvent> delayedEvents_;

    float nextRandF();
    uint32_t createMonoBuffer(const std::vector<int16_t>& samples, int sampleRate);
    void playEventNow(const DelayedEvent& ev);
};

} // namespace rfe

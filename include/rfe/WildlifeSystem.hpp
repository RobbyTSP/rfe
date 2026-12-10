#pragma once
#include "rfe/Terrain.hpp"
#include "rfe/WeatherSystem.hpp"
#include <glm/glm.hpp>
#include <vector>
#include <cstdint>

namespace rfe {

// ============================================================================
// RFE Beta 0.9.4: Dynamic High-Altitude Wildlife & Soaring Himalayan Birds
//   - Yellow-billed Alpine Choughs (Alpendohlen / Schneekraehen) in agile flocks
//   - Himalayan Bearded Vultures (Bartgeier / Lammergeier) soaring on thermals
//   - Realistic thermal banking, flap-glide cycles, weather/night cliff roosting
//   - 3D positional bird call events for OpenAL Soft spatial valley echo
// ============================================================================
enum class BirdSpecies : uint8_t {
    AlpineChough = 0,
    HimalayanVulture = 1
};

struct BirdAgent {
    BirdSpecies species = BirdSpecies::AlpineChough;
    glm::vec3 pos{0.0f};
    glm::vec3 vel{0.0f};
    float yaw = 0.0f;           // radians, local +Z forward
    float pitch = 0.0f;         // radians, +pitch = nose down/up along climb
    float roll = 0.0f;          // radians, aerodynamic bank into thermal turn
    float wingPhase = 0.0f;
    float wingFlapAngle = 0.0f; // radians, applied symmetrically to left & right wings
    float scale = 1.0f;
    bool gliding = true;
    bool roosting = false;

    int thermalIdx = 0;
    float orbitAngle = 0.0f;
    float orbitRadius = 40.0f;
    float orbitDir = 1.0f;
    float orbitSpeed = 0.35f;
    float targetAgl = 35.0f;
    float flapBurstTimer = 0.0f;
    float callCooldown = 6.0f;
    float flockOffsetPhase = 0.0f;
    glm::vec3 roostPos{0.0f};
};

struct BirdCallEvent {
    BirdSpecies species = BirdSpecies::AlpineChough;
    glm::vec3 pos{0.0f};
    glm::vec3 vel{0.0f};
};

struct WildlifeStats {
    uint32_t totalBirds = 0;
    uint32_t choughCount = 0;
    uint32_t vultureCount = 0;
    uint32_t soaringCount = 0;
    uint32_t roostingCount = 0;
};

class WildlifeSystem {
public:
    WildlifeSystem() = default;
    ~WildlifeSystem() = default;

    // Populate thermal columns and spawn flocks of Alpine Choughs & Himalayan Vultures
    void init(const Terrain& terrain);

    // Advance thermal soaring, wingbeat kinematics, storm/night roosting & 3D call timers
    void update(float dt, const Terrain& terrain, const WeatherState& weather,
                double sunElevationY, const glm::vec3& observerPos);

    // Pop next queued 3D bird call event (for OpenAL Soft spatial playback)
    bool consumeCallEvent(BirdCallEvent& outEvent);

    const std::vector<BirdAgent>& birds() const { return birds_; }
    WildlifeStats stats() const { return stats_; }

private:
    struct ThermalColumn {
        glm::vec3 center{0.0f};
        float radius = 65.0f;
        float minAgl = 24.0f;
        float maxAgl = 95.0f;
    };

    std::vector<ThermalColumn> thermals_;
    std::vector<BirdAgent> birds_;
    std::vector<BirdCallEvent> pendingCalls_;
    WildlifeStats stats_{};
    uint32_t rng_ = 0x51F15E77u;

    float nextRand01();
};

} // namespace rfe

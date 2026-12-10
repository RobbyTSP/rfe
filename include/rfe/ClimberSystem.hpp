#pragma once
#include "rfe/Terrain.hpp"
#include "rfe/WeatherSystem.hpp"
#include <glm/glm.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace rfe {

// ============================================================================
// RFE Beta 0.9.0: NPC Alpinists & Sherpas AI + Rope Teams (Seilschaften)
//   - Multi-climber roped teams ascending the South Col / Summit route
//   - Autonomous storm shelter AI: retreats to nearest camp during blizzards
//   - Dynamic HDR headlamps active at dusk, night & in whiteout storms
// ============================================================================
enum class ClimberRole : uint8_t {
    SherpaGuide = 0,
    Alpinist = 1
};

enum class ClimberAIState : uint8_t {
    Ascending = 0,
    RestingAtCamp = 1,
    SeekingShelter = 2,
    ShelteredInCamp = 3,
    Descending = 4
};

struct NpcClimber {
    std::string name;
    ClimberRole role = ClimberRole::Alpinist;
    uint32_t teamId = 0;
    uint32_t memberIndex = 0; // 0 = lead Sherpa, 1..2 = roped teammates
    ClimberAIState state = ClimberAIState::Ascending;

    glm::vec3 pos{0.0f};
    float yaw = 0.0f;
    float stridePhase = 0.0f;
    float routeDistM = 0.0f;    // Position along cumulative Base Camp -> Summit route
    float targetDistM = 0.0f;
    float restTimerSec = 0.0f;
    bool headlampOn = false;
    glm::vec4 suitColor{0.92f, 0.22f, 0.14f, 1.0f};
};

struct ClimberRopeLink {
    glm::vec3 a{0.0f};
    glm::vec3 b{0.0f};
};

struct ClimberStats {
    uint32_t totalClimbers = 0;
    uint32_t teamCount = 0;
    uint32_t ascendingCount = 0;
    uint32_t shelteredCount = 0;
    uint32_t headlampsOn = 0;
};

class ClimberSystem {
public:
    ClimberSystem() = default;
    ~ClimberSystem() = default;

    // Build route polyline from terrain landmarks (Base Camp [5] -> Summit [0]) & spawn rope teams
    void init(const Terrain& terrain, uint32_t teamCount = 4);
    void clear();

    // Advance AI state machine, storm-shelter retreat, walking animation & headlamp logic
    void update(float dt, const Terrain& terrain, const WeatherState& weather, double sunElevationY);

    const std::vector<NpcClimber>& climbers() const { return climbers_; }
    const std::vector<ClimberRopeLink>& ropeLinks() const { return ropeLinks_; }
    ClimberStats stats() const;

    // Find nearest climber with active headlamp for subtle dynamic lighting
    bool nearestHeadlamp(const glm::vec3& refPos, float maxDist, glm::vec3& outPos) const;

private:
    struct RouteNode {
        glm::vec2 xz{0.0f};
        float cumDistM = 0.0f;
        bool isCamp = false;
    };

    glm::vec2 sampleRouteXZ(float distM, glm::vec2& outTangent) const;
    float nearestCampDistM(float distM) const;

    std::vector<RouteNode> route_;
    float totalRouteLenM_ = 0.0f;
    std::vector<NpcClimber> climbers_;
    std::vector<ClimberRopeLink> ropeLinks_;
};

} // namespace rfe

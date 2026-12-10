#pragma once
#include "rfe/Terrain.hpp"
#include "rfe/WeatherSystem.hpp"
#include <glm/glm.hpp>
#include <string>

namespace rfe {

// ============================================================================
// RFE Beta 0.9.1: 3D Alpine Rescue Helicopter & Dynamic Emergency Radio Events
//   - Patrols between Base Camp & Camp I; responds live to SOS Flares / Radio
//   - Real 3D velocity vector for OpenAL Soft rotor Doppler pitch-shift
//   - Dynamic sweeping searchlight spotlight illuminating the snow below
// ============================================================================
enum class HeliState : uint8_t {
    PatrolOrbit = 0,
    EmergencyApproach = 1,
    HoverSearch = 2,
    Departing = 3
};

struct RescueHelicopterState {
    bool active = false;
    HeliState state = HeliState::PatrolOrbit;
    glm::vec3 pos{0.0f};
    glm::vec3 vel{0.0f};
    float yaw = 0.0f;
    float pitch = 0.0f;
    float roll = 0.0f;
    float rotorAngle = 0.0f;
    float strobePhase = 0.0f;
    bool searchlightOn = false;
    glm::vec3 searchlightPos{0.0f};
    glm::vec3 searchlightGroundPos{0.0f};
    float stateTimer = 0.0f;
    std::string radioCallout;
};

class RescueHelicopter {
public:
    RescueHelicopter() = default;
    ~RescueHelicopter() = default;

    // Initialize valley patrol anchor around Base Camp [5] & Camp I [4]
    void init(const Terrain& terrain);

    // Divert rescue helicopter directly to an SOS flare, radio call or camp coordinates
    void dispatchTo(const glm::vec3& targetPos, const std::string& reason = "SOS DISTRESS");

    // Advance flight dynamics, banking roll/pitch, rotor spin, searchlight sweep & radio events
    void update(float dt, const Terrain& terrain, const WeatherState& weather, double sunElevationY);

    // Consume latest emergency radio dispatch banner for HUD display
    bool consumeRadioCallout(std::string& outBanner);

    const RescueHelicopterState& state() const { return state_; }
    static const char* stateName(HeliState s);

private:
    glm::vec3 baseCenter_{0.0f};
    glm::vec3 camp1Center_{0.0f};
    glm::vec3 emergencyTarget_{0.0f};
    float orbitAngle_ = 0.0f;
    float autoDispatchTimer_ = 45.0f;
    bool hasPendingBanner_ = false;
    RescueHelicopterState state_{};
};

} // namespace rfe

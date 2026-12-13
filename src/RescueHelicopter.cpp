#include "rfe/RescueHelicopter.hpp"
#include "rfe/Logger.hpp"
#include <algorithm>
#include <cmath>

namespace rfe {

const char* RescueHelicopter::stateName(HeliState s) {
    switch (s) {
        case HeliState::PatrolOrbit:       return "PATROL";
        case HeliState::EmergencyApproach: return "EN-ROUTE";
        case HeliState::HoverSearch:       return "HOVER-SEARCH";
        case HeliState::Departing:         return "DEPARTING";
    }
    return "PATROL";
}

void RescueHelicopter::init(const Terrain& terrain) {
    state_ = {};
    hasPendingBanner_ = false;
    orbitAngle_ = 0.35f;
    autoDispatchTimer_ = 55.0f;

    const auto& lms = terrain.landmarks();
    if (lms.size() < 6) {
        state_.active = false;
        return;
    }

    baseCenter_  = glm::vec3(lms[5].x, terrain.sampleMeshHeight(lms[5].x, lms[5].z), lms[5].z);
    camp1Center_ = glm::vec3(lms[4].x, terrain.sampleMeshHeight(lms[4].x, lms[4].z), lms[4].z);
    emergencyTarget_ = baseCenter_;

    float startX = baseCenter_.x + 190.0f;
    float startZ = baseCenter_.z + 110.0f;
    float startY = terrain.sampleMeshHeight(startX, startZ) + 68.0f;

    state_.active = true;
    state_.state = HeliState::PatrolOrbit;
    state_.pos = glm::vec3(startX, startY, startZ);
    state_.vel = glm::vec3(0.0f);
    state_.yaw = 0.0f;
    RFE_LOG("RescueHeli", "Alpine Rescue Chopper 'SHERPA-1' patrolling %s Base Camp <-> Camp I", terrain.mountainName());
}

void RescueHelicopter::dispatchTo(const glm::vec3& targetPos, const std::string& reason) {
    if (!state_.active) return;
    emergencyTarget_ = targetPos;
    state_.state = HeliState::EmergencyApproach;
    state_.stateTimer = 0.0f;
    state_.radioCallout = "VHF 121.5MHz: RESCUE CHOPPER 'SHERPA-1' DISPATCHED (" + reason + ")";
    hasPendingBanner_ = true;
    RFE_LOG("RescueHeli", "Dispatched 'SHERPA-1' to (%.0f, %.0f, %.0f) [%s]",
            targetPos.x, targetPos.y, targetPos.z, reason.c_str());
}

bool RescueHelicopter::consumeRadioCallout(std::string& outBanner) {
    if (!hasPendingBanner_) return false;
    outBanner = state_.radioCallout;
    hasPendingBanner_ = false;
    return true;
}

void RescueHelicopter::update(float dt, const Terrain& terrain, const WeatherState& weather, double sunElevationY) {
    if (!state_.active) return;
    if (!std::isfinite(dt) || dt <= 0.0f) return;
    dt = std::min(dt, 0.25f);

    state_.rotorAngle = std::fmod(state_.rotorAngle + dt * 29.5f, 6.2831853f);
    state_.strobePhase = std::fmod(state_.strobePhase + dt * 2.8f, 1.0f);
    state_.stateTimer += dt;

    // Periodic ambient emergency radio rescue dispatch between Base Camp and Camp I
    if (state_.state == HeliState::PatrolOrbit) {
        autoDispatchTimer_ -= dt;
        if (autoDispatchTimer_ <= 0.0f) {
            autoDispatchTimer_ = 85.0f;
            glm::vec3 campTarget = (std::fmod(orbitAngle_, 2.0f) > 1.0f) ? camp1Center_ : baseCenter_;
            dispatchTo(campTarget, "CAMP EVAC PATROL");
        }
    }

    // Compute target 3D waypoint based on flight state
    glm::vec3 targetPos = state_.pos;
    float desiredSpeed = 24.0f;

    if (state_.state == HeliState::PatrolOrbit) {
        orbitAngle_ += dt * 0.14f;
        glm::vec3 mid = 0.68f * baseCenter_ + 0.32f * camp1Center_;
        float rx = 240.0f;
        float rz = 195.0f;
        float tx = mid.x + std::cos(orbitAngle_) * rx;
        float tz = mid.z + std::sin(orbitAngle_) * rz;
        float groundY = terrain.sampleMeshHeight(tx, tz);
        targetPos = glm::vec3(tx, groundY + 62.0f, tz);
        desiredSpeed = 26.0f;
    } else if (state_.state == HeliState::EmergencyApproach) {
        float groundY = terrain.sampleMeshHeight(emergencyTarget_.x, emergencyTarget_.z);
        targetPos = glm::vec3(emergencyTarget_.x, groundY + 38.0f, emergencyTarget_.z);
        desiredSpeed = 34.0f;
        if (glm::distance(glm::vec2(state_.pos.x, state_.pos.z), glm::vec2(targetPos.x, targetPos.z)) < 22.0f) {
            state_.state = HeliState::HoverSearch;
            state_.stateTimer = 0.0f;
            state_.radioCallout = "SHERPA-1 ON STATION — SEARCHLIGHT SCANNING AREA";
            hasPendingBanner_ = true;
        }
    } else if (state_.state == HeliState::HoverSearch) {
        float hoverAngle = state_.stateTimer * 0.45f;
        float tx = emergencyTarget_.x + std::cos(hoverAngle) * 18.0f;
        float tz = emergencyTarget_.z + std::sin(hoverAngle) * 18.0f;
        float groundY = terrain.sampleMeshHeight(tx, tz);
        targetPos = glm::vec3(tx, groundY + 34.0f + std::sin(state_.stateTimer * 1.4f) * 2.0f, tz);
        desiredSpeed = 10.0f;
        if (state_.stateTimer > 22.0f) {
            state_.state = HeliState::Departing;
            state_.stateTimer = 0.0f;
            state_.radioCallout = "SHERPA-1 RETURNING TO VALLEY PATROL ORBIT";
            hasPendingBanner_ = true;
        }
    } else if (state_.state == HeliState::Departing) {
        float tx = baseCenter_.x + 220.0f;
        float tz = baseCenter_.z + 140.0f;
        float groundY = terrain.sampleMeshHeight(tx, tz);
        targetPos = glm::vec3(tx, groundY + 72.0f, tz);
        desiredSpeed = 28.0f;
        if (state_.stateTimer > 12.0f || glm::distance(state_.pos, targetPos) < 40.0f) {
            state_.state = HeliState::PatrolOrbit;
            state_.stateTimer = 0.0f;
        }
    }

    // Smooth flight physics with terrain clearance protection & authentic aerodynamic banking
    glm::vec3 toTarget = targetPos - state_.pos;
    float dist = glm::length(toTarget);
    glm::vec3 desiredVel = (dist > 1.0f) ? (toTarget / dist) * std::min(desiredSpeed, dist * 1.2f) : glm::vec3(0.0f);
    glm::vec3 prevVel = state_.vel;
    float accelBlend = 1.0f - std::exp(-2.2f * dt);
    state_.vel += (desiredVel - state_.vel) * accelBlend;
    state_.pos += state_.vel * dt;

    // Guarantee safe minimum terrain clearance (never clip ridges!)
    float curGround = terrain.sampleMeshHeight(state_.pos.x, state_.pos.z);
    float minAlt = curGround + 24.0f;
    if (state_.pos.y < minAlt) {
        state_.pos.y = minAlt;
        state_.vel.y = std::max(0.0f, state_.vel.y);
    }

    // Smooth yaw toward flight direction + realistic pitch-forward & turn-bank roll
    float horizSpeed = std::sqrt(state_.vel.x * state_.vel.x + state_.vel.z * state_.vel.z);
    if (horizSpeed > 1.5f) {
        float targetYaw = std::atan2(state_.vel.x, state_.vel.z);
        float diffYaw = std::atan2(std::sin(targetYaw - state_.yaw), std::cos(targetYaw - state_.yaw));
        state_.yaw += diffYaw * std::min(1.0f, dt * 3.2f);
        float targetRoll = std::clamp(-diffYaw * 0.55f, -0.45f, 0.45f);
        state_.roll += (targetRoll - state_.roll) * std::min(1.0f, dt * 4.0f);
    } else {
        state_.roll *= std::exp(-3.0f * dt);
    }
    float targetPitch = std::clamp(horizSpeed * 0.0085f, 0.0f, 0.24f);
    state_.pitch += (targetPitch - state_.pitch) * std::min(1.0f, dt * 3.5f);
    (void)prevVel;

    // Dynamic sweeping searchlight active at dusk/night, storms, or during emergency hover-search
    state_.searchlightOn = (sunElevationY < 0.22) || (weather.overcast > 0.50f) || (weather.fogDensity > 0.30f)
                        || (state_.state == HeliState::HoverSearch) || (state_.state == HeliState::EmergencyApproach);
    glm::vec3 fwd(std::sin(state_.yaw), 0.0f, std::cos(state_.yaw));
    glm::vec3 right(std::cos(state_.yaw), 0.0f, -std::sin(state_.yaw));
    state_.searchlightPos = state_.pos + fwd * 2.35f + glm::vec3(0.0f, -0.50f, 0.0f);

    float sweep = std::sin(state_.stateTimer * 1.15f) * 14.0f;
    glm::vec2 spotXZ(state_.pos.x + fwd.x * 16.0f + right.x * sweep,
                     state_.pos.z + fwd.z * 16.0f + right.z * sweep);
    float spotY = terrain.sampleMeshHeight(spotXZ.x, spotXZ.y) + 1.2f;
    state_.searchlightGroundPos = glm::vec3(spotXZ.x, spotY, spotXZ.y);
}

} // namespace rfe

#include "rfe/WildlifeSystem.hpp"
#include "rfe/Logger.hpp"
#include <algorithm>
#include <cmath>

namespace rfe {

float WildlifeSystem::nextRand01() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return static_cast<float>(rng_ & 0xFFFFu) / 65535.0f;
}

void WildlifeSystem::init(const Terrain& terrain) {
    thermals_.clear();
    birds_.clear();
    pendingCalls_.clear();
    stats_ = {};
    rng_ = 0x51F15E77u;

    // Locate lower-valley & camp anchors cleanly for any loaded mountain (Everest, K2, Matterhorn, etc.)
    glm::vec3 baseCamp(0.0f);
    glm::vec3 camp1(0.0f);
    bool haveBase = false;
    bool haveCamp1 = false;
    const auto& lms = terrain.landmarks();
    if (lms.size() >= 6) {
        baseCamp = {lms[5].x, lms[5].y, lms[5].z};
        camp1    = {lms[4].x, lms[4].y, lms[4].z};
        haveBase = true;
        haveCamp1 = true;
    } else if (!lms.empty()) {
        baseCamp = {lms.back().x, lms.back().y, lms.back().z};
        camp1 = baseCamp + glm::vec3(280.0f, 0.0f, -220.0f);
        camp1.y = terrain.sampleMeshHeight(camp1.x, camp1.z);
        haveBase = true;
        haveCamp1 = true;
    }
    if (!haveBase) {
        baseCamp = {0.0f, terrain.sampleMeshHeight(0.0f, 0.0f), 0.0f};
    }
    if (!haveCamp1) {
        camp1 = baseCamp + glm::vec3(260.0f, 0.0f, -200.0f);
        camp1.y = terrain.sampleMeshHeight(camp1.x, camp1.z);
    }

    auto makeThermal = [&](float x, float z, float rad, float minAgl, float maxAgl) {
        float y = terrain.sampleMeshHeight(x, z);
        thermals_.push_back({{x, y, z}, rad, minAgl, maxAgl});
    };

    // 4 valley thermal updrafts:
    //  0: Directly above Base Camp ridge (immediately visible overhead at spawn!)
    //  1: Lower Khumbu Valley glacier flank (southwest of Base Camp)
    //  2: Mid Khumbu Icefall corridor (between Base Camp and Camp I)
    //  3: Upper Camp I moraine thermal (high-soaring Bearded Vultures)
    glm::vec3 midValley = glm::mix(baseCamp, camp1, 0.48f);
    glm::vec3 lowerFlank = baseCamp + glm::vec3(-165.0f, 0.0f, 140.0f);
    makeThermal(baseCamp.x + 28.0f, baseCamp.z - 22.0f, 52.0f, 18.0f, 62.0f);
    makeThermal(lowerFlank.x, lowerFlank.z, 88.0f, 26.0f, 92.0f);
    makeThermal(midValley.x, midValley.z, 105.0f, 34.0f, 118.0f);
    makeThermal(camp1.x - 35.0f, camp1.z + 45.0f, 125.0f, 45.0f, 145.0f);

    // Spawn 16 Yellow-billed Alpine Choughs (Alpendohlen / Schneekraehen) in 3 lively flocks
    const int flockSizes[3] = {6, 5, 5};
    const int flockThermals[3] = {0, 1, 2};
    for (int f = 0; f < 3; ++f) {
        const auto& th = thermals_[static_cast<size_t>(flockThermals[f])];
        float baseAngle = nextRand01() * 6.2831853f;
        float flockDir = (f % 2 == 0) ? 1.0f : -1.0f;
        float baseAgl = th.minAgl + (th.maxAgl - th.minAgl) * (0.28f + 0.35f * nextRand01());
        for (int i = 0; i < flockSizes[f]; ++i) {
            BirdAgent b{};
            b.species = BirdSpecies::AlpineChough;
            b.thermalIdx = flockThermals[f];
            b.orbitDir = flockDir;
            b.orbitRadius = th.radius * (0.58f + 0.38f * nextRand01());
            b.orbitAngle = baseAngle + static_cast<float>(i) * 0.24f + (nextRand01() - 0.5f) * 0.16f;
            b.orbitSpeed = 0.26f + 0.09f * nextRand01(); // ~11-16 m/s agile valley cruising
            b.targetAgl = baseAgl + (nextRand01() - 0.5f) * 14.0f;
            b.scale = 0.88f + 0.24f * nextRand01();
            b.wingPhase = nextRand01() * 6.2831853f;
            b.flapBurstTimer = 1.5f + nextRand01() * 3.5f;
            b.callCooldown = 3.5f + nextRand01() * 14.0f;
            b.flockOffsetPhase = nextRand01() * 6.2831853f;

            float bx = th.center.x + std::cos(b.orbitAngle) * b.orbitRadius;
            float bz = th.center.z + std::sin(b.orbitAngle) * b.orbitRadius;
            float by = terrain.sampleMeshHeight(bx, bz) + b.targetAgl;
            b.pos = {bx, by, bz};
            b.yaw = std::atan2(-b.orbitDir * std::sin(b.orbitAngle), b.orbitDir * std::cos(b.orbitAngle));

            // Sheltered rocky cliffside roost position nearby
            float rx = th.center.x + std::cos(b.orbitAngle + 0.8f) * (th.radius * 0.72f);
            float rz = th.center.z + std::sin(b.orbitAngle + 0.8f) * (th.radius * 0.72f);
            b.roostPos = {rx, terrain.sampleMeshHeight(rx, rz) + 0.45f, rz};
            birds_.push_back(b);
        }
    }

    // Spawn 5 Himalayan Bearded Vultures (Bartgeier / Lammergeier) soaring grandly on high thermals
    const int vultureThermals[5] = {0, 1, 2, 2, 3};
    for (int vi = 0; vi < 5; ++vi) {
        const auto& th = thermals_[static_cast<size_t>(vultureThermals[vi])];
        BirdAgent v{};
        v.species = BirdSpecies::HimalayanVulture;
        v.thermalIdx = vultureThermals[vi];
        v.orbitDir = (vi % 2 == 0) ? 1.0f : -1.0f;
        v.orbitRadius = th.radius * (0.95f + 0.45f * nextRand01());
        v.orbitAngle = nextRand01() * 6.2831853f;
        v.orbitSpeed = 0.14f + 0.05f * nextRand01(); // ~14-19 m/s majestic wide soaring
        v.targetAgl = th.maxAgl * (0.72f + 0.36f * nextRand01());
        v.scale = 0.96f + 0.24f * nextRand01();
        v.wingPhase = nextRand01() * 6.2831853f;
        v.flapBurstTimer = 4.0f + nextRand01() * 7.0f;
        v.callCooldown = 7.0f + nextRand01() * 18.0f;
        v.flockOffsetPhase = nextRand01() * 6.2831853f;

        float vx = th.center.x + std::cos(v.orbitAngle) * v.orbitRadius;
        float vz = th.center.z + std::sin(v.orbitAngle) * v.orbitRadius;
        float vy = terrain.sampleMeshHeight(vx, vz) + v.targetAgl;
        v.pos = {vx, vy, vz};
        v.yaw = std::atan2(-v.orbitDir * std::sin(v.orbitAngle), v.orbitDir * std::cos(v.orbitAngle));

        float rx = th.center.x + std::cos(v.orbitAngle + 1.4f) * (th.radius * 0.85f);
        float rz = th.center.z + std::sin(v.orbitAngle + 1.4f) * (th.radius * 0.85f);
        v.roostPos = {rx, terrain.sampleMeshHeight(rx, rz) + 0.65f, rz};
        birds_.push_back(v);
    }

    stats_.totalBirds = static_cast<uint32_t>(birds_.size());
    stats_.choughCount = 16;
    stats_.vultureCount = 5;
    stats_.soaringCount = stats_.totalBirds;
    stats_.roostingCount = 0;

    RFE_LOG("Wildlife", "Spawned %u Himalayan birds (%u Alpine Choughs, %u Bearded Vultures) across %zu valley thermals",
            stats_.totalBirds, stats_.choughCount, stats_.vultureCount, thermals_.size());
}

void WildlifeSystem::update(float dt, const Terrain& terrain, const WeatherState& weather,
                            double sunElevationY, const glm::vec3& observerPos) {
    if (birds_.empty() || dt <= 0.0f) return;

    // Birds roost during severe blizzards, thunderstorms, or deep astronomical night
    const bool severeStorm = (weather.type == WeatherType::Blizzard ||
                              weather.type == WeatherType::Thunderstorm ||
                              weather.windSpeedMs > 30.0f);
    const bool deepNight = (sunElevationY < -0.10);
    const bool shouldRoost = severeStorm || deepNight;

    uint32_t soaringNow = 0;
    uint32_t roostingNow = 0;

    for (auto& b : birds_) {
        const bool isVulture = (b.species == BirdSpecies::HimalayanVulture);
        const auto& th = thermals_[static_cast<size_t>(std::clamp(b.thermalIdx, 0, static_cast<int>(thermals_.size()) - 1))];

        if (shouldRoost) {
            glm::vec3 toRoost = b.roostPos - b.pos;
            float dist = glm::length(toRoost);
            if (dist < 1.2f) {
                b.roosting = true;
                b.gliding = true;
                b.vel = glm::vec3(0.0f);
                b.pos = b.roostPos;
                b.pitch *= std::exp(-4.0f * dt);
                b.roll *= std::exp(-4.0f * dt);
                b.wingFlapAngle += (-0.75f - b.wingFlapAngle) * (1.0f - std::exp(-5.0f * dt)); // folded wings
                ++roostingNow;
                continue;
            }
            b.roosting = false;
            float flySpd = isVulture ? 16.0f : 13.0f;
            glm::vec3 desiredVel = (toRoost / std::max(0.01f, dist)) * std::min(flySpd, dist * 1.8f);
            b.vel += (desiredVel - b.vel) * (1.0f - std::exp(-2.8f * dt));
            b.pos += b.vel * dt;
            float gY = terrain.sampleMeshHeight(b.pos.x, b.pos.z) + 0.45f;
            if (b.pos.y < gY) b.pos.y = gY;
            if (glm::length(glm::vec2(b.vel.x, b.vel.z)) > 0.3f) {
                b.yaw = std::atan2(b.vel.x, b.vel.z);
            }
            b.wingPhase += dt * (isVulture ? 6.2f : 11.5f);
            b.wingFlapAngle = std::sin(b.wingPhase) * (isVulture ? 0.42f : 0.62f);
            ++soaringNow;
            continue;
        }

        b.roosting = false;
        ++soaringNow;

        // Thermal spiral orbit + gentle natural figure-8 radial & vertical undulation
        float windLift = 1.0f + std::clamp(weather.windSpeedMs * 0.015f, 0.0f, 0.35f);
        b.orbitAngle += b.orbitDir * b.orbitSpeed * windLift * dt;
        b.flockOffsetPhase += dt * (isVulture ? 0.32f : 0.68f);

        float dynRadius = b.orbitRadius * (1.0f + 0.14f * std::sin(b.flockOffsetPhase * 0.7f));
        float tx = th.center.x + std::cos(b.orbitAngle) * dynRadius;
        float tz = th.center.z + std::sin(b.orbitAngle) * dynRadius;
        float thermalWave = std::sin(b.flockOffsetPhase * 0.55f) * (isVulture ? 18.0f : 9.0f);
        float groundAtTarget = terrain.sampleMeshHeight(tx, tz);
        float ty = groundAtTarget + std::max(isVulture ? 28.0f : 12.0f, b.targetAgl + thermalWave);

        glm::vec3 targetPos(tx, ty, tz);
        glm::vec3 toTarget = targetPos - b.pos;
        float distT = glm::length(toTarget);
        float cruiseSpd = isVulture ? (14.5f + weather.windSpeedMs * 0.14f)
                                    : (11.5f + weather.windSpeedMs * 0.12f);
        glm::vec3 desiredVel = (distT > 0.1f) ? (toTarget / distT) * std::min(cruiseSpd * 1.35f, std::max(cruiseSpd * 0.65f, distT * 0.85f))
                                              : b.vel;

        glm::vec3 prevVel = b.vel;
        float steerRate = isVulture ? 1.85f : 3.20f;
        b.vel += (desiredVel - b.vel) * (1.0f - std::exp(-steerRate * dt));
        b.pos += b.vel * dt;

        // Hard terrain clearance so birds smoothly crest over ridges instead of clipping rock/snow
        float minClear = isVulture ? 14.0f : 6.5f;
        float gY = terrain.sampleMeshHeight(b.pos.x, b.pos.z) + minClear;
        if (b.pos.y < gY) {
            b.pos.y = gY;
            if (b.vel.y < 1.5f) b.vel.y = 2.5f;
        }

        // Aerodynamic orientation (yaw along velocity, pitch along climb/dive, bank roll into thermal turn)
        float horizSpd = std::sqrt(b.vel.x * b.vel.x + b.vel.z * b.vel.z);
        if (horizSpd > 0.25f) {
            b.yaw = std::atan2(b.vel.x, b.vel.z);
            float targetPitch = std::clamp(-std::atan2(b.vel.y, horizSpd), -0.45f, 0.45f);
            b.pitch += (targetPitch - b.pitch) * (1.0f - std::exp(-5.0f * dt));
        }
        // Compute centripetal bank roll from lateral acceleration
        glm::vec3 accel = (b.vel - prevVel) / std::max(0.002f, dt);
        glm::vec3 rightVec(-std::cos(b.yaw), 0.0f, std::sin(b.yaw));
        float latAccel = glm::dot(accel, rightVec);
        float baseBank = b.orbitDir * (isVulture ? 0.34f : 0.28f);
        float targetRoll = std::clamp(baseBank + latAccel * 0.045f, -0.78f, 0.78f);
        b.roll += (targetRoll - b.roll) * (1.0f - std::exp(-3.8f * dt));

        // Realistic Flap-Glide Cycle:
        //  - Bearded Vultures soar 85% of the time with only occasional deep slow thermal wingbeats
        //  - Alpine Choughs alternate brisk agile wingbeat bursts with playful banked glides
        b.flapBurstTimer -= dt;
        if (b.flapBurstTimer <= 0.0f) {
            b.gliding = !b.gliding;
            if (isVulture) {
                b.flapBurstTimer = b.gliding ? (5.5f + nextRand01() * 8.5f) : (1.1f + nextRand01() * 1.4f);
            } else {
                b.flapBurstTimer = b.gliding ? (1.4f + nextRand01() * 2.4f) : (1.2f + nextRand01() * 1.8f);
            }
        }
        // Climbing briskly forces active wingbeats
        bool climbingHard = (b.vel.y > (isVulture ? 2.2f : 1.5f));
        bool flappingNow = (!b.gliding || climbingHard);
        float targetFlap = 0.0f;
        if (flappingNow) {
            float flapFreq = isVulture ? 5.4f : 12.8f;
            b.wingPhase += dt * flapFreq;
            float amp = isVulture ? 0.38f : 0.64f;
            targetFlap = std::sin(b.wingPhase) * amp + 0.08f;
        } else {
            // Subtle thermal dihedral flex during soaring glide
            b.wingPhase += dt * 1.4f;
            targetFlap = (isVulture ? 0.09f : 0.14f) + std::sin(b.wingPhase) * 0.035f;
        }
        b.wingFlapAngle += (targetFlap - b.wingFlapAngle) * (1.0f - std::exp(-12.0f * dt));

        // 3D Valley Bird Calls (only emit when reasonably close to the player so valley acoustics feel alive & crisp)
        b.callCooldown -= dt;
        if (b.callCooldown <= 0.0f) {
            b.callCooldown = isVulture ? (14.0f + nextRand01() * 22.0f) : (7.0f + nextRand01() * 15.0f);
            float distObs = glm::distance(b.pos, observerPos);
            float maxHearDist = isVulture ? 520.0f : 340.0f;
            if (distObs < maxHearDist && pendingCalls_.size() < 4) {
                pendingCalls_.push_back({b.species, b.pos, b.vel});
            }
        }
    }

    stats_.soaringCount = soaringNow;
    stats_.roostingCount = roostingNow;
}

bool WildlifeSystem::consumeCallEvent(BirdCallEvent& outEvent) {
    if (pendingCalls_.empty()) return false;
    outEvent = pendingCalls_.front();
    pendingCalls_.erase(pendingCalls_.begin());
    return true;
}

} // namespace rfe

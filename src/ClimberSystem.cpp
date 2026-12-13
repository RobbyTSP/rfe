#include "rfe/ClimberSystem.hpp"
#include "rfe/Logger.hpp"
#include <algorithm>
#include <cmath>

namespace rfe {

void ClimberSystem::clear() {
    route_.clear();
    totalRouteLenM_ = 0.0f;
    climbers_.clear();
    ropeLinks_.clear();
}

void ClimberSystem::init(const Terrain& terrain, uint32_t teamCount) {
    clear();
    const auto& lms = terrain.landmarks();
    if (lms.size() < 6) return;

    // Route polyline: Base Camp [5] -> Camp I [4] -> Camp II [3] -> Camp III [2] -> High Camp [1] -> Summit [0]
    const int order[6] = {5, 4, 3, 2, 1, 0};
    float accum = 0.0f;
    for (int i = 0; i < 6; ++i) {
        const auto& lm = lms[static_cast<size_t>(order[i])];
        glm::vec2 xz(lm.x, lm.z);
        if (i > 0) {
            accum += glm::distance(route_.back().xz, xz);
        }
        route_.push_back({xz, accum, lm.isCamp});
    }
    totalRouteLenM_ = accum;
    if (totalRouteLenM_ < 80.0f) {
        clear();
        return;
    }

    const glm::vec4 suitPalette[4] = {
        {0.92f, 0.16f, 0.14f, 1.0f}, // Sherpa Expedition Red
        {0.96f, 0.72f, 0.10f, 1.0f}, // High-Altitude Saffron Yellow
        {0.16f, 0.56f, 0.90f, 1.0f}, // Alpine Cobalt Blue
        {0.96f, 0.44f, 0.08f, 1.0f}  // Rescue Expedition Orange
    };
    const char* sherpaNames[4] = {"Pemba Sherpa", "Tenzing Sherpa", "Lakpa Sherpa", "Nima Sherpa"};

    uint32_t teams = std::clamp(teamCount, 1u, 6u);
    constexpr uint32_t kMembersPerTeam = 3u;
    constexpr float kRopeSpacingM = 5.6f;

    for (uint32_t t = 0; t < teams; ++t) {
        // Place team 0 right near Base Camp -> Camp I trail so player encounters them immediately!
        float startFrac = (t == 0) ? 0.015f : (0.14f + 0.24f * static_cast<float>(t - 1));
        float maxLead = std::max(28.0f, totalRouteLenM_ - 40.0f);
        float leadDist = std::clamp(startFrac * totalRouteLenM_, 28.0f, maxLead);

        for (uint32_t m = 0; m < kMembersPerTeam; ++m) {
            NpcClimber c{};
            c.teamId = t;
            c.memberIndex = m;
            c.role = (m == 0) ? ClimberRole::SherpaGuide : ClimberRole::Alpinist;
            c.name = (m == 0) ? sherpaNames[t % 4] : ("Alpinist #" + std::to_string(t * kMembersPerTeam + m));
            c.state = ClimberAIState::Ascending;
            c.routeDistM = std::max(12.0f, leadDist - static_cast<float>(m) * kRopeSpacingM);
            c.targetDistM = totalRouteLenM_;
            c.stridePhase = static_cast<float>(t * 3 + m) * 1.4f;
            c.suitColor = (m == 0) ? suitPalette[0] : suitPalette[(t + m) % 4];

            glm::vec2 tanDir(0.0f, 1.0f);
            glm::vec2 xz = sampleRouteXZ(c.routeDistM, tanDir);
            // Offset teammates slightly left/right of fixed trail center so they form a natural climbing file
            glm::vec2 perp(-tanDir.y, tanDir.x);
            float lateral = (t % 2 == 0 ? 1.0f : -1.0f) * (2.6f + static_cast<float>(m) * 0.45f);
            xz += perp * lateral;
            float y = terrain.sampleMeshHeight(xz.x, xz.y);
            c.pos = glm::vec3(xz.x, y, xz.y);
            c.yaw = std::atan2(tanDir.x, tanDir.y);
            climbers_.push_back(std::move(c));
        }
    }

    RFE_LOG("ClimberAI", "Spawned %zu NPC climbers in %u rope teams along %.1f km %s route",
            climbers_.size(), teams, totalRouteLenM_ / 1000.0f, terrain.mountainName());
}

glm::vec2 ClimberSystem::sampleRouteXZ(float distM, glm::vec2& outTangent) const {
    if (route_.empty()) {
        outTangent = {0.0f, 1.0f};
        return {0.0f, 0.0f};
    }
    float d = std::clamp(distM, 0.0f, totalRouteLenM_);
    for (size_t i = 0; i + 1 < route_.size(); ++i) {
        if (d <= route_[i + 1].cumDistM || i + 2 == route_.size()) {
            float segLen = std::max(0.001f, route_[i + 1].cumDistM - route_[i].cumDistM);
            float frac = std::clamp((d - route_[i].cumDistM) / segLen, 0.0f, 1.0f);
            glm::vec2 dir = route_[i + 1].xz - route_[i].xz;
            float len = glm::length(dir);
            outTangent = (len > 1e-4f) ? (dir / len) : glm::vec2(0.0f, 1.0f);
            return glm::mix(route_[i].xz, route_[i + 1].xz, frac);
        }
    }
    outTangent = {0.0f, 1.0f};
    return route_.back().xz;
}

float ClimberSystem::nearestCampDistM(float distM) const {
    float best = 0.0f;
    float bestDelta = 1e9f;
    for (const auto& n : route_) {
        if (!n.isCamp) continue;
        float delta = std::abs(n.cumDistM - distM);
        if (delta < bestDelta) {
            bestDelta = delta;
            best = n.cumDistM;
        }
    }
    return best;
}

void ClimberSystem::update(float dt, const Terrain& terrain, const WeatherState& weather, double sunElevationY) {
    if (climbers_.empty() || route_.empty()) return;
    if (!std::isfinite(dt) || dt <= 0.0f) return;
    dt = std::min(dt, 0.25f);

    bool severeStorm = (weather.windSpeedMs > 22.0f || weather.snowIntensity > 0.65f || weather.fogDensity > 0.60f);
    bool lampsNeeded = (sunElevationY < 0.14) || (weather.overcast > 0.65f) || (weather.fogDensity > 0.30f) || severeStorm;

    constexpr float kRopeSpacingM = 5.6f;
    float teamMoveSign = 1.0f;

    // Update lead Sherpa of each team first; roped teammates follow seamlessly at rope spacing!
    for (size_t i = 0; i < climbers_.size(); ++i) {
        auto& c = climbers_[i];
        c.headlampOn = lampsNeeded;

        if (c.memberIndex == 0) {
            // Team leader AI decision
            if (severeStorm) {
                float campD = nearestCampDistM(c.routeDistM);
                c.targetDistM = campD;
                if (std::abs(c.routeDistM - campD) < 18.0f) {
                    c.state = ClimberAIState::ShelteredInCamp;
                } else {
                    c.state = ClimberAIState::SeekingShelter;
                }
            } else {
                if (c.state == ClimberAIState::ShelteredInCamp || c.state == ClimberAIState::SeekingShelter) {
                    c.state = ClimberAIState::Ascending;
                    c.targetDistM = totalRouteLenM_;
                } else if (c.state == ClimberAIState::RestingAtCamp) {
                    c.restTimerSec -= dt;
                    if (c.restTimerSec <= 0.0f) {
                        c.state = ClimberAIState::Ascending;
                        c.targetDistM = totalRouteLenM_;
                    }
                }
            }

            float speed = 0.0f;
            float moveSign = 1.0f;
            if (c.state == ClimberAIState::Ascending) {
                speed = 2.15f; // Crisp expedition pace visible when hiking nearby
                moveSign = 1.0f;
                if (c.routeDistM >= totalRouteLenM_ - 15.0f) {
                    c.state = ClimberAIState::Descending;
                    c.targetDistM = 20.0f;
                }
            } else if (c.state == ClimberAIState::Descending) {
                speed = 2.65f;
                moveSign = -1.0f;
                if (c.routeDistM <= 22.0f) {
                    c.state = ClimberAIState::RestingAtCamp;
                    c.restTimerSec = 10.0f;
                }
            } else if (c.state == ClimberAIState::SeekingShelter) {
                speed = 3.25f; // Hurrying back to nearest expedition camp!
                moveSign = (c.targetDistM >= c.routeDistM) ? 1.0f : -1.0f;
            }

            if (speed > 0.01f) {
                float altSlow = std::clamp(1.0f - std::max(0.0f, c.pos.y - 6200.0f) / 7000.0f, 0.55f, 1.0f);
                c.routeDistM = std::clamp(c.routeDistM + moveSign * speed * altSlow * dt, 10.0f, totalRouteLenM_);
                c.stridePhase += dt * speed * 2.8f;
            }

            glm::vec2 tanDir(0.0f, 1.0f);
            glm::vec2 xz = sampleRouteXZ(c.routeDistM, tanDir);
            glm::vec2 perp(-tanDir.y, tanDir.x);
            float lateral = (c.teamId % 2 == 0 ? 1.0f : -1.0f) * 2.6f;
            if (c.state == ClimberAIState::ShelteredInCamp) {
                // Huddle cleanly near the edge of the camp courtyard (clear of tents)
                lateral += std::sin(static_cast<float>(c.teamId) * 2.1f) * 2.2f;
            }
            xz += perp * lateral;
            float y = terrain.sampleMeshHeight(xz.x, xz.y);
            c.pos = glm::vec3(xz.x, y, xz.y);
            if (speed > 0.01f) {
                glm::vec2 faceDir = (moveSign < 0.0f) ? -tanDir : tanDir;
                c.yaw = std::atan2(faceDir.x, faceDir.y);
                teamMoveSign = moveSign;
            } else {
                glm::vec2 curFace(std::sin(c.yaw), std::cos(c.yaw));
                teamMoveSign = (glm::dot(curFace, tanDir) < 0.0f) ? -1.0f : 1.0f;
            }
        } else {
            // Roped teammates follow their team's lead Sherpa along the exact route
            const auto& lead = climbers_[i - c.memberIndex];
            c.state = lead.state;
            float desiredDist = std::clamp(lead.routeDistM - teamMoveSign * static_cast<float>(c.memberIndex) * kRopeSpacingM,
                                           8.0f, totalRouteLenM_);
            float diff = desiredDist - c.routeDistM;
            float step = std::clamp(diff, -3.5f * dt, 3.5f * dt);
            c.routeDistM += step;
            if (std::abs(step) > 0.002f) {
                c.stridePhase += std::abs(step) * 2.8f;
            }

            glm::vec2 tanDir(0.0f, 1.0f);
            glm::vec2 xz = sampleRouteXZ(c.routeDistM, tanDir);
            glm::vec2 perp(-tanDir.y, tanDir.x);
            float lateral = (c.teamId % 2 == 0 ? 1.0f : -1.0f) * (2.6f + static_cast<float>(c.memberIndex) * 0.55f);
            xz += perp * lateral;
            float y = terrain.sampleMeshHeight(xz.x, xz.y);
            c.pos = glm::vec3(xz.x, y, xz.y);
            c.yaw = lead.yaw;
        }
    }

    // Rebuild live rope-team harness tethers connecting adjacent teammates in each Seilschaft
    ropeLinks_.clear();
    for (size_t i = 0; i + 1 < climbers_.size(); ++i) {
        if (climbers_[i].teamId == climbers_[i + 1].teamId) {
            glm::vec3 pA = climbers_[i].pos + glm::vec3(0.0f, 1.02f, 0.0f);
            glm::vec3 pB = climbers_[i + 1].pos + glm::vec3(0.0f, 1.02f, 0.0f);
            glm::vec3 mid = 0.5f * (pA + pB) - glm::vec3(0.0f, 0.36f, 0.0f); // Natural rope catenary sag
            ropeLinks_.push_back({pA, mid});
            ropeLinks_.push_back({mid, pB});
        }
    }
}

ClimberStats ClimberSystem::stats() const {
    ClimberStats s{};
    s.totalClimbers = static_cast<uint32_t>(climbers_.size());
    uint32_t maxTeam = 0;
    for (const auto& c : climbers_) {
        maxTeam = std::max(maxTeam, c.teamId + 1);
        if (c.state == ClimberAIState::Ascending || c.state == ClimberAIState::Descending) ++s.ascendingCount;
        if (c.state == ClimberAIState::ShelteredInCamp || c.state == ClimberAIState::SeekingShelter) ++s.shelteredCount;
        if (c.headlampOn) ++s.headlampsOn;
    }
    s.teamCount = maxTeam;
    return s;
}

bool ClimberSystem::nearestHeadlamp(const glm::vec3& refPos, float maxDist, glm::vec3& outPos) const {
    float bestSq = maxDist * maxDist;
    bool found = false;
    for (const auto& c : climbers_) {
        if (!c.headlampOn) continue;
        glm::vec3 lp = c.pos + glm::vec3(std::sin(c.yaw) * 0.18f, 1.66f, std::cos(c.yaw) * 0.18f);
        glm::vec3 d = lp - refPos;
        float dSq = glm::dot(d, d);
        if (dSq < bestSq) {
            bestSq = dSq;
            outPos = lp;
            found = true;
        }
    }
    return found;
}

} // namespace rfe

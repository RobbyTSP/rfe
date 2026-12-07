#pragma once
#include <glm/glm.hpp>
#include <vector>

namespace rfe {

// RFE 0.7.6: Reusable 3D Capsule Collision & Fixed-Rope Jumar Physics Module
struct SphereObstacle {
    glm::vec3 center{0.0f};
    float radius = 1.0f;
};

struct BoxObstacle {
    glm::vec3 center{0.0f};
    glm::vec3 halfExtents{0.5f};
    float yaw = 0.0f;
};

struct FixedRopeSegment {
    glm::vec3 a{0.0f};
    glm::vec3 b{0.0f};
};

class Physics {
public:
    // Resolves horizontal/vertical capsule overlap against a solid boulder/serac sphere obstacle
    static bool resolveCapsuleVsSphere(glm::dvec3& pos, glm::dvec3& vel, double capRadius,
                                       double capHeight, const SphereObstacle& sph);

    // Resolves capsule overlap against an oriented bounding box (crates, camp gear)
    static bool resolveCapsuleVsOBB(glm::dvec3& pos, glm::dvec3& vel, double capRadius,
                                    double capHeight, const BoxObstacle& box);

    // Finds the nearest South Col fixed rope segment within maxDist and returns closest point + uphill climb direction
    static bool findNearestFixedRope(const glm::dvec3& pos, const std::vector<FixedRopeSegment>& ropes,
                                     float maxDist, glm::vec3& outClosestPt, glm::vec3& outUpDir);

    // RFE 0.7.9: Aerodynamic wind pressure acceleration (m/s^2) accounting for Himalayan air density & body/wing cross-section
    static glm::vec3 computeWindAcceleration(const glm::vec3& windVec, float altitudeM,
                                             float exposure01, float aeroCoeff = 0.012f);

    // RFE 0.7.9: Dynamic catenary sag + wind-driven sideways bow & hurricane whip along a fixed-rope span (t in [0..1])
    static glm::vec3 evalDynamicRopePoint(const FixedRopeSegment& seg, float t, float time,
                                          const glm::vec3& windVec, float gustFactor);
};

} // namespace rfe

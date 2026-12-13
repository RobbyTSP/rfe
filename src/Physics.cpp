#include "rfe/Physics.hpp"
#include <algorithm>
#include <cmath>

namespace rfe {

bool Physics::resolveCapsuleVsSphere(glm::dvec3& pos, glm::dvec3& vel, double capRadius,
                                     double capHeight, const SphereObstacle& sph) {
    double segBotY = pos.y + capRadius;
    double segTopY = pos.y + std::max(capRadius, capHeight - capRadius);
    double closestY = std::clamp(static_cast<double>(sph.center.y), segBotY, segTopY);

    double dx = pos.x - static_cast<double>(sph.center.x);
    double dy = closestY - static_cast<double>(sph.center.y);
    double dz = pos.z - static_cast<double>(sph.center.z);
    double minR = capRadius + static_cast<double>(sph.radius);
    double distSq = dx * dx + dy * dy + dz * dz;
    if (distSq >= minR * minR) return false;

    double dist = std::sqrt(distSq);
    double nx = (dist > 1e-5) ? (dx / dist) : 1.0;
    double ny = (dist > 1e-5) ? (dy / dist) : 0.0;
    double nz = (dist > 1e-5) ? (dz / dist) : 0.0;
    double push = minR - dist;
    pos.x += nx * push;
    pos.y += ny * push;
    pos.z += nz * push;

    double vn = vel.x * nx + vel.y * ny + vel.z * nz;
    if (vn < 0.0) {
        vel.x -= nx * vn;
        vel.y -= ny * vn;
        vel.z -= nz * vn;
    }
    return true;
}

bool Physics::resolveCapsuleVsOBB(glm::dvec3& pos, glm::dvec3& vel, double capRadius,
                                  double capHeight, const BoxObstacle& box) {
    double dx = pos.x - static_cast<double>(box.center.x);
    double dz = pos.z - static_cast<double>(box.center.z);
    double maxR = std::hypot(static_cast<double>(box.halfExtents.x), static_cast<double>(box.halfExtents.z)) + capRadius;
    if (std::abs(dx) > maxR || std::abs(dz) > maxR) return false;

    double boxMinY = static_cast<double>(box.center.y) - static_cast<double>(box.halfExtents.y);
    double boxMaxY = static_cast<double>(box.center.y) + static_cast<double>(box.halfExtents.y);
    if (pos.y > boxMaxY || (pos.y + capHeight) < boxMinY) return false;

    double c = std::cos(-static_cast<double>(box.yaw));
    double s = std::sin(-static_cast<double>(box.yaw));
    double lx = dx * c + dz * s;
    double lz = -dx * s + dz * c;

    double hx = static_cast<double>(box.halfExtents.x) + capRadius;
    double hz = static_cast<double>(box.halfExtents.z) + capRadius;
    if (std::abs(lx) >= hx || std::abs(lz) >= hz) return false;

    double penX = hx - std::abs(lx);
    double penZ = hz - std::abs(lz);
    double nLx = 0.0, nLz = 0.0;
    if (penX < penZ) {
        nLx = (lx >= 0.0) ? 1.0 : -1.0;
        lx = nLx * hx;
    } else {
        nLz = (lz >= 0.0) ? 1.0 : -1.0;
        lz = nLz * hz;
    }

    double ic = std::cos(static_cast<double>(box.yaw));
    double is = std::sin(static_cast<double>(box.yaw));
    pos.x = static_cast<double>(box.center.x) + lx * ic + lz * is;
    pos.z = static_cast<double>(box.center.z) - lx * is + lz * ic;

    double wNx = nLx * ic + nLz * is;
    double wNz = -nLx * is + nLz * ic;
    double vn = vel.x * wNx + vel.z * wNz;
    if (vn < 0.0) {
        vel.x -= wNx * vn;
        vel.z -= wNz * vn;
    }
    return true;
}

bool Physics::findNearestFixedRope(const glm::dvec3& pos, const std::vector<FixedRopeSegment>& ropes,
                                   float maxDist, glm::vec3& outClosestPt, glm::vec3& outUpDir) {
    if (maxDist <= 0.0f) return false;
    glm::vec3 p(static_cast<float>(pos.x), static_cast<float>(pos.y) + 1.0f, static_cast<float>(pos.z));
    float bestDistSq = maxDist * maxDist;
    bool found = false;

    for (const auto& seg : ropes) {
        glm::vec3 ab = seg.b - seg.a;
        float lenSq = glm::dot(ab, ab);
        if (lenSq < 1e-4f) continue;
        float t = std::clamp(glm::dot(p - seg.a, ab) / lenSq, 0.0f, 1.0f);
        glm::vec3 cp = seg.a + ab * t;
        glm::vec3 diff = p - cp;
        float dSq = glm::dot(diff, diff);
        if (dSq < bestDistSq) {
            bestDistSq = dSq;
            outClosestPt = cp;
            glm::vec3 dir = ab / std::sqrt(lenSq);
            outUpDir = (dir.y >= 0.0f) ? dir : -dir;
            found = true;
        }
    }
    return found;
}

glm::vec3 Physics::computeWindAcceleration(const glm::vec3& windVec, float altitudeM,
                                           float exposure01, float aeroCoeff) {
    float speed = glm::length(windVec);
    if (speed < 0.01f || exposure01 <= 0.001f) return glm::vec3(0.0f);
    // Barometric air density ratio rho / rho_0 at Himalayan altitude
    float airDensity = std::exp(-std::max(0.0f, altitudeM) / 8500.0f);
    float mag = 0.5f * airDensity * aeroCoeff * speed * speed * exposure01;
    return (windVec / speed) * mag;
}

glm::vec3 Physics::evalDynamicRopePoint(const FixedRopeSegment& seg, float t, float time,
                                        const glm::vec3& windVec, float gustFactor) {
    t = std::clamp(t, 0.0f, 1.0f);
    glm::vec3 base = glm::mix(seg.a, seg.b, t);
    float arch = 4.0f * t * (1.0f - t); // 0 at anchor pickets (t=0,1), 1 at midpoint
    if (arch <= 1e-4f) return base;

    glm::vec3 span = seg.b - seg.a;
    float spanLen = glm::length(span);
    glm::vec3 spanDir = (spanLen > 1e-3f) ? (span / spanLen) : glm::vec3(1.0f, 0.0f, 0.0f);

    // Natural gravity catenary sag (scales with span length)
    float sag = std::min(1.45f, spanLen * 0.032f) * arch;

    // Project wind perpendicular to the rope axis -> sideways aerodynamic bow + storm whip oscillation
    glm::vec3 windHoriz(windVec.x, 0.0f, windVec.z);
    glm::vec3 windPerp = windHoriz - spanDir * glm::dot(windHoriz, spanDir);
    float perpLen = glm::length(windPerp);
    glm::vec3 windDisp(0.0f);
    if (perpLen > 0.1f) {
        glm::vec3 perpDir = windPerp / perpLen;
        float bowAmp = std::min(spanLen * 0.09f, (perpLen * perpLen) * 0.00055f * (0.75f + 0.65f * gustFactor));
        float phase = seg.a.x * 0.17f + seg.a.z * 0.23f;
        float whip = std::sin(time * (4.2f + perpLen * 0.12f) + phase + t * 5.2f) * 0.65f
                   + std::sin(time * (9.5f + perpLen * 0.18f) - phase + t * 9.8f) * 0.35f;
        float whipAmp = std::min(0.45f, perpLen * 0.0065f * (0.6f + 0.8f * gustFactor));
        windDisp = perpDir * (bowAmp + whip * whipAmp) * arch;
        windDisp.y += std::abs(whip) * whipAmp * 0.35f * arch;
    }

    return base + glm::vec3(0.0f, -sag, 0.0f) + windDisp;
}

} // namespace rfe

#include "rfe/Mesh.hpp"
#include <cmath>
#include <algorithm>

namespace rfe {
namespace {
constexpr float kPi = 3.14159265358979323846f;

void computeFlatNormals(std::vector<MeshVertex>& verts, const std::vector<uint32_t>& indices) {
    for (auto& v : verts) v.normal = glm::vec3(0.0f);
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        auto& v0 = verts[indices[i + 0]];
        auto& v1 = verts[indices[i + 1]];
        auto& v2 = verts[indices[i + 2]];
        glm::vec3 n = glm::cross(v1.pos - v0.pos, v2.pos - v0.pos);
        if (glm::length(n) > 1e-6f) n = glm::normalize(n);
        v0.normal += n; v1.normal += n; v2.normal += n;
    }
    for (auto& v : verts) {
        if (glm::length(v.normal) > 1e-6f) v.normal = glm::normalize(v.normal);
        else v.normal = {0.0f, 1.0f, 0.0f};
    }
}
} // namespace

bool Mesh::upload(const VulkanContext& ctx, const std::vector<MeshVertex>& verts, const std::vector<uint32_t>& indices) {
    if (verts.empty() || indices.empty()) return false;
    destroy(ctx);
    if (!ctx.uploadDeviceBuffer(verts.data(), verts.size() * sizeof(MeshVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, vbo_)) {
        return false;
    }
    if (!ctx.uploadDeviceBuffer(indices.data(), indices.size() * sizeof(uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, ebo_)) {
        ctx.destroyBuffer(vbo_);
        return false;
    }
    indexCount_ = static_cast<uint32_t>(indices.size());
    return true;
}

void Mesh::destroy(const VulkanContext& ctx) {
    ctx.destroyBuffer(vbo_);
    ctx.destroyBuffer(ebo_);
    indexCount_ = 0;
}

void Mesh::draw(VkCommandBuffer cmd) const {
    if (indexCount_ == 0) return;
    VkDeviceSize off = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &vbo_.handle, &off);
    vkCmdBindIndexBuffer(cmd, ebo_.handle, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, indexCount_, 1, 0, 0, 0);
}

void Mesh::drawInstanced(VkCommandBuffer cmd, uint32_t instanceCount, uint32_t firstInstance) const {
    if (indexCount_ == 0 || instanceCount == 0) return;
    VkDeviceSize off = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &vbo_.handle, &off);
    vkCmdBindIndexBuffer(cmd, ebo_.handle, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, indexCount_, instanceCount, 0, 0, firstInstance);
}

Mesh Mesh::createGeodesicDomeTent(const VulkanContext& ctx, float radius, float height) {
    constexpr int kRings = 8;
    constexpr int kSectors = 16;
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    for (int r = 0; r <= kRings; ++r) {
        float v = static_cast<float>(r) / kRings;
        float phi = v * (kPi * 0.5f);
        float y = std::sin(phi) * height;
        float ringR = std::cos(phi) * radius;
        for (int s = 0; s <= kSectors; ++s) {
            float u = static_cast<float>(s) / kSectors;
            float theta = u * 2.0f * kPi;
            glm::vec3 p(std::cos(theta) * ringR, y, std::sin(theta) * ringR);
            glm::vec3 n = glm::normalize(glm::vec3(p.x / radius, p.y / height + 0.1f, p.z / radius));
            verts.push_back({p, n, {u, v}});
        }
    }

    for (int r = 0; r < kRings; ++r) {
        for (int s = 0; s < kSectors; ++s) {
            uint32_t a = r * (kSectors + 1) + s;
            uint32_t b = a + 1;
            uint32_t c = (r + 1) * (kSectors + 1) + s;
            uint32_t d = c + 1;
            indices.push_back(a); indices.push_back(c); indices.push_back(b);
            indices.push_back(b); indices.push_back(c); indices.push_back(d);
        }
    }

    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

namespace {

void addQuad(std::vector<MeshVertex>& verts, std::vector<uint32_t>& indices,
             const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3,
             const glm::vec2& uv0, const glm::vec2& uv1, const glm::vec2& uv2, const glm::vec2& uv3,
             bool flipWinding = false) {
    glm::vec3 n = glm::cross(p1 - p0, p2 - p0);
    if (glm::length(n) > 1e-6f) n = glm::normalize(n);
    else n = {0.0f, 1.0f, 0.0f};
    if (flipWinding) n = -n;
    uint32_t base = static_cast<uint32_t>(verts.size());
    verts.push_back({p0, n, uv0});
    verts.push_back({p1, n, uv1});
    verts.push_back({p2, n, uv2});
    verts.push_back({p3, n, uv3});
    if (!flipWinding) {
        indices.push_back(base + 0); indices.push_back(base + 1); indices.push_back(base + 2);
        indices.push_back(base + 0); indices.push_back(base + 2); indices.push_back(base + 3);
    } else {
        indices.push_back(base + 0); indices.push_back(base + 2); indices.push_back(base + 1);
        indices.push_back(base + 0); indices.push_back(base + 3); indices.push_back(base + 2);
    }
}

void addTubeSegment(std::vector<MeshVertex>& verts, std::vector<uint32_t>& indices,
                    const glm::vec3& a, const glm::vec3& b, float rad, int sides = 6) {
    glm::vec3 dir = b - a;
    float len = glm::length(dir);
    if (len < 1e-5f) return;
    dir /= len;
    glm::vec3 ref = (std::abs(dir.y) < 0.9f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
    glm::vec3 u = glm::normalize(glm::cross(dir, ref));
    glm::vec3 v = glm::cross(dir, u);
    uint32_t base = static_cast<uint32_t>(verts.size());
    for (int i = 0; i <= sides; ++i) {
        float ang = (static_cast<float>(i) / sides) * 2.0f * kPi;
        glm::vec3 n = u * std::cos(ang) + v * std::sin(ang);
        verts.push_back({a + n * rad, n, {static_cast<float>(i) / sides, 0.0f}});
        verts.push_back({b + n * rad, n, {static_cast<float>(i) / sides, 1.0f}});
    }
    for (int i = 0; i < sides; ++i) {
        uint32_t b0 = base + i * 2;
        uint32_t t0 = b0 + 1;
        uint32_t b1 = b0 + 2;
        uint32_t t1 = b0 + 3;
        indices.push_back(b0); indices.push_back(b1); indices.push_back(t0);
        indices.push_back(b1); indices.push_back(t1); indices.push_back(t0);
    }
}

// Shared doorway constants for shell, poles, and realistic roll-up fabric entrance
constexpr int kTentRings = 12;
constexpr int kTentSectors = 24;
constexpr int kDoorSecMin = 5;  // theta = 75 deg .. 105 deg around +Z (s = 6 is +Z)
constexpr int kDoorSecMax = 6;  // 2 sectors wide (~1.38m clear width at base)
constexpr int kDoorMaxRing = 6; // Realistic crouch-in alpine doorway (~1.42m clear arch height!)

} // namespace

Mesh Mesh::createExpeditionTentShell(const VulkanContext& ctx, float radius, float height) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    auto domePt = [&](int r, int s, float rad, float hgt) -> glm::vec3 {
        float v = static_cast<float>(r) / kTentRings;
        float phi = v * (kPi * 0.5f);
        float y = std::sin(phi) * hgt;
        float ringR = std::cos(phi) * rad;
        float theta = (static_cast<float>(s) / kTentSectors) * 2.0f * kPi;
        return {std::cos(theta) * ringR, y, std::sin(theta) * ringR};
    };

    const float wallThick = 0.055f;
    const float inR = radius - wallThick;
    const float inH = height - wallThick;

    // 1. Main geodesic double-walled dome (with open walk-in doorway facing +Z)
    for (int r = 0; r < kTentRings; ++r) {
        float v0 = static_cast<float>(r) / kTentRings;
        float v1 = static_cast<float>(r + 1) / kTentRings;
        for (int s = 0; s < kTentSectors; ++s) {
            if (s >= kDoorSecMin && s <= kDoorSecMax && r < kDoorMaxRing) continue;
            float u0 = static_cast<float>(s) / kTentSectors * 6.0f;
            float u1 = static_cast<float>(s + 1) / kTentSectors * 6.0f;

            // Outer ripstop shell (uv.y in [0..1])
            glm::vec3 o00 = domePt(r, s, radius, height);
            glm::vec3 o10 = domePt(r, s + 1, radius, height);
            glm::vec3 o11 = domePt(r + 1, s + 1, radius, height);
            glm::vec3 o01 = domePt(r + 1, s, radius, height);
            addQuad(verts, indices, o00, o01, o11, o10, {u0, v0}, {u0, v1}, {u1, v1}, {u1, v0}, false);

            // Cozy warm inner lining (uv.y in [2..3], inward-facing winding)
            glm::vec3 i00 = domePt(r, s, inR, inH);
            glm::vec3 i10 = domePt(r, s + 1, inR, inH);
            glm::vec3 i11 = domePt(r + 1, s + 1, inR, inH);
            glm::vec3 i01 = domePt(r + 1, s, inR, inH);
            addQuad(verts, indices, i00, i01, i11, i10, {u0, 2.0f + v0}, {u0, 2.0f + v1}, {u1, 2.0f + v1}, {u1, 2.0f + v0}, true);
        }
    }

    // 2. Protruding arched entrance vestibule (+Z tunnel)
    const float vestDepth = 0.62f;
    const float doorHalfW = std::cos(static_cast<float>(kDoorSecMin) / kTentSectors * 2.0f * kPi) * radius;
    const float vestZ = radius + vestDepth;
    const float doorArchH = std::sin(static_cast<float>(kDoorMaxRing) / kTentRings * (kPi * 0.5f)) * height;

    for (int side = 0; side < 2; ++side) {
        int sec = (side == 0) ? kDoorSecMin : (kDoorSecMax + 1);
        float xFront = (side == 0) ? doorHalfW : -doorHalfW;
        bool flipOut = (side == 1);
        for (int r = 0; r < kDoorMaxRing; ++r) {
            float v0 = static_cast<float>(r) / kTentRings;
            float v1 = static_cast<float>(r + 1) / kTentRings;
            float frac0 = static_cast<float>(r) / kDoorMaxRing;
            float frac1 = static_cast<float>(r + 1) / kDoorMaxRing;
            float xF0 = xFront * std::cos(frac0 * kPi * 0.42f);
            float xF1 = xFront * std::cos(frac1 * kPi * 0.42f);
            float yF0 = std::sin(frac0 * kPi * 0.5f) * doorArchH;
            float yF1 = std::sin(frac1 * kPi * 0.5f) * doorArchH;

            glm::vec3 b0 = domePt(r, sec, radius, height);
            glm::vec3 b1 = domePt(r + 1, sec, radius, height);
            glm::vec3 f0(xF0, yF0, vestZ);
            glm::vec3 f1(xF1, yF1, vestZ);
            addQuad(verts, indices, b0, b1, f1, f0, {0.0f, v0}, {0.0f, v1}, {0.45f, v1}, {0.45f, v0}, flipOut);

            glm::vec3 ib0 = domePt(r, sec, inR, inH);
            glm::vec3 ib1 = domePt(r + 1, sec, inR, inH);
            float inXShift = (side == 0) ? -wallThick : wallThick;
            glm::vec3 if0(xF0 + inXShift, yF0, vestZ - 0.02f);
            glm::vec3 if1(xF1 + inXShift, yF1, vestZ - 0.02f);
            addQuad(verts, indices, ib0, ib1, if1, if0, {0.0f, 2.0f + v0}, {0.0f, 2.0f + v1}, {0.45f, 2.0f + v1}, {0.45f, 2.0f + v0}, !flipOut);
        }
    }

    // Vestibule roof hood connecting dome top of door to front vestibule arch (fixed outward +Y winding!)
    {
        glm::vec3 dL = domePt(kDoorMaxRing, kDoorSecMin, radius, height);
        glm::vec3 dM = domePt(kDoorMaxRing, kDoorSecMin + 1, radius, height);
        glm::vec3 dR = domePt(kDoorMaxRing, kDoorSecMax + 1, radius, height);
        float topX = doorHalfW * std::cos(kPi * 0.42f);
        glm::vec3 fL(topX, doorArchH, vestZ);
        glm::vec3 fM(0.0f, doorArchH + 0.08f, vestZ);
        glm::vec3 fR(-topX, doorArchH, vestZ);
        addQuad(verts, indices, dL, fL, fM, dM, {0.0f, 0.72f}, {0.0f, 0.90f}, {0.5f, 0.90f}, {0.5f, 0.72f}, true);
        addQuad(verts, indices, dM, fM, fR, dR, {0.5f, 0.72f}, {0.5f, 0.90f}, {1.0f, 0.90f}, {1.0f, 0.72f}, true);
        glm::vec3 off(0.0f, -wallThick, 0.0f);
        addQuad(verts, indices, dL + off, fL + off, fM + off, dM + off, {0.0f, 2.72f}, {0.0f, 2.90f}, {0.5f, 2.90f}, {0.5f, 2.72f}, false);
        addQuad(verts, indices, dM + off, fM + off, fR + off, dR + off, {0.5f, 2.72f}, {0.5f, 2.90f}, {1.0f, 2.90f}, {1.0f, 2.72f}, false);

        // Closed front arch doorframe rim (seals the gap between outer & inner walls -> zero see-through slits!)
        for (int side = 0; side < 2; ++side) {
            float xFront = (side == 0) ? doorHalfW : -doorHalfW;
            float inXShift = (side == 0) ? -wallThick : wallThick;
            for (int r = 0; r < kDoorMaxRing; ++r) {
                float frac0 = static_cast<float>(r) / kDoorMaxRing;
                float frac1 = static_cast<float>(r + 1) / kDoorMaxRing;
                float x0 = xFront * std::cos(frac0 * kPi * 0.42f);
                float x1 = xFront * std::cos(frac1 * kPi * 0.42f);
                float y0 = std::sin(frac0 * kPi * 0.5f) * doorArchH;
                float y1 = std::sin(frac1 * kPi * 0.5f) * doorArchH;
                addQuad(verts, indices,
                        {x0, y0, vestZ}, {x1, y1, vestZ},
                        {x1 + inXShift, y1, vestZ - 0.02f}, {x0 + inXShift, y0, vestZ - 0.02f},
                        {0.96f, frac0}, {0.96f, frac1}, {0.99f, frac1}, {0.99f, frac0}, (side == 1));
            }
        }
        // Top arch lintel rim sealing outer-to-inner hood
        addQuad(verts, indices, fL, fM, fM + off, fL + off, {0.96f, 0.0f}, {0.96f, 0.5f}, {0.99f, 0.5f}, {0.99f, 0.0f}, false);
        addQuad(verts, indices, fM, fR, fR + off, fM + off, {0.96f, 0.5f}, {0.96f, 1.0f}, {0.99f, 1.0f}, {0.99f, 0.5f}, false);
    }

    // 3. Flared waterproof snow skirt around outer base
    for (int s = 0; s < kTentSectors; ++s) {
        if (s >= kDoorSecMin && s <= kDoorSecMax) continue;
        float t0 = (static_cast<float>(s) / kTentSectors) * 2.0f * kPi;
        float t1 = (static_cast<float>(s + 1) / kTentSectors) * 2.0f * kPi;
        glm::vec3 top0(std::cos(t0) * radius, 0.08f, std::sin(t0) * radius);
        glm::vec3 top1(std::cos(t1) * radius, 0.08f, std::sin(t1) * radius);
        glm::vec3 bot0(std::cos(t0) * (radius + 0.30f), -0.18f, std::sin(t0) * (radius + 0.30f));
        glm::vec3 bot1(std::cos(t1) * (radius + 0.30f), -0.18f, std::sin(t1) * (radius + 0.30f));
        addQuad(verts, indices, bot0, top0, top1, bot1, {0.0f, 0.01f}, {0.0f, 0.04f}, {0.5f, 0.04f}, {0.5f, 0.01f}, false);
    }

    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createExpeditionTentPoles(const VulkanContext& ctx, float radius, float height) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    const float poleR = radius + 0.032f;
    const float poleH = height + 0.032f;

    // 1. Three crossing geodesic aluminum arches (0, 60, 120 deg)
    const float archAngles[3] = {0.0f, kPi / 3.0f, 2.0f * kPi / 3.0f};
    constexpr int kSegs = 20;
    for (float ang : archAngles) {
        float ca = std::cos(ang), sa = std::sin(ang);
        for (int i = 0; i < kSegs; ++i) {
            float t0 = static_cast<float>(i) / kSegs * kPi;
            float t1 = static_cast<float>(i + 1) / kSegs * kPi;
            glm::vec3 p0(ca * std::cos(t0) * poleR, std::sin(t0) * poleH, sa * std::cos(t0) * poleR);
            glm::vec3 p1(ca * std::cos(t1) * poleR, std::sin(t1) * poleH, sa * std::cos(t1) * poleR);
            addTubeSegment(verts, indices, p0, p1, 0.024f, 6);
        }
    }

    // 2. Vestibule front arch pole framing the entrance
    const float vestZ = radius + 0.63f;
    const float doorHalfW = std::cos(static_cast<float>(kDoorSecMin) / kTentSectors * 2.0f * kPi) * radius;
    const float doorArchH = std::sin(static_cast<float>(kDoorMaxRing) / kTentRings * (kPi * 0.5f)) * height;
    constexpr int kArchSegs = 12;
    for (int i = 0; i < kArchSegs; ++i) {
        float a0 = static_cast<float>(i) / kArchSegs * kPi;
        float a1 = static_cast<float>(i + 1) / kArchSegs * kPi;
        glm::vec3 p0(std::cos(a0) * doorHalfW, std::sin(a0) * (doorArchH + 0.05f), vestZ);
        glm::vec3 p1(std::cos(a1) * doorHalfW, std::sin(a1) * (doorArchH + 0.05f), vestZ);
        addTubeSegment(verts, indices, p0, p1, 0.022f, 6);
    }

    // 3. Four taut storm guy-lines anchored to snow stakes around the tent
    const float guyAngles[4] = {0.22f * kPi, 0.78f * kPi, 1.25f * kPi, 1.75f * kPi};
    for (float ga : guyAngles) {
        float cg = std::cos(ga), sg = std::sin(ga);
        glm::vec3 attach(cg * (radius * 0.76f), height * 0.52f, sg * (radius * 0.76f));
        glm::vec3 stakeTop(cg * (radius + 1.35f), 0.14f, sg * (radius + 1.35f));
        glm::vec3 stakeBot(cg * (radius + 1.42f), -0.35f, sg * (radius + 1.42f));
        addTubeSegment(verts, indices, attach, stakeTop, 0.008f, 4);
        addTubeSegment(verts, indices, stakeTop, stakeBot, 0.022f, 5);
    }

    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createExpeditionTentFlap(const VulkanContext& ctx, float radius, float height) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    // RFE 0.5.9.1: Realistic arched roll-up fabric entrance curtain in TOP-ARCH local space!
    // Origin (0,0,0) = top center of the doorway arch; curtain hangs DOWN from y=0 to y=-doorArchH
    // Scaling Y by (1.0 - openAnim) cleanly unzips & rolls the fabric upward into the top bundle!
    const float doorHalfW = std::cos(static_cast<float>(kDoorSecMin) / kTentSectors * 2.0f * kPi) * radius;
    const float doorArchH = std::sin(static_cast<float>(kDoorMaxRing) / kTentRings * (kPi * 0.5f)) * height;

    constexpr int kRows = 10;
    for (int r = 0; r < kRows; ++r) {
        float f0 = static_cast<float>(r) / kRows;
        float f1 = static_cast<float>(r + 1) / kRows;
        float y0 = std::sin(f0 * kPi * 0.5f) * doorArchH - doorArchH;
        float y1 = std::sin(f1 * kPi * 0.5f) * doorArchH - doorArchH;
        float half0 = doorHalfW * std::cos(f0 * kPi * 0.42f) + 0.02f;
        float half1 = doorHalfW * std::cos(f1 * kPi * 0.42f) + 0.02f;
        // Slight outward taut fabric billow
        float zCurve0 = std::sin(f0 * kPi) * 0.03f;
        float zCurve1 = std::sin(f1 * kPi) * 0.03f;
        float v0 = f0 * 0.72f;
        float v1 = f1 * 0.72f;

        // Left half & right half meet at a realistic central twin-zipper track (u = 0.96)!
        addQuad(verts, indices,
                {-half0, y0, zCurve0 + 0.015f}, {-half1, y1, zCurve1 + 0.015f},
                {0.0f,   y1, zCurve1 + 0.025f}, {0.0f,   y0, zCurve0 + 0.025f},
                {0.04f, v0}, {0.04f, v1}, {0.97f, v1}, {0.97f, v0}, true);
        addQuad(verts, indices,
                {0.0f,  y0, zCurve0 + 0.025f}, {0.0f,  y1, zCurve1 + 0.025f},
                {half1, y1, zCurve1 + 0.015f}, {half0, y0, zCurve0 + 0.015f},
                {0.97f, v0}, {0.97f, v1}, {0.04f, v1}, {0.04f, v0}, true);

        // Inner warm lining facing inside the tent (-Z)
        addQuad(verts, indices,
                {-half0, y0, zCurve0 - 0.015f}, {-half1, y1, zCurve1 - 0.015f},
                {half1,  y1, zCurve1 - 0.015f}, {half0,  y0, zCurve0 - 0.015f},
                {0.04f, 2.0f + v0}, {0.04f, 2.0f + v1}, {0.96f, 2.0f + v1}, {0.96f, 2.0f + v0}, false);
    }

    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createExpeditionTentRoll(const VulkanContext& ctx, float radius, float height) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    // Neatly rolled-up nylon door fabric bundle tied with two toggle straps at the top of the doorway arch
    const float doorHalfW = std::cos(static_cast<float>(kDoorSecMin) / kTentSectors * 2.0f * kPi) * radius;
    const float rollHalfW = doorHalfW * 0.56f;
    addTubeSegment(verts, indices, {-rollHalfW, 0.0f, 0.04f}, {rollHalfW, 0.0f, 0.04f}, 0.075f, 10);
    // Two dark tie-back toggle loops around the rolled bundle
    addTubeSegment(verts, indices, {-rollHalfW * 0.55f, -0.085f, 0.04f}, {-rollHalfW * 0.55f, 0.095f, 0.04f}, 0.012f, 5);
    addTubeSegment(verts, indices, { rollHalfW * 0.55f, -0.085f, 0.04f}, { rollHalfW * 0.55f, 0.095f, 0.04f}, 0.012f, 5);
    (void)height;

    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createExpeditionTentFloor(const VulkanContext& ctx, float radius) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    const float yFloor = 0.05f;
    uint32_t centerIdx = static_cast<uint32_t>(verts.size());
    verts.push_back({{0.0f, yFloor, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.5f, 0.5f}});
    for (int s = 0; s <= kTentSectors; ++s) {
        float th = (static_cast<float>(s) / kTentSectors) * 2.0f * kPi;
        float cx = std::cos(th), sz = std::sin(th);
        verts.push_back({{cx * radius, yFloor, sz * radius}, {0.0f, 1.0f, 0.0f}, {0.5f + cx * 0.5f, 0.5f + sz * 0.5f}});
    }
    for (int s = 0; s < kTentSectors; ++s) {
        indices.push_back(centerIdx);
        indices.push_back(centerIdx + 1 + s + 1);
        indices.push_back(centerIdx + 1 + s);
    }

    // Vestibule welcome floor extension (+Z)
    const float doorHalfW = std::cos(static_cast<float>(kDoorSecMin) / kTentSectors * 2.0f * kPi) * radius;
    addQuad(verts, indices,
            {-doorHalfW, yFloor, radius * 0.85f},
            {doorHalfW,  yFloor, radius * 0.85f},
            {doorHalfW,  yFloor, radius + 0.58f},
            {-doorHalfW, yFloor, radius + 0.58f},
            {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 0.4f}, {0.0f, 0.4f}, true);

    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

namespace {

void addBox(std::vector<MeshVertex>& verts, std::vector<uint32_t>& indices,
            const glm::vec3& center, const glm::vec3& halfExt) {
    glm::vec3 c = center, h = halfExt;
    glm::vec3 p000(c.x - h.x, c.y - h.y, c.z - h.z);
    glm::vec3 p100(c.x + h.x, c.y - h.y, c.z - h.z);
    glm::vec3 p110(c.x + h.x, c.y + h.y, c.z - h.z);
    glm::vec3 p010(c.x - h.x, c.y + h.y, c.z - h.z);
    glm::vec3 p001(c.x - h.x, c.y - h.y, c.z + h.z);
    glm::vec3 p101(c.x + h.x, c.y - h.y, c.z + h.z);
    glm::vec3 p111(c.x + h.x, c.y + h.y, c.z + h.z);
    glm::vec3 p011(c.x - h.x, c.y + h.y, c.z + h.z);
    addQuad(verts, indices, p001, p101, p111, p011, {0,0}, {1,0}, {1,1}, {0,1}, false); // +Z
    addQuad(verts, indices, p100, p000, p010, p110, {0,0}, {1,0}, {1,1}, {0,1}, false); // -Z
    addQuad(verts, indices, p101, p100, p110, p111, {0,0}, {1,0}, {1,1}, {0,1}, false); // +X
    addQuad(verts, indices, p000, p001, p011, p010, {0,0}, {1,0}, {1,1}, {0,1}, false); // -X
    addQuad(verts, indices, p011, p111, p110, p010, {0,0}, {1,0}, {1,1}, {0,1}, false); // +Y
    addQuad(verts, indices, p000, p100, p101, p001, {0,0}, {1,0}, {1,1}, {0,1}, false); // -Y
}

void addCylinderY(std::vector<MeshVertex>& verts, std::vector<uint32_t>& indices,
                  const glm::vec3& baseCenter, float radBot, float radTop, float height, int sides = 12) {
    uint32_t base = static_cast<uint32_t>(verts.size());
    for (int i = 0; i <= sides; ++i) {
        float u = static_cast<float>(i) / sides;
        float a = u * 2.0f * kPi;
        float ca = std::cos(a), sa = std::sin(a);
        glm::vec3 n = glm::normalize(glm::vec3(ca, 0.0f, sa));
        verts.push_back({baseCenter + glm::vec3(ca * radBot, 0.0f, sa * radBot), n, {u, 0.0f}});
        verts.push_back({baseCenter + glm::vec3(ca * radTop, height, sa * radTop), n, {u, 1.0f}});
    }
    for (int i = 0; i < sides; ++i) {
        uint32_t b0 = base + i * 2, t0 = b0 + 1, b1 = b0 + 2, t1 = b0 + 3;
        indices.push_back(b0); indices.push_back(t0); indices.push_back(b1);
        indices.push_back(b1); indices.push_back(t0); indices.push_back(t1);
    }
    // Top cap
    if (radTop > 1e-4f) {
        uint32_t cIdx = static_cast<uint32_t>(verts.size());
        verts.push_back({baseCenter + glm::vec3(0.0f, height, 0.0f), {0, 1, 0}, {0.5f, 0.5f}});
        for (int i = 0; i <= sides; ++i) {
            float a = static_cast<float>(i) / sides * 2.0f * kPi;
            verts.push_back({baseCenter + glm::vec3(std::cos(a) * radTop, height, std::sin(a) * radTop), {0, 1, 0}, {0.5f, 0.5f}});
        }
        for (int i = 0; i < sides; ++i) {
            indices.push_back(cIdx);
            indices.push_back(cIdx + 1 + i + 1);
            indices.push_back(cIdx + 1 + i);
        }
    }
}

void addEllipsoid(std::vector<MeshVertex>& verts, std::vector<uint32_t>& indices,
                  const glm::vec3& center, const glm::vec3& radii, int stacks = 8, int slices = 12) {
    uint32_t base = static_cast<uint32_t>(verts.size());
    for (int st = 0; st <= stacks; ++st) {
        float v = static_cast<float>(st) / stacks;
        float phi = v * kPi;
        for (int sl = 0; sl <= slices; ++sl) {
            float u = static_cast<float>(sl) / slices;
            float th = u * 2.0f * kPi;
            glm::vec3 d(std::sin(phi) * std::cos(th), std::cos(phi), std::sin(phi) * std::sin(th));
            glm::vec3 n = glm::normalize(d / glm::max(radii, glm::vec3(0.01f)));
            verts.push_back({center + d * radii, n, {u, v}});
        }
    }
    for (int st = 0; st < stacks; ++st) {
        for (int sl = 0; sl < slices; ++sl) {
            uint32_t a = base + st * (slices + 1) + sl;
            uint32_t b = a + 1;
            uint32_t c = base + (st + 1) * (slices + 1) + sl;
            uint32_t d = c + 1;
            indices.push_back(a); indices.push_back(c); indices.push_back(b);
            indices.push_back(b); indices.push_back(c); indices.push_back(d);
        }
    }
}

void addTorusY(std::vector<MeshVertex>& verts, std::vector<uint32_t>& indices,
               const glm::vec3& center, float majorR, float minorR, int majSegs = 16, int minSegs = 8) {
    uint32_t base = static_cast<uint32_t>(verts.size());
    for (int i = 0; i <= majSegs; ++i) {
        float u = static_cast<float>(i) / majSegs;
        float th = u * 2.0f * kPi;
        float ct = std::cos(th), st = std::sin(th);
        for (int j = 0; j <= minSegs; ++j) {
            float v = static_cast<float>(j) / minSegs;
            float ph = v * 2.0f * kPi;
            float cp = std::cos(ph), sp = std::sin(ph);
            float r = majorR + minorR * cp;
            glm::vec3 p(ct * r, minorR * sp, st * r);
            glm::vec3 n = glm::normalize(glm::vec3(ct * cp, sp, st * cp));
            verts.push_back({center + p, n, {u * 4.0f, v}});
        }
    }
    for (int i = 0; i < majSegs; ++i) {
        for (int j = 0; j < minSegs; ++j) {
            uint32_t a = base + i * (minSegs + 1) + j;
            uint32_t b = a + 1;
            uint32_t c = base + (i + 1) * (minSegs + 1) + j;
            uint32_t d = c + 1;
            indices.push_back(a); indices.push_back(c); indices.push_back(b);
            indices.push_back(b); indices.push_back(c); indices.push_back(d);
        }
    }
}

} // namespace

Mesh Mesh::createExpeditionCot(const VulkanContext& ctx) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    // Aluminum folding frame rails + 6 legs (length 1.98m along Z, width 0.78m along X)
    const float hw = 0.38f, hl = 0.98f, frameY = 0.16f;
    addTubeSegment(verts, indices, {-hw, frameY, -hl}, {-hw, frameY, hl}, 0.018f, 6);
    addTubeSegment(verts, indices, { hw, frameY, -hl}, { hw, frameY, hl}, 0.018f, 6);
    const float legZ[3] = {-0.78f, 0.0f, 0.78f};
    for (float lz : legZ) {
        addTubeSegment(verts, indices, {-hw, frameY, lz}, {-hw + 0.04f, 0.0f, lz}, 0.016f, 6);
        addTubeSegment(verts, indices, { hw, frameY, lz}, { hw - 0.04f, 0.0f, lz}, 0.016f, 6);
        addTubeSegment(verts, indices, {-hw, frameY - 0.01f, lz}, {hw, frameY - 0.01f, lz}, 0.015f, 6);
    }
    // Thick insulated alpine sleeping pad resting on the cot frame
    addBox(verts, indices, {0.0f, frameY + 0.045f, 0.0f}, {hw + 0.02f, 0.045f, hl + 0.02f});

    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createSleepingBagAndPillow(const VulkanContext& ctx) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    // Puffy baffled expedition down sleeping bag (7 plump horizontal down chambers along Z)
    constexpr int kBaffles = 7;
    for (int i = 0; i < kBaffles; ++i) {
        float frac = static_cast<float>(i) / (kBaffles - 1); // 0 = foot (+Z), 1 = chest/shoulders (-Z)
        float z = 0.72f - frac * 1.18f;
        float w = 0.28f + std::sin(frac * kPi * 0.85f + 0.25f) * 0.10f;
        float h = 0.10f + std::sin(frac * kPi * 0.80f + 0.2f) * 0.045f;
        addEllipsoid(verts, indices, {0.0f, 0.28f + h * 0.35f, z}, {w, h, 0.145f}, 7, 12);
    }
    // Cozy contoured mummy hood & soft down pillow at the head end (-Z)
    addEllipsoid(verts, indices, {0.0f, 0.30f, -0.72f}, {0.30f, 0.11f, 0.20f}, 8, 12);
    addEllipsoid(verts, indices, {0.0f, 0.34f, -0.68f}, {0.24f, 0.09f, 0.15f}, 8, 12);

    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createCampStoveAndThermos(const VulkanContext& ctx) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    // 1. Isobutane expedition fuel canister + burner head + pot supports at (0, 0, 0)
    addCylinderY(verts, indices, {0.0f, 0.0f, 0.0f}, 0.075f, 0.072f, 0.11f, 12);
    addCylinderY(verts, indices, {0.0f, 0.11f, 0.0f}, 0.025f, 0.032f, 0.045f, 10);
    // 3 folding metal pot-support arms
    for (int i = 0; i < 3; ++i) {
        float a = static_cast<float>(i) * (2.0f * kPi / 3.0f);
        addTubeSegment(verts, indices, {std::cos(a) * 0.025f, 0.145f, std::sin(a) * 0.025f},
                       {std::cos(a) * 0.085f, 0.165f, std::sin(a) * 0.085f}, 0.006f, 4);
    }
    // 2. Titanium/steel expedition tea kettle/pot sitting on the burner
    addCylinderY(verts, indices, {0.0f, 0.168f, 0.0f}, 0.082f, 0.078f, 0.125f, 14);
    addEllipsoid(verts, indices, {0.0f, 0.295f, 0.0f}, {0.075f, 0.022f, 0.075f}, 5, 12); // Kettle lid
    // 3. Insulated vacuum thermos bottle & camp mug right beside the stove
    addCylinderY(verts, indices, {0.26f, 0.0f, 0.08f}, 0.052f, 0.050f, 0.26f, 12);
    addCylinderY(verts, indices, {0.26f, 0.26f, 0.08f}, 0.046f, 0.042f, 0.055f, 12); // Thermos cap
    addCylinderY(verts, indices, {-0.22f, 0.0f, 0.14f}, 0.048f, 0.048f, 0.095f, 12); // Steaming tea mug

    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createStoveFlame(const VulkanContext& ctx) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    // Ring of glowing blue butane flame jets right under the kettle (y = 0.152..0.178)
    addTorusY(verts, indices, {0.0f, 0.158f, 0.0f}, 0.042f, 0.013f, 14, 6);
    addEllipsoid(verts, indices, {0.0f, 0.162f, 0.0f}, {0.048f, 0.018f, 0.048f}, 5, 10);

    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createExpeditionGearPile(const VulkanContext& ctx) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    // 1. 75L Himalayan expedition backpack (upright-leaning)
    addBox(verts, indices, {0.0f, 0.32f, 0.0f}, {0.22f, 0.32f, 0.16f});
    addEllipsoid(verts, indices, {0.0f, 0.66f, 0.0f}, {0.21f, 0.10f, 0.15f}, 6, 10); // Top lid pocket
    addBox(verts, indices, {0.0f, 0.24f, 0.17f}, {0.15f, 0.16f, 0.05f});             // Front crampon pouch

    // 2. Twin high-altitude oxygen cylinders + brass regulator valves
    addCylinderY(verts, indices, {-0.38f, 0.0f, 0.16f}, 0.072f, 0.072f, 0.48f, 12);
    addEllipsoid(verts, indices, {-0.38f, 0.48f, 0.16f}, {0.072f, 0.06f, 0.072f}, 5, 10);
    addCylinderY(verts, indices, {-0.38f, 0.54f, 0.16f}, 0.022f, 0.022f, 0.07f, 8);

    addCylinderY(verts, indices, {-0.22f, 0.0f, 0.24f}, 0.072f, 0.072f, 0.48f, 12);
    addEllipsoid(verts, indices, {-0.22f, 0.48f, 0.24f}, {0.072f, 0.06f, 0.072f}, 5, 10);
    addCylinderY(verts, indices, {-0.22f, 0.54f, 0.24f}, 0.022f, 0.022f, 0.07f, 8);

    // 3. Coiled 50m dynamic climbing rope (stacked double torus coil on floor)
    addTorusY(verts, indices, {0.38f, 0.045f, 0.22f}, 0.20f, 0.036f, 16, 8);
    addTorusY(verts, indices, {0.38f, 0.105f, 0.22f}, 0.19f, 0.034f, 16, 8);

    // 4. Mountaineering ice axe leaning against the backpack
    addTubeSegment(verts, indices, {0.26f, 0.02f, -0.04f}, {0.10f, 0.78f, -0.14f}, 0.015f, 6); // Shaft
    addTubeSegment(verts, indices, {-0.04f, 0.79f, -0.14f}, {0.24f, 0.76f, -0.14f}, 0.016f, 5); // Pick + adze head

    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createTentLantern(const VulkanContext& ctx) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    // Hanging LED/gas expedition lantern suspended from tent ceiling apex (origin = ceiling hook y=0)
    // Housing/cord uses uv.y <= 0.4; glowing warm-amber lantern globe uses uv.y >= 0.6
    addTubeSegment(verts, indices, {0.0f, 0.0f, 0.0f}, {0.0f, -0.22f, 0.0f}, 0.006f, 5);
    // Top metal reflector cap
    addCylinderY(verts, indices, {0.0f, -0.26f, 0.0f}, 0.075f, 0.042f, 0.045f, 12);
    // Bottom brass battery/gas base
    addCylinderY(verts, indices, {0.0f, -0.43f, 0.0f}, 0.056f, 0.062f, 0.045f, 12);
    // Normalize housing UVs into [0.0..0.35] so shader keeps metal cap dark
    for (auto& v : verts) v.uv.y = 0.2f;

    // Glowing lantern glass globe (y = -0.385 .. -0.260)
    size_t globeStart = verts.size();
    addCylinderY(verts, indices, {0.0f, -0.385f, 0.0f}, 0.054f, 0.058f, 0.125f, 12);
    addEllipsoid(verts, indices, {0.0f, -0.322f, 0.0f}, {0.062f, 0.065f, 0.062f}, 6, 12);
    for (size_t i = globeStart; i < verts.size(); ++i) verts[i].uv.y = 0.85f;

    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createSupplyCrate(const VulkanContext& ctx) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    // Rugged Himalayan expedition cargo crate (0.88m x 0.52m x 0.58m) + reinforced lid & corner battens
    addBox(verts, indices, {0.0f, 0.25f, 0.0f}, {0.42f, 0.23f, 0.27f});
    addBox(verts, indices, {0.0f, 0.50f, 0.0f}, {0.45f, 0.035f, 0.30f}); // Overhanging lid
    // Corner vertical wooden/polymer reinforcement battens
    const float sx[2] = {-0.41f, 0.41f};
    const float sz[2] = {-0.26f, 0.26f};
    for (float x : sx) {
        for (float z : sz) {
            addBox(verts, indices, {x, 0.25f, z}, {0.032f, 0.245f, 0.032f});
        }
    }

    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createPrayerFlagLine(const VulkanContext& ctx, float span) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    const float halfS = span * 0.5f;
    const float poleH = 2.65f;
    // Two end poles
    addTubeSegment(verts, indices, {-halfS, -0.20f, 0.0f}, {-halfS, poleH, 0.0f}, 0.035f, 6);
    addTubeSegment(verts, indices, { halfS, -0.20f, 0.0f}, { halfS, poleH, 0.0f}, 0.035f, 6);

    // Catenary rope + 11 fluttering Himalayan prayer flags
    constexpr int kSegs = 12;
    auto ropePt = [&](float t) -> glm::vec3 {
        float x = -halfS + t * span;
        float sag = 4.0f * t * (1.0f - t) * 0.58f;
        return {x, poleH - 0.12f - sag, 0.0f};
    };
    for (int i = 0; i < kSegs; ++i) {
        float t0 = static_cast<float>(i) / kSegs;
        float t1 = static_cast<float>(i + 1) / kSegs;
        glm::vec3 p0 = ropePt(t0);
        glm::vec3 p1 = ropePt(t1);
        addTubeSegment(verts, indices, p0, p1, 0.008f, 4);

        // Hang a double-sided prayer flag panel from each segment (skip outermost tiny margin)
        if (i >= 1 && i <= kSegs - 2) {
            float wave = ((i & 1) ? 0.10f : -0.09f);
            glm::vec3 b0(p0.x + 0.05f, p0.y - 0.36f, wave);
            glm::vec3 b1(p1.x - 0.05f, p1.y - 0.36f, -wave * 0.6f);
            glm::vec3 tA(p0.x + 0.05f, p0.y, 0.0f);
            glm::vec3 tB(p1.x - 0.05f, p1.y, 0.0f);
            float uCol = static_cast<float>(i % 5) / 5.0f;
            addQuad(verts, indices, b0, tA, tB, b1, {uCol, 0.0f}, {uCol, 1.0f}, {uCol + 0.18f, 1.0f}, {uCol + 0.18f, 0.0f}, false);
            addQuad(verts, indices, b0, tA, tB, b1, {uCol, 0.0f}, {uCol, 1.0f}, {uCol + 0.18f, 1.0f}, {uCol + 0.18f, 0.0f}, true);
        }
    }

    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createTentSnowPlatform(const VulkanContext& ctx, float radius) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    // RFE 0.5.9.1: Level hand-shoveled 3D packed-snow terrace under each tent + deep sloped embankment
    constexpr int kSides = 24;
    const float yTop = 0.02f;
    const float yBot = -4.50f;
    const float rOuter = radius + 2.10f;

    // Top flat packed-snow circle
    uint32_t cIdx = static_cast<uint32_t>(verts.size());
    verts.push_back({{0.0f, yTop, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.5f, 0.5f}});
    for (int s = 0; s <= kSides; ++s) {
        float th = (static_cast<float>(s) / kSides) * 2.0f * kPi;
        float cx = std::cos(th), sz = std::sin(th);
        verts.push_back({{cx * radius, yTop, sz * radius}, {0.0f, 1.0f, 0.0f}, {0.5f + cx * 0.5f, 0.5f + sz * 0.5f}});
    }
    for (int s = 0; s < kSides; ++s) {
        indices.push_back(cIdx);
        indices.push_back(cIdx + 1 + s + 1);
        indices.push_back(cIdx + 1 + s);
    }

    // Sloped snowy embankment skirt anchoring the terrace cleanly into steep mountain slopes
    for (int s = 0; s < kSides; ++s) {
        float t0 = (static_cast<float>(s) / kSides) * 2.0f * kPi;
        float t1 = (static_cast<float>(s + 1) / kSides) * 2.0f * kPi;
        glm::vec3 top0(std::cos(t0) * radius, yTop, std::sin(t0) * radius);
        glm::vec3 top1(std::cos(t1) * radius, yTop, std::sin(t1) * radius);
        glm::vec3 bot0(std::cos(t0) * rOuter, yBot, std::sin(t0) * rOuter);
        glm::vec3 bot1(std::cos(t1) * rOuter, yBot, std::sin(t1) * rOuter);
        float u0 = static_cast<float>(s) / kSides * 4.0f;
        float u1 = static_cast<float>(s + 1) / kSides * 4.0f;
        addQuad(verts, indices, bot0, top0, top1, bot1, {u0, 0.0f}, {u0, 1.0f}, {u1, 1.0f}, {u1, 0.0f}, false);
    }

    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createFlareStick(const VulkanContext& ctx) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    // Compact red pyrotechnic rescue flare body (uv.y <= 0.4) + blazing magnesium tip (uv.y >= 0.7)
    addCylinderY(verts, indices, {0.0f, 0.0f, 0.0f}, 0.024f, 0.024f, 0.24f, 10);
    for (auto& v : verts) v.uv.y = 0.2f;
    size_t tipStart = verts.size();
    addEllipsoid(verts, indices, {0.0f, 0.255f, 0.0f}, {0.036f, 0.042f, 0.036f}, 6, 10);
    for (size_t i = tipStart; i < verts.size(); ++i) verts[i].uv.y = 0.9f;

    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createSmokePuff(const VulkanContext& ctx) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;
    addEllipsoid(verts, indices, {0.0f, 0.0f, 0.0f}, {0.35f, 0.28f, 0.35f}, 6, 10);
    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createFlagPole(const VulkanContext& ctx, float height) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    // 6-sided pole
    constexpr int kSides = 6;
    constexpr float kR = 0.045f;
    for (int i = 0; i <= kSides; ++i) {
        float a = static_cast<float>(i) / kSides * 2.0f * kPi;
        float cx = std::cos(a) * kR, cz = std::sin(a) * kR;
        glm::vec3 n = glm::normalize(glm::vec3(cx, 0.0f, cz));
        verts.push_back({{cx, 0.0f, cz}, n, {0.0f, 0.0f}});
        verts.push_back({{cx, height, cz}, n, {0.0f, 1.0f}});
    }
    for (int i = 0; i < kSides; ++i) {
        uint32_t b0 = i * 2, t0 = b0 + 1, b1 = b0 + 2, t1 = b0 + 3;
        indices.push_back(b0); indices.push_back(t0); indices.push_back(b1);
        indices.push_back(b1); indices.push_back(t0); indices.push_back(t1);
    }

    // Waving flag banner near top
    uint32_t fBase = static_cast<uint32_t>(verts.size());
    verts.push_back({{0.0f, height - 0.05f, 0.0f}, {0, 0, 1}, {0, 0}});
    verts.push_back({{0.0f, height - 0.55f, 0.0f}, {0, 0, 1}, {0, 1}});
    verts.push_back({{0.45f, height - 0.18f, 0.12f}, {0, 0, 1}, {0.5f, 0.2f}});
    verts.push_back({{0.92f, height - 0.30f, -0.08f}, {0, 0, 1}, {1, 0.5f}});
    indices.push_back(fBase + 0); indices.push_back(fBase + 1); indices.push_back(fBase + 2);
    indices.push_back(fBase + 2); indices.push_back(fBase + 1); indices.push_back(fBase + 3);

    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createRockBoulder(const VulkanContext& ctx, float radius, uint32_t seed) {
    constexpr int kStacks = 6;
    constexpr int kSlices = 10;
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    auto hashF = [seed](int a, int b) {
        uint32_t h = static_cast<uint32_t>(a * 73856093 ^ b * 19349663 ^ seed * 83492791);
        h = (h ^ (h >> 13)) * 1274126177u;
        return static_cast<float>((h ^ (h >> 16)) & 0xFFFF) / 65535.0f;
    };

    for (int st = 0; st <= kStacks; ++st) {
        float v = static_cast<float>(st) / kStacks;
        float phi = v * kPi;
        for (int sl = 0; sl <= kSlices; ++sl) {
            float u = static_cast<float>(sl) / kSlices;
            float theta = u * 2.0f * kPi;
            float disp = 0.72f + 0.48f * hashF(st, sl % kSlices);
            glm::vec3 dir(std::sin(phi) * std::cos(theta), std::cos(phi), std::sin(phi) * std::sin(theta));
            glm::vec3 p = dir * (radius * disp);
            p.y *= 0.68f;
            verts.push_back({p, dir, {u, v}});
        }
    }

    for (int st = 0; st < kStacks; ++st) {
        for (int sl = 0; sl < kSlices; ++sl) {
            uint32_t a = st * (kSlices + 1) + sl;
            uint32_t b = a + 1;
            uint32_t c = (st + 1) * (kSlices + 1) + sl;
            uint32_t d = c + 1;
            indices.push_back(a); indices.push_back(c); indices.push_back(b);
            indices.push_back(b); indices.push_back(c); indices.push_back(d);
        }
    }

    computeFlatNormals(verts, indices);
    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createAluminumLadder(const VulkanContext& ctx, float length, float width) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    float halfL = length * 0.5f;
    float halfW = width * 0.5f;
    // Twin brushed-aluminum side rails with subtle realistic load arch + end anchor stakes
    constexpr int kRailSegs = 8;
    for (int side = -1; side <= 1; side += 2) {
        float x = static_cast<float>(side) * halfW;
        for (int i = 0; i < kRailSegs; ++i) {
            float t0 = static_cast<float>(i) / kRailSegs;
            float t1 = static_cast<float>(i + 1) / kRailSegs;
            float z0 = -halfL + t0 * length;
            float z1 = -halfL + t1 * length;
            float y0 = 0.04f + 4.0f * t0 * (1.0f - t0) * 0.07f;
            float y1 = 0.04f + 4.0f * t1 * (1.0f - t1) * 0.07f;
            addTubeSegment(verts, indices, {x, y0, z0}, {x, y1, z1}, 0.032f, 6);
        }
        // Ice anchor pickets driven into glacier rim at both ends
        addTubeSegment(verts, indices, {x, -0.35f, -halfL + 0.12f}, {x, 0.22f, -halfL + 0.12f}, 0.018f, 5);
        addTubeSegment(verts, indices, {x, -0.35f,  halfL - 0.12f}, {x, 0.22f,  halfL - 0.12f}, 0.018f, 5);
    }

    // Aluminum rungs every ~0.30m + safety rope handrails on both sides
    int numRungs = std::max(6, static_cast<int>(length / 0.30f));
    for (int r = 0; r <= numRungs; ++r) {
        float t = static_cast<float>(r) / static_cast<float>(numRungs);
        float z = -halfL + 0.14f + t * (length - 0.28f);
        float u = (z + halfL) / length;
        float y = 0.04f + 4.0f * u * (1.0f - u) * 0.07f;
        addTubeSegment(verts, indices, {-halfW, y, z}, {halfW, y, z}, 0.020f, 6);
    }
    // Fixed guide-rope posts & safety line along right rail
    addTubeSegment(verts, indices, {halfW + 0.05f, 0.0f, -halfL + 0.15f}, {halfW + 0.05f, 0.95f, -halfL + 0.15f}, 0.016f, 5);
    addTubeSegment(verts, indices, {halfW + 0.05f, 0.0f,  halfL - 0.15f}, {halfW + 0.05f, 0.95f,  halfL - 0.15f}, 0.016f, 5);
    addTubeSegment(verts, indices, {halfW + 0.05f, 0.92f, -halfL + 0.15f}, {halfW + 0.05f, 0.92f,  halfL - 0.15f}, 0.012f, 5);

    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createSnowBridge(const VulkanContext& ctx, float length, float width) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    constexpr int kSegZ = 10;
    constexpr int kSegX = 4;
    float halfL = length * 0.5f;
    float halfW = width * 0.5f;

    auto topY = [&](float u, float v) -> float {
        float arch = 4.0f * v * (1.0f - v) * 0.22f;
        float crown = (1.0f - std::pow(std::abs(u * 2.0f - 1.0f), 2.0f)) * 0.10f;
        float ripple = std::sin(v * 14.0f + u * 6.0f) * 0.025f;
        return arch + crown + ripple;
    };
    auto botY = [&](float u, float v) -> float {
        float arch = 4.0f * v * (1.0f - v) * 0.52f;
        float thick = 0.55f - 4.0f * v * (1.0f - v) * 0.25f;
        return arch - thick - (1.0f - std::abs(u * 2.0f - 1.0f)) * 0.12f;
    };

    for (int iz = 0; iz < kSegZ; ++iz) {
        float v0 = static_cast<float>(iz) / kSegZ;
        float v1 = static_cast<float>(iz + 1) / kSegZ;
        float z0 = -halfL + v0 * length;
        float z1 = -halfL + v1 * length;
        for (int ix = 0; ix < kSegX; ++ix) {
            float u0 = static_cast<float>(ix) / kSegX;
            float u1 = static_cast<float>(ix + 1) / kSegX;
            float x0 = -halfW + u0 * width;
            float x1 = -halfW + u1 * width;

            glm::vec3 t00(x0, topY(u0, v0), z0), t10(x1, topY(u1, v0), z0);
            glm::vec3 t01(x0, topY(u0, v1), z1), t11(x1, topY(u1, v1), z1);
            glm::vec3 b00(x0, botY(u0, v0), z0), b10(x1, botY(u1, v0), z0);
            glm::vec3 b01(x0, botY(u0, v1), z1), b11(x1, botY(u1, v1), z1);

            addQuad(verts, indices, t00, t01, t11, t10, {u0, v0}, {u0, v1}, {u1, v1}, {u1, v0}, false);
            addQuad(verts, indices, b00, b10, b11, b01, {u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}, false);
            if (ix == 0) addQuad(verts, indices, b00, b01, t01, t00, {0, v0}, {0, v1}, {1, v1}, {1, v0}, false);
            if (ix == kSegX - 1) addQuad(verts, indices, b10, t10, t11, b11, {0, v0}, {1, v0}, {1, v1}, {0, v1}, false);
        }
    }

    computeFlatNormals(verts, indices);
    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createUnitRopeSegment(const VulkanContext& ctx) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;
    addTubeSegment(verts, indices, {0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}, 0.026f, 6);
    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createAlpinistFigure(const VulkanContext& ctx) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    auto addPart = [&](const glm::vec3& c, const glm::vec3& halfExt) {
        glm::vec3 p000 = c + glm::vec3(-halfExt.x, -halfExt.y, -halfExt.z);
        glm::vec3 p100 = c + glm::vec3( halfExt.x, -halfExt.y, -halfExt.z);
        glm::vec3 p110 = c + glm::vec3( halfExt.x,  halfExt.y, -halfExt.z);
        glm::vec3 p010 = c + glm::vec3(-halfExt.x,  halfExt.y, -halfExt.z);
        glm::vec3 p001 = c + glm::vec3(-halfExt.x, -halfExt.y,  halfExt.z);
        glm::vec3 p101 = c + glm::vec3( halfExt.x, -halfExt.y,  halfExt.z);
        glm::vec3 p111 = c + glm::vec3( halfExt.x,  halfExt.y,  halfExt.z);
        glm::vec3 p011 = c + glm::vec3(-halfExt.x,  halfExt.y,  halfExt.z);
        addQuad(verts, indices, p001, p101, p111, p011, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, p100, p000, p010, p110, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, p000, p001, p011, p010, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, p101, p100, p110, p111, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, p011, p111, p110, p010, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, p000, p100, p101, p001, {0,0}, {1,0}, {1,1}, {0,1}, false);
    };

    // High-altitude insulated boots + legs (striding forward along +Z)
    addTubeSegment(verts, indices, {-0.13f, 0.04f,  0.10f}, {-0.12f, 0.84f,  0.02f}, 0.085f, 7);
    addTubeSegment(verts, indices, { 0.13f, 0.04f, -0.10f}, { 0.12f, 0.84f, -0.02f}, 0.085f, 7);
    addPart({-0.13f, 0.06f,  0.15f}, {0.08f, 0.06f, 0.15f});
    addPart({ 0.13f, 0.06f, -0.05f}, {0.08f, 0.06f, 0.15f});

    // Puffy 8000m down expedition suit torso
    addPart({0.0f, 1.14f, 0.0f}, {0.23f, 0.31f, 0.16f});

    // Heavy 75L expedition backpack + oxygen cylinder strapped on back (-Z)
    addPart({0.0f, 1.18f, -0.24f}, {0.19f, 0.30f, 0.12f});
    addTubeSegment(verts, indices, {0.12f, 0.96f, -0.34f}, {0.12f, 1.48f, -0.34f}, 0.055f, 7);

    // Arms + right-hand trekking/ice-axe staff
    addTubeSegment(verts, indices, {-0.24f, 1.38f, 0.02f}, {-0.30f, 0.96f, 0.16f}, 0.065f, 6);
    addTubeSegment(verts, indices, { 0.24f, 1.38f, 0.02f}, { 0.30f, 1.02f, 0.22f}, 0.065f, 6);
    addTubeSegment(verts, indices, { 0.31f, 0.02f, 0.34f}, { 0.30f, 1.18f, 0.20f}, 0.018f, 5); // Ice axe shaft
    addPart({0.30f, 1.18f, 0.24f}, {0.02f, 0.025f, 0.13f}); // Ice axe pick head

    // Helmeted head + goggles visor (+Z)
    addPart({0.0f, 1.60f, 0.02f}, {0.12f, 0.14f, 0.13f});
    addPart({0.0f, 1.63f, 0.14f}, {0.10f, 0.045f, 0.03f});

    computeFlatNormals(verts, indices);
    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createHeadlampOrb(const VulkanContext& ctx) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;
    constexpr int kRings = 6;
    constexpr int kSectors = 10;
    constexpr float kR = 0.075f;
    for (int r = 0; r <= kRings; ++r) {
        float v = static_cast<float>(r) / kRings;
        float phi = (v - 0.5f) * kPi;
        float y = std::sin(phi) * kR;
        float ringR = std::cos(phi) * kR;
        for (int s = 0; s <= kSectors; ++s) {
            float u = static_cast<float>(s) / kSectors;
            float theta = u * 2.0f * kPi;
            glm::vec3 p(std::cos(theta) * ringR, y, std::sin(theta) * ringR);
            glm::vec3 n = glm::normalize(p);
            verts.push_back({p, n, {u, v}});
        }
    }
    for (int r = 0; r < kRings; ++r) {
        for (int s = 0; s < kSectors; ++s) {
            uint32_t a = r * (kSectors + 1) + s;
            uint32_t b = a + 1;
            uint32_t c = (r + 1) * (kSectors + 1) + s;
            uint32_t d = c + 1;
            indices.push_back(a); indices.push_back(c); indices.push_back(b);
            indices.push_back(b); indices.push_back(c); indices.push_back(d);
        }
    }
    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createRescueHelicopterBody(const VulkanContext& ctx) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    auto addPart = [&](const glm::vec3& c, const glm::vec3& h) {
        glm::vec3 p000 = c + glm::vec3(-h.x, -h.y, -h.z);
        glm::vec3 p100 = c + glm::vec3( h.x, -h.y, -h.z);
        glm::vec3 p110 = c + glm::vec3( h.x,  h.y, -h.z);
        glm::vec3 p010 = c + glm::vec3(-h.x,  h.y, -h.z);
        glm::vec3 p001 = c + glm::vec3(-h.x, -h.y,  h.z);
        glm::vec3 p101 = c + glm::vec3( h.x, -h.y,  h.z);
        glm::vec3 p111 = c + glm::vec3( h.x,  h.y,  h.z);
        glm::vec3 p011 = c + glm::vec3(-h.x,  h.y,  h.z);
        addQuad(verts, indices, p001, p101, p111, p011, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, p100, p000, p010, p110, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, p000, p001, p011, p010, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, p101, p100, p110, p111, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, p011, p111, p110, p010, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, p000, p100, p101, p001, {0,0}, {1,0}, {1,1}, {0,1}, false);
    };

    // Forward is +Z: Main cabin fuselage + tapered cockpit nose + turbine cowling
    addPart({0.0f, 0.35f,  0.30f}, {0.95f, 0.80f, 1.65f});
    addPart({0.0f, 0.12f,  2.10f}, {0.72f, 0.56f, 0.72f});
    addPart({0.0f, 1.18f, -0.10f}, {0.62f, 0.36f, 1.35f}); // Top turbine cowling
    addTubeSegment(verts, indices, {0.0f, 1.48f, 0.15f}, {0.0f, 2.02f, 0.15f}, 0.14f, 8); // Main rotor mast

    // Long slender tail boom (-Z) + vertical tail fin + horizontal stabilizers
    addTubeSegment(verts, indices, {0.0f, 0.58f, -1.20f}, {0.0f, 0.78f, -5.65f}, 0.24f, 8);
    addPart({0.0f, 1.25f, -5.55f}, {0.08f, 0.92f, 0.44f}); // Vertical tail fin
    addPart({0.0f, 0.78f, -4.35f}, {1.15f, 0.06f, 0.26f}); // Horizontal stabilizer wings

    // Twin tubular alpine landing skids + crossbars
    for (float side : {-1.0f, 1.0f}) {
        float sx = side * 1.12f;
        addTubeSegment(verts, indices, {sx, -0.95f, -1.65f}, {sx, -0.95f, 2.35f}, 0.065f, 6);
        addTubeSegment(verts, indices, {sx, -0.95f,  2.35f}, {sx, -0.68f, 2.75f}, 0.060f, 6); // Upturned skid tip
        addTubeSegment(verts, indices, {sx * 0.65f, -0.35f,  0.95f}, {sx, -0.95f,  1.05f}, 0.055f, 6);
        addTubeSegment(verts, indices, {sx * 0.65f, -0.35f, -0.85f}, {sx, -0.95f, -0.95f}, 0.055f, 6);
    }

    // Under-nose searchlight gimbal pod
    addPart({0.0f, -0.45f, 2.35f}, {0.20f, 0.18f, 0.24f});

    computeFlatNormals(verts, indices);
    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createHelicopterRotor(const VulkanContext& ctx) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    // Central rotor hub
    addTubeSegment(verts, indices, {0.0f, -0.06f, 0.0f}, {0.0f, 0.12f, 0.0f}, 0.26f, 8);

    // 3 long aerodynamic main rotor blades (radius 5.2m)
    for (int b = 0; b < 3; ++b) {
        float ang = static_cast<float>(b) * (2.0f * kPi / 3.0f);
        glm::vec3 dir(std::cos(ang), 0.0f, std::sin(ang));
        glm::vec3 perp(-dir.z, 0.0f, dir.x);
        glm::vec3 p0 = dir * 0.25f;
        glm::vec3 p1 = dir * 5.20f;
        float halfW = 0.16f;
        glm::vec3 a = p0 - perp * halfW;
        glm::vec3 c = p0 + perp * halfW;
        glm::vec3 d = p1 + perp * halfW;
        glm::vec3 e = p1 - perp * halfW;
        addQuad(verts, indices, a, e, d, c, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, a - glm::vec3(0, 0.03f, 0), c - glm::vec3(0, 0.03f, 0),
                d - glm::vec3(0, 0.03f, 0), e - glm::vec3(0, 0.03f, 0), {0,0}, {0,1}, {1,1}, {1,0}, false);
    }

    computeFlatNormals(verts, indices);
    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createFirstPersonIceAxe(const VulkanContext& ctx) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    auto addPart = [&](const glm::vec3& c, const glm::vec3& h) {
        glm::vec3 p000 = c + glm::vec3(-h.x, -h.y, -h.z);
        glm::vec3 p100 = c + glm::vec3( h.x, -h.y, -h.z);
        glm::vec3 p110 = c + glm::vec3( h.x,  h.y, -h.z);
        glm::vec3 p010 = c + glm::vec3(-h.x,  h.y, -h.z);
        glm::vec3 p001 = c + glm::vec3(-h.x, -h.y,  h.z);
        glm::vec3 p101 = c + glm::vec3( h.x, -h.y,  h.z);
        glm::vec3 p111 = c + glm::vec3( h.x,  h.y,  h.z);
        glm::vec3 p011 = c + glm::vec3(-h.x,  h.y,  h.z);
        addQuad(verts, indices, p001, p101, p111, p011, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, p100, p000, p010, p110, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, p000, p001, p011, p010, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, p101, p100, p110, p111, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, p011, p111, p110, p010, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, p000, p100, p101, p001, {0,0}, {1,0}, {1,1}, {0,1}, false);
    };

    // Insulated expedition down sleeve + alpine climbing glove gripping the shaft (local -Z = forward into scene)
    addTubeSegment(verts, indices, {0.10f, -0.34f, 0.24f}, {0.02f, -0.08f, 0.04f}, 0.052f, 8);
    addPart({0.00f, -0.05f, 0.00f}, {0.044f, 0.048f, 0.056f}); // Heavy grip mitten

    // Anodized aluminum mountaineering ice-axe shaft + rubber grip + bottom spike
    addTubeSegment(verts, indices, {0.0f, -0.26f, 0.02f}, {0.0f, 0.26f, -0.04f}, 0.014f, 7);
    addTubeSegment(verts, indices, {0.0f, -0.31f, 0.03f}, {0.0f, -0.25f, 0.02f}, 0.009f, 6);

    // Forged steel curved ice-pick (pointing forward -Z) + flat snow adze (+Z)
    addPart({0.0f, 0.265f, -0.05f}, {0.012f, 0.020f, 0.045f}); // Head crown
    addPart({0.0f, 0.252f, -0.145f}, {0.007f, 0.015f, 0.068f}); // Pick blade
    addPart({0.0f, 0.232f, -0.215f}, {0.005f, 0.011f, 0.028f}); // Curved pick tip
    addPart({0.0f, 0.262f,  0.035f}, {0.028f, 0.008f, 0.042f}); // Wide rear snow adze

    computeFlatNormals(verts, indices);
    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createFirstPersonGpsCompass(const VulkanContext& ctx) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    auto addPart = [&](const glm::vec3& c, const glm::vec3& h) {
        glm::vec3 p000 = c + glm::vec3(-h.x, -h.y, -h.z);
        glm::vec3 p100 = c + glm::vec3( h.x, -h.y, -h.z);
        glm::vec3 p110 = c + glm::vec3( h.x,  h.y, -h.z);
        glm::vec3 p010 = c + glm::vec3(-h.x,  h.y, -h.z);
        glm::vec3 p001 = c + glm::vec3(-h.x, -h.y,  h.z);
        glm::vec3 p101 = c + glm::vec3( h.x, -h.y,  h.z);
        glm::vec3 p111 = c + glm::vec3( h.x,  h.y,  h.z);
        glm::vec3 p011 = c + glm::vec3(-h.x,  h.y,  h.z);
        addQuad(verts, indices, p001, p101, p111, p011, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, p100, p000, p010, p110, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, p000, p001, p011, p010, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, p101, p100, p110, p111, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, p011, p111, p110, p010, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, p000, p100, p101, p001, {0,0}, {1,0}, {1,1}, {0,1}, false);
    };

    // Left expedition forearm sleeve + gripping glove
    addTubeSegment(verts, indices, {-0.12f, -0.28f, 0.22f}, {-0.02f, -0.05f, 0.04f}, 0.050f, 8);
    addPart({-0.01f, -0.03f, 0.01f}, {0.046f, 0.040f, 0.048f});

    // Rugged expedition satellite GPS / Compass chassis + top quad-helix GPS antenna + screen bezel
    addPart({0.0f, 0.045f, -0.02f}, {0.038f, 0.068f, 0.018f});
    addTubeSegment(verts, indices, {0.024f, 0.110f, -0.022f}, {0.024f, 0.168f, -0.026f}, 0.0085f, 6);
    addPart({0.0f, 0.062f, -0.001f}, {0.028f, 0.034f, 0.004f}); // Illuminated display inset

    computeFlatNormals(verts, indices);
    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createFirstPersonO2Mask(const VulkanContext& ctx) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    // Lower-frame high-altitude oxygen mask rim + twin silicone cheek straps + corrugated regulator hose
    constexpr int kArc = 12;
    for (int i = 0; i < kArc; ++i) {
        float t0 = -1.15f + (static_cast<float>(i) / kArc) * 2.30f;
        float t1 = -1.15f + (static_cast<float>(i + 1) / kArc) * 2.30f;
        glm::vec3 a(std::sin(t0) * 0.115f, -0.095f - std::abs(t0) * 0.018f, -0.155f + (1.0f - std::cos(t0)) * 0.05f);
        glm::vec3 b(std::sin(t1) * 0.115f, -0.095f - std::abs(t1) * 0.018f, -0.155f + (1.0f - std::cos(t1)) * 0.05f);
        addTubeSegment(verts, indices, a, b, 0.022f, 7);
    }
    // Central regulator valve + downward breathing hose curving toward chest pack
    addTubeSegment(verts, indices, {0.0f, -0.105f, -0.165f}, {0.0f, -0.145f, -0.195f}, 0.026f, 8);
    addTubeSegment(verts, indices, {0.0f, -0.145f, -0.195f}, {0.055f, -0.24f, -0.15f}, 0.018f, 7);

    computeFlatNormals(verts, indices);
    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createFirstPersonTelescopeTube(const VulkanContext& ctx) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;
    // Telescoping anodized refractor tube + brass focus ring + front sunshade hood
    addTubeSegment(verts, indices, {0.0f, 0.0f,  0.14f}, {0.0f, 0.0f, -0.22f}, 0.032f, 12);
    addTubeSegment(verts, indices, {0.0f, 0.0f, -0.22f}, {0.0f, 0.0f, -0.34f}, 0.042f, 12);
    addTubeSegment(verts, indices, {0.0f, 0.0f,  0.00f}, {0.0f, 0.0f, -0.04f}, 0.037f, 12);
    computeFlatNormals(verts, indices);
    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createBirdBody(const VulkanContext& ctx, bool isVulture) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    // Local +Z = forward, +Y = up, +X = right
    const float sc = isVulture ? 1.0f : 0.42f;

    // Aerodynamic tapered fuselage (chest -> belly -> tail root) + neck & head + hooked/pointed beak
    addTubeSegment(verts, indices, {0.0f, -0.02f * sc, -0.45f * sc}, {0.0f, 0.02f * sc, 0.32f * sc}, 0.14f * sc, 8);
    addTubeSegment(verts, indices, {0.0f, 0.02f * sc, 0.30f * sc},  {0.0f, 0.07f * sc, 0.56f * sc}, 0.095f * sc, 8);
    // Head + beak (long pointed yellow beak for Alpine Chough, curved raptor beak for Lammergeier)
    addTubeSegment(verts, indices, {0.0f, 0.07f * sc, 0.54f * sc},  {0.0f, 0.06f * sc, 0.72f * sc}, 0.072f * sc, 7);
    addTubeSegment(verts, indices, {0.0f, 0.06f * sc, 0.70f * sc},
                   {0.0f, (isVulture ? 0.01f : 0.04f) * sc, (isVulture ? 0.86f : 0.92f) * sc},
                   0.028f * sc, 6);

    // Wedge / diamond tail (signature diamond wedge tail for Bearded Vulture, flared fan tail for Alpine Chough)
    float tailW = (isVulture ? 0.24f : 0.20f) * sc;
    float tailMidZ = -0.78f * sc;
    float tailTipZ = (isVulture ? -1.16f : -0.92f) * sc;
    glm::vec3 tRootL(-0.07f * sc, 0.01f * sc, -0.38f * sc);
    glm::vec3 tRootR( 0.07f * sc, 0.01f * sc, -0.38f * sc);
    glm::vec3 tMidL(-tailW, 0.02f * sc, tailMidZ);
    glm::vec3 tMidR( tailW, 0.02f * sc, tailMidZ);
    glm::vec3 tTipL(-tailW * (isVulture ? 0.18f : 0.82f), 0.01f * sc, tailTipZ);
    glm::vec3 tTipR( tailW * (isVulture ? 0.18f : 0.82f), 0.01f * sc, tailTipZ);

    // Double-sided tail plane so visible from both above and below when soaring overhead
    addQuad(verts, indices, tRootL, tRootR, tMidR, tMidL, {0,0}, {1,0}, {1,1}, {0,1}, false);
    addQuad(verts, indices, tMidL, tMidR, tRootR, tRootL, {0,0}, {1,0}, {1,1}, {0,1}, false);
    addQuad(verts, indices, tMidL, tMidR, tTipR, tTipL, {0,0}, {1,0}, {1,1}, {0,1}, false);
    addQuad(verts, indices, tTipL, tTipR, tMidR, tMidL, {0,0}, {1,0}, {1,1}, {0,1}, false);

    computeFlatNormals(verts, indices);
    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

Mesh Mesh::createBirdWing(const VulkanContext& ctx, bool leftWing, bool isVulture) {
    std::vector<MeshVertex> verts;
    std::vector<uint32_t> indices;

    // Wing pivoted at shoulder (0,0,0), extending along +X (right) or -X (left)
    const float sgn = leftWing ? -1.0f : 1.0f;
    const float halfSpan = isVulture ? 1.48f : 0.44f; // ~2.96m wingspan Lammergeier, ~0.88m Alpine Chough
    const float chordRoot = isVulture ? 0.46f : 0.19f;
    const float chordMid  = isVulture ? 0.42f : 0.16f;
    const float chordTip  = isVulture ? 0.16f : 0.07f;

    // Inner wing (shoulder -> elbow/wrist, slight forward sweep & cambered arch)
    glm::vec3 rLead(0.0f, 0.02f,  chordRoot * 0.55f);
    glm::vec3 rTrail(0.0f, -0.01f, -chordRoot * 0.45f);
    glm::vec3 mLead(sgn * halfSpan * 0.52f, 0.055f * halfSpan, chordMid * 0.62f);
    glm::vec3 mTrail(sgn * halfSpan * 0.52f, 0.020f * halfSpan, -chordMid * 0.48f);
    // Outer wing (wrist -> swept primary wingtip, upturned soaring feather tip)
    glm::vec3 tLead(sgn * halfSpan, 0.095f * halfSpan, chordTip * 0.25f - 0.14f * halfSpan);
    glm::vec3 tTrail(sgn * halfSpan, 0.065f * halfSpan, -chordTip * 0.75f - 0.18f * halfSpan);

    // Double-sided cambered airfoil quads (crisp silhouette from valley floor looking up!)
    addQuad(verts, indices, rLead, mLead, mTrail, rTrail, {0,0}, {0.5f,0}, {0.5f,1}, {0,1}, false);
    addQuad(verts, indices, rTrail, mTrail, mLead, rLead, {0,1}, {0.5f,1}, {0.5f,0}, {0,0}, false);
    addQuad(verts, indices, mLead, tLead, tTrail, mTrail, {0.5f,0}, {1,0}, {1,1}, {0.5f,1}, false);
    addQuad(verts, indices, mTrail, tTrail, tLead, mLead, {0.5f,1}, {1,1}, {1,0}, {0.5f,0}, false);

    // Slotted primary wingtip feathers for realistic soaring eagle / chough silhouette
    const int kPrimaries = isVulture ? 4 : 3;
    for (int p = 0; p < kPrimaries; ++p) {
        float frac = static_cast<float>(p) / static_cast<float>(kPrimaries);
        glm::vec3 baseA = glm::mix(tLead, tTrail, frac * 0.75f);
        glm::vec3 baseB = glm::mix(tLead, tTrail, frac * 0.75f + 0.16f);
        float ext = halfSpan * (isVulture ? 0.16f : 0.14f) * (1.0f - frac * 0.28f);
        glm::vec3 tipA = baseA + glm::vec3(sgn * ext, 0.055f * ext, -0.32f * ext);
        glm::vec3 tipB = baseB + glm::vec3(sgn * ext * 0.92f, 0.045f * ext, -0.38f * ext);
        addQuad(verts, indices, baseA, tipA, tipB, baseB, {0,0}, {1,0}, {1,1}, {0,1}, false);
        addQuad(verts, indices, baseB, tipB, tipA, baseA, {0,1}, {1,1}, {1,0}, {0,0}, false);
    }

    computeFlatNormals(verts, indices);
    Mesh m;
    m.upload(ctx, verts, indices);
    return m;
}

} // namespace rfe

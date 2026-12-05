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

} // namespace rfe

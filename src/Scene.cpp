#include "rfe/Scene.hpp"
#include "rfe/Logger.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace rfe {
namespace {

struct FrustumPlanes {
    glm::vec4 planes[6];

    static FrustumPlanes extract(const glm::mat4& vp) {
        FrustumPlanes f{};
        // Extract Gribb-Hartmann clip planes from column-major GLM VP matrix
        const glm::vec4 r0(vp[0][0], vp[1][0], vp[2][0], vp[3][0]);
        const glm::vec4 r1(vp[0][1], vp[1][1], vp[2][1], vp[3][1]);
        const glm::vec4 r2(vp[0][2], vp[1][2], vp[2][2], vp[3][2]);
        const glm::vec4 r3(vp[0][3], vp[1][3], vp[2][3], vp[3][3]);

        f.planes[0] = r3 + r0; // Left
        f.planes[1] = r3 - r0; // Right
        f.planes[2] = r3 + r1; // Bottom
        f.planes[3] = r3 - r1; // Top
        f.planes[4] = r2;      // Near (Vulkan [0, 1] depth)
        f.planes[5] = r3 - r2; // Far

        for (int i = 0; i < 6; ++i) {
            float len = glm::length(glm::vec3(f.planes[i]));
            if (len > 1e-6f) f.planes[i] /= len;
        }
        return f;
    }

    bool sphereVisible(const glm::vec3& center, float radius) const {
        for (int i = 0; i < 6; ++i) {
            float dist = glm::dot(glm::vec3(planes[i]), center) + planes[i].w;
            if (dist < -radius) return false;
        }
        return true;
    }
};

} // namespace

bool Scene::init(const VulkanContext& ctx, uint32_t maxInstances) {
    destroy(ctx);
    maxInstances_ = std::max(64u, maxInstances);
    VkDeviceSize bufSize = static_cast<VkDeviceSize>(maxInstances_) * sizeof(GpuInstanceData);

    for (int i = 0; i < VulkanContext::kMaxFramesInFlight; ++i) {
        if (!ctx.createBuffer(bufSize,
                              VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                              instanceBuffers_[i])) {
            RFE_LOG("Scene", "Failed to allocate GPU instance buffer #%d (%u instances)", i, maxInstances_);
            destroy(ctx);
            return false;
        }
        void* ptr = nullptr;
        if (vkMapMemory(ctx.device(), instanceBuffers_[i].memory, 0, bufSize, 0, &ptr) != VK_SUCCESS) {
            RFE_LOG("Scene", "Failed to persistently map GPU instance buffer #%d", i);
            destroy(ctx);
            return false;
        }
        instanceMapped_[i] = static_cast<GpuInstanceData*>(ptr);
    }

    RFE_LOG("Scene", "Initialized ECS & GPU Instancing (max %u instances, %.2f MB x %d frames)",
            maxInstances_, static_cast<double>(bufSize) / (1024.0 * 1024.0), VulkanContext::kMaxFramesInFlight);
    return true;
}

void Scene::destroy(const VulkanContext& ctx) {
    for (int i = 0; i < VulkanContext::kMaxFramesInFlight; ++i) {
        if (instanceMapped_[i] && instanceBuffers_[i].memory != VK_NULL_HANDLE) {
            vkUnmapMemory(ctx.device(), instanceBuffers_[i].memory);
            instanceMapped_[i] = nullptr;
        }
        ctx.destroyBuffer(instanceBuffers_[i]);
    }
    for (auto& frameBatches : batches_) frameBatches.clear();
    scratchBuckets_.clear();
    clearEntities();
    maxInstances_ = 0;
}

EntityId Scene::createEntity(const std::string& name) {
    EntityId id = nextId_++;
    if (id == kInvalidEntity) id = nextId_++;
    aliveEntities_[id] = true;
    if (!name.empty()) {
        tags_.emplace(id, TagComponent{name, 1u});
    }
    return id;
}

void Scene::destroyEntity(EntityId entity) {
    tags_.remove(entity);
    transforms_.remove(entity);
    meshRenderers_.remove(entity);
    bounds_.remove(entity);
    colliders_.remove(entity);
    aliveEntities_.erase(entity);
}

bool Scene::isAlive(EntityId entity) const {
    return aliveEntities_.find(entity) != aliveEntities_.end();
}

void Scene::clearEntities() {
    aliveEntities_.clear();
    tags_.clear();
    transforms_.clear();
    meshRenderers_.clear();
    bounds_.clear();
    colliders_.clear();
    nextId_ = 1u;
}

void Scene::prepareInstancedBatches(uint32_t frameIndex, const glm::vec3& cameraPos, const glm::mat4& viewProj) {
    uint32_t fi = frameIndex % static_cast<uint32_t>(VulkanContext::kMaxFramesInFlight);
    auto& frameBatches = batches_[fi];
    frameBatches.clear();
    for (auto& kv : scratchBuckets_) kv.second.clear();

    stats_ = {};
    stats_.totalEntities = static_cast<uint32_t>(aliveEntities_.size());

    GpuInstanceData* dst = instanceMapped_[fi];
    if (!dst || maxInstances_ == 0) return;

    const FrustumPlanes frustum = FrustumPlanes::extract(viewProj);

    const auto& mrEntities = meshRenderers_.entities();
    const auto& mrData = meshRenderers_.data();

    for (size_t i = 0; i < mrEntities.size(); ++i) {
        EntityId eid = mrEntities[i];
        if (!isAlive(eid)) continue;

        const auto& mr = mrData[i];
        if (!mr.instanced || !mr.mesh || mr.mesh->indexCount() == 0) continue;
        ++stats_.instancedEntities;

        if (!mr.visible) {
            ++stats_.culledInstances;
            continue;
        }

        const TransformComponent* tr = transforms_.get(eid);
        if (!tr) {
            ++stats_.culledInstances;
            continue;
        }

        glm::mat4 worldMat = tr->computeMatrix();
        glm::vec3 worldPos = glm::vec3(worldMat[3]);
        glm::vec3 diff = worldPos - cameraPos;
        float distSq = glm::dot(diff, diff);
        if (distSq > mr.maxDrawDist * mr.maxDrawDist) {
            ++stats_.culledInstances;
            continue;
        }

        float radius = 3.5f;
        if (const BoundsComponent* b = bounds_.get(eid)) {
            radius = b->boundingRadius;
        } else {
            float maxScl = 1.0f;
            if (tr->useExplicitMatrix) {
                float sx = glm::length(glm::vec3(worldMat[0]));
                float sy = glm::length(glm::vec3(worldMat[1]));
                float sz = glm::length(glm::vec3(worldMat[2]));
                maxScl = std::max({sx, sy, sz, 1.0f});
            } else {
                maxScl = std::max({std::abs(tr->scale.x), std::abs(tr->scale.y), std::abs(tr->scale.z), 1.0f});
            }
            radius = 2.8f * maxScl;
        }

        if (!frustum.sphereVisible(worldPos, radius)) {
            ++stats_.culledInstances;
            continue;
        }

        GpuInstanceData inst{};
        inst.model = worldMat;
        inst.color = mr.color;
        inst.params = glm::vec4(mr.matMode, mr.outdoorMode, mr.emissiveBoost, 0.0f);
        scratchBuckets_[mr.mesh].push_back(inst);
    }

    // Pack buckets contiguously into this frame's persistently mapped GPU buffer
    uint32_t cursor = 0;
    for (const auto& kv : scratchBuckets_) {
        const auto& list = kv.second;
        if (list.empty()) continue;
        uint32_t avail = (cursor < maxInstances_) ? (maxInstances_ - cursor) : 0u;
        uint32_t count = std::min(static_cast<uint32_t>(list.size()), avail);
        if (count == 0) break;

        std::memcpy(dst + cursor, list.data(), static_cast<size_t>(count) * sizeof(GpuInstanceData));
        frameBatches.push_back(InstancedBatch{kv.first, cursor, count});
        cursor += count;
    }

    stats_.visibleInstances = cursor;
    stats_.instancedDrawCalls = static_cast<uint32_t>(frameBatches.size());
}

void Scene::renderInstanced(VkCommandBuffer cmd, uint32_t frameIndex) const {
    uint32_t fi = frameIndex % static_cast<uint32_t>(VulkanContext::kMaxFramesInFlight);
    const auto& frameBatches = batches_[fi];
    if (frameBatches.empty()) return;
    VkBuffer instBuf = instanceBuffers_[fi].handle;
    if (instBuf == VK_NULL_HANDLE) return;

    VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 1, 1, &instBuf, &offset);

    for (const auto& b : frameBatches) {
        b.mesh->drawInstanced(cmd, b.instanceCount, b.firstInstance);
    }
}

} // namespace rfe

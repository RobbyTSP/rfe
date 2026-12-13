#pragma once
#include "rfe/VulkanContext.hpp"
#include "rfe/Mesh.hpp"
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace rfe {

// ============================================================================
// RFE Beta 0.8.1: Entity-Component-System (ECS) & Hardware GPU Instancing
// ============================================================================
using EntityId = uint32_t;
constexpr EntityId kInvalidEntity = 0u;

// Cache-friendly dense sparse-set component pool (O(1) lookup, add, remove, linear iteration)
template <typename T>
class ComponentPool {
public:
    T& emplace(EntityId entity, const T& value = T{}) {
        auto it = sparse_.find(entity);
        if (it != sparse_.end()) {
            dense_[it->second] = value;
            return dense_[it->second];
        }
        size_t idx = dense_.size();
        sparse_[entity] = idx;
        entities_.push_back(entity);
        dense_.push_back(value);
        return dense_.back();
    }

    bool has(EntityId entity) const {
        return sparse_.find(entity) != sparse_.end();
    }

    T* get(EntityId entity) {
        auto it = sparse_.find(entity);
        return (it != sparse_.end()) ? &dense_[it->second] : nullptr;
    }

    const T* get(EntityId entity) const {
        auto it = sparse_.find(entity);
        return (it != sparse_.end()) ? &dense_[it->second] : nullptr;
    }

    void remove(EntityId entity) {
        auto it = sparse_.find(entity);
        if (it == sparse_.end()) return;
        size_t idx = it->second;
        size_t lastIdx = dense_.size() - 1;
        if (idx != lastIdx) {
            EntityId movedEntity = entities_[lastIdx];
            dense_[idx] = std::move(dense_[lastIdx]);
            entities_[idx] = movedEntity;
            sparse_[movedEntity] = idx;
        }
        dense_.pop_back();
        entities_.pop_back();
        sparse_.erase(it);
    }

    void clear() {
        dense_.clear();
        entities_.clear();
        sparse_.clear();
    }

    size_t size() const { return dense_.size(); }
    const std::vector<EntityId>& entities() const { return entities_; }
    std::vector<T>& data() { return dense_; }
    const std::vector<T>& data() const { return dense_; }

private:
    std::vector<T> dense_;
    std::vector<EntityId> entities_;
    std::unordered_map<EntityId, size_t> sparse_;
};

// Standard Engine ECS Components
struct TagComponent {
    std::string name;
    uint32_t layerMask = 1u;
};

struct TransformComponent {
    glm::vec3 position{0.0f};
    glm::vec3 rotationEuler{0.0f}; // radians (pitch X, yaw Y, roll Z)
    glm::vec3 scale{1.0f};
    glm::mat4 matrix{1.0f};
    bool useExplicitMatrix = false;

    glm::mat4 computeMatrix() const {
        if (useExplicitMatrix) return matrix;
        glm::mat4 m = glm::translate(glm::mat4(1.0f), position);
        if (rotationEuler.y != 0.0f) m = glm::rotate(m, rotationEuler.y, glm::vec3(0.0f, 1.0f, 0.0f));
        if (rotationEuler.x != 0.0f) m = glm::rotate(m, rotationEuler.x, glm::vec3(1.0f, 0.0f, 0.0f));
        if (rotationEuler.z != 0.0f) m = glm::rotate(m, rotationEuler.z, glm::vec3(0.0f, 0.0f, 1.0f));
        return glm::scale(m, scale);
    }
};

struct MeshRenderComponent {
    const Mesh* mesh = nullptr;
    glm::vec4 color{1.0f};
    float matMode = 0.0f;       // Matches mesh.slang / mesh_instanced.slang material modes
    float outdoorMode = 1.0f;   // 0=interior, 1=outdoor snow/IBL, 2=guy-line vibration
    float emissiveBoost = 0.0f; // >0 adds HDR emissive glow (e.g. glTF LEDs)
    float maxDrawDist = 2800.0f;
    bool visible = true;
    bool instanced = true;
};

struct BoundsComponent {
    float boundingRadius = 2.5f;
};

struct ColliderComponent {
    float radius = 1.0f;
    bool active = true;
};

// 96-byte tightly-packed per-instance GPU vertex attribute payload (binding 1, locations 3..8)
struct alignas(16) GpuInstanceData {
    glm::mat4 model{1.0f};  // locations 3, 4, 5, 6 (4 x vec4 columns)
    glm::vec4 color{1.0f};  // location 7
    glm::vec4 params{0.0f}; // location 8: .x=matMode, .y=outdoorMode, .z=emissiveBoost, .w=unused
};

struct InstancedBatch {
    const Mesh* mesh = nullptr;
    uint32_t firstInstance = 0;
    uint32_t instanceCount = 0;
};

struct SceneStats {
    uint32_t totalEntities = 0;
    uint32_t instancedEntities = 0;
    uint32_t visibleInstances = 0;
    uint32_t culledInstances = 0;
    uint32_t instancedDrawCalls = 0;
};

// Engine Scene: Owns ECS entity registry, component pools, frustum culler & double-buffered GPU instance buffers
class Scene {
public:
    Scene() = default;
    ~Scene() = default;

    bool init(const VulkanContext& ctx, uint32_t maxInstances = 16384);
    void destroy(const VulkanContext& ctx);

    EntityId createEntity(const std::string& name = "");
    void destroyEntity(EntityId entity);
    bool isAlive(EntityId entity) const;
    void clearEntities();

    // Typed component pools
    ComponentPool<TagComponent>& tags() { return tags_; }
    const ComponentPool<TagComponent>& tags() const { return tags_; }
    ComponentPool<TransformComponent>& transforms() { return transforms_; }
    const ComponentPool<TransformComponent>& transforms() const { return transforms_; }
    ComponentPool<MeshRenderComponent>& meshRenderers() { return meshRenderers_; }
    const ComponentPool<MeshRenderComponent>& meshRenderers() const { return meshRenderers_; }
    ComponentPool<BoundsComponent>& bounds() { return bounds_; }
    const ComponentPool<BoundsComponent>& bounds() const { return bounds_; }
    ComponentPool<ColliderComponent>& colliders() { return colliders_; }
    const ComponentPool<ColliderComponent>& colliders() const { return colliders_; }

    // Convenience component accessors
    TransformComponent& addTransform(EntityId e, const TransformComponent& t = {}) { return transforms_.emplace(e, t); }
    MeshRenderComponent& addMeshRenderer(EntityId e, const MeshRenderComponent& mr) { return meshRenderers_.emplace(e, mr); }
    BoundsComponent& addBounds(EntityId e, float radius) { return bounds_.emplace(e, BoundsComponent{radius}); }
    ColliderComponent& addCollider(EntityId e, float radius, bool active = true) { return colliders_.emplace(e, ColliderComponent{radius, active}); }

    // Frustum-cull & batch all visible instanced ECS entities into this frame's persistently mapped GPU buffer
    void prepareInstancedBatches(uint32_t frameIndex, const glm::vec3& cameraPos, const glm::mat4& viewProj);

    // Issue 1 hardware instanced draw call per unique Mesh (expects instanced pipeline & push constants already bound)
    void renderInstanced(VkCommandBuffer cmd, uint32_t frameIndex) const;

    const SceneStats& stats() const { return stats_; }
    uint32_t maxInstances() const { return maxInstances_; }
    uint32_t entityCount() const { return static_cast<uint32_t>(aliveEntities_.size()); }

private:
    EntityId nextId_ = 1u;
    std::unordered_map<EntityId, bool> aliveEntities_;

    ComponentPool<TagComponent> tags_;
    ComponentPool<TransformComponent> transforms_;
    ComponentPool<MeshRenderComponent> meshRenderers_;
    ComponentPool<BoundsComponent> bounds_;
    ComponentPool<ColliderComponent> colliders_;

    uint32_t maxInstances_ = 0;
    std::array<Buffer, VulkanContext::kMaxFramesInFlight> instanceBuffers_{};
    std::array<GpuInstanceData*, VulkanContext::kMaxFramesInFlight> instanceMapped_{};

    std::array<std::vector<InstancedBatch>, VulkanContext::kMaxFramesInFlight> batches_;
    std::unordered_map<const Mesh*, std::vector<GpuInstanceData>> scratchBuckets_;
    SceneStats stats_{};
};

} // namespace rfe

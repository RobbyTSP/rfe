#pragma once
#include "rfe/VulkanContext.hpp"
#include <glm/glm.hpp>
#include <vector>
#include <cstdint>

namespace rfe {

struct MeshVertex {
    glm::vec3 pos;
    glm::vec3 normal;
    glm::vec2 uv;
};

class Mesh {
public:
    Mesh() = default;
    ~Mesh() = default;

    Mesh(const Mesh&) = delete;
    Mesh& operator=(const Mesh&) = delete;

    Mesh(Mesh&& other) noexcept
        : vbo_(other.vbo_), ebo_(other.ebo_), indexCount_(other.indexCount_) {
        other.vbo_ = {};
        other.ebo_ = {};
        other.indexCount_ = 0;
    }

    Mesh& operator=(Mesh&& other) noexcept {
        if (this != &other) {
            vbo_ = other.vbo_;
            ebo_ = other.ebo_;
            indexCount_ = other.indexCount_;
            other.vbo_ = {};
            other.ebo_ = {};
            other.indexCount_ = 0;
        }
        return *this;
    }

    bool upload(const VulkanContext& ctx, const std::vector<MeshVertex>& verts, const std::vector<uint32_t>& indices);
    void destroy(const VulkanContext& ctx);
    void draw(VkCommandBuffer cmd) const;
    // RFE 0.8.1: Hardware GPU instanced draw (expects per-instance vertex buffer bound at binding 1)
    void drawInstanced(VkCommandBuffer cmd, uint32_t instanceCount, uint32_t firstInstance = 0) const;
    uint32_t indexCount() const { return indexCount_; }

    static Mesh createGeodesicDomeTent(const VulkanContext& ctx, float radius = 2.4f, float height = 1.9f);
    // RFE 0.5.5: Detailed enterable 3D expedition tent (double-walled shell + vestibule, poles/guy-lines, hinged flap, insulated floor)
    static Mesh createExpeditionTentShell(const VulkanContext& ctx, float radius = 2.65f, float height = 2.25f);
    static Mesh createExpeditionTentPoles(const VulkanContext& ctx, float radius = 2.65f, float height = 2.25f);
    static Mesh createExpeditionTentFlap(const VulkanContext& ctx, float radius = 2.65f, float height = 2.25f);
    static Mesh createExpeditionTentRoll(const VulkanContext& ctx, float radius = 2.65f, float height = 2.25f);
    static Mesh createExpeditionTentFloor(const VulkanContext& ctx, float radius = 2.60f);
    // RFE 0.5.6: Cozy expedition tent interior furnishings (cot/pad, puffy down sleeping bag & pillow, gas stove + flame, backpack/O2/rope/ice-axe)
    static Mesh createExpeditionCot(const VulkanContext& ctx);
    static Mesh createSleepingBagAndPillow(const VulkanContext& ctx);
    static Mesh createCampStoveAndThermos(const VulkanContext& ctx);
    static Mesh createStoveFlame(const VulkanContext& ctx);
    static Mesh createExpeditionGearPile(const VulkanContext& ctx);
    static Mesh createTentLantern(const VulkanContext& ctx);
    // RFE 0.5.8: Base Camp village props (expedition supply crates & Tibetan prayer flag lines)
    static Mesh createSupplyCrate(const VulkanContext& ctx);
    static Mesh createPrayerFlagLine(const VulkanContext& ctx, float span = 8.5f);
    static Mesh createTentSnowPlatform(const VulkanContext& ctx, float radius = 3.35f);
    // RFE 0.6.1: Throwable crimson rescue flare stick & rising smoke puff
    static Mesh createFlareStick(const VulkanContext& ctx);
    static Mesh createSmokePuff(const VulkanContext& ctx);
    static Mesh createFlagPole(const VulkanContext& ctx, float height = 2.6f);
    static Mesh createRockBoulder(const VulkanContext& ctx, float radius = 1.2f, uint32_t seed = 42);
    // RFE 0.7.1: Khumbu Icefall aluminum crevasse ladder & natural snow bridge
    static Mesh createAluminumLadder(const VulkanContext& ctx, float length = 5.4f, float width = 0.56f);
    static Mesh createSnowBridge(const VulkanContext& ctx, float length = 3.6f, float width = 1.65f);
    static Mesh createUnitRopeSegment(const VulkanContext& ctx);
    // RFE 0.9.0: 3D Expedition Mountaineer / Sherpa silhouette + glowing forehead headlamp emitter
    static Mesh createAlpinistFigure(const VulkanContext& ctx);
    static Mesh createHeadlampOrb(const VulkanContext& ctx);
    // RFE 0.9.1: 3D Alpine Rescue Helicopter (H125/AS350 B3) body + spinning 3-blade rotor
    static Mesh createRescueHelicopterBody(const VulkanContext& ctx);
    static Mesh createHelicopterRotor(const VulkanContext& ctx);
    // RFE 0.9.2: First-person hands & alpine equipment (Ice Axe, Handheld GPS/Compass, High-Altitude O2 Mask, Telescope)
    static Mesh createFirstPersonIceAxe(const VulkanContext& ctx);
    static Mesh createFirstPersonGpsCompass(const VulkanContext& ctx);
    static Mesh createFirstPersonO2Mask(const VulkanContext& ctx);
    static Mesh createFirstPersonTelescopeTube(const VulkanContext& ctx);
    // RFE 0.9.4: Articulated 3D High-Altitude Birds (Alpine Chough & Himalayan Bearded Vulture)
    static Mesh createBirdBody(const VulkanContext& ctx, bool isVulture);
    static Mesh createBirdWing(const VulkanContext& ctx, bool leftWing, bool isVulture);

private:
    Buffer vbo_;
    Buffer ebo_;
    uint32_t indexCount_ = 0;
};

} // namespace rfe

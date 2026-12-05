#pragma once
#include "rfe/VulkanContext.hpp"
#include <cstdint>

namespace rfe {

// RFE Beta 0.4.3: 4K (4096x4096) Seamless Mipmapped 16x-Anisotropic PBR Terrain Material Pack
class MaterialTextures {
public:
    MaterialTextures() = default;
    ~MaterialTextures() = default;

    // Generates (or loads from cache) 4K seamless Snow & Rock PBR normal/AO/crystal maps
    bool init(const VulkanContext& vk, uint32_t resolution = 4096);
    void shutdown(const VulkanContext& vk);

    const Texture2D& snow4K() const { return snow4K_; }
    const Texture2D& rock4K() const { return rock4K_; }
    uint32_t resolution() const { return resolution_; }

private:
    Texture2D snow4K_{};
    Texture2D rock4K_{};
    uint32_t resolution_ = 4096;
};

} // namespace rfe

#pragma once
#include "rfe/VulkanContext.hpp"
#include "rfe/AssetStreamer.hpp"
#include <atomic>
#include <cstdint>
#include <memory>

namespace rfe {

// RFE Beta 0.6.7 & 0.8.2: 4K Seamless Mipmapped 16x-Anisotropic PBR Terrain Material Pack
//   - Hardware BC7 / KTX2 compression (4x less VRAM: ~64 MB vs ~256 MB for 3x 4K mipmapped textures)
//   - Async multi-threaded background generation/KTX2 streaming via rfe::AssetStreamer
class MaterialTextures {
public:
    MaterialTextures() = default;
    ~MaterialTextures() = default;

    // Synchronous initialization (loads/generates 4K BC7/KTX2 or RGBA8 immediately)
    bool init(const VulkanContext& vk, uint32_t resolution = 4096);

    // RFE 0.8.2: Instant-boot 256px placeholders + background multi-threaded 4K BC7/KTX2 streaming!
    bool initAsync(const VulkanContext& vk, AssetStreamer& streamer, uint32_t resolution = 4096);

    void shutdown(const VulkanContext& vk);

    const Texture2D& snow4K() const { return snow4K_; }
    const Texture2D& rock4K() const { return rock4K_; }
    const Texture2D& ice4K()  const { return ice4K_; }
    uint32_t resolution() const { return resolution_; }

    // Streaming & compression telemetry
    uint64_t generation() const { return generation_; }
    uint32_t streamedCount() const { return streamedCount_; }
    bool isStreamingComplete() const { return streamedCount_ >= 3u; }
    bool isBC7Compressed() const { return bc7Active_; }
    VkDeviceSize totalVramBytes() const { return snow4K_.vramBytes + rock4K_.vramBytes + ice4K_.vramBytes; }
    VkDeviceSize uncompressedEstimateBytes() const {
        VkDeviceSize base = static_cast<VkDeviceSize>(resolution_) * resolution_ * 4ULL;
        return (base * 4ULL / 3ULL) * 3ULL; // 3 full mipmapped RGBA8 textures
    }

private:
    Texture2D snow4K_{};
    Texture2D rock4K_{};
    Texture2D ice4K_{};
    uint32_t resolution_ = 4096;
    uint64_t generation_ = 1;
    uint32_t streamedCount_ = 0;
    bool bc7Active_ = false;
    std::shared_ptr<std::atomic<bool>> aliveToken_;
};

} // namespace rfe

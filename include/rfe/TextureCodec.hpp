#pragma once
#include <vulkan/vulkan.h>
#include <cstdint>
#include <string>
#include <vector>

namespace rfe {

// ============================================================================
// RFE Beta 0.8.2: Dependency-Free BC7 Mode 6 Encoder & Khronos KTX2 Container
//   - Exact 4:1 VRAM reduction vs uncompressed RGBA8 (8 bpp vs 32 bpp)
//   - Full seamless mipmap chain support (VK_FORMAT_BC7_UNORM_BLOCK = 145)
// ============================================================================
struct CompressedMip {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> data; // 16 bytes per 4x4 BC7 block
};

struct Ktx2Image {
    uint32_t width = 0;
    uint32_t height = 0;
    VkFormat vkFormat = VK_FORMAT_UNDEFINED;
    std::vector<CompressedMip> mips; // Level 0 (largest) .. Level N-1 (1x1)

    bool empty() const { return mips.empty() || width == 0 || height == 0; }
    size_t totalBytes() const {
        size_t sum = 0;
        for (const auto& m : mips) sum += m.data.size();
        return sum;
    }
};

class TextureCodec {
public:
    // Encode a single RGBA8 level to hardware-valid BC7 Mode 6 (16 bytes per 4x4 block, 4:1 compression)
    static void encodeBC7(uint32_t width, uint32_t height, const uint8_t* rgba, std::vector<uint8_t>& outBlocks);

    // Build full seamless box-filtered mip chain from base RGBA8 and encode all levels to BC7
    static Ktx2Image buildBC7MipChain(uint32_t width, uint32_t height, const uint8_t* baseRgba);

    // Save/Load Khronos KTX2 binary file (.ktx2) with VK_FORMAT_BC7_UNORM_BLOCK (or RGBA8)
    static bool saveKtx2(const std::string& path, const Ktx2Image& img);
    static bool loadKtx2(const std::string& path, Ktx2Image& outImg);
};

} // namespace rfe

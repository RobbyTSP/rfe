#include "rfe/TextureCodec.hpp"
#include "rfe/Logger.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>

namespace rfe {
namespace {

// Official Khronos KTX 2.0 12-byte magic identifier
constexpr uint8_t kKtx2Magic[12] = {
    0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A
};

// BC7 4-bit interpolation weights (0..64) from Khronos Data Format Specification
constexpr int kBc7Weights4[16] = {
    0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64
};

// Write `bits` LSBs of `val` into 128-bit block `(lo, hi)` at bit position `bitPos`
inline void putBits(uint64_t& lo, uint64_t& hi, int& bitPos, uint64_t val, int bits) {
    uint64_t mask = (bits >= 64) ? ~0ULL : ((1ULL << bits) - 1ULL);
    val &= mask;
    if (bitPos < 64) {
        lo |= (val << bitPos);
        if (bitPos + bits > 64) {
            hi |= (val >> (64 - bitPos));
        }
    } else {
        hi |= (val << (bitPos - 64));
    }
    bitPos += bits;
}

// Fast, high-quality BC7 Mode 6 (1 subset, RGBA 7.7.7.7 + unique P-bits -> full 8-bit endpoints, 4-bit indices)
// Exact Khronos BC7 Mode 6 bit layout:
//   [0..6]   mode = 0b1000000 (6 zeros + 1)
//   [7..62]  R0(7), R1(7), G0(7), G1(7), B0(7), B1(7), A0(7), A1(7)
//   [63]     P0 (LSB for endpoint 0)
//   [64]     P1 (LSB for endpoint 1)
//   [65..67] idx[0] (3 bits, anchor MSB must be 0!)
//   [68..127] idx[1..15] (4 bits each)
inline void encodeBlockBC7Mode6(const uint8_t px[16][4], uint8_t outBlock[16]) {
    int minC[4] = {255, 255, 255, 255};
    int maxC[4] = {0, 0, 0, 0};

    for (int i = 0; i < 16; ++i) {
        for (int c = 0; c < 4; ++c) {
            int v = px[i][c];
            if (v < minC[c]) minC[c] = v;
            if (v > maxC[c]) maxC[c] = v;
        }
    }

    // Refine endpoints using covariance principal direction along RGBA diagonal for sharper normals & alpha
    float mean[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    for (int i = 0; i < 16; ++i) {
        for (int c = 0; c < 4; ++c) mean[c] += static_cast<float>(px[i][c]);
    }
    for (int c = 0; c < 4; ++c) mean[c] *= (1.0f / 16.0f);

    float dir[4] = {
        static_cast<float>(maxC[0] - minC[0]),
        static_cast<float>(maxC[1] - minC[1]),
        static_cast<float>(maxC[2] - minC[2]),
        static_cast<float>(maxC[3] - minC[3])
    };
    // 2 power-iteration steps on 4D centered pixels for principal axis
    for (int iter = 0; iter < 2; ++iter) {
        float acc[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        for (int i = 0; i < 16; ++i) {
            float d0 = static_cast<float>(px[i][0]) - mean[0];
            float d1 = static_cast<float>(px[i][1]) - mean[1];
            float d2 = static_cast<float>(px[i][2]) - mean[2];
            float d3 = static_cast<float>(px[i][3]) - mean[3];
            float dot = d0 * dir[0] + d1 * dir[1] + d2 * dir[2] + d3 * dir[3];
            acc[0] += d0 * dot;
            acc[1] += d1 * dot;
            acc[2] += d2 * dot;
            acc[3] += d3 * dot;
        }
        float len = std::sqrt(acc[0] * acc[0] + acc[1] * acc[1] + acc[2] * acc[2] + acc[3] * acc[3]);
        if (len > 1e-4f) {
            float inv = 1.0f / len;
            for (int c = 0; c < 4; ++c) dir[c] = acc[c] * inv;
        }
    }

    float minProj = 1e9f, maxProj = -1e9f;
    int minIdx = 0, maxIdx = 0;
    for (int i = 0; i < 16; ++i) {
        float proj = (static_cast<float>(px[i][0]) - mean[0]) * dir[0]
                   + (static_cast<float>(px[i][1]) - mean[1]) * dir[1]
                   + (static_cast<float>(px[i][2]) - mean[2]) * dir[2]
                   + (static_cast<float>(px[i][3]) - mean[3]) * dir[3];
        if (proj < minProj) { minProj = proj; minIdx = i; }
        if (proj > maxProj) { maxProj = proj; maxIdx = i; }
    }

    int ep0[4], ep1[4];
    for (int c = 0; c < 4; ++c) {
        ep0[c] = px[minIdx][c];
        ep1[c] = px[maxIdx][c];
    }

    // Choose optimal P-bits (majority LSB of each endpoint)
    int p0Votes = (ep0[0] & 1) + (ep0[1] & 1) + (ep0[2] & 1) + (ep0[3] & 1);
    int p1Votes = (ep1[0] & 1) + (ep1[1] & 1) + (ep1[2] & 1) + (ep1[3] & 1);
    int p0 = (p0Votes >= 2) ? 1 : 0;
    int p1 = (p1Votes >= 2) ? 1 : 0;

    int q0[4], q1[4], rec0[4], rec1[4];
    for (int c = 0; c < 4; ++c) {
        q0[c] = std::clamp((ep0[c] - p0 + 1) >> 1, 0, 127);
        q1[c] = std::clamp((ep1[c] - p1 + 1) >> 1, 0, 127);
        rec0[c] = (q0[c] << 1) | p0;
        rec1[c] = (q1[c] << 1) | p1;
    }

    // Project each pixel onto reconstructed segment [rec0, rec1] -> 4-bit index 0..15
    float seg[4] = {
        static_cast<float>(rec1[0] - rec0[0]),
        static_cast<float>(rec1[1] - rec0[1]),
        static_cast<float>(rec1[2] - rec0[2]),
        static_cast<float>(rec1[3] - rec0[3])
    };
    float segLenSq = seg[0] * seg[0] + seg[1] * seg[1] + seg[2] * seg[2] + seg[3] * seg[3];
    float invSeg = (segLenSq > 1e-4f) ? (15.0f / segLenSq) : 0.0f;

    uint8_t idx[16];
    for (int i = 0; i < 16; ++i) {
        if (invSeg == 0.0f) {
            idx[i] = 0;
            continue;
        }
        float dot = (static_cast<float>(px[i][0] - rec0[0])) * seg[0]
                  + (static_cast<float>(px[i][1] - rec0[1])) * seg[1]
                  + (static_cast<float>(px[i][2] - rec0[2])) * seg[2]
                  + (static_cast<float>(px[i][3] - rec0[3])) * seg[3];
        int est = std::clamp(static_cast<int>(std::lround(dot * invSeg)), 0, 15);

        // Local ±1 weight check against exact BC7 64-scale interpolation table
        int bestIdx = est;
        int bestErr = 1 << 30;
        int loI = std::max(0, est - 1);
        int hiI = std::min(15, est + 1);
        for (int k = loI; k <= hiI; ++k) {
            int w = kBc7Weights4[k];
            int err = 0;
            for (int c = 0; c < 4; ++c) {
                int v = ((64 - w) * rec0[c] + w * rec1[c] + 32) >> 6;
                int d = static_cast<int>(px[i][c]) - v;
                err += d * d;
            }
            if (err < bestErr) {
                bestErr = err;
                bestIdx = k;
            }
        }
        idx[i] = static_cast<uint8_t>(bestIdx);
    }

    // BC7 Mode 6 anchor rule: idx[0] MSB must be 0 (idx[0] in 0..7)
    if (idx[0] >= 8) {
        for (int c = 0; c < 4; ++c) std::swap(q0[c], q1[c]);
        std::swap(p0, p1);
        for (int i = 0; i < 16; ++i) idx[i] = static_cast<uint8_t>(15 - idx[i]);
    }

    // Pack exact 128-bit Mode 6 block
    uint64_t lo = 0, hi = 0;
    int bitPos = 0;
    putBits(lo, hi, bitPos, 1ULL << 6, 7); // Mode 6 = 0000001 (bit 6 set)
    for (int c = 0; c < 4; ++c) {
        putBits(lo, hi, bitPos, static_cast<uint64_t>(q0[c]), 7);
        putBits(lo, hi, bitPos, static_cast<uint64_t>(q1[c]), 7);
    }
    putBits(lo, hi, bitPos, static_cast<uint64_t>(p0), 1);
    putBits(lo, hi, bitPos, static_cast<uint64_t>(p1), 1);
    putBits(lo, hi, bitPos, static_cast<uint64_t>(idx[0] & 7u), 3);
    for (int i = 1; i < 16; ++i) {
        putBits(lo, hi, bitPos, static_cast<uint64_t>(idx[i] & 15u), 4);
    }

    std::memcpy(outBlock + 0, &lo, 8);
    std::memcpy(outBlock + 8, &hi, 8);
}

void downsampleSeamless2x(uint32_t srcW, uint32_t srcH, const std::vector<uint8_t>& src,
                          uint32_t& dstW, uint32_t& dstH, std::vector<uint8_t>& dst) {
    dstW = std::max(1u, srcW >> 1);
    dstH = std::max(1u, srcH >> 1);
    dst.resize(static_cast<size_t>(dstW) * dstH * 4);
    for (uint32_t y = 0; y < dstH; ++y) {
        uint32_t sy0 = std::min(srcH - 1, y * 2);
        uint32_t sy1 = std::min(srcH - 1, sy0 + 1);
        for (uint32_t x = 0; x < dstW; ++x) {
            uint32_t sx0 = std::min(srcW - 1, x * 2);
            uint32_t sx1 = std::min(srcW - 1, sx0 + 1);
            size_t i00 = (static_cast<size_t>(sy0) * srcW + sx0) * 4;
            size_t i10 = (static_cast<size_t>(sy0) * srcW + sx1) * 4;
            size_t i01 = (static_cast<size_t>(sy1) * srcW + sx0) * 4;
            size_t i11 = (static_cast<size_t>(sy1) * srcW + sx1) * 4;
            size_t di  = (static_cast<size_t>(y) * dstW + x) * 4;
            for (int c = 0; c < 4; ++c) {
                uint32_t sum = src[i00 + c] + src[i10 + c] + src[i01 + c] + src[i11 + c];
                dst[di + c] = static_cast<uint8_t>((sum + 2u) >> 2);
            }
        }
    }
}

struct Ktx2Header {
    uint8_t  identifier[12];
    uint32_t vkFormat;
    uint32_t typeSize;
    uint32_t pixelWidth;
    uint32_t pixelHeight;
    uint32_t pixelDepth;
    uint32_t layerCount;
    uint32_t faceCount;
    uint32_t levelCount;
    uint32_t supercompressionScheme;
    uint32_t dfdByteOffset;
    uint32_t dfdByteLength;
    uint32_t kvdByteOffset;
    uint32_t kvdByteLength;
    uint64_t sgdByteOffset;
    uint64_t sgdByteLength;
};
static_assert(sizeof(Ktx2Header) == 80, "KTX2 header must be exactly 80 bytes");

struct Ktx2LevelIndex {
    uint64_t byteOffset;
    uint64_t byteLength;
    uint64_t uncompressedByteLength;
};
static_assert(sizeof(Ktx2LevelIndex) == 24, "KTX2 level index entry must be 24 bytes");

uint32_t maxMipLevels(uint32_t w, uint32_t h) {
    uint32_t maxDim = std::max(w, h);
    uint32_t levels = 1;
    while (maxDim > 1u) {
        maxDim >>= 1;
        ++levels;
    }
    return levels;
}

uint64_t expectedMipBytes(uint32_t w, uint32_t h, uint32_t vkFormat) {
    switch (static_cast<VkFormat>(vkFormat)) {
        case VK_FORMAT_BC7_UNORM_BLOCK:
        case VK_FORMAT_BC7_SRGB_BLOCK: {
            uint64_t bx = (static_cast<uint64_t>(w) + 3ULL) / 4ULL;
            uint64_t by = (static_cast<uint64_t>(h) + 3ULL) / 4ULL;
            return bx * by * 16ULL;
        }
        case VK_FORMAT_R8G8B8A8_UNORM:
        case VK_FORMAT_R8G8B8A8_SRGB:
            return static_cast<uint64_t>(w) * static_cast<uint64_t>(h) * 4ULL;
        default:
            return 0ULL;
    }
}

} // namespace

void TextureCodec::encodeBC7(uint32_t width, uint32_t height, const uint8_t* rgba, std::vector<uint8_t>& outBlocks) {
    if (!rgba || width == 0 || height == 0) {
        outBlocks.clear();
        return;
    }
    uint64_t blocksX64 = (static_cast<uint64_t>(width) + 3ULL) / 4ULL;
    uint64_t blocksY64 = (static_cast<uint64_t>(height) + 3ULL) / 4ULL;
    if (blocksX64 == 0 || blocksY64 == 0 ||
        blocksX64 > (std::numeric_limits<size_t>::max() / 16ULL) / blocksY64) {
        outBlocks.clear();
        return;
    }
    uint32_t blocksX = static_cast<uint32_t>(blocksX64);
    uint32_t blocksY = static_cast<uint32_t>(blocksY64);
    outBlocks.resize(static_cast<size_t>(blocksX64 * blocksY64 * 16ULL));

    for (uint32_t by = 0; by < blocksY; ++by) {
        for (uint32_t bx = 0; bx < blocksX; ++bx) {
            uint8_t px[16][4];
            for (uint32_t py = 0; py < 4; ++py) {
                uint32_t sy = std::min(height - 1u, by * 4u + py);
                for (uint32_t pxIdx = 0; pxIdx < 4; ++pxIdx) {
                    uint32_t sx = std::min(width - 1u, bx * 4u + pxIdx);
                    const uint8_t* src = rgba + (static_cast<size_t>(sy) * width + sx) * 4u;
                    uint8_t* dst = px[py * 4u + pxIdx];
                    dst[0] = src[0];
                    dst[1] = src[1];
                    dst[2] = src[2];
                    dst[3] = src[3];
                }
            }
            size_t blockOffset = (static_cast<size_t>(by) * blocksX + bx) * 16u;
            encodeBlockBC7Mode6(px, outBlocks.data() + blockOffset);
        }
    }
}

Ktx2Image TextureCodec::buildBC7MipChain(uint32_t width, uint32_t height, const uint8_t* baseRgba) {
    Ktx2Image img{};
    if (!baseRgba || width == 0 || height == 0) return img;

    img.width = width;
    img.height = height;
    img.vkFormat = VK_FORMAT_BC7_UNORM_BLOCK;

    std::vector<uint8_t> curRgba(baseRgba, baseRgba + static_cast<size_t>(width) * height * 4u);
    std::vector<uint8_t> nextRgba;
    uint32_t curW = width;
    uint32_t curH = height;

    while (true) {
        CompressedMip mip{};
        mip.width = curW;
        mip.height = curH;
        encodeBC7(curW, curH, curRgba.data(), mip.data);
        img.mips.push_back(std::move(mip));

        if (curW == 1 && curH == 1) break;
        uint32_t nw = 1, nh = 1;
        downsampleSeamless2x(curW, curH, curRgba, nw, nh, nextRgba);
        curRgba.swap(nextRgba);
        curW = nw;
        curH = nh;
    }
    return img;
}

bool TextureCodec::saveKtx2(const std::string& path, const Ktx2Image& img) {
    if (img.empty()) return false;

    uint32_t levelCount = static_cast<uint32_t>(img.mips.size());
    Ktx2Header hdr{};
    std::memcpy(hdr.identifier, kKtx2Magic, 12);
    hdr.vkFormat = static_cast<uint32_t>(img.vkFormat);
    hdr.typeSize = 1;
    hdr.pixelWidth = img.width;
    hdr.pixelHeight = img.height;
    hdr.pixelDepth = 0;
    hdr.layerCount = 0;
    hdr.faceCount = 1;
    hdr.levelCount = levelCount;
    hdr.supercompressionScheme = 0; // Uncompressed KTX2 payload (GPU-ready BC7 blocks!)

    // Valid Khronos KTX2 Data Format Descriptor (DFD) for BC7_UNORM (44 bytes) or RGBA8 (92 bytes)
    const bool isBC7 = (img.vkFormat == VK_FORMAT_BC7_UNORM_BLOCK || img.vkFormat == VK_FORMAT_BC7_SRGB_BLOCK);
    std::vector<uint32_t> dfd;
    if (isBC7) {
        dfd.resize(11, 0u);
        dfd[0] = static_cast<uint32_t>(dfd.size() * sizeof(uint32_t)); // totalSize = 44
        dfd[1] = 0u;                                                   // vendorId=0, descriptorType=0 (basic)
        dfd[2] = (2u) | (40u << 16);                                   // versionNumber=2, descriptorBlockSize=40
        dfd[3] = 134u | (1u << 8) | (1u << 16);                        // colorModel=BC7(134), primaries=BT709(1), transfer=linear(1)
        dfd[4] = (3u) | (3u << 8);                                     // texelBlockDimension 4x4 (stored as dim-1)
        dfd[5] = 16u;                                                  // bytesPlane0 = 16
        dfd[6] = 0u;
        dfd[7] = (127u << 16);                                         // sample0: bitOffset=0, bitLength-1=127, channelType=0
        dfd[8] = 0u;
        dfd[9] = 0u;
        dfd[10] = 0xFFFFFFFFu;
    } else {
        // 1x1 block DFD with 4x 8-bit RGBSDA sample descriptors (R=0, G=1, B=2, A=15)
        dfd.resize(23, 0u);
        dfd[0] = static_cast<uint32_t>(dfd.size() * sizeof(uint32_t)); // totalSize = 92
        dfd[1] = 0u;                                                   // vendorId=0, descriptorType=0 (basic)
        dfd[2] = (2u) | (88u << 16);                                   // versionNumber=2, descriptorBlockSize=24 + 4*16 = 88
        dfd[3] = 1u | (1u << 8) | (1u << 16);                          // colorModel=RGBSDA(1), primaries=BT709(1), transfer=linear(1)
        dfd[4] = 0u;                                                   // texelBlockDimension 1x1 (stored as dim-1)
        dfd[5] = 4u;                                                   // bytesPlane0 = 4
        dfd[6] = 0u;
        const uint32_t channels[4] = {0u, 1u, 2u, 15u};                // KHR_DF_CHANNEL_RGBSDA_{RED,GREEN,BLUE,ALPHA}
        for (uint32_t c = 0; c < 4; ++c) {
            size_t base = 7u + c * 4u;
            dfd[base + 0] = (c * 8u) | (7u << 16) | (channels[c] << 24); // bitOffset, bitLength-1=7, channelType
            dfd[base + 1] = 0u;                                          // samplePosition
            dfd[base + 2] = 0u;                                          // sampleLower
            dfd[base + 3] = 255u;                                        // sampleUpper
        }
    }

    const uint32_t dfdByteLen = static_cast<uint32_t>(dfd.size() * sizeof(uint32_t));
    uint64_t dfdOffset = sizeof(Ktx2Header) + static_cast<uint64_t>(levelCount) * sizeof(Ktx2LevelIndex);
    hdr.dfdByteOffset = static_cast<uint32_t>(dfdOffset);
    hdr.dfdByteLength = dfdByteLen;

    // Align first mip level payload to 16 bytes (per KTX2 BC7 block alignment rule)
    uint64_t dataCursor = (dfdOffset + dfdByteLen + 15ULL) & ~15ULL;

    // KTX2 stores smallest mip first in file, levelIndex[0] points to largest mip (level 0)
    std::vector<Ktx2LevelIndex> indices(levelCount);
    for (int lvl = static_cast<int>(levelCount) - 1; lvl >= 0; --lvl) {
        dataCursor = (dataCursor + 15ULL) & ~15ULL;
        uint64_t len = img.mips[static_cast<size_t>(lvl)].data.size();
        indices[static_cast<size_t>(lvl)] = {dataCursor, len, len};
        dataCursor += len;
    }

    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;

    f.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    f.write(reinterpret_cast<const char*>(indices.data()), static_cast<std::streamsize>(indices.size() * sizeof(Ktx2LevelIndex)));
    f.write(reinterpret_cast<const char*>(dfd.data()), static_cast<std::streamsize>(dfdByteLen));

    uint64_t filePos = dfdOffset + dfdByteLen;
    const char zeros[16] = {};
    for (int lvl = static_cast<int>(levelCount) - 1; lvl >= 0; --lvl) {
        uint64_t target = indices[static_cast<size_t>(lvl)].byteOffset;
        if (target > filePos) {
            f.write(zeros, static_cast<std::streamsize>(target - filePos));
            filePos = target;
        }
        const auto& bytes = img.mips[static_cast<size_t>(lvl)].data;
        f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        filePos += bytes.size();
    }
    return f.good();
}

bool TextureCodec::loadKtx2(const std::string& path, Ktx2Image& outImg) {
    outImg = {};
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return false;

    std::streampos endPos = f.tellg();
    if (endPos < static_cast<std::streampos>(sizeof(Ktx2Header))) return false;
    const uint64_t fileSize = static_cast<uint64_t>(endPos);
    f.seekg(0, std::ios::beg);

    Ktx2Header hdr{};
    f.read(reinterpret_cast<char*>(&hdr), sizeof(hdr));
    if (!f.good()) return false;
    if (std::memcmp(hdr.identifier, kKtx2Magic, 12) != 0) return false;
    constexpr uint32_t kMaxTexDim = 16384u;
    if (hdr.pixelWidth == 0 || hdr.pixelWidth > kMaxTexDim ||
        hdr.pixelHeight == 0 || hdr.pixelHeight > kMaxTexDim) return false;
    if (hdr.pixelDepth != 0 || hdr.layerCount > 1 || hdr.faceCount != 1) return false;
    const uint32_t maxMips = maxMipLevels(hdr.pixelWidth, hdr.pixelHeight);
    if (hdr.levelCount == 0 || hdr.levelCount > maxMips) return false;
    if (hdr.supercompressionScheme != 0) return false;

    const uint64_t indexBytes = static_cast<uint64_t>(hdr.levelCount) * sizeof(Ktx2LevelIndex);
    if (indexBytes > fileSize - sizeof(Ktx2Header)) return false;

    std::vector<Ktx2LevelIndex> indices(hdr.levelCount);
    f.read(reinterpret_cast<char*>(indices.data()), static_cast<std::streamsize>(indexBytes));
    if (!f.good()) return false;

    outImg.width = hdr.pixelWidth;
    outImg.height = hdr.pixelHeight;
    outImg.vkFormat = static_cast<VkFormat>(hdr.vkFormat);
    outImg.mips.resize(hdr.levelCount);

    uint32_t w = hdr.pixelWidth;
    uint32_t h = hdr.pixelHeight;
    for (uint32_t lvl = 0; lvl < hdr.levelCount; ++lvl) {
        const uint64_t expBytes = expectedMipBytes(w, h, hdr.vkFormat);
        const uint64_t byteOffset = indices[lvl].byteOffset;
        const uint64_t byteLength = indices[lvl].byteLength;
        if (expBytes == 0ULL || byteLength != expBytes ||
            byteOffset > fileSize || byteLength > fileSize - byteOffset) {
            outImg = {};
            return false;
        }
        auto& mip = outImg.mips[lvl];
        mip.width = w;
        mip.height = h;
        mip.data.resize(static_cast<size_t>(byteLength));
        f.seekg(static_cast<std::streamoff>(byteOffset), std::ios::beg);
        f.read(reinterpret_cast<char*>(mip.data.data()), static_cast<std::streamsize>(mip.data.size()));
        if (!f.good()) {
            outImg = {};
            return false;
        }
        w = std::max(1u, w >> 1);
        h = std::max(1u, h >> 1);
    }
    return true;
}

} // namespace rfe

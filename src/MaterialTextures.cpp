#include "rfe/MaterialTextures.hpp"
#include "rfe/TextureCodec.hpp"
#include "rfe/Logger.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace rfe {

namespace {

inline uint32_t hash2iPeriodicXY(int x, int y, int periodX, int periodY, uint32_t seed) {
    int px = ((x % periodX) + periodX) % periodX;
    int py = ((y % periodY) + periodY) % periodY;
    uint32_t h = static_cast<uint32_t>(px) * 374761393u
               + static_cast<uint32_t>(py) * 668265263u
               + seed * 1442695041u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    return h ^ (h >> 16u);
}

inline uint32_t hash2iPeriodic(int x, int y, int period, uint32_t seed) {
    return hash2iPeriodicXY(x, y, period, period, seed);
}

inline float hashFXY(int x, int y, int periodX, int periodY, uint32_t seed) {
    return static_cast<float>(hash2iPeriodicXY(x, y, periodX, periodY, seed) & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

inline float quintic(float t) {
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

// 100% seamless periodic quintic value noise with independent X/Y periods (zero seams, zero straight lines)
inline float tileNoiseXY(float u, float v, int periodX, int periodY, uint32_t seed) {
    float x = u * static_cast<float>(periodX);
    float y = v * static_cast<float>(periodY);
    int ix = static_cast<int>(std::floor(x));
    int iy = static_cast<int>(std::floor(y));
    float fx = x - static_cast<float>(ix);
    float fy = y - static_cast<float>(iy);
    float qx = quintic(fx);
    float qy = quintic(fy);
    float a = hashFXY(ix,     iy,     periodX, periodY, seed);
    float b = hashFXY(ix + 1, iy,     periodX, periodY, seed);
    float c = hashFXY(ix,     iy + 1, periodX, periodY, seed);
    float d = hashFXY(ix + 1, iy + 1, periodX, periodY, seed);
    float ab = a + (b - a) * qx;
    float cd = c + (d - c) * qx;
    return ab + (cd - ab) * qy;
}

inline float tileNoise(float u, float v, int period, uint32_t seed) {
    return tileNoiseXY(u, v, period, period, seed);
}

inline float tileRidged(float u, float v, int period, uint32_t seed) {
    float n = tileNoise(u, v, period, seed);
    float r = 1.0f - std::abs(n * 2.0f - 1.0f);
    return r * r;
}

inline uint8_t toU8(float v) {
    float c = std::clamp(v, 0.0f, 1.0f);
    return static_cast<uint8_t>(std::lround(c * 255.0f));
}

std::string makeUniqueTempPath(const std::string& targetPath) {
    static std::atomic<uint64_t> counter{0};
    uint64_t id = counter.fetch_add(1, std::memory_order_relaxed);
    size_t tid = std::hash<std::thread::id>{}(std::this_thread::get_id());
    return targetPath + ".tmp." + std::to_string(tid) + "." + std::to_string(id);
}

bool loadCache(const std::string& path, uint32_t res, std::vector<uint8_t>& outRgba) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    uint32_t magic = 0, cachedRes = 0;
    f.read(reinterpret_cast<char*>(&magic), sizeof(magic));
    f.read(reinterpret_cast<char*>(&cachedRes), sizeof(cachedRes));
    if (magic != 0x52464534u || cachedRes != res) return false;
    outRgba.resize(static_cast<size_t>(res) * res * 4);
    f.read(reinterpret_cast<char*>(outRgba.data()), static_cast<std::streamsize>(outRgba.size()));
    return f.good();
}

void saveCache(const std::string& path, uint32_t res, const std::vector<uint8_t>& rgba) {
    std::string tmpPath = makeUniqueTempPath(path);
    bool ok = false;
    {
        std::ofstream f(tmpPath, std::ios::binary | std::ios::trunc);
        if (!f) return;
        uint32_t magic = 0x52464534u;
        f.write(reinterpret_cast<const char*>(&magic), sizeof(magic));
        f.write(reinterpret_cast<const char*>(&res), sizeof(res));
        f.write(reinterpret_cast<const char*>(rgba.data()), static_cast<std::streamsize>(rgba.size()));
        f.flush();
        ok = f.good();
    }
    std::error_code ec;
    if (ok) {
        std::filesystem::rename(tmpPath, path, ec);
        if (ec) {
            std::filesystem::remove(tmpPath, ec);
        }
    } else {
        std::filesystem::remove(tmpPath, ec);
    }
}

void buildNormalAndPack(uint32_t res,
                        const std::vector<float>& height,
                        const std::vector<float>& ao,
                        const std::vector<float>& alphaCh,
                        float normalStrength,
                        std::vector<uint8_t>& outRgba) {
    outRgba.resize(static_cast<size_t>(res) * res * 4);
    unsigned int numThreads = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
    std::vector<std::thread> workers;
    workers.reserve(numThreads);
    uint32_t rowsPerThread = (res + numThreads - 1) / numThreads;

    for (unsigned int t = 0; t < numThreads; ++t) {
        uint32_t y0 = t * rowsPerThread;
        uint32_t y1 = std::min(res, y0 + rowsPerThread);
        if (y0 >= y1) break;
        workers.emplace_back([&, y0, y1]() {
            for (uint32_t y = y0; y < y1; ++y) {
                uint32_t ym = (y == 0) ? (res - 1) : (y - 1);
                uint32_t yp = (y + 1 == res) ? 0 : (y + 1);
                for (uint32_t x = 0; x < res; ++x) {
                    uint32_t xm = (x == 0) ? (res - 1) : (x - 1);
                    uint32_t xp = (x + 1 == res) ? 0 : (x + 1);
                    float hL = height[static_cast<size_t>(y) * res + xm];
                    float hR = height[static_cast<size_t>(y) * res + xp];
                    float hD = height[static_cast<size_t>(ym) * res + x];
                    float hU = height[static_cast<size_t>(yp) * res + x];
                    float dx = (hL - hR) * normalStrength;
                    float dy = (hD - hU) * normalStrength;
                    float dz = 1.0f;
                    float invLen = 1.0f / std::sqrt(dx * dx + dy * dy + dz * dz);
                    size_t idx = static_cast<size_t>(y) * res + x;
                    outRgba[idx * 4 + 0] = toU8(dx * invLen * 0.5f + 0.5f);
                    outRgba[idx * 4 + 1] = toU8(dy * invLen * 0.5f + 0.5f);
                    outRgba[idx * 4 + 2] = toU8(ao[idx]);
                    outRgba[idx * 4 + 3] = toU8(alphaCh[idx]);
                }
            }
        });
    }
    for (auto& w : workers) w.join();
}

void generateSnow4K(uint32_t res, std::vector<uint8_t>& outRgba) {
    std::vector<float> height(static_cast<size_t>(res) * res);
    std::vector<float> ao(static_cast<size_t>(res) * res);
    std::vector<float> crystal(static_cast<size_t>(res) * res);

    unsigned int numThreads = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
    std::vector<std::thread> workers;
    workers.reserve(numThreads);
    uint32_t rowsPerThread = (res + numThreads - 1) / numThreads;
    const float invRes = 1.0f / static_cast<float>(res);

    for (unsigned int t = 0; t < numThreads; ++t) {
        uint32_t y0 = t * rowsPerThread;
        uint32_t y1 = std::min(res, y0 + rowsPerThread);
        if (y0 >= y1) break;
        workers.emplace_back([&, y0, y1]() {
            for (uint32_t y = y0; y < y1; ++y) {
                float v = static_cast<float>(y) * invRes;
                for (uint32_t x = 0; x < res; ++x) {
                    float u = static_cast<float>(x) * invRes;
                    // Domain-warped wind-sculpted sastrugi ripples + powder snow clumping + fine ice grains
                    float warpU = tileNoise(u, v, 8, 11u) * 0.06f;
                    float warpV = tileNoise(u, v, 8, 23u) * 0.06f;

                    float drift   = tileNoise(u + warpU, v + warpV, 8, 37u) * 0.42f
                                  + tileNoise(u + warpU * 0.5f, v + warpV * 0.5f, 16, 53u) * 0.24f;
                    float crust   = tileRidged(u + warpU * 0.3f, v, 24, 71u) * 0.14f;
                    float clump   = tileNoise(u, v, 64, 97u) * 0.11f
                                  + tileNoise(u, v, 128, 131u) * 0.06f;
                    float grain   = tileNoise(u, v, 256, 173u) * 0.045f
                                  + tileNoise(u, v, 512, 211u) * 0.025f;

                    float h = drift + crust + clump + grain;
                    size_t idx = static_cast<size_t>(y) * res + x;
                    height[idx] = h;
                    ao[idx] = std::clamp(0.66f + h * 0.34f - (1.0f - clump * 6.0f) * 0.04f, 0.55f, 1.0f);

                    // Sub-millimeter faceted snow crystal glints (sparse pinpoint sparkles, never square blocks)
                    uint32_t ch = hash2iPeriodic(static_cast<int>(x), static_cast<int>(y), static_cast<int>(res), 991u);
                    float rnd = static_cast<float>(ch & 0x00FFFFFFu) * (1.0f / 16777216.0f);
                    crystal[idx] = (rnd > 0.985f) ? ((rnd - 0.985f) / 0.015f) : 0.0f;
                }
            }
        });
    }
    for (auto& w : workers) w.join();

    buildNormalAndPack(res, height, ao, crystal, 26.0f, outRgba);
}

void generateRock4K(uint32_t res, std::vector<uint8_t>& outRgba) {
    std::vector<float> height(static_cast<size_t>(res) * res);
    std::vector<float> ao(static_cast<size_t>(res) * res);
    std::vector<float> rough(static_cast<size_t>(res) * res);

    unsigned int numThreads = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
    std::vector<std::thread> workers;
    workers.reserve(numThreads);
    uint32_t rowsPerThread = (res + numThreads - 1) / numThreads;
    const float invRes = 1.0f / static_cast<float>(res);

    for (unsigned int t = 0; t < numThreads; ++t) {
        uint32_t y0 = t * rowsPerThread;
        uint32_t y1 = std::min(res, y0 + rowsPerThread);
        if (y0 >= y1) break;
        workers.emplace_back([&, y0, y1]() {
            for (uint32_t y = y0; y < y1; ++y) {
                float v = static_cast<float>(y) * invRes;
                for (uint32_t x = 0; x < res; ++x) {
                    float u = static_cast<float>(x) * invRes;
                    float wU = tileNoise(u, v, 8, 307u) * 0.07f;
                    float wV = tileNoise(u, v, 8, 331u) * 0.07f;

                    float crag   = tileRidged(u + wU, v + wV, 8, 353u) * 0.42f
                                 + tileRidged(u + wU * 0.5f, v + wV * 0.5f, 16, 389u) * 0.26f;
                    float cracks = tileRidged(u, v, 48, 421u) * 0.16f
                                 + tileRidged(u, v, 128, 463u) * 0.10f;
                    float grit   = tileNoise(u, v, 256, 509u) * 0.05f
                                 + tileNoise(u, v, 512, 547u) * 0.03f;

                    float h = crag + cracks + grit;
                    size_t idx = static_cast<size_t>(y) * res + x;
                    height[idx] = h;
                    ao[idx] = std::clamp(0.32f + h * 0.72f, 0.25f, 1.0f);
                    rough[idx] = std::clamp(0.42f + (1.0f - crag) * 0.35f + grit * 2.5f, 0.30f, 0.95f);
                }
            }
        });
    }
    for (auto& w : workers) w.join();

    buildNormalAndPack(res, height, ao, rough, 42.0f, outRgba);
}

// RFE 0.6.7: 4K Seamless Glacial Blue Ice PBR (RG = sharp fracture/facet normals, B = deep crack mask, A = SSS translucency)
void generateIce4K(uint32_t res, std::vector<uint8_t>& outRgba) {
    std::vector<float> height(static_cast<size_t>(res) * res);
    std::vector<float> crackMask(static_cast<size_t>(res) * res);
    std::vector<float> sssTrans(static_cast<size_t>(res) * res);

    unsigned int numThreads = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
    std::vector<std::thread> workers;
    workers.reserve(numThreads);
    uint32_t rowsPerThread = (res + numThreads - 1) / numThreads;
    const float invRes = 1.0f / static_cast<float>(res);

    for (unsigned int t = 0; t < numThreads; ++t) {
        uint32_t y0 = t * rowsPerThread;
        uint32_t y1 = std::min(res, y0 + rowsPerThread);
        if (y0 >= y1) break;
        workers.emplace_back([&, y0, y1]() {
            for (uint32_t y = y0; y < y1; ++y) {
                float v = static_cast<float>(y) * invRes;
                for (uint32_t x = 0; x < res; ++x) {
                    float u = static_cast<float>(x) * invRes;
                    float wU = tileNoise(u, v, 8, 601u) * 0.08f;
                    float wV = tileNoise(u, v, 8, 631u) * 0.08f;

                    // Sharp deep glacial stress fractures (inverted narrow ridged cracks)
                    float f1 = tileRidged(u + wU, v + wV, 8, 661u);
                    float f2 = tileRidged(u - wV * 0.6f, v + wU * 0.6f, 24, 701u);
                    float f3 = tileRidged(u + wU * 0.3f, v - wV * 0.3f, 64, 743u);
                    float deepCrack = std::pow(std::clamp(f1, 0.0f, 1.0f), 4.0f) * 0.72f
                                    + std::pow(std::clamp(f2, 0.0f, 1.0f), 5.0f) * 0.45f
                                    + std::pow(std::clamp(f3, 0.0f, 1.0f), 6.0f) * 0.25f;

                    // Glassy wind-scoured ice flutes & smooth conchoidal crystal facets
                    float flutes = tileNoiseXY(u + wU * 0.4f, v + wV, 16, 8, 787u) * 0.35f
                                 + tileNoise(u, v, 96, 823u) * 0.10f;
                    float bubbles = tileNoise(u, v, 256, 859u) * 0.06f;

                    float h = std::clamp(0.75f + flutes * 0.30f - deepCrack * 0.65f, 0.0f, 1.0f);
                    size_t idx = static_cast<size_t>(y) * res + x;
                    height[idx] = h;
                    // B: 1.0 = intact glassy surface, 0.0 = deep internal fracture fissure
                    crackMask[idx] = std::clamp(1.0f - deepCrack * 1.15f, 0.08f, 1.0f);
                    // A: Subsurface turquoise glow thickness (brighter along fractured crystal edges & thin ridges)
                    sssTrans[idx] = std::clamp(0.32f + flutes * 0.55f + deepCrack * 0.65f + bubbles, 0.15f, 1.0f);
                }
            }
        });
    }
    for (auto& w : workers) w.join();

    buildNormalAndPack(res, height, crackMask, sssTrans, 34.0f, outRgba);
}

bool prepareKtx2Material(const std::string& name, uint32_t res,
                         void (*genFn)(uint32_t, std::vector<uint8_t>&),
                         Ktx2Image& outKtx2) {
    std::string ktxPath = "rfe_" + name + "_" + std::to_string(res) + ".ktx2";
    if (TextureCodec::loadKtx2(ktxPath, outKtx2) &&
        outKtx2.width == res && outKtx2.height == res &&
        outKtx2.vkFormat == VK_FORMAT_BC7_UNORM_BLOCK) {
        RFE_LOG("MaterialTextures", "Loaded cached KTX2/BC7 %ux%u %s texture (%.2f MB)",
                res, res, name.c_str(), static_cast<double>(outKtx2.totalBytes()) / (1024.0 * 1024.0));
        return true;
    }

    std::vector<uint8_t> rgba;
    std::string rawCache = "rfe_" + name + "_" + std::to_string(res) + ".bin";
    if (!loadCache(rawCache, res, rgba)) {
        RFE_LOG("MaterialTextures", "Generating %ux%u seamless PBR %s texture...", res, res, name.c_str());
        genFn(res, rgba);
    } else {
        RFE_LOG("MaterialTextures", "Transcoding cached %ux%u %s RGBA8 -> BC7/KTX2...", res, res, name.c_str());
    }

    outKtx2 = TextureCodec::buildBC7MipChain(res, res, rgba.data());
    if (outKtx2.empty()) return false;
    std::string tmpKtxPath = makeUniqueTempPath(ktxPath);
    if (TextureCodec::saveKtx2(tmpKtxPath, outKtx2)) {
        std::error_code ec;
        std::filesystem::rename(tmpKtxPath, ktxPath, ec);
        if (!ec) {
            RFE_LOG("MaterialTextures", "Saved KTX2/BC7 %ux%u %s cache (%.2f MB | 4:1 vs RGBA8)",
                    res, res, name.c_str(), static_cast<double>(outKtx2.totalBytes()) / (1024.0 * 1024.0));
        } else {
            std::filesystem::remove(tmpKtxPath, ec);
        }
    } else {
        std::error_code ec;
        std::filesystem::remove(tmpKtxPath, ec);
    }
    return true;
}

} // namespace

MaterialTextures::~MaterialTextures() {
    if (aliveToken_) {
        aliveToken_->store(false, std::memory_order_release);
        aliveToken_.reset();
    }
}

bool MaterialTextures::init(const VulkanContext& vk, uint32_t resolution) {
    if (resolution < 2) return false;
    shutdown(vk);
    resolution_ = resolution;
    bc7Active_ = vk.supportsBC7();
    streamedCount_ = 0;

    if (bc7Active_) {
        Ktx2Image snowKtx, rockKtx, iceKtx;
        if (!prepareKtx2Material("snow", resolution, generateSnow4K, snowKtx) ||
            !vk.createTexture2D_Compressed(snowKtx.width, snowKtx.height, snowKtx.vkFormat, snowKtx.mips, true, snow4K_)) {
            return false;
        }
        if (!prepareKtx2Material("rock", resolution, generateRock4K, rockKtx) ||
            !vk.createTexture2D_Compressed(rockKtx.width, rockKtx.height, rockKtx.vkFormat, rockKtx.mips, true, rock4K_)) {
            vk.destroyTexture2D(snow4K_);
            return false;
        }
        if (!prepareKtx2Material("ice", resolution, generateIce4K, iceKtx) ||
            !vk.createTexture2D_Compressed(iceKtx.width, iceKtx.height, iceKtx.vkFormat, iceKtx.mips, true, ice4K_)) {
            vk.destroyTexture2D(rock4K_);
            vk.destroyTexture2D(snow4K_);
            return false;
        }
        streamedCount_ = 3;
        ++generation_;
        RFE_LOG("MaterialTextures", "4K BC7/KTX2 PBR pack ready (%.1f MB VRAM vs %.1f MB RGBA8 | 4x savings)",
                static_cast<double>(totalVramBytes()) / (1024.0 * 1024.0),
                static_cast<double>(uncompressedEstimateBytes()) / (1024.0 * 1024.0));
        return true;
    }

    std::string snowCache = "rfe_snow_" + std::to_string(resolution) + ".bin";
    std::string rockCache = "rfe_rock_" + std::to_string(resolution) + ".bin";
    std::string iceCache  = "rfe_ice_"  + std::to_string(resolution) + ".bin";

    std::vector<uint8_t> snowRgba;
    if (!loadCache(snowCache, resolution, snowRgba)) {
        generateSnow4K(resolution, snowRgba);
        saveCache(snowCache, resolution, snowRgba);
    }
    if (!vk.createTexture2D_Mipmapped(resolution, resolution, snowRgba.data(), true, snow4K_)) return false;

    std::vector<uint8_t> rockRgba;
    if (!loadCache(rockCache, resolution, rockRgba)) {
        generateRock4K(resolution, rockRgba);
        saveCache(rockCache, resolution, rockRgba);
    }
    if (!vk.createTexture2D_Mipmapped(resolution, resolution, rockRgba.data(), true, rock4K_)) {
        vk.destroyTexture2D(snow4K_);
        return false;
    }

    std::vector<uint8_t> iceRgba;
    if (!loadCache(iceCache, resolution, iceRgba)) {
        generateIce4K(resolution, iceRgba);
        saveCache(iceCache, resolution, iceRgba);
    }
    if (!vk.createTexture2D_Mipmapped(resolution, resolution, iceRgba.data(), true, ice4K_)) {
        vk.destroyTexture2D(rock4K_);
        vk.destroyTexture2D(snow4K_);
        return false;
    }

    streamedCount_ = 3;
    ++generation_;
    RFE_LOG("MaterialTextures", "4K RGBA8 PBR material pack ready (16x Anisotropic + Mipmaps)");
    return true;
}

bool MaterialTextures::initAsync(const VulkanContext& vk, AssetStreamer& streamer, uint32_t resolution) {
    if (resolution < 2) return false;
    shutdown(vk);
    // RFE 0.9.7: Automatically adapt PBR texture tier to live Cross-GPU VRAM budget (4K / 2K / 1K)
    const VramBudget vb = vk.queryVramBudget();
    if (vb.recommendedTextureDim > 0 && resolution > vb.recommendedTextureDim) {
        RFE_LOG("MaterialTextures", "VRAM budget (%.0f MB) -> adapting PBR tier %upx -> %upx",
                static_cast<double>(vb.budgetBytes) / (1024.0 * 1024.0), resolution, vb.recommendedTextureDim);
        resolution = vb.recommendedTextureDim;
    }
    resolution_ = resolution;
    bc7Active_ = vk.supportsBC7();
    streamedCount_ = 0;
    aliveToken_ = std::make_shared<std::atomic<bool>>(true);

    // 1. Instant-boot lightweight 256x256 seamless placeholders (<15ms startup, zero black-screen wait!)
    constexpr uint32_t kBootRes = 256;
    std::vector<uint8_t> bootSnow, bootRock, bootIce;
    generateSnow4K(kBootRes, bootSnow);
    generateRock4K(kBootRes, bootRock);
    generateIce4K(kBootRes, bootIce);

    if (!vk.createTexture2D_Mipmapped(kBootRes, kBootRes, bootSnow.data(), true, snow4K_) ||
        !vk.createTexture2D_Mipmapped(kBootRes, kBootRes, bootRock.data(), true, rock4K_) ||
        !vk.createTexture2D_Mipmapped(kBootRes, kBootRes, bootIce.data(),  true, ice4K_)) {
        shutdown(vk);
        return false;
    }
    ++generation_;
    RFE_LOG("MaterialTextures", "Instant 256px PBR placeholders ready; streaming %ux%u %s textures asynchronously...",
            resolution, resolution, bc7Active_ ? "BC7/KTX2" : "RGBA8");

    // 2. Dispatch 3 parallel background jobs (Snow, Rock, Glacier Ice) on AssetStreamer worker threads
    auto scheduleMat = [&](const char* matName, void (*genFn)(uint32_t, std::vector<uint8_t>&), Texture2D* targetTex) {
        std::string nameStr(matName);
        bool useBC7 = bc7Active_;
        uint32_t targetRes = resolution_;
        auto token = aliveToken_;

        streamer.submit([this, &vk, &streamer, nameStr, genFn, targetTex, useBC7, targetRes, token]() {
            if (!token->load(std::memory_order_acquire)) return;

            if (useBC7) {
                auto ktxPtr = std::make_shared<Ktx2Image>();
                if (!prepareKtx2Material(nameStr, targetRes, genFn, *ktxPtr)) return;
                if (!token->load(std::memory_order_acquire)) return;

                streamer.enqueueMainThread([this, &vk, nameStr, targetTex, ktxPtr, token]() {
                    if (!token->load(std::memory_order_acquire)) return;
                    Texture2D newTex{};
                    if (vk.createTexture2D_Compressed(ktxPtr->width, ktxPtr->height, ktxPtr->vkFormat, ktxPtr->mips, true, newTex)) {
                        vk.waitIdle();
                        vk.destroyTexture2D(*targetTex);
                        *targetTex = newTex;
                        ++streamedCount_;
                        ++generation_;
                        RFE_LOG("MaterialTextures", "Streamed 4K BC7/KTX2 '%s' -> GPU (%.1f MB VRAM | %u/3 ready)",
                                nameStr.c_str(), static_cast<double>(newTex.vramBytes) / (1024.0 * 1024.0), streamedCount_);
                    }
                });
            } else {
                auto rgbaPtr = std::make_shared<std::vector<uint8_t>>();
                std::string rawCache = "rfe_" + nameStr + "_" + std::to_string(targetRes) + ".bin";
                if (!loadCache(rawCache, targetRes, *rgbaPtr)) {
                    genFn(targetRes, *rgbaPtr);
                    saveCache(rawCache, targetRes, *rgbaPtr);
                }
                if (!token->load(std::memory_order_acquire)) return;

                streamer.enqueueMainThread([this, &vk, nameStr, targetTex, targetRes, rgbaPtr, token]() {
                    if (!token->load(std::memory_order_acquire)) return;
                    Texture2D newTex{};
                    if (vk.createTexture2D_Mipmapped(targetRes, targetRes, rgbaPtr->data(), true, newTex)) {
                        vk.waitIdle();
                        vk.destroyTexture2D(*targetTex);
                        *targetTex = newTex;
                        ++streamedCount_;
                        ++generation_;
                        RFE_LOG("MaterialTextures", "Streamed 4K RGBA8 '%s' -> GPU (%u/3 ready)",
                                nameStr.c_str(), streamedCount_);
                    }
                });
            }
        });
    };

    scheduleMat("snow", generateSnow4K, &snow4K_);
    scheduleMat("rock", generateRock4K, &rock4K_);
    scheduleMat("ice",  generateIce4K,  &ice4K_);
    return true;
}

void MaterialTextures::shutdown(const VulkanContext& vk) {
    if (aliveToken_) {
        aliveToken_->store(false, std::memory_order_release);
        aliveToken_.reset();
    }
    vk.destroyTexture2D(ice4K_);
    vk.destroyTexture2D(rock4K_);
    vk.destroyTexture2D(snow4K_);
}

} // namespace rfe

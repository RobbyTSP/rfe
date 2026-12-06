#include "rfe/MaterialTextures.hpp"
#include "rfe/Logger.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace rfe {

namespace {

inline uint32_t hash2iPeriodic(int x, int y, int period, uint32_t seed) {
    int px = ((x % period) + period) % period;
    int py = ((y % period) + period) % period;
    uint32_t h = static_cast<uint32_t>(px) * 374761393u
               + static_cast<uint32_t>(py) * 668265263u
               + seed * 1442695041u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    return h ^ (h >> 16u);
}

inline float hashF(int x, int y, int period, uint32_t seed) {
    return static_cast<float>(hash2iPeriodic(x, y, period, seed) & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

inline float quintic(float t) {
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

// 100% seamless periodic quintic value noise (zero seams, zero straight lines)
inline float tileNoise(float u, float v, int period, uint32_t seed) {
    float x = u * static_cast<float>(period);
    float y = v * static_cast<float>(period);
    int ix = static_cast<int>(std::floor(x));
    int iy = static_cast<int>(std::floor(y));
    float fx = x - static_cast<float>(ix);
    float fy = y - static_cast<float>(iy);
    float qx = quintic(fx);
    float qy = quintic(fy);
    float a = hashF(ix,     iy,     period, seed);
    float b = hashF(ix + 1, iy,     period, seed);
    float c = hashF(ix,     iy + 1, period, seed);
    float d = hashF(ix + 1, iy + 1, period, seed);
    float ab = a + (b - a) * qx;
    float cd = c + (d - c) * qx;
    return ab + (cd - ab) * qy;
}

inline float tileRidged(float u, float v, int period, uint32_t seed) {
    float n = tileNoise(u, v, period, seed);
    float r = 1.0f - std::abs(n * 2.0f - 1.0f);
    return r * r;
}

inline uint8_t toU8(float v) {
    float c = std::clamp(v, 0.0f, 1.0f);
    return static_cast<uint8_t>(c * 255.0f + 0.5f);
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
    std::ofstream f(path, std::ios::binary);
    if (!f) return;
    uint32_t magic = 0x52464534u;
    f.write(reinterpret_cast<const char*>(&magic), sizeof(magic));
    f.write(reinterpret_cast<const char*>(&res), sizeof(res));
    f.write(reinterpret_cast<const char*>(rgba.data()), static_cast<std::streamsize>(rgba.size()));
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
                    float flutes = tileNoise(u + wU * 0.4f, v * 0.5f + wV, 16, 787u) * 0.35f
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

} // namespace

bool MaterialTextures::init(const VulkanContext& vk, uint32_t resolution) {
    if (resolution < 2) return false;
    resolution_ = resolution;
    std::string snowCache = "rfe_snow_" + std::to_string(resolution) + ".bin";
    std::string rockCache = "rfe_rock_" + std::to_string(resolution) + ".bin";
    std::string iceCache  = "rfe_ice_"  + std::to_string(resolution) + ".bin";

    std::vector<uint8_t> snowRgba;
    if (!loadCache(snowCache, resolution, snowRgba)) {
        RFE_LOG("MaterialTextures", "Generating %ux%u seamless 4K PBR snow texture...", resolution, resolution);
        generateSnow4K(resolution, snowRgba);
        saveCache(snowCache, resolution, snowRgba);
    } else {
        RFE_LOG("MaterialTextures", "Loaded cached %ux%u 4K snow texture", resolution, resolution);
    }
    if (!vk.createTexture2D_Mipmapped(resolution, resolution, snowRgba.data(), true, snow4K_)) {
        return false;
    }

    std::vector<uint8_t> rockRgba;
    if (!loadCache(rockCache, resolution, rockRgba)) {
        RFE_LOG("MaterialTextures", "Generating %ux%u seamless 4K PBR rock texture...", resolution, resolution);
        generateRock4K(resolution, rockRgba);
        saveCache(rockCache, resolution, rockRgba);
    } else {
        RFE_LOG("MaterialTextures", "Loaded cached %ux%u 4K rock texture", resolution, resolution);
    }
    if (!vk.createTexture2D_Mipmapped(resolution, resolution, rockRgba.data(), true, rock4K_)) {
        vk.destroyTexture2D(snow4K_);
        return false;
    }

    std::vector<uint8_t> iceRgba;
    if (!loadCache(iceCache, resolution, iceRgba)) {
        RFE_LOG("MaterialTextures", "Generating %ux%u seamless 4K PBR glacier ice texture...", resolution, resolution);
        generateIce4K(resolution, iceRgba);
        saveCache(iceCache, resolution, iceRgba);
    } else {
        RFE_LOG("MaterialTextures", "Loaded cached %ux%u 4K glacier ice texture", resolution, resolution);
    }
    if (!vk.createTexture2D_Mipmapped(resolution, resolution, iceRgba.data(), true, ice4K_)) {
        vk.destroyTexture2D(rock4K_);
        vk.destroyTexture2D(snow4K_);
        return false;
    }

    RFE_LOG("MaterialTextures", "4K PBR material pack ready (Snow, Rock & Glacier Ice | 16x Anisotropic + Mipmaps)");
    return true;
}

void MaterialTextures::shutdown(const VulkanContext& vk) {
    vk.destroyTexture2D(ice4K_);
    vk.destroyTexture2D(rock4K_);
    vk.destroyTexture2D(snow4K_);
}

} // namespace rfe

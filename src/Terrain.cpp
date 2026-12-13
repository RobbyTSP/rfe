#include "rfe/Terrain.hpp"
#include "rfe/Logger.hpp"
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#include <cmath>
#include <algorithm>
#include <iostream>
#include <array>

namespace rfe {
namespace {
constexpr double kEarthCircumference = 40075016.686;
constexpr double kEverestLat = 27.9881;
constexpr double kEverestLon = 86.9250;
constexpr int kTileZ = 12;
constexpr int kTileXMin = 3035;
constexpr int kTileYMin = 1714;
constexpr double kPi = 3.14159265358979323846;

inline float hash2(int x, int z) {
    uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(z) * 668265263u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h = h ^ (h >> 16u);
    return static_cast<float>(h & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

inline float valueNoise(float x, float z) {
    int ix = static_cast<int>(std::floor(x));
    int iz = static_cast<int>(std::floor(z));
    float fx = x - ix;
    float fz = z - iz;
    float ux = fx * fx * fx * (fx * (fx * 6.0f - 15.0f) + 10.0f);
    float uz = fz * fz * fz * (fz * (fz * 6.0f - 15.0f) + 10.0f);
    float a = hash2(ix, iz);
    float b = hash2(ix + 1, iz);
    float c = hash2(ix, iz + 1);
    float d = hash2(ix + 1, iz + 1);
    return a + (b - a) * ux + (c - a) * uz + (a - b - c + d) * ux * uz;
}

inline int cdlodLevelOffset(int lvl) {
    return ((1 << (2 * lvl)) - 1) / 3;
}

inline float distSqToAabb(const glm::vec3& p, const glm::vec3& mn, const glm::vec3& mx) {
    float dx = std::max({mn.x - p.x, 0.0f, p.x - mx.x});
    float dy = std::max({mn.y - p.y, 0.0f, p.y - mx.y});
    float dz = std::max({mn.z - p.z, 0.0f, p.z - mx.z});
    return dx * dx + dy * dy + dz * dz;
}

bool aabbInFrustum(const glm::mat4& vp, const glm::vec3& mn, const glm::vec3& mx) {
    // Pad bounds generously so steep ridges / edge chunks never pop out
    glm::vec3 bMin = mn - glm::vec3(60.0f);
    glm::vec3 bMax = mx + glm::vec3(60.0f);
    std::array<glm::vec4, 6> planes;
    planes[0] = glm::vec4(vp[0][3] + vp[0][0], vp[1][3] + vp[1][0], vp[2][3] + vp[2][0], vp[3][3] + vp[3][0]);
    planes[1] = glm::vec4(vp[0][3] - vp[0][0], vp[1][3] - vp[1][0], vp[2][3] - vp[2][0], vp[3][3] - vp[3][0]);
    planes[2] = glm::vec4(vp[0][3] + vp[0][1], vp[1][3] + vp[1][1], vp[2][3] + vp[2][1], vp[3][3] + vp[3][1]);
    planes[3] = glm::vec4(vp[0][3] - vp[0][1], vp[1][3] - vp[1][1], vp[2][3] - vp[2][1], vp[3][3] - vp[3][1]);
    // Vulkan [0, 1] depth near plane is z >= 0 (row 2), far plane is z <= w (row 3 - row 2)
    planes[4] = glm::vec4(vp[0][2],            vp[1][2],            vp[2][2],            vp[3][2]);
    planes[5] = glm::vec4(vp[0][3] - vp[0][2], vp[1][3] - vp[1][2], vp[2][3] - vp[2][2], vp[3][3] - vp[3][2]);

    for (const auto& p : planes) {
        glm::vec3 n(p.x, p.y, p.z);
        glm::vec3 pv(n.x >= 0.0f ? bMax.x : bMin.x, n.y >= 0.0f ? bMax.y : bMin.y, n.z >= 0.0f ? bMax.z : bMin.z);
        if (glm::dot(n, pv) + p.w < 0.0f) return false;
    }
    return true;
}
} // namespace

void Terrain::destroy(const VulkanContext& ctx) {
    ctx.destroyBuffer(cdlodVbo_);
    ctx.destroyBuffer(cdlodEbo_);
    cdlodIndexCount_ = 0;
    cdlodMinY_.clear();
    cdlodMaxY_.clear();
    for (auto& c : chunks_) {
        ctx.destroyBuffer(c.vbo);
        ctx.destroyBuffer(c.ebo);
    }
    chunks_.clear();
    ctx.destroyTexture2D(minimapTex_);
    ctx.destroyTexture2D(heightmapTex_);
    heights_.clear();
    meshGridHeights_.clear();
    meshGridDim_ = 0;
    width_ = 0;
    height_ = 0;
}

bool Terrain::loadFromTerrarium(const VulkanContext& ctx, const std::string& pngPath) {
    destroy(ctx);
    landmarks_.clear();
    crevasses_.clear();
    lakes_.clear();
    mountainId_ = MountainId::Everest;
    customSectorName_.clear();
    himalayaSectorActive_ = false;
    activeHimalayaZoom_ = 0;
    refLat_ = kEverestLat;
    refLon_ = kEverestLon;
    useWebMercatorTiles_ = true;
    int w = 0, h = 0, channels = 0;
    unsigned char* data = stbi_load(pngPath.c_str(), &w, &h, &channels, 3);
    if (!data || w < 4 || h < 4) {
        if (data) stbi_image_free(data);
        std::cerr << "[RFE Terrain] Failed to load (or DEM < 4x4): " << pngPath << "\n";
        return false;
    }
    width_ = w;
    height_ = h;

    const double cosLat = std::cos(kEverestLat * kPi / 180.0);
    const double nTiles = static_cast<double>(1 << kTileZ);
    metersPerPixel_ = static_cast<float>((kEarthCircumference * cosLat / nTiles) / 256.0);
    worldSize_ = metersPerPixel_ * static_cast<float>(width_);

    double tx = (kEverestLon + 180.0) / 360.0 * nTiles;
    double latRad = kEverestLat * kPi / 180.0;
    double ty = (1.0 - std::asinh(std::tan(latRad)) / kPi) * 0.5 * nTiles;
    originPx_ = static_cast<float>((tx - kTileXMin) * 256.0);
    originPy_ = static_cast<float>((ty - kTileYMin) * 256.0);

    heights_.resize(static_cast<size_t>(width_) * height_);
    minElev_ = 99999.0f;
    maxElev_ = -99999.0f;

    for (int y = 0; y < height_; ++y) {
        for (int x = 0; x < width_; ++x) {
            size_t idx = (static_cast<size_t>(y) * width_ + x) * 3;
            float r = static_cast<float>(data[idx + 0]);
            float g = static_cast<float>(data[idx + 1]);
            float b = static_cast<float>(data[idx + 2]);
            float h = (r * 256.0f + g + b / 256.0f) - 32768.0f;
            heights_[static_cast<size_t>(y) * width_ + x] = h;
            minElev_ = std::min(minElev_, h);
            maxElev_ = std::max(maxElev_, h);
        }
    }
    stbi_image_free(data);

    RFE_LOG("Terrain", "Loaded %dx%d DEM | %.2f km x %.2f km (%.1f km^2) | Elev: %.1fm .. %.1fm",
            width_, height_, worldSize_ / 1000.0f, worldSize_ / 1000.0f,
            (worldSize_ * worldSize_ / 1e6f), minElev_, maxElev_);

    initLandmarks();
    initKhumbuCrevasses();
    initGlacialLakes();
    if (!buildChunks(ctx) || !buildCdlodResources(ctx) ||
        !buildMinimapTexture(ctx) || !buildHeightmapTexture(ctx)) {
        destroy(ctx);
        return false;
    }
    return true;
}

MountainId Terrain::parseMountainId(const std::string& idStr) {
    std::string l = idStr;
    for (char& c : l) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (l == "k2" || l == "chhogori") return MountainId::K2;
    if (l == "matterhorn" || l == "cervino") return MountainId::Matterhorn;
    if (l == "mont_blanc" || l == "montblanc" || l == "mont-blanc") return MountainId::MontBlanc;
    if (l == "zugspitze") return MountainId::Zugspitze;
    return MountainId::Everest;
}

const char* Terrain::mountainIdString(MountainId id) {
    switch (id) {
        case MountainId::Everest:    return "everest";
        case MountainId::K2:         return "k2";
        case MountainId::Matterhorn: return "matterhorn";
        case MountainId::MontBlanc:  return "mont_blanc";
        case MountainId::Zugspitze:  return "zugspitze";
        default:                     return "everest";
    }
}

const char* Terrain::mountainDisplayName(MountainId id) {
    switch (id) {
        case MountainId::Everest:    return "MT. EVEREST (8,849m)";
        case MountainId::K2:         return "K2 / CHHOGORI (8,611m)";
        case MountainId::Matterhorn: return "MATTERHORN (4,478m)";
        case MountainId::MontBlanc:  return "MONT BLANC (4,808m)";
        case MountainId::Zugspitze:  return "ZUGSPITZE (2,962m)";
        default:                     return "MT. EVEREST (8,849m)";
    }
}

namespace {
float fbmRidged2D(float x, float z, int octaves) {
    float sum = 0.0f, amp = 0.55f, freq = 1.0f, norm = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        float n = valueNoise(x * freq + static_cast<float>(i) * 19.3f, z * freq - static_cast<float>(i) * 11.7f);
        float r = 1.0f - std::abs(n * 2.0f - 1.0f);
        sum += (r * r) * amp;
        norm += amp;
        freq *= 2.07f;
        amp *= 0.48f;
    }
    return (norm > 1e-5f) ? (sum / norm) : 0.0f;
}
} // namespace

bool Terrain::loadMountain(const VulkanContext& ctx, MountainId id, const std::string& everestPngPath) {
    if (id == MountainId::Everest) {
        return loadFromTerrarium(ctx, everestPngPath);
    }

    // RFE 0.8.8: High-resolution 1024x1024 geologically sculpted DEM for K2, Matterhorn, Mont Blanc & Zugspitze
    destroy(ctx);
    landmarks_.clear();
    crevasses_.clear();
    lakes_.clear();
    mountainId_ = id;
    customSectorName_.clear();
    himalayaSectorActive_ = false;
    activeHimalayaZoom_ = 0;
    useWebMercatorTiles_ = false;

    struct PeakSpec {
        double lat, lon;
        float baseElev, summitElev, worldKm;
        float sharpExp, ridgeCount, ridgeWeight, flankNoise, seedOff;
    };
    PeakSpec sp{};
    switch (id) {
        case MountainId::K2:
            sp = {35.8808, 76.5155, 4250.0f, 8611.0f, 26.0f, 1.38f, 3.0f, 0.28f, 640.0f, 11.0f};
            break;
        case MountainId::Matterhorn:
            // Iconic 4-faced pyramidal horn (Hornli, Lion, Zmutt, Furggen ridges)
            sp = {45.9763, 7.6586, 1620.0f, 4478.0f, 16.0f, 1.65f, 4.0f, 0.36f, 380.0f, 37.0f};
            break;
        case MountainId::MontBlanc:
            // Broad glaciated snow dome + sweeping Bosses & Bionnassay ridges
            sp = {45.8326, 6.8652, 1380.0f, 4808.0f, 20.0f, 1.12f, 3.0f, 0.22f, 460.0f, 73.0f};
            break;
        case MountainId::Zugspitze:
        default:
            // Dramatic Wetterstein limestone massif + Hollentalferner & Eibsee basin
            sp = {47.4211, 10.9854, 960.0f, 2962.0f, 14.0f, 1.24f, 2.0f, 0.32f, 310.0f, 129.0f};
            break;
    }

    refLat_ = sp.lat;
    refLon_ = sp.lon;
    width_ = 1024;
    height_ = 1024;
    worldSize_ = sp.worldKm * 1000.0f;
    metersPerPixel_ = worldSize_ / static_cast<float>(width_);
    originPx_ = 512.0f;
    originPy_ = 512.0f;

    heights_.resize(static_cast<size_t>(width_) * height_);
    minElev_ = 99999.0f;
    maxElev_ = -99999.0f;
    float relief = sp.summitElev - sp.baseElev;
    float halfW = worldSize_ * 0.5f;

    for (int py = 0; py < height_; ++py) {
        float wz = (static_cast<float>(py) - originPy_) * metersPerPixel_;
        for (int px = 0; px < width_; ++px) {
            float wx = (static_cast<float>(px) - originPx_) * metersPerPixel_;
            float nx = wx / halfW; // -1..+1
            float nz = wz / halfW;
            float r = std::sqrt(nx * nx + nz * nz);
            float ang = std::atan2(nz, nx);

            // Iconic arête ridges radiating from summit
            float ridgeWave = std::pow(std::abs(std::cos(ang * sp.ridgeCount * 0.5f + 0.35f)), 2.2f);
            float mainCone = std::exp(-std::pow(r * 2.15f, sp.sharpExp));
            float ridgeLift = std::exp(-r * 1.45f) * ridgeWave * sp.ridgeWeight;

            // Secondary neighboring massif peaks around the range
            float sub1 = std::exp(-((nx + 0.42f) * (nx + 0.42f) + (nz - 0.28f) * (nz - 0.28f)) * 9.0f) * 0.58f;
            float sub2 = std::exp(-((nx - 0.38f) * (nx - 0.38f) + (nz + 0.36f) * (nz + 0.36f)) * 8.5f) * 0.52f;
            float valleyCarve = std::exp(-((nx - 0.05f) * (nx - 0.05f) * 14.0f + (nz - 0.46f) * (nz - 0.46f) * 5.0f)) * 0.24f;

            // Multi-octave alpine ridged fractal detail
            float fbm = fbmRidged2D(nx * 3.8f + sp.seedOff, nz * 3.8f - sp.seedOff, 5);
            float detail = (fbm - 0.36f) * sp.flankNoise * std::clamp(0.25f + r * 1.6f, 0.25f, 1.35f);

            float h = sp.baseElev + relief * std::clamp(mainCone + ridgeLift + sub1 + sub2 - valleyCarve, 0.0f, 1.0f) + detail;
            // Pin exact real summit altitude at center (0,0)
            float summitPin = std::exp(-(r * r) * 380.0f);
            h = h + (sp.summitElev - h) * summitPin;

            heights_[static_cast<size_t>(py) * width_ + px] = h;
            minElev_ = std::min(minElev_, h);
            maxElev_ = std::max(maxElev_, h);
        }
    }

    RFE_LOG("Terrain", "Generated 1024x1024 Multi-Mountain DEM: %s (%.1f km^2 | Elev: %.0fm .. %.0fm)",
            mountainDisplayName(id), (worldSize_ * worldSize_) / 1e6f, minElev_, maxElev_);

    initMountainFeatures(id);
    if (!buildChunks(ctx) || !buildCdlodResources(ctx) ||
        !buildMinimapTexture(ctx) || !buildHeightmapTexture(ctx)) {
        destroy(ctx);
        return false;
    }
    return true;
}

bool Terrain::loadHimalayaSector(const VulkanContext& ctx, HimalayaAtlas& atlas,
                                 double centerLat, double centerLon,
                                 const std::string& sectorName,
                                 float sectorSizeM, int demRes) {
    if (!atlas.isAvailable() || demRes < 64 || sectorSizeM < 2000.0f) return false;

    std::vector<float> stitched;
    float minE = 0.0f, maxE = 0.0f;
    int bestZoom = 0;
    if (!atlas.stitchSectorDem(centerLat, centerLon, sectorSizeM, demRes, stitched, minE, maxE, &bestZoom)) {
        return false;
    }

    destroy(ctx);
    landmarks_.clear();
    crevasses_.clear();
    lakes_.clear();

    mountainId_ = MountainId::Everest;
    customSectorName_ = sectorName;
    himalayaSectorActive_ = true;
    activeHimalayaZoom_ = bestZoom;
    useWebMercatorTiles_ = false;
    refLat_ = centerLat;
    refLon_ = centerLon;
    width_ = demRes;
    height_ = demRes;
    worldSize_ = sectorSizeM;
    metersPerPixel_ = worldSize_ / static_cast<float>(demRes);
    originPx_ = static_cast<float>(demRes) * 0.5f;
    originPy_ = static_cast<float>(demRes) * 0.5f;
    heights_ = std::move(stitched);
    minElev_ = minE;
    maxElev_ = maxE;

    // Populate authentic landmarks & expedition camps for this Himalaya sector
    const double dEverest = std::hypot(centerLat - kEverestLat, centerLon - kEverestLon);
    if (dEverest < 0.14) {
        initLandmarks();
        initKhumbuCrevasses();
        initGlacialLakes();
    } else {
        // Place Summit [0] at highest peak near center + 5 camps [1..5] descending the valley flank
        float summitX = 0.0f, summitZ = 0.0f;
        float bestH = sampleDemHeight(0.0f, 0.0f);
        for (int gy = -12; gy <= 12; ++gy) {
            for (int gx = -12; gx <= 12; ++gx) {
                float tx = static_cast<float>(gx) * 180.0f;
                float tz = static_cast<float>(gy) * 180.0f;
                float h = sampleDemHeight(tx, tz);
                if (h > bestH) { bestH = h; summitX = tx; summitZ = tz; }
            }
        }
        auto pushLm = [&](const std::string& nm, float wx, float wz, bool isCamp) {
            float h = sampleDemHeight(wx, wz);
            float lt = 0.0f, ln = 0.0f;
            worldToLatLon(wx, wz, lt, ln);
            landmarks_.push_back({nm, lt, ln, wx, h, wz, h, isCamp});
        };
        pushLm(sectorName.empty() ? "HIMALAYA SUMMIT" : sectorName, summitX, summitZ, false);
        pushLm("CAMP IV (HIGH COL)",  summitX + 550.0f,  summitZ + 820.0f,  true);
        pushLm("CAMP III (WALL)",     summitX + 1150.0f, summitZ + 1680.0f, true);
        pushLm("CAMP II (VALLEY)",    summitX + 1850.0f, summitZ + 2650.0f, true);
        pushLm("CAMP I (GLACIER)",    summitX + 2650.0f, summitZ + 3750.0f, true);
        pushLm("HIMALAYA BASE CAMP",  summitX + 3550.0f, summitZ + 4950.0f, true);
    }

    // Add ALL famous Himalaya/Karakoram peaks (Ama Dablam, Pumori, Lhotse, Makalu, Cho Oyu, Nuptse, etc.)
    // that lie inside this merged sector as visible HUD/Minimap Landmarks + Summit Beacons!
    {
        const float halfS = worldSize_ * 0.47f;
        for (const auto& pk : HimalayaAtlas::famousPeaks()) {
            glm::vec2 w = latLonToWorld(static_cast<float>(pk.lat), static_cast<float>(pk.lon));
            if (std::abs(w.x) >= halfS || std::abs(w.y) >= halfS) continue;
            bool duplicate = false;
            for (const auto& existing : landmarks_) {
                if (glm::length(w - glm::vec2(existing.x, existing.z)) < 900.0f) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate) {
                float h = sampleDemHeight(w.x, w.y);
                landmarks_.push_back({pk.name, static_cast<float>(pk.lat), static_cast<float>(pk.lon), w.x, h, w.y, pk.elevationM, false});
            }
        }
    }

    RFE_LOG("Terrain", "Floating Himalaya Sector '%s' ready (%dx%d | z%d | %.1fkm | Elev %.0fm..%.0fm)",
            mountainName(), width_, height_, bestZoom, worldSize_ * 0.001f, minElev_, maxElev_);

    if (!buildChunks(ctx) || !buildCdlodResources(ctx) ||
        !buildMinimapTexture(ctx) || !buildHeightmapTexture(ctx)) {
        destroy(ctx);
        return false;
    }
    return true;
}

void Terrain::initMountainFeatures(MountainId id) {
    struct RawLm { const char* name; float wx, wz; float realElev; bool isCamp; };
    std::vector<RawLm> raw;
    float s = worldSize_ * 0.0001f; // scale factor relative to ~10km

    switch (id) {
        case MountainId::K2:
            raw = {
                {"K2 SUMMIT",            0.0f,         0.0f,        8611.0f, false},
                {"CAMP IV (SHOULDER)",   420.0f,       740.0f,      7680.0f, true},
                {"CAMP III (PYRAMID)",   880.0f,       1520.0f,     7280.0f, true},
                {"CAMP II (CHIMNEY)",    1380.0f,      2350.0f,     6700.0f, true},
                {"CAMP I (ABRUZZI)",     1950.0f,      3220.0f,     6065.0f, true},
                {"K2 BASE CAMP",         2650.0f,      4250.0f,     5150.0f, true},
                {"BROAD PEAK VIEW",     -2800.0f,      2100.0f,     8051.0f, false}
            };
            break;
        case MountainId::Matterhorn:
            raw = {
                {"MATTERHORN SUMMIT",    0.0f,         0.0f,        4478.0f, false},
                {"SOLVAY HUT",           360.0f,       520.0f,      4003.0f, true},
                {"UPPER HORNLI RIDGE",   760.0f,       1040.0f,     3720.0f, true},
                {"HORNLI HUT (CAMP II)", 1220.0f,      1640.0f,     3260.0f, true},
                {"SCHWARZSEE (CAMP I)",  1820.0f,      2420.0f,     2583.0f, true},
                {"ZERMATT BASE CAMP",    2450.0f,      3280.0f,     1980.0f, true},
                {"DENT BLANCHE RIDGE",  -2100.0f,      1400.0f,     4357.0f, false}
            };
            break;
        case MountainId::MontBlanc:
            raw = {
                {"MONT BLANC SUMMIT",    0.0f,         0.0f,        4808.0f, false},
                {"VALLOT SHELTER",       440.0f,       620.0f,      4362.0f, true},
                {"GOUTER HUT",           1020.0f,      1450.0f,     3835.0f, true},
                {"TETE ROUSSE CAMP",     1680.0f,      2320.0f,     3167.0f, true},
                {"NID D'AIGLE",          2280.0f,      3150.0f,     2372.0f, true},
                {"CHAMONIX BASE CAMP",   2950.0f,      4050.0f,     1620.0f, true},
                {"AIGUILLE DU MIDI",    -1950.0f,      1550.0f,     3842.0f, false}
            };
            break;
        case MountainId::Zugspitze:
        default:
            raw = {
                {"ZUGSPITZE SUMMIT",     0.0f,         0.0f,        2962.0f, false},
                {"MUNCHNER HAUS",        220.0f,       340.0f,      2959.0f, true},
                {"SONNALPIN GLACIER",    680.0f,       960.0f,      2576.0f, true},
                {"KNORRHUTTE",           1240.0f,      1720.0f,     2052.0f, true},
                {"REINTALANGER HUT",     1840.0f,      2520.0f,     1369.0f, true},
                {"EIBSEE BASE CAMP",     2380.0f,      3220.0f,     1020.0f, true},
                {"ALPSPITZ RIDGE",      -1750.0f,      1180.0f,     2628.0f, false}
            };
            break;
    }
    (void)s;

    for (const auto& r : raw) {
        float lat = 0.0f, lon = 0.0f;
        worldToLatLon(r.wx, r.wz, lat, lon);
        float y = sampleHeight(r.wx, r.wz);
        landmarks_.push_back({r.name, lat, lon, r.wx, y, r.wz, r.realElev, r.isCamp});
    }

    // Add 10 glacier crevasses along the Base Camp -> Camp I glacier approach
    if (landmarks_.size() >= 6) {
        glm::vec2 pBase(landmarks_[5].x, landmarks_[5].z);
        glm::vec2 pC1(landmarks_[4].x, landmarks_[4].z);
        glm::vec2 axis = glm::normalize(pC1 - pBase);
        glm::vec2 perp(-axis.y, axis.x);
        for (int i = 0; i < 10; ++i) {
            float t = 0.18f + 0.65f * (static_cast<float>(i) / 9.0f);
            glm::vec2 c = glm::mix(pBase, pC1, t) + perp * ((i & 1) ? 18.0f : -16.0f);
            Crevasse cr{};
            cr.centerXZ = c;
            cr.dirXZ = perp;
            cr.halfLen = 14.0f + static_cast<float>(i % 3) * 4.0f;
            cr.halfWidth = 1.6f + static_cast<float>(i % 2) * 0.5f;
            cr.depth = 14.0f;
            cr.hasLadder = (i % 2 == 0);
            cr.hasSnowBridge = !cr.hasLadder;
            cr.brittleBridge = (i % 4 == 3);
            cr.bridgeOffset = ((i & 1) ? 1.5f : -1.5f);
            crevasses_.push_back(cr);
        }

        // Add a scenic frozen alpine glacial lake near Base Camp
        glm::vec2 lkCenter = pBase + glm::vec2(-165.0f, 125.0f);
        float lkElev = sampleDemHeight(lkCenter.x, lkCenter.y) - 0.5f;
        lakes_.push_back({lkCenter, 78.0f, 52.0f, lkElev, 0.42f});
    }
}

float Terrain::microDetail(float x, float z, float demH) const {
    float n1 = valueNoise(x * 0.035f, z * 0.035f) - 0.5f;
    float ridge = 1.0f - std::abs(valueNoise(x * 0.016f + 7.3f, z * 0.016f - 3.1f) * 2.0f - 1.0f);
    float n2 = valueNoise(x * 0.14f + 13.7f, z * 0.14f - 5.1f) - 0.5f;
    float fineRock = valueNoise(x * 0.48f - 4.2f, z * 0.48f + 9.6f) - 0.5f;
    float amp = (demH > 6800.0f) ? 6.5f : 3.0f;
    return n1 * amp + (ridge * ridge - 0.4f) * (demH > 6200.0f ? 8.0f : 3.5f) + n2 * 0.65f + fineRock * 0.24f;
}

inline float catmullRom(float p0, float p1, float p2, float p3, float t) {
    float t2 = t * t;
    float t3 = t2 * t;
    return 0.5f * ((2.0f * p1) +
                   (-p0 + p2) * t +
                   (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
                   (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
}

float Terrain::sampleDemHeight(float x, float z) const {
    if (!std::isfinite(x) || !std::isfinite(z) || width_ < 4 || height_ < 4 ||
        heights_.size() < static_cast<size_t>(width_) * static_cast<size_t>(height_)) {
        return 5364.0f;
    }
    float px = std::clamp(originPx_ + x / metersPerPixel_, 1.0f, static_cast<float>(width_ - 3));
    float py = std::clamp(originPy_ + z / metersPerPixel_, 1.0f, static_cast<float>(height_ - 3));
    int x1 = static_cast<int>(px);
    int y1 = static_cast<int>(py);
    float fx = px - x1;
    float fy = py - y1;

    float rows[4];
    for (int j = -1; j <= 2; ++j) {
        int ry = y1 + j;
        float h0 = heights_[static_cast<size_t>(ry) * width_ + (x1 - 1)];
        float h1 = heights_[static_cast<size_t>(ry) * width_ + (x1 + 0)];
        float h2 = heights_[static_cast<size_t>(ry) * width_ + (x1 + 1)];
        float h3 = heights_[static_cast<size_t>(ry) * width_ + (x1 + 2)];
        rows[j + 1] = catmullRom(h0, h1, h2, h3, fx);
    }
    return catmullRom(rows[0], rows[1], rows[2], rows[3], fy);
}

inline float smoothstepCpu(float e0, float e1, float x) {
    float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float Terrain::evalCrevasseCarve(float x, float z) const {
    float maxCarve = 0.0f;
    for (const auto& c : crevasses_) {
        float dx = x - c.centerXZ.x;
        float dz = z - c.centerXZ.y;
        float rLim = c.halfLen + c.halfWidth + 2.0f;
        if (std::abs(dx) > rLim || std::abs(dz) > rLim) continue;
        float along = dx * c.dirXZ.x + dz * c.dirXZ.y;
        float across = dx * (-c.dirXZ.y) + dz * c.dirXZ.x;
        float u = std::abs(along) / c.halfLen;
        float v = std::abs(across) / c.halfWidth;
        if (u >= 1.0f || v >= 1.0f) continue;
        float lenMask = smoothstepCpu(1.0f, 0.72f, u);
        float widMask = smoothstepCpu(1.0f, 0.26f, v);
        maxCarve = std::max(maxCarve, c.depth * lenMask * widMask * widMask);
    }
    return maxCarve;
}

float Terrain::evalGlacialLakeHeight(float x, float z, float baseH) const {
    float outH = baseH;
    for (const auto& lk : lakes_) {
        float dx = x - lk.centerXZ.x;
        float dz = z - lk.centerXZ.y;
        float maxR = std::max(lk.radiusX, lk.radiusZ) * 1.35f;
        if (std::abs(dx) > maxR || std::abs(dz) > maxR) continue;
        float c = std::cos(-lk.rotYaw), s = std::sin(-lk.rotYaw);
        float lx = (dx * c + dz * s) / lk.radiusX;
        float lz = (-dx * s + dz * c) / lk.radiusZ;
        float r = std::sqrt(lx * lx + lz * lz);
        if (r < 1.30f) {
            float blend = smoothstepCpu(1.28f, 0.92f, r);
            outH = outH + (lk.waterElev - outH) * blend;
        }
    }
    return outH;
}

bool Terrain::isOnGlacialLake(float x, float z) const {
    for (const auto& lk : lakes_) {
        float dx = x - lk.centerXZ.x;
        float dz = z - lk.centerXZ.y;
        float c = std::cos(-lk.rotYaw), s = std::sin(-lk.rotYaw);
        float lx = (dx * c + dz * s) / lk.radiusX;
        float lz = (-dx * s + dz * c) / lk.radiusZ;
        if (lx * lx + lz * lz < 0.96f) return true;
    }
    return false;
}

float Terrain::sampleHeight(float x, float z) const {
    if (!std::isfinite(x) || !std::isfinite(z)) return 5364.0f;
    float demH = sampleDemHeight(x, z);
    float baseH = demH + microDetail(x, z, demH) - evalCrevasseCarve(x, z);
    return evalGlacialLakeHeight(x, z, baseH);
}

float Terrain::sampleMeshHeight(float x, float z) const {
    return sampleHeight(x, z);
}

glm::vec3 Terrain::sampleNormal(float x, float z) const {
    const float eps = 4.0f;
    float hL = sampleHeight(x - eps, z);
    float hR = sampleHeight(x + eps, z);
    float hD = sampleHeight(x, z - eps);
    float hU = sampleHeight(x, z + eps);
    return glm::normalize(glm::vec3(hL - hR, 2.0f * eps, hD - hU));
}

float Terrain::sampleSlopeDeg(float x, float z) const {
    glm::vec3 n = sampleNormal(x, z);
    return std::acos(std::clamp(n.y, -1.0f, 1.0f)) * 180.0f / static_cast<float>(kPi);
}

void Terrain::worldToLatLon(float x, float z, float& outLat, float& outLon) const {
    if (!useWebMercatorTiles_) {
        double dLat = -static_cast<double>(z) / 111320.0;
        double cosLat = std::max(0.15, std::cos(refLat_ * kPi / 180.0));
        double dLon = static_cast<double>(x) / (111320.0 * cosLat);
        outLat = static_cast<float>(refLat_ + dLat);
        outLon = static_cast<float>(refLon_ + dLon);
        return;
    }
    double px = originPx_ + x / metersPerPixel_;
    double py = originPy_ + z / metersPerPixel_;
    double nTiles = static_cast<double>(1 << kTileZ);
    double tx = kTileXMin + px / 256.0;
    double ty = kTileYMin + py / 256.0;
    outLon = static_cast<float>(tx / nTiles * 360.0 - 180.0);
    double nRad = kPi - 2.0 * kPi * ty / nTiles;
    outLat = static_cast<float>(std::atan(std::sinh(nRad)) * 180.0 / kPi);
}

glm::vec2 Terrain::latLonToWorld(float lat, float lon) const {
    if (!useWebMercatorTiles_) {
        double cosLat = std::max(0.15, std::cos(refLat_ * kPi / 180.0));
        float wx = static_cast<float>((static_cast<double>(lon) - refLon_) * 111320.0 * cosLat);
        float wz = static_cast<float>(-(static_cast<double>(lat) - refLat_) * 111320.0);
        return glm::vec2(wx, wz);
    }
    double nTiles = static_cast<double>(1 << kTileZ);
    double tx = (lon + 180.0) / 360.0 * nTiles;
    double latRad = lat * kPi / 180.0;
    double ty = (1.0 - std::asinh(std::tan(latRad)) / kPi) * 0.5 * nTiles;
    float px = static_cast<float>((tx - kTileXMin) * 256.0);
    float py = static_cast<float>((ty - kTileYMin) * 256.0);
    return glm::vec2((px - originPx_) * metersPerPixel_, (py - originPy_) * metersPerPixel_);
}

glm::vec2 Terrain::worldToNormalizedUV(float x, float z) const {
    if (width_ <= 0 || height_ <= 0) return glm::vec2(0.0f);
    float px = originPx_ + x / metersPerPixel_;
    float py = originPy_ + z / metersPerPixel_;
    return glm::vec2(px / static_cast<float>(width_), py / static_cast<float>(height_));
}

bool Terrain::buildChunks(const VulkanContext& ctx) {
    constexpr int kChunks = 8;
    constexpr int kStep = 192; // Subdivided 1536x1536 mesh (~22.5m vertex spacing) for sharp 3D ridges

    struct Vertex {
        glm::vec3 pos;
        glm::vec3 normal;
    };

    std::vector<uint32_t> indices;
    indices.reserve(kStep * kStep * 6);
    for (int gz = 0; gz < kStep; ++gz) {
        for (int gx = 0; gx < kStep; ++gx) {
            uint32_t tl = gz * (kStep + 1) + gx;
            uint32_t tr = tl + 1;
            uint32_t bl = (gz + 1) * (kStep + 1) + gx;
            uint32_t br = bl + 1;
            indices.push_back(tl); indices.push_back(bl); indices.push_back(tr);
            indices.push_back(tr); indices.push_back(bl); indices.push_back(br);
        }
    }

    const float chunkWorldSize = worldSize_ / static_cast<float>(kChunks);
    const float stepMeters = chunkWorldSize / static_cast<float>(kStep);

    // Cache exact global mesh vertex heights for O(1) exact rendered-triangle collision queries
    meshGridDim_ = kChunks * kStep + 1;
    meshStartX_ = -originPx_ * metersPerPixel_;
    meshStartZ_ = -originPy_ * metersPerPixel_;
    meshStepMeters_ = stepMeters;
    meshGridHeights_.assign(static_cast<size_t>(meshGridDim_) * static_cast<size_t>(meshGridDim_), 0.0f);

    chunks_.reserve(kChunks * kChunks);
    for (int cz = 0; cz < kChunks; ++cz) {
        for (int cx = 0; cx < kChunks; ++cx) {
            TerrainChunk chunk;
            std::vector<Vertex> verts((kStep + 1) * (kStep + 1));
            glm::vec3 mn(1e9f), mx(-1e9f);

            float startX = (static_cast<float>(cx) * chunkWorldSize) - originPx_ * metersPerPixel_;
            float startZ = (static_cast<float>(cz) * chunkWorldSize) - originPy_ * metersPerPixel_;

            for (int gz = 0; gz <= kStep; ++gz) {
                float wz = startZ + static_cast<float>(gz) * stepMeters;
                int globalZ = cz * kStep + gz;
                for (int gx = 0; gx <= kStep; ++gx) {
                    float wx = startX + static_cast<float>(gx) * stepMeters;
                    int globalX = cx * kStep + gx;
                    float wy = sampleHeight(wx, wz);
                    glm::vec3 normal = sampleNormal(wx, wz);

                    meshGridHeights_[static_cast<size_t>(globalZ) * static_cast<size_t>(meshGridDim_) + static_cast<size_t>(globalX)] = wy;

                    Vertex v{glm::vec3(wx, wy, wz), normal};
                    verts[gz * (kStep + 1) + gx] = v;
                    mn = glm::min(mn, v.pos);
                    mx = glm::max(mx, v.pos);
                }
            }

            chunk.minBound = mn - glm::vec3(0.0f, 10.0f, 0.0f);
            chunk.maxBound = mx + glm::vec3(0.0f, 10.0f, 0.0f);
            chunk.indexCount = static_cast<uint32_t>(indices.size());

            if (!ctx.uploadDeviceBuffer(verts.data(), verts.size() * sizeof(Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, chunk.vbo) ||
                !ctx.uploadDeviceBuffer(indices.data(), indices.size() * sizeof(uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, chunk.ebo)) {
                ctx.destroyBuffer(chunk.vbo);
                ctx.destroyBuffer(chunk.ebo);
                return false;
            }
            chunks_.push_back(chunk);
        }
    }
    return true;
}

bool Terrain::buildMinimapTexture(const VulkanContext& ctx) {
    constexpr int M = 512;
    std::vector<unsigned char> rgba(M * M * 4);
    const float span = std::max(1.0f, maxElev_ - minElev_);
    for (int y = 0; y < M; ++y) {
        int sy = (y * height_) / M;
        for (int x = 0; x < M; ++x) {
            int sx = (x * width_) / M;
            float h = heights_[static_cast<size_t>(sy) * width_ + sx];
            float hR = heights_[static_cast<size_t>(sy) * width_ + std::min(sx + 1, width_ - 1)];
            float hD = heights_[static_cast<size_t>(std::min(sy + 1, height_ - 1)) * width_ + sx];
            float shade = std::clamp(0.65f + (h - hR) * 0.015f + (h - hD) * 0.015f, 0.25f, 1.25f);

            float t = std::clamp((h - minElev_) / span, 0.0f, 1.0f);
            glm::vec3 col;
            if (t < 0.35f) {
                col = glm::mix(glm::vec3(48, 56, 62), glm::vec3(96, 102, 110), t / 0.35f);
            } else if (t < 0.65f) {
                col = glm::mix(glm::vec3(96, 102, 110), glm::vec3(175, 195, 215), (t - 0.35f) / 0.30f);
            } else {
                col = glm::mix(glm::vec3(175, 195, 215), glm::vec3(245, 250, 255), (t - 0.65f) / 0.35f);
            }
            float rem = std::fmod(h, 250.0f);
            if (rem < 0.0f) rem += 250.0f;
            if (rem < 16.0f) col *= 0.72f;
            col = glm::clamp(col * shade, glm::vec3(0.0f), glm::vec3(255.0f));

            size_t idx = (static_cast<size_t>(y) * M + x) * 4;
            rgba[idx + 0] = static_cast<unsigned char>(col.r);
            rgba[idx + 1] = static_cast<unsigned char>(col.g);
            rgba[idx + 2] = static_cast<unsigned char>(col.b);
            rgba[idx + 3] = 230;
        }
    }
    return ctx.createTexture2D(M, M, rgba.data(), minimapTex_);
}

bool Terrain::buildHeightmapTexture(const VulkanContext& ctx) {
    std::vector<uint16_t> r16(static_cast<size_t>(width_) * height_);
    float span = std::max(1.0f, maxElev_ - minElev_);
    for (size_t i = 0; i < heights_.size(); ++i) {
        float t = std::clamp((heights_[i] - minElev_) / span, 0.0f, 1.0f);
        r16[i] = static_cast<uint16_t>(std::lround(t * 65535.0f));
    }
    return ctx.createTexture2D_R16(static_cast<uint32_t>(width_), static_cast<uint32_t>(height_), r16.data(), heightmapTex_);
}

void Terrain::initLandmarks() {
    struct RawLm { const char* name; float lat; float lon; float elev; bool camp; };
    const RawLm raw[] = {
        {"EVEREST SUMMIT",     27.9881f, 86.9250f, 8848.86f, true},
        {"SOUTH COL (CAMP IV)",27.9736f, 86.9297f, 7906.0f,  true},
        {"CAMP III (LHOTSE)",  27.9688f, 86.9150f, 7200.0f,  true},
        {"CAMP II (W. CWM)",   27.9808f, 86.9022f, 6400.0f,  true},
        {"CAMP I",             27.9875f, 86.8858f, 6065.0f,  true},
        {"EVEREST BASE CAMP",  28.0026f, 86.8528f, 5364.0f,  true},
        {"LHOTSE PEAK",        27.9617f, 86.9336f, 8516.0f,  false},
        {"NUPTSE PEAK",        27.9664f, 86.8897f, 7861.0f,  false},
        {"PUMORI PEAK",        28.0147f, 86.8281f, 7161.0f,  false},
        {"CHANGTSE PEAK",      28.0247f, 86.9144f, 7543.0f,  false}
    };

    for (const auto& r : raw) {
        glm::vec2 xz = latLonToWorld(r.lat, r.lon);
        float y = sampleHeight(xz.x, xz.y);
        landmarks_.push_back({r.name, r.lat, r.lon, xz.x, y, xz.y, r.elev, r.camp});
    }
}

void Terrain::initKhumbuCrevasses() {
    // Place 20 real 3D glacier crevasses along the Khumbu Icefall corridor (Base Camp -> Camp I)
    if (landmarks_.size() < 6) return;
    glm::vec2 campI(landmarks_[4].x, landmarks_[4].z);
    glm::vec2 baseC(landmarks_[5].x, landmarks_[5].z);
    glm::vec2 route = campI - baseC;
    float routeLen = glm::length(route);
    if (routeLen < 100.0f) return;
    glm::vec2 fwd = route / routeLen;
    glm::vec2 perp(-fwd.y, fwd.x);

    uint32_t rng = 0x4B48554Du;
    auto nextF = [&]() -> float {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        return static_cast<float>(rng & 0xFFFFu) / 65535.0f;
    };

    // 20 crevasses from t=0.14 (just above Base Camp) to t=0.88 (below Camp I)
    for (int i = 0; i < 20; ++i) {
        float t = 0.14f + (static_cast<float>(i) / 19.0f) * 0.74f;
        float latOff = (nextF() - 0.5f) * 75.0f;
        // First 2 crevasses sit right near the lower icefall entry so players can test ladders/bridges quickly!
        if (i == 0) { t = 0.085f; latOff = 4.0f; }
        if (i == 1) { t = 0.115f; latOff = -6.0f; }
        glm::vec2 pos = baseC + route * t + perp * latOff;
        float angJitter = (nextF() - 0.5f) * 0.48f;
        float ca = std::cos(angJitter), sa = std::sin(angJitter);
        glm::vec2 dir = glm::normalize(glm::vec2(perp.x * ca - perp.y * sa, perp.x * sa + perp.y * ca));

        Crevasse c{};
        c.centerXZ = pos;
        c.dirXZ = dir;
        c.halfLen = 13.0f + nextF() * 11.0f;
        // Alternate wide ladder-spanned chasms & narrower snow-bridged crevasses
        bool useLadder = (i % 2 == 0);
        c.halfWidth = useLadder ? (1.95f + nextF() * 0.45f) : (1.40f + nextF() * 0.35f);
        c.depth = useLadder ? (15.5f + nextF() * 5.0f) : (12.0f + nextF() * 4.5f);
        c.hasLadder = useLadder;
        c.hasSnowBridge = !useLadder;
        c.brittleBridge = (!useLadder && (i % 4 == 3 || i == 1));
        c.bridgeOffset = (nextF() - 0.5f) * 4.0f;
        crevasses_.push_back(c);
    }
    RFE_LOG("Terrain", "Generated %zu Khumbu Icefall 3D crevasses (ladders + solid/brittle snow bridges)", crevasses_.size());
}

void Terrain::initGlacialLakes() {
    // RFE 0.7.3: Frozen Glacial Lakes in real Himalayan valley basins (Gorak Shep / Khumbu Tarn / Imja)
    struct LakeSeed { const char* name; float lat; float lon; float rx; float rz; float yaw; };
    const LakeSeed seeds[] = {
        {"GORAK SHEP LAKE",     27.9806f, 86.8286f, 82.0f, 52.0f,  0.42f},
        {"KHUMBU GLACIAL TARN", 27.9968f, 86.8422f, 54.0f, 36.0f, -0.35f},
        {"IMJA MELTWATER LAKE", 27.9015f, 86.9255f, 96.0f, 58.0f,  0.18f}
    };
    for (const auto& s : seeds) {
        glm::vec2 xz = latLonToWorld(s.lat, s.lon);
        // Nudge toward lowest nearby valley floor point within 90m so lake sits naturally in terrain depression
        float bestX = xz.x, bestZ = xz.y;
        float bestH = sampleDemHeight(bestX, bestZ);
        for (int i = 0; i < 8; ++i) {
            float ang = static_cast<float>(i) * 0.785398f;
            float tx = xz.x + std::cos(ang) * 55.0f;
            float tz = xz.y + std::sin(ang) * 55.0f;
            float th = sampleDemHeight(tx, tz);
            if (th < bestH) { bestH = th; bestX = tx; bestZ = tz; }
        }
        GlacialLake lk{};
        lk.centerXZ = glm::vec2(bestX, bestZ);
        lk.radiusX = s.rx;
        lk.radiusZ = s.rz;
        lk.waterElev = bestH + 1.8f;
        lk.rotYaw = s.yaw;
        lakes_.push_back(lk);
        landmarks_.push_back({s.name, s.lat, s.lon, bestX, lk.waterElev, bestZ, lk.waterElev, false});
    }
    RFE_LOG("Terrain", "Initialized %zu frozen glacial lakes (Gorak Shep, Khumbu Tarn & Imja)", lakes_.size());
}

void Terrain::draw(VkCommandBuffer cmd, const glm::mat4& viewProj) const {
    VkDeviceSize offset = 0;
    for (const auto& c : chunks_) {
        if (c.vbo.handle == VK_NULL_HANDLE || c.ebo.handle == VK_NULL_HANDLE) continue;
        if (!aabbInFrustum(viewProj, c.minBound, c.maxBound)) continue;
        vkCmdBindVertexBuffers(cmd, 0, 1, &c.vbo.handle, &offset);
        vkCmdBindIndexBuffer(cmd, c.ebo.handle, 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, c.indexCount, 1, 0, 0, 0);
    }
}

bool Terrain::buildCdlodResources(const VulkanContext& ctx) {
    struct Vertex {
        glm::vec3 pos;
        glm::vec3 normal;
    };

    std::vector<Vertex> verts((kCdlodGridDim + 1) * (kCdlodGridDim + 1));
    for (int gz = 0; gz <= kCdlodGridDim; ++gz) {
        for (int gx = 0; gx <= kCdlodGridDim; ++gx) {
            float u = static_cast<float>(gx) / static_cast<float>(kCdlodGridDim);
            float v = static_cast<float>(gz) / static_cast<float>(kCdlodGridDim);
            verts[static_cast<size_t>(gz) * (kCdlodGridDim + 1) + static_cast<size_t>(gx)] = {
                glm::vec3(u, v, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f)
            };
        }
    }

    std::vector<uint32_t> indices;
    indices.reserve(static_cast<size_t>(kCdlodGridDim) * kCdlodGridDim * 6);
    for (int gz = 0; gz < kCdlodGridDim; ++gz) {
        for (int gx = 0; gx < kCdlodGridDim; ++gx) {
            uint32_t tl = static_cast<uint32_t>(gz * (kCdlodGridDim + 1) + gx);
            uint32_t tr = tl + 1;
            uint32_t bl = static_cast<uint32_t>((gz + 1) * (kCdlodGridDim + 1) + gx);
            uint32_t br = bl + 1;
            indices.push_back(tl); indices.push_back(bl); indices.push_back(tr);
            indices.push_back(tr); indices.push_back(bl); indices.push_back(br);
        }
    }
    cdlodIndexCount_ = static_cast<uint32_t>(indices.size());
    if (!ctx.uploadDeviceBuffer(verts.data(), verts.size() * sizeof(Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, cdlodVbo_) ||
        !ctx.uploadDeviceBuffer(indices.data(), indices.size() * sizeof(uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, cdlodEbo_)) {
        return false;
    }

    // Build bottom-up min/max Y quadtree for frustum culling (levels 0..kCdlodBoundsMaxLevel)
    int totalNodes = cdlodLevelOffset(kCdlodBoundsMaxLevel + 1);
    cdlodMinY_.assign(static_cast<size_t>(totalNodes), minElev_);
    cdlodMaxY_.assign(static_cast<size_t>(totalNodes), maxElev_);

    int leafDim = 1 << kCdlodBoundsMaxLevel;
    int leafOff = cdlodLevelOffset(kCdlodBoundsMaxLevel);
    float rootX = -originPx_ * metersPerPixel_;
    float rootZ = -originPy_ * metersPerPixel_;
    float cellSize = worldSize_ / static_cast<float>(leafDim);

    for (int iz = 0; iz < leafDim; ++iz) {
        for (int ix = 0; ix < leafDim; ++ix) {
            float mnY = 1e9f, mxY = -1e9f;
            float x0 = rootX + static_cast<float>(ix) * cellSize;
            float z0 = rootZ + static_cast<float>(iz) * cellSize;
            for (int sz = 0; sz <= 2; ++sz) {
                for (int sx = 0; sx <= 2; ++sx) {
                    float h = sampleDemHeight(x0 + static_cast<float>(sx) * (cellSize * 0.5f),
                                              z0 + static_cast<float>(sz) * (cellSize * 0.5f));
                    mnY = std::min(mnY, h);
                    mxY = std::max(mxY, h);
                }
            }
            size_t idx = static_cast<size_t>(leafOff) + static_cast<size_t>(iz) * static_cast<size_t>(leafDim) + static_cast<size_t>(ix);
            cdlodMinY_[idx] = mnY - 42.0f;
            cdlodMaxY_[idx] = mxY + 24.0f;
        }
    }
    for (int lvl = kCdlodBoundsMaxLevel - 1; lvl >= 0; --lvl) {
        int dim = 1 << lvl;
        int off = cdlodLevelOffset(lvl);
        int cDim = 1 << (lvl + 1);
        int cOff = cdlodLevelOffset(lvl + 1);
        for (int iz = 0; iz < dim; ++iz) {
            for (int ix = 0; ix < dim; ++ix) {
                float mnY = 1e9f, mxY = -1e9f;
                for (int cz = 0; cz < 2; ++cz) {
                    for (int cx = 0; cx < 2; ++cx) {
                        size_t cIdx = static_cast<size_t>(cOff) + static_cast<size_t>(iz * 2 + cz) * static_cast<size_t>(cDim) + static_cast<size_t>(ix * 2 + cx);
                        mnY = std::min(mnY, cdlodMinY_[cIdx]);
                        mxY = std::max(mxY, cdlodMaxY_[cIdx]);
                    }
                }
                size_t idx = static_cast<size_t>(off) + static_cast<size_t>(iz) * static_cast<size_t>(dim) + static_cast<size_t>(ix);
                cdlodMinY_[idx] = mnY;
                cdlodMaxY_[idx] = mxY;
            }
        }
    }
    RFE_LOG("Terrain", "CDLOD Quadtree ready (levels 0..%d, %dx%d grid, near=%.2fm/vertex)",
            kCdlodMaxLod, kCdlodGridDim, kCdlodGridDim, nearVertexSpacingM());
    return true;
}

void Terrain::selectCdlodNode(VkCommandBuffer cmd, VkPipelineLayout layout, const glm::mat4& viewProj,
                              const glm::vec3& camPos, int lod, int ix, int iz,
                              float nodeX, float nodeZ, float nodeSize) const {
    static constexpr float kLodRanges[12] = {
        120000.0f, 56320.0f, 28160.0f, 14080.0f, 7040.0f, 3520.0f,
        1760.0f,   880.0f,   440.0f,   220.0f,   110.0f,  55.0f
    };

    int bLvl = std::min(lod, kCdlodBoundsMaxLevel);
    int shift = lod - bLvl;
    int bIx = ix >> shift;
    int bIz = iz >> shift;
    size_t bIdx = static_cast<size_t>(cdlodLevelOffset(bLvl)) + static_cast<size_t>(bIz) * (size_t{1} << bLvl) + static_cast<size_t>(bIx);
    glm::vec3 mn(nodeX, cdlodMinY_[bIdx], nodeZ);
    glm::vec3 mx(nodeX + nodeSize, cdlodMaxY_[bIdx], nodeZ + nodeSize);

    if (!aabbInFrustum(viewProj, mn, mx)) return;

    if (lod < kCdlodMaxLod) {
        float nextRange = kLodRanges[lod + 1];
        if (distSqToAabb(camPos, mn, mx) < nextRange * nextRange) {
            float half = nodeSize * 0.5f;
            selectCdlodNode(cmd, layout, viewProj, camPos, lod + 1, ix * 2 + 0, iz * 2 + 0, nodeX,        nodeZ,        half);
            selectCdlodNode(cmd, layout, viewProj, camPos, lod + 1, ix * 2 + 1, iz * 2 + 0, nodeX + half, nodeZ,        half);
            selectCdlodNode(cmd, layout, viewProj, camPos, lod + 1, ix * 2 + 0, iz * 2 + 1, nodeX,        nodeZ + half, half);
            selectCdlodNode(cmd, layout, viewProj, camPos, lod + 1, ix * 2 + 1, iz * 2 + 1, nodeX + half, nodeZ + half, half);
            return;
        }
    }

    struct TerrainNodePC {
        glm::vec4 nodeOffsetScale; // xy = world XZ min, z = nodeSize, w = morphStart
        glm::vec4 nodeLodInfo;     // x = morphEnd, y = gridDim, z = lod, w = 0
    };
    float morphEnd = kLodRanges[lod];
    TerrainNodePC pc{
        glm::vec4(nodeX, nodeZ, nodeSize, morphEnd * 0.72f),
        glm::vec4(morphEnd, static_cast<float>(kCdlodGridDim), static_cast<float>(lod), 0.0f)
    };
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc), &pc);
    vkCmdDrawIndexed(cmd, cdlodIndexCount_, 1, 0, 0, 0);
    ++lastDrawnNodes_;
    lastDrawnTris_ += cdlodIndexCount_ / 3;
}

void Terrain::drawCDLOD(VkCommandBuffer cmd, VkPipelineLayout layout, const glm::mat4& viewProj, const glm::vec3& camPos) const {
    if (cdlodVbo_.handle == VK_NULL_HANDLE || cdlodEbo_.handle == VK_NULL_HANDLE) return;
    lastDrawnNodes_ = 0;
    lastDrawnTris_ = 0;
    VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &cdlodVbo_.handle, &offset);
    vkCmdBindIndexBuffer(cmd, cdlodEbo_.handle, 0, VK_INDEX_TYPE_UINT32);
    float rootX = -originPx_ * metersPerPixel_;
    float rootZ = -originPy_ * metersPerPixel_;
    selectCdlodNode(cmd, layout, viewProj, camPos, 0, 0, 0, rootX, rootZ, worldSize_);
}

} // namespace rfe

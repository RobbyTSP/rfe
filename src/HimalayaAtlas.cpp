#include "rfe/HimalayaAtlas.hpp"
#include "rfe/Logger.hpp"
#include <stb_image.h>
#include <algorithm>
#include <cmath>
#include <filesystem>

namespace rfe {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kMetersPerDegLat = 111132.92;
} // namespace

const std::vector<HimalayaPeak>& HimalayaAtlas::eightThousanders() {
    static const std::vector<HimalayaPeak> kPeaks = {
        {"EVR", "MT. EVEREST (8,849m)",   27.9881, 86.9250, 8848.86f},
        {"K2",  "K2 KARAKORAM (8,611m)",  35.8800, 76.5151, 8611.0f},
        {"KCH", "KANGCHENJUNGA (8,586m)", 27.7025, 88.1475, 8586.0f},
        {"LHO", "LHOTSE (8,516m)",        27.9617, 86.9333, 8516.0f},
        {"MAK", "MAKALU (8,485m)",        27.8897, 87.0889, 8485.0f},
        {"CHO", "CHO OYU (8,188m)",       28.0942, 86.6608, 8188.0f},
        {"DHA", "DHAULAGIRI (8,167m)",    28.6967, 83.4931, 8167.0f},
        {"MAN", "MANASLU (8,163m)",       28.5497, 84.5597, 8163.0f},
        {"NAN", "NANGA PARBAT (8,126m)",  35.2375, 74.5892, 8126.0f},
        {"ANN", "ANNAPURNA I (8,091m)",   28.5961, 83.8203, 8091.0f},
        {"G1",  "GASHERBRUM I (8,080m)",  35.7244, 76.6964, 8080.0f},
        {"BRP", "BROAD PEAK (8,051m)",    35.8108, 76.5653, 8051.0f},
        {"G2",  "GASHERBRUM II (8,035m)", 35.7575, 76.6533, 8035.0f},
        {"SHI", "SHISHAPANGMA (8,027m)",  28.3525, 85.7797, 8027.0f},
        {"NAM", "NAMCHA BARWA (7,782m)",  29.6281, 95.0564, 7782.0f},
    };
    return kPeaks;
}

const std::vector<HimalayaPeak>& HimalayaAtlas::famousPeaks() {
    static const std::vector<HimalayaPeak> kFamous = {
        // 14 Eight-Thousanders + Namcha Barwa
        {"EVR", "MT. EVEREST (8,849m)",     27.9881, 86.9250, 8848.86f},
        {"K2",  "K2 KARAKORAM (8,611m)",    35.8800, 76.5151, 8611.0f},
        {"KCH", "KANGCHENJUNGA (8,586m)",   27.7025, 88.1475, 8586.0f},
        {"LHO", "LHOTSE (8,516m)",          27.9617, 86.9333, 8516.0f},
        {"MAK", "MAKALU (8,485m)",          27.8897, 87.0889, 8485.0f},
        {"CHO", "CHO OYU (8,188m)",         28.0942, 86.6608, 8188.0f},
        {"DHA", "DHAULAGIRI (8,167m)",      28.6967, 83.4931, 8167.0f},
        {"MAN", "MANASLU (8,163m)",         28.5497, 84.5597, 8163.0f},
        {"NAN", "NANGA PARBAT (8,126m)",    35.2375, 74.5892, 8126.0f},
        {"ANN", "ANNAPURNA I (8,091m)",     28.5961, 83.8203, 8091.0f},
        {"G1",  "GASHERBRUM I (8,080m)",    35.7244, 76.6964, 8080.0f},
        {"BRP", "BROAD PEAK (8,051m)",      35.8108, 76.5653, 8051.0f},
        {"G2",  "GASHERBRUM II (8,035m)",   35.7575, 76.6533, 8035.0f},
        {"SHI", "SHISHAPANGMA (8,027m)",    28.3525, 85.7797, 8027.0f},
        {"NAM", "NAMCHA BARWA (7,782m)",    29.6281, 95.0564, 7782.0f},
        // Iconic Himalaya & Karakoram Technical Peaks
        {"AMA", "AMA DABLAM (6,812m)",      27.8617, 86.8611, 6812.0f},
        {"PUM", "PUMORI (7,161m)",          28.0147, 86.8281, 7161.0f},
        {"NUP", "NUPTSE (7,861m)",          27.9664, 86.8897, 7861.0f},
        {"ISL", "ISLAND PEAK (6,189m)",     27.9219, 86.9358, 6189.0f},
        {"BAR", "BARUNTSE (7,129m)",        27.8714, 86.9803, 7129.0f},
        {"MER", "MERA PEAK (6,476m)",       27.7094, 86.8683, 6476.0f},
        {"KAL", "KALA PATTHAR (5,644m)",    27.9958, 86.8284, 5644.0f},
        {"MAC", "MACHAPUCHARE (6,993m)",    28.4950, 83.9492, 6993.0f},
        {"TRG", "TRANGO TOWERS (6,286m)",   35.7667, 76.1833, 6286.0f},
        {"RAK", "RAKAPOSHI (7,788m)",       36.1425, 74.4914, 7788.0f},
    };
    return kFamous;
}

bool HimalayaAtlas::findPeakByCode(const std::string& code, HimalayaPeak& outPeak) {
    std::string up = code;
    for (char& c : up) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    for (const auto& p : famousPeaks()) {
        if (up == p.shortCode) {
            outPeak = p;
            return true;
        }
    }
    for (const auto& p : famousPeaks()) {
        std::string nm(p.name);
        if (nm.find(up) != std::string::npos) {
            outPeak = p;
            return true;
        }
    }
    return false;
}

uint64_t HimalayaAtlas::makeKey(int z, int x, int y) {
    return (static_cast<uint64_t>(z & 0x3F) << 56)
         | (static_cast<uint64_t>(x & 0xFFFFFFFu) << 28)
         | static_cast<uint64_t>(y & 0xFFFFFFFu);
}

void HimalayaAtlas::latLonToTileFrac(double latDeg, double lonDeg, int z,
                                     int& outX, int& outY, double& outFracX, double& outFracY) {
    const double n = static_cast<double>(1 << z);
    const double latRad = std::clamp(latDeg, -85.0511, 85.0511) * (kPi / 180.0);
    const double fx = (lonDeg + 180.0) / 360.0 * n;
    const double fy = (1.0 - std::asinh(std::tan(latRad)) / kPi) * 0.5 * n;
    outX = std::clamp(static_cast<int>(std::floor(fx)), 0, (1 << z) - 1);
    outY = std::clamp(static_cast<int>(std::floor(fy)), 0, (1 << z) - 1);
    outFracX = std::clamp(fx - static_cast<double>(outX), 0.0, 0.999999);
    outFracY = std::clamp(fy - static_cast<double>(outY), 0.0, 0.999999);
}

bool HimalayaAtlas::init(const std::string& tileRootDir) {
    std::lock_guard<std::mutex> lock(mutex_);
    rootDir_ = tileRootDir;
    cache_.clear();
    missingTiles_.clear();
    available_ = false;

    std::error_code ec;
    if (!std::filesystem::exists(rootDir_, ec)) {
        RFE_LOG("HimalayaAtlas", "Tile directory '%s' not found (using single-tile fallback)", rootDir_.c_str());
        return false;
    }

    int zoomCount = 0;
    for (int z : {9, 10, 11, 12, 13, 14}) {
        if (std::filesystem::exists(rootDir_ + "/z" + std::to_string(z), ec)) {
            ++zoomCount;
        }
    }
    available_ = (zoomCount > 0);
    if (available_) {
        RFE_LOG("HimalayaAtlas", "Initialized Floating Himalaya Terrarium Atlas at '%s' (%d zoom tiers ready)",
                rootDir_.c_str(), zoomCount);
    }
    return available_;
}

void HimalayaAtlas::clearCache() {
    std::lock_guard<std::mutex> lock(mutex_);
    cache_.clear();
    missingTiles_.clear();
}

HimalayaAtlasStats HimalayaAtlas::stats() const {
    std::lock_guard<std::mutex> lock(mutex_);
    HimalayaAtlasStats s{};
    s.available = available_;
    s.cachedTiles = static_cast<uint32_t>(cache_.size());
    s.bestZoomUsed = lastBestZoom_;
    s.tilesSampledLastStitch = lastTilesSampled_;
    return s;
}

void HimalayaAtlas::evictIfNeededLocked() {
    while (cache_.size() > kMaxCachedTiles) {
        auto oldest = cache_.begin();
        for (auto it = cache_.begin(); it != cache_.end(); ++it) {
            if (it->second.lastUseTick < oldest->second.lastUseTick) {
                oldest = it;
            }
        }
        cache_.erase(oldest);
    }
}

const HimalayaAtlas::DecodedTile* HimalayaAtlas::loadTileLocked(int z, int x, int y) {
    const uint64_t key = makeKey(z, x, y);
    auto it = cache_.find(key);
    if (it != cache_.end()) {
        it->second.lastUseTick = ++accessTick_;
        return &it->second;
    }
    if (missingTiles_.find(key) != missingTiles_.end()) {
        return nullptr;
    }

    std::string path = rootDir_ + "/z" + std::to_string(z) + "/" + std::to_string(x) + "/" + std::to_string(y) + ".png";
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        missingTiles_.emplace(key, true);
        return nullptr;
    }

    int w = 0, h = 0, ch = 0;
    unsigned char* rgb = stbi_load(path.c_str(), &w, &h, &ch, 3);
    if (!rgb || w <= 0 || h <= 0) {
        if (rgb) stbi_image_free(rgb);
        missingTiles_.emplace(key, true);
        return nullptr;
    }

    DecodedTile dt{};
    dt.width = w;
    dt.height = h;
    dt.elev.resize(static_cast<size_t>(w) * h);
    dt.lastUseTick = ++accessTick_;
    const size_t n = static_cast<size_t>(w) * h;
    for (size_t i = 0; i < n; ++i) {
        const float r = static_cast<float>(rgb[i * 3 + 0]);
        const float g = static_cast<float>(rgb[i * 3 + 1]);
        const float b = static_cast<float>(rgb[i * 3 + 2]);
        // Exact Mapzen Terrarium 24-bit elevation encoding (1/256m = 3.9 mm precision)
        dt.elev[i] = (r * 256.0f + g + b / 256.0f) - 32768.0f;
    }
    stbi_image_free(rgb);

    auto [insIt, ok] = cache_.emplace(key, std::move(dt));
    evictIfNeededLocked();
    return &insIt->second;
}

bool HimalayaAtlas::sampleElevationLatLon(double latDeg, double lonDeg, float& outElevM, int* outZoomUsed) {
    if (!available_) return false;
    std::lock_guard<std::mutex> lock(mutex_);

    static constexpr int kZoomOrder[5] = {13, 12, 11, 10, 9};
    for (int z : kZoomOrder) {
        int tx = 0, ty = 0;
        double fx = 0.0, fy = 0.0;
        latLonToTileFrac(latDeg, lonDeg, z, tx, ty, fx, fy);
        const DecodedTile* tile = loadTileLocked(z, tx, ty);
        if (!tile) continue;

        double px = fx * static_cast<double>(tile->width - 1);
        double py = fy * static_cast<double>(tile->height - 1);
        int x0 = std::clamp(static_cast<int>(std::floor(px)), 0, tile->width - 1);
        int y0 = std::clamp(static_cast<int>(std::floor(py)), 0, tile->height - 1);
        int x1 = std::min(x0 + 1, tile->width - 1);
        int y1 = std::min(y0 + 1, tile->height - 1);
        float txF = static_cast<float>(px - x0);
        float tyF = static_cast<float>(py - y0);

        float h00 = tile->elev[static_cast<size_t>(y0) * tile->width + x0];
        float h10 = tile->elev[static_cast<size_t>(y0) * tile->width + x1];
        float h01 = tile->elev[static_cast<size_t>(y1) * tile->width + x0];
        float h11 = tile->elev[static_cast<size_t>(y1) * tile->width + x1];
        float h0 = h00 + (h10 - h00) * txF;
        float h1 = h01 + (h11 - h01) * txF;
        outElevM = h0 + (h1 - h0) * tyF;
        if (outZoomUsed) *outZoomUsed = z;
        return true;
    }
    return false;
}

bool HimalayaAtlas::stitchSectorDem(double centerLat, double centerLon,
                                    float worldSizeM, int gridDim,
                                    std::vector<float>& outHeights,
                                    float& outMinElev, float& outMaxElev,
                                    int* outBestZoom) {
    if (!available_ || gridDim < 16 || worldSizeM <= 100.0f) return false;

    std::lock_guard<std::mutex> lock(mutex_);
    outHeights.assign(static_cast<size_t>(gridDim) * gridDim, 4000.0f);

    const double cosLat = std::max(0.15, std::cos(centerLat * (kPi / 180.0)));
    const double metersPerDegLon = 111320.0 * cosLat;
    const double halfSize = static_cast<double>(worldSizeM) * 0.5;
    const double stepM = static_cast<double>(worldSizeM) / static_cast<double>(gridDim - 1);

    float minE = 1e9f;
    float maxE = -1e9f;
    int bestZoom = 0;
    size_t tilesBefore = cache_.size();
    bool anyValid = false;

    auto sampleZoomAt = [&](int z, double lat, double lon, float& outH, double& outFx, double& outFy, int& outTx, int& outTy) -> bool {
        latLonToTileFrac(lat, lon, z, outTx, outTy, outFx, outFy);
        const DecodedTile* tile = loadTileLocked(z, outTx, outTy);
        if (!tile) return false;
        double px = outFx * static_cast<double>(tile->width - 1);
        double py = outFy * static_cast<double>(tile->height - 1);
        int x0 = std::clamp(static_cast<int>(std::floor(px)), 0, tile->width - 1);
        int y0 = std::clamp(static_cast<int>(std::floor(py)), 0, tile->height - 1);
        int x1 = std::min(x0 + 1, tile->width - 1);
        int y1 = std::min(y0 + 1, tile->height - 1);
        float txF = static_cast<float>(px - x0);
        float tyF = static_cast<float>(py - y0);

        float h00 = tile->elev[static_cast<size_t>(y0) * tile->width + x0];
        float h10 = tile->elev[static_cast<size_t>(y0) * tile->width + x1];
        float h01 = tile->elev[static_cast<size_t>(y1) * tile->width + x0];
        float h11 = tile->elev[static_cast<size_t>(y1) * tile->width + x1];
        float h0 = h00 + (h10 - h00) * txF;
        float h1 = h01 + (h11 - h01) * txF;
        outH = h0 + (h1 - h0) * tyF;
        return true;
    };

    for (int gy = 0; gy < gridDim; ++gy) {
        // gy = 0 is north (+lat), gy = gridDim-1 is south (-lat) — matches Web Mercator Terrarium convention!
        const double worldZ = -halfSize + static_cast<double>(gy) * stepM;
        const double lat = centerLat - (worldZ / kMetersPerDegLat);

        for (int gx = 0; gx < gridDim; ++gx) {
            const double worldX = -halfSize + static_cast<double>(gx) * stepM;
            const double lon = centerLon + (worldX / metersPerDegLon);

            float hVal = 4000.0f;
            float baseH = 4000.0f;
            bool haveBase = false;
            for (int bz : {10, 9}) {
                double fx = 0.0, fy = 0.0;
                int tx = 0, ty = 0;
                if (sampleZoomAt(bz, lat, lon, baseH, fx, fy, tx, ty)) {
                    haveBase = true;
                    if (bz > bestZoom) bestZoom = bz;
                    anyValid = true;
                    break;
                }
            }
            if (haveBase) hVal = baseH;

            // Melt higher-detail zoom tiles (z13 -> z12) seamlessly into the base Himalaya layer across open tile edges
            for (int hz : {13, 12}) {
                double fx = 0.0, fy = 0.0;
                int tx = 0, ty = 0;
                float hiH = 0.0f;
                if (!sampleZoomAt(hz, lat, lon, hiH, fx, fy, tx, ty)) continue;

                float edgeW = 1.0f;
                constexpr double kFeather = 0.10;
                if (fx < kFeather && !loadTileLocked(hz, tx - 1, ty)) {
                    float t = static_cast<float>(fx / kFeather);
                    edgeW = std::min(edgeW, t * t * (3.0f - 2.0f * t));
                }
                if (fx > 1.0 - kFeather && !loadTileLocked(hz, tx + 1, ty)) {
                    float t = static_cast<float>((1.0 - fx) / kFeather);
                    edgeW = std::min(edgeW, t * t * (3.0f - 2.0f * t));
                }
                if (fy < kFeather && !loadTileLocked(hz, tx, ty - 1)) {
                    float t = static_cast<float>(fy / kFeather);
                    edgeW = std::min(edgeW, t * t * (3.0f - 2.0f * t));
                }
                if (fy > 1.0 - kFeather && !loadTileLocked(hz, tx, ty + 1)) {
                    float t = static_cast<float>((1.0 - fy) / kFeather);
                    edgeW = std::min(edgeW, t * t * (3.0f - 2.0f * t));
                }

                hVal = haveBase ? (baseH + (hiH - baseH) * edgeW) : hiH;
                if (hz > bestZoom) bestZoom = hz;
                anyValid = true;
                break;
            }
            outHeights[static_cast<size_t>(gy) * gridDim + gx] = hVal;
            if (hVal < minE) minE = hVal;
            if (hVal > maxE) maxE = hVal;
        }
    }

    if (!anyValid || maxE <= minE + 1.0f) return false;
    outMinElev = minE;
    outMaxElev = maxE;
    if (outBestZoom) *outBestZoom = bestZoom;
    lastBestZoom_ = static_cast<uint32_t>(bestZoom);
    lastTilesSampled_ = static_cast<uint32_t>(cache_.size() >= tilesBefore ? (cache_.size() - tilesBefore) : 0);

    RFE_LOG("HimalayaAtlas", "Stitched %dx%d sector @ (%.4fN, %.4fE) %.1fkm | Elev %.0fm..%.0fm | BestZoom=z%d | Cache=%zu tiles",
            gridDim, gridDim, centerLat, centerLon, worldSizeM * 0.001f, minE, maxE, bestZoom, cache_.size());
    return true;
}

} // namespace rfe

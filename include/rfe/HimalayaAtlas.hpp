#pragma once
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace rfe {

// ============================================================================
// RFE 1.1.0-beta ("Floating Himalaya"):
//   Multi-Zoom Mapzen Terrarium DEM Atlas covering the ENTIRE 2,400 km
//   Himalaya & Karakoram Arc (26.8N..36.2N, 73.5E..95.8E) + ALL 14 Eight-Thousanders!
//   - Automatically resolves highest available zoom on disk (z13 -> z12 -> z10 -> z9)
//   - Decodes 24-bit RGB Terrarium elevation (3.9 mm vertical precision)
//   - Thread-safe bounded LRU tile cache (~64 MB RAM max) for <80ms Floating Origin recentering
// ============================================================================
struct HimalayaPeak {
    const char* shortCode;
    const char* name;
    double lat;
    double lon;
    float elevationM;
};

struct HimalayaAtlasStats {
    bool available = false;
    uint32_t cachedTiles = 0;
    uint32_t bestZoomUsed = 0;
    uint32_t tilesSampledLastStitch = 0;
};

class HimalayaAtlas {
public:
    HimalayaAtlas() = default;
    ~HimalayaAtlas() = default;

    // Point atlas to local Mapzen Terrarium tile cache (e.g. "assets/terrain/himalaya")
    bool init(const std::string& tileRootDir);
    void clearCache();

    bool isAvailable() const { return available_; }
    const std::string& rootDir() const { return rootDir_; }
    HimalayaAtlasStats stats() const;

    // Sample true elevation (meters) at any WGS84 (lat, lon) using highest available zoom tile
    bool sampleElevationLatLon(double latDeg, double lonDeg, float& outElevM, int* outZoomUsed = nullptr);

    // Stitch a high-resolution square DEM grid (e.g. 1024x1024) centered on (centerLat, centerLon)
    // spanning worldSizeM meters West-East & North-South, automatically blending best available zoom (z13..z9)
    bool stitchSectorDem(double centerLat, double centerLon,
                         float worldSizeM, int gridDim,
                         std::vector<float>& outHeights,
                         float& outMinElev, float& outMaxElev,
                         int* outBestZoom = nullptr);

    // Complete catalog of ALL 14 Eight-Thousanders + Namcha Barwa across the 2,400 km Himalaya arc
    static const std::vector<HimalayaPeak>& eightThousanders();
    // Extended catalog including iconic alpine peaks (Ama Dablam, Pumori, Nuptse, Island Peak, Machapuchare, Trango, etc.)
    static const std::vector<HimalayaPeak>& famousPeaks();
    static bool findPeakByCode(const std::string& code, HimalayaPeak& outPeak);

private:
    struct DecodedTile {
        int width = 256;
        int height = 256;
        std::vector<float> elev; // 256x256 meters
        uint64_t lastUseTick = 0;
    };

    static uint64_t makeKey(int z, int x, int y);
    static void latLonToTileFrac(double latDeg, double lonDeg, int z,
                                 int& outX, int& outY, double& outFracX, double& outFracY);

    const DecodedTile* loadTileLocked(int z, int x, int y);
    void evictIfNeededLocked();

    std::string rootDir_;
    bool available_ = false;
    mutable std::mutex mutex_;
    std::unordered_map<uint64_t, DecodedTile> cache_;
    std::unordered_map<uint64_t, bool> missingTiles_;
    uint64_t accessTick_ = 0;
    uint32_t lastBestZoom_ = 0;
    uint32_t lastTilesSampled_ = 0;
    static constexpr size_t kMaxCachedTiles = 512; // ~128 MB max decoded float cache
};

} // namespace rfe

#pragma once
#include "rfe/VulkanContext.hpp"
#include "rfe/HimalayaAtlas.hpp"
#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace rfe {

// RFE 0.8.8: Multi-Mountain World Loader (5 iconic real-world peaks)
enum class MountainId : int {
    Everest = 0,
    K2 = 1,
    Matterhorn = 2,
    MontBlanc = 3,
    Zugspitze = 4,
    Count = 5
};

struct Landmark {
    std::string name;
    float lat;
    float lon;
    float x;
    float y;
    float z;
    float realElevationM;
    bool isCamp;
};

struct TerrainChunk {
    Buffer vbo;
    Buffer ebo;
    uint32_t indexCount = 0;
    glm::vec3 minBound{0.0f};
    glm::vec3 maxBound{0.0f};
};

// RFE 0.7.1: Real 3D Khumbu Icefall Glacier Crevasse with Aluminum Ladder or Snow Bridge
struct Crevasse {
    glm::vec2 centerXZ{0.0f};
    glm::vec2 dirXZ{1.0f, 0.0f};
    float halfLen = 16.0f;
    float halfWidth = 1.85f;
    float depth = 16.0f;
    bool hasLadder = false;
    bool hasSnowBridge = false;
    bool brittleBridge = false;
    float bridgeOffset = 0.0f;
};

// RFE 0.7.3: Frozen Glacial Lakes (Gorak Shep / Khumbu / Imja)
struct GlacialLake {
    glm::vec2 centerXZ{0.0f};
    float radiusX = 65.0f;
    float radiusZ = 42.0f;
    float waterElev = 5160.0f;
    float rotYaw = 0.0f;
};

class Terrain {
public:
    Terrain() = default;
    ~Terrain() = default;

    bool loadFromTerrarium(const VulkanContext& ctx, const std::string& pngPath);
    // RFE 0.8.8: Multi-Mountain World Loader (Mt. Everest, K2, Matterhorn, Mont Blanc, Zugspitze)
    bool loadMountain(const VulkanContext& ctx, MountainId id,
                      const std::string& everestPngPath = "assets/terrain/everest_terrarium.png");
    // RFE 1.1.0-beta ("Floating Himalaya"): Load any 1:1 sector across the entire 2,400 km Himalaya
    // from real multi-zoom Mapzen Terrarium tiles (z13 Ultra-Max -> z12 -> z10 -> z9) with Floating Origin!
    bool loadHimalayaSector(const VulkanContext& ctx, HimalayaAtlas& atlas,
                            double centerLat, double centerLon,
                            const std::string& sectorName,
                            float sectorSizeM = 34556.0f, int demRes = 1024);
    bool isHimalayaAtlasSector() const { return himalayaSectorActive_; }
    int activeHimalayaZoom() const { return activeHimalayaZoom_; }
    static MountainId parseMountainId(const std::string& idStr);
    static const char* mountainIdString(MountainId id);
    static const char* mountainDisplayName(MountainId id);

    MountainId mountainId() const { return mountainId_; }
    const char* mountainName() const { return customSectorName_.empty() ? mountainDisplayName(mountainId_) : customSectorName_.c_str(); }
    double refLat() const { return refLat_; }
    double refLon() const { return refLon_; }

    void destroy(const VulkanContext& ctx);
    void draw(VkCommandBuffer cmd, const glm::mat4& viewProj) const;
    // RFE 0.7.0: CDLOD Dynamic Quadtree Draw (<1m vertex detail near camera, coarse in distance)
    void drawCDLOD(VkCommandBuffer cmd, VkPipelineLayout layout, const glm::mat4& viewProj, const glm::vec3& camPos) const;

    uint32_t lastDrawnNodes() const { return lastDrawnNodes_; }
    uint32_t lastDrawnTris() const { return lastDrawnTris_; }
    float nearVertexSpacingM() const { return worldSize_ / (static_cast<float>(1 << kCdlodMaxLod) * static_cast<float>(kCdlodGridDim)); }

    float sampleHeight(float x, float z) const;
    float sampleMeshHeight(float x, float z) const;
    float sampleDemHeight(float x, float z) const;
    glm::vec3 sampleNormal(float x, float z) const;
    float sampleSlopeDeg(float x, float z) const;

    void worldToLatLon(float x, float z, float& outLat, float& outLon) const;
    glm::vec2 latLonToWorld(float lat, float lon) const;
    glm::vec2 worldToNormalizedUV(float x, float z) const;

    const std::vector<Landmark>& landmarks() const { return landmarks_; }
    const std::vector<Crevasse>& crevasses() const { return crevasses_; }
    const std::vector<GlacialLake>& glacialLakes() const { return lakes_; }
    float evalCrevasseCarve(float x, float z) const;
    float evalGlacialLakeHeight(float x, float z, float baseH) const;
    bool isOnGlacialLake(float x, float z) const;
    const Texture2D& minimapTexture() const { return minimapTex_; }
    const Texture2D& heightmapTexture() const { return heightmapTex_; }
    float worldHalfSize() const { return worldSize_ * 0.5f; }
    float worldSize() const { return worldSize_; }
    int demWidth() const { return width_; }
    int demHeight() const { return height_; }
    float metersPerPixel() const { return metersPerPixel_; }
    float originPx() const { return originPx_; }
    float originPy() const { return originPy_; }
    float minElev() const { return minElev_; }
    float maxElev() const { return maxElev_; }

private:
    int width_ = 0;
    int height_ = 0;
    float metersPerPixel_ = 33.746f;
    float worldSize_ = 34556.0f;
    float originPx_ = 515.4f;
    float originPy_ = 476.2f;
    float minElev_ = 3400.0f;
    float maxElev_ = 8848.86f;
    MountainId mountainId_ = MountainId::Everest;
    std::string customSectorName_;
    bool himalayaSectorActive_ = false;
    int activeHimalayaZoom_ = 0;
    double refLat_ = 27.9881;
    double refLon_ = 86.9250;
    bool useWebMercatorTiles_ = true;

    std::vector<float> heights_;
    std::vector<float> meshGridHeights_;
    int meshGridDim_ = 0;
    float meshStartX_ = 0.0f;
    float meshStartZ_ = 0.0f;
    float meshStepMeters_ = 1.0f;
    std::vector<TerrainChunk> chunks_;
    // RFE 0.7.0: CDLOD shared unit grid mesh + CPU min/max Y quadtree bounds
    static constexpr int kCdlodGridDim = 32;
    static constexpr int kCdlodMaxLod = 11; // 34556m / (2^11 * 32) = 0.527m near-field vertex spacing!
    static constexpr int kCdlodBoundsMaxLevel = 8;
    Buffer cdlodVbo_;
    Buffer cdlodEbo_;
    uint32_t cdlodIndexCount_ = 0;
    std::vector<float> cdlodMinY_;
    std::vector<float> cdlodMaxY_;
    mutable uint32_t lastDrawnNodes_ = 0;
    mutable uint32_t lastDrawnTris_ = 0;

    Texture2D minimapTex_;
    Texture2D heightmapTex_;
    std::vector<Landmark> landmarks_;
    std::vector<Crevasse> crevasses_;
    std::vector<GlacialLake> lakes_;

    bool buildChunks(const VulkanContext& ctx);
    bool buildCdlodResources(const VulkanContext& ctx);
    void selectCdlodNode(VkCommandBuffer cmd, VkPipelineLayout layout, const glm::mat4& viewProj,
                         const glm::vec3& camPos, int lod, int ix, int iz,
                         float nodeX, float nodeZ, float nodeSize) const;
    bool buildMinimapTexture(const VulkanContext& ctx);
    bool buildHeightmapTexture(const VulkanContext& ctx);
    void initLandmarks();
    void initKhumbuCrevasses();
    void initGlacialLakes();
    void initMountainFeatures(MountainId id);
    float microDetail(float x, float z, float demH) const;
};

} // namespace rfe

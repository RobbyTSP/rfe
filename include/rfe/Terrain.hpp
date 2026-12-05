#pragma once
#include "rfe/VulkanContext.hpp"
#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace rfe {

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

class Terrain {
public:
    Terrain() = default;
    ~Terrain() = default;

    bool loadFromTerrarium(const VulkanContext& ctx, const std::string& pngPath);
    void destroy(const VulkanContext& ctx);
    void draw(VkCommandBuffer cmd, const glm::mat4& viewProj) const;

    float sampleHeight(float x, float z) const;
    float sampleMeshHeight(float x, float z) const;
    float sampleDemHeight(float x, float z) const;
    glm::vec3 sampleNormal(float x, float z) const;
    float sampleSlopeDeg(float x, float z) const;

    void worldToLatLon(float x, float z, float& outLat, float& outLon) const;
    glm::vec2 latLonToWorld(float lat, float lon) const;
    glm::vec2 worldToNormalizedUV(float x, float z) const;

    const std::vector<Landmark>& landmarks() const { return landmarks_; }
    const Texture2D& minimapTexture() const { return minimapTex_; }
    const Texture2D& heightmapTexture() const { return heightmapTex_; }
    float worldHalfSize() const { return worldSize_ * 0.5f; }
    float worldSize() const { return worldSize_; }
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

    std::vector<float> heights_;
    std::vector<float> meshGridHeights_;
    int meshGridDim_ = 0;
    float meshStartX_ = 0.0f;
    float meshStartZ_ = 0.0f;
    float meshStepMeters_ = 1.0f;
    std::vector<TerrainChunk> chunks_;
    Texture2D minimapTex_;
    Texture2D heightmapTex_;
    std::vector<Landmark> landmarks_;

    void buildChunks(const VulkanContext& ctx);
    void buildMinimapTexture(const VulkanContext& ctx);
    void buildHeightmapTexture(const VulkanContext& ctx);
    void initLandmarks();
    float microDetail(float x, float z, float demH) const;
};

} // namespace rfe

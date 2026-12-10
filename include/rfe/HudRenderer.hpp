#pragma once
#include "rfe/VulkanContext.hpp"
#include <glm/glm.hpp>
#include <string>
#include <array>

namespace rfe {

struct GlyphInfo {
    float u0, v0, u1, v1;
    float w, h;
    float advance;
};

class HudRenderer {
public:
    HudRenderer() = default;
    ~HudRenderer() = default;

    bool init(const VulkanContext& ctx, const Texture2D& minimapTex, const std::string& shaderDir);
    void updateMinimapTexture(const VulkanContext& ctx, const Texture2D& minimapTex);
    void destroy(const VulkanContext& ctx);

    void begin(uint32_t screenW, uint32_t screenH, float uiScale = 1.0f);
    void drawRect(VkCommandBuffer cmd, float x, float y, float w, float h, const glm::vec4& color);
    void drawMinimap(VkCommandBuffer cmd, float x, float y, float w, float h, float alpha);
    void drawText(VkCommandBuffer cmd, const std::string& text, float x, float y, float scale, const glm::vec4& color);

private:
    VkDescriptorSetLayout descLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout pipeLayout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;

    Buffer quadVbo_;
    Texture2D fontAtlas_;
    VkDescriptorSet fontDescSet_ = VK_NULL_HANDLE;
    VkDescriptorSet minimapDescSet_ = VK_NULL_HANDLE;

    std::array<GlyphInfo, 96> glyphs_{}; // ASCII 32..127
    float lineHeight_ = 18.0f;
    glm::mat4 ortho_{1.0f};
};

} // namespace rfe

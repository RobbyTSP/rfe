#include "rfe/HudRenderer.hpp"
#define STB_TRUETYPE_IMPLEMENTATION
#include <stb/stb_truetype.h>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <vector>
#include <iostream>
#include <cstring>

namespace rfe {
namespace {
struct HudPushConst {
    glm::mat4 proj;
    glm::vec4 rect;
    glm::vec4 color;
    int useTex;
};

const char* kFontCandidates[] = {
    "/usr/share/fonts/urw-fonts/NimbusMonoPS-Bold.ttf",
    "/usr/share/fonts/urw-fonts/NimbusSans-Bold.ttf",
    "/usr/share/fonts/urw-fonts/C059-Bold.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf",
    "/usr/share/fonts/TTF/DejaVuSansMono-Bold.ttf",
    "/usr/share/fonts/liberation/LiberationMono-Bold.ttf"
};
} // namespace

bool HudRenderer::init(const VulkanContext& ctx, const Texture2D& minimapTex, const std::string& shaderDir) {
    destroy(ctx);
    std::vector<uint8_t> ttfData;
    for (const char* path : kFontCandidates) {
        std::ifstream f(path, std::ios::binary | std::ios::ate);
        if (!f) continue;
        auto sz = f.tellg();
        if (sz <= 0) continue;
        ttfData.resize(static_cast<size_t>(sz));
        f.seekg(0);
        f.read(reinterpret_cast<char*>(ttfData.data()), sz);
        if (f.good()) break;
        ttfData.clear();
    }
    if (ttfData.empty()) {
        std::cerr << "[RFE HUD] No TrueType font found\n";
        return false;
    }

    stbtt_fontinfo font{};
    int fontOffset = stbtt_GetFontOffsetForIndex(ttfData.data(), 0);
    if (fontOffset < 0 || !stbtt_InitFont(&font, ttfData.data(), fontOffset)) {
        std::cerr << "[RFE HUD] stbtt_InitFont failed\n";
        return false;
    }

    // Bake ASCII 32..126 into a 512x512 RGBA atlas using stb_truetype (zero SDL2_ttf)
    constexpr int kAtlasW = 512;
    constexpr int kAtlasH = 512;
    constexpr float kPixelHeight = 20.0f;
    float scale = stbtt_ScaleForPixelHeight(&font, kPixelHeight);
    int ascent = 0, descent = 0, lineGap = 0;
    stbtt_GetFontVMetrics(&font, &ascent, &descent, &lineGap);
    int baseline = static_cast<int>(std::round(ascent * scale));
    int cellH = std::max(1, static_cast<int>(std::ceil((ascent - descent) * scale)));
    lineHeight_ = static_cast<float>(cellH);

    std::vector<uint8_t> atlas(kAtlasW * kAtlasH * 4, 0);
    int penX = 2, penY = 2;

    for (int ch = 32; ch < 127; ++ch) {
        int advWidth = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&font, ch, &advWidth, &lsb);
        int advPx = std::max(1, static_cast<int>(std::round(advWidth * scale)));

        int bw = 0, bh = 0, xoff = 0, yoff = 0;
        unsigned char* bmp = stbtt_GetCodepointBitmap(&font, scale, scale, ch, &bw, &bh, &xoff, &yoff);
        int cellW = std::max(advPx, std::max(1, std::max(0, xoff) + bw));

        if (penX + cellW + 2 >= kAtlasW) {
            penX = 2;
            penY += cellH + 2;
        }
        if (penY + cellH >= kAtlasH) {
            if (bmp) stbtt_FreeBitmap(bmp, nullptr);
            break;
        }

        if (bmp) {
            for (int y = 0; y < bh; ++y) {
                int dstY = penY + baseline + yoff + y;
                if (dstY < penY || dstY >= penY + cellH || dstY >= kAtlasH) continue;
                for (int x = 0; x < bw; ++x) {
                    int dstX = penX + std::max(0, xoff) + x;
                    if (dstX < penX || dstX >= kAtlasW) continue;
                    uint8_t a = bmp[y * bw + x];
                    size_t idx = (static_cast<size_t>(dstY) * kAtlasW + static_cast<size_t>(dstX)) * 4;
                    atlas[idx + 0] = 255;
                    atlas[idx + 1] = 255;
                    atlas[idx + 2] = 255;
                    atlas[idx + 3] = a;
                }
            }
            stbtt_FreeBitmap(bmp, nullptr);
        }

        GlyphInfo& g = glyphs_[ch - 32];
        g.u0 = static_cast<float>(penX) / kAtlasW;
        g.v0 = static_cast<float>(penY) / kAtlasH;
        g.u1 = static_cast<float>(penX + cellW) / kAtlasW;
        g.v1 = static_cast<float>(penY + cellH) / kAtlasH;
        g.w = static_cast<float>(cellW);
        g.h = static_cast<float>(cellH);
        g.advance = static_cast<float>(advPx);

        penX += cellW + 2;
    }

    if (!ctx.createTexture2D(kAtlasW, kAtlasH, atlas.data(), fontAtlas_)) {
        destroy(ctx);
        return false;
    }

    // Unit quad VBO (vertices 0..5) + 95 ASCII glyph quads (vertices 6..)
    std::vector<float> verts = {
        0.0f, 0.0f, 0.0f, 0.0f,
        1.0f, 0.0f, 1.0f, 0.0f,
        1.0f, 1.0f, 1.0f, 1.0f,
        0.0f, 0.0f, 0.0f, 0.0f,
        1.0f, 1.0f, 1.0f, 1.0f,
        0.0f, 1.0f, 0.0f, 1.0f
    };
    for (int i = 0; i < 96; ++i) {
        const GlyphInfo& g = glyphs_[i];
        float gVerts[] = {
            0.0f, 0.0f, g.u0, g.v0,
            1.0f, 0.0f, g.u1, g.v0,
            1.0f, 1.0f, g.u1, g.v1,
            0.0f, 0.0f, g.u0, g.v0,
            1.0f, 1.0f, g.u1, g.v1,
            0.0f, 1.0f, g.u0, g.v1
        };
        verts.insert(verts.end(), std::begin(gVerts), std::end(gVerts));
    }
    if (!ctx.uploadDeviceBuffer(verts.data(), verts.size() * sizeof(float), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, quadVbo_)) {
        destroy(ctx);
        return false;
    }

    // Descriptor set layout (1 combined image sampler)
    VkDescriptorSetLayoutBinding b{};
    b.binding = 0;
    b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    b.descriptorCount = 1;
    b.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo dslci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dslci.bindingCount = 1;
    dslci.pBindings = &b;
    if (vkCreateDescriptorSetLayout(ctx.device(), &dslci, nullptr, &descLayout_) != VK_SUCCESS) {
        destroy(ctx);
        return false;
    }

    auto allocSet = [&](const Texture2D& tex) -> VkDescriptorSet {
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = ctx.descriptorPool();
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &descLayout_;
        VkDescriptorSet set = VK_NULL_HANDLE;
        if (vkAllocateDescriptorSets(ctx.device(), &ai, &set) != VK_SUCCESS) {
            return VK_NULL_HANDLE;
        }

        VkDescriptorImageInfo ii{tex.sampler, tex.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = set;
        w.dstBinding = 0;
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w.pImageInfo = &ii;
        vkUpdateDescriptorSets(ctx.device(), 1, &w, 0, nullptr);
        return set;
    };

    fontDescSet_ = allocSet(fontAtlas_);
    minimapDescSet_ = allocSet(minimapTex);
    if (!fontDescSet_ || !minimapDescSet_) {
        destroy(ctx);
        return false;
    }

    // Pipeline layout
    VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(HudPushConst)};
    VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &descLayout_;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &pcr;
    if (vkCreatePipelineLayout(ctx.device(), &plci, nullptr, &pipeLayout_) != VK_SUCCESS) {
        destroy(ctx);
        return false;
    }

    VkShaderModule vs = ctx.loadShaderModule(shaderDir + "/hud_vert.spv");
    VkShaderModule fs = ctx.loadShaderModule(shaderDir + "/hud_frag.spv");
    if (!vs || !fs) {
        if (vs) vkDestroyShaderModule(ctx.device(), vs, nullptr);
        if (fs) vkDestroyShaderModule(ctx.device(), fs, nullptr);
        destroy(ctx);
        return false;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vs;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fs;
    stages[1].pName = "main";

    VkVertexInputBindingDescription vib{0, 4 * sizeof(float), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription via[2]{
        {0, 0, VK_FORMAT_R32G32_SFLOAT, 0},
        {1, 0, VK_FORMAT_R32G32_SFLOAT, 2 * sizeof(float)}
    };
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &vib;
    vi.vertexAttributeDescriptionCount = 2;
    vi.pVertexAttributeDescriptions = via;

    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = VK_FALSE;
    ds.depthWriteEnable = VK_FALSE;

    VkPipelineColorBlendAttachmentState cba{};
    cba.blendEnable = VK_TRUE;
    cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.colorBlendOp = VK_BLEND_OP_ADD;
    cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.alphaBlendOp = VK_BLEND_OP_ADD;
    cba.colorWriteMask = 0xF;

    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;

    VkDynamicState dynStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates = dynStates;

    VkGraphicsPipelineCreateInfo gpci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gpci.stageCount = 2;
    gpci.pStages = stages;
    gpci.pVertexInputState = &vi;
    gpci.pInputAssemblyState = &ia;
    gpci.pViewportState = &vp;
    gpci.pRasterizationState = &rs;
    gpci.pMultisampleState = &ms;
    gpci.pDepthStencilState = &ds;
    gpci.pColorBlendState = &cb;
    gpci.pDynamicState = &dyn;
    gpci.layout = pipeLayout_;
    gpci.renderPass = ctx.renderPass();

    VkResult res = vkCreateGraphicsPipelines(ctx.device(), VK_NULL_HANDLE, 1, &gpci, nullptr, &pipeline_);
    vkDestroyShaderModule(ctx.device(), vs, nullptr);
    vkDestroyShaderModule(ctx.device(), fs, nullptr);
    if (res != VK_SUCCESS) {
        destroy(ctx);
        return false;
    }
    return true;
}

void HudRenderer::updateMinimapTexture(const VulkanContext& ctx, const Texture2D& minimapTex) {
    if (!minimapDescSet_ || !minimapTex.view || !minimapTex.sampler) return;
    VkDescriptorImageInfo mInfo{minimapTex.sampler, minimapTex.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet wm{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    wm.dstSet = minimapDescSet_;
    wm.dstBinding = 0;
    wm.descriptorCount = 1;
    wm.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    wm.pImageInfo = &mInfo;
    vkUpdateDescriptorSets(ctx.device(), 1, &wm, 0, nullptr);
}

void HudRenderer::destroy(const VulkanContext& ctx) {
    if (pipeline_) { vkDestroyPipeline(ctx.device(), pipeline_, nullptr); pipeline_ = VK_NULL_HANDLE; }
    if (pipeLayout_) { vkDestroyPipelineLayout(ctx.device(), pipeLayout_, nullptr); pipeLayout_ = VK_NULL_HANDLE; }
    if (fontDescSet_) { vkFreeDescriptorSets(ctx.device(), ctx.descriptorPool(), 1, &fontDescSet_); fontDescSet_ = VK_NULL_HANDLE; }
    if (minimapDescSet_) { vkFreeDescriptorSets(ctx.device(), ctx.descriptorPool(), 1, &minimapDescSet_); minimapDescSet_ = VK_NULL_HANDLE; }
    if (descLayout_) { vkDestroyDescriptorSetLayout(ctx.device(), descLayout_, nullptr); descLayout_ = VK_NULL_HANDLE; }
    ctx.destroyBuffer(quadVbo_);
    ctx.destroyTexture2D(fontAtlas_);
}

void HudRenderer::begin(uint32_t screenW, uint32_t screenH, float uiScale) {
    if (screenW == 0 || screenH == 0) return;
    float s = std::clamp(uiScale, 0.5f, 3.0f);
    ortho_ = glm::ortho(0.0f, static_cast<float>(screenW) / s, static_cast<float>(screenH) / s, 0.0f);
}

void HudRenderer::drawRect(VkCommandBuffer cmd, float x, float y, float w, float h, const glm::vec4& color) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeLayout_, 0, 1, &fontDescSet_, 0, nullptr);
    VkDeviceSize off = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &quadVbo_.handle, &off);

    HudPushConst pc{ortho_, {x, y, w, h}, color, 0};
    vkCmdPushConstants(cmd, pipeLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
    vkCmdDraw(cmd, 6, 1, 0, 0);
}

void HudRenderer::drawMinimap(VkCommandBuffer cmd, float x, float y, float w, float h, float alpha) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeLayout_, 0, 1, &minimapDescSet_, 0, nullptr);
    VkDeviceSize off = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &quadVbo_.handle, &off);

    HudPushConst pc{ortho_, {x, y, w, h}, {1.0f, 1.0f, 1.0f, alpha}, 1};
    vkCmdPushConstants(cmd, pipeLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
    vkCmdDraw(cmd, 6, 1, 0, 0);
}

void HudRenderer::drawText(VkCommandBuffer cmd, const std::string& text, float x, float y, float scale, const glm::vec4& color) {
    if (text.empty()) return;
    // Note: hud.slang uses unit quad UVs [0..1] for rect/minimap, so for font atlas we
    // can't sub-rect UVs without UV offset in push constants — wait: let's check hud.slang!
    // In hud.slang: vUV = input.uv. Let's update hud.slang or draw glyph UVs?
    // Even simpler: in HudRenderer, we can store a 96-glyph VBO (each glyph has 6 vertices with exact u0,v0,u1,v1)
    // and bind vertex offset = (ch - 32) * 6! Zero shader changes needed!
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeLayout_, 0, 1, &fontDescSet_, 0, nullptr);
    VkDeviceSize off = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &quadVbo_.handle, &off);

    float cx = x;
    for (unsigned char uc : text) {
        if (uc < 32 || uc >= 127) { cx += 10.0f * scale; continue; }
        const GlyphInfo& g = glyphs_[uc - 32];
        if (g.w > 0.0f && g.h > 0.0f) {
            HudPushConst pc{ortho_, {cx, y, g.w * scale, g.h * scale}, color, 1};
            vkCmdPushConstants(cmd, pipeLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
            // Vertex 6..end holds glyph quads!
            vkCmdDraw(cmd, 6, 1, 6 + (uc - 32) * 6, 0);
        }
        cx += g.advance * scale;
    }
}

} // namespace rfe

// ============================================================================
// RFE SDK Example 1: hello_triangle
//   Demonstrates native X11 rfe::Window + Vulkan 1.3/1.4 rfe::VulkanContext
//   (Synchronization2 & optional --validate) + Slang shader pipeline + HUD.
// ============================================================================
#include <rfe/RFE.hpp>
#include <chrono>
#include <cstring>
#include <iostream>
#include <string>

struct TriPC {
    float angle;
    float aspect;
};

int main(int argc, char** argv) {
    bool validate = false;
    std::string shaderDir = "shaders";
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--validate") == 0) validate = true;
        else if (std::strcmp(argv[i], "--shader-dir") == 0 && i + 1 < argc) shaderDir = argv[++i];
    }

    rfe::Window window;
    if (!window.init("RFE SDK Example: hello_triangle (ESC to exit)", 1280, 720)) {
        std::cerr << "[hello_triangle] Failed to open native X11 window\n";
        return 1;
    }

    rfe::VulkanContext vk;
    if (!vk.init(window, validate)) {
        std::cerr << "[hello_triangle] Failed to initialize VulkanContext\n";
        return 1;
    }

    VkShaderModule vs = vk.loadShaderModule(shaderDir + "/triangle_vert.spv");
    VkShaderModule fs = vk.loadShaderModule(shaderDir + "/triangle_frag.spv");
    if (!vs || !fs) {
        std::cerr << "[hello_triangle] Failed to load triangle SPIR-V shaders from " << shaderDir << "\n";
        return 1;
    }

    VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(TriPC)};
    VkPipelineLayoutCreateInfo plci{};
    plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &pcr;
    VkPipelineLayout pipeLayout = VK_NULL_HANDLE;
    vkCreatePipelineLayout(vk.device(), &plci, nullptr, &pipeLayout);

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT; stages[0].module = vs; stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].module = fs; stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, nullptr, 0, 0, nullptr, 0, nullptr};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE};
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, nullptr, 0, 1, nullptr, 1, nullptr};
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_FALSE, VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_FALSE, 0, 0, 0, 1.0f};
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, nullptr, 0, VK_SAMPLE_COUNT_1_BIT, VK_FALSE, 0, nullptr, VK_FALSE, VK_FALSE};
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_FALSE, VK_COMPARE_OP_ALWAYS, VK_FALSE, VK_FALSE, {}, {}, 0.0f, 1.0f};
    VkPipelineColorBlendAttachmentState cba{VK_FALSE, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD, 0xF};
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_LOGIC_OP_COPY, 1, &cba, {0, 0, 0, 0}};
    VkDynamicState dynStates[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, nullptr, 0, 2, dynStates};

    VkGraphicsPipelineCreateInfo gpci{};
    gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    gpci.stageCount = 2; gpci.pStages = stages;
    gpci.pVertexInputState = &vi; gpci.pInputAssemblyState = &ia;
    gpci.pViewportState = &vp; gpci.pRasterizationState = &rs;
    gpci.pMultisampleState = &ms; gpci.pDepthStencilState = &ds;
    gpci.pColorBlendState = &cb; gpci.pDynamicState = &dyn;
    gpci.layout = pipeLayout; gpci.renderPass = vk.renderPass(); gpci.subpass = 0;

    VkPipeline pipeline = VK_NULL_HANDLE;
    vkCreateGraphicsPipelines(vk.device(), VK_NULL_HANDLE, 1, &gpci, nullptr, &pipeline);
    vkDestroyShaderModule(vk.device(), vs, nullptr);
    vkDestroyShaderModule(vk.device(), fs, nullptr);

    auto startTime = std::chrono::steady_clock::now();
    bool running = true;
    while (running) {
        rfe::WindowEvents ev{};
        window.pollEvents(ev, [&](rfe::Key k) {
            if (k == rfe::Key::Escape) running = false;
            if (k == rfe::Key::F11) window.toggleFullscreen();
        });
        if (ev.quit) running = false;
        if (ev.resized) vk.handleResize();

        uint32_t imgIdx = 0;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        if (!vk.beginFrame(imgIdx, cmd)) continue;

        vk.beginPresentPass(cmd, imgIdx);
        VkExtent2D ext = vk.swapchainExtent();
        float elapsed = std::chrono::duration<float>(std::chrono::steady_clock::now() - startTime).count();
        TriPC pc{elapsed * 0.9f, static_cast<float>(ext.width) / static_cast<float>(std::max(1u, ext.height))};

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vkCmdPushConstants(cmd, pipeLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(pc), &pc);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vk.endFrame(imgIdx);
    }

    vk.waitIdle();
    vkDestroyPipeline(vk.device(), pipeline, nullptr);
    vkDestroyPipelineLayout(vk.device(), pipeLayout, nullptr);
    vk.shutdown();
    window.shutdown();
    return 0;
}

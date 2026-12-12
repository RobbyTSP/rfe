// ============================================================================
// RFE SDK Example 2: hello_terrain
//   Loads a procedural 1024x1024 CDLOD mountain via rfe::Terrain::loadMountain()
//   (Matterhorn / K2 / Mont Blanc / Zugspitze — zero external assets needed!)
//   and renders it with an orbiting camera + rfe::VulkanContext + Slang shader.
// ============================================================================
#include <rfe/RFE.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <string>

struct TerrainExampleUBO {
    glm::mat4 viewProj;
    glm::vec4 camPos;
    glm::vec4 sunDir;
    glm::vec4 demParams;
    glm::vec4 demExtra;
};

int main(int argc, char** argv) {
    bool validate = false;
    std::string shaderDir = "shaders";
    rfe::MountainId mountain = rfe::MountainId::Matterhorn;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--validate") == 0) validate = true;
        else if (std::strcmp(argv[i], "--shader-dir") == 0 && i + 1 < argc) shaderDir = argv[++i];
        else if (std::strcmp(argv[i], "--mountain") == 0 && i + 1 < argc) mountain = rfe::Terrain::parseMountainId(argv[++i]);
    }

    rfe::Window window;
    if (!window.init("RFE SDK Example: hello_terrain (CDLOD Procedural Mountain | 1-4 Switch | ESC Exit)", 1280, 720)) {
        std::cerr << "[hello_terrain] Failed to open X11 window\n";
        return 1;
    }

    rfe::VulkanContext vk;
    if (!vk.init(window, validate)) return 1;

    rfe::Terrain terrain;
    if (!terrain.loadMountain(vk, mountain, "")) {
        std::cerr << "[hello_terrain] Terrain::loadMountain failed\n";
        return 1;
    }

    VkShaderModule vs = vk.loadShaderModule(shaderDir + "/simple_terrain_vert.spv");
    VkShaderModule fs = vk.loadShaderModule(shaderDir + "/simple_terrain_frag.spv");
    if (!vs || !fs) {
        std::cerr << "[hello_terrain] Failed to load simple_terrain SPIR-V from " << shaderDir << "\n";
        return 1;
    }

    VkDescriptorSetLayoutBinding bindings[2]{};
    bindings[0] = {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    bindings[1] = {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo dslci{};
    dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dslci.bindingCount = 2; dslci.pBindings = bindings;
    VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
    vkCreateDescriptorSetLayout(vk.device(), &dslci, nullptr, &dsl);

    VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::vec4) * 2};
    VkPipelineLayoutCreateInfo plci{};
    plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.setLayoutCount = 1; plci.pSetLayouts = &dsl;
    plci.pushConstantRangeCount = 1; plci.pPushConstantRanges = &pcr;
    VkPipelineLayout pipeLayout = VK_NULL_HANDLE;
    vkCreatePipelineLayout(vk.device(), &plci, nullptr, &pipeLayout);

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT; stages[0].module = vs; stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].module = fs; stages[1].pName = "main";

    VkVertexInputBindingDescription vib{0, sizeof(glm::vec3) * 2, VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription via{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0};
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, nullptr, 0, 1, &vib, 1, &via};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE};
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, nullptr, 0, 1, nullptr, 1, nullptr};
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_FALSE, VK_POLYGON_MODE_FILL, VK_CULL_MODE_BACK_BIT, VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_FALSE, 0, 0, 0, 1.0f};
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, nullptr, 0, VK_SAMPLE_COUNT_1_BIT, VK_FALSE, 0, nullptr, VK_FALSE, VK_FALSE};
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, nullptr, 0, VK_TRUE, VK_TRUE, VK_COMPARE_OP_LESS_OR_EQUAL, VK_FALSE, VK_FALSE, {}, {}, 0.0f, 1.0f};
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

    rfe::Buffer uboBuf{};
    vk.createBuffer(sizeof(TerrainExampleUBO), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, uboBuf);
    void* uboMapped = nullptr;
    vkMapMemory(vk.device(), uboBuf.memory, 0, sizeof(TerrainExampleUBO), 0, &uboMapped);

    VkDescriptorSetAllocateInfo dsai{};
    dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dsai.descriptorPool = vk.descriptorPool();
    dsai.descriptorSetCount = 1; dsai.pSetLayouts = &dsl;
    VkDescriptorSet descSet = VK_NULL_HANDLE;
    vkAllocateDescriptorSets(vk.device(), &dsai, &descSet);

    auto bindDem = [&]() {
        VkDescriptorBufferInfo bi{uboBuf.handle, 0, sizeof(TerrainExampleUBO)};
        VkDescriptorImageInfo ii{terrain.heightmapTexture().sampler, terrain.heightmapTexture().view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet ws[2]{};
        ws[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        ws[0].dstSet = descSet; ws[0].dstBinding = 0; ws[0].descriptorCount = 1;
        ws[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; ws[0].pBufferInfo = &bi;
        ws[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        ws[1].dstSet = descSet; ws[1].dstBinding = 1; ws[1].descriptorCount = 1;
        ws[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; ws[1].pImageInfo = &ii;
        vkUpdateDescriptorSets(vk.device(), 2, ws, 0, nullptr);
    };
    bindDem();

    auto startTime = std::chrono::steady_clock::now();
    bool running = true;
    while (running) {
        rfe::WindowEvents ev{};
        window.pollEvents(ev, [&](rfe::Key k) {
            if (k == rfe::Key::Escape) running = false;
            if (k == rfe::Key::F11) window.toggleFullscreen();
            auto switchTo = [&](rfe::MountainId id) {
                vk.waitIdle();
                if (terrain.loadMountain(vk, id, "")) bindDem();
            };
            if (k == rfe::Key::Num1) switchTo(rfe::MountainId::Matterhorn);
            if (k == rfe::Key::Num2) switchTo(rfe::MountainId::K2);
            if (k == rfe::Key::Num3) switchTo(rfe::MountainId::MontBlanc);
            if (k == rfe::Key::Num4) switchTo(rfe::MountainId::Zugspitze);
        });
        if (ev.quit) running = false;
        if (ev.resized) vk.handleResize();

        uint32_t imgIdx = 0;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        if (!vk.beginFrame(imgIdx, cmd)) continue;

        float t = std::chrono::duration<float>(std::chrono::steady_clock::now() - startTime).count();
        float radius = 3800.0f;
        glm::vec3 summit(0.0f, terrain.maxElev() * 0.85f, 0.0f);
        glm::vec3 camPos(std::cos(t * 0.14f) * radius, terrain.maxElev() + 450.0f, std::sin(t * 0.14f) * radius);
        VkExtent2D ext = vk.swapchainExtent();
        float aspect = static_cast<float>(ext.width) / static_cast<float>(std::max(1u, ext.height));
        glm::mat4 proj = glm::perspective(glm::radians(55.0f), aspect, 2.0f, 50000.0f);
        glm::mat4 view = glm::lookAt(camPos, summit, glm::vec3(0.0f, 1.0f, 0.0f));

        TerrainExampleUBO u{};
        u.viewProj = proj * view;
        u.camPos = glm::vec4(camPos, 1.0f);
        u.sunDir = glm::vec4(glm::normalize(glm::vec3(0.65f, 0.42f, -0.58f)), 0.0f);
        u.demParams = {terrain.originPx() / 1024.0f, terrain.originPy() / 1024.0f, terrain.worldSize(), terrain.minElev()};
        u.demExtra = {terrain.maxElev() - terrain.minElev(), 0.0f, 0.0f, 0.0f};
        std::memcpy(uboMapped, &u, sizeof(u));

        vk.beginPresentPass(cmd, imgIdx);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeLayout, 0, 1, &descSet, 0, nullptr);
        terrain.drawCDLOD(cmd, pipeLayout, u.viewProj, camPos);
        vk.endFrame(imgIdx);
    }

    vk.waitIdle();
    vkUnmapMemory(vk.device(), uboBuf.memory);
    vk.destroyBuffer(uboBuf);
    vkDestroyPipeline(vk.device(), pipeline, nullptr);
    vkDestroyPipelineLayout(vk.device(), pipeLayout, nullptr);
    vkDestroyDescriptorSetLayout(vk.device(), dsl, nullptr);
    terrain.destroy(vk);
    vk.shutdown();
    window.shutdown();
    return 0;
}

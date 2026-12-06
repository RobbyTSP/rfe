#pragma once
#include <vulkan/vulkan.h>
#include "rfe/Window.hpp"
#include <vector>
#include <string>
#include <cstdint>

namespace rfe {

struct Buffer {
    VkBuffer handle = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize size = 0;
};

struct Texture2D {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    uint32_t width = 0;
    uint32_t height = 0;
};

class VulkanContext {
public:
    static constexpr int kMaxFramesInFlight = 2;

    VulkanContext() = default;
    ~VulkanContext();

    VulkanContext(const VulkanContext&) = delete;
    VulkanContext& operator=(const VulkanContext&) = delete;

    bool init(Window& window);
    void shutdown();

    void handleResize();
    bool beginFrame(uint32_t& outImageIndex, VkCommandBuffer& outCmd);
    // RFE 0.6.5: Frame acquire without starting scene pass so Half-Res Temporal Clouds v2 can run before HDR scene
    bool beginFrameCommands(uint32_t& outImageIndex, VkCommandBuffer& outCmd);
    void beginCloudPass(VkCommandBuffer cmd, int pingPongIdx);
    void beginScenePass(VkCommandBuffer cmd);
    // RFE 0.6.0: Offscreen RGBA16F HDR -> Half-Res Bloom Ping-Pong -> Swapchain Present + HUD
    void beginBloomPass(VkCommandBuffer cmd, int pingPongIdx);
    void beginPresentPass(VkCommandBuffer cmd, uint32_t imageIndex);
    void endFrame(uint32_t imageIndex);
    void waitIdle() const;

    // Resource helpers
    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags props) const;
    bool createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props, Buffer& outBuf) const;
    void destroyBuffer(Buffer& buf) const;
    bool uploadDeviceBuffer(const void* data, VkDeviceSize size, VkBufferUsageFlags usage, Buffer& outBuf) const;

    bool createTexture2D(uint32_t w, uint32_t h, const void* rgbaData, Texture2D& outTex) const;
    bool createTexture2D_Mipmapped(uint32_t w, uint32_t h, const void* rgbaData, bool repeatWrap, Texture2D& outTex) const;
    bool createTexture2D_R16(uint32_t w, uint32_t h, const uint16_t* r16Data, Texture2D& outTex) const;
    void updateTexture2D(Texture2D& tex, uint32_t w, uint32_t h, const void* rgbaData) const;
    void destroyTexture2D(Texture2D& tex) const;

    VkShaderModule loadShaderModule(const std::string& spvPath) const;

    VkCommandBuffer beginSingleTimeCommands() const;
    void endSingleTimeCommands(VkCommandBuffer cmd) const;

    // Accessors
    VkDevice device() const { return device_; }
    VkPhysicalDevice physicalDevice() const { return physDevice_; }
    VkRenderPass renderPass() const { return renderPass_; }
    VkRenderPass hdrRenderPass() const { return hdrRenderPass_; }
    VkRenderPass bloomRenderPass() const { return bloomRenderPass_; }
    VkImageView hdrImageView() const { return hdrView_; }
    VkImageView bloomImageView(int idx) const { return bloomViews_[idx & 1]; }
    VkImageView cloudImageView(int idx) const { return cloudViews_[idx & 1]; }
    VkSampler hdrSampler() const { return hdrSampler_; }
    VkExtent2D swapchainExtent() const { return swapExtent_; }
    VkExtent2D bloomExtent() const { return bloomExtent_; }
    uint64_t swapchainGeneration() const { return swapchainGen_; }
    VkDescriptorPool descriptorPool() const { return descriptorPool_; }
    uint32_t currentFrame() const { return currentFrame_; }

private:
    Window* window_ = nullptr;
    VkInstance instance_ = VK_NULL_HANDLE;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkPhysicalDevice physDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;
    VkQueue presentQueue_ = VK_NULL_HANDLE;
    uint32_t graphicsFamily_ = 0;
    uint32_t presentFamily_ = 0;

    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    VkFormat swapFormat_ = VK_FORMAT_B8G8R8A8_SRGB;
    VkExtent2D swapExtent_{1440, 900};
    std::vector<VkImage> swapImages_;
    std::vector<VkImageView> swapViews_;
    std::vector<VkFramebuffer> framebuffers_;

    VkImage depthImage_ = VK_NULL_HANDLE;
    VkDeviceMemory depthMemory_ = VK_NULL_HANDLE;
    VkImageView depthView_ = VK_NULL_HANDLE;
    VkFormat depthFormat_ = VK_FORMAT_D32_SFLOAT;

    VkRenderPass renderPass_ = VK_NULL_HANDLE;
    VkRenderPass hdrRenderPass_ = VK_NULL_HANDLE;
    VkRenderPass bloomRenderPass_ = VK_NULL_HANDLE;
    VkCommandPool commandPool_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;

    // RFE 0.6.0: RGBA16F Offscreen HDR Scene + Dual Half-Res Bloom Ping-Pong Targets
    VkFormat hdrFormat_ = VK_FORMAT_R16G16B16A16_SFLOAT;
    VkImage hdrImage_ = VK_NULL_HANDLE;
    VkDeviceMemory hdrMemory_ = VK_NULL_HANDLE;
    VkImageView hdrView_ = VK_NULL_HANDLE;
    VkFramebuffer hdrFramebuffer_ = VK_NULL_HANDLE;
    VkSampler hdrSampler_ = VK_NULL_HANDLE;

    VkExtent2D bloomExtent_{720, 450};
    VkImage bloomImages_[2]{VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkDeviceMemory bloomMemories_[2]{VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkImageView bloomViews_[2]{VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkFramebuffer bloomFramebuffers_[2]{VK_NULL_HANDLE, VK_NULL_HANDLE};

    // RFE 0.6.5: Dual Half-Res RGBA16F Temporal Reprojection Cloud History Targets
    VkImage cloudImages_[2]{VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkDeviceMemory cloudMemories_[2]{VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkImageView cloudViews_[2]{VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkFramebuffer cloudFramebuffers_[2]{VK_NULL_HANDLE, VK_NULL_HANDLE};
    uint64_t swapchainGen_ = 1;

    std::vector<VkCommandBuffer> commandBuffers_;
    std::vector<VkSemaphore> imageAvailSems_;
    std::vector<VkSemaphore> renderDoneSems_;
    std::vector<VkFence> inFlightFences_;

    uint32_t currentFrame_ = 0;
    bool framebufferResized_ = false;

    bool createInstance();
    bool pickPhysicalDevice();
    bool createLogicalDevice();
    bool createSwapchain();
    bool createDepthResources();
    bool createHdrResources();
    bool createRenderPass();
    bool createFramebuffers();
    bool createCommandPoolAndBuffers();
    bool createSyncObjects();
    bool createDescriptorPool();
    void cleanupSwapchain();
    void recreateSwapchain();
};

} // namespace rfe

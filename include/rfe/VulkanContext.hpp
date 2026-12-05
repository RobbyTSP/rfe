#pragma once
#include <vulkan/vulkan.h>
#include <SDL2/SDL.h>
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

    bool init(SDL_Window* window);
    void shutdown();

    void handleResize();
    bool beginFrame(uint32_t& outImageIndex, VkCommandBuffer& outCmd);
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
    VkExtent2D swapchainExtent() const { return swapExtent_; }
    VkDescriptorPool descriptorPool() const { return descriptorPool_; }
    uint32_t currentFrame() const { return currentFrame_; }

private:
    SDL_Window* window_ = nullptr;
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
    VkCommandPool commandPool_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;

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
    bool createRenderPass();
    bool createFramebuffers();
    bool createCommandPoolAndBuffers();
    bool createSyncObjects();
    bool createDescriptorPool();
    void cleanupSwapchain();
    void recreateSwapchain();
};

} // namespace rfe

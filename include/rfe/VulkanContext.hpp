#pragma once
#include <vulkan/vulkan.h>
#include "rfe/Window.hpp"
#include "rfe/TextureCodec.hpp"
#include <atomic>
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
    VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
    VkDeviceSize vramBytes = 0;
};

// RFE 0.6.9: Hardware Vulkan GPU Timestamp Profiler passes
enum class GpuPass : uint32_t {
    CloudsV2 = 0,
    Terrain,
    Meshes,
    SkyAndSnow,
    Bloom,
    PostAndHud,
    Count
};

struct GpuTimings {
    float cloudsMs = 0.0f;
    float terrainMs = 0.0f;
    float meshesMs = 0.0f;
    float skySnowMs = 0.0f;
    float bloomMs = 0.0f;
    float postHudMs = 0.0f;
    float totalGpuMs = 0.0f;
    bool valid = false;
};

// RFE 0.9.7: Cross-GPU Vendor/Driver Detection & Real-Time VRAM Budget (NVIDIA, AMD RADV, Intel ANV)
enum class GpuVendor : uint8_t {
    Unknown = 0,
    Nvidia = 1,
    Amd = 2,
    Intel = 3,
    MesaSoftware = 4
};

struct GpuInfo {
    std::string deviceName;
    std::string driverName;
    std::string driverInfo;
    GpuVendor vendor = GpuVendor::Unknown;
    const char* vendorTag = "GPU";
    uint32_t vendorId = 0;
    uint32_t apiMajor = 1;
    uint32_t apiMinor = 0;
    bool isDiscrete = false;
    float maxAnisotropy = 1.0f;
    bool supportsMemoryBudget = false;
    bool supportsLinearBlit = true;
    bool supportsBC7 = false;
    bool supportsSync2 = false;
};

struct VramBudget {
    uint64_t totalDeviceLocalBytes = 0;
    uint64_t budgetBytes = 0;
    uint64_t usageBytes = 0;
    uint64_t trackedAllocBytes = 0;
    uint32_t recommendedTextureDim = 4096; // 4096 (high VRAM), 2048 (mid/iGPU), 1024 (tight budget)
    bool extMemoryBudget = false;
};

class VulkanContext {
public:
    static constexpr int kMaxFramesInFlight = 2;

    VulkanContext() = default;
    ~VulkanContext();

    VulkanContext(const VulkanContext&) = delete;
    VulkanContext& operator=(const VulkanContext&) = delete;

    bool init(Window& window, bool enableValidation = false);
    void shutdown();

    // RFE 0.9.5: Vulkan Validation Layer & Synchronization2 status/counters
    bool validationEnabled() const { return validationEnabled_; }
    bool sync2Enabled() const { return sync2Enabled_; }
    uint32_t validationErrorCount() const { return validationErrors_.load(std::memory_order_relaxed); }
    uint32_t validationWarningCount() const { return validationWarnings_.load(std::memory_order_relaxed); }

    // RFE 0.9.7: Cross-GPU Driver Info & Live VRAM Budget (VK_EXT_memory_budget + fallback tracking)
    const GpuInfo& gpuInfo() const { return gpuInfo_; }
    VramBudget queryVramBudget() const;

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

    // RFE 0.9.3: Lossless PNG Screenshot Capture from GPU Swapchain (native or 4K UHD 3840px export)
    bool captureSwapchainPng(uint32_t imageIndex, const std::string& pngPath, bool export4K = true) const;
    void requestScreenshot(const std::string& pngPath, bool export4K = true) {
        pendingScreenshotPath_ = pngPath;
        pendingScreenshot4K_ = export4K;
    }
    bool lastScreenshotOk() const { return lastScreenshotOk_; }
    const std::string& lastScreenshotPath() const { return lastScreenshotPath_; }

    // RFE 0.6.9: Per-pass hardware GPU timestamp markers (read back stall-free after frame fence)
    void markPassStart(VkCommandBuffer cmd, GpuPass pass);
    void markPassEnd(VkCommandBuffer cmd, GpuPass pass);
    const GpuTimings& gpuTimings() const { return gpuTimings_; }

    // Resource helpers
    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags props) const;
    bool createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props, Buffer& outBuf) const;
    void destroyBuffer(Buffer& buf) const;
    bool uploadDeviceBuffer(const void* data, VkDeviceSize size, VkBufferUsageFlags usage, Buffer& outBuf) const;

    bool createTexture2D(uint32_t w, uint32_t h, const void* rgbaData, Texture2D& outTex) const;
    bool createTexture2D_Mipmapped(uint32_t w, uint32_t h, const void* rgbaData, bool repeatWrap, Texture2D& outTex) const;
    // RFE 0.8.2: Hardware-compressed BC7/KTX2 mipmapped texture upload (4x lower VRAM vs RGBA8)
    bool createTexture2D_Compressed(uint32_t w, uint32_t h, VkFormat format,
                                    const std::vector<CompressedMip>& mips,
                                    bool repeatWrap, Texture2D& outTex) const;
    bool supportsBC7() const { return bc7Supported_; }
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
    bool bc7Supported_ = false;
    bool swapTransferSrc_ = false;
    bool validationEnabled_ = false;
    bool sync2Enabled_ = false;
    uint32_t deviceApiVersion_ = VK_API_VERSION_1_0;
    VkDebugUtilsMessengerEXT debugMessenger_ = VK_NULL_HANDLE;
    PFN_vkCmdPipelineBarrier2 pfnCmdPipelineBarrier2_ = nullptr;
    PFN_vkQueueSubmit2 pfnQueueSubmit2_ = nullptr;
    PFN_vkCmdWriteTimestamp2 pfnCmdWriteTimestamp2_ = nullptr;
    mutable std::atomic<uint32_t> validationErrors_{0};
    mutable std::atomic<uint32_t> validationWarnings_{0};
    mutable std::atomic<uint64_t> trackedVramBytes_{0};
    GpuInfo gpuInfo_{};
    std::string pendingScreenshotPath_;
    bool pendingScreenshot4K_ = true;
    bool lastScreenshotOk_ = false;
    std::string lastScreenshotPath_;

    // RFE 0.6.9: Hardware GPU Timestamp Query Pools (stall-free double-buffered readback)
    static constexpr uint32_t kTimestampQueriesPerFrame = 2 + 2 * static_cast<uint32_t>(GpuPass::Count); // Exact 14 queries: [0]=start,[1]=end,[2..13]=6 passes
    VkQueryPool timestampPools_[kMaxFramesInFlight]{VK_NULL_HANDLE, VK_NULL_HANDLE};
    bool timestampPoolRecorded_[kMaxFramesInFlight]{false, false};
    float timestampPeriodNs_ = 0.0f;
    bool timestampsSupported_ = false;
    GpuTimings gpuTimings_{};

    bool createInstance(bool requestValidation);
    bool pickPhysicalDevice();
    bool createLogicalDevice();
    void cmdImageBarrier(VkCommandBuffer cmd, VkImage image,
                         VkImageLayout oldLayout, VkImageLayout newLayout,
                         VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
                         VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess,
                         uint32_t baseMip = 0, uint32_t mipCount = 1) const;
    void cmdWriteTimestamp(VkCommandBuffer cmd, VkPipelineStageFlags2 stage,
                           VkQueryPool pool, uint32_t query) const;
    bool createSwapchain();
    bool createDepthResources();
    bool createHdrResources();
    bool createRenderPass();
    bool createFramebuffers();
    bool createCommandPoolAndBuffers();
    bool createTimestampQueries();
    bool createSyncObjects();
    bool createDescriptorPool();
    void readBackTimestamps(uint32_t frameIdx);
    void cleanupSwapchain();
    void recreateSwapchain();
};

} // namespace rfe

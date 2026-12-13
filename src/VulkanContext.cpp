#define VK_USE_PLATFORM_XLIB_KHR
#include "rfe/VulkanContext.hpp"
#include "rfe/Logger.hpp"
#include <X11/Xlib.h>
#include <vulkan/vulkan_xlib.h>
#include <fstream>
#include <iostream>
#include <algorithm>
#include <set>
#include <cstring>
#include <cmath>
#include <cstdlib>
#include <filesystem>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Warray-bounds"
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include <stb_image_resize2.h>
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace rfe {

namespace {
VKAPI_ATTR VkBool32 VKAPI_CALL rfeDebugMessengerCallback(
    VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT type,
    const VkDebugUtilsMessengerCallbackDataEXT* cbData,
    void* userData)
{
    (void)type;
    auto* counters = static_cast<std::pair<std::atomic<uint32_t>*, std::atomic<uint32_t>*>*>(userData);
    const char* msg = (cbData && cbData->pMessage) ? cbData->pMessage : "(null)";
    const char* idName = (cbData && cbData->pMessageIdName) ? cbData->pMessageIdName : "VULKAN";

    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        if (counters && counters->first) counters->first->fetch_add(1, std::memory_order_relaxed);
        RFE_LOG("VkValidation", "[ERROR] [%s] %s", idName, msg);
        std::cerr << "[VkValidation ERROR] [" << idName << "] " << msg << "\n";
    } else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        if (counters && counters->second) counters->second->fetch_add(1, std::memory_order_relaxed);
        RFE_LOG("VkValidation", "[WARNING] [%s] %s", idName, msg);
        std::cerr << "[VkValidation WARNING] [" << idName << "] " << msg << "\n";
    }
    return VK_FALSE;
}

// Persistent counter pair storage for debug messenger callback lifetime
std::pair<std::atomic<uint32_t>*, std::atomic<uint32_t>*> gValidationCounters{nullptr, nullptr};

VkPipelineStageFlags toLegacyStage(VkPipelineStageFlags2 s) {
    VkPipelineStageFlags out = 0;
    if (s & VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT)              out |= VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    if (s & VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT)           out |= VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    if (s & VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT)            out |= VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
    if (s & VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT)          out |= VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    if (s & VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT)  out |= VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    if (s & VK_PIPELINE_STAGE_2_TRANSFER_BIT)                 out |= VK_PIPELINE_STAGE_TRANSFER_BIT;
    if (s & VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT)             out |= VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    if (out == 0) out = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    return out;
}

VkAccessFlags toLegacyAccess(VkAccessFlags2 a) {
    VkAccessFlags out = 0;
    if (a & VK_ACCESS_2_SHADER_READ_BIT)                 out |= VK_ACCESS_SHADER_READ_BIT;
    if (a & VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT)      out |= VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    if (a & VK_ACCESS_2_TRANSFER_READ_BIT)               out |= VK_ACCESS_TRANSFER_READ_BIT;
    if (a & VK_ACCESS_2_TRANSFER_WRITE_BIT)              out |= VK_ACCESS_TRANSFER_WRITE_BIT;
    if (a & VK_ACCESS_2_MEMORY_READ_BIT)                 out |= VK_ACCESS_MEMORY_READ_BIT;
    return out;
}
} // namespace

VulkanContext::~VulkanContext() {
    shutdown();
}

bool VulkanContext::init(Window& window, bool enableValidation) {
    window_ = &window;
    const char* envVal = std::getenv("RFE_VULKAN_VALIDATION");
    bool reqValidation = enableValidation || (envVal && envVal[0] == '1');
    validationErrors_.store(0, std::memory_order_relaxed);
    validationWarnings_.store(0, std::memory_order_relaxed);
    gValidationCounters = {&validationErrors_, &validationWarnings_};

    if (!createInstance(reqValidation)) return false;

    VkXlibSurfaceCreateInfoKHR sci{};
    sci.sType = VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR;
    sci.dpy = window_->x11Display();
    sci.window = window_->x11Window();
    if (vkCreateXlibSurfaceKHR(instance_, &sci, nullptr, &surface_) != VK_SUCCESS) {
        std::cerr << "[RFE] vkCreateXlibSurfaceKHR failed\n";
        return false;
    }
    if (!pickPhysicalDevice()) return false;
    if (!createLogicalDevice()) return false;
    // RFE 0.6.9 FIX: Create command pool BEFORE createHdrResources() so beginSingleTimeCommands() never dereferences a null pool!
    if (!createCommandPoolAndBuffers()) return false;
    if (!createTimestampQueries()) return false;
    if (!createSwapchain()) return false;
    if (!createDepthResources()) return false;
    if (!createRenderPass()) return false;
    if (!createHdrResources()) return false;
    if (!createFramebuffers()) return false;
    if (!createSyncObjects()) return false;
    if (!createDescriptorPool()) return false;

    RFE_LOG("RFE", "Vulkan initialized (%ux%u, HDR RGBA16F + Bloom %ux%u, swapImages=%zu, GPU Timestamps=%s, Sync2=%s, Validation=%s)",
            swapExtent_.width, swapExtent_.height, bloomExtent_.width, bloomExtent_.height,
            swapImages_.size(), timestampsSupported_ ? "ON" : "OFF",
            sync2Enabled_ ? "ON" : "OFF", validationEnabled_ ? "ON" : "OFF");
    return true;
}

void VulkanContext::shutdown() {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
        cleanupSwapchain();

        if (descriptorPool_) { vkDestroyDescriptorPool(device_, descriptorPool_, nullptr); descriptorPool_ = VK_NULL_HANDLE; }
        for (int i = 0; i < kMaxFramesInFlight; ++i) {
            if (timestampPools_[i]) {
                vkDestroyQueryPool(device_, timestampPools_[i], nullptr);
                timestampPools_[i] = VK_NULL_HANDLE;
            }
            if (i < (int)imageAvailSems_.size() && imageAvailSems_[i]) vkDestroySemaphore(device_, imageAvailSems_[i], nullptr);
            if (i < (int)inFlightFences_.size() && inFlightFences_[i]) vkDestroyFence(device_, inFlightFences_[i], nullptr);
        }
        imageAvailSems_.clear();
        inFlightFences_.clear();
        if (commandPool_) { vkDestroyCommandPool(device_, commandPool_, nullptr); commandPool_ = VK_NULL_HANDLE; }
        if (hdrSampler_) { vkDestroySampler(device_, hdrSampler_, nullptr); hdrSampler_ = VK_NULL_HANDLE; }
        if (bloomRenderPass_) { vkDestroyRenderPass(device_, bloomRenderPass_, nullptr); bloomRenderPass_ = VK_NULL_HANDLE; }
        if (hdrRenderPass_) { vkDestroyRenderPass(device_, hdrRenderPass_, nullptr); hdrRenderPass_ = VK_NULL_HANDLE; }
        if (renderPass_) { vkDestroyRenderPass(device_, renderPass_, nullptr); renderPass_ = VK_NULL_HANDLE; }
        vkDestroyDevice(device_, nullptr);
        device_ = VK_NULL_HANDLE;
    }
    if (surface_ != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(instance_, surface_, nullptr);
        surface_ = VK_NULL_HANDLE;
    }
    if (debugMessenger_ != VK_NULL_HANDLE && instance_ != VK_NULL_HANDLE) {
        auto pfnDestroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance_, "vkDestroyDebugUtilsMessengerEXT"));
        if (pfnDestroy) {
            pfnDestroy(instance_, debugMessenger_, nullptr);
        }
        debugMessenger_ = VK_NULL_HANDLE;
    }
    if (instance_ != VK_NULL_HANDLE) {
        if (validationEnabled_) {
            RFE_LOG("VkValidation", "Final Summary: %u error(s), %u warning(s)",
                    validationErrors_.load(std::memory_order_relaxed),
                    validationWarnings_.load(std::memory_order_relaxed));
        }
        vkDestroyInstance(instance_, nullptr);
        instance_ = VK_NULL_HANDLE;
    }
    validationEnabled_ = false;
    sync2Enabled_ = false;
    pfnCmdPipelineBarrier2_ = nullptr;
    pfnQueueSubmit2_ = nullptr;
    pfnCmdWriteTimestamp2_ = nullptr;
}

void VulkanContext::waitIdle() const {
    if (device_ != VK_NULL_HANDLE) vkDeviceWaitIdle(device_);
}

void VulkanContext::handleResize() {
    framebufferResized_ = true;
}

bool VulkanContext::createInstance(bool requestValidation) {
    std::vector<const char*> exts = {
        VK_KHR_SURFACE_EXTENSION_NAME,
        VK_KHR_XLIB_SURFACE_EXTENSION_NAME
    };
    std::vector<const char*> layers;
    validationEnabled_ = false;

    if (requestValidation) {
        uint32_t layerCount = 0;
        vkEnumerateInstanceLayerProperties(&layerCount, nullptr);
        std::vector<VkLayerProperties> availLayers(layerCount);
        vkEnumerateInstanceLayerProperties(&layerCount, availLayers.data());
        bool hasKhronosVal = false;
        for (const auto& lp : availLayers) {
            if (std::strcmp(lp.layerName, "VK_LAYER_KHRONOS_validation") == 0) {
                hasKhronosVal = true;
                break;
            }
        }

        uint32_t extCount = 0;
        vkEnumerateInstanceExtensionProperties(nullptr, &extCount, nullptr);
        std::vector<VkExtensionProperties> availExts(extCount);
        vkEnumerateInstanceExtensionProperties(nullptr, &extCount, availExts.data());
        bool hasDebugUtils = false;
        for (const auto& ep : availExts) {
            if (std::strcmp(ep.extensionName, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0) {
                hasDebugUtils = true;
                break;
            }
        }

        if (hasKhronosVal && hasDebugUtils) {
            layers.push_back("VK_LAYER_KHRONOS_validation");
            exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
            validationEnabled_ = true;
        } else {
            RFE_LOG("VkValidation", "Requested validation unavailable (layer=%d, debugUtils=%d)",
                    hasKhronosVal ? 1 : 0, hasDebugUtils ? 1 : 0);
        }
    }

    uint32_t instVer = VK_API_VERSION_1_0;
    vkEnumerateInstanceVersion(&instVer);
    uint32_t targetApi = (instVer >= VK_API_VERSION_1_4) ? VK_API_VERSION_1_4 : instVer;

    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "Rocolly Foxy Engine - Everest 1:1";
    app.applicationVersion = VK_MAKE_API_VERSION(0, RFE_VERSION_MAJOR, RFE_VERSION_MINOR, RFE_VERSION_PATCH);
    app.pEngineName = "RFE";
    app.engineVersion = VK_MAKE_API_VERSION(0, RFE_VERSION_MAJOR, RFE_VERSION_MINOR, RFE_VERSION_PATCH);
    app.apiVersion = targetApi;

    RFE_LOG("Vulkan", "Instance API %u.%u.%u (Validation=%s)", VK_API_VERSION_MAJOR(targetApi),
            VK_API_VERSION_MINOR(targetApi), VK_API_VERSION_PATCH(targetApi),
            validationEnabled_ ? "VK_LAYER_KHRONOS_validation" : "OFF");

    VkValidationFeatureEnableEXT valEnables[] = {
        VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT
    };
    VkValidationFeaturesEXT valFeats{};
    valFeats.sType = VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT;
    valFeats.enabledValidationFeatureCount = 1;
    valFeats.pEnabledValidationFeatures = valEnables;

    VkDebugUtilsMessengerCreateInfoEXT dbgCI{};
    dbgCI.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    dbgCI.pNext = &valFeats;
    dbgCI.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT
                          | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    dbgCI.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT
                      | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT
                      | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    dbgCI.pfnUserCallback = rfeDebugMessengerCallback;
    dbgCI.pUserData = &gValidationCounters;

    VkInstanceCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app;
    ci.enabledExtensionCount = static_cast<uint32_t>(exts.size());
    ci.ppEnabledExtensionNames = exts.data();
    ci.enabledLayerCount = static_cast<uint32_t>(layers.size());
    ci.ppEnabledLayerNames = layers.empty() ? nullptr : layers.data();
    if (validationEnabled_) {
        ci.pNext = &dbgCI;
    }

    if (vkCreateInstance(&ci, nullptr, &instance_) != VK_SUCCESS) {
        std::cerr << "[RFE] vkCreateInstance failed\n";
        return false;
    }

    if (validationEnabled_) {
        auto pfnCreate = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance_, "vkCreateDebugUtilsMessengerEXT"));
        if (pfnCreate) {
            dbgCI.pNext = nullptr;
            pfnCreate(instance_, &dbgCI, nullptr, &debugMessenger_);
        }
    }
    return true;
}

bool VulkanContext::pickPhysicalDevice() {
    uint32_t count = 0;
    vkEnumeratePhysicalDevices(instance_, &count, nullptr);
    if (count == 0) {
        std::cerr << "[RFE] No Vulkan physical devices found!\n";
        return false;
    }
    std::vector<VkPhysicalDevice> devs(count);
    vkEnumeratePhysicalDevices(instance_, &count, devs.data());

    // RFE 0.9.7: Optional GPU selection override (RFE_GPU_INDEX=N / RFE_PREFER_INTEGRATED=1) for Optimus/Hybrid laptops
    int forcedGpuIdx = -1;
    if (const char* envIdx = std::getenv("RFE_GPU_INDEX")) {
        forcedGpuIdx = std::atoi(envIdx);
    }
    bool preferIntegrated = false;
    if (const char* envInt = std::getenv("RFE_PREFER_INTEGRATED")) {
        preferIntegrated = (envInt[0] == '1');
    }

    auto hasDeviceExt = [](VkPhysicalDevice dev, const char* extName) -> bool {
        uint32_t cnt = 0;
        vkEnumerateDeviceExtensionProperties(dev, nullptr, &cnt, nullptr);
        std::vector<VkExtensionProperties> exts(cnt);
        vkEnumerateDeviceExtensionProperties(dev, nullptr, &cnt, exts.data());
        for (const auto& e : exts) {
            if (std::strcmp(e.extensionName, extName) == 0) return true;
        }
        return false;
    };

    int bestScore = -1;
    for (uint32_t di = 0; di < count; ++di) {
        VkPhysicalDevice dev = devs[di];
        if (!hasDeviceExt(dev, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) continue;

        uint32_t qCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(dev, &qCount, nullptr);
        std::vector<VkQueueFamilyProperties> qProps(qCount);
        vkGetPhysicalDeviceQueueFamilyProperties(dev, &qCount, qProps.data());

        int gFam = -1, pFam = -1, unifiedFam = -1;
        for (uint32_t i = 0; i < qCount; ++i) {
            bool hasGraphics = (qProps[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
            VkBool32 present = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(dev, i, surface_, &present);
            if (hasGraphics && present && unifiedFam < 0) {
                unifiedFam = static_cast<int>(i);
            }
            if (hasGraphics && gFam < 0) gFam = static_cast<int>(i);
            if (present && pFam < 0) pFam = static_cast<int>(i);
        }
        if (unifiedFam >= 0) {
            gFam = unifiedFam;
            pFam = unifiedFam;
        }
        if (gFam < 0 || pFam < 0) continue;

        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(dev, &props);
        int score = 10;
        if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
            score = preferIntegrated ? 300 : 1000;
        } else if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) {
            score = preferIntegrated ? 1000 : 500;
        } else if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU) {
            score = 200;
        }
        if (forcedGpuIdx >= 0 && static_cast<int>(di) == forcedGpuIdx) {
            score = 100000;
        }
        if (score > bestScore) {
            bestScore = score;
            physDevice_ = dev;
            graphicsFamily_ = static_cast<uint32_t>(gFam);
            presentFamily_ = static_cast<uint32_t>(pFam);
        }
    }

    if (physDevice_ == VK_NULL_HANDLE) {
        std::cerr << "[RFE] No suitable Vulkan GPU found!\n";
        return false;
    }

    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(physDevice_, &props);
    deviceApiVersion_ = props.apiVersion;
    timestampPeriodNs_ = props.limits.timestampPeriod;

    // RFE 0.9.7: Populate Cross-GPU Driver Info (NVIDIA / AMD RADV / Intel ANV / Mesa Software)
    gpuInfo_ = {};
    gpuInfo_.deviceName = props.deviceName;
    gpuInfo_.vendorId = props.vendorID;
    gpuInfo_.apiMajor = VK_API_VERSION_MAJOR(props.apiVersion);
    gpuInfo_.apiMinor = VK_API_VERSION_MINOR(props.apiVersion);
    gpuInfo_.isDiscrete = (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU);
    gpuInfo_.maxAnisotropy = props.limits.maxSamplerAnisotropy;
    gpuInfo_.supportsMemoryBudget = hasDeviceExt(physDevice_, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);

    if (props.vendorID == 0x10DEu) {
        gpuInfo_.vendor = GpuVendor::Nvidia;
        gpuInfo_.vendorTag = "NVIDIA";
    } else if (props.vendorID == 0x1002u) {
        gpuInfo_.vendor = GpuVendor::Amd;
        gpuInfo_.vendorTag = "AMD";
    } else if (props.vendorID == 0x8086u) {
        gpuInfo_.vendor = GpuVendor::Intel;
        gpuInfo_.vendorTag = "INTEL";
    } else if (props.vendorID == 0x10005u || props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) {
        gpuInfo_.vendor = GpuVendor::MesaSoftware;
        gpuInfo_.vendorTag = "MESA-SW";
    } else {
        gpuInfo_.vendor = GpuVendor::Unknown;
        gpuInfo_.vendorTag = "GPU";
    }

    if (deviceApiVersion_ >= VK_API_VERSION_1_2) {
        VkPhysicalDeviceDriverProperties drvProps{};
        drvProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
        VkPhysicalDeviceProperties2 props2{};
        props2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        props2.pNext = &drvProps;
        vkGetPhysicalDeviceProperties2(physDevice_, &props2);
        gpuInfo_.driverName = drvProps.driverName;
        gpuInfo_.driverInfo = drvProps.driverInfo;
        if (drvProps.driverID == VK_DRIVER_ID_MESA_RADV) gpuInfo_.vendorTag = "AMD-RADV";
        else if (drvProps.driverID == VK_DRIVER_ID_INTEL_OPEN_SOURCE_MESA) gpuInfo_.vendorTag = "INTEL-ANV";
        else if (drvProps.driverID == VK_DRIVER_ID_NVIDIA_PROPRIETARY) gpuInfo_.vendorTag = "NVIDIA";
        else if (drvProps.driverID == VK_DRIVER_ID_MESA_LLVMPIPE) {
            gpuInfo_.vendor = GpuVendor::MesaSoftware;
            gpuInfo_.vendorTag = "LAVAPIPE";
        }
    }

    // RFE 0.9.7: Dynamic Cross-GPU Format Negotiation (Depth, HDR RGBA16F & RGBA8 Linear Blit)
    depthFormat_ = VK_FORMAT_D32_SFLOAT;
    const VkFormat depthCandidates[] = {VK_FORMAT_D32_SFLOAT, VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT};
    for (VkFormat df : depthCandidates) {
        VkFormatProperties fp{};
        vkGetPhysicalDeviceFormatProperties(physDevice_, df, &fp);
        if (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {
            depthFormat_ = df;
            break;
        }
    }

    hdrFormat_ = VK_FORMAT_R16G16B16A16_SFLOAT;
    const VkFormat hdrCandidates[] = {
        VK_FORMAT_R16G16B16A16_SFLOAT,
        VK_FORMAT_B10G11R11_UFLOAT_PACK32,
        VK_FORMAT_R8G8B8A8_UNORM
    };
    const VkFormatFeatureFlags hdrReq = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT
                                      | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT
                                      | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    for (VkFormat hf : hdrCandidates) {
        VkFormatProperties fp{};
        vkGetPhysicalDeviceFormatProperties(physDevice_, hf, &fp);
        if ((fp.optimalTilingFeatures & hdrReq) == hdrReq) {
            hdrFormat_ = hf;
            break;
        }
    }

    {
        VkFormatProperties fp{};
        vkGetPhysicalDeviceFormatProperties(physDevice_, VK_FORMAT_R8G8B8A8_UNORM, &fp);
        const VkFormatFeatureFlags blitReq = VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT
                                           | VK_FORMAT_FEATURE_BLIT_SRC_BIT
                                           | VK_FORMAT_FEATURE_BLIT_DST_BIT;
        gpuInfo_.supportsLinearBlit = ((fp.optimalTilingFeatures & blitReq) == blitReq);
    }

    // Verify graphics queue family supports hardware GPU timestamps
    {
        uint32_t qCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(physDevice_, &qCount, nullptr);
        std::vector<VkQueueFamilyProperties> qProps(qCount);
        vkGetPhysicalDeviceQueueFamilyProperties(physDevice_, &qCount, qProps.data());
        timestampsSupported_ = (graphicsFamily_ < qCount)
                            && (qProps[graphicsFamily_].timestampValidBits > 0)
                            && (timestampPeriodNs_ > 0.0f);
    }

    VramBudget vb = queryVramBudget();
    RFE_LOG("Vulkan", "GPU: %s [%s | %s] (API %u.%u, VRAM %.0f/%.0f MB %s, Tier %upx, tsPeriod=%.2fns)",
            gpuInfo_.deviceName.c_str(), gpuInfo_.vendorTag,
            gpuInfo_.driverName.empty() ? "Vulkan" : gpuInfo_.driverName.c_str(),
            gpuInfo_.apiMajor, gpuInfo_.apiMinor,
            static_cast<double>(vb.usageBytes) / (1024.0 * 1024.0),
            static_cast<double>(vb.budgetBytes) / (1024.0 * 1024.0),
            vb.extMemoryBudget ? "EXT_memory_budget" : "heap-est",
            vb.recommendedTextureDim, timestampPeriodNs_);
    return true;
}

VramBudget VulkanContext::queryVramBudget() const {
    VramBudget out{};
    out.trackedAllocBytes = trackedVramBytes_.load(std::memory_order_relaxed);
    if (!physDevice_) return out;

    if (gpuInfo_.supportsMemoryBudget) {
        VkPhysicalDeviceMemoryBudgetPropertiesEXT budgetProps{};
        budgetProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
        VkPhysicalDeviceMemoryProperties2 memProps2{};
        memProps2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;
        memProps2.pNext = &budgetProps;
        vkGetPhysicalDeviceMemoryProperties2(physDevice_, &memProps2);

        const auto& mp = memProps2.memoryProperties;
        for (uint32_t i = 0; i < mp.memoryHeapCount; ++i) {
            if (mp.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
                out.totalDeviceLocalBytes += mp.memoryHeaps[i].size;
                out.budgetBytes += budgetProps.heapBudget[i];
                out.usageBytes += budgetProps.heapUsage[i];
            }
        }
        out.extMemoryBudget = true;
    } else {
        VkPhysicalDeviceMemoryProperties mp{};
        vkGetPhysicalDeviceMemoryProperties(physDevice_, &mp);
        for (uint32_t i = 0; i < mp.memoryHeapCount; ++i) {
            if (mp.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
                out.totalDeviceLocalBytes += mp.memoryHeaps[i].size;
            }
        }
        out.budgetBytes = (out.totalDeviceLocalBytes * 80ULL) / 100ULL;
        out.usageBytes = out.trackedAllocBytes;
    }

    // Recommend optimal PBR texture resolution tier based on available VRAM budget
    constexpr uint64_t k1536MB = 1536ULL * 1024ULL * 1024ULL;
    constexpr uint64_t k768MB  = 768ULL  * 1024ULL * 1024ULL;
    if (gpuInfo_.vendor == GpuVendor::MesaSoftware) {
        out.recommendedTextureDim = 1024;
    } else if (out.budgetBytes >= k1536MB) {
        out.recommendedTextureDim = 4096;
    } else if (out.budgetBytes >= k768MB) {
        out.recommendedTextureDim = 2048;
    } else {
        out.recommendedTextureDim = 1024;
    }
    return out;
}

bool VulkanContext::createLogicalDevice() {
    std::set<uint32_t> uniqueFams = {graphicsFamily_, presentFamily_};
    std::vector<VkDeviceQueueCreateInfo> qCIs;
    float prio = 1.0f;
    for (uint32_t fam : uniqueFams) {
        VkDeviceQueueCreateInfo q{};
        q.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        q.queueFamilyIndex = fam;
        q.queueCount = 1;
        q.pQueuePriorities = &prio;
        qCIs.push_back(q);
    }

    VkPhysicalDeviceFeatures supportedFeats{};
    vkGetPhysicalDeviceFeatures(physDevice_, &supportedFeats);
    VkPhysicalDeviceFeatures feats{};
    if (supportedFeats.samplerAnisotropy) {
        feats.samplerAnisotropy = VK_TRUE;
    }
    bc7Supported_ = false;
    if (supportedFeats.textureCompressionBC) {
        VkFormatProperties fp{};
        vkGetPhysicalDeviceFormatProperties(physDevice_, VK_FORMAT_BC7_UNORM_BLOCK, &fp);
        VkFormatFeatureFlags reqFlags = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
        if ((fp.optimalTilingFeatures & reqFlags) == reqFlags) {
            feats.textureCompressionBC = VK_TRUE;
            bc7Supported_ = true;
        }
    }
    RFE_LOG("Vulkan", "Hardware BC7 texture compression: %s", bc7Supported_ ? "SUPPORTED" : "FALLBACK RGBA8");

    // RFE 0.9.5: Query & enable Vulkan 1.1 shaderDrawParameters (required by Slang SV_VertexID/SV_InstanceID)
    //            + Vulkan 1.3 Core Synchronization2 (or VK_KHR_synchronization2 on 1.2)
    std::vector<const char*> devExts = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    sync2Enabled_ = false;
    bool drawParamsSupported = false;

    VkPhysicalDeviceVulkan11Features vk11Query{};
    vk11Query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
    VkPhysicalDeviceSynchronization2Features sync2Query{};
    sync2Query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES;
    sync2Query.pNext = (deviceApiVersion_ >= VK_API_VERSION_1_2) ? static_cast<void*>(&vk11Query) : nullptr;
    VkPhysicalDeviceFeatures2 feats2Query{};
    feats2Query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    feats2Query.pNext = &sync2Query;

    bool hasSync2Ext = false;
    if (deviceApiVersion_ < VK_API_VERSION_1_3) {
        uint32_t devExtCnt = 0;
        vkEnumerateDeviceExtensionProperties(physDevice_, nullptr, &devExtCnt, nullptr);
        std::vector<VkExtensionProperties> devExtList(devExtCnt);
        vkEnumerateDeviceExtensionProperties(physDevice_, nullptr, &devExtCnt, devExtList.data());
        for (const auto& ep : devExtList) {
            if (std::strcmp(ep.extensionName, VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME) == 0) {
                hasSync2Ext = true;
                break;
            }
        }
    }
    if (deviceApiVersion_ >= VK_API_VERSION_1_3 || hasSync2Ext) {
        vkGetPhysicalDeviceFeatures2(physDevice_, &feats2Query);
        if (sync2Query.synchronization2 == VK_TRUE) {
            sync2Enabled_ = true;
            if (deviceApiVersion_ < VK_API_VERSION_1_3) {
                devExts.push_back(VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME);
            }
        }
        if (deviceApiVersion_ >= VK_API_VERSION_1_2 && vk11Query.shaderDrawParameters == VK_TRUE) {
            drawParamsSupported = true;
        }
    } else if (deviceApiVersion_ >= VK_API_VERSION_1_2) {
        feats2Query.pNext = &vk11Query;
        vkGetPhysicalDeviceFeatures2(physDevice_, &feats2Query);
        drawParamsSupported = (vk11Query.shaderDrawParameters == VK_TRUE);
    }

    VkPhysicalDeviceVulkan11Features vk11Enable{};
    vk11Enable.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
    vk11Enable.shaderDrawParameters = VK_TRUE;

    VkPhysicalDeviceSynchronization2Features sync2Enable{};
    sync2Enable.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES;
    sync2Enable.synchronization2 = VK_TRUE;

    void* devPNext = nullptr;
    if (drawParamsSupported) {
        vk11Enable.pNext = devPNext;
        devPNext = &vk11Enable;
    }
    if (sync2Enabled_) {
        sync2Enable.pNext = devPNext;
        devPNext = &sync2Enable;
    }

    VkDeviceCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    ci.pNext = devPNext;
    ci.queueCreateInfoCount = static_cast<uint32_t>(qCIs.size());
    ci.pQueueCreateInfos = qCIs.data();
    ci.pEnabledFeatures = &feats;
    ci.enabledExtensionCount = static_cast<uint32_t>(devExts.size());
    ci.ppEnabledExtensionNames = devExts.data();

    if (vkCreateDevice(physDevice_, &ci, nullptr, &device_) != VK_SUCCESS) {
        std::cerr << "[RFE] vkCreateDevice failed\n";
        return false;
    }
    vkGetDeviceQueue(device_, graphicsFamily_, 0, &graphicsQueue_);
    vkGetDeviceQueue(device_, presentFamily_, 0, &presentQueue_);

    if (sync2Enabled_) {
        pfnCmdPipelineBarrier2_ = reinterpret_cast<PFN_vkCmdPipelineBarrier2>(
            vkGetDeviceProcAddr(device_, "vkCmdPipelineBarrier2"));
        pfnQueueSubmit2_ = reinterpret_cast<PFN_vkQueueSubmit2>(
            vkGetDeviceProcAddr(device_, "vkQueueSubmit2"));
        pfnCmdWriteTimestamp2_ = reinterpret_cast<PFN_vkCmdWriteTimestamp2>(
            vkGetDeviceProcAddr(device_, "vkCmdWriteTimestamp2"));
        if (!pfnCmdPipelineBarrier2_) {
            pfnCmdPipelineBarrier2_ = reinterpret_cast<PFN_vkCmdPipelineBarrier2>(
                vkGetDeviceProcAddr(device_, "vkCmdPipelineBarrier2KHR"));
        }
        if (!pfnQueueSubmit2_) {
            pfnQueueSubmit2_ = reinterpret_cast<PFN_vkQueueSubmit2>(
                vkGetDeviceProcAddr(device_, "vkQueueSubmit2KHR"));
        }
        if (!pfnCmdWriteTimestamp2_) {
            pfnCmdWriteTimestamp2_ = reinterpret_cast<PFN_vkCmdWriteTimestamp2>(
                vkGetDeviceProcAddr(device_, "vkCmdWriteTimestamp2KHR"));
        }
        if (!pfnCmdPipelineBarrier2_ || !pfnQueueSubmit2_ || !pfnCmdWriteTimestamp2_) {
            sync2Enabled_ = false;
        }
    }
    gpuInfo_.supportsBC7 = bc7Supported_;
    gpuInfo_.supportsSync2 = sync2Enabled_;
    RFE_LOG("Vulkan", "Synchronization2 (vkCmdPipelineBarrier2 / vkQueueSubmit2 / vkCmdWriteTimestamp2): %s",
            sync2Enabled_ ? "ACTIVE" : "LEGACY SYNC1");
    return true;
}

void VulkanContext::cmdImageBarrier(VkCommandBuffer cmd, VkImage image,
                                    VkImageLayout oldLayout, VkImageLayout newLayout,
                                    VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
                                    VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess,
                                    uint32_t baseMip, uint32_t mipCount) const {
    if (sync2Enabled_ && pfnCmdPipelineBarrier2_) {
        VkImageMemoryBarrier2 b2{};
        b2.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        b2.srcStageMask = srcStage;
        b2.srcAccessMask = srcAccess;
        b2.dstStageMask = dstStage;
        b2.dstAccessMask = dstAccess;
        b2.oldLayout = oldLayout;
        b2.newLayout = newLayout;
        b2.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b2.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b2.image = image;
        b2.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, baseMip, mipCount, 0, 1};

        VkDependencyInfo dep{};
        dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dep.imageMemoryBarrierCount = 1;
        dep.pImageMemoryBarriers = &b2;
        pfnCmdPipelineBarrier2_(cmd, &dep);
    } else {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.srcAccessMask = toLegacyAccess(srcAccess);
        b.dstAccessMask = toLegacyAccess(dstAccess);
        b.oldLayout = oldLayout;
        b.newLayout = newLayout;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = image;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, baseMip, mipCount, 0, 1};
        vkCmdPipelineBarrier(cmd, toLegacyStage(srcStage), toLegacyStage(dstStage),
                             0, 0, nullptr, 0, nullptr, 1, &b);
    }
}

void VulkanContext::cmdWriteTimestamp(VkCommandBuffer cmd, VkPipelineStageFlags2 stage,
                                      VkQueryPool pool, uint32_t query) const {
    if (sync2Enabled_ && pfnCmdWriteTimestamp2_) {
        pfnCmdWriteTimestamp2_(cmd, stage, pool, query);
    } else {
        VkPipelineStageFlagBits legacyBit = (stage & VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT)
            ? VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        vkCmdWriteTimestamp(cmd, legacyBit, pool, query);
    }
}

bool VulkanContext::createSwapchain() {
    VkSurfaceCapabilitiesKHR caps;
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physDevice_, surface_, &caps);

    uint32_t fmtCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(physDevice_, surface_, &fmtCount, nullptr);
    if (fmtCount == 0) return false;
    std::vector<VkSurfaceFormatKHR> fmts(fmtCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(physDevice_, surface_, &fmtCount, fmts.data());

    VkSurfaceFormatKHR chosen = fmts[0];
    for (const auto& f : fmts) {
        if (f.format == VK_FORMAT_B8G8R8A8_UNORM && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosen = f;
            break;
        }
    }
    swapFormat_ = chosen.format;

    if (caps.currentExtent.width != UINT32_MAX) {
        swapExtent_ = caps.currentExtent;
    } else {
        uint32_t w = window_ ? window_->width() : 1440;
        uint32_t h = window_ ? window_->height() : 900;
        swapExtent_.width = std::clamp(w, caps.minImageExtent.width, caps.maxImageExtent.width);
        swapExtent_.height = std::clamp(h, caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    if (swapExtent_.width == 0 || swapExtent_.height == 0) return false;

    uint32_t imgCount = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && imgCount > caps.maxImageCount) imgCount = caps.maxImageCount;

    VkSwapchainCreateInfoKHR ci{};
    ci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    ci.surface = surface_;
    ci.minImageCount = imgCount;
    ci.imageFormat = chosen.format;
    ci.imageColorSpace = chosen.colorSpace;
    ci.imageExtent = swapExtent_;
    ci.imageArrayLayers = 1;
    swapTransferSrc_ = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                    (swapTransferSrc_ ? static_cast<VkImageUsageFlags>(VK_IMAGE_USAGE_TRANSFER_SRC_BIT) : 0u);

    uint32_t qIdx[] = {graphicsFamily_, presentFamily_};
    if (graphicsFamily_ != presentFamily_) {
        ci.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        ci.queueFamilyIndexCount = 2;
        ci.pQueueFamilyIndices = qIdx;
    } else {
        ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }

    // RFE 0.4.6.2: Use hardware VSync (FIFO) so GPU/CPU stay cool and X11 desktop stays 100% responsive
    VkPresentModeKHR chosenPresent = VK_PRESENT_MODE_FIFO_KHR;

    ci.preTransform = caps.currentTransform;
    // RFE 0.9.7: Negotiate compositeAlpha cleanly for all X11 compositors (NVIDIA, AMD RADV, Intel ANV)
    VkCompositeAlphaFlagBitsKHR chosenAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    const VkCompositeAlphaFlagBitsKHR alphaOrder[] = {
        VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
        VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR
    };
    for (auto a : alphaOrder) {
        if (caps.supportedCompositeAlpha & a) { chosenAlpha = a; break; }
    }
    ci.compositeAlpha = chosenAlpha;
    ci.presentMode = chosenPresent;
    ci.clipped = VK_TRUE;

    if (vkCreateSwapchainKHR(device_, &ci, nullptr, &swapchain_) != VK_SUCCESS) {
        std::cerr << "[RFE] vkCreateSwapchainKHR failed\n";
        return false;
    }

    vkGetSwapchainImagesKHR(device_, swapchain_, &imgCount, nullptr);
    swapImages_.resize(imgCount);
    vkGetSwapchainImagesKHR(device_, swapchain_, &imgCount, swapImages_.data());

    swapViews_.resize(imgCount);
    for (size_t i = 0; i < imgCount; ++i) {
        VkImageViewCreateInfo vci{};
        vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vci.image = swapImages_[i];
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = swapFormat_;
        vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        vci.subresourceRange.levelCount = 1;
        vci.subresourceRange.layerCount = 1;
        if (vkCreateImageView(device_, &vci, nullptr, &swapViews_[i]) != VK_SUCCESS) return false;
    }

    // One render-finished semaphore per swapchain image (avoids VUID-vkQueueSubmit-pSignalSemaphores-00067)
    renderDoneSems_.resize(imgCount, VK_NULL_HANDLE);
    VkSemaphoreCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    for (size_t i = 0; i < imgCount; ++i) {
        if (vkCreateSemaphore(device_, &sci, nullptr, &renderDoneSems_[i]) != VK_SUCCESS) return false;
    }
    return true;
}

bool VulkanContext::createDepthResources() {
    VkImageCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.extent = {swapExtent_.width, swapExtent_.height, 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.format = depthFormat_;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    ici.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (vkCreateImage(device_, &ici, nullptr, &depthImage_) != VK_SUCCESS) return false;

    VkMemoryRequirements memReq;
    vkGetImageMemoryRequirements(device_, depthImage_, &memReq);

    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = memReq.size;
    ai.memoryTypeIndex = findMemoryType(memReq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ai.memoryTypeIndex == UINT32_MAX) {
        vkDestroyImage(device_, depthImage_, nullptr);
        depthImage_ = VK_NULL_HANDLE;
        return false;
    }
    if (vkAllocateMemory(device_, &ai, nullptr, &depthMemory_) != VK_SUCCESS) {
        vkDestroyImage(device_, depthImage_, nullptr);
        depthImage_ = VK_NULL_HANDLE;
        return false;
    }
    if (vkBindImageMemory(device_, depthImage_, depthMemory_, 0) != VK_SUCCESS) {
        vkDestroyImage(device_, depthImage_, nullptr);
        vkFreeMemory(device_, depthMemory_, nullptr);
        depthImage_ = VK_NULL_HANDLE;
        depthMemory_ = VK_NULL_HANDLE;
        return false;
    }

    VkImageViewCreateInfo vci{};
    vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vci.image = depthImage_;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = depthFormat_;
    vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    vci.subresourceRange.levelCount = 1;
    vci.subresourceRange.layerCount = 1;
    return vkCreateImageView(device_, &vci, nullptr, &depthView_) == VK_SUCCESS;
}

bool VulkanContext::createRenderPass() {
    VkAttachmentDescription colorAtt{};
    colorAtt.format = swapFormat_;
    colorAtt.samples = VK_SAMPLE_COUNT_1_BIT;
    colorAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colorAtt.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    colorAtt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    colorAtt.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    colorAtt.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    VkAttachmentDescription depthAtt{};
    depthAtt.format = depthFormat_;
    depthAtt.samples = VK_SAMPLE_COUNT_1_BIT;
    depthAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAtt.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAtt.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depthAtt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAtt.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    depthAtt.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkAttachmentReference colorRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkAttachmentReference depthRef{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};

    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &colorRef;
    sub.pDepthStencilAttachment = &depthRef;

    VkSubpassDependency deps[2]{};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    deps[0].dstSubpass = 0;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
                         | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT
                         | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
                         | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT
                         | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    deps[0].srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    // RFE 0.9.5: Explicit outgoing external subpass dependency for PRESENT_SRC_KHR layout transition (zero SYNC-HAZARD-PRESENT-AFTER-WRITE!)
    deps[1].srcSubpass = 0;
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].dstAccessMask = 0;

    VkAttachmentDescription atts[] = {colorAtt, depthAtt};
    VkRenderPassCreateInfo rpci{};
    rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpci.attachmentCount = 2;
    rpci.pAttachments = atts;
    rpci.subpassCount = 1;
    rpci.pSubpasses = &sub;
    rpci.dependencyCount = 2;
    rpci.pDependencies = deps;

    if (vkCreateRenderPass(device_, &rpci, nullptr, &renderPass_) != VK_SUCCESS) return false;

    // RFE 0.6.0: Offscreen RGBA16F HDR Scene Render Pass (Color RGBA16F -> SHADER_READ_ONLY_OPTIMAL + D32 Depth)
    {
        VkAttachmentDescription hdrColor{};
        hdrColor.format = hdrFormat_;
        hdrColor.samples = VK_SAMPLE_COUNT_1_BIT;
        hdrColor.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        hdrColor.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        hdrColor.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        hdrColor.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        hdrColor.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        hdrColor.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkAttachmentReference cRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkAttachmentReference dRef{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        VkSubpassDescription hSub{};
        hSub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        hSub.colorAttachmentCount = 1;
        hSub.pColorAttachments = &cRef;
        hSub.pDepthStencilAttachment = &dRef;

        VkSubpassDependency hDeps[2]{};
        hDeps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        hDeps[0].dstSubpass = 0;
        hDeps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        hDeps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        hDeps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        hDeps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

        hDeps[1].srcSubpass = 0;
        hDeps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        hDeps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        hDeps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        hDeps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        hDeps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

        VkAttachmentDescription hAtts[] = {hdrColor, depthAtt};
        VkRenderPassCreateInfo hrpci{};
        hrpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        hrpci.attachmentCount = 2;
        hrpci.pAttachments = hAtts;
        hrpci.subpassCount = 1;
        hrpci.pSubpasses = &hSub;
        hrpci.dependencyCount = 2;
        hrpci.pDependencies = hDeps;
        if (vkCreateRenderPass(device_, &hrpci, nullptr, &hdrRenderPass_) != VK_SUCCESS) return false;
    }

    // RFE 0.6.0: Half-Res RGBA16F Bloom Ping-Pong Render Pass (Color-Only -> SHADER_READ_ONLY_OPTIMAL)
    {
        VkAttachmentDescription bColor{};
        bColor.format = hdrFormat_;
        bColor.samples = VK_SAMPLE_COUNT_1_BIT;
        bColor.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        bColor.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        bColor.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        bColor.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        bColor.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        bColor.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkAttachmentReference cRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription bSub{};
        bSub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        bSub.colorAttachmentCount = 1;
        bSub.pColorAttachments = &cRef;

        VkSubpassDependency bDeps[2]{};
        bDeps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
        bDeps[0].dstSubpass = 0;
        bDeps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        bDeps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        bDeps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        bDeps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

        bDeps[1].srcSubpass = 0;
        bDeps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        bDeps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        bDeps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        bDeps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        bDeps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

        VkRenderPassCreateInfo brpci{};
        brpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        brpci.attachmentCount = 1;
        brpci.pAttachments = &bColor;
        brpci.subpassCount = 1;
        brpci.pSubpasses = &bSub;
        brpci.dependencyCount = 2;
        brpci.pDependencies = bDeps;
        if (vkCreateRenderPass(device_, &brpci, nullptr, &bloomRenderPass_) != VK_SUCCESS) return false;
    }

    // Shared linear clamp-to-edge sampler for HDR scene & bloom passes
    if (!hdrSampler_) {
        VkSamplerCreateInfo sci{};
        sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sci.magFilter = VK_FILTER_LINEAR;
        sci.minFilter = VK_FILTER_LINEAR;
        sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.maxLod = 1.0f;
        if (vkCreateSampler(device_, &sci, nullptr, &hdrSampler_) != VK_SUCCESS) return false;
    }
    return true;
}

bool VulkanContext::createHdrResources() {
    auto createColorTarget = [&](uint32_t w, uint32_t h, VkImage& img, VkDeviceMemory& mem, VkImageView& view) -> bool {
        VkImageCreateInfo ici{};
        ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        ici.imageType = VK_IMAGE_TYPE_2D;
        ici.extent = {w, h, 1};
        ici.mipLevels = 1;
        ici.arrayLayers = 1;
        ici.format = hdrFormat_;
        ici.tiling = VK_IMAGE_TILING_OPTIMAL;
        ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        ici.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        ici.samples = VK_SAMPLE_COUNT_1_BIT;
        ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateImage(device_, &ici, nullptr, &img) != VK_SUCCESS) return false;

        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(device_, img, &req);
        VkMemoryAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (ai.memoryTypeIndex == UINT32_MAX) {
            vkDestroyImage(device_, img, nullptr);
            img = VK_NULL_HANDLE;
            return false;
        }
        if (vkAllocateMemory(device_, &ai, nullptr, &mem) != VK_SUCCESS) {
            vkDestroyImage(device_, img, nullptr);
            img = VK_NULL_HANDLE;
            return false;
        }
        if (vkBindImageMemory(device_, img, mem, 0) != VK_SUCCESS) {
            vkDestroyImage(device_, img, nullptr);
            vkFreeMemory(device_, mem, nullptr);
            img = VK_NULL_HANDLE;
            mem = VK_NULL_HANDLE;
            return false;
        }

        VkImageViewCreateInfo vci{};
        vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vci.image = img;
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = hdrFormat_;
        vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        vci.subresourceRange.levelCount = 1;
        vci.subresourceRange.layerCount = 1;
        return vkCreateImageView(device_, &vci, nullptr, &view) == VK_SUCCESS;
    };

    if (!createColorTarget(swapExtent_.width, swapExtent_.height, hdrImage_, hdrMemory_, hdrView_)) return false;
    {
        VkImageView atts[] = {hdrView_, depthView_};
        VkFramebufferCreateInfo fbci{};
        fbci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fbci.renderPass = hdrRenderPass_;
        fbci.attachmentCount = 2;
        fbci.pAttachments = atts;
        fbci.width = swapExtent_.width;
        fbci.height = swapExtent_.height;
        fbci.layers = 1;
        if (vkCreateFramebuffer(device_, &fbci, nullptr, &hdrFramebuffer_) != VK_SUCCESS) return false;
    }

    bloomExtent_.width = std::max(1u, swapExtent_.width / 2);
    bloomExtent_.height = std::max(1u, swapExtent_.height / 2);
    for (int i = 0; i < 2; ++i) {
        if (!createColorTarget(bloomExtent_.width, bloomExtent_.height, bloomImages_[i], bloomMemories_[i], bloomViews_[i])) return false;
        VkFramebufferCreateInfo fbci{};
        fbci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fbci.renderPass = bloomRenderPass_;
        fbci.attachmentCount = 1;
        fbci.pAttachments = &bloomViews_[i];
        fbci.width = bloomExtent_.width;
        fbci.height = bloomExtent_.height;
        fbci.layers = 1;
        if (vkCreateFramebuffer(device_, &fbci, nullptr, &bloomFramebuffers_[i]) != VK_SUCCESS) return false;

        // RFE 0.6.5: Half-Res RGBA16F Cloud v2 Temporal Reprojection History Ping-Pong Targets
        if (!createColorTarget(bloomExtent_.width, bloomExtent_.height, cloudImages_[i], cloudMemories_[i], cloudViews_[i])) return false;
        fbci.pAttachments = &cloudViews_[i];
        if (vkCreateFramebuffer(device_, &fbci, nullptr, &cloudFramebuffers_[i]) != VK_SUCCESS) return false;
    }

    // Initialize both cloud history images into SHADER_READ_ONLY_OPTIMAL so frame 0 history sampling is 100% validation-clean
    {
        VkCommandBuffer icmd = beginSingleTimeCommands();
        if (icmd == VK_NULL_HANDLE) return false;
        for (int i = 0; i < 2; ++i) {
            cmdImageBarrier(icmd, cloudImages_[i],
                            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                            VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE,
                            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
        }
        endSingleTimeCommands(icmd);
    }
    return true;
}

bool VulkanContext::createFramebuffers() {
    framebuffers_.resize(swapViews_.size());
    for (size_t i = 0; i < swapViews_.size(); ++i) {
        VkImageView atts[] = {swapViews_[i], depthView_};
        VkFramebufferCreateInfo fbci{};
        fbci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fbci.renderPass = renderPass_;
        fbci.attachmentCount = 2;
        fbci.pAttachments = atts;
        fbci.width = swapExtent_.width;
        fbci.height = swapExtent_.height;
        fbci.layers = 1;
        if (vkCreateFramebuffer(device_, &fbci, nullptr, &framebuffers_[i]) != VK_SUCCESS) return false;
    }
    return true;
}

bool VulkanContext::createCommandPoolAndBuffers() {
    VkCommandPoolCreateInfo cpci{};
    cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpci.queueFamilyIndex = graphicsFamily_;
    if (vkCreateCommandPool(device_, &cpci, nullptr, &commandPool_) != VK_SUCCESS) return false;

    commandBuffers_.resize(kMaxFramesInFlight);
    VkCommandBufferAllocateInfo cbai{};
    cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbai.commandPool = commandPool_;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = kMaxFramesInFlight;
    return vkAllocateCommandBuffers(device_, &cbai, commandBuffers_.data()) == VK_SUCCESS;
}

bool VulkanContext::createTimestampQueries() {
    if (!timestampsSupported_) return true;
    VkQueryPoolCreateInfo qpci{};
    qpci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    qpci.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qpci.queryCount = kTimestampQueriesPerFrame;
    for (int i = 0; i < kMaxFramesInFlight; ++i) {
        if (vkCreateQueryPool(device_, &qpci, nullptr, &timestampPools_[i]) != VK_SUCCESS) {
            timestampsSupported_ = false;
            return true; // Non-fatal fallback
        }
        timestampPoolRecorded_[i] = false;
    }
    return true;
}

void VulkanContext::readBackTimestamps(uint32_t frameIdx) {
    if (!timestampsSupported_ || !timestampPoolRecorded_[frameIdx]) return;
    uint64_t ts[kTimestampQueriesPerFrame * 2]{};
    VkResult res = vkGetQueryPoolResults(
        device_, timestampPools_[frameIdx], 0, kTimestampQueriesPerFrame,
        sizeof(ts), ts, sizeof(uint64_t) * 2,
        VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT
    );
    if (res != VK_SUCCESS && res != VK_NOT_READY) return;

    auto deltaMs = [&](uint32_t qStart, uint32_t qEnd, float& outVal) -> bool {
        uint64_t availStart = ts[qStart * 2 + 1];
        uint64_t availEnd   = ts[qEnd   * 2 + 1];
        if (availStart == 0 || availEnd == 0) return false;
        uint64_t tStart = ts[qStart * 2];
        uint64_t tEnd   = ts[qEnd   * 2];
        if (tEnd < tStart) {
            outVal = 0.0f;
            return true;
        }
        double ns = static_cast<double>(tEnd - tStart) * static_cast<double>(timestampPeriodNs_);
        outVal = static_cast<float>(ns * 1e-6);
        return true;
    };

    float alpha = gpuTimings_.valid ? 0.12f : 1.0f;
    auto updateTiming = [&](uint32_t qStart, uint32_t qEnd, float& field) -> bool {
        float val = 0.0f;
        if (!deltaMs(qStart, qEnd, val)) return false;
        field = gpuTimings_.valid ? (field * (1.0f - alpha) + val * alpha) : val;
        return true;
    };

    bool anyValid = false;
    anyValid |= updateTiming(0, 1, gpuTimings_.totalGpuMs);
    anyValid |= updateTiming(2 + 2 * static_cast<uint32_t>(GpuPass::CloudsV2),   3 + 2 * static_cast<uint32_t>(GpuPass::CloudsV2),   gpuTimings_.cloudsMs);
    anyValid |= updateTiming(2 + 2 * static_cast<uint32_t>(GpuPass::Terrain),    3 + 2 * static_cast<uint32_t>(GpuPass::Terrain),    gpuTimings_.terrainMs);
    anyValid |= updateTiming(2 + 2 * static_cast<uint32_t>(GpuPass::Meshes),     3 + 2 * static_cast<uint32_t>(GpuPass::Meshes),     gpuTimings_.meshesMs);
    anyValid |= updateTiming(2 + 2 * static_cast<uint32_t>(GpuPass::SkyAndSnow), 3 + 2 * static_cast<uint32_t>(GpuPass::SkyAndSnow), gpuTimings_.skySnowMs);
    anyValid |= updateTiming(2 + 2 * static_cast<uint32_t>(GpuPass::Bloom),      3 + 2 * static_cast<uint32_t>(GpuPass::Bloom),      gpuTimings_.bloomMs);
    anyValid |= updateTiming(2 + 2 * static_cast<uint32_t>(GpuPass::PostAndHud), 3 + 2 * static_cast<uint32_t>(GpuPass::PostAndHud), gpuTimings_.postHudMs);
    if (anyValid) gpuTimings_.valid = true;
}

void VulkanContext::markPassStart(VkCommandBuffer cmd, GpuPass pass) {
    if (!timestampsSupported_ || !timestampPools_[currentFrame_]) return;
    uint32_t q = 2u + 2u * static_cast<uint32_t>(pass);
    if (q < kTimestampQueriesPerFrame) {
        cmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, timestampPools_[currentFrame_], q);
    }
}

void VulkanContext::markPassEnd(VkCommandBuffer cmd, GpuPass pass) {
    if (!timestampsSupported_ || !timestampPools_[currentFrame_]) return;
    uint32_t q = 3u + 2u * static_cast<uint32_t>(pass);
    if (q < kTimestampQueriesPerFrame) {
        cmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, timestampPools_[currentFrame_], q);
    }
}

bool VulkanContext::createSyncObjects() {
    imageAvailSems_.resize(kMaxFramesInFlight, VK_NULL_HANDLE);
    inFlightFences_.resize(kMaxFramesInFlight, VK_NULL_HANDLE);

    VkSemaphoreCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    VkFenceCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    for (int i = 0; i < kMaxFramesInFlight; ++i) {
        if (vkCreateSemaphore(device_, &sci, nullptr, &imageAvailSems_[i]) != VK_SUCCESS ||
            vkCreateFence(device_, &fci, nullptr, &inFlightFences_[i]) != VK_SUCCESS) {
            return false;
        }
    }
    return true;
}

bool VulkanContext::createDescriptorPool() {
    VkDescriptorPoolSize sizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 64},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 128}
    };
    VkDescriptorPoolCreateInfo dpci{};
    dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dpci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    dpci.maxSets = 128;
    dpci.poolSizeCount = 2;
    dpci.pPoolSizes = sizes;
    return vkCreateDescriptorPool(device_, &dpci, nullptr, &descriptorPool_) == VK_SUCCESS;
}

void VulkanContext::cleanupSwapchain() {
    for (int i = 0; i < 2; ++i) {
        if (cloudFramebuffers_[i]) vkDestroyFramebuffer(device_, cloudFramebuffers_[i], nullptr);
        if (cloudViews_[i]) vkDestroyImageView(device_, cloudViews_[i], nullptr);
        if (cloudImages_[i]) vkDestroyImage(device_, cloudImages_[i], nullptr);
        if (cloudMemories_[i]) vkFreeMemory(device_, cloudMemories_[i], nullptr);
        cloudFramebuffers_[i] = VK_NULL_HANDLE;
        cloudViews_[i] = VK_NULL_HANDLE;
        cloudImages_[i] = VK_NULL_HANDLE;
        cloudMemories_[i] = VK_NULL_HANDLE;

        if (bloomFramebuffers_[i]) vkDestroyFramebuffer(device_, bloomFramebuffers_[i], nullptr);
        if (bloomViews_[i]) vkDestroyImageView(device_, bloomViews_[i], nullptr);
        if (bloomImages_[i]) vkDestroyImage(device_, bloomImages_[i], nullptr);
        if (bloomMemories_[i]) vkFreeMemory(device_, bloomMemories_[i], nullptr);
        bloomFramebuffers_[i] = VK_NULL_HANDLE;
        bloomViews_[i] = VK_NULL_HANDLE;
        bloomImages_[i] = VK_NULL_HANDLE;
        bloomMemories_[i] = VK_NULL_HANDLE;
    }
    if (hdrFramebuffer_) vkDestroyFramebuffer(device_, hdrFramebuffer_, nullptr);
    if (hdrView_) vkDestroyImageView(device_, hdrView_, nullptr);
    if (hdrImage_) vkDestroyImage(device_, hdrImage_, nullptr);
    if (hdrMemory_) vkFreeMemory(device_, hdrMemory_, nullptr);
    hdrFramebuffer_ = VK_NULL_HANDLE; hdrView_ = VK_NULL_HANDLE; hdrImage_ = VK_NULL_HANDLE; hdrMemory_ = VK_NULL_HANDLE;

    for (auto fb : framebuffers_) vkDestroyFramebuffer(device_, fb, nullptr);
    framebuffers_.clear();
    if (depthView_) vkDestroyImageView(device_, depthView_, nullptr);
    if (depthImage_) vkDestroyImage(device_, depthImage_, nullptr);
    if (depthMemory_) vkFreeMemory(device_, depthMemory_, nullptr);
    depthView_ = VK_NULL_HANDLE; depthImage_ = VK_NULL_HANDLE; depthMemory_ = VK_NULL_HANDLE;

    for (auto s : renderDoneSems_) {
        if (s) vkDestroySemaphore(device_, s, nullptr);
    }
    renderDoneSems_.clear();
    for (auto v : swapViews_) vkDestroyImageView(device_, v, nullptr);
    swapViews_.clear();
    if (swapchain_) vkDestroySwapchainKHR(device_, swapchain_, nullptr);
    swapchain_ = VK_NULL_HANDLE;
}

bool VulkanContext::recreateSwapchain() {
    while (window_ && (window_->width() == 0 || window_->height() == 0)) {
        if (window_->shouldClose()) return false;
        window_->waitEvent();
    }
    if (window_ && window_->shouldClose()) return false;
    vkDeviceWaitIdle(device_);
    cleanupSwapchain();
    if (!createSwapchain()) return false;
    if (!createDepthResources()) return false;
    if (!createHdrResources()) return false;
    if (!createFramebuffers()) return false;
    ++swapchainGen_;
    return true;
}

bool VulkanContext::beginFrameCommands(uint32_t& outImageIndex, VkCommandBuffer& outCmd) {
    if (swapchain_ == VK_NULL_HANDLE || framebuffers_.empty()) {
        recreateSwapchain();
        return false;
    }
    if (vkWaitForFences(device_, 1, &inFlightFences_[currentFrame_], VK_TRUE, UINT64_MAX) != VK_SUCCESS) {
        return false;
    }
    // RFE 0.6.9: Stall-free GPU timestamp readback from the now-completed previous use of this frame slot!
    readBackTimestamps(currentFrame_);
    VkResult res = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX, imageAvailSems_[currentFrame_], VK_NULL_HANDLE, &outImageIndex);
    if (res == VK_ERROR_OUT_OF_DATE_KHR) {
        recreateSwapchain();
        return false;
    }
    if (res != VK_SUCCESS && res != VK_SUBOPTIMAL_KHR) {
        return false;
    }
    if (outImageIndex >= framebuffers_.size()) {
        recreateSwapchain();
        if (imageAvailSems_[currentFrame_]) {
            vkDestroySemaphore(device_, imageAvailSems_[currentFrame_], nullptr);
            imageAvailSems_[currentFrame_] = VK_NULL_HANDLE;
        }
        VkSemaphoreCreateInfo sci{};
        sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        vkCreateSemaphore(device_, &sci, nullptr, &imageAvailSems_[currentFrame_]);
        return false;
    }
    vkResetFences(device_, 1, &inFlightFences_[currentFrame_]);

    outCmd = commandBuffers_[currentFrame_];
    vkResetCommandBuffer(outCmd, 0);

    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    vkBeginCommandBuffer(outCmd, &bi);
    if (timestampsSupported_ && timestampPools_[currentFrame_]) {
        vkCmdResetQueryPool(outCmd, timestampPools_[currentFrame_], 0, kTimestampQueriesPerFrame);
        cmdWriteTimestamp(outCmd, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, timestampPools_[currentFrame_], 0);
    }
    return true;
}

void VulkanContext::beginCloudPass(VkCommandBuffer cmd, int pingPongIdx) {
    VkRenderPassBeginInfo rpbi{};
    rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpbi.renderPass = bloomRenderPass_;
    rpbi.framebuffer = cloudFramebuffers_[pingPongIdx & 1];
    rpbi.renderArea.offset = {0, 0};
    rpbi.renderArea.extent = bloomExtent_;
    rpbi.clearValueCount = 0;
    vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);

    VkViewport vp{};
    vp.x = 0.0f;
    vp.y = 0.0f;
    vp.width = static_cast<float>(bloomExtent_.width);
    vp.height = static_cast<float>(bloomExtent_.height);
    vp.minDepth = 0.0f;
    vp.maxDepth = 1.0f;
    vkCmdSetViewport(cmd, 0, 1, &vp);

    VkRect2D sc{{0, 0}, bloomExtent_};
    vkCmdSetScissor(cmd, 0, 1, &sc);
}

void VulkanContext::beginScenePass(VkCommandBuffer cmd) {
    VkClearValue clears[2]{};
    clears[0].color = {{0.01f, 0.02f, 0.05f, 1.0f}};
    clears[1].depthStencil = {1.0f, 0};

    VkRenderPassBeginInfo rpbi{};
    rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpbi.renderPass = hdrRenderPass_;
    rpbi.framebuffer = hdrFramebuffer_;
    rpbi.renderArea.offset = {0, 0};
    rpbi.renderArea.extent = swapExtent_;
    rpbi.clearValueCount = 2;
    rpbi.pClearValues = clears;
    vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);

    // Negative viewport height -> standard Y-up GLM projection without flipping winding
    VkViewport vp{};
    vp.x = 0.0f;
    vp.y = static_cast<float>(swapExtent_.height);
    vp.width = static_cast<float>(swapExtent_.width);
    vp.height = -static_cast<float>(swapExtent_.height);
    vp.minDepth = 0.0f;
    vp.maxDepth = 1.0f;
    vkCmdSetViewport(cmd, 0, 1, &vp);

    VkRect2D sc{{0, 0}, swapExtent_};
    vkCmdSetScissor(cmd, 0, 1, &sc);
}

bool VulkanContext::beginFrame(uint32_t& outImageIndex, VkCommandBuffer& outCmd) {
    if (!beginFrameCommands(outImageIndex, outCmd)) return false;
    beginScenePass(outCmd);
    return true;
}

void VulkanContext::beginBloomPass(VkCommandBuffer cmd, int pingPongIdx) {
    vkCmdEndRenderPass(cmd);
    VkRenderPassBeginInfo rpbi{};
    rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpbi.renderPass = bloomRenderPass_;
    rpbi.framebuffer = bloomFramebuffers_[pingPongIdx & 1];
    rpbi.renderArea.offset = {0, 0};
    rpbi.renderArea.extent = bloomExtent_;
    rpbi.clearValueCount = 0;
    vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);

    VkViewport vp{};
    vp.x = 0.0f;
    vp.y = 0.0f;
    vp.width = static_cast<float>(bloomExtent_.width);
    vp.height = static_cast<float>(bloomExtent_.height);
    vp.minDepth = 0.0f;
    vp.maxDepth = 1.0f;
    vkCmdSetViewport(cmd, 0, 1, &vp);

    VkRect2D sc{{0, 0}, bloomExtent_};
    vkCmdSetScissor(cmd, 0, 1, &sc);
}

void VulkanContext::beginPresentPass(VkCommandBuffer cmd, uint32_t imageIndex) {
    vkCmdEndRenderPass(cmd);
    VkClearValue clears[2]{};
    clears[0].color = {{0.0f, 0.0f, 0.0f, 1.0f}};
    clears[1].depthStencil = {1.0f, 0};

    VkRenderPassBeginInfo rpbi{};
    rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpbi.renderPass = renderPass_;
    rpbi.framebuffer = framebuffers_[imageIndex];
    rpbi.renderArea.offset = {0, 0};
    rpbi.renderArea.extent = swapExtent_;
    rpbi.clearValueCount = 2;
    rpbi.pClearValues = clears;
    vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);

    // Negative viewport height keeps HudRenderer coordinates 100% consistent
    VkViewport vp{};
    vp.x = 0.0f;
    vp.y = static_cast<float>(swapExtent_.height);
    vp.width = static_cast<float>(swapExtent_.width);
    vp.height = -static_cast<float>(swapExtent_.height);
    vp.minDepth = 0.0f;
    vp.maxDepth = 1.0f;
    vkCmdSetViewport(cmd, 0, 1, &vp);

    VkRect2D sc{{0, 0}, swapExtent_};
    vkCmdSetScissor(cmd, 0, 1, &sc);
}

void VulkanContext::endFrame(uint32_t imageIndex) {
    VkCommandBuffer cmd = commandBuffers_[currentFrame_];
    vkCmdEndRenderPass(cmd);
    if (timestampsSupported_ && timestampPools_[currentFrame_]) {
        cmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, timestampPools_[currentFrame_], 1);
        timestampPoolRecorded_[currentFrame_] = true;
    }
    vkEndCommandBuffer(cmd);

    VkResult submitRes = VK_SUCCESS;
    if (sync2Enabled_ && pfnQueueSubmit2_) {
        VkSemaphoreSubmitInfo waitInfo{};
        waitInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
        waitInfo.semaphore = imageAvailSems_[currentFrame_];
        waitInfo.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;

        VkCommandBufferSubmitInfo cmdInfo{};
        cmdInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
        cmdInfo.commandBuffer = cmd;

        VkSemaphoreSubmitInfo sigInfo{};
        sigInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
        sigInfo.semaphore = renderDoneSems_[imageIndex];
        sigInfo.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;

        VkSubmitInfo2 si2{};
        si2.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
        si2.waitSemaphoreInfoCount = 1;
        si2.pWaitSemaphoreInfos = &waitInfo;
        si2.commandBufferInfoCount = 1;
        si2.pCommandBufferInfos = &cmdInfo;
        si2.signalSemaphoreInfoCount = 1;
        si2.pSignalSemaphoreInfos = &sigInfo;
        submitRes = pfnQueueSubmit2_(graphicsQueue_, 1, &si2, inFlightFences_[currentFrame_]);
    } else {
        VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &imageAvailSems_[currentFrame_];
        si.pWaitDstStageMask = &waitStage;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd;
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &renderDoneSems_[imageIndex];
        submitRes = vkQueueSubmit(graphicsQueue_, 1, &si, inFlightFences_[currentFrame_]);
    }

    if (submitRes != VK_SUCCESS) {
        RFE_LOG("Vulkan", "Queue submit failed in endFrame (VkResult=%d)", static_cast<int>(submitRes));
        if (inFlightFences_[currentFrame_]) {
            vkDestroyFence(device_, inFlightFences_[currentFrame_], nullptr);
            inFlightFences_[currentFrame_] = VK_NULL_HANDLE;
        }
        VkFenceCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        vkCreateFence(device_, &fci, nullptr, &inFlightFences_[currentFrame_]);
        timestampPoolRecorded_[currentFrame_] = false;
        pendingScreenshotPath_.clear();
        currentFrame_ = (currentFrame_ + 1) % kMaxFramesInFlight;
        return;
    }

    // RFE 0.9.3: Spec-compliant swapchain PNG capture after render pass completion and before present
    if (!pendingScreenshotPath_.empty()) {
        if (vkWaitForFences(device_, 1, &inFlightFences_[currentFrame_], VK_TRUE, UINT64_MAX) == VK_SUCCESS) {
            lastScreenshotOk_ = captureSwapchainPng(imageIndex, pendingScreenshotPath_, pendingScreenshot4K_);
        } else {
            lastScreenshotOk_ = false;
        }
        lastScreenshotPath_ = pendingScreenshotPath_;
        pendingScreenshotPath_.clear();
    }

    VkPresentInfoKHR pi{};
    pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &renderDoneSems_[imageIndex];
    pi.swapchainCount = 1;
    pi.pSwapchains = &swapchain_;
    pi.pImageIndices = &imageIndex;

    VkResult res = vkQueuePresentKHR(presentQueue_, &pi);
    if (res == VK_ERROR_OUT_OF_DATE_KHR || res == VK_SUBOPTIMAL_KHR || framebufferResized_) {
        framebufferResized_ = false;
        recreateSwapchain();
    }
    currentFrame_ = (currentFrame_ + 1) % kMaxFramesInFlight;
}

uint32_t VulkanContext::findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags props) const {
    VkPhysicalDeviceMemoryProperties memProps;
    vkGetPhysicalDeviceMemoryProperties(physDevice_, &memProps);
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        if ((typeFilter & (1u << i)) && (memProps.memoryTypes[i].propertyFlags & props) == props) {
            return i;
        }
    }
    return UINT32_MAX;
}

bool VulkanContext::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props, Buffer& outBuf) const {
    outBuf = {};
    if (size == 0) return false;
    VkBufferCreateInfo bci{};
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = size;
    bci.usage = usage;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(device_, &bci, nullptr, &outBuf.handle) != VK_SUCCESS) return false;

    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(device_, outBuf.handle, &req);

    uint32_t memType = findMemoryType(req.memoryTypeBits, props);
    if (memType == UINT32_MAX) {
        destroyBuffer(outBuf);
        return false;
    }

    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = memType;
    if (vkAllocateMemory(device_, &ai, nullptr, &outBuf.memory) != VK_SUCCESS) {
        destroyBuffer(outBuf);
        return false;
    }
    if (vkBindBufferMemory(device_, outBuf.handle, outBuf.memory, 0) != VK_SUCCESS) {
        destroyBuffer(outBuf);
        return false;
    }
    outBuf.size = size;
    return true;
}

void VulkanContext::destroyBuffer(Buffer& buf) const {
    if (buf.handle) vkDestroyBuffer(device_, buf.handle, nullptr);
    if (buf.memory) vkFreeMemory(device_, buf.memory, nullptr);
    buf = {};
}

VkCommandBuffer VulkanContext::beginSingleTimeCommands() const {
    if (commandPool_ == VK_NULL_HANDLE) {
        std::cerr << "[RFE] FATAL: beginSingleTimeCommands called before commandPool_ was created!\n";
        return VK_NULL_HANDLE;
    }
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandPool = commandPool_;
    ai.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (vkAllocateCommandBuffers(device_, &ai, &cmd) != VK_SUCCESS || cmd == VK_NULL_HANDLE) {
        std::cerr << "[RFE] vkAllocateCommandBuffers failed in beginSingleTimeCommands\n";
        return VK_NULL_HANDLE;
    }
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &bi);
    return cmd;
}

void VulkanContext::endSingleTimeCommands(VkCommandBuffer cmd) const {
    if (cmd == VK_NULL_HANDLE) return;
    vkEndCommandBuffer(cmd);
    if (sync2Enabled_ && pfnQueueSubmit2_) {
        VkCommandBufferSubmitInfo cmdInfo{};
        cmdInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
        cmdInfo.commandBuffer = cmd;
        VkSubmitInfo2 si2{};
        si2.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
        si2.commandBufferInfoCount = 1;
        si2.pCommandBufferInfos = &cmdInfo;
        pfnQueueSubmit2_(graphicsQueue_, 1, &si2, VK_NULL_HANDLE);
    } else {
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd;
        vkQueueSubmit(graphicsQueue_, 1, &si, VK_NULL_HANDLE);
    }
    vkQueueWaitIdle(graphicsQueue_);
    vkFreeCommandBuffers(device_, commandPool_, 1, &cmd);
}

bool VulkanContext::uploadDeviceBuffer(const void* data, VkDeviceSize size, VkBufferUsageFlags usage, Buffer& outBuf) const {
    if (!data || size == 0) return false;
    Buffer staging;
    if (!createBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, staging)) {
        return false;
    }
    void* mapped = nullptr;
    if (vkMapMemory(device_, staging.memory, 0, size, 0, &mapped) != VK_SUCCESS || !mapped) {
        destroyBuffer(staging);
        return false;
    }
    std::memcpy(mapped, data, static_cast<size_t>(size));
    vkUnmapMemory(device_, staging.memory);

    if (!createBuffer(size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, outBuf)) {
        destroyBuffer(staging);
        return false;
    }

    VkCommandBuffer cmd = beginSingleTimeCommands();
    if (cmd == VK_NULL_HANDLE) {
        destroyBuffer(staging);
        destroyBuffer(outBuf);
        return false;
    }
    VkBufferCopy copy{0, 0, size};
    vkCmdCopyBuffer(cmd, staging.handle, outBuf.handle, 1, &copy);
    endSingleTimeCommands(cmd);
    destroyBuffer(staging);
    return true;
}

bool VulkanContext::createTexture2D(uint32_t w, uint32_t h, const void* rgbaData, Texture2D& outTex) const {
    if (w == 0 || h == 0) return false;
    outTex = {};
    outTex.width = w;
    outTex.height = h;
    outTex.format = VK_FORMAT_R8G8B8A8_UNORM;

    VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.extent = {w, h, 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.format = VK_FORMAT_R8G8B8A8_UNORM;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    ici.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (vkCreateImage(device_, &ici, nullptr, &outTex.image) != VK_SUCCESS) {
        destroyTexture2D(outTex);
        return false;
    }

    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device_, outTex.image, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ai.memoryTypeIndex == UINT32_MAX || vkAllocateMemory(device_, &ai, nullptr, &outTex.memory) != VK_SUCCESS) {
        destroyTexture2D(outTex);
        return false;
    }
    if (vkBindImageMemory(device_, outTex.image, outTex.memory, 0) != VK_SUCCESS) {
        destroyTexture2D(outTex);
        return false;
    }
    outTex.vramBytes = req.size;
    trackedVramBytes_.fetch_add(req.size, std::memory_order_relaxed);

    VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vci.image = outTex.image;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = VK_FORMAT_R8G8B8A8_UNORM;
    vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vci.subresourceRange.levelCount = 1;
    vci.subresourceRange.layerCount = 1;
    if (vkCreateImageView(device_, &vci, nullptr, &outTex.view) != VK_SUCCESS) {
        destroyTexture2D(outTex);
        return false;
    }

    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (vkCreateSampler(device_, &sci, nullptr, &outTex.sampler) != VK_SUCCESS) {
        destroyTexture2D(outTex);
        return false;
    }

    if (rgbaData) {
        updateTexture2D(outTex, w, h, rgbaData);
    } else {
        VkCommandBuffer cmd = beginSingleTimeCommands();
        if (cmd == VK_NULL_HANDLE) {
            destroyTexture2D(outTex);
            return false;
        }
        cmdImageBarrier(cmd, outTex.image,
                        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE,
                        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
        endSingleTimeCommands(cmd);
    }
    return true;
}

bool VulkanContext::createTexture2D_Mipmapped(uint32_t w, uint32_t h, const void* rgbaData, bool repeatWrap, Texture2D& outTex) const {
    if (w == 0 || h == 0 || !rgbaData) return false;
    outTex = {};
    outTex.width = w;
    outTex.height = h;
    outTex.format = VK_FORMAT_R8G8B8A8_UNORM;
    uint32_t mipLevels = 1;
    if (gpuInfo_.supportsLinearBlit) {
        uint32_t dim = std::max(w, h);
        while (dim > 1) { dim >>= 1; ++mipLevels; }
    }

    VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.extent = {w, h, 1};
    ici.mipLevels = mipLevels;
    ici.arrayLayers = 1;
    ici.format = VK_FORMAT_R8G8B8A8_UNORM;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    ici.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (vkCreateImage(device_, &ici, nullptr, &outTex.image) != VK_SUCCESS) {
        destroyTexture2D(outTex);
        return false;
    }

    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device_, outTex.image, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ai.memoryTypeIndex == UINT32_MAX || vkAllocateMemory(device_, &ai, nullptr, &outTex.memory) != VK_SUCCESS) {
        destroyTexture2D(outTex);
        return false;
    }
    if (vkBindImageMemory(device_, outTex.image, outTex.memory, 0) != VK_SUCCESS) {
        destroyTexture2D(outTex);
        return false;
    }
    outTex.vramBytes = req.size;
    trackedVramBytes_.fetch_add(req.size, std::memory_order_relaxed);

    // Upload mip 0 via staging buffer and generate full mip chain on GPU
    VkDeviceSize bytes = static_cast<VkDeviceSize>(w) * h * 4;
    Buffer staging;
    if (!createBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, staging)) {
        destroyTexture2D(outTex);
        return false;
    }
    void* mapped = nullptr;
    if (vkMapMemory(device_, staging.memory, 0, bytes, 0, &mapped) != VK_SUCCESS || !mapped) {
        destroyBuffer(staging);
        destroyTexture2D(outTex);
        return false;
    }
    std::memcpy(mapped, rgbaData, static_cast<size_t>(bytes));
    vkUnmapMemory(device_, staging.memory);

    VkCommandBuffer cmd = beginSingleTimeCommands();
    if (cmd == VK_NULL_HANDLE) {
        destroyBuffer(staging);
        destroyTexture2D(outTex);
        return false;
    }
    cmdImageBarrier(cmd, outTex.image,
                    VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                    0, mipLevels);

    VkBufferImageCopy reg{};
    reg.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    reg.imageSubresource.mipLevel = 0;
    reg.imageSubresource.layerCount = 1;
    reg.imageExtent = {w, h, 1};
    vkCmdCopyBufferToImage(cmd, staging.handle, outTex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &reg);

    int32_t mipW = static_cast<int32_t>(w);
    int32_t mipH = static_cast<int32_t>(h);

    for (uint32_t i = 1; i < mipLevels; ++i) {
        cmdImageBarrier(cmd, outTex.image,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                        VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                        VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                        i - 1, 1);

        VkImageBlit blit{};
        blit.srcOffsets[0] = {0, 0, 0};
        blit.srcOffsets[1] = {mipW, mipH, 1};
        blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, i - 1, 0, 1};
        int32_t nextW = mipW > 1 ? mipW / 2 : 1;
        int32_t nextH = mipH > 1 ? mipH / 2 : 1;
        blit.dstOffsets[0] = {0, 0, 0};
        blit.dstOffsets[1] = {nextW, nextH, 1};
        blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, i, 0, 1};
        vkCmdBlitImage(cmd,
                       outTex.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       outTex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       1, &blit, VK_FILTER_LINEAR);

        cmdImageBarrier(cmd, outTex.image,
                        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT,
                        i - 1, 1);
        mipW = nextW;
        mipH = nextH;
    }

    cmdImageBarrier(cmd, outTex.image,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT,
                    mipLevels - 1, 1);
    endSingleTimeCommands(cmd);
    destroyBuffer(staging);

    VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vci.image = outTex.image;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = VK_FORMAT_R8G8B8A8_UNORM;
    vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vci.subresourceRange.levelCount = mipLevels;
    vci.subresourceRange.layerCount = 1;
    if (vkCreateImageView(device_, &vci, nullptr, &outTex.view) != VK_SUCCESS) {
        destroyTexture2D(outTex);
        return false;
    }

    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(physDevice_, &props);
    VkPhysicalDeviceFeatures supported{};
    vkGetPhysicalDeviceFeatures(physDevice_, &supported);

    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    VkSamplerAddressMode mode = repeatWrap ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeU = mode;
    sci.addressModeV = mode;
    sci.addressModeW = mode;
    sci.minLod = 0.0f;
    sci.maxLod = static_cast<float>(mipLevels);
    sci.anisotropyEnable = supported.samplerAnisotropy ? VK_TRUE : VK_FALSE;
    sci.maxAnisotropy = supported.samplerAnisotropy ? std::min(16.0f, props.limits.maxSamplerAnisotropy) : 1.0f;
    if (vkCreateSampler(device_, &sci, nullptr, &outTex.sampler) != VK_SUCCESS) {
        destroyTexture2D(outTex);
        return false;
    }

    return true;
}

bool VulkanContext::createTexture2D_Compressed(uint32_t w, uint32_t h, VkFormat format,
                                               const std::vector<CompressedMip>& mips,
                                               bool repeatWrap, Texture2D& outTex) const {
    if (w == 0 || h == 0 || mips.empty()) return false;
    outTex = {};
    outTex.width = w;
    outTex.height = h;
    outTex.format = format;
    uint32_t mipLevels = static_cast<uint32_t>(mips.size());

    VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.extent = {w, h, 1};
    ici.mipLevels = mipLevels;
    ici.arrayLayers = 1;
    ici.format = format;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    ici.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (vkCreateImage(device_, &ici, nullptr, &outTex.image) != VK_SUCCESS) {
        destroyTexture2D(outTex);
        return false;
    }

    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(device_, outTex.image, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ai.memoryTypeIndex == UINT32_MAX || vkAllocateMemory(device_, &ai, nullptr, &outTex.memory) != VK_SUCCESS) {
        destroyTexture2D(outTex);
        return false;
    }
    if (vkBindImageMemory(device_, outTex.image, outTex.memory, 0) != VK_SUCCESS) {
        destroyTexture2D(outTex);
        return false;
    }
    outTex.vramBytes = req.size;
    trackedVramBytes_.fetch_add(req.size, std::memory_order_relaxed);

    // Pack all pre-compressed BC7 mip levels into a single 16-byte aligned staging buffer
    VkDeviceSize totalBytes = 0;
    std::vector<VkBufferImageCopy> regions;
    regions.reserve(mipLevels);
    for (uint32_t lvl = 0; lvl < mipLevels; ++lvl) {
        totalBytes = (totalBytes + 15ULL) & ~15ULL;
        VkBufferImageCopy reg{};
        reg.bufferOffset = totalBytes;
        reg.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        reg.imageSubresource.mipLevel = lvl;
        reg.imageSubresource.baseArrayLayer = 0;
        reg.imageSubresource.layerCount = 1;
        reg.imageExtent = {std::max(1u, mips[lvl].width), std::max(1u, mips[lvl].height), 1};
        regions.push_back(reg);
        totalBytes += mips[lvl].data.size();
    }

    Buffer staging{};
    if (!createBuffer(totalBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, staging)) {
        destroyTexture2D(outTex);
        return false;
    }
    void* mapped = nullptr;
    if (vkMapMemory(device_, staging.memory, 0, totalBytes, 0, &mapped) != VK_SUCCESS || !mapped) {
        destroyBuffer(staging);
        destroyTexture2D(outTex);
        return false;
    }
    uint8_t* dstBytes = static_cast<uint8_t*>(mapped);
    for (uint32_t lvl = 0; lvl < mipLevels; ++lvl) {
        std::memcpy(dstBytes + regions[lvl].bufferOffset, mips[lvl].data.data(), mips[lvl].data.size());
    }
    vkUnmapMemory(device_, staging.memory);

    VkCommandBuffer cmd = beginSingleTimeCommands();
    if (cmd == VK_NULL_HANDLE) {
        destroyBuffer(staging);
        destroyTexture2D(outTex);
        return false;
    }
    cmdImageBarrier(cmd, outTex.image,
                    VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                    0, mipLevels);

    vkCmdCopyBufferToImage(cmd, staging.handle, outTex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           static_cast<uint32_t>(regions.size()), regions.data());

    cmdImageBarrier(cmd, outTex.image,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT,
                    0, mipLevels);
    endSingleTimeCommands(cmd);
    destroyBuffer(staging);

    VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vci.image = outTex.image;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = format;
    vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mipLevels, 0, 1};
    if (vkCreateImageView(device_, &vci, nullptr, &outTex.view) != VK_SUCCESS) {
        destroyTexture2D(outTex);
        return false;
    }

    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(physDevice_, &props);
    VkPhysicalDeviceFeatures supported{};
    vkGetPhysicalDeviceFeatures(physDevice_, &supported);

    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    VkSamplerAddressMode mode = repeatWrap ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeU = mode;
    sci.addressModeV = mode;
    sci.addressModeW = mode;
    sci.minLod = 0.0f;
    sci.maxLod = static_cast<float>(mipLevels);
    sci.anisotropyEnable = supported.samplerAnisotropy ? VK_TRUE : VK_FALSE;
    sci.maxAnisotropy = supported.samplerAnisotropy ? std::min(16.0f, props.limits.maxSamplerAnisotropy) : 1.0f;
    if (vkCreateSampler(device_, &sci, nullptr, &outTex.sampler) != VK_SUCCESS) {
        destroyTexture2D(outTex);
        return false;
    }

    return true;
}

bool VulkanContext::createTexture2D_R16(uint32_t w, uint32_t h, const uint16_t* r16Data, Texture2D& outTex) const {
    if (w == 0 || h == 0 || !r16Data) return false;
    outTex = {};
    outTex.width = w;
    outTex.height = h;
    outTex.format = VK_FORMAT_R16_UNORM;

    VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.extent = {w, h, 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.format = VK_FORMAT_R16_UNORM;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    ici.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (vkCreateImage(device_, &ici, nullptr, &outTex.image) != VK_SUCCESS) {
        destroyTexture2D(outTex);
        return false;
    }

    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device_, outTex.image, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ai.memoryTypeIndex == UINT32_MAX || vkAllocateMemory(device_, &ai, nullptr, &outTex.memory) != VK_SUCCESS) {
        destroyTexture2D(outTex);
        return false;
    }
    if (vkBindImageMemory(device_, outTex.image, outTex.memory, 0) != VK_SUCCESS) {
        destroyTexture2D(outTex);
        return false;
    }
    outTex.vramBytes = req.size;
    trackedVramBytes_.fetch_add(req.size, std::memory_order_relaxed);

    VkImageViewCreateInfo vci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vci.image = outTex.image;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = VK_FORMAT_R16_UNORM;
    vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vci.subresourceRange.levelCount = 1;
    vci.subresourceRange.layerCount = 1;
    if (vkCreateImageView(device_, &vci, nullptr, &outTex.view) != VK_SUCCESS) {
        destroyTexture2D(outTex);
        return false;
    }

    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (vkCreateSampler(device_, &sci, nullptr, &outTex.sampler) != VK_SUCCESS) {
        destroyTexture2D(outTex);
        return false;
    }

    VkDeviceSize size = static_cast<VkDeviceSize>(w) * h * sizeof(uint16_t);
    Buffer staging;
    if (!createBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, staging)) {
        destroyTexture2D(outTex);
        return false;
    }
    void* mapped = nullptr;
    if (vkMapMemory(device_, staging.memory, 0, size, 0, &mapped) != VK_SUCCESS || !mapped) {
        destroyBuffer(staging);
        destroyTexture2D(outTex);
        return false;
    }
    std::memcpy(mapped, r16Data, static_cast<size_t>(size));
    vkUnmapMemory(device_, staging.memory);

    VkCommandBuffer cmd = beginSingleTimeCommands();
    if (cmd == VK_NULL_HANDLE) {
        destroyBuffer(staging);
        destroyTexture2D(outTex);
        return false;
    }
    cmdImageBarrier(cmd, outTex.image,
                    VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);

    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {w, h, 1};
    vkCmdCopyBufferToImage(cmd, staging.handle, outTex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    // RFE 0.9.5: DEM R16 heightmap is sampled by BOTH vertex & fragment stages in terrain.slang!
    cmdImageBarrier(cmd, outTex.image,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_2_SHADER_READ_BIT);

    endSingleTimeCommands(cmd);
    destroyBuffer(staging);
    return true;
}

void VulkanContext::updateTexture2D(Texture2D& tex, uint32_t w, uint32_t h, const void* rgbaData) const {
    if (!rgbaData || w == 0 || h == 0) return;
    waitIdle();
    if (w != tex.width || h != tex.height) {
        destroyTexture2D(tex);
        createTexture2D(w, h, rgbaData, tex);
        return;
    }
    VkDeviceSize size = static_cast<VkDeviceSize>(w) * h * 4;
    Buffer staging;
    if (!createBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, staging)) {
        return;
    }
    void* mapped = nullptr;
    if (vkMapMemory(device_, staging.memory, 0, size, 0, &mapped) != VK_SUCCESS || !mapped) {
        destroyBuffer(staging);
        return;
    }
    std::memcpy(mapped, rgbaData, static_cast<size_t>(size));
    vkUnmapMemory(device_, staging.memory);

    VkCommandBuffer cmd = beginSingleTimeCommands();
    if (cmd == VK_NULL_HANDLE) {
        destroyBuffer(staging);
        return;
    }
    cmdImageBarrier(cmd, tex.image,
                    VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);

    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {w, h, 1};
    vkCmdCopyBufferToImage(cmd, staging.handle, tex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    cmdImageBarrier(cmd, tex.image,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);

    endSingleTimeCommands(cmd);
    destroyBuffer(staging);
}

void VulkanContext::destroyTexture2D(Texture2D& tex) const {
    if (tex.vramBytes > 0) {
        uint64_t sub = static_cast<uint64_t>(tex.vramBytes);
        uint64_t cur = trackedVramBytes_.load(std::memory_order_relaxed);
        while (cur > 0) {
            uint64_t next = (cur > sub) ? (cur - sub) : 0ULL;
            if (trackedVramBytes_.compare_exchange_weak(cur, next, std::memory_order_relaxed)) {
                break;
            }
        }
    }
    if (tex.sampler) vkDestroySampler(device_, tex.sampler, nullptr);
    if (tex.view) vkDestroyImageView(device_, tex.view, nullptr);
    if (tex.image) vkDestroyImage(device_, tex.image, nullptr);
    if (tex.memory) vkFreeMemory(device_, tex.memory, nullptr);
    tex = {};
}

VkShaderModule VulkanContext::loadShaderModule(const std::string& spvPath) const {
    std::ifstream file(spvPath, std::ios::ate | std::ios::binary);
    if (!file.is_open()) {
        std::cerr << "[RFE] Failed to open SPIR-V: " << spvPath << "\n";
        return VK_NULL_HANDLE;
    }
    std::streampos pos = file.tellg();
    if (pos <= 0 || (static_cast<size_t>(pos) % 4) != 0) {
        std::cerr << "[RFE] Invalid SPIR-V size: " << spvPath << "\n";
        return VK_NULL_HANDLE;
    }
    size_t sz = static_cast<size_t>(pos);
    std::vector<uint32_t> buf(sz / 4);
    file.seekg(0);
    file.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(sz));
    if (!file.good()) return VK_NULL_HANDLE;

    VkShaderModuleCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = sz;
    ci.pCode = buf.data();
    VkShaderModule mod = VK_NULL_HANDLE;
    if (vkCreateShaderModule(device_, &ci, nullptr, &mod) != VK_SUCCESS) {
        std::cerr << "[RFE] vkCreateShaderModule failed: " << spvPath << "\n";
        return VK_NULL_HANDLE;
    }
    return mod;
}

bool VulkanContext::captureSwapchainPng(uint32_t imageIndex, const std::string& pngPath, bool export4K) const {
    if (!device_ || !swapTransferSrc_ || imageIndex >= swapImages_.size() || pngPath.empty()) {
        RFE_LOG("RFE", "Screenshot capture unavailable (transferSrc=%d, idx=%u)",
                swapTransferSrc_ ? 1 : 0, imageIndex);
        return false;
    }

    const bool isBgra = (swapFormat_ == VK_FORMAT_B8G8R8A8_UNORM ||
                         swapFormat_ == VK_FORMAT_B8G8R8A8_SRGB);
    const bool isRgba = (swapFormat_ == VK_FORMAT_R8G8B8A8_UNORM ||
                         swapFormat_ == VK_FORMAT_R8G8B8A8_SRGB);
    if (!isBgra && !isRgba) {
        RFE_LOG("RFE", "Screenshot capture unsupported for swapchain format %d", static_cast<int>(swapFormat_));
        return false;
    }

    const uint32_t w = swapExtent_.width;
    const uint32_t h = swapExtent_.height;
    if (w == 0 || h == 0) return false;

    const VkDeviceSize byteSize = static_cast<VkDeviceSize>(w) * h * 4;
    Buffer staging{};
    if (!createBuffer(byteSize, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                      staging)) {
        RFE_LOG("RFE", "Screenshot staging buffer allocation failed");
        return false;
    }

    VkCommandBuffer cmd = beginSingleTimeCommands();
    if (cmd == VK_NULL_HANDLE) {
        destroyBuffer(staging);
        return false;
    }
    cmdImageBarrier(cmd, swapImages_[imageIndex],
                    VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);

    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {w, h, 1};
    vkCmdCopyImageToBuffer(cmd, swapImages_[imageIndex], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           staging.handle, 1, &region);

    cmdImageBarrier(cmd, swapImages_[imageIndex],
                    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                    VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, VK_ACCESS_2_NONE);

    endSingleTimeCommands(cmd);

    void* mapped = nullptr;
    if (vkMapMemory(device_, staging.memory, 0, byteSize, 0, &mapped) != VK_SUCCESS || !mapped) {
        destroyBuffer(staging);
        return false;
    }

    const uint8_t* src = static_cast<const uint8_t*>(mapped);
    std::vector<uint8_t> rgb(static_cast<size_t>(w) * h * 3);
    const size_t pxCount = static_cast<size_t>(w) * h;
    for (size_t i = 0; i < pxCount; ++i) {
        const size_t s = i * 4;
        const size_t d = i * 3;
        if (isBgra) {
            rgb[d + 0] = src[s + 2];
            rgb[d + 1] = src[s + 1];
            rgb[d + 2] = src[s + 0];
        } else {
            rgb[d + 0] = src[s + 0];
            rgb[d + 1] = src[s + 1];
            rgb[d + 2] = src[s + 2];
        }
    }

    vkUnmapMemory(device_, staging.memory);
    destroyBuffer(staging);

    int outW = static_cast<int>(w);
    int outH = static_cast<int>(h);
    const uint8_t* writePtr = rgb.data();
    std::vector<uint8_t> rgb4K;

    if (export4K && w < 3840) {
        outW = 3840;
        outH = std::max(1, static_cast<int>(std::lround(3840.0 * static_cast<double>(h) / static_cast<double>(w))));
        rgb4K.resize(static_cast<size_t>(outW) * outH * 3);
        if (stbir_resize_uint8_srgb(rgb.data(), static_cast<int>(w), static_cast<int>(h), static_cast<int>(w * 3),
                                    rgb4K.data(), outW, outH, outW * 3, STBIR_RGB)) {
            writePtr = rgb4K.data();
        } else {
            outW = static_cast<int>(w);
            outH = static_cast<int>(h);
        }
    }

    std::error_code ec;
    std::filesystem::path p(pngPath);
    if (p.has_parent_path()) {
        std::filesystem::create_directories(p.parent_path(), ec);
    }

    stbi_write_png_compression_level = 6;
    const int ok = stbi_write_png(pngPath.c_str(), outW, outH, 3, writePtr, outW * 3);
    if (ok != 0) {
        RFE_LOG("RFE", "Saved lossless PNG screenshot (%dx%d -> %s)", outW, outH, pngPath.c_str());
    } else {
        RFE_LOG("RFE", "Failed to write PNG screenshot: %s", pngPath.c_str());
    }
    return ok != 0;
}

} // namespace rfe

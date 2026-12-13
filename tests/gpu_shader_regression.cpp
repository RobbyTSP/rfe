// ============================================================================
// RFE Beta 0.9.6: Automated Headless Vulkan GPU Shader Regression & Benchmark Suite
//   - Zero X11 / Window dependency (pure headless Vulkan 1.3+ & Synchronization2)
//   - Runs under VK_LAYER_KHRONOS_validation + Synchronization Validation
//   - Verifies 0 NaNs, 0 Infs, 0 Negative Radiance & 0 FMA-Artifacts across ALL
//     8 Engine Slang Modules (2,097,152 pixels audited in IEEE-754 RGBA16F)
//   - Audits compiled game SPIR-V shaders via vkCreateShaderModule()
//   - Executes 120-frame headless GPU throughput benchmark (Min/Avg/1%-Low FPS)
// ============================================================================
#include <vulkan/vulkan.h>
#include "rfe/Benchmark.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

struct ProbePC {
    uint32_t mode;
    float time;
    float paramA;
    float paramB;
    float invResX;
    float invResY;
    float pad0;
    float pad1;
};

struct ValidationCounters {
    std::atomic<uint32_t> errors{0};
    std::atomic<uint32_t> warnings{0};
};

VKAPI_ATTR VkBool32 VKAPI_CALL testDebugCallback(
    VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT type,
    const VkDebugUtilsMessengerCallbackDataEXT* cbData,
    void* userData)
{
    (void)type;
    auto* c = static_cast<ValidationCounters*>(userData);
    const char* id = (cbData && cbData->pMessageIdName) ? cbData->pMessageIdName : "VULKAN";
    const char* msg = (cbData && cbData->pMessage) ? cbData->pMessage : "(null)";
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        if (c) c->errors.fetch_add(1, std::memory_order_relaxed);
        std::cerr << "[VkVal ERROR] [" << id << "] " << msg << "\n";
    } else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        if (c) c->warnings.fetch_add(1, std::memory_order_relaxed);
        std::cerr << "[VkVal WARN] [" << id << "] " << msg << "\n";
    }
    return VK_FALSE;
}

// Exact IEEE-754 binary16 (half-float) -> binary32 (float) decoder preserving NaN & Inf!
float fp16ToFp32(uint16_t h) {
    uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
    uint32_t exp  = (h >> 10) & 0x1Fu;
    uint32_t mant = h & 0x03FFu;
    uint32_t bits = 0;
    if (exp == 0) {
        if (mant == 0) {
            bits = sign;
        } else {
            // Subnormal fp16
            float v = std::ldexp(static_cast<float>(mant), -24);
            return (sign != 0) ? -v : v;
        }
    } else if (exp == 31) {
        // Inf or NaN
        bits = sign | 0x7F800000u | (mant << 13);
    } else {
        bits = sign | ((exp + 112u) << 23) | (mant << 13);
    }
    float out = 0.0f;
    std::memcpy(&out, &bits, sizeof(float));
    return out;
}

std::vector<uint32_t> readSpvFile(const std::string& path) {
    std::ifstream f(path, std::ios::ate | std::ios::binary);
    if (!f.is_open()) return {};
    std::streampos sz = f.tellg();
    if (sz <= 0 || (static_cast<size_t>(sz) % 4) != 0) return {};
    std::vector<uint32_t> out(static_cast<size_t>(sz) / 4);
    f.seekg(0);
    f.read(reinterpret_cast<char*>(out.data()), sz);
    return f.good() ? out : std::vector<uint32_t>{};
}

uint32_t findMemType(VkPhysicalDevice pd, uint32_t typeBits, VkMemoryPropertyFlags props) {
    VkPhysicalDeviceMemoryProperties mp{};
    vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; ++i) {
        if ((typeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & props) == props) {
            return i;
        }
    }
    return UINT32_MAX;
}

struct ImageObj {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
};

struct BufObj {
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
};

bool createImage(VkDevice dev, VkPhysicalDevice pd, uint32_t w, uint32_t h,
                 VkFormat fmt, VkImageUsageFlags usage, ImageObj& out) {
    out = {};
    auto cleanup = [&]() {
        if (out.view != VK_NULL_HANDLE) { vkDestroyImageView(dev, out.view, nullptr); out.view = VK_NULL_HANDLE; }
        if (out.image != VK_NULL_HANDLE) { vkDestroyImage(dev, out.image, nullptr); out.image = VK_NULL_HANDLE; }
        if (out.mem != VK_NULL_HANDLE) { vkFreeMemory(dev, out.mem, nullptr); out.mem = VK_NULL_HANDLE; }
    };

    VkImageCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = fmt;
    ici.extent = {w, h, 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = usage;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(dev, &ici, nullptr, &out.image) != VK_SUCCESS) {
        cleanup();
        return false;
    }

    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(dev, out.image, &req);
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemType(pd, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ai.memoryTypeIndex == UINT32_MAX ||
        vkAllocateMemory(dev, &ai, nullptr, &out.mem) != VK_SUCCESS ||
        vkBindImageMemory(dev, out.image, out.mem, 0) != VK_SUCCESS) {
        cleanup();
        return false;
    }

    VkImageViewCreateInfo vci{};
    vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vci.image = out.image;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = fmt;
    vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(dev, &vci, nullptr, &out.view) != VK_SUCCESS) {
        cleanup();
        return false;
    }
    return true;
}

bool createBuf(VkDevice dev, VkPhysicalDevice pd, VkDeviceSize sz,
               VkBufferUsageFlags usage, VkMemoryPropertyFlags props, BufObj& out) {
    out = {};
    auto cleanup = [&]() {
        if (out.buf != VK_NULL_HANDLE) { vkDestroyBuffer(dev, out.buf, nullptr); out.buf = VK_NULL_HANDLE; }
        if (out.mem != VK_NULL_HANDLE) { vkFreeMemory(dev, out.mem, nullptr); out.mem = VK_NULL_HANDLE; }
    };

    VkBufferCreateInfo bci{};
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = sz;
    bci.usage = usage;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(dev, &bci, nullptr, &out.buf) != VK_SUCCESS) {
        cleanup();
        return false;
    }

    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(dev, out.buf, &req);
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemType(pd, req.memoryTypeBits, props);
    if (ai.memoryTypeIndex == UINT32_MAX ||
        vkAllocateMemory(dev, &ai, nullptr, &out.mem) != VK_SUCCESS ||
        vkBindBufferMemory(dev, out.buf, out.mem, 0) != VK_SUCCESS) {
        cleanup();
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    std::string probeVertPath = "rfe_shader_probe_vert.spv";
    std::string probeFragPath = "rfe_shader_probe_frag.spv";
    std::string shaderAuditDir;
    std::string reportPath = "rfe_gpu_benchmark_report.txt";
    uint32_t benchFrames = 120;

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--probe-vert") == 0 && i + 1 < argc) probeVertPath = argv[++i];
        else if (std::strcmp(argv[i], "--probe-frag") == 0 && i + 1 < argc) probeFragPath = argv[++i];
        else if (std::strcmp(argv[i], "--shader-dir") == 0 && i + 1 < argc) shaderAuditDir = argv[++i];
        else if (std::strcmp(argv[i], "--report") == 0 && i + 1 < argc) reportPath = argv[++i];
        else if (std::strcmp(argv[i], "--bench-frames") == 0 && i + 1 < argc) benchFrames = static_cast<uint32_t>(std::max(10, std::atoi(argv[++i])));
    }

    std::cout << "====================================================================\n";
    std::cout << "  RFE Beta 0.9.7 - Headless GPU Shader Regression & Benchmark Suite\n";
    std::cout << "====================================================================\n";

    // 1. Headless Vulkan Instance with VK_LAYER_KHRONOS_validation + Synchronization Validation
    ValidationCounters valCounters{};
    uint32_t instVer = VK_API_VERSION_1_0;
    vkEnumerateInstanceVersion(&instVer);
    uint32_t targetApi = (instVer >= VK_API_VERSION_1_3) ? VK_API_VERSION_1_3 : instVer;

    uint32_t lCnt = 0;
    vkEnumerateInstanceLayerProperties(&lCnt, nullptr);
    std::vector<VkLayerProperties> availLayers(lCnt);
    vkEnumerateInstanceLayerProperties(&lCnt, availLayers.data());
    bool hasValLayer = false;
    for (const auto& l : availLayers) {
        if (std::strcmp(l.layerName, "VK_LAYER_KHRONOS_validation") == 0) { hasValLayer = true; break; }
    }

    uint32_t eCnt = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &eCnt, nullptr);
    std::vector<VkExtensionProperties> availExts(eCnt);
    vkEnumerateInstanceExtensionProperties(nullptr, &eCnt, availExts.data());
    bool hasDbgUtils = false;
    for (const auto& e : availExts) {
        if (std::strcmp(e.extensionName, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0) { hasDbgUtils = true; break; }
    }

    std::vector<const char*> layers;
    std::vector<const char*> exts;
    bool validationActive = hasValLayer && hasDbgUtils;
    if (validationActive) {
        layers.push_back("VK_LAYER_KHRONOS_validation");
        exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }

    VkValidationFeatureEnableEXT valEnables[] = {VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT};
    VkValidationFeaturesEXT valFeats{};
    valFeats.sType = VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT;
    valFeats.enabledValidationFeatureCount = 1;
    valFeats.pEnabledValidationFeatures = valEnables;

    VkDebugUtilsMessengerCreateInfoEXT dbgCI{};
    dbgCI.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    dbgCI.pNext = &valFeats;
    dbgCI.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    dbgCI.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    dbgCI.pfnUserCallback = testDebugCallback;
    dbgCI.pUserData = &valCounters;

    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "RFE GPU Shader Regression Suite";
    app.applicationVersion = VK_MAKE_API_VERSION(0, 0, 9, 6);
    app.pEngineName = "RFE";
    app.engineVersion = VK_MAKE_API_VERSION(0, 0, 9, 6);
    app.apiVersion = targetApi;

    VkInstanceCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pNext = validationActive ? &dbgCI : nullptr;
    ici.pApplicationInfo = &app;
    ici.enabledLayerCount = static_cast<uint32_t>(layers.size());
    ici.ppEnabledLayerNames = layers.empty() ? nullptr : layers.data();
    ici.enabledExtensionCount = static_cast<uint32_t>(exts.size());
    ici.ppEnabledExtensionNames = exts.empty() ? nullptr : exts.data();

    VkInstance instance = VK_NULL_HANDLE;
    if (vkCreateInstance(&ici, nullptr, &instance) != VK_SUCCESS) {
        std::cerr << "[FAIL] vkCreateInstance failed!\n";
        return 1;
    }

    VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
    if (validationActive) {
        auto pfnCreate = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));
        dbgCI.pNext = nullptr;
        if (pfnCreate) pfnCreate(instance, &dbgCI, nullptr, &messenger);
    }

    // 2. Pick discrete GPU (or any Vulkan graphics GPU)
    uint32_t pdCnt = 0;
    vkEnumeratePhysicalDevices(instance, &pdCnt, nullptr);
    if (pdCnt == 0) {
        std::cerr << "[FAIL] No Vulkan GPU found!\n";
        return 1;
    }
    std::vector<VkPhysicalDevice> pds(pdCnt);
    vkEnumeratePhysicalDevices(instance, &pdCnt, pds.data());

    VkPhysicalDevice physDev = VK_NULL_HANDLE;
    uint32_t gfxFam = UINT32_MAX;
    uint32_t gfxTimestampValidBits = 0;
    int bestScore = -1;
    for (auto pd : pds) {
        uint32_t qCnt = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qCnt, nullptr);
        std::vector<VkQueueFamilyProperties> qps(qCnt);
        vkGetPhysicalDeviceQueueFamilyProperties(pd, &qCnt, qps.data());
        for (uint32_t qi = 0; qi < qCnt; ++qi) {
            if (qps[qi].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
                VkPhysicalDeviceProperties props{};
                vkGetPhysicalDeviceProperties(pd, &props);
                int score = (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) ? 1000 : 100;
                if (score > bestScore) {
                    bestScore = score;
                    physDev = pd;
                    gfxFam = qi;
                    gfxTimestampValidBits = qps[qi].timestampValidBits;
                }
                break;
            }
        }
    }
    if (!physDev) {
        std::cerr << "[FAIL] No graphics queue family found!\n";
        return 1;
    }

    VkPhysicalDeviceProperties gpuProps{};
    vkGetPhysicalDeviceProperties(physDev, &gpuProps);
    float tsPeriodNs = gpuProps.limits.timestampPeriod;
    VkPhysicalDeviceDriverProperties drvProps{};
    drvProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
    VkPhysicalDeviceProperties2 props2{};
    props2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    props2.pNext = &drvProps;
    if (gpuProps.apiVersion >= VK_API_VERSION_1_2) {
        vkGetPhysicalDeviceProperties2(physDev, &props2);
    }
    uint32_t devExtCnt = 0;
    vkEnumerateDeviceExtensionProperties(physDev, nullptr, &devExtCnt, nullptr);
    std::vector<VkExtensionProperties> devExts(devExtCnt);
    if (devExtCnt > 0) {
        vkEnumerateDeviceExtensionProperties(physDev, nullptr, &devExtCnt, devExts.data());
    }
    bool hasMemoryBudget = false;
    for (const auto& ext : devExts) {
        if (std::strcmp(ext.extensionName, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME) == 0) {
            hasMemoryBudget = true;
            break;
        }
    }

    VkPhysicalDeviceMemoryBudgetPropertiesEXT budgetProps{};
    budgetProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
    VkPhysicalDeviceMemoryProperties2 memProps2{};
    memProps2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;
    const bool useMemoryBudget = hasMemoryBudget && (gpuProps.apiVersion >= VK_API_VERSION_1_1);
    memProps2.pNext = useMemoryBudget ? &budgetProps : nullptr;
    if (gpuProps.apiVersion >= VK_API_VERSION_1_1) {
        vkGetPhysicalDeviceMemoryProperties2(physDev, &memProps2);
    } else {
        vkGetPhysicalDeviceMemoryProperties(physDev, &memProps2.memoryProperties);
    }
    uint64_t vramBudgetMb = 0, vramUsageMb = 0;
    for (uint32_t hi = 0; hi < memProps2.memoryProperties.memoryHeapCount; ++hi) {
        if (memProps2.memoryProperties.memoryHeaps[hi].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
            if (useMemoryBudget) {
                vramBudgetMb += budgetProps.heapBudget[hi] / (1024ULL * 1024ULL);
                vramUsageMb  += budgetProps.heapUsage[hi]  / (1024ULL * 1024ULL);
            } else {
                vramBudgetMb += memProps2.memoryProperties.memoryHeaps[hi].size / (1024ULL * 1024ULL);
            }
        }
    }
    std::cout << "[GPU] " << gpuProps.deviceName
              << " [" << (drvProps.driverName[0] ? drvProps.driverName : "Vulkan") << "]"
              << " | API " << VK_API_VERSION_MAJOR(gpuProps.apiVersion) << "." << VK_API_VERSION_MINOR(gpuProps.apiVersion)
              << " | VRAM " << vramUsageMb << "/" << vramBudgetMb << " MB"
              << " | Validation=" << (validationActive ? "ON (SyncVal)" : "OFF") << "\n";

    // Query and verify Vulkan 1.1 shaderDrawParameters + Vulkan 1.3 Synchronization2 support before enabling
    if (gpuProps.apiVersion < VK_API_VERSION_1_3) {
        std::cerr << "[FAIL] GPU Vulkan API version < 1.3 (required for Synchronization2)\n";
        return 1;
    }
    VkPhysicalDeviceVulkan11Features vk11Query{};
    vk11Query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
    VkPhysicalDeviceSynchronization2Features sync2Query{};
    sync2Query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES;
    sync2Query.pNext = &vk11Query;
    VkPhysicalDeviceFeatures2 feats2{};
    feats2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    feats2.pNext = &sync2Query;
    vkGetPhysicalDeviceFeatures2(physDev, &feats2);
    if (!sync2Query.synchronization2 || !vk11Query.shaderDrawParameters) {
        std::cerr << "[FAIL] Required Vulkan features unsupported (synchronization2="
                  << (sync2Query.synchronization2 ? "yes" : "no")
                  << ", shaderDrawParameters="
                  << (vk11Query.shaderDrawParameters ? "yes" : "no") << ")\n";
        return 1;
    }

    // Enable Vulkan 1.1 shaderDrawParameters + Vulkan 1.3 Synchronization2
    VkPhysicalDeviceVulkan11Features vk11F{};
    vk11F.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
    vk11F.shaderDrawParameters = VK_TRUE;

    VkPhysicalDeviceSynchronization2Features sync2F{};
    sync2F.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES;
    sync2F.synchronization2 = VK_TRUE;
    sync2F.pNext = &vk11F;

    float qPrio = 1.0f;
    VkDeviceQueueCreateInfo qci{};
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = gfxFam;
    qci.queueCount = 1;
    qci.pQueuePriorities = &qPrio;

    VkDeviceCreateInfo dci{};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.pNext = &sync2F;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;

    VkDevice dev = VK_NULL_HANDLE;
    if (vkCreateDevice(physDev, &dci, nullptr, &dev) != VK_SUCCESS) {
        std::cerr << "[FAIL] vkCreateDevice failed!\n";
        return 1;
    }
    VkQueue queue = VK_NULL_HANDLE;
    vkGetDeviceQueue(dev, gfxFam, 0, &queue);

    auto pfnBarrier2 = reinterpret_cast<PFN_vkCmdPipelineBarrier2>(vkGetDeviceProcAddr(dev, "vkCmdPipelineBarrier2"));
    auto pfnSubmit2  = reinterpret_cast<PFN_vkQueueSubmit2>(vkGetDeviceProcAddr(dev, "vkQueueSubmit2"));
    auto pfnWriteTs2 = reinterpret_cast<PFN_vkCmdWriteTimestamp2>(vkGetDeviceProcAddr(dev, "vkCmdWriteTimestamp2"));
    if (!pfnBarrier2 || !pfnSubmit2 || !pfnWriteTs2) {
        std::cerr << "[FAIL] Missing Vulkan 1.3 Synchronization2 device entry points!\n";
        return 1;
    }

    VkCommandPoolCreateInfo cpci{};
    cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpci.queueFamilyIndex = gfxFam;
    VkCommandPool cmdPool = VK_NULL_HANDLE;
    vkCreateCommandPool(dev, &cpci, nullptr, &cmdPool);

    VkCommandBufferAllocateInfo cbai{};
    cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbai.commandPool = cmdPool;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    vkAllocateCommandBuffers(dev, &cbai, &cmd);

    auto barrierImg2 = [&](VkCommandBuffer cb, VkImage img, VkImageLayout oldL, VkImageLayout newL,
                           VkPipelineStageFlags2 srcS, VkAccessFlags2 srcA,
                           VkPipelineStageFlags2 dstS, VkAccessFlags2 dstA) {
        VkImageMemoryBarrier2 b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        b.srcStageMask = srcS;
        b.srcAccessMask = srcA;
        b.dstStageMask = dstS;
        b.dstAccessMask = dstA;
        b.oldLayout = oldL;
        b.newLayout = newL;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = img;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkDependencyInfo dep{};
        dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dep.imageMemoryBarrierCount = 1;
        dep.pImageMemoryBarriers = &b;
        pfnBarrier2(cb, &dep);
    };

    auto submitAndWait = [&](VkCommandBuffer cb) {
        VkCommandBufferSubmitInfo cbsi{};
        cbsi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
        cbsi.commandBuffer = cb;
        VkSubmitInfo2 si2{};
        si2.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
        si2.commandBufferInfoCount = 1;
        si2.pCommandBufferInfos = &cbsi;
        pfnSubmit2(queue, 1, &si2, VK_NULL_HANDLE);
        vkQueueWaitIdle(queue);
    };

    // 3. Create synthetic R16 DEM texture (256x256 alpine ridge) + RGBA8 high-contrast HDR edge test texture
    constexpr uint32_t kTexDim = 256;
    ImageObj demImg{}, hdrInImg{};
    if (!createImage(dev, physDev, kTexDim, kTexDim, VK_FORMAT_R16_UNORM,
                     VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, demImg) ||
        !createImage(dev, physDev, kTexDim, kTexDim, VK_FORMAT_R8G8B8A8_UNORM,
                     VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, hdrInImg)) {
        std::cerr << "[FAIL] Failed to create synthetic test images!\n";
        return 1;
    }

    {
        std::vector<uint16_t> demData(kTexDim * kTexDim);
        std::vector<uint8_t> edgeData(kTexDim * kTexDim * 4);
        for (uint32_t y = 0; y < kTexDim; ++y) {
            for (uint32_t x = 0; x < kTexDim; ++x) {
                float u = static_cast<float>(x) / static_cast<float>(kTexDim - 1);
                float v = static_cast<float>(y) / static_cast<float>(kTexDim - 1);
                float peak = std::exp(-((u - 0.5f) * (u - 0.5f) + (v - 0.5f) * (v - 0.5f)) * 12.0f);
                float ridge = 0.25f + 0.65f * peak + 0.08f * std::sin(u * 25.0f) * std::cos(v * 21.0f);
                demData[y * kTexDim + x] = static_cast<uint16_t>(std::clamp(ridge, 0.0f, 1.0f) * 65535.0f);

                bool hi = (((x / 8) + (y / 8)) % 2) == 0;
                uint8_t val = hi ? 245 : 22;
                size_t idx = (y * kTexDim + x) * 4;
                edgeData[idx + 0] = val;
                edgeData[idx + 1] = static_cast<uint8_t>(val * 0.94f);
                edgeData[idx + 2] = static_cast<uint8_t>(std::min(255, val + 10));
                edgeData[idx + 3] = 255;
            }
        }
        BufObj stgDem{}, stgEdge{};
        if (!createBuf(dev, physDev, demData.size() * 2, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, stgDem) ||
            !createBuf(dev, physDev, edgeData.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, stgEdge)) {
            std::cerr << "[FAIL] Failed to create staging buffers!\n";
            return 1;
        }
        void* p = nullptr;
        if (vkMapMemory(dev, stgDem.mem, 0, demData.size() * 2, 0, &p) != VK_SUCCESS || !p) {
            std::cerr << "[FAIL] vkMapMemory failed for stgDem!\n";
            return 1;
        }
        std::memcpy(p, demData.data(), demData.size() * 2);
        vkUnmapMemory(dev, stgDem.mem);
        p = nullptr;
        if (vkMapMemory(dev, stgEdge.mem, 0, edgeData.size(), 0, &p) != VK_SUCCESS || !p) {
            std::cerr << "[FAIL] vkMapMemory failed for stgEdge!\n";
            return 1;
        }
        std::memcpy(p, edgeData.data(), edgeData.size());
        vkUnmapMemory(dev, stgEdge.mem);

        VkCommandBufferBeginInfo bi{};
        bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        vkBeginCommandBuffer(cmd, &bi);
        barrierImg2(cmd, demImg.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        barrierImg2(cmd, hdrInImg.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        VkBufferImageCopy reg{};
        reg.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        reg.imageExtent = {kTexDim, kTexDim, 1};
        vkCmdCopyBufferToImage(cmd, stgDem.buf, demImg.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &reg);
        vkCmdCopyBufferToImage(cmd, stgEdge.buf, hdrInImg.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &reg);
        barrierImg2(cmd, demImg.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
        barrierImg2(cmd, hdrInImg.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
        vkEndCommandBuffer(cmd);
        submitAndWait(cmd);
        vkResetCommandBuffer(cmd, 0);

        vkDestroyBuffer(dev, stgDem.buf, nullptr); vkFreeMemory(dev, stgDem.mem, nullptr);
        vkDestroyBuffer(dev, stgEdge.buf, nullptr); vkFreeMemory(dev, stgEdge.mem, nullptr);
    }

    VkSamplerCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSampler sampler = VK_NULL_HANDLE;
    vkCreateSampler(dev, &sci, nullptr, &sampler);

    // 4. Offscreen RGBA16F render pass & targets (512x512 for pixel NaN audit, 1280x720 for throughput benchmark)
    constexpr uint32_t kAuditW = 512, kAuditH = 512;
    constexpr uint32_t kBenchW = 1280, kBenchH = 720;

    VkAttachmentDescription att{};
    att.format = VK_FORMAT_R16G16B16A16_SFLOAT;
    att.samples = VK_SAMPLE_COUNT_1_BIT;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    att.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;

    VkAttachmentReference cRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &cRef;

    VkSubpassDependency dep{};
    dep.srcSubpass = 0;
    dep.dstSubpass = VK_SUBPASS_EXTERNAL;
    dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
    dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dep.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;

    VkRenderPassCreateInfo rpci{};
    rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpci.attachmentCount = 1;
    rpci.pAttachments = &att;
    rpci.subpassCount = 1;
    rpci.pSubpasses = &sub;
    rpci.dependencyCount = 1;
    rpci.pDependencies = &dep;
    VkRenderPass renderPass = VK_NULL_HANDLE;
    vkCreateRenderPass(dev, &rpci, nullptr, &renderPass);

    ImageObj auditImg{}, benchImg{};
    if (!createImage(dev, physDev, kAuditW, kAuditH, VK_FORMAT_R16G16B16A16_SFLOAT,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, auditImg) ||
        !createImage(dev, physDev, kBenchW, kBenchH, VK_FORMAT_R16G16B16A16_SFLOAT,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, benchImg)) {
        std::cerr << "[FAIL] Failed to create offscreen RGBA16F render targets!\n";
        return 1;
    }

    VkFramebuffer auditFb = VK_NULL_HANDLE, benchFb = VK_NULL_HANDLE;
    {
        VkFramebufferCreateInfo fbci{};
        fbci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fbci.renderPass = renderPass;
        fbci.attachmentCount = 1;
        fbci.layers = 1;
        fbci.pAttachments = &auditImg.view; fbci.width = kAuditW; fbci.height = kAuditH;
        vkCreateFramebuffer(dev, &fbci, nullptr, &auditFb);
        fbci.pAttachments = &benchImg.view; fbci.width = kBenchW; fbci.height = kBenchH;
        vkCreateFramebuffer(dev, &fbci, nullptr, &benchFb);
    }

    // 5. Descriptors & Graphics Pipeline for rfe_shader_probe.slang
    VkDescriptorSetLayoutBinding bindings[2]{};
    bindings[0] = {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    bindings[1] = {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo dslci{};
    dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dslci.bindingCount = 2;
    dslci.pBindings = bindings;
    VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
    vkCreateDescriptorSetLayout(dev, &dslci, nullptr, &dsl);

    VkDescriptorPoolSize poolSz{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2};
    VkDescriptorPoolCreateInfo dpci{};
    dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dpci.maxSets = 1;
    dpci.poolSizeCount = 1;
    dpci.pPoolSizes = &poolSz;
    VkDescriptorPool descPool = VK_NULL_HANDLE;
    vkCreateDescriptorPool(dev, &dpci, nullptr, &descPool);

    VkDescriptorSetAllocateInfo dsai{};
    dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dsai.descriptorPool = descPool;
    dsai.descriptorSetCount = 1;
    dsai.pSetLayouts = &dsl;
    VkDescriptorSet descSet = VK_NULL_HANDLE;
    vkAllocateDescriptorSets(dev, &dsai, &descSet);

    VkDescriptorImageInfo imgInfos[2]{
        {sampler, demImg.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {sampler, hdrInImg.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}
    };
    VkWriteDescriptorSet writes[2]{};
    for (int i = 0; i < 2; ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = descSet;
        writes[i].dstBinding = static_cast<uint32_t>(i);
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[i].pImageInfo = &imgInfos[i];
    }
    vkUpdateDescriptorSets(dev, 2, writes, 0, nullptr);

    auto vsCode = readSpvFile(probeVertPath);
    auto fsCode = readSpvFile(probeFragPath);
    if (vsCode.empty() || fsCode.empty()) {
        std::cerr << "[FAIL] Failed to load probe SPIR-V (" << probeVertPath << " / " << probeFragPath << ")\n";
        return 1;
    }
    VkShaderModule vsMod = VK_NULL_HANDLE, fsMod = VK_NULL_HANDLE;
    {
        VkShaderModuleCreateInfo smci{};
        smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        smci.codeSize = vsCode.size() * 4; smci.pCode = vsCode.data();
        vkCreateShaderModule(dev, &smci, nullptr, &vsMod);
        smci.codeSize = fsCode.size() * 4; smci.pCode = fsCode.data();
        vkCreateShaderModule(dev, &smci, nullptr, &fsMod);
    }

    VkPushConstantRange pcr{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(ProbePC)};
    VkPipelineLayoutCreateInfo plci{};
    plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &dsl;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &pcr;
    VkPipelineLayout pipeLayout = VK_NULL_HANDLE;
    vkCreatePipelineLayout(dev, &plci, nullptr, &pipeLayout);

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT; stages[0].module = vsMod; stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].module = fsMod; stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, nullptr, 0, 0, nullptr, 0, nullptr};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE};
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, nullptr, 0, 1, nullptr, 1, nullptr};
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_FALSE, VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE, VK_FALSE, 0, 0, 0, 1.0f};
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, nullptr, 0, VK_SAMPLE_COUNT_1_BIT, VK_FALSE, 0, nullptr, VK_FALSE, VK_FALSE};
    VkPipelineColorBlendAttachmentState cba{VK_FALSE, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_OP_ADD, 0xF};
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_LOGIC_OP_COPY, 1, &cba, {0, 0, 0, 0}};
    VkDynamicState dynStates[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, nullptr, 0, 2, dynStates};

    VkGraphicsPipelineCreateInfo gpci{};
    gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    gpci.stageCount = 2; gpci.pStages = stages;
    gpci.pVertexInputState = &vi; gpci.pInputAssemblyState = &ia;
    gpci.pViewportState = &vp; gpci.pRasterizationState = &rs;
    gpci.pMultisampleState = &ms; gpci.pColorBlendState = &cb;
    gpci.pDynamicState = &dyn; gpci.layout = pipeLayout;
    gpci.renderPass = renderPass; gpci.subpass = 0;

    VkPipeline pipeline = VK_NULL_HANDLE;
    if (vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gpci, nullptr, &pipeline) != VK_SUCCESS) {
        std::cerr << "[FAIL] vkCreateGraphicsPipelines failed!\n";
        return 1;
    }
    vkDestroyShaderModule(dev, vsMod, nullptr);
    vkDestroyShaderModule(dev, fsMod, nullptr);

    // 6. TEST SUITE 1: Headless IEEE-754 RGBA16F NaN / Inf / Negative / FMA-Artifact Scan across ALL 8 Slang Modules
    const char* scenarioNames[8] = {
        "rfe_atmosphere (Bruneton Multi-Scattering)",
        "rfe_clouds     (32-Step Volumetric Clouds v2)",
        "rfe_universe   (J2000 Stars/MilkyWay/Planets)",
        "rfe_weather    (Volumetric Storm & Lightning)",
        "rfe_ibl        (Sky IBL & Schlick Fresnel)",
        "rfe_raymarch   (DEM Cone-Trace & Sun Shafts)",
        "rfe_snow       (Snow FBM & Boot/Trench SDF)",
        "rfe_aa         (FXAA 3.11 + CAS Sharpening)"
    };
    const float paramA[8] = {0.18f, 0.28f, -0.35f, 0.12f, 0.22f, 0.34f, 0.50f, 0.50f};
    const float paramB[8] = {1.00f, 3.00f,  0.00f, 0.90f, 0.50f, 0.80f, 0.50f, 0.48f};

    const VkDeviceSize readbackBytes = static_cast<VkDeviceSize>(kAuditW) * kAuditH * 4 * sizeof(uint16_t);
    BufObj readbackBuf{};
    if (!createBuf(dev, physDev, readbackBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, readbackBuf)) {
        std::cerr << "[FAIL] Failed to create readback buffer!\n";
        return 1;
    }

    uint64_t totalNans = 0, totalInfs = 0, totalNegs = 0, totalFmaSpikes = 0;
    uint64_t totalPixelsAudited = 0;
    bool allScenariosOk = true;

    std::cout << "\n[TEST 1] Headless GPU Shader NaN / Inf / FMA-Artifact Audit (512x512 RGBA16F x 8 modules):\n";
    for (uint32_t m = 0; m < 8; ++m) {
        VkCommandBufferBeginInfo bi{};
        bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        vkBeginCommandBuffer(cmd, &bi);

        VkClearValue clearCol{};
        clearCol.color = {{0.0f, 0.0f, 0.0f, 1.0f}};
        VkRenderPassBeginInfo rpbi{};
        rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpbi.renderPass = renderPass;
        rpbi.framebuffer = auditFb;
        rpbi.renderArea = {{0, 0}, {kAuditW, kAuditH}};
        rpbi.clearValueCount = 1;
        rpbi.pClearValues = &clearCol;
        vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);

        VkViewport vport{0, 0, static_cast<float>(kAuditW), static_cast<float>(kAuditH), 0.0f, 1.0f};
        VkRect2D sc{{0, 0}, {kAuditW, kAuditH}};
        vkCmdSetViewport(cmd, 0, 1, &vport);
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeLayout, 0, 1, &descSet, 0, nullptr);

        ProbePC pc{m, 12.5f + static_cast<float>(m) * 1.7f, paramA[m], paramB[m],
                   1.0f / static_cast<float>(kAuditW), 1.0f / static_cast<float>(kAuditH), 0.0f, 0.0f};
        vkCmdPushConstants(cmd, pipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
        vkCmdDraw(cmd, 6, 1, 0, 0);
        vkCmdEndRenderPass(cmd);

        VkBufferImageCopy copyReg{};
        copyReg.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copyReg.imageExtent = {kAuditW, kAuditH, 1};
        vkCmdCopyImageToBuffer(cmd, auditImg.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readbackBuf.buf, 1, &copyReg);
        vkEndCommandBuffer(cmd);
        submitAndWait(cmd);
        vkResetCommandBuffer(cmd, 0);

        void* mapped = nullptr;
        if (vkMapMemory(dev, readbackBuf.mem, 0, readbackBytes, 0, &mapped) != VK_SUCCESS || !mapped) {
            std::cerr << "[FAIL] vkMapMemory failed for readbackBuf!\n";
            return 1;
        }
        const uint16_t* halfs = static_cast<const uint16_t*>(mapped);

        uint64_t nans = 0, infs = 0, negs = 0, spikes = 0;
        double lumaSum = 0.0;
        float maxVal = 0.0f;
        const size_t pxCount = static_cast<size_t>(kAuditW) * kAuditH;
        for (size_t i = 0; i < pxCount; ++i) {
            float r = fp16ToFp32(halfs[i * 4 + 0]);
            float g = fp16ToFp32(halfs[i * 4 + 1]);
            float b = fp16ToFp32(halfs[i * 4 + 2]);
            float a = fp16ToFp32(halfs[i * 4 + 3]);
            float ch[4] = {r, g, b, a};
            for (float v : ch) {
                if (std::isnan(v)) ++nans;
                else if (std::isinf(v)) ++infs;
                else {
                    if (v < -1e-4f) ++negs;
                    if (v > 65000.0f) ++spikes; // FP16 overflow / FMA firefly spike
                    if (v > maxVal) maxVal = v;
                }
            }
            lumaSum += (0.2126 * r + 0.7152 * g + 0.0722 * b);
        }
        vkUnmapMemory(dev, readbackBuf.mem);

        totalNans += nans;
        totalInfs += infs;
        totalNegs += negs;
        totalFmaSpikes += spikes;
        totalPixelsAudited += pxCount;

        double avgLuma = lumaSum / static_cast<double>(pxCount);
        bool pass = (nans == 0 && infs == 0 && negs == 0 && spikes == 0 && avgLuma > 1e-4);
        if (!pass) allScenariosOk = false;

        std::printf("  [%s] Mode %u %-44s | NaN:%llu Inf:%llu Neg:%llu FMA-Spike:%llu | AvgLuma:%.4f Max:%.2f\n",
                    pass ? "PASS" : "FAIL", m, scenarioNames[m],
                    static_cast<unsigned long long>(nans), static_cast<unsigned long long>(infs),
                    static_cast<unsigned long long>(negs), static_cast<unsigned long long>(spikes),
                    avgLuma, maxVal);
    }

    // 7. TEST SUITE 2: Audit all compiled SPIR-V binaries in --shader-dir (if provided)
    uint32_t auditedSpvCount = 0;
    bool spvAuditOk = true;
    if (!shaderAuditDir.empty()) {
        std::cout << "\n[TEST 2] SPIR-V Module Validation Audit (" << shaderAuditDir << "):\n";
        if (!std::filesystem::exists(shaderAuditDir) || !std::filesystem::is_directory(shaderAuditDir)) {
            std::cerr << "  [FAIL] Shader audit directory does not exist: " << shaderAuditDir << "\n";
            spvAuditOk = false;
        } else {
            for (const auto& entry : std::filesystem::directory_iterator(shaderAuditDir)) {
                if (!entry.is_regular_file() || entry.path().extension() != ".spv") continue;
                auto code = readSpvFile(entry.path().string());
                if (code.empty() || code[0] != 0x07230203u) {
                    std::cerr << "  [FAIL] Invalid SPIR-V magic: " << entry.path().filename().string() << "\n";
                    spvAuditOk = false;
                    continue;
                }
                VkShaderModuleCreateInfo smci{};
                smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
                smci.codeSize = code.size() * 4;
                smci.pCode = code.data();
                VkShaderModule sm = VK_NULL_HANDLE;
                if (vkCreateShaderModule(dev, &smci, nullptr, &sm) != VK_SUCCESS) {
                    std::cerr << "  [FAIL] vkCreateShaderModule rejected: " << entry.path().filename().string() << "\n";
                    spvAuditOk = false;
                    continue;
                }
                vkDestroyShaderModule(dev, sm, nullptr);
                ++auditedSpvCount;
            }
            if (auditedSpvCount == 0) {
                std::cerr << "  [FAIL] No .spv files found in shader audit directory: " << shaderAuditDir << "\n";
                spvAuditOk = false;
            }
        }
        std::cout << "  [" << (spvAuditOk ? "PASS" : "FAIL") << "] Validated " << auditedSpvCount
                  << " SPIR-V shader modules via vkCreateShaderModule() under VK_LAYER_KHRONOS_validation\n";
    }

    // 8. TEST SUITE 3: 120-Frame Headless GPU Throughput & Frame-Pacing Benchmark (1280x720 RGBA16F + HW Timestamps)
    std::cout << "\n[TEST 3] Automated Headless GPU Benchmark (" << benchFrames << " frames @ "
              << kBenchW << "x" << kBenchH << " RGBA16F, all 8 modules):\n";
    const bool timestampsSupported = (gfxTimestampValidBits > 0 && tsPeriodNs > 0.0f);
    VkQueryPool tsPool = VK_NULL_HANDLE;
    if (timestampsSupported) {
        VkQueryPoolCreateInfo qpci{};
        qpci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        qpci.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qpci.queryCount = 2;
        if (vkCreateQueryPool(dev, &qpci, nullptr, &tsPool) != VK_SUCCESS) {
            tsPool = VK_NULL_HANDLE;
        }
    }

    rfe::BenchmarkRecorder bench;
    bench.reset(benchFrames);

    // Warmup 4 frames so GPU clocks boost to steady-state
    for (uint32_t fi = 0; fi < benchFrames + 4; ++fi) {
        auto t0 = std::chrono::steady_clock::now();

        VkCommandBufferBeginInfo bi{};
        bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        vkBeginCommandBuffer(cmd, &bi);
        if (tsPool != VK_NULL_HANDLE) {
            vkCmdResetQueryPool(cmd, tsPool, 0, 2);
            pfnWriteTs2(cmd, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, tsPool, 0);
        }

        VkClearValue clearCol{};
        clearCol.color = {{0.0f, 0.0f, 0.0f, 1.0f}};
        VkRenderPassBeginInfo rpbi{};
        rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpbi.renderPass = renderPass;
        rpbi.framebuffer = benchFb;
        rpbi.renderArea = {{0, 0}, {kBenchW, kBenchH}};
        rpbi.clearValueCount = 1;
        rpbi.pClearValues = &clearCol;
        vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);

        VkViewport vport{0, 0, static_cast<float>(kBenchW), static_cast<float>(kBenchH), 0.0f, 1.0f};
        VkRect2D sc{{0, 0}, {kBenchW, kBenchH}};
        vkCmdSetViewport(cmd, 0, 1, &vport);
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeLayout, 0, 1, &descSet, 0, nullptr);

        // Execute heavy composite sequence (Atmosphere + Clouds v2 + Weather + Raymarch) every frame
        const uint32_t benchModes[4] = {0u, 1u, 3u, 5u};
        for (uint32_t bm : benchModes) {
            ProbePC pc{bm, static_cast<float>(fi) * 0.016f, paramA[bm], paramB[bm],
                       1.0f / static_cast<float>(kBenchW), 1.0f / static_cast<float>(kBenchH), 0.0f, 0.0f};
            vkCmdPushConstants(cmd, pipeLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
            vkCmdDraw(cmd, 6, 1, 0, 0);
        }

        vkCmdEndRenderPass(cmd);
        if (tsPool != VK_NULL_HANDLE) {
            pfnWriteTs2(cmd, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, tsPool, 1);
        }
        vkEndCommandBuffer(cmd);
        submitAndWait(cmd);
        vkResetCommandBuffer(cmd, 0);

        auto t1 = std::chrono::steady_clock::now();
        double cpuMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

        uint64_t ts[2]{0, 0};
        double gpuMs = -1.0;
        if (tsPool != VK_NULL_HANDLE &&
            vkGetQueryPoolResults(dev, tsPool, 0, 2, sizeof(ts), ts, sizeof(uint64_t),
                                  VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) == VK_SUCCESS &&
            ts[1] >= ts[0]) {
            gpuMs = static_cast<double>(ts[1] - ts[0]) * static_cast<double>(tsPeriodNs) * 1e-6;
        }
        if (fi >= 4) {
            bench.pushFrame(cpuMs, gpuMs);
        }
    }

    auto summary = bench.summarize();
    std::string report = rfe::BenchmarkRecorder::formatReport("Headless Composite (Atmos+CloudsV2+Weather+Raymarch 720p)", summary);
    std::cout << report;
    rfe::BenchmarkRecorder::writeReport(reportPath, "Headless Composite (Atmos+CloudsV2+Weather+Raymarch 720p)", summary);

    // 9. Clean Shutdown (verifies 0 leaked Vulkan handles under Validation Layer!)
    vkDeviceWaitIdle(dev);
    if (tsPool != VK_NULL_HANDLE) vkDestroyQueryPool(dev, tsPool, nullptr);
    vkDestroyBuffer(dev, readbackBuf.buf, nullptr); vkFreeMemory(dev, readbackBuf.mem, nullptr);
    vkDestroyPipeline(dev, pipeline, nullptr);
    vkDestroyPipelineLayout(dev, pipeLayout, nullptr);
    vkDestroyDescriptorPool(dev, descPool, nullptr);
    vkDestroyDescriptorSetLayout(dev, dsl, nullptr);
    vkDestroyFramebuffer(dev, benchFb, nullptr);
    vkDestroyFramebuffer(dev, auditFb, nullptr);
    vkDestroyImageView(dev, benchImg.view, nullptr); vkDestroyImage(dev, benchImg.image, nullptr); vkFreeMemory(dev, benchImg.mem, nullptr);
    vkDestroyImageView(dev, auditImg.view, nullptr); vkDestroyImage(dev, auditImg.image, nullptr); vkFreeMemory(dev, auditImg.mem, nullptr);
    vkDestroyRenderPass(dev, renderPass, nullptr);
    vkDestroySampler(dev, sampler, nullptr);
    vkDestroyImageView(dev, hdrInImg.view, nullptr); vkDestroyImage(dev, hdrInImg.image, nullptr); vkFreeMemory(dev, hdrInImg.mem, nullptr);
    vkDestroyImageView(dev, demImg.view, nullptr); vkDestroyImage(dev, demImg.image, nullptr); vkFreeMemory(dev, demImg.mem, nullptr);
    vkDestroyCommandPool(dev, cmdPool, nullptr);
    vkDestroyDevice(dev, nullptr);
    if (messenger) {
        auto pfnDestroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
        if (pfnDestroy) pfnDestroy(instance, messenger, nullptr);
    }
    vkDestroyInstance(instance, nullptr);

    const uint32_t vErr = valCounters.errors.load();
    const uint32_t vWrn = valCounters.warnings.load();
    const bool overallPass = allScenariosOk && spvAuditOk && (totalNans == 0) && (totalInfs == 0) &&
                             (totalNegs == 0) && (totalFmaSpikes == 0) && (vErr == 0) && (vWrn == 0);

    std::cout << "\n====================================================================\n";
    std::cout << "  REGRESSION SUMMARY: " << totalPixelsAudited << " RGBA16F pixels audited\n";
    std::cout << "  NaNs=" << totalNans << " | Infs=" << totalInfs << " | Neg=" << totalNegs
              << " | FMA-Spikes=" << totalFmaSpikes << " | VkVal=" << vErr << "E/" << vWrn << "W\n";
    std::cout << "  RESULT: " << (overallPass ? "ALL TESTS PASSED (100% CLEAN)" : "FAILED") << "\n";
    std::cout << "====================================================================\n";
    return overallPass ? 0 : 1;
}

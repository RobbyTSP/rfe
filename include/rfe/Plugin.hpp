#pragma once
#include <glm/glm.hpp>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace rfe {

class VulkanContext;
class Scene;
class Terrain;
class WeatherSystem;
class AssetStreamer;
class ShaderHotReloader;
class Mesh;

// ============================================================================
// RFE Beta 0.8.4: Dynamic Modding & Plugin API (dlopen + ABI Version Guard)
//   - Load custom gameplay mods, procedural ECS props & custom Slang shaders
//     from standalone .so libraries without recompiling the engine!
// ============================================================================
constexpr uint32_t kPluginApiVersion = 1u;

struct PluginInfo {
    uint32_t apiVersion = kPluginApiVersion;
    const char* name = "UnnamedPlugin";
    const char* version = "1.0.0";
    const char* author = "Unknown";
    const char* description = "";
};

struct PluginHostContext {
    VulkanContext* vk = nullptr;
    Scene* scene = nullptr;
    Terrain* terrain = nullptr;
    WeatherSystem* weather = nullptr;
    AssetStreamer* streamer = nullptr;
    ShaderHotReloader* hotReloader = nullptr;

    // Optional shared geometry handles so plugins can spawn GPU-instanced ECS props directly
    const Mesh* boulderMesh = nullptr;
    const Mesh* seracMesh = nullptr;
    const Mesh* crateMesh = nullptr;
    const Mesh* flagMesh = nullptr;

    // Host utility callbacks
    // ABI NOTE (RFE-076): std::function layout is compiler/stdlib-dependent.
    // All plugins MUST be compiled with the same C++ toolchain and stdlib ABI
    // as the host binary (guarded by kPluginApiVersion). Future ABI v2 should
    // replace these with plain C function pointers + void* userData.
    std::function<void(const char* tag, const char* msg)> log;
    std::function<void(const char* text, float durationSec)> showAlert;
};

class Plugin {
public:
    virtual ~Plugin() = default;

    virtual PluginInfo info() const = 0;
    virtual bool onLoad(const PluginHostContext& host) = 0;
    virtual void onUpdate(float dt, double totalTime, const glm::vec3& cameraPos) {
        (void)dt; (void)totalTime; (void)cameraPos;
    }
    virtual void onUnload(const PluginHostContext& host) = 0;
};

struct LoadedPluginRecord {
    std::string path;
    PluginInfo info{};
    void* dlHandle = nullptr;
    Plugin* instance = nullptr;
    void (*destroyFn)(Plugin*) = nullptr;
};

class PluginManager {
public:
    PluginManager() = default;
    ~PluginManager();

    PluginManager(const PluginManager&) = delete;
    PluginManager& operator=(const PluginManager&) = delete;

    // Dynamically load a single .so plugin (checks kPluginApiVersion before instantiating)
    bool loadPlugin(const std::string& soPath, const PluginHostContext& host);

    // Scan a directory for all *.so shared libraries and load them in sorted order
    uint32_t loadDirectory(const std::string& dirPath, const PluginHostContext& host);

    // Tick all active plugins each frame
    void updateAll(float dt, double totalTime, const glm::vec3& cameraPos);

    // Unload all active plugins cleanly in reverse load order and dlclose handles
    void unloadAll(const PluginHostContext& host);

    // Live hot-reload: unload all loaded plugins and re-scan the registered plugin directory/paths
    uint32_t reloadAll(const PluginHostContext& host);

    size_t pluginCount() const { return plugins_.size(); }
    const std::vector<LoadedPluginRecord>& plugins() const { return plugins_; }
    std::string summaryNames() const;

private:
    bool loadPluginInternal(const std::string& soPath, const PluginHostContext& host, bool trackExplicit);

    std::string lastDirPath_;
    std::vector<std::string> explicitPaths_;
    std::vector<LoadedPluginRecord> plugins_;
};

} // namespace rfe

// Export macro to place once in every RFE plugin .cpp file
#define RFE_EXPORT_PLUGIN(PluginClass)                                         \
    extern "C" {                                                               \
        __attribute__((visibility("default")))                                 \
        uint32_t rfePluginApiVersion() {                                       \
            return rfe::kPluginApiVersion;                                     \
        }                                                                      \
        __attribute__((visibility("default")))                                 \
        rfe::Plugin* rfeCreatePlugin() {                                       \
            return new PluginClass();                                          \
        }                                                                      \
        __attribute__((visibility("default")))                                 \
        void rfeDestroyPlugin(rfe::Plugin* p) {                                \
            delete p;                                                          \
        }                                                                      \
    }

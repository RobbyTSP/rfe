#pragma once
#include "rfe/AssetStreamer.hpp"
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace rfe {

// ============================================================================
// RFE Beta 0.8.3: Live Slang Shader Hot-Reload (Auto File Watch + Async Compile)
//   - Watches game .slang files & shared engine/shaders/*.slang modules
//   - Compiles via slangc on background worker threads -> atomic .spv swap
//   - Preserves previous working pipeline if a live edit has a syntax error
// ============================================================================
struct HotReloadStats {
    uint32_t watchedPrograms = 0;
    uint32_t watchedIncludes = 0;
    uint32_t reloadCount = 0;
    uint32_t errorCount = 0;
    uint32_t inFlightCompiles = 0;
    float lastReloadMs = 0.0f;
    std::string lastReloadedName;
    std::string lastError;
};

struct HotReloadEvent {
    bool success = false;
    std::string name;
    float compileMs = 0.0f;
    std::string message;
};

class ShaderHotReloader {
public:
    using ReloadCallback = std::function<bool(const std::string& vertSpv, const std::string& fragSpv)>;

    ShaderHotReloader() = default;
    ~ShaderHotReloader() { shutdown(); }

    ShaderHotReloader(const ShaderHotReloader&) = delete;
    ShaderHotReloader& operator=(const ShaderHotReloader&) = delete;

    // Initialize with optional AssetStreamer for async background slangc compilation
    void init(AssetStreamer* streamer = nullptr,
              const std::string& slangcPath = "",
              float pollIntervalSec = 0.35f);
    void shutdown();

    // Add a directory of shared .slang modules (e.g. engine/shaders) passed via -I and watched for edits
    void addIncludeDir(const std::string& dirPath);

    // Watch a vertex+fragment Slang shader pair; callback runs safely on the main Vulkan thread after successful compile
    void watchProgram(const std::string& name,
                      const std::string& slangSourcePath,
                      const std::string& outVertSpvPath,
                      const std::string& outFragSpvPath,
                      ReloadCallback onReload);

    // Poll timestamps & trigger background compiles (call once per frame on main thread)
    void update(float dt);

    // Manually trigger recompilation of all watched programs (e.g. [F6])
    void reloadAll();

    // Consume the latest reload/error notification for HUD alerts
    bool consumeEvent(HotReloadEvent& outEvent);

    HotReloadStats stats() const;

private:
    struct WatchedProgram {
        std::string name;
        std::string sourcePath;
        std::string outVertSpv;
        std::string outFragSpv;
        std::filesystem::file_time_type lastWrite{};
        bool hasTimestamp = false;
        bool compiling = false;
        bool pendingRecompile = false;
        ReloadCallback onReload;
    };

    void triggerCompile(size_t progIndex);
    static bool runSlangc(const std::string& slangcPath,
                          const std::vector<std::string>& includeDirs,
                          const std::string& srcPath, const std::string& entryPoint,
                          const std::string& outSpvPath, std::string& outDiag);

    AssetStreamer* streamer_ = nullptr;
    std::string slangcPath_ = "slangc";
    float pollIntervalSec_ = 0.35f;
    float pollAccum_ = 0.0f;

    std::vector<std::string> includeDirs_;
    std::unordered_map<std::string, std::filesystem::file_time_type> includeTimestamps_;
    std::vector<WatchedProgram> programs_;

    std::shared_ptr<std::atomic<bool>> aliveToken_;
    mutable std::mutex stateMutex_;
    HotReloadStats stats_{};
    bool hasPendingEvent_ = false;
    HotReloadEvent pendingEvent_{};
};

} // namespace rfe

#include "rfe/Plugin.hpp"
#include "rfe/Logger.hpp"
#include <algorithm>
#include <dlfcn.h>
#include <filesystem>

namespace rfe {

PluginManager::~PluginManager() {
    for (auto it = plugins_.rbegin(); it != plugins_.rend(); ++it) {
        if (it->instance) {
            try {
                if (it->destroyFn) it->destroyFn(it->instance);
            } catch (...) {
                RFE_LOG("Plugin", "Exception caught while destroying plugin '%s' in ~PluginManager()",
                        it->info.name ? it->info.name : "Unnamed");
            }
            it->instance = nullptr;
        }
        if (it->dlHandle) {
            dlclose(it->dlHandle);
            it->dlHandle = nullptr;
        }
    }
    plugins_.clear();
}

bool PluginManager::loadPlugin(const std::string& soPath, const PluginHostContext& host) {
    return loadPluginInternal(soPath, host, true);
}

bool PluginManager::loadPluginInternal(const std::string& soPath, const PluginHostContext& host, bool trackExplicit) {
    if (soPath.empty()) return false;

    std::error_code ec;
    std::filesystem::path canon = std::filesystem::weakly_canonical(soPath, ec);
    const std::string canonicalPath = (!ec && !canon.empty()) ? canon.string() : soPath;

    for (const auto& existing : plugins_) {
        if (existing.path == canonicalPath) {
            RFE_LOG("Plugin", "Plugin already loaded: %s", canonicalPath.c_str());
            return false;
        }
    }

    // Clear previous dlerror state
    dlerror();
    void* handle = dlopen(canonicalPath.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        const char* err = dlerror();
        RFE_LOG("Plugin", "dlopen failed for '%s': %s", canonicalPath.c_str(), err ? err : "unknown error");
        return false;
    }

    using ApiVerFn  = uint32_t (*)();
    using CreateFn  = Plugin* (*)();
    using DestroyFn = void (*)(Plugin*);

    auto apiVerFn  = reinterpret_cast<ApiVerFn>(dlsym(handle, "rfePluginApiVersion"));
    auto createFn  = reinterpret_cast<CreateFn>(dlsym(handle, "rfeCreatePlugin"));
    auto destroyFn = reinterpret_cast<DestroyFn>(dlsym(handle, "rfeDestroyPlugin"));

    if (!apiVerFn || !createFn || !destroyFn) {
        RFE_LOG("Plugin", "Skipping '%s': missing RFE_EXPORT_PLUGIN entry points", canonicalPath.c_str());
        dlclose(handle);
        return false;
    }

    uint32_t ver = apiVerFn();
    if (ver != kPluginApiVersion) {
        RFE_LOG("Plugin", "ABI mismatch for '%s': plugin API v%u != engine API v%u",
                canonicalPath.c_str(), ver, kPluginApiVersion);
        dlclose(handle);
        return false;
    }

    Plugin* inst = nullptr;
    try {
        inst = createFn();
    } catch (...) {
        RFE_LOG("Plugin", "Exception thrown in rfeCreatePlugin() for '%s'", canonicalPath.c_str());
        dlclose(handle);
        return false;
    }
    if (!inst) {
        RFE_LOG("Plugin", "rfeCreatePlugin() returned null for '%s'", canonicalPath.c_str());
        dlclose(handle);
        return false;
    }

    PluginInfo pInfo{};
    bool loadedOk = false;
    try {
        pInfo = inst->info();
        loadedOk = inst->onLoad(host);
    } catch (...) {
        RFE_LOG("Plugin", "Exception thrown in info()/onLoad() for '%s'", canonicalPath.c_str());
        loadedOk = false;
    }
    if (!loadedOk) {
        RFE_LOG("Plugin", "Plugin '%s' v%s failed to load",
                pInfo.name ? pInfo.name : "?", pInfo.version ? pInfo.version : "?");
        try {
            destroyFn(inst);
        } catch (...) {
            RFE_LOG("Plugin", "Exception thrown in rfeDestroyPlugin() for '%s'", canonicalPath.c_str());
        }
        dlclose(handle);
        return false;
    }

    LoadedPluginRecord rec{};
    rec.path = canonicalPath;
    rec.info = pInfo;
    rec.dlHandle = handle;
    rec.instance = inst;
    rec.destroyFn = destroyFn;
    plugins_.push_back(std::move(rec));

    if (trackExplicit &&
        std::find(explicitPaths_.begin(), explicitPaths_.end(), canonicalPath) == explicitPaths_.end()) {
        explicitPaths_.push_back(canonicalPath);
    }

    RFE_LOG("Plugin", "Loaded plugin '%s' v%s by %s (%s)",
            pInfo.name ? pInfo.name : "Unnamed",
            pInfo.version ? pInfo.version : "0.0.0",
            pInfo.author ? pInfo.author : "Unknown",
            canonicalPath.c_str());
    return true;
}

uint32_t PluginManager::loadDirectory(const std::string& dirPath, const PluginHostContext& host) {
    lastDirPath_ = dirPath;
    std::error_code ec;
    if (!std::filesystem::exists(dirPath, ec) || !std::filesystem::is_directory(dirPath, ec)) {
        RFE_LOG("Plugin", "Plugin directory '%s' not found (0 plugins loaded)", dirPath.c_str());
        return 0;
    }

    std::vector<std::string> soFiles;
    for (const auto& entry : std::filesystem::directory_iterator(dirPath, ec)) {
        if (ec) break;
        if (entry.is_regular_file(ec) && entry.path().extension() == ".so") {
            soFiles.push_back(entry.path().string());
        }
    }
    std::sort(soFiles.begin(), soFiles.end());

    uint32_t loaded = 0;
    for (const auto& p : soFiles) {
        if (loadPluginInternal(p, host, false)) ++loaded;
    }
    RFE_LOG("Plugin", "Scanned '%s': loaded %u/%zu plugin(s)", dirPath.c_str(), loaded, soFiles.size());
    return loaded;
}

void PluginManager::updateAll(float dt, double totalTime, const glm::vec3& cameraPos) {
    for (auto& rec : plugins_) {
        if (rec.instance) {
            rec.instance->onUpdate(dt, totalTime, cameraPos);
        }
    }
}

void PluginManager::unloadAll(const PluginHostContext& host) {
    for (auto it = plugins_.rbegin(); it != plugins_.rend(); ++it) {
        if (it->instance) {
            RFE_LOG("Plugin", "Unloading plugin '%s'...", it->info.name ? it->info.name : "Unnamed");
            try {
                it->instance->onUnload(host);
            } catch (...) {
                RFE_LOG("Plugin", "Exception thrown in onUnload() for '%s'",
                        it->info.name ? it->info.name : "Unnamed");
            }
            try {
                if (it->destroyFn) it->destroyFn(it->instance);
            } catch (...) {
                RFE_LOG("Plugin", "Exception thrown in rfeDestroyPlugin() for '%s'",
                        it->info.name ? it->info.name : "Unnamed");
            }
            it->instance = nullptr;
        }
        if (it->dlHandle) {
            dlclose(it->dlHandle);
            it->dlHandle = nullptr;
        }
    }
    plugins_.clear();
}

uint32_t PluginManager::reloadAll(const PluginHostContext& host) {
    std::string savedDir = lastDirPath_;
    std::vector<std::string> savedExplicit = explicitPaths_;
    unloadAll(host);
    explicitPaths_.clear();

    uint32_t count = 0;
    if (!savedDir.empty()) {
        count += loadDirectory(savedDir, host);
    }
    for (const auto& p : savedExplicit) {
        bool already = false;
        for (const auto& rec : plugins_) {
            if (rec.path == p) { already = true; break; }
        }
        if (!already && loadPlugin(p, host)) {
            ++count;
        }
    }
    return count;
}

std::string PluginManager::summaryNames() const {
    if (plugins_.empty()) return "none";
    std::string out;
    for (size_t i = 0; i < plugins_.size(); ++i) {
        if (i > 0) out += ", ";
        out += plugins_[i].info.name ? plugins_[i].info.name : "Plugin";
    }
    return out;
}

} // namespace rfe

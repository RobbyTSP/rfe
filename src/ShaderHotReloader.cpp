#include "rfe/ShaderHotReloader.hpp"
#include "rfe/Logger.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace rfe {
namespace {

bool readTimestampSafe(const std::string& path, std::filesystem::file_time_type& outTime) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || ec) return false;
    auto t = std::filesystem::last_write_time(path, ec);
    if (ec) return false;
    outTime = t;
    return true;
}

std::string firstErrorLine(const std::string& diag) {
    size_t pos = 0;
    while (pos < diag.size()) {
        size_t end = diag.find('\n', pos);
        if (end == std::string::npos) end = diag.size();
        std::string line = diag.substr(pos, end - pos);
        if (line.find("error") != std::string::npos || line.find("Error") != std::string::npos) {
            if (line.size() > 96) line = line.substr(0, 96) + "...";
            return line;
        }
        pos = end + 1;
    }
    if (diag.size() > 96) return diag.substr(0, 96) + "...";
    return diag;
}

} // namespace

void ShaderHotReloader::init(AssetStreamer* streamer, const std::string& slangcPath, float pollIntervalSec) {
    shutdown();
    streamer_ = streamer;
    pollIntervalSec_ = std::max(0.10f, pollIntervalSec);
    pollAccum_ = 0.0f;
    aliveToken_ = std::make_shared<std::atomic<bool>>(true);

    if (!slangcPath.empty()) {
        slangcPath_ = slangcPath;
    } else {
#ifdef RFE_SLANGC_PATH
        slangcPath_ = RFE_SLANGC_PATH;
#else
        slangcPath_ = "slangc";
#endif
    }

#ifdef RFE_ENGINE_SHADER_DIR
    addIncludeDir(RFE_ENGINE_SHADER_DIR);
#endif

    RFE_LOG("HotReload", "Live Slang Shader Hot-Reloader ready (slangc=%s, poll=%.2fs)",
            slangcPath_.c_str(), pollIntervalSec_);
}

void ShaderHotReloader::shutdown() {
    if (aliveToken_) {
        aliveToken_->store(false, std::memory_order_release);
        aliveToken_.reset();
    }
    programs_.clear();
    includeDirs_.clear();
    includeTimestamps_.clear();
    streamer_ = nullptr;
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        stats_ = {};
        hasPendingEvent_ = false;
        pendingEvent_ = {};
    }
}

void ShaderHotReloader::addIncludeDir(const std::string& dirPath) {
    if (dirPath.empty()) return;
    std::error_code ec;
    if (!std::filesystem::exists(dirPath, ec) || !std::filesystem::is_directory(dirPath, ec)) return;
    if (std::find(includeDirs_.begin(), includeDirs_.end(), dirPath) != includeDirs_.end()) return;

    includeDirs_.push_back(dirPath);
    for (const auto& entry : std::filesystem::directory_iterator(dirPath, ec)) {
        if (ec) break;
        if (entry.is_regular_file(ec) && entry.path().extension() == ".slang") {
            std::filesystem::file_time_type ft{};
            if (readTimestampSafe(entry.path().string(), ft)) {
                includeTimestamps_[entry.path().string()] = ft;
            }
        }
    }
    std::lock_guard<std::mutex> lock(stateMutex_);
    stats_.watchedIncludes = static_cast<uint32_t>(includeTimestamps_.size());
}

void ShaderHotReloader::watchProgram(const std::string& name,
                                     const std::string& slangSourcePath,
                                     const std::string& outVertSpvPath,
                                     const std::string& outFragSpvPath,
                                     ReloadCallback onReload) {
    WatchedProgram wp{};
    wp.name = name;
    wp.sourcePath = slangSourcePath;
    wp.outVertSpv = outVertSpvPath;
    wp.outFragSpv = outFragSpvPath;
    wp.onReload = std::move(onReload);
    wp.hasTimestamp = readTimestampSafe(slangSourcePath, wp.lastWrite);

    programs_.push_back(std::move(wp));
    std::lock_guard<std::mutex> lock(stateMutex_);
    stats_.watchedPrograms = static_cast<uint32_t>(programs_.size());
}

void ShaderHotReloader::update(float dt) {
    if (programs_.empty()) return;
    pollAccum_ += dt;
    if (pollAccum_ < pollIntervalSec_) return;
    pollAccum_ = 0.0f;

    // 1. Check shared engine/shaders/*.slang include modules
    bool includeChanged = false;
    std::string changedIncName;
    for (const auto& dir : includeDirs_) {
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
            if (ec) break;
            if (!entry.is_regular_file(ec) || entry.path().extension() != ".slang") continue;
            std::string p = entry.path().string();
            std::filesystem::file_time_type curTime{};
            if (!readTimestampSafe(p, curTime)) continue;
            auto it = includeTimestamps_.find(p);
            if (it == includeTimestamps_.end()) {
                includeTimestamps_[p] = curTime;
                includeChanged = true;
                changedIncName = entry.path().filename().string();
            } else if (curTime != it->second) {
                it->second = curTime;
                includeChanged = true;
                changedIncName = entry.path().filename().string();
            }
        }
    }

    if (includeChanged) {
        RFE_LOG("HotReload", "Shared Slang module changed (%s) -> recompiling %zu watched programs...",
                changedIncName.c_str(), programs_.size());
        reloadAll();
        return;
    }

    // 2. Check individual watched .slang program sources
    for (size_t i = 0; i < programs_.size(); ++i) {
        auto& prog = programs_[i];
        if (prog.compiling) continue;
        std::filesystem::file_time_type curTime{};
        if (!readTimestampSafe(prog.sourcePath, curTime)) continue;
        if (!prog.hasTimestamp) {
            prog.lastWrite = curTime;
            prog.hasTimestamp = true;
            continue;
        }
        if (curTime != prog.lastWrite) {
            prog.lastWrite = curTime;
            RFE_LOG("HotReload", "Detected change in '%s' -> compiling live...", prog.name.c_str());
            triggerCompile(i);
        }
    }
}

void ShaderHotReloader::reloadAll() {
    for (size_t i = 0; i < programs_.size(); ++i) {
        if (!programs_[i].compiling) {
            programs_[i].hasTimestamp = readTimestampSafe(programs_[i].sourcePath, programs_[i].lastWrite);
            programs_[i].pendingRecompile = false;
            triggerCompile(i);
        } else {
            programs_[i].pendingRecompile = true;
        }
    }
}

bool ShaderHotReloader::consumeEvent(HotReloadEvent& outEvent) {
    std::lock_guard<std::mutex> lock(stateMutex_);
    if (!hasPendingEvent_) return false;
    outEvent = pendingEvent_;
    hasPendingEvent_ = false;
    return true;
}

HotReloadStats ShaderHotReloader::stats() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return stats_;
}

bool ShaderHotReloader::runSlangc(const std::string& slangcPath,
                                  const std::vector<std::string>& includeDirs,
                                  const std::string& srcPath, const std::string& entryPoint,
                                  const std::string& outSpvPath, std::string& outDiag) {
    int pipefd[2]{-1, -1};
    if (pipe2(pipefd, O_CLOEXEC) != 0) {
        outDiag = "pipe2() failed";
        return false;
    }

    std::vector<std::string> args;
    args.push_back(slangcPath);
    args.push_back(srcPath);
    for (const auto& inc : includeDirs) {
        args.push_back("-I");
        args.push_back(inc);
    }
    args.push_back("-target");
    args.push_back("spirv");
    args.push_back("-entry");
    args.push_back(entryPoint);
    args.push_back("-o");
    args.push_back(outSpvPath);

    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (auto& s : args) argv.push_back(s.data());
    argv.push_back(nullptr);

    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        outDiag = "fork() failed";
        return false;
    }
    if (pid == 0) {
        // Child process: redirect stdout+stderr to pipe and exec slangc directly (zero shell invocation)
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[0]);
        close(pipefd[1]);
        execvp(slangcPath.c_str(), argv.data());
        _exit(127);
    }

    close(pipefd[1]);
    char buf[512];
    for (;;) {
        ssize_t n = read(pipefd[0], buf, sizeof(buf));
        if (n > 0) {
            outDiag.append(buf, static_cast<size_t>(n));
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
    close(pipefd[0]);

    int status = 0;
    pid_t wret = -1;
    do {
        wret = waitpid(pid, &status, 0);
    } while (wret < 0 && errno == EINTR);
    if (wret < 0) return false;
    return WIFEXITED(status) && (WEXITSTATUS(status) == 0);
}

void ShaderHotReloader::triggerCompile(size_t progIndex) {
    if (progIndex >= programs_.size()) return;
    auto& prog = programs_[progIndex];
    prog.compiling = true;

    std::string name = prog.name;
    std::string src = prog.sourcePath;
    std::string outV = prog.outVertSpv;
    std::string outF = prog.outFragSpv;
    std::string slangcPath = slangcPath_;
    std::vector<std::string> includeDirs = includeDirs_;
    auto token = aliveToken_;
    AssetStreamer* localStreamer = streamer_;
    bool isAsync = (localStreamer && localStreamer->isRunning());

    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        ++stats_.inFlightCompiles;
    }

    auto compileTask = [this, progIndex, name, src, outV, outF, slangcPath, includeDirs, token, localStreamer, isAsync]() {
        auto t0 = std::chrono::steady_clock::now();
        std::string tmpV = outV + ".tmp";
        std::string tmpF = outF + ".tmp";
        std::string diagV, diagF;

        bool okV = ShaderHotReloader::runSlangc(slangcPath, includeDirs, src, "vertMain", tmpV, diagV);
        bool okF = okV ? ShaderHotReloader::runSlangc(slangcPath, includeDirs, src, "fragMain", tmpF, diagF) : false;

        float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::string combinedDiag = !okV ? diagV : (!okF ? diagF : "");

        if (okV && okF) {
            std::error_code ec1, ec2;
            std::filesystem::rename(tmpV, outV, ec1);
            std::filesystem::rename(tmpF, outF, ec2);
            if (ec1 || ec2) {
                std::error_code ecClean;
                std::filesystem::remove(tmpV, ecClean);
                std::filesystem::remove(tmpF, ecClean);
                okV = false;
                combinedDiag = "Failed to atomically swap SPIR-V output files";
            }
        } else {
            std::error_code ec;
            std::filesystem::remove(tmpV, ec);
            std::filesystem::remove(tmpF, ec);
        }

        auto finishOnMain = [this, progIndex, name, outV, outF, okV, okF, ms, combinedDiag, token]() {
            if (!token || !token->load(std::memory_order_acquire)) return;
            bool needsRecompile = false;
            if (progIndex < programs_.size()) {
                programs_[progIndex].compiling = false;
                if (programs_[progIndex].pendingRecompile) {
                    programs_[progIndex].pendingRecompile = false;
                    needsRecompile = true;
                }
            }

            bool swapped = false;
            if (okV && okF && progIndex < programs_.size() && programs_[progIndex].onReload) {
                swapped = programs_[progIndex].onReload(outV, outF);
            }

            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                if (stats_.inFlightCompiles > 0) --stats_.inFlightCompiles;

                if (swapped) {
                    ++stats_.reloadCount;
                    stats_.lastReloadMs = ms;
                    stats_.lastReloadedName = name;
                    stats_.lastError.clear();
                    pendingEvent_ = {true, name, ms, "HOT-RELOADED " + name};
                    hasPendingEvent_ = true;
                    RFE_LOG("HotReload", "SUCCESS: Hot-swapped '%s' pipeline in %.1f ms", name.c_str(), ms);
                } else {
                    ++stats_.errorCount;
                    std::string shortErr = combinedDiag.empty() ? "Vulkan pipeline rebuild failed" : firstErrorLine(combinedDiag);
                    stats_.lastError = name + ": " + shortErr;
                    pendingEvent_ = {false, name, ms, "SLANG ERROR (" + name + "): " + shortErr};
                    hasPendingEvent_ = true;
                    RFE_LOG("HotReload", "ERROR compiling '%s' (kept previous working pipeline):\n%s",
                            name.c_str(), combinedDiag.c_str());
                }
            }

            if (needsRecompile && progIndex < programs_.size()) {
                programs_[progIndex].hasTimestamp = readTimestampSafe(programs_[progIndex].sourcePath, programs_[progIndex].lastWrite);
                triggerCompile(progIndex);
            }
        };

        if (isAsync) {
            if (localStreamer && localStreamer->isRunning()) {
                localStreamer->enqueueMainThread(std::move(finishOnMain));
            }
        } else {
            finishOnMain();
        }
    };

    if (isAsync) {
        localStreamer->submit(std::move(compileTask));
    } else {
        compileTask();
    }
}

} // namespace rfe

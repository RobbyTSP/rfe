#include "rfe/AssetStreamer.hpp"
#include "rfe/Logger.hpp"
#include <algorithm>

namespace rfe {

AssetStreamer::~AssetStreamer() {
    shutdown();
}

void AssetStreamer::init(uint32_t workerCount) {
    std::lock_guard<std::mutex> lifeLock(lifecycleMutex_);
    if (running_.load(std::memory_order_acquire)) return;

    uint32_t hw = std::thread::hardware_concurrency();
    if (workerCount == 0) {
        workerCount = std::clamp(hw > 1 ? hw - 1 : 2u, 2u, 8u);
    } else {
        workerCount = std::clamp(workerCount, 1u, 16u);
    }

    {
        std::lock_guard<std::mutex> lock(jobMutex_);
        running_.store(true, std::memory_order_release);
    }
    workers_.reserve(workerCount);
    for (uint32_t i = 0; i < workerCount; ++i) {
        workers_.emplace_back(&AssetStreamer::workerLoop, this);
    }
    workerCount_.store(static_cast<uint32_t>(workers_.size()), std::memory_order_release);
    RFE_LOG("AssetStreamer", "Started async streaming thread pool (%u worker threads)", workerCount);
}

void AssetStreamer::shutdown() {
    std::lock_guard<std::mutex> lifeLock(lifecycleMutex_);
    {
        std::lock_guard<std::mutex> lock(jobMutex_);
        if (!running_.exchange(false, std::memory_order_acq_rel)) return;
    }

    jobCv_.notify_all();
    for (auto& t : workers_) {
        if (t.joinable()) t.join();
    }
    workers_.clear();
    workerCount_.store(0, std::memory_order_release);

    {
        std::lock_guard<std::mutex> lock(jobMutex_);
        while (!jobQueue_.empty()) jobQueue_.pop();
    }
    {
        std::lock_guard<std::mutex> lock(mainMutex_);
        while (!mainQueue_.empty()) mainQueue_.pop();
    }
    activeJobs_.store(0, std::memory_order_relaxed);
    RFE_LOG("AssetStreamer", "Async streaming thread pool stopped cleanly");
}

void AssetStreamer::submit(std::function<void()> job) {
    if (!job) return;
    bool runInline = false;
    {
        std::lock_guard<std::mutex> lock(jobMutex_);
        if (!running_.load(std::memory_order_acquire)) {
            runInline = true;
        } else {
            jobQueue_.push(std::move(job));
        }
    }
    if (runInline) {
        job();
        completedJobs_.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    jobCv_.notify_one();
}

void AssetStreamer::enqueueMainThread(std::function<void()> callback) {
    if (!callback) return;
    std::lock_guard<std::mutex> lock(mainMutex_);
    mainQueue_.push(std::move(callback));
}

uint32_t AssetStreamer::pumpMainThread(uint32_t maxCallbacks) {
    uint32_t executed = 0;
    while (executed < maxCallbacks) {
        std::function<void()> cb;
        {
            std::lock_guard<std::mutex> lock(mainMutex_);
            if (mainQueue_.empty()) break;
            cb = std::move(mainQueue_.front());
            mainQueue_.pop();
        }
        if (cb) cb();
        ++executed;
    }
    return executed;
}

StreamerStats AssetStreamer::stats() const {
    StreamerStats s{};
    s.workerThreads = workerCount_.load(std::memory_order_acquire);
    s.activeJobs = activeJobs_.load(std::memory_order_relaxed);
    s.completedJobs = completedJobs_.load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(jobMutex_);
        s.pendingJobs = static_cast<uint32_t>(jobQueue_.size());
    }
    {
        std::lock_guard<std::mutex> lock(mainMutex_);
        s.pendingMainThreadCallbacks = static_cast<uint32_t>(mainQueue_.size());
    }
    return s;
}

void AssetStreamer::workerLoop() {
    while (true) {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lock(jobMutex_);
            jobCv_.wait(lock, [this]() {
                return !running_.load(std::memory_order_acquire) || !jobQueue_.empty();
            });
            if (!running_.load(std::memory_order_acquire) && jobQueue_.empty()) {
                return;
            }
            if (jobQueue_.empty()) continue;
            job = std::move(jobQueue_.front());
            jobQueue_.pop();
        }
        activeJobs_.fetch_add(1, std::memory_order_relaxed);
        try {
            job();
        } catch (...) {
            RFE_LOG("AssetStreamer", "Warning: unhandled exception inside background streaming job");
        }
        activeJobs_.fetch_sub(1, std::memory_order_relaxed);
        completedJobs_.fetch_add(1, std::memory_order_relaxed);
    }
}

} // namespace rfe

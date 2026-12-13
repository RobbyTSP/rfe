#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <future>
#include <mutex>
#include <queue>
#include <thread>
#include <type_traits>
#include <vector>

namespace rfe {

// ============================================================================
// RFE Beta 0.8.2: Async Multi-Threaded Asset & Chunk Streaming Thread Pool
// ============================================================================
struct StreamerStats {
    uint32_t workerThreads = 0;
    uint32_t pendingJobs = 0;
    uint32_t activeJobs = 0;
    uint32_t completedJobs = 0;
    uint32_t pendingMainThreadCallbacks = 0;
};

class AssetStreamer {
public:
    AssetStreamer() = default;
    ~AssetStreamer();

    AssetStreamer(const AssetStreamer&) = delete;
    AssetStreamer& operator=(const AssetStreamer&) = delete;

    // Starts background worker threads (workerCount == 0 auto-selects 2..8 threads)
    void init(uint32_t workerCount = 0);
    void shutdown();

    bool isRunning() const { return running_.load(std::memory_order_acquire); }

    // Submit a fire-and-forget job to the background thread pool
    void submit(std::function<void()> job);

    // Submit a job returning a std::future<R>
    template <typename Func>
    auto submitFuture(Func&& func) -> std::future<std::invoke_result_t<Func>> {
        using R = std::invoke_result_t<Func>;
        auto task = std::make_shared<std::packaged_task<R()>>(std::forward<Func>(func));
        std::future<R> fut = task->get_future();
        submit([task]() { (*task)(); });
        return fut;
    }

    // Queue a GPU commit / descriptor swap callback to run safely on the main Vulkan thread
    void enqueueMainThread(std::function<void()> callback);

    // Execute up to maxCallbacks queued main-thread callbacks (call once per frame)
    uint32_t pumpMainThread(uint32_t maxCallbacks = 2);

    StreamerStats stats() const;

private:
    void workerLoop();

    std::atomic<bool> running_{false};
    std::mutex lifecycleMutex_;
    std::vector<std::thread> workers_;
    std::atomic<uint32_t> workerCount_{0};

    mutable std::mutex jobMutex_;
    std::condition_variable jobCv_;
    std::queue<std::function<void()>> jobQueue_;

    mutable std::mutex mainMutex_;
    std::queue<std::function<void()>> mainQueue_;

    std::atomic<uint32_t> activeJobs_{0};
    std::atomic<uint32_t> completedJobs_{0};
};

} // namespace rfe

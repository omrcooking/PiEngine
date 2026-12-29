#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <queue>
#include <string>
#include <thread>

namespace Pi {

struct AsyncBusySnapshot {
    bool busy = false;
    std::string taskName;
    double elapsedSec = 0.0;
    uint32_t queuedCount = 0;
};

class AsyncTaskQueue {
public:
    AsyncTaskQueue();
    ~AsyncTaskQueue();

    AsyncTaskQueue(const AsyncTaskQueue&) = delete;
    AsyncTaskQueue& operator=(const AsyncTaskQueue&) = delete;

    // Enqueues workFn onto the dedicated background thread.
    // If onDone is provided, it runs right after workFn finishes (typically to post back to GUI thread).
    void Submit(const std::string& taskName, std::function<void()> workFn, std::function<void()> onDone = {});

    AsyncBusySnapshot Snapshot() const;
    bool IsBusy() const;
    void WaitIdle();
    void Shutdown();

private:
    struct Job {
        std::string name;
        std::function<void()> work;
        std::function<void()> done;
    };

    void EnsureStartedLocked();
    void WorkerLoop();

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::condition_variable idleCv_;
    std::queue<Job> queue_;
    std::thread worker_;
    bool started_ = false;
    bool stopping_ = false;
    bool stopped_ = false;
    bool busy_ = false;
    std::string currentTaskName_;
    std::chrono::steady_clock::time_point taskStart_{};
};

} // namespace Pi

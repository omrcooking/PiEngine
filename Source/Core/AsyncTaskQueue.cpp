#include "Core/AsyncTaskQueue.hpp"

namespace Pi {

AsyncTaskQueue::AsyncTaskQueue() = default;

AsyncTaskQueue::~AsyncTaskQueue() {
    Shutdown();
}

void AsyncTaskQueue::EnsureStartedLocked() {
    if (started_ || stopping_) return;
    started_ = true;
    worker_ = std::thread([this]() { WorkerLoop(); });
}

void AsyncTaskQueue::Submit(const std::string& taskName, std::function<void()> workFn, std::function<void()> onDone) {
    if (!workFn) return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) return;
        EnsureStartedLocked();
        queue_.push(Job{taskName, std::move(workFn), std::move(onDone)});
    }
    cv_.notify_one();
}

AsyncBusySnapshot AsyncTaskQueue::Snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    AsyncBusySnapshot s;
    s.busy = busy_;
    s.queuedCount = static_cast<uint32_t>(queue_.size());
    if (busy_) {
        s.taskName = currentTaskName_;
        const auto now = std::chrono::steady_clock::now();
        s.elapsedSec = std::chrono::duration<double>(now - taskStart_).count();
    } else if (!queue_.empty()) {
        s.busy = true;
        s.taskName = queue_.front().name;
        s.elapsedSec = 0.0;
    }
    return s;
}

bool AsyncTaskQueue::IsBusy() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return busy_ || !queue_.empty();
}

void AsyncTaskQueue::WaitIdle() {
    std::unique_lock<std::mutex> lock(mutex_);
    idleCv_.wait(lock, [this]() { return !busy_ && queue_.empty(); });
}

void AsyncTaskQueue::Shutdown() {
    std::thread localWorker;
    {
        std::unique_lock<std::mutex> lock(mutex_);
        if (stopping_) {
            idleCv_.wait(lock, [this]() { return stopped_ || !started_; });
            return;
        }
        stopping_ = true;
        if (!started_) {
            stopped_ = true;
            return;
        }
        if (worker_.joinable() && worker_.get_id() != std::this_thread::get_id()) {
            localWorker = std::move(worker_);
        }
    }
    cv_.notify_all();
    if (localWorker.joinable()) {
        localWorker.join();
    } else {
        std::unique_lock<std::mutex> lock(mutex_);
        idleCv_.wait(lock, [this]() { return stopped_ || worker_.get_id() == std::this_thread::get_id(); });
        return;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        while (!queue_.empty()) queue_.pop();
        busy_ = false;
        currentTaskName_.clear();
        stopped_ = true;
    }
    idleCv_.notify_all();
}

void AsyncTaskQueue::WorkerLoop() {
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this]() { return stopping_ || !queue_.empty(); });
            if (stopping_ && queue_.empty()) {
                stopped_ = true;
                idleCv_.notify_all();
                return;
            }
            job = std::move(queue_.front());
            queue_.pop();
            busy_ = true;
            currentTaskName_ = job.name;
            taskStart_ = std::chrono::steady_clock::now();
        }

        try {
            if (job.work) job.work();
        } catch (...) {
            // Keep worker alive even if a job throws.
        }
        try {
            if (job.done) job.done();
        } catch (...) {
        }

        {
            std::lock_guard<std::mutex> lock(mutex_);
            busy_ = false;
            currentTaskName_.clear();
            if (queue_.empty()) {
                idleCv_.notify_all();
            }
        }
    }
}

} // namespace Pi

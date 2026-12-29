#include "Core/Logger.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>

namespace Pi {

Logger& Logger::Instance() {
    static Logger instance;
    return instance;
}

std::string Logger::CurrentTimestamp() {
    using namespace std::chrono;
    const auto now = system_clock::now();
    const auto tt = system_clock::to_time_t(now);
    const auto ms = duration_cast<milliseconds>(now.time_since_epoch()) % 1000;

    std::tm localTm{};
#ifdef _WIN32
    localtime_s(&localTm, &tt);
#else
    localtime_r(&tt, &localTm);
#endif

    char buffer[32]{};
    std::snprintf(
        buffer,
        sizeof(buffer),
        "%02d:%02d:%02d.%03lld",
        localTm.tm_hour,
        localTm.tm_min,
        localTm.tm_sec,
        static_cast<long long>(ms.count()));
    return std::string(buffer);
}

void Logger::Log(LogLevel level, const std::string& message) {
    LogEntry entry;
    entry.level = level;
    entry.timestamp = CurrentTimestamp();
    entry.message = message;

    std::vector<Callback> callbacksCopy;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        constexpr size_t kMaxLogHistory = 4096;
        if (history_.size() >= kMaxLogHistory) {
            history_.erase(history_.begin(), history_.begin() + static_cast<std::ptrdiff_t>(history_.size() - kMaxLogHistory + 1));
        }
        history_.push_back(entry);
        callbacksCopy.reserve(listeners_.size());
        for (const auto& [id, cb] : listeners_) {
            (void)id;
            if (cb) {
                callbacksCopy.push_back(cb);
            }
        }
    }

    for (const auto& cb : callbacksCopy) {
        cb(entry);
    }
}

void Logger::Info(const std::string& message) {
    Log(LogLevel::Info, message);
}

void Logger::Warn(const std::string& message) {
    Log(LogLevel::Warn, message);
}

void Logger::Error(const std::string& message) {
    Log(LogLevel::Error, message);
}

std::vector<LogEntry> Logger::GetHistory() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return history_;
}

void Logger::ClearHistory() {
    std::lock_guard<std::mutex> lock(mutex_);
    history_.clear();
}

uint32_t Logger::AddListener(Callback callback) {
    std::lock_guard<std::mutex> lock(mutex_);
    const uint32_t id = nextListenerId_++;
    listeners_.emplace_back(id, std::move(callback));
    return id;
}

void Logger::RemoveListener(uint32_t id) {
    std::lock_guard<std::mutex> lock(mutex_);
    listeners_.erase(
        std::remove_if(listeners_.begin(), listeners_.end(),
            [id](const auto& pair) { return pair.first == id; }),
        listeners_.end());
}

} // namespace Pi

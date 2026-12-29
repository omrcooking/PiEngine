#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace Pi {

enum class LogLevel : uint8_t {
    Info,
    Warn,
    Error
};

struct LogEntry {
    LogLevel level = LogLevel::Info;
    std::string timestamp;
    std::string message;
};

class Logger {
public:
    using Callback = std::function<void(const LogEntry&)>;

    static Logger& Instance();

    void Log(LogLevel level, const std::string& message);
    void Info(const std::string& message);
    void Warn(const std::string& message);
    void Error(const std::string& message);

    std::vector<LogEntry> GetHistory() const;
    void ClearHistory();

    // Returns subscription handle (0 is invalid).
    uint32_t AddListener(Callback callback);
    void RemoveListener(uint32_t id);

private:
    Logger() = default;

    static std::string CurrentTimestamp();

    mutable std::mutex mutex_;
    std::vector<LogEntry> history_;
    std::vector<std::pair<uint32_t, Callback>> listeners_;
    uint32_t nextListenerId_ = 1;
};

} // namespace Pi

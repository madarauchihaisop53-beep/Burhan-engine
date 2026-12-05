// BURHAN ENGINE - logging subsystem.
// Thread-safe logger with an in-memory ring buffer. The editor Console panel reads
// entries from the ring buffer through the JNI bridge, so no log line is lost when
// the Kotlin side is not polling.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace burhan {

enum class LogLevel : int { Trace = 0, Debug = 1, Info = 2, Warn = 3, Error = 4 };

const char* logLevelName(LogLevel level);

struct LogEntry {
    uint64_t seq = 0;
    double time = 0.0;  // seconds since engine start
    LogLevel level = LogLevel::Info;
    std::string tag;
    std::string message;
};

using PlatformSink = void (*)(LogLevel level, const char* tag, const std::string& message);

class Logger {
public:
    static Logger& instance();

    // Both accessors take the same mutex write() holds while it reads minLevel_.
    // The config listener wired in Engine::registerBuiltinModules() calls
    // setMinLevel() from whichever thread changed core.logLevel, while job
    // workers and the render/bridge threads are logging, so an unsynchronised
    // load/store here is a real data race (TSan: S5-002).
    void setMinLevel(LogLevel level) {
        std::lock_guard<std::mutex> lock(mutex_);
        minLevel_ = level;
    }
    LogLevel minLevel() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return minLevel_;
    }
    void setPlatformSink(PlatformSink sink) {
        std::lock_guard<std::mutex> lock(mutex_);
        sink_ = sink;
    }

    void write(LogLevel level, const char* tag, const std::string& message);

    // Returns entries with seq > afterSeq, oldest first. `max` caps the batch size.
    std::vector<LogEntry> entriesAfter(uint64_t afterSeq, size_t max = 400) const;
    uint64_t lastSeq() const;
    void clear();
    std::string dumpText(size_t maxEntries = 400) const;

private:
    Logger() = default;
    mutable std::mutex mutex_;
    std::deque<LogEntry> ring_;
    size_t capacity_ = 4000;
    LogLevel minLevel_ = LogLevel::Debug;
    uint64_t seq_ = 0;
    PlatformSink sink_ = nullptr;
};

}  // namespace burhan

#define BURHAN_LOG_AT(level, tag, expr)                        \
    do {                                                       \
        std::ostringstream burhan_log_os;                      \
        burhan_log_os << expr;                                 \
        ::burhan::Logger::instance().write(level, tag, burhan_log_os.str()); \
    } while (false)

#define BURHAN_TRACE(tag, expr) BURHAN_LOG_AT(::burhan::LogLevel::Trace, tag, expr)
#define BURHAN_DEBUG(tag, expr) BURHAN_LOG_AT(::burhan::LogLevel::Debug, tag, expr)
#define BURHAN_INFO(tag, expr) BURHAN_LOG_AT(::burhan::LogLevel::Info, tag, expr)
#define BURHAN_WARN(tag, expr) BURHAN_LOG_AT(::burhan::LogLevel::Warn, tag, expr)
#define BURHAN_ERROR(tag, expr) BURHAN_LOG_AT(::burhan::LogLevel::Error, tag, expr)

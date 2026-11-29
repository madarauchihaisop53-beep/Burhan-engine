#include "core/log.hpp"

#include <chrono>
#include <sstream>

namespace burhan {
namespace {
const auto g_start = std::chrono::steady_clock::now();

double elapsedSeconds() {
    const auto delta = std::chrono::steady_clock::now() - g_start;
    return std::chrono::duration<double>(delta).count();
}
}  // namespace

const char* logLevelName(LogLevel level) {
    switch (level) {
        case LogLevel::Trace: return "TRACE";
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info: return "INFO";
        case LogLevel::Warn: return "WARN";
        case LogLevel::Error: return "ERROR";
    }
    return "?";
}

Logger& Logger::instance() {
    static Logger logger;
    return logger;
}

void Logger::write(LogLevel level, const char* tag, const std::string& message) {
    PlatformSink sink = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (static_cast<int>(level) < static_cast<int>(minLevel_)) {
            return;
        }
        LogEntry entry;
        entry.seq = ++seq_;
        entry.time = elapsedSeconds();
        entry.level = level;
        entry.tag = tag ? tag : "engine";
        entry.message = message;
        ring_.push_back(std::move(entry));
        while (ring_.size() > capacity_) {
            ring_.pop_front();
        }
        sink = sink_;
    }
    if (sink != nullptr) {
        sink(level, tag ? tag : "engine", message);
    }
}

std::vector<LogEntry> Logger::entriesAfter(uint64_t afterSeq, size_t max) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<LogEntry> out;
    out.reserve(max < ring_.size() ? max : ring_.size());
    for (const auto& entry : ring_) {
        if (entry.seq > afterSeq) {
            out.push_back(entry);
            if (out.size() >= max) {
                break;
            }
        }
    }
    return out;
}

uint64_t Logger::lastSeq() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return seq_;
}

void Logger::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    ring_.clear();
}

std::string Logger::dumpText(size_t maxEntries) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::ostringstream os;
    const size_t start = ring_.size() > maxEntries ? ring_.size() - maxEntries : 0;
    for (size_t i = start; i < ring_.size(); ++i) {
        const auto& e = ring_[i];
        os << '[' << e.time << "s][" << logLevelName(e.level) << "][" << e.tag << "] " << e.message << '\n';
    }
    return os.str();
}

}  // namespace burhan

#include "core/error.hpp"

#include <mutex>
#include <sstream>

namespace burhan {

const char* errorCodeName(ErrorCode code) {
    switch (code) {
        case ErrorCode::Ok: return "Ok";
        case ErrorCode::Unknown: return "Unknown";
        case ErrorCode::InvalidArgument: return "InvalidArgument";
        case ErrorCode::NotFound: return "NotFound";
        case ErrorCode::AlreadyExists: return "AlreadyExists";
        case ErrorCode::PermissionDenied: return "PermissionDenied";
        case ErrorCode::InvalidState: return "InvalidState";
        case ErrorCode::Unsupported: return "Unsupported";
        case ErrorCode::OutOfMemory: return "OutOfMemory";
        case ErrorCode::IoError: return "IoError";
        case ErrorCode::ParseError: return "ParseError";
        case ErrorCode::ValidationError: return "ValidationError";
        case ErrorCode::DependencyError: return "DependencyError";
        case ErrorCode::Timeout: return "Timeout";
        case ErrorCode::Cancelled: return "Cancelled";
        case ErrorCode::Internal: return "Internal";
    }
    return "Unknown";
}

bool isValidErrorCode(int32_t code) {
    return code >= static_cast<int32_t>(ErrorCode::Ok) && code <= static_cast<int32_t>(ErrorCode::Internal);
}

const char* errorCategoryName(ErrorCategory category) {
    switch (category) {
        case ErrorCategory::None: return "None";
        case ErrorCategory::Generic: return "Generic";
        case ErrorCategory::Validation: return "Validation";
        case ErrorCategory::Io: return "Io";
        case ErrorCategory::Resource: return "Resource";
        case ErrorCategory::Lifecycle: return "Lifecycle";
        case ErrorCategory::Dependency: return "Dependency";
        case ErrorCategory::Event: return "Event";
        case ErrorCategory::Reflection: return "Reflection";
        case ErrorCategory::Serialization: return "Serialization";
        case ErrorCategory::Configuration: return "Configuration";
        case ErrorCategory::Runtime: return "Runtime";
        case ErrorCategory::Fatal: return "Fatal";
    }
    return "Unknown";
}

bool isValidErrorCategory(int32_t category) {
    return category >= static_cast<int32_t>(ErrorCategory::None) &&
           category <= static_cast<int32_t>(ErrorCategory::Fatal);
}

const char* severityName(Severity severity) {
    switch (severity) {
        case Severity::Trace: return "Trace";
        case Severity::Info: return "Info";
        case Severity::Warning: return "Warning";
        case Severity::Error: return "Error";
        case Severity::Critical: return "Critical";
    }
    return "Unknown";
}

bool isValidSeverity(int32_t severity) {
    return severity >= static_cast<int32_t>(Severity::Trace) &&
           severity <= static_cast<int32_t>(Severity::Critical);
}

LogLevel severityToLogLevel(Severity severity) {
    switch (severity) {
        case Severity::Trace: return LogLevel::Trace;
        case Severity::Info: return LogLevel::Info;
        case Severity::Warning: return LogLevel::Warn;
        case Severity::Error: return LogLevel::Error;
        case Severity::Critical: return LogLevel::Error;
    }
    return LogLevel::Error;
}

std::string Error::toString() const {
    if (ok()) {
        return "Ok";
    }
    std::ostringstream os;
    if (!subsystem.empty()) {
        os << subsystem << ": ";
    }
    os << errorCodeName(code) << " [" << errorCategoryName(category) << "/" << severityName(severity) << "]";
    if (!context.empty()) {
        os << " " << context;
    }
    if (!message.empty()) {
        os << ": " << message;
    }
    if (!file.empty()) {
        os << " (" << file << ":" << line << ")";
    }
    if (!recoverable) {
        os << " [non-recoverable]";
    }
    return os.str();
}

std::string Error::toJson() const {
    std::ostringstream os;
    auto esc = [](const std::string& s) {
        std::string out;
        out.reserve(s.size() + 2);
        for (char c : s) {
            if (c == '"' || c == '\\') {
                out += '\\';
                out += c;
            } else if (c == '\n') {
                out += "\\n";
            } else {
                out += c;
            }
        }
        return out;
    };
    os << "{\"code\":\"" << errorCodeName(code) << "\",\"category\":\"" << errorCategoryName(category)
       << "\",\"severity\":\"" << severityName(severity) << "\",\"message\":\"" << esc(message)
       << "\",\"context\":\"" << esc(context) << "\",\"subsystem\":\"" << esc(subsystem)
       << "\",\"file\":\"" << esc(file) << "\",\"line\":" << line << ",\"function\":\"" << esc(function)
       << "\",\"recoverable\":" << (recoverable ? "true" : "false") << "}";
    return os.str();
}

Error Error::make(ErrorCode code, ErrorCategory category, Severity severity, std::string message,
                  std::string subsystem, std::string context) {
    Error error;
    error.code = code;
    error.category = category;
    error.severity = severity;
    error.message = std::move(message);
    error.subsystem = std::move(subsystem);
    error.context = std::move(context);
    error.recoverable = severity != Severity::Critical;
    return error;
}

Error Error::withContext(std::string context) const {
    Error copy = *this;
    if (copy.context.empty()) {
        copy.context = std::move(context);
    } else if (!context.empty()) {
        copy.context += ": " + context;
    }
    return copy;
}

Error Error::withSubsystem(std::string subsystem) const {
    Error copy = *this;
    if (copy.subsystem.empty()) {
        copy.subsystem = std::move(subsystem);
    }
    return copy;
}

Error Error::withLocation(const char* file, int line, const char* function) const {
    Error copy = *this;
    if (copy.file.empty() && file != nullptr) {
        copy.file = file;
    }
    if (copy.line == 0) {
        copy.line = line;
    }
    if (copy.function.empty() && function != nullptr) {
        copy.function = function;
    }
    return copy;
}

Status toStatus(const Error& error) {
    if (error.ok()) {
        return Status::success();
    }
    return Status::failure(error.toString());
}

Error toError(const Status& status, ErrorCode code, ErrorCategory category, const std::string& subsystem) {
    if (status.ok) {
        return Error::make(ErrorCode::Ok, ErrorCategory::None, Severity::Info, "", subsystem);
    }
    Error error = Error::make(code, category, Severity::Error, status.error, subsystem);
    return error;
}

void LoggingErrorHandler::onError(const Error& error) {
    if (error.ok()) {
        return;
    }
    const char* tag = error.subsystem.empty() ? "engine" : error.subsystem.c_str();
    Logger::instance().write(severityToLogLevel(error.severity), tag, error.toString());
}

void CollectingErrorHandler::onError(const Error& error) {
    std::lock_guard<std::mutex> lock(mutex_);
    errors_.push_back(error);
}

std::vector<Error> CollectingErrorHandler::errors() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return errors_;
}

std::vector<Error> CollectingErrorHandler::errorsWithSeverity(Severity severity) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Error> out;
    for (const auto& error : errors_) {
        if (error.severity == severity) {
            out.push_back(error);
        }
    }
    return out;
}

std::vector<Error> CollectingErrorHandler::criticalErrors() const {
    return errorsWithSeverity(Severity::Critical);
}

size_t CollectingErrorHandler::count() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return errors_.size();
}

bool CollectingErrorHandler::hasCritical() const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& error : errors_) {
        if (error.isFatal()) {
            return true;
        }
    }
    return false;
}

void CollectingErrorHandler::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    errors_.clear();
}

void ErrorReporter::setHandler(IErrorHandler* handler) {
    std::lock_guard<std::mutex> lock(mutex_);
    handler_ = handler;
}

IErrorHandler* ErrorReporter::handler() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return handler_;
}

void ErrorReporter::report(const Error& error) {
    IErrorHandler* handler = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        handler = handler_;
        ++reported_;
        if (error.isFatal()) {
            hasCritical_ = true;
        }
    }
    if (handler != nullptr) {
        handler->onError(error);
    } else if (!error.ok()) {
        // No handler attached: never swallow. Fall back to the engine log.
        Logger::instance().write(severityToLogLevel(error.severity),
                                 error.subsystem.empty() ? "engine" : error.subsystem.c_str(),
                                 error.toString());
    }
}

void ErrorReporter::reportCritical(const Error& error) {
    Error critical = error;
    critical.severity = Severity::Critical;
    critical.recoverable = false;
    report(critical);
}

bool ErrorReporter::hasCritical() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return hasCritical_;
}

void ErrorReporter::clearCritical() {
    std::lock_guard<std::mutex> lock(mutex_);
    hasCritical_ = false;
}

uint64_t ErrorReporter::reportedCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return reported_;
}

}  // namespace burhan

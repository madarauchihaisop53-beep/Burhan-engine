// Centralized error handling for BURHAN ENGINE.
//
// Why this exists: the engine historically reported failures as a bare
// `Status { bool ok; std::string error; }` (core/result.hpp). That is enough to
// show "something failed" in the Console panel, but not enough to investigate
// *what* failed, *where*, *how badly*, or whether the caller can recover.
// This header adds the structured layer on top of the legacy primitives:
//
//   * ErrorCode / ErrorCategory / Severity — a closed vocabulary every
//     subsystem reports through, so editor, AI tools and diagnostics share
//     one meaning for "not found", "invalid state", "fatal", etc.
//   * Error — code + category + severity + message + context + subsystem +
//     source location + recoverability. Carries enough to debug a failure
//     without exposing unsafe internals (no raw pointers, no file contents).
//   * Result<T> / Result<void> — the Expected-style API for operations that
//     can fail. New code should prefer this; legacy Status/Expected keep
//     working and convert to/from it (see toStatus/toError/toResult).
//   * IErrorHandler / ErrorReporter — the reporting sink. Errors are
//     *reported* (logged + collected) at the point they are created or
//     propagated, never silently swallowed.
//
// Rules the rest of the engine relies on:
//   * No exceptions for recoverable failures. Exceptions are caught at
//     subsystem boundaries (event dispatch, script bindings) and converted
//     to Error; they never propagate across the engine.
//   * An Error is a value: cheap to copy, safe to store, safe to log.
//   * Severity is about handling, not just loudness: Critical means the
//     engine lifecycle must be told (ErrorReporter::hasCritical). This
//     header does NOT implement a lifecycle manager; it only makes critical
//     failures observable so one can react.
//   * This header depends only on core/result.hpp (legacy interop) and
//     core/log.hpp (severity -> log level). It must not depend on events,
//     reflection, scene, rendering or any subsystem, so error handling can
//     never create a circular dependency.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/log.hpp"
#include "core/result.hpp"

namespace burhan {

// ---------------------------------------------------------------------------
// Vocabulary
// ---------------------------------------------------------------------------

// Machine-readable failure identity. Values are stable: they may be persisted
// in logs and compared across versions. Subsystem-specific codes start at
// 100 so the generic vocabulary stays dense.
enum class ErrorCode : int32_t {
    Ok = 0,
    Unknown = 1,
    InvalidArgument = 2,
    NotFound = 3,
    AlreadyExists = 4,
    PermissionDenied = 5,
    InvalidState = 6,
    Unsupported = 7,
    OutOfMemory = 8,
    IoError = 9,
    ParseError = 10,
    ValidationError = 11,
    DependencyError = 12,
    Timeout = 13,
    Cancelled = 14,
    Internal = 15,
};

const char* errorCodeName(ErrorCode code);
bool isValidErrorCode(int32_t code);

// What kind of failure this is. Category drives filtering and routing
// (e.g. "show me all Event failures"), code drives the specific reason.
enum class ErrorCategory : int32_t {
    None = 0,
    Generic = 1,
    Validation = 2,
    Io = 3,
    Resource = 4,
    Lifecycle = 5,
    Dependency = 6,
    Event = 7,
    Reflection = 8,
    Serialization = 9,
    Configuration = 10,
    Runtime = 11,
    Fatal = 12,
};

const char* errorCategoryName(ErrorCategory category);
bool isValidErrorCategory(int32_t category);

// Handling severity. See docs/CORE_ARCHITECTURE.md §7 for the full contract:
//   Trace/Info   — diagnostics only; never reported as failures.
//   Warning      — operation failed but the engine continues normally.
//   Error        — operation failed; caller must handle or propagate.
//   Critical     — engine cannot continue correctly; the lifecycle must be
//                  told via ErrorReporter::reportCritical().
enum class Severity : int32_t {
    Trace = 0,
    Info = 1,
    Warning = 2,
    Error = 3,
    Critical = 4,
};

const char* severityName(Severity severity);
bool isValidSeverity(int32_t severity);
LogLevel severityToLogLevel(Severity severity);

// ---------------------------------------------------------------------------
// Error value
// ---------------------------------------------------------------------------

struct Error {
    ErrorCode code = ErrorCode::Ok;
    ErrorCategory category = ErrorCategory::None;
    Severity severity = Severity::Error;
    std::string message;
    std::string context;    // what was being done, e.g. "importing 'model.glb'"
    std::string subsystem;  // owning subsystem, e.g. "assets", "events", "reflect"
    std::string file;       // source file where the error was created (may be empty)
    int line = 0;           // source line (0 = unknown)
    std::string function;   // enclosing function (may be empty)
    bool recoverable = true;

    bool ok() const { return code == ErrorCode::Ok; }
    bool isFatal() const { return severity == Severity::Critical; }
    explicit operator bool() const { return !ok(); }

    // "assets: NotFound [Resource] importing 'model.glb': asset not found (gltf_importer.cpp:42)"
    std::string toString() const;
    // Single-line JSON object for logs / editor transport. Never throws.
    std::string toJson() const;

    static Error make(ErrorCode code, ErrorCategory category, Severity severity, std::string message,
                      std::string subsystem = "", std::string context = "");

    // Copy-with-annotation helpers: propagation preserves the original
    // code/category/message and only adds context.
    Error withContext(std::string context) const;
    Error withSubsystem(std::string subsystem) const;
    Error withLocation(const char* file, int line, const char* function) const;
};

// Captures __FILE__/__LINE__/__FUNCTION__ at the creation site.
#define BURHAN_MAKE_ERROR(code, category, severity, message, subsystem) \
    ::burhan::Error::make((code), (category), (severity), (message), (subsystem)) \
        .withLocation(__FILE__, __LINE__, __FUNCTION__)

// ---------------------------------------------------------------------------
// Result<T> — the Expected-style API
// ---------------------------------------------------------------------------

template <class T>
class Result {
public:
    Result(T value) : value_(std::move(value)), error_(Error::make(ErrorCode::Ok, ErrorCategory::None, Severity::Info, "")) {}
    Result(Error error) : error_(std::move(error)) {}

    static Result success(T value) { return Result(std::move(value)); }
    static Result failure(Error error) { return Result(std::move(error)); }

    bool ok() const { return error_.ok(); }
    explicit operator bool() const { return ok(); }

    // Precondition: ok(). Dereferencing a failure is a programming error,
    // not a runtime failure — check ok() first.
    T& value() { return *value_; }
    const T& value() const { return *value_; }
    T& operator*() { return *value_; }
    const T& operator*() const { return *value_; }
    T* operator->() { return &*value_; }
    const T* operator->() const { return &*value_; }

    const Error& error() const { return error_; }
    T valueOr(T fallback) const { return value_.has_value() ? *value_ : std::move(fallback); }

    // Monadic chaining: fn runs only on success; a failure propagates
    // unchanged (context can be added by the caller via withContext).
    template <class Fn>
    auto andThen(Fn&& fn) const -> decltype(fn(std::declval<const T&>())) {
        using Next = decltype(fn(std::declval<const T&>()));
        if (!ok()) {
            return Next::failure(error_);
        }
        return fn(*value_);
    }

    template <class Fn>
    auto map(Fn&& fn) const -> Result<decltype(fn(std::declval<const T&>()))> {
        using U = decltype(fn(std::declval<const T&>()));
        if (!ok()) {
            return Result<U>::failure(error_);
        }
        return Result<U>::success(fn(*value_));
    }

private:
    std::optional<T> value_;
    Error error_;
};

template <>
class Result<void> {
public:
    Result() = default;
    Result(Error error) : error_(std::move(error)) {}

    static Result success() { return Result(); }
    static Result failure(Error error) { return Result(std::move(error)); }

    bool ok() const { return error_.ok(); }
    explicit operator bool() const { return ok(); }
    const Error& error() const { return error_; }

    template <class Fn>
    auto andThen(Fn&& fn) const -> decltype(fn()) {
        using Next = decltype(fn());
        if (!ok()) {
            return Next::failure(error_);
        }
        return fn();
    }

private:
    Error error_;
};

// ---------------------------------------------------------------------------
// Legacy interop (core/result.hpp stays untouched; these are the adapters)
// ---------------------------------------------------------------------------

// Structured error -> legacy Status. The message carries code + context so
// existing Console/editor surfaces keep showing something useful.
Status toStatus(const Error& error);

// Legacy Status -> structured error. A successful Status becomes Ok; a
// failure keeps its message and gains the given code/category.
Error toError(const Status& status, ErrorCode code = ErrorCode::Unknown,
              ErrorCategory category = ErrorCategory::Generic, const std::string& subsystem = "");

template <class T>
Result<T> toResult(const Expected<T>& expected) {
    if (expected.ok()) {
        return Result<T>::success(expected.value());
    }
    return Result<T>::failure(toError(expected.status()));
}

template <class T>
Expected<T> toExpected(const Result<T>& result) {
    if (result.ok()) {
        return Expected<T>(result.value());
    }
    return Expected<T>::failure(toStatus(result.error()).error);
}

// ---------------------------------------------------------------------------
// Reporting
// ---------------------------------------------------------------------------

class IErrorHandler {
public:
    virtual ~IErrorHandler() = default;
    virtual void onError(const Error& error) = 0;
};

// Logs every error through the engine Logger at the mapped severity level.
// This is the default handler: errors are never silently swallowed.
class LoggingErrorHandler : public IErrorHandler {
public:
    void onError(const Error& error) override;
};

// In-memory collection for tests and diagnostics. Thread-safe.
class CollectingErrorHandler : public IErrorHandler {
public:
    void onError(const Error& error) override;
    std::vector<Error> errors() const;
    std::vector<Error> errorsWithSeverity(Severity severity) const;
    std::vector<Error> criticalErrors() const;
    size_t count() const;
    bool hasCritical() const;
    void clear();

private:
    mutable std::mutex mutex_;
    std::vector<Error> errors_;
};

// Non-owning reporter: forwards to a handler and tracks critical failures
// so a lifecycle owner can poll hasCritical() without depending on the
// handler type. Thread-safe.
class ErrorReporter {
public:
    ErrorReporter() = default;
    ErrorReporter(const ErrorReporter&) = delete;
    ErrorReporter& operator=(const ErrorReporter&) = delete;

    // Non-owning: the handler must outlive the reporter. nullptr clears.
    void setHandler(IErrorHandler* handler);
    IErrorHandler* handler() const;

    // Forwards to the handler (if any) and records critical failures.
    void report(const Error& error);
    // Convenience for lifecycle-visible failures: reports and flags critical.
    void reportCritical(const Error& error);

    bool hasCritical() const;
    void clearCritical();

    // Number of errors reported since construction / last clearCritical().
    uint64_t reportedCount() const;

private:
    mutable std::mutex mutex_;
    IErrorHandler* handler_ = nullptr;
    bool hasCritical_ = false;
    uint64_t reported_ = 0;
};

}  // namespace burhan

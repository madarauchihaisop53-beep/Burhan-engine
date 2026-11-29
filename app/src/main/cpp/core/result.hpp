// Small error-reporting primitives used across the engine. Engine code never throws
// for recoverable failures: importers, serializers and script bindings return Status
// or Expected<T> so the editor can show a real error in the Console panel.
#pragma once

#include <optional>
#include <string>
#include <utility>

namespace burhan {

struct Status {
    bool ok = true;
    std::string error;

    static Status success() { return Status{true, {}}; }
    static Status failure(std::string message) { return Status{false, std::move(message)}; }
    explicit operator bool() const { return ok; }
};

template <class T>
class Expected {
public:
    Expected(T value) : value_(std::move(value)), status_(Status::success()) {}
    Expected(Status status) : status_(std::move(status)) {}

    static Expected failure(std::string message) { return Expected(Status::failure(std::move(message))); }

    bool ok() const { return status_.ok; }
    explicit operator bool() const { return status_.ok; }
    const std::string& error() const { return status_.error; }
    const Status& status() const { return status_; }

    T& value() { return *value_; }
    const T& value() const { return *value_; }
    T& operator*() { return *value_; }
    const T& operator*() const { return *value_; }
    T* operator->() { return &*value_; }
    const T* operator->() const { return &*value_; }

    T valueOr(T fallback) const { return value_.has_value() ? *value_ : std::move(fallback); }

private:
    std::optional<T> value_;
    Status status_;
};

}  // namespace burhan

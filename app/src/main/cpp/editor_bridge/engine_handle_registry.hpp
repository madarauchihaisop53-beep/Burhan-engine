// Handle registry for the JNI boundary (Core Architecture Task 1).
//
// The Kotlin side holds engine handles as `jlong`. Previously that value was a raw pointer, so a
// call that raced a destroy (a GL render callback on one thread, nativeDestroyEngine on the UI
// thread) could dereference freed memory. This registry makes the handle an opaque, never-reused
// id and makes every call a lease:
//
//   * insert() takes ownership and returns a non-zero id. Ids are never reused, so a stale handle
//     can never resolve to a newer engine.
//   * acquire() returns a Lease, or an empty lease when the id is unknown or being destroyed.
//   * destroy() removes the entry (so no new lease can be taken), waits for every outstanding lease
//     to be released, then destroys the object. It never frees an object a caller is still using.
//
// Header-only and platform-free so it is covered by the host tests.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <utility>

#include "runtime/engine_lifecycle.hpp"

namespace burhan {

template <typename T>
class HandleRegistry {
public:
    using Id = uint64_t;

private:
    // Declared first: Lease holds a shared_ptr to it.
    struct Entry {
        std::unique_ptr<T> object;
        OperationGate gate;
    };

public:

    class Lease {
    public:
        Lease() = default;
        Lease(Lease&& other) noexcept : entry_(std::move(other.entry_)) {}
        Lease& operator=(Lease&& other) noexcept {
            if (this != &other) {
                release();
                entry_ = std::move(other.entry_);
            }
            return *this;
        }
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;
        ~Lease() { release(); }

        explicit operator bool() const { return entry_ != nullptr; }
        T* get() const { return entry_ ? entry_->object.get() : nullptr; }
        T* operator->() const { return get(); }
        T& operator*() const { return *get(); }

    private:
        friend class HandleRegistry;
        explicit Lease(std::shared_ptr<Entry> entry) : entry_(std::move(entry)) {}

        void release() {
            if (entry_) {
                entry_->gate.leave();
                entry_.reset();
            }
        }

        std::shared_ptr<Entry> entry_;
    };

    // Takes ownership of `object`. Returns a non-zero id; ids are strictly increasing.
    Id insert(std::unique_ptr<T> object) {
        auto entry = std::make_shared<Entry>();
        entry->object = std::move(object);
        std::lock_guard<std::mutex> lock(mutex_);
        const Id id = ++lastId_;
        entries_.emplace(id, std::move(entry));
        return id;
    }

    // Returns an empty lease for unknown ids, destroyed ids, and ids that are closing.
    Lease acquire(Id id) {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = entries_.find(id);
        if (it == entries_.end() || !it->second->gate.enter()) {
            return Lease{};
        }
        return Lease(it->second);
    }

    // Destroys the object for `id`. Returns false if the id is unknown (for example a second destroy).
    // Blocks until every lease taken before this call has been released, so it must not be called
    // from a thread that holds a lease on the same id.
    bool destroy(Id id) {
        std::shared_ptr<Entry> entry;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const auto it = entries_.find(id);
            if (it == entries_.end()) {
                return false;
            }
            entry = std::move(it->second);
            entries_.erase(it);
        }
        entry->gate.closeAndDrain();
        entry->object.reset();  // the caller's thread runs the object's destructor
        return true;
    }

    bool contains(Id id) const {
        std::lock_guard<std::mutex> lock(mutex_);
        return entries_.find(id) != entries_.end();
    }

    std::size_t size() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return entries_.size();
    }

private:
    mutable std::mutex mutex_;
    std::map<Id, std::shared_ptr<Entry>> entries_;
    Id lastId_ = 0;
};

}  // namespace burhan

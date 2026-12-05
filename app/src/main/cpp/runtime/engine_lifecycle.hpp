// Engine lifecycle primitives.
//
// Everything here is header-only and platform-free, so it can be tested on the host and reused by
// future subsystems without touching CMake. It provides:
//
//   EngineLifecycle  explicit engine state machine with a fixed transition table
//   AppLifecycle     application foreground/background state. Deliberately separate from
//                    EngineState: app events are inputs the engine may react to, not engine states.
//   OperationGate    admission control for work that may arrive on another thread. Closing the
//                    gate refuses new work and waits for in-flight work to finish.
//
// Dependency-ordered module initialization and teardown are unified in module/module_host.hpp.
// See docs/ARCHITECTURE.md ("Engine lifecycle") for the contract and the transition rules.
#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <utility>

#include "core/result.hpp"

namespace burhan {

// ---------------------------------------------------------------------------------------------
// Engine state
// ---------------------------------------------------------------------------------------------

enum class EngineState : uint8_t {
    Uninitialized,  // constructed; nothing allocated beyond members
    Initializing,   // init stages are running
    Initialized,    // editing is available; no play session
    Running,        // play session, simulating
    Paused,         // play session, simulation held
    Stopping,       // teardown in progress (play session ending, or engine shutdown)
    Stopped,        // shut down cleanly; may be initialised again
    Failed,         // unrecoverable fault; only shutdown() is accepted
};

inline const char* engineStateName(EngineState state) noexcept {
    switch (state) {
        case EngineState::Uninitialized: return "Uninitialized";
        case EngineState::Initializing: return "Initializing";
        case EngineState::Initialized: return "Initialized";
        case EngineState::Running: return "Running";
        case EngineState::Paused: return "Paused";
        case EngineState::Stopping: return "Stopping";
        case EngineState::Stopped: return "Stopped";
        case EngineState::Failed: return "Failed";
    }
    return "Unknown";
}

// Allowed transitions. Everything else is rejected and leaves the state unchanged.
//
//   Uninitialized -> Initializing
//   Initializing  -> Initialized | Failed
//   Initialized   -> Running | Stopping | Failed
//   Running       -> Paused | Stopping | Failed
//   Paused        -> Running | Stopping | Failed
//   Stopping      -> Initialized (play session ended) | Stopped (engine shut down)
//   Stopped       -> Initializing
//   Failed        -> Stopping
inline bool isValidEngineTransition(EngineState from, EngineState to) noexcept {
    switch (from) {
        case EngineState::Uninitialized: return to == EngineState::Initializing;
        case EngineState::Initializing:
            return to == EngineState::Initialized || to == EngineState::Failed;
        case EngineState::Initialized:
            return to == EngineState::Running || to == EngineState::Stopping || to == EngineState::Failed;
        case EngineState::Running:
            return to == EngineState::Paused || to == EngineState::Stopping || to == EngineState::Failed;
        case EngineState::Paused:
            return to == EngineState::Running || to == EngineState::Stopping || to == EngineState::Failed;
        case EngineState::Stopping:
            return to == EngineState::Initialized || to == EngineState::Stopped;
        case EngineState::Stopped: return to == EngineState::Initializing;
        case EngineState::Failed: return to == EngineState::Stopping;
    }
    return false;
}

// States in which the public API accepts user-level work (play, render, commands).
inline bool isLiveState(EngineState state) noexcept {
    return state == EngineState::Initialized || state == EngineState::Running ||
           state == EngineState::Paused;
}

// States in which init-time and editing work (scene load and save) may run.
inline bool isOperationalState(EngineState state) noexcept {
    return state == EngineState::Initializing || isLiveState(state);
}

class EngineLifecycle {
public:
    EngineState state() const { return state_; }
    bool live() const { return isLiveState(state_); }
    bool operational() const { return isOperationalState(state_); }

    // Applies a transition. An invalid transition returns failure, leaves the state unchanged and is
    // counted in rejectedTransitions(). Failed is entered only through fail(), so a reason is recorded.
    Status transition(EngineState to) {
        if (to == EngineState::Failed || !isValidEngineTransition(state_, to)) {
            ++rejectedTransitions_;
            if (to == EngineState::Failed) {
                return Status::failure("use fail() to enter the Failed state");
            }
            return Status::failure(std::string("invalid engine transition ") + engineStateName(state_) +
                                   " -> " + engineStateName(to));
        }
        if (to == EngineState::Initializing) {
            lastFailure_.clear();  // a new attempt starts with a clean failure record
        }
        state_ = to;
        ++transitions_;
        return Status::success();
    }

    // Moves to Failed and records the reason. Valid from Initializing, Initialized, Running and Paused.
    Status fail(std::string reason) {
        if (!isValidEngineTransition(state_, EngineState::Failed)) {
            ++rejectedTransitions_;
            return Status::failure(std::string("cannot fail from ") + engineStateName(state_));
        }
        state_ = EngineState::Failed;
        lastFailure_ = std::move(reason);
        ++transitions_;
        return Status::success();
    }

    const std::string& lastFailure() const { return lastFailure_; }
    uint64_t transitions() const { return transitions_; }
    uint64_t rejectedTransitions() const { return rejectedTransitions_; }

    // Counts a user-level operation that was refused because of the current state.
    void noteRejectedOperation() { ++rejectedOperations_; }
    uint64_t rejectedOperations() const { return rejectedOperations_; }

private:
    EngineState state_ = EngineState::Uninitialized;
    std::string lastFailure_;
    uint64_t transitions_ = 0;
    uint64_t rejectedTransitions_ = 0;
    uint64_t rejectedOperations_ = 0;
};

// ---------------------------------------------------------------------------------------------
// Application lifecycle (separate from engine state)
// ---------------------------------------------------------------------------------------------

enum class AppState : uint8_t { Foreground, Background };

inline const char* appStateName(AppState state) noexcept {
    return state == AppState::Foreground ? "Foreground" : "Background";
}

class AppLifecycle {
public:
    AppState state() const { return state_; }

    // Returns true when the state actually changed. Repeated events are idempotent.
    bool set(AppState next) {
        if (next == state_) {
            return false;
        }
        state_ = next;
        ++changes_;
        return true;
    }

    uint64_t changes() const { return changes_; }

private:
    AppState state_ = AppState::Foreground;
    uint64_t changes_ = 0;
};

// ---------------------------------------------------------------------------------------------
// Operation gate
// ---------------------------------------------------------------------------------------------

// Admission control for work that can arrive on another thread (for example a GL render callback
// racing a UI-thread destroy). enter() fails once the gate is closed. closeAndDrain() closes it and
// blocks until every entered operation has called leave(). A thread must not call closeAndDrain()
// while it is itself inside the gate, because it would wait on itself.
class OperationGate {
public:
    bool enter() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (closed_) {
            return false;
        }
        ++inFlight_;
        return true;
    }

    void leave() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (inFlight_ > 0) {
            --inFlight_;
        }
        if (inFlight_ == 0) {
            drained_.notify_all();
        }
    }

    // Idempotent. Blocks until inFlight() reaches zero.
    void closeAndDrain() {
        std::unique_lock<std::mutex> lock(mutex_);
        closed_ = true;
        drained_.wait(lock, [this] { return inFlight_ == 0; });
    }

    bool closed() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return closed_;
    }

    uint32_t inFlight() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return inFlight_;
    }

private:
    mutable std::mutex mutex_;
    std::condition_variable drained_;
    uint32_t inFlight_ = 0;
    bool closed_ = false;
};

}  // namespace burhan

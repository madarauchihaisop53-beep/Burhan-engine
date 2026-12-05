// Engine lifecycle primitives (Core Architecture Task 1).
//
// Everything here is header-only and platform-free, so it can be tested on the host and reused by
// future subsystems without touching CMake. It provides:
//
//   EngineLifecycle  explicit engine state machine with a fixed transition table
//   AppLifecycle     application foreground/background state. Deliberately separate from
//                    EngineState: app events are inputs the engine may react to, not engine states.
//   InitGraph        named init stages with declared dependencies, deterministic ordering,
//                    rollback of started stages on failure, and reverse-order teardown
//   OperationGate    admission control for work that may arrive on another thread. Closing the
//                    gate refuses new work and waits for in-flight work to finish.
//
// See docs/ARCHITECTURE.md ("Engine lifecycle") for the contract and the transition rules.
#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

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
// Init graph
// ---------------------------------------------------------------------------------------------

// One initialisation unit. `dependsOn` names stages that must complete first. `teardown` runs during
// shutdown, or during rollback when `init` was started but did not succeed. A failed stage may have
// partly initialised, so teardown MUST tolerate partial state and MUST be idempotent.
struct InitStage {
    std::string name;
    std::vector<std::string> dependsOn;
    std::function<Status()> init;
    std::function<void()> teardown;  // optional
};

enum class StageOutcome : uint8_t {
    NotRun,    // never reached (an earlier stage failed)
    Ok,
    Degraded,  // completed, with warnings recorded through InitGraph::warn()
    Failed,
};

inline const char* stageOutcomeName(StageOutcome outcome) noexcept {
    switch (outcome) {
        case StageOutcome::NotRun: return "not-run";
        case StageOutcome::Ok: return "ok";
        case StageOutcome::Degraded: return "degraded";
        case StageOutcome::Failed: return "failed";
    }
    return "unknown";
}

struct StageResult {
    std::string name;
    StageOutcome outcome = StageOutcome::NotRun;
    std::string message;
    std::vector<std::string> warnings;
};

struct InitReport {
    bool ok = false;
    std::string failedStage;
    std::string error;
    std::vector<StageResult> stages;      // in execution (plan) order
    std::vector<std::string> rolledBack;  // teardown order used for rollback; empty on success
};

class InitGraph {
public:
    // Registers a stage. Rejects empty or duplicate names, a missing init function, and registration
    // while stages are started.
    Status add(InitStage stage) {
        if (stage.name.empty()) {
            return Status::failure("init stage needs a name");
        }
        if (!stage.init) {
            return Status::failure("init stage '" + stage.name + "' has no init function");
        }
        if (hasStarted()) {
            return Status::failure("cannot register init stage '" + stage.name + "' while stages are started");
        }
        for (const InitStage& existing : stages_) {
            if (existing.name == stage.name) {
                return Status::failure("duplicate init stage '" + stage.name + "'");
            }
        }
        stages_.push_back(std::move(stage));
        return Status::success();
    }

    // Deterministic execution order. Among stages whose dependencies are satisfied, the earliest
    // registered runs first, so identical registrations always produce an identical plan. Unknown
    // dependencies, self-dependencies and cycles are rejected. Writes stage names to `order` if non-null.
    Status plan(std::vector<std::string>* order) const {
        std::vector<std::size_t> indices;
        const Status built = buildOrder(&indices);
        if (!built) {
            return built;
        }
        if (order != nullptr) {
            order->clear();
            for (std::size_t index : indices) {
                order->push_back(stages_[index].name);
            }
        }
        return Status::success();
    }

    // Runs every stage in plan order. On the first failure the remaining stages stay NotRun, every
    // started stage (including the failed one) is torn down in reverse order, and the report says so.
    InitReport run() {
        report_ = InitReport{};
        started_.clear();
        current_ = kNone;
        std::vector<std::size_t> order;
        const Status built = buildOrder(&order);
        if (!built) {
            report_.error = built.error;
            return report_;
        }
        report_.stages.reserve(order.size());
        for (std::size_t index : order) {
            StageResult result;
            result.name = stages_[index].name;
            report_.stages.push_back(std::move(result));
        }
        for (std::size_t position = 0; position < order.size(); ++position) {
            const std::size_t index = order[position];
            started_.push_back(index);
            current_ = position;
            const Status status = stages_[index].init();
            current_ = kNone;
            StageResult& result = report_.stages[position];
            if (!status) {
                result.outcome = StageOutcome::Failed;
                result.message = status.error;
                report_.failedStage = stages_[index].name;
                report_.error = "stage '" + stages_[index].name + "' failed: " + status.error;
                report_.rolledBack = teardown();
                return report_;
            }
            result.outcome = result.warnings.empty() ? StageOutcome::Ok : StageOutcome::Degraded;
            result.message = status.error;  // empty on success; kept for symmetry with failures
        }
        report_.ok = true;
        return report_;
    }

    // Records a warning against the stage currently inside init. Ignored outside run().
    void warn(const std::string& message) {
        if (current_ != kNone && current_ < report_.stages.size()) {
            report_.stages[current_].warnings.push_back(message);
        }
    }

    // Tears down every stage started by the last run(), in reverse plan order, so dependents go
    // first. Idempotent: once torn down, a second call does nothing. Returns names in teardown order.
    std::vector<std::string> teardown() {
        std::vector<std::string> names;
        for (auto it = started_.rbegin(); it != started_.rend(); ++it) {
            const InitStage& stage = stages_[*it];
            if (stage.teardown) {
                stage.teardown();
            }
            names.push_back(stage.name);
        }
        started_.clear();
        return names;
    }

    bool hasStarted() const { return !started_.empty(); }
    const InitReport& lastReport() const { return report_; }
    std::size_t size() const { return stages_.size(); }

private:
    static constexpr std::size_t kNone = static_cast<std::size_t>(-1);

    Status buildOrder(std::vector<std::size_t>* order) const {
        const std::size_t count = stages_.size();
        std::vector<std::vector<std::size_t>> deps(count);
        for (std::size_t i = 0; i < count; ++i) {
            for (const std::string& name : stages_[i].dependsOn) {
                if (name == stages_[i].name) {
                    return Status::failure("init stage '" + name + "' depends on itself");
                }
                std::size_t found = kNone;
                for (std::size_t j = 0; j < count; ++j) {
                    if (stages_[j].name == name) {
                        found = j;
                        break;
                    }
                }
                if (found == kNone) {
                    return Status::failure("init stage '" + stages_[i].name + "' depends on unknown stage '" +
                                           name + "'");
                }
                deps[i].push_back(found);
            }
        }
        std::vector<bool> placed(count, false);
        order->clear();
        while (order->size() < count) {
            bool progressed = false;
            for (std::size_t i = 0; i < count && !progressed; ++i) {
                if (placed[i]) {
                    continue;
                }
                bool ready = true;
                for (std::size_t dep : deps[i]) {
                    if (!placed[dep]) {
                        ready = false;
                        break;
                    }
                }
                if (ready) {
                    placed[i] = true;
                    order->push_back(i);
                    progressed = true;
                }
            }
            if (!progressed) {
                std::string cycle;
                for (std::size_t i = 0; i < count; ++i) {
                    if (!placed[i]) {
                        cycle += (cycle.empty() ? "" : ", ") + stages_[i].name;
                    }
                }
                return Status::failure("init dependency cycle among: " + cycle);
            }
        }
        return Status::success();
    }

    std::vector<InitStage> stages_;
    std::vector<std::size_t> started_;  // indices into stages_, in start order
    InitReport report_;
    std::size_t current_ = kNone;  // position in report_.stages while a stage runs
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

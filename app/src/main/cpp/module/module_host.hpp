// BURHAN ENGINE — module host: dependency-aware initialization and teardown.
//
// ModuleHost is the single integration point between the module registry and the
// engine lifecycle. It deliberately is NOT a second lifecycle state machine: it owns
// no engine states, knows nothing about Engine, graphics phases or frames, and never
// blocks or waits on anything. The runtime lifecycle (owned by the parallel
// initialization/shutdown work) drives it:
//
//   1. During engine startup, registers every module descriptor (registry open).
//   2. Calls initializeAll(). On success the engine lifecycle proceeds; on failure it
//      aborts startup. Either way it must call shutdownAll() afterwards, which is a
//      safe no-op when there is nothing left to tear down.
//   3. During engine shutdown, calls shutdownAll() (or shutdownModule() for targeted
//      teardown). Retrying is safe: both calls are idempotent.
//
// Initialization semantics (all-or-nothing with rollback):
//   * The dependency graph is resolved first (module_graph.hpp). If resolution fails
//     (declaration errors, missing dependencies, cycles) nothing is initialized and
//     the report carries the full diagnostics.
//   * Modules initialize in the resolved (dependencies-first) order. A module whose
//     dependency is not Ready is marked Skipped and its initialize() is not called.
//   * If any module fails, every module that initialized successfully in this call is
//     shut down in reverse dependency order; the failing module is NOT shut down
//     (its initialize() is responsible for its own partial cleanup). Skipped modules
//     stay Skipped. A module whose rollback teardown throws stays Ready so the
//     unconditional shutdownAll() the lifecycle calls after a failed start retries it. The engine lifecycle receives a ModuleInitReport describing the
//     failing module, every reason, the rollback list and any cleanup failures.
//   * After initializeAll() returns, no module is in a "partially initialized" state:
//     each module is Ready (success), Failed/Skipped (failure, rolled back) or Shutdown
//     (it was rolled back).
//
// Shutdown semantics:
//   * Modules shut down in reverse dependency order: a module's teardown runs before
//     the teardown of the modules it depends on, so a dependency is never destroyed
//     while a dependent still exists.
//   * Only modules in Ready state are torn down. Failed/Skipped/Registered modules are
//     never sent to shutdown(). If a module's shutdown() throws, the module stays Ready
//     so a later shutdownAll() retries it, and the error is reported as a cleanup
//     failure. Teardown continues for the remaining modules.
//   * Repeated shutdownAll() calls are a no-op once nothing is Ready.
//
// Thread-safety: initializeAll()/shutdownAll() serialize on an internal mutex and are
// meant to be called from the main thread by the engine lifecycle. Queries
// (moduleState(), registry(), ...) are always safe.
#pragma once

#include <atomic>
#include <exception>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/error.hpp"
#include "core/log.hpp"
#include "core/result.hpp"
#include "module/module_graph.hpp"
#include "module/module_registry.hpp"

namespace burhan {

struct ModuleInitFailure {
    std::string module;
    std::string message;
};

struct ModuleWarning {
    std::string module;
    std::string message;
};

struct ModuleInitReport {
    bool success = false;
    // Set when initializeAll() is called while every registered module is already Ready.
    bool alreadyInitialized = false;
    // Non-empty when dependency resolution failed; in that case nothing was initialized.
    std::string orderError;
    // Full dependency resolution details (valid only when orderError is empty).
    ModuleDependencyResolution resolution;
    // The deterministic resolved order this run used (empty when resolution failed).
    std::vector<std::string> dependencyOrder;
    // Modules that initialized successfully in this call, in initialization order.
    std::vector<std::string> initialized;
    // Modules shut down during rollback, in rollback order (reverse dependency order).
    std::vector<std::string> rolledBack;
    // Modules never attempted because a dependency failed or was skipped, in order.
    std::vector<std::string> skipped;
    // Why modules failed. `module` is the failing module, `message` the reason.
    std::vector<ModuleInitFailure> failures;
    // Non-fatal warnings recorded during module initialization (degraded-mode fallbacks).
    std::vector<ModuleWarning> warnings;
    // shutdown() errors encountered while rolling back after a failure.
    std::vector<ModuleInitFailure> cleanupFailures;

    // One-line summary suitable for an engine log line or an editor console message.
    std::string summary() const;
};

struct ModuleShutdownReport {
    bool success = true;
    // Set when there was nothing to tear down (never initialized, or already torn down).
    bool nothingToDo = false;
    // Modules actually torn down, in teardown order (reverse dependency order).
    std::vector<std::string> shutdownOrder;
    // shutdown() errors, if any. Modules whose teardown failed remain Ready and are
    // retried on the next call.
    std::vector<ModuleInitFailure> cleanupFailures;

    std::string summary() const;
};

class ModuleHost {
public:
    ModuleHost() = default;
    ModuleHost(const ModuleHost&) = delete;
    ModuleHost& operator=(const ModuleHost&) = delete;

    // --- Registration / lookup (registration phase only) -----------------------
    ModuleRegistry& registry() { return registry_; }
    const ModuleRegistry& registry() const { return registry_; }
    Status registerModule(ModuleDescriptor descriptor) { return registry_.registerModule(std::move(descriptor)); }
    Status unregisterModule(std::string_view name) { return registry_.unregisterModule(name); }
    void setErrorReporter(ErrorReporter* reporter) { reporter_ = reporter; }
    void warn(std::string_view moduleName, std::string message) {
        registry_.addWarning(moduleName, message);
        if (reporter_ != nullptr) {
            reporter_->report(Error::make(ErrorCode::Unknown, ErrorCategory::Lifecycle,
                                          Severity::Warning, std::move(message),
                                          std::string(moduleName)));
        }
    }
    const ModuleInitReport& lastInitReport() const { return lastReport_; }

    // --- Status queries ---------------------------------------------------------
    std::optional<ModuleInfo> module(std::string_view name) const { return registry_.find(name); }
    // Unknown names report Registered (they were never initialized); combine with
    // contains()/module() when the distinction matters.
    ModuleState moduleState(std::string_view name) const {
        const std::optional<ModuleInfo> info = registry_.find(name);
        return info ? info->state : ModuleState::Registered;
    }
    std::optional<std::string> moduleLastError(std::string_view name) const {
        const std::optional<ModuleInfo> info = registry_.find(name);
        if (!info || info->lastError.empty()) {
            return std::nullopt;
        }
        return info->lastError;
    }
    bool fullyInitialized() const { return initialized_; }

    // Resolves the dependency graph without initializing anything (dry run). The
    // report's `resolution` member carries the full diagnostics when !ok.
    ModuleDependencyResolution resolution() const;

    // Initializes every registered module in dependency order. Idempotent: a repeated
    // call while everything is Ready reports alreadyInitialized and does not call
    // initialize() again. On failure, successfully initialized modules are rolled back
    // in reverse dependency order (see header comment) and the report identifies the
    // failing module, every reason and everything that was rolled back.
    ModuleInitReport initializeAll();

    // Tears down every Ready module in reverse dependency order. Idempotent: modules
    // already Shutdown are not touched again. Modules that fail to tear down are
    // reported in cleanupFailures and stay Ready for a later retry. Safe to call after
    // a failed initializeAll() (it is then a no-op).
    ModuleShutdownReport shutdownAll();

    // Tears down one module. Refuses (with a message naming the dependents) while any
    // other Ready module declares `name` as a dependency, so a module is never
    // destroyed under an active dependent.
    Status shutdownModule(std::string_view name);

private:
    // Tears down the modules in `order` (already reverse-dependency order), transitioning
    // each successfully torn down module to Shutdown. Exceptions are caught and reported.
    void tearDown(const std::vector<std::string>& order, ModuleShutdownReport& report);

    ModuleRegistry registry_;
    // Serializes initializeAll()/shutdownAll()/shutdownModule(); never taken by the
    // query methods, so queries stay safe during initialization.
    std::mutex serialize_;
    std::atomic<bool> initialized_{false};
    // Resolved order captured at the last successful initializeAll(); shutdownAll()
    // prefers it over re-resolving. Only accessed under serialize_.
    std::vector<std::string> lastInitOrder_;
    ModuleInitReport lastReport_;
    ErrorReporter* reporter_ = nullptr;
};

// ---------------------------------------------------------------------------
// Implementation (header-only; the engine compiles this as part of the host TU)
// ---------------------------------------------------------------------------

inline std::string ModuleInitReport::summary() const {
    if (alreadyInitialized) {
        return "module initialization already complete (" + std::to_string(dependencyOrder.size()) +
               " modules Ready)";
    }
    if (!orderError.empty()) {
        return "module dependency resolution failed: " + orderError;
    }
    if (success) {
        return "initialized " + std::to_string(initialized.size()) + " modules";
    }
    if (!failures.empty()) {
        return "module '" + failures.front().module + "' failed to initialize (" + failures.front().message +
               "); rolled back " + std::to_string(rolledBack.size()) + " modules";
    }
    if (!skipped.empty()) {
        return "module initialization skipped: dependency failure blocked " + std::to_string(skipped.size()) +
               " modules";
    }
    return "module initialization failed";
}

inline std::string ModuleShutdownReport::summary() const {
    if (nothingToDo) {
        return "module shutdown already complete (nothing to do)";
    }
    if (success) {
        return "shut down " + std::to_string(shutdownOrder.size()) + " modules";
    }
    return "module shutdown finished with " + std::to_string(cleanupFailures.size()) +
           " cleanup failure(s) in: " + (cleanupFailures.empty() ? std::string() : cleanupFailures.front().module);
}

inline ModuleDependencyResolution ModuleHost::resolution() const {
    return resolveModuleDependencies(registry_.dependencyNodes());
}

inline ModuleInitReport ModuleHost::initializeAll() {
    std::lock_guard<std::mutex> lock(serialize_);
    ModuleInitReport report;

    if (initialized_) {
        report.success = true;
        report.alreadyInitialized = true;
        report.dependencyOrder = lastInitOrder_;
        return report;
    }

    // A fresh attempt: the registry locks for the rest of its lifetime, and any modules
    // left over from an earlier failed attempt are put back to Registered.
    registry_.lock();
    registry_.resetForRetry();

    // --- Resolve the graph first: nothing may initialize with a broken graph. ----
    report.resolution = resolveModuleDependencies(registry_.dependencyNodes());
    if (!report.resolution.ok) {
        std::string message;
        const auto appendList = [&message](const char* header, const std::vector<std::string>& items) {
            if (items.empty()) {
                return;
            }
            if (!message.empty()) {
                message += "; ";
            }
            message += header;
            for (size_t i = 0; i < items.size(); ++i) {
                message += (i == 0 ? " " : ", ");
                message += items[i];
            }
        };
        appendList("invalid declarations:", report.resolution.declarationErrors);
        appendList("missing dependencies:", report.resolution.missingDependencies);
        appendList("modules in a dependency cycle:", report.resolution.circularModules);
        if (!report.resolution.cyclePath.empty()) {
            if (!message.empty()) {
                message += "; ";
            }
            message += "cycle witness: " + report.resolution.cyclePath;
        }
        report.orderError = std::move(message);
        BURHAN_ERROR("Modules", "dependency resolution failed: " << report.orderError);
        if (reporter_ != nullptr) {
            reporter_->report(Error::make(ErrorCode::DependencyError, ErrorCategory::Dependency,
                                          Severity::Error, report.orderError, "modules"));
        }
        lastReport_ = report;
        return report;
    }
    report.dependencyOrder = report.resolution.order;

    // --- Initialize in dependencies-first order. --------------------------------
    for (const std::string& name : report.dependencyOrder) {
        std::optional<ModuleInfo> info = registry_.find(name);
        if (!info) {
            continue;  // defensive; the order was built from the same registry
        }
        const ModuleDescriptor& descriptor = info->descriptor;
        // Never initialize a module whose required dependency is not Ready.
        bool blocked = false;
        for (const std::string& dep : descriptor.dependencies) {
            const ModuleState depState = moduleState(dep);
            if (depState != ModuleState::Ready) {
                std::string reason = "dependency '" + dep + "' is not Ready (state: " +
                                     moduleStateName(depState) + ")";
                registry_.setState(name, ModuleState::Skipped, std::move(reason));
                report.skipped.push_back(name);
                blocked = true;
                break;
            }
        }
        if (blocked) {
            continue;
        }

        registry_.noteInitializeCall(name);
        registry_.setState(name, ModuleState::Initializing, std::string());

        Status status;
        try {
            status = descriptor.initialize(descriptor.context);
        } catch (const std::exception& error) {
            status = Status::failure(std::string("uncaught exception: ") + error.what());
        } catch (...) {
            status = Status::failure("uncaught non-standard exception");
        }

        if (const std::optional<ModuleInfo> updated = registry_.find(name); updated) {
            for (const std::string& w : updated->warnings) {
                report.warnings.push_back(ModuleWarning{name, w});
            }
        }

        if (status) {
            registry_.setState(name, ModuleState::Ready, std::string());
            report.initialized.push_back(name);
        } else {
            registry_.setState(name, ModuleState::Failed, status.error);
            report.failures.push_back(ModuleInitFailure{name, status.error});
            BURHAN_ERROR("Modules", "module '" << name << "' failed to initialize: " << status.error);
            if (reporter_ != nullptr) {
                reporter_->report(Error::make(ErrorCode::Internal, ErrorCategory::Lifecycle,
                                              Severity::Error, status.error, name,
                                              "module initialization"));
            }
        }
    }

    // --- All-or-nothing: roll back on any failure. ------------------------------
    if (!report.failures.empty()) {
        std::vector<std::string> rollback;
        rollback.reserve(report.initialized.size());
        for (auto it = report.initialized.rbegin(); it != report.initialized.rend(); ++it) {
            const std::string& name = *it;
            std::optional<ModuleInfo> info = registry_.find(name);
            bool tornDown = true;
            if (info && info->descriptor.shutdown != nullptr) {
                registry_.noteShutdownCall(name);
                try {
                    info->descriptor.shutdown(info->descriptor.context);
                } catch (const std::exception& error) {
                    tornDown = false;
                    report.cleanupFailures.push_back(
                        ModuleInitFailure{name, std::string("rollback shutdown threw: ") + error.what()});
                } catch (...) {
                    tornDown = false;
                    report.cleanupFailures.push_back(ModuleInitFailure{name, "rollback shutdown threw"});
                }
            }
            // A module whose rollback teardown failed stays Ready so the unconditional
            // shutdownAll() the lifecycle calls after a failed start retries it.
            if (tornDown) {
                registry_.setState(name, ModuleState::Shutdown, std::string());
                rollback.push_back(name);
            }
        }
        report.rolledBack = std::move(rollback);
        report.success = false;
        if (!report.cleanupFailures.empty()) {
            BURHAN_ERROR("Modules", "rollback reported " << report.cleanupFailures.size() << " cleanup failure(s)");
            if (reporter_ != nullptr) {
                for (const auto& cf : report.cleanupFailures) {
                    reporter_->report(Error::make(ErrorCode::Internal, ErrorCategory::Lifecycle,
                                                  Severity::Error, cf.message, cf.module,
                                                  "module rollback"));
                }
            }
        }
        lastReport_ = report;
        return report;
    }

    initialized_ = true;
    lastInitOrder_ = report.dependencyOrder;
    report.success = true;
    lastReport_ = report;
    BURHAN_INFO("Modules", "initialized " << report.initialized.size() << " modules");
    return report;
}

inline ModuleShutdownReport ModuleHost::shutdownAll() {
    std::lock_guard<std::mutex> lock(serialize_);
    ModuleShutdownReport report;

    // Prefer the order captured at the last successful initialization; otherwise
    // re-resolve the current graph. Either way we tear down in reverse order.
    std::vector<std::string> order = lastInitOrder_;
    if (order.empty()) {
        const ModuleDependencyResolution resolved = resolveModuleDependencies(registry_.dependencyNodes());
        if (resolved.ok) {
            order = resolved.order;
        } else {
            // Should not happen (registrations cannot change after lock), but never leak a
            // broken order into teardown: fall back to reverse registration order.
            order = registry_.names();
        }
    }

    std::vector<std::string> reverseOrder(order.rbegin(), order.rend());
    tearDown(reverseOrder, report);
    initialized_ = false;
    if (report.shutdownOrder.empty() && report.cleanupFailures.empty()) {
        report.nothingToDo = true;
    }
    if (!report.cleanupFailures.empty()) {
        report.success = false;
        BURHAN_ERROR("Modules", "module shutdown reported " << report.cleanupFailures.size() << " cleanup failure(s)");
    } else {
        BURHAN_INFO("Modules", "shut down " << report.shutdownOrder.size() << " modules");
    }
    return report;
}

inline void ModuleHost::tearDown(const std::vector<std::string>& order, ModuleShutdownReport& report) {
    for (const std::string& name : order) {
        std::optional<ModuleInfo> info = registry_.find(name);
        if (!info) {
            continue;
        }
        if (info->state != ModuleState::Ready) {
            continue;  // Failed/Skipped/Registered/Shutdown modules have nothing to release
        }
        if (info->descriptor.shutdown == nullptr) {
            registry_.setState(name, ModuleState::Shutdown, std::string());
            report.shutdownOrder.push_back(name);
            continue;
        }
        registry_.noteShutdownCall(name);
        try {
            info->descriptor.shutdown(info->descriptor.context);
            registry_.setState(name, ModuleState::Shutdown, std::string());
            report.shutdownOrder.push_back(name);
        } catch (const std::exception& error) {
            // Leave the module Ready so a later shutdownAll() retries it; teardown
            // continues for the remaining modules.
            report.cleanupFailures.push_back(
                ModuleInitFailure{name, std::string("shutdown threw: ") + error.what()});
        } catch (...) {
            report.cleanupFailures.push_back(ModuleInitFailure{name, "shutdown threw"});
        }
    }
}

inline Status ModuleHost::shutdownModule(std::string_view name) {
    std::lock_guard<std::mutex> lock(serialize_);
    std::optional<ModuleInfo> info = registry_.find(name);
    if (!info) {
        return Status::failure("module '" + std::string(name) + "' is not registered");
    }
    if (info->state == ModuleState::Shutdown) {
        return Status::success();  // idempotent
    }
    if (info->state != ModuleState::Ready) {
        return Status::failure("module '" + std::string(name) + "' is not initialized (state: " +
                               moduleStateName(info->state) + ")");
    }
    // A module must not be destroyed while an active dependent still exists.
    std::vector<std::string> activeDependents;
    for (const ModuleInfo& other : registry_.snapshot()) {
        if (other.descriptor.name == info->descriptor.name) {
            continue;
        }
        if (other.state != ModuleState::Ready) {
            continue;
        }
        for (const std::string& dep : other.descriptor.dependencies) {
            if (dep == info->descriptor.name) {
                activeDependents.push_back(other.descriptor.name);
                break;
            }
        }
    }
    if (!activeDependents.empty()) {
        std::string message = "cannot shut down '" + info->descriptor.name + "': still required by ";
        for (size_t i = 0; i < activeDependents.size(); ++i) {
            message += (i == 0 ? "" : ", ");
            message += "'" + activeDependents[i] + "'";
        }
        return Status::failure(std::move(message));
    }
    if (info->descriptor.shutdown != nullptr) {
        registry_.noteShutdownCall(info->descriptor.name);
        try {
            info->descriptor.shutdown(info->descriptor.context);
        } catch (const std::exception& error) {
            return Status::failure("module '" + info->descriptor.name +
                                   "' shutdown threw: " + error.what());
        } catch (...) {
            return Status::failure("module '" + info->descriptor.name + "' shutdown threw");
        }
    }
    registry_.setState(info->descriptor.name, ModuleState::Shutdown, std::string());
    return Status::success();
}

}  // namespace burhan

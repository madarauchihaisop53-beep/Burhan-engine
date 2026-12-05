// BURHAN ENGINE — module/system registration.
//
// A centralized, extensible registry for engine modules (Core, Memory, Job System,
// Platform, RHI, Renderer, Asset Manager, Scene/World, Physics, Animation, Audio,
// Input, Scripting, AI and Editor systems). New modules are added by a single call
// to registerModule() at startup; nothing here hardcodes a module list, and no other
// core file needs to change to introduce one.
//
// What this registry owns:
//   * Unique, validated module names (lowercase: letters, digits, '.', '_', '-';
//     first character alphanumeric; max 64 characters).
//   * Module metadata: display name, version, free function pointers and the
//     caller-owned context pointer.
//   * Dependency declarations (by name) — resolved by module_graph.hpp.
//   * Lifetime tracking: every module carries a ModuleState plus initialization and
//     shutdown call counters and the last error string.
//   * Registration validation, duplicate detection, safe lookup.
//   * Registration phases: the registry is Open until initialization begins, then it
//     is Locked for the rest of its lifetime. Registering after initialization has
//     started is rejected with a clear error (see docs/MODULE_REGISTRY.md).
//
// What this registry does NOT own:
//   * The module objects themselves. `context` is borrowed; the registering side
//     (typically Engine) owns it and must keep it alive until the module is shut
//     down. The registry stores plain data, never pointers to owned objects.
//   * The engine lifecycle state machine. Engine initialization/shutdown/lifecycle is
//     owned by the runtime lifecycle; this file only tracks module state.
//
// Thread-safety: every public method takes an internal mutex. Initialization, however,
// is a main-thread operation driven by ModuleHost::initializeAll(); the registry does
// not support concurrent initialization of the same module.
#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "core/result.hpp"
#include "module/module_graph.hpp"

namespace burhan {

enum class ModuleState : std::uint8_t {
    Registered = 0,    // registered with the registry, not initialized
    Initializing = 1,  // initialization in progress (only observable from inside initialize)
    Ready = 2,         // initialized successfully; shutdown will be called on teardown
    Failed = 3,        // initialization was attempted and failed
    Skipped = 4,       // never attempted: a required dependency failed or was skipped
    Shutdown = 5,      // shutdown completed (including modules rolled back after a failure)
};

inline const char* moduleStateName(ModuleState state) {
    switch (state) {
        case ModuleState::Registered: return "Registered";
        case ModuleState::Initializing: return "Initializing";
        case ModuleState::Ready: return "Ready";
        case ModuleState::Failed: return "Failed";
        case ModuleState::Skipped: return "Skipped";
        case ModuleState::Shutdown: return "Shutdown";
    }
    return "Unknown";
}

// Streams the moduleStateName() for diagnostics, test logging and engine logs.
inline std::ostream& operator<<(std::ostream& stream, ModuleState state) { return stream << moduleStateName(state); }

struct ModuleDescriptor {
    std::string name;             // unique, validated (see validateModuleName)
    std::string displayName;      // optional; defaults to `name` when empty
    std::string version;          // optional free-form version string ("1.0.0", "2026.12", ...)
    std::vector<std::string> dependencies;  // names of required modules, initialized first
    // Initialization entry point. Must not throw for ordinary failures; if it throws,
    // the exception is caught and reported as a module failure. On failure it must free
    // whatever it allocated — the host will not call shutdown() for a module that did
    // not reach Ready.
    Status (*initialize)(void* context) = nullptr;
    // Optional teardown. Called in reverse dependency order when the module is Ready.
    // Exceptions are caught, reported as cleanup failures and the module stays Ready so
    // the next shutdown request retries it.
    void (*shutdown)(void* context) = nullptr;
    // Caller-owned context handed to initialize/shutdown. Not owned by the registry;
    // must outlive the module's last shutdown call. The registry never dereferences it.
    void* context = nullptr;
};

struct ModuleInfo {
    ModuleDescriptor descriptor;  // displayName normalized to `name` when empty
    ModuleState state = ModuleState::Registered;
    std::string lastError;        // last initialization/shutdown error, empty when none
    std::vector<std::string> warnings;  // non-fatal degraded-mode warnings from latest init
    std::uint32_t initCalls = 0;      // number of times initialize() was entered
    std::uint32_t shutdownCalls = 0;  // number of times shutdown() was called
};

// Validates a module name: 1–64 chars, lowercase letters, digits, '.', '_' or '-',
// first character alphanumeric. Returns an empty string when valid, otherwise a
// description of the problem.
inline std::string validateModuleName(const std::string& name) {
    if (name.empty()) {
        return "name is empty";
    }
    if (name.size() > 64) {
        return "name is longer than 64 characters";
    }
    const auto isNameChar = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
    };
    const char first = name.front();
    const bool firstAlphaNum = (first >= 'a' && first <= 'z') || (first >= '0' && first <= '9');
    if (!firstAlphaNum) {
        return "name must start with a lowercase letter or digit (got '" + std::string(1, first) + "')";
    }
    for (const char c : name) {
        if (!isNameChar(c)) {
            return std::string("invalid character '") + c +
                   "' (allowed: lowercase letters, digits, '.', '_', '-')";
        }
    }
    return std::string();
}

// Validates a descriptor (before registration). Returns a list of problems; empty
// means the descriptor is valid and registrable.
inline std::vector<std::string> validateModuleDescriptor(const ModuleDescriptor& descriptor) {
    std::vector<std::string> problems;

    if (const std::string nameError = validateModuleName(descriptor.name); !nameError.empty()) {
        problems.push_back("invalid name: " + nameError);
    }
    if (descriptor.initialize == nullptr) {
        problems.push_back("no initialize function (ModuleDescriptor::initialize is null)");
    }
    // Dependencies must at least be well formed: non-empty, valid module-name format
    // and no duplicates. A dependency on a not-yet-registered module is legal and is
    // only reported during graph resolution (registering in any order must work).
    std::unordered_map<std::string, int> seen;
    for (const std::string& dep : descriptor.dependencies) {
        if (dep.empty()) {
            problems.push_back("dependency list contains an empty entry");
            continue;
        }
        if (const std::string depError = validateModuleName(dep); !depError.empty()) {
            problems.push_back("dependency '" + dep + "' is not a valid module name: " + depError);
            continue;
        }
        if (++seen[dep] > 1) {
            problems.push_back("dependency '" + dep + "' is listed more than once");
        }
    }
    return problems;
}

class ModuleRegistry {
public:
    ModuleRegistry() = default;
    ModuleRegistry(const ModuleRegistry&) = delete;
    ModuleRegistry& operator=(const ModuleRegistry&) = delete;

    // --- Registration ---------------------------------------------------------
    // Validates and registers a module. Fails (with a joined, human-readable message)
    // when the descriptor is invalid, the name is taken or the registry is locked.
    Status registerModule(ModuleDescriptor descriptor) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (locked_) {
            return Status::failure("registry is locked: initialization has begun; " +
                                    std::string("module '") + descriptor.name + "' cannot be registered");
        }
        if (const std::vector<std::string> problems = validateModuleDescriptor(descriptor);
            !problems.empty()) {
            std::string message = "invalid module descriptor for '" + descriptor.name + "': ";
            for (size_t i = 0; i < problems.size(); ++i) {
                if (i != 0) {
                    message += "; ";
                }
                message += problems[i];
            }
            return Status::failure(std::move(message));
        }
        if (indexByName_.find(descriptor.name) != indexByName_.end()) {
            return Status::failure("module '" + descriptor.name + "' is already registered");
        }
        if (descriptor.displayName.empty()) {
            descriptor.displayName = descriptor.name;
        }
        auto record = std::make_unique<ModuleInfo>();
        record->descriptor = std::move(descriptor);
        indexByName_.emplace(record->descriptor.name, records_.size());
        liveSlots_.push_back(records_.size());
        records_.push_back(std::move(record));
        return Status::success();
    }

    // Removes a module. Only legal while the module has never been initialized and no
    // other registered module depends on it. Engine modules are normally registered
    // once at startup and never unregistered individually; shutdownAll() is the teardown
    // path.
    Status unregisterModule(std::string_view name) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (locked_) {
            return Status::failure("registry is locked: initialization has begun; '" + std::string(name) +
                                    "' cannot be unregistered");
        }
        const auto found = indexByName_.find(std::string(name));
        if (found == indexByName_.end()) {
            return Status::failure("module '" + std::string(name) + "' is not registered");
        }
        const size_t slot = found->second;
        ModuleInfo* record = records_[slot].get();
        if (record == nullptr) {
            return Status::failure("module '" + std::string(name) + "' is not registered");  // defensive
        }
        if (record->state != ModuleState::Registered) {
            return Status::failure("module '" + record->descriptor.name +
                                    "' has already been initialized and cannot be unregistered");
        }
        for (const auto& other : records_) {
            if (other == nullptr) {
                continue;
            }
            for (const std::string& dep : other->descriptor.dependencies) {
                if (dep == record->descriptor.name) {
                    return Status::failure("module '" + other->descriptor.name +
                                            "' depends on '" + record->descriptor.name +
                                            "'; unregister the dependent first");
                }
            }
        }
        const std::string removedName = record->descriptor.name;
        records_[slot].reset();
        indexByName_.erase(found);
        liveSlots_.erase(std::remove(liveSlots_.begin(), liveSlots_.end(), slot), liveSlots_.end());
        (void)removedName;
        return Status::success();
    }

    // --- Lookup ---------------------------------------------------------------
    std::optional<ModuleInfo> find(std::string_view name) const {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = indexByName_.find(std::string(name));
        if (found == indexByName_.end()) {
            return std::nullopt;
        }
        const ModuleInfo* record = records_[found->second].get();
        if (record == nullptr) {
            return std::nullopt;  // defensive; tombstones are erased from the map
        }
        return *record;  // value copy: no pointers into the registry escape
    }

    bool contains(std::string_view name) const {
        std::lock_guard<std::mutex> lock(mutex_);
        return indexByName_.find(std::string(name)) != indexByName_.end();
    }

    // All live modules, in registration order.
    std::vector<ModuleInfo> snapshot() const {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<ModuleInfo> result;
        result.reserve(liveSlots_.size());
        for (const size_t slot : liveSlots_) {
            const ModuleInfo* record = records_[slot].get();
            if (record != nullptr) {
                result.push_back(*record);
            }
        }
        return result;
    }

    std::vector<std::string> names() const {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<std::string> result;
        result.reserve(liveSlots_.size());
        for (const size_t slot : liveSlots_) {
            const ModuleInfo* record = records_[slot].get();
            if (record != nullptr) {
                result.push_back(record->descriptor.name);
            }
        }
        return result;
    }

    std::size_t size() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return liveSlots_.size();
    }

    bool locked() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return locked_;
    }

    // Idempotent. Called by ModuleHost when initialization begins; from then on the
    // registry rejects registerModule/unregisterModule for its lifetime.
    void lock() {
        std::lock_guard<std::mutex> lock(mutex_);
        locked_ = true;
    }

    // --- Lifetime transitions (used by the host; public so tests can assert) ----
    bool setState(std::string_view name, ModuleState state, std::string error) {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = indexByName_.find(std::string(name));
        if (found == indexByName_.end()) {
            return false;
        }
        ModuleInfo* record = records_[found->second].get();
        if (record == nullptr) {
            return false;
        }
        record->state = state;
        record->lastError = std::move(error);
        return true;
    }

    void noteInitializeCall(std::string_view name) {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = indexByName_.find(std::string(name));
        if (found != indexByName_.end() && records_[found->second] != nullptr) {
            ++records_[found->second]->initCalls;
        }
    }

    void noteShutdownCall(std::string_view name) {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = indexByName_.find(std::string(name));
        if (found != indexByName_.end() && records_[found->second] != nullptr) {
            ++records_[found->second]->shutdownCalls;
        }
    }

    void addWarning(std::string_view name, std::string warning) {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto found = indexByName_.find(std::string(name));
        if (found != indexByName_.end() && records_[found->second] != nullptr) {
            records_[found->second]->warnings.push_back(std::move(warning));
        }
    }

    // Resets Failed/Skipped/Shutdown modules back to Registered and clears their
    // lastError. Call counters are kept (they describe lifetime, not health). Called by
    // ModuleHost::initializeAll() at the start of a fresh attempt.
    void resetForRetry() {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& record : records_) {
            if (record == nullptr) {
                continue;
            }
            if (record->state != ModuleState::Registered && record->state != ModuleState::Initializing) {
                record->state = ModuleState::Registered;
                record->lastError.clear();
                record->warnings.clear();
            }
        }
    }

    // Builds the graph-resolution input for the currently registered modules.
    std::vector<ModuleDependencyNode> dependencyNodes() const {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<ModuleDependencyNode> nodes;
        nodes.reserve(liveSlots_.size());
        for (const size_t slot : liveSlots_) {
            const ModuleInfo* record = records_[slot].get();
            if (record != nullptr) {
                nodes.push_back(ModuleDependencyNode{record->descriptor.name, record->descriptor.dependencies});
            }
        }
        return nodes;
    }

private:
    mutable std::mutex mutex_;
    std::vector<std::unique_ptr<ModuleInfo>> records_;  // slots are never reused; tombstoned on unregister
    std::vector<std::size_t> liveSlots_;                // slots of live records, in registration order
    std::unordered_map<std::string, std::size_t> indexByName_;
    bool locked_ = false;
};

}  // namespace burhan

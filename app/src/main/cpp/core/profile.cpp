#include "core/profile.hpp"

#include <algorithm>
#include <mutex>

namespace burhan {

struct ProfilerThreadStorage;  // per-thread accumulators, defined below

namespace {

// The registry is intentionally leaked: thread-local storages unregister from their destructors,
// and that can happen during static destruction. A never-destroyed registry cannot be used after
// it is gone.
struct Registry {
    std::mutex mutex;
    std::vector<ProfilerThreadStorage*> storages;
    // Contributions from threads that ended (job pools, import workers) before the frame ended.
    // Without this, a worker that finishes its work and exits would take its samples with it.
    std::array<Profiler::Slot, 64> retired{};
    size_t retiredUsed = 0;
};

Registry& registry() {
    static Registry* instance = new Registry();
    return *instance;
}

double elapsedMilliseconds(std::chrono::steady_clock::time_point start) {
    const auto now = std::chrono::steady_clock::now();
    return std::chrono::duration<double, std::milli>(now - start).count();
}

}  // namespace

// Defined at namespace scope so thread-local destructors can reach the registry.
struct ProfilerThreadStorage {
    std::array<Profiler::Slot, 32> slots{};
    size_t used = 0;
    std::array<Profiler::OpenZone, 64> open{};
    size_t depth = 0;

    ProfilerThreadStorage() {
        Registry& reg = registry();
        std::lock_guard<std::mutex> lock(reg.mutex);
        reg.storages.push_back(this);
    }
    ~ProfilerThreadStorage() {
        Registry& reg = registry();
        std::lock_guard<std::mutex> lock(reg.mutex);
        // Donate this thread's accumulation to the frame before disappearing.
        for (size_t i = 0; i < used; ++i) {
            const char* name = slots[i].name;
            if (name == nullptr) {
                continue;
            }
            bool merged = false;
            for (size_t j = 0; j < reg.retiredUsed; ++j) {
                if (reg.retired[j].name == name) {
                    reg.retired[j].milliseconds += slots[i].milliseconds;
                    reg.retired[j].calls += slots[i].calls;
                    merged = true;
                    break;
                }
            }
            if (!merged && reg.retiredUsed < reg.retired.size()) {
                reg.retired[reg.retiredUsed++] = slots[i];
            }
        }
        reg.storages.erase(std::remove(reg.storages.begin(), reg.storages.end(), this),
                           reg.storages.end());
    }
};

struct Profiler::ThreadState {
    ProfilerThreadStorage storage;
};

Profiler::ThreadState& Profiler::state() {
    static thread_local ThreadState instance;
    return instance;
}

Profiler& Profiler::instance() {
    static Profiler profiler;
    return profiler;
}

void Profiler::beginFrame() {
    // The published snapshot belongs to the previous frame; a disabled profiler must report
    // nothing rather than stale numbers.
    lastFrame_.clear();
    lastFrameMs_ = 0.0;
    if (!enabled_) {
        return;
    }
    frameStart_ = std::chrono::steady_clock::now();
    Registry& reg = registry();
    std::lock_guard<std::mutex> lock(reg.mutex);
    reg.retiredUsed = 0;
    for (ProfilerThreadStorage* storage : reg.storages) {
        for (size_t i = 0; i < storage->used; ++i) {
            storage->slots[i] = Slot{};
        }
        storage->used = 0;
        storage->depth = 0;
    }
}

double Profiler::endFrame() {
    if (!enabled_) {
        return 0.0;
    }
    std::vector<Sample> merged;
    lastFrameMs_ = elapsedMilliseconds(frameStart_);

    Registry& reg = registry();
    {
        std::lock_guard<std::mutex> lock(reg.mutex);
        for (ProfilerThreadStorage* storage : reg.storages) {
            for (size_t i = 0; i < storage->used; ++i) {
                const Slot& slot = storage->slots[i];
                if (slot.name == nullptr) {
                    continue;
                }
                auto it = std::find_if(merged.begin(), merged.end(), [&slot](const Sample& sample) {
                    return sample.name == slot.name;
                });
                if (it == merged.end()) {
                    merged.push_back(Sample{slot.name, slot.milliseconds, slot.calls});
                } else {
                    it->milliseconds += slot.milliseconds;
                    it->calls += slot.calls;
                }
            }
        }
        for (size_t i = 0; i < reg.retiredUsed; ++i) {
            const Slot& slot = reg.retired[i];
            auto it = std::find_if(merged.begin(), merged.end(), [&slot](const Sample& sample) {
                return sample.name == slot.name;
            });
            if (it == merged.end()) {
                merged.push_back(Sample{slot.name, slot.milliseconds, slot.calls});
            } else {
                it->milliseconds += slot.milliseconds;
                it->calls += slot.calls;
            }
        }
    }
    std::sort(merged.begin(), merged.end(), [](const Sample& a, const Sample& b) {
        return a.milliseconds > b.milliseconds;
    });
    lastFrame_ = std::move(merged);
    return lastFrameMs_;
}

void Profiler::push(const char* name) {
    if (!enabled_) {
        return;
    }
    ProfilerThreadStorage& storage = state().storage;
    if (storage.depth >= kMaxDepth) {
        return;
    }
    storage.open[storage.depth++] = OpenZone{name, std::chrono::steady_clock::now()};
}

void Profiler::pop() {
    if (!enabled_) {
        return;
    }
    ProfilerThreadStorage& storage = state().storage;
    if (storage.depth == 0) {
        return;
    }
    const OpenZone zone = storage.open[--storage.depth];
    addToCurrentSlot(zone.name, elapsedMilliseconds(zone.start));
}

void Profiler::addToCurrentSlot(const char* name, double milliseconds) {
    ProfilerThreadStorage& storage = state().storage;
    for (size_t i = 0; i < storage.used; ++i) {
        if (storage.slots[i].name == name) {
            storage.slots[i].milliseconds += milliseconds;
            storage.slots[i].calls += 1;
            return;
        }
    }
    if (storage.used >= kSlotsPerThread) {
        return;
    }
    storage.slots[storage.used++] = Slot{name, milliseconds, 1};
}

std::vector<Profiler::Sample> Profiler::samples() const {
    return lastFrame_;
}

double Profiler::frameMilliseconds() const {
    return lastFrameMs_;
}

}  // namespace burhan

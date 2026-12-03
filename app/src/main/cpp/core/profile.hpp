// Frame profiling: named CPU zones and counters, aggregated per frame.
//
// Why this exists: the engine reports draw calls and triangles but not where the frame time goes,
// and the M3 assessment had to reconstruct costs from throwaway benchmarks. Every subsystem now
// reports its own time, and EditorSession/`stats` exposes the breakdown, so "the editor stutters"
// stops being a guess.
//
// Design constraints:
//   * A zone must be cheap enough to leave in place: two clock reads plus a thread-local slot
//     lookup. No allocation, no mutex on the hot path.
//   * Zones may run on any thread (jobs, render). Each thread accumulates into its own storage and
//     the frame boundary merges them once.
//   * Names are string literals owned by the caller and compared by pointer first.
#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace burhan {

class Profiler {
public:
    struct Sample {
        const char* name = "";
        double milliseconds = 0.0;
        uint64_t calls = 0;
    };

    static Profiler& instance();

    // Frame boundary. beginFrame() clears the accumulators, endFrame() merges every thread's
    // accumulation into the published snapshot. endFrame() returns the frame's wall time in ms.
    void beginFrame();
    double endFrame();

    void push(const char* name);
    void pop();

    bool enabled() const { return enabled_; }
    void setEnabled(bool enabled) { enabled_ = enabled; }

    // Snapshot of the last completed frame (sorted by descending time).
    std::vector<Sample> samples() const;
    double frameMilliseconds() const;

    struct Scope {
        explicit Scope(const char* name) { Profiler::instance().push(name); }
        ~Scope() { Profiler::instance().pop(); }
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
    };

    struct Slot {
        const char* name = nullptr;
        double milliseconds = 0.0;
        uint64_t calls = 0;
    };
    struct OpenZone {
        const char* name = nullptr;
        std::chrono::steady_clock::time_point start{};
    };

private:
    Profiler() = default;

    static constexpr size_t kSlotsPerThread = 32;
    static constexpr size_t kMaxDepth = 64;

    void addToCurrentSlot(const char* name, double milliseconds);

    bool enabled_ = true;
    std::chrono::steady_clock::time_point frameStart_{};
    std::vector<Sample> lastFrame_;
    double lastFrameMs_ = 0.0;

    // Per-thread state (definition in the .cpp).
    struct ThreadState;
    static ThreadState& state();
};

// Zone helper: unique variable name per line.
#define BURHAN_PROFILE_CONCAT_(a, b) a##b
#define BURHAN_PROFILE_CONCAT(a, b) BURHAN_PROFILE_CONCAT_(a, b)
#define BURHAN_PROFILE(name) ::burhan::Profiler::Scope BURHAN_PROFILE_CONCAT(burhan_zone_, __LINE__) { name }

}  // namespace burhan

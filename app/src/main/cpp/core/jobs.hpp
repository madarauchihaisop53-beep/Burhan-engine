// Jobs: a fixed worker pool with parallel-for.
//
// Scope of this first slice (approved M3 step): a deterministic, allocation-free-after-warmup
// parallel-for used by work that splits cleanly into independent ranges. There is no dependency
// graph and no work stealing yet; those arrive with the systems that need them (asset import,
// animation, physics) and will extend this file rather than replace it.
//
// Guarantees the rest of the engine relies on:
//   * parallelFor() blocks until every range is complete. Waiters never see partial work.
//   * Ranges are disjoint and fixed by (count, grain), so writing results into per-range slots
//     produces identical output regardless of thread timing. Determinism is the caller's contract
//     (write only inside your range), and the tests enforce it.
//   * Calling from a worker thread runs the work inline on that thread instead of waiting for
//     workers that are busy inside the same dispatch - no deadlock, no nested pool.
//   * A dispatch leaves the caller's stack only after every worker has stopped touching it:
//     participation is counted under the pool mutex, so a worker cannot enter a dispatch that is
//     about to be destroyed. (ThreadSanitizer found exactly that use-after-scope in the first
//     version of this file; the protocol below is what fixed it.)
//   * Shutdown joins every thread; a destroyed JobSystem never touches worker state again.
#pragma once

#include <atomic>
#include <condition_variable>
#include <memory>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <system_error>
#include <thread>
#include <type_traits>
#include <vector>

namespace burhan {

class JobSystem {
public:
    // 0 selects max(1, hardware_concurrency - 1): keep one core for the frame thread.
    explicit JobSystem(uint32_t workerCount = 0);
    ~JobSystem();

    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    // Splits [0, count) into ranges of `grain` and runs fn(begin, end) for each range on the pool
    // and on the calling thread. Blocks until all ranges are done. `grain` is clamped to >= 1.
    template <typename Fn>
    void parallelFor(size_t count, size_t grain, Fn&& fn) {
        if (count == 0) {
            return;
        }
        if (grain == 0) {
            grain = 1;
        }
        Dispatch dispatch;
        dispatch.ctx = static_cast<void*>(std::addressof(fn));
        dispatch.call = [](void* ctx, size_t begin, size_t end) {
            (*static_cast<std::remove_reference_t<Fn>*>(ctx))(begin, end);
        };
        dispatch.count = count;
        dispatch.grain = grain;
        dispatch.totalChunks = (count + grain - 1) / grain;
        dispatch.next.store(0, std::memory_order_relaxed);
        dispatch.remaining.store(dispatch.totalChunks, std::memory_order_relaxed);
        run(dispatch);
    }

    uint32_t workerCount() const { return static_cast<uint32_t>(workers_.size()); }
    bool currentThreadIsWorker() const { return workerIndex_ >= 0; }

    struct Stats {
        uint64_t dispatches = 0;   // parallelFor calls that actually fanned out
        uint64_t chunks = 0;       // ranges executed
        uint64_t inlineRuns = 0;   // dispatches executed inline (nested or single-chunk)
    };
    Stats stats() const;

private:
    struct Dispatch {
        void* ctx = nullptr;
        void (*call)(void*, size_t, size_t) = nullptr;
        size_t count = 0;
        size_t grain = 1;
        size_t totalChunks = 0;
        std::atomic<size_t> next{0};
        std::atomic<size_t> remaining{0};
        // Threads currently inside executeChunks for this dispatch, including the dispatcher.
        // Only touched while holding the pool mutex, except for the dispatcher's own wait.
        size_t participants = 0;
    };

    void run(Dispatch& dispatch);
    void workerLoop(int index);
    void executeChunks(Dispatch& dispatch);

    std::vector<std::thread> workers_;
    // Guards `active_`, `stopping_`, and every dispatch's `participants` counter.
    std::mutex mutex_;
    std::condition_variable wake_;
    std::condition_variable done_;
    Dispatch* active_ = nullptr;
    bool stopping_ = false;

    // Per-thread marker so nested dispatches can run inline.
    static thread_local int workerIndex_;

    std::atomic<uint64_t> dispatchCount_{0};
    std::atomic<uint64_t> chunkCount_{0};
    std::atomic<uint64_t> inlineCount_{0};
};

}  // namespace burhan

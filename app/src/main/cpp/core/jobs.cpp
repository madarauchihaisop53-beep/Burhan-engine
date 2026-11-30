#include "core/jobs.hpp"

#include <algorithm>

#include "core/log.hpp"

namespace burhan {
namespace {
constexpr const char* kTag = "jobs";
}  // namespace

thread_local int JobSystem::workerIndex_ = -1;

JobSystem::JobSystem(uint32_t workerCount) {
    if (workerCount == 0) {
        const uint32_t hardware = std::thread::hardware_concurrency();
        workerCount = hardware > 1 ? hardware - 1 : 1;
    }
    // A phone does not benefit from 15 idle threads on a 4-chunk workload, and a 1-worker pool
    // still keeps the frame thread free for its own share of the work.
    workerCount = std::min<uint32_t>(workerCount, 16);
    workers_.reserve(workerCount);
    for (uint32_t i = 0; i < workerCount; ++i) {
        try {
            workers_.emplace_back([this, i]() { workerLoop(static_cast<int>(i)); });
        } catch (const std::system_error& error) {
            // Thread creation can fail under memory pressure; the pool degrades to fewer workers
            // and parallelFor still completes on the calling thread.
            BURHAN_WARN(kTag, "worker " << i << " could not start: " << error.what());
            break;
        }
    }
    BURHAN_INFO(kTag, "job system ready with " << workers_.size() << " worker(s)");
}

JobSystem::~JobSystem() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
        active_ = nullptr;
    }
    wake_.notify_all();
    for (auto& worker : workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }
}

void JobSystem::run(Dispatch& dispatch) {
    // Inline when there is only one chunk, when the pool is empty, or when we are already inside a
    // dispatch on a worker thread (a nested dispatch must never wait on the pool it is running in).
    if (dispatch.totalChunks <= 1 || workers_.empty() || currentThreadIsWorker()) {
        inlineCount_.fetch_add(1, std::memory_order_relaxed);
        executeChunks(dispatch);
        return;
    }

    {
        std::unique_lock<std::mutex> lock(mutex_);
        if (stopping_) {
            lock.unlock();
            inlineCount_.fetch_add(1, std::memory_order_relaxed);
            executeChunks(dispatch);
            return;
        }
        active_ = &dispatch;
        dispatch.participants = 1;  // this thread
        dispatchCount_.fetch_add(1, std::memory_order_relaxed);
        wake_.notify_all();
    }

    executeChunks(dispatch);

    // The dispatch lives on this stack frame, so it may only be destroyed once no worker is inside
    // it any more. `participants` is decremented/inspected under the pool mutex, which is also the
    // mutex a worker must take before joining a dispatch - so once this wait returns with zero
    // participants, no worker can still start touching it.
    std::unique_lock<std::mutex> lock(mutex_);
    --dispatch.participants;
    if (dispatch.participants == 0) {
        done_.notify_all();
    }
    done_.wait(lock, [&dispatch]() {
        return dispatch.participants == 0 && dispatch.remaining.load(std::memory_order_acquire) == 0;
    });
    active_ = nullptr;
}

void JobSystem::executeChunks(Dispatch& dispatch) {
    for (;;) {
        const size_t chunk = dispatch.next.fetch_add(1, std::memory_order_relaxed);
        if (chunk >= dispatch.totalChunks) {
            return;
        }
        const size_t begin = chunk * dispatch.grain;
        const size_t end = std::min(begin + dispatch.grain, dispatch.count);
        dispatch.call(dispatch.ctx, begin, end);
        chunkCount_.fetch_add(1, std::memory_order_relaxed);
        if (dispatch.remaining.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            std::lock_guard<std::mutex> lock(mutex_);
            done_.notify_all();
        }
    }
}

void JobSystem::workerLoop(int index) {
    workerIndex_ = index;
    for (;;) {
        Dispatch* dispatch = nullptr;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait(lock, [this]() { return stopping_ || active_ != nullptr; });
            if (stopping_) {
                return;
            }
            dispatch = active_;
            // Join before releasing the mutex: the dispatcher cannot see zero participants and
            // tear the dispatch down underneath us.
            ++dispatch->participants;
        }
        executeChunks(*dispatch);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (--dispatch->participants == 0 &&
                dispatch->remaining.load(std::memory_order_acquire) == 0) {
                done_.notify_all();
            }
        }
    }
}

JobSystem::Stats JobSystem::stats() const {
    Stats stats;
    stats.dispatches = dispatchCount_.load(std::memory_order_relaxed);
    stats.chunks = chunkCount_.load(std::memory_order_relaxed);
    stats.inlineRuns = inlineCount_.load(std::memory_order_relaxed);
    return stats;
}

}  // namespace burhan

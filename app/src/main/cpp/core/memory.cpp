#include "core/memory.hpp"

#include <atomic>

#include "core/log.hpp"

namespace burhan {

namespace {
// Atomically raise the high-water mark: several threads may allocate into different arenas at once.
void raisePeak(std::atomic<uint64_t>& peak, uint64_t value) {
    uint64_t current = peak.load(std::memory_order_relaxed);
    while (value > current && !peak.compare_exchange_weak(current, value, std::memory_order_relaxed)) {
    }
}

struct Counters {
    std::atomic<uint64_t> arenas{0};
    std::atomic<uint64_t> capacity{0};
    std::atomic<uint64_t> used{0};
    std::atomic<uint64_t> peak{0};
    std::atomic<uint64_t> allocations{0};
    std::atomic<uint64_t> resets{0};
    std::atomic<uint64_t> overflows{0};
};

Counters& counters() {
    static Counters instance;
    return instance;
}
}  // namespace

MemoryStats memoryStats() {
    Counters& c = counters();
    MemoryStats stats;
    stats.arenas = c.arenas.load(std::memory_order_relaxed);
    stats.capacityBytes = c.capacity.load(std::memory_order_relaxed);
    stats.usedBytes = c.used.load(std::memory_order_relaxed);
    stats.peakUsedBytes = c.peak.load(std::memory_order_relaxed);
    stats.allocations = c.allocations.load(std::memory_order_relaxed);
    stats.resets = c.resets.load(std::memory_order_relaxed);
    stats.overflows = c.overflows.load(std::memory_order_relaxed);
    return stats;
}

void resetMemoryPeaks() {
    Counters& c = counters();
    c.peak.store(c.used.load(std::memory_order_relaxed), std::memory_order_relaxed);
    c.allocations.store(0, std::memory_order_relaxed);
    c.resets.store(0, std::memory_order_relaxed);
    c.overflows.store(0, std::memory_order_relaxed);
}
namespace {
constexpr const char* kTag = "memory";
constexpr size_t kMaxAlignment = 256;
}  // namespace

Arena::Arena(size_t capacityBytes, const char* name) : capacity_(capacityBytes), name_(name) {
    if (capacity_ == 0) {
        capacity_ = 64;
    }
    // Extra headroom so base_ can be aligned inside the allocation.
    storage_ = std::make_unique<std::byte[]>(capacity_ + kMaxAlignment);
    base_ = reinterpret_cast<std::byte*>(alignUp(reinterpret_cast<uintptr_t>(storage_.get()), kMaxAlignment));
    counters().arenas.fetch_add(1, std::memory_order_relaxed);
    counters().capacity.fetch_add(capacity_, std::memory_order_relaxed);
}

Arena::~Arena() {
    Counters& c = counters();
    c.arenas.fetch_sub(1, std::memory_order_relaxed);
    c.capacity.fetch_sub(capacity_, std::memory_order_relaxed);
    c.used.fetch_sub(offset_, std::memory_order_relaxed);
}

void* Arena::allocate(size_t bytes, size_t alignment) {
    if (bytes == 0) {
        return nullptr;
    }
    if (alignment == 0 || alignment > kMaxAlignment || (alignment & (alignment - 1)) != 0) {
        BURHAN_ERROR(kTag, "invalid arena alignment " << alignment << " (" << name_ << ")");
        ++overflows_;
        counters().overflows.fetch_add(1, std::memory_order_relaxed);
        return nullptr;
    }
    const size_t start = alignUp(offset_, alignment);
    const size_t end = start + bytes;
    if (end > capacity_ || end < start) {
        ++overflows_;
        counters().overflows.fetch_add(1, std::memory_order_relaxed);
        BURHAN_WARN(kTag, "arena overflow in " << name_ << ": need " << bytes << " more bytes, have "
                                               << (capacity_ - offset_));
        return nullptr;
    }
    offset_ = end;
    if (offset_ > highWater_) {
        highWater_ = offset_;
    }
    Counters& c = counters();
    const uint64_t used = c.used.fetch_add(end - start, std::memory_order_relaxed) + (end - start);
    raisePeak(c.peak, used);
    c.allocations.fetch_add(1, std::memory_order_relaxed);
    return base_ + start;
}

void Arena::reset() {
    Counters& c = counters();
    c.used.fetch_sub(offset_, std::memory_order_relaxed);
    c.resets.fetch_add(1, std::memory_order_relaxed);
    offset_ = 0;
}

}  // namespace burhan

// Memory: frame arenas and bump allocation.
//
// Why this exists: the M3 assessment measured ~2 heap allocations per entity per frame on the
// render path (Scene::allEntities plus a vector inside every Scene::worldMatrix call). At 4,000
// entities that is ~8,000 malloc/free pairs per frame before any GPU work. Frame-scoped data that
// lives for exactly one frame belongs in an arena that is reset wholesale, not in individually
// freed heap objects.
//
// Rules:
//   * An Arena is not thread safe. One arena per thread, or one per frame owned by one thread.
//   * reset() keeps the storage, so a steady-state frame allocates nothing.
//   * Exhaustion returns nullptr and counts an overflow; it never throws and never silently
//     hands out a smaller block.
#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <memory>
#include <new>
#include <utility>

namespace burhan {

// Process-wide allocation diagnostics.
//
// P0 required "allocation counters and memory diagnostics": without them a frame can leak arena bytes
// while every test still passes, and an Android run cannot be asked where the memory went. Counters are
// atomics updated by the allocator itself, so the numbers cannot drift from what actually happened.
struct MemoryStats {
    uint64_t arenas = 0;           // live arena count
    uint64_t capacityBytes = 0;    // reserved by live arenas
    uint64_t usedBytes = 0;        // currently carved out of live arenas
    uint64_t peakUsedBytes = 0;    // high-water mark across all arenas since process start
    uint64_t allocations = 0;      // successful arena allocations
    uint64_t resets = 0;           // arena resets (a steady-state frame should allocate nothing new)
    uint64_t overflows = 0;        // requests that did not fit
};

MemoryStats memoryStats();
// Drops the peak and the cumulative counters; live bytes are not affected (they are not history).
void resetMemoryPeaks();

class Arena {
public:
    explicit Arena(size_t capacityBytes, const char* name = "arena");
    ~Arena();

    Arena(const Arena&) = delete;
    Arena& operator=(const Arena&) = delete;

    // Returns nullptr when the request does not fit. `alignment` must be a power of two <= 256.
    void* allocate(size_t bytes, size_t alignment = 16);

    template <typename T, typename... Args>
    T* create(Args&&... args) {
        void* memory = allocate(sizeof(T), alignof(T));
        if (memory == nullptr) {
            return nullptr;
        }
        return ::new (memory) T(std::forward<Args>(args)...);
    }

    // Contiguous, default-constructed array of trivially destructible items. Returns nullptr when
    // the block does not fit (and counts the overflow) or when `count` is 0.
    template <typename T>
    T* allocateArray(size_t count) {
        static_assert(std::is_trivially_destructible<T>::value,
                      "Arena storage is never destroyed: only pass trivially destructible types");
        if (count == 0 || sizeof(T) > SIZE_MAX / count) {
            return nullptr;
        }
        void* raw = allocate(sizeof(T) * count, alignof(T));
        if (raw == nullptr) {
            return nullptr;
        }
        T* items = static_cast<T*>(raw);
        for (size_t i = 0; i < count; ++i) {
            ::new (static_cast<void*>(items + i)) T();
        }
        return items;
    }

    // Marks the arena empty for reuse. Destructors are not run: only trivially destructible
    // frame data belongs here.
    void reset();

    size_t used() const { return offset_; }
    size_t capacity() const { return capacity_; }
    size_t highWater() const { return highWater_; }
    uint64_t overflows() const { return overflows_; }
    const char* name() const { return name_; }

private:
    std::unique_ptr<std::byte[]> storage_;
    // The allocator only guarantees alignment for std::max_align_t, so the arena carves its own
    // 256-byte aligned window out of storage_ and hands out pointers relative to that.
    std::byte* base_ = nullptr;
    size_t capacity_ = 0;
    size_t offset_ = 0;
    size_t highWater_ = 0;
    uint64_t overflows_ = 0;
    const char* name_ = "arena";
};

// Rounds `value` up to the next multiple of `alignment` (power of two).
inline size_t alignUp(size_t value, size_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

}  // namespace burhan

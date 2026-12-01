// Generation-checked resource table shared by every RHI backend.
//
// A handle is `(generation << 16) | (index + 1)`, so:
//   * id 0 is never valid;
//   * a handle to a destroyed resource fails lookup even if its slot was handed out again;
//   * the table owns the slot data (a GL name, a description), never the GPU object.
#pragma once

#include <cstdint>
#include <vector>

namespace burhan {
namespace rhi {
namespace detail {

template <typename Slot>
class ResourceTable {
public:
    static constexpr uint32_t kMaxResources = 0xFFFF;

    // Returns 0 when the table is full; callers report that as a creation failure.
    uint32_t add(const Slot& slot) {
        uint32_t index = 0;
        if (!free_.empty()) {
            index = free_.back();
            free_.pop_back();
            entries_[index].slot = slot;
            entries_[index].live = true;
        } else {
            if (entries_.size() >= kMaxResources) {
                return 0;
            }
            index = static_cast<uint32_t>(entries_.size());
            Entry entry;
            entry.slot = slot;
            entry.live = true;
            entry.generation = 1;
            entries_.push_back(entry);
        }
        ++live_;
        return pack(index, entries_[index].generation);
    }

    Slot* find(uint32_t id) {
        Entry* entry = resolve(id).entry;
        return entry == nullptr ? nullptr : &entry->slot;
    }

    const Slot* find(uint32_t id) const {
        const Entry* entry = resolve(id).entry;
        return entry == nullptr ? nullptr : &entry->slot;
    }

    // Removes the slot and invalidates every outstanding handle to it.
    bool erase(uint32_t id, Slot* out) {
        const Resolved resolved = resolve(id);
        if (resolved.entry == nullptr) {
            return false;
        }
        Entry& entry = *resolved.entry;
        if (out != nullptr) {
            *out = entry.slot;
        }
        entry.live = false;
        entry.generation = static_cast<uint16_t>(entry.generation + 1);
        if (entry.generation == 0) {
            entry.generation = 1;  // 0 would resurrect old handles
        }
        free_.push_back(resolved.index);
        --live_;
        return true;
    }

    size_t liveCount() const { return live_; }

    // Packed ids of live slots, for shutdown walks that must not mutate the table while iterating.
    std::vector<uint32_t> liveIds() const {
        std::vector<uint32_t> ids;
        ids.reserve(live_);
        for (size_t index = 0; index < entries_.size(); ++index) {
            if (entries_[index].live) {
                ids.push_back(pack(static_cast<uint32_t>(index), entries_[index].generation));
            }
        }
        return ids;
    }

private:
    struct Entry {
        Slot slot{};
        uint16_t generation = 1;
        bool live = false;
    };

    struct Resolved {
        Entry* entry = nullptr;
        uint32_t index = 0;
    };

    static uint32_t pack(uint32_t index, uint16_t generation) {
        return (static_cast<uint32_t>(generation) << 16) | (index + 1);
    }

    Resolved resolve(uint32_t id) {
        Resolved resolved;
        const uint32_t rawIndex = (id & 0xFFFFu);
        if (id == 0 || rawIndex == 0) {
            return resolved;
        }
        const uint32_t index = rawIndex - 1;
        if (index >= entries_.size()) {
            return resolved;
        }
        Entry& entry = entries_[index];
        const uint16_t generation = static_cast<uint16_t>(id >> 16);
        if (!entry.live || entry.generation != generation) {
            return resolved;
        }
        resolved.entry = &entry;
        resolved.index = index;
        return resolved;
    }

    Resolved resolve(uint32_t id) const {
        return const_cast<ResourceTable*>(this)->resolve(id);
    }

    std::vector<Entry> entries_;
    std::vector<uint32_t> free_;
    size_t live_ = 0;
};

}  // namespace detail
}  // namespace rhi
}  // namespace burhan

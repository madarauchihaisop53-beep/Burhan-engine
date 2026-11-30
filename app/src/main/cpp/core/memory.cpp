#include "core/memory.hpp"

#include "core/log.hpp"

namespace burhan {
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
}

Arena::~Arena() = default;

void* Arena::allocate(size_t bytes, size_t alignment) {
    if (bytes == 0) {
        return nullptr;
    }
    if (alignment == 0 || alignment > kMaxAlignment || (alignment & (alignment - 1)) != 0) {
        BURHAN_ERROR(kTag, "invalid arena alignment " << alignment << " (" << name_ << ")");
        ++overflows_;
        return nullptr;
    }
    const size_t start = alignUp(offset_, alignment);
    const size_t end = start + bytes;
    if (end > capacity_ || end < start) {
        ++overflows_;
        BURHAN_WARN(kTag, "arena overflow in " << name_ << ": need " << bytes << " more bytes, have "
                                               << (capacity_ - offset_));
        return nullptr;
    }
    offset_ = end;
    if (offset_ > highWater_) {
        highWater_ = offset_;
    }
    return base_ + start;
}

void Arena::reset() {
    offset_ = 0;
}

}  // namespace burhan

// GPU frame timing core (P2-BART-2.1).
//
// Why this exists: a CPU timer around render() measures command submission, not the time the GPU
// spends executing those commands. BART's governor needs the latter, so this file defines a
// measurement that is asynchronous, bounded, and honest about when it is not available.
//
// Header-only and free of any graphics API dependency, so the ring, the disjoint policy and the
// validity model are unit-tested on the host without a GPU. A backend supplies a GpuQueryBackend
// (the GL one lives in rhi/gl_device.*). Everything here is non-blocking: nothing in this file
// waits for the GPU, and a result is read only after its backend reports it available.
//
// Units: the backend reports elapsed GPU time in nanoseconds. Telemetry uses milliseconds, and
// every absent or rejected value is -1, matching the existing FrameTelemetry convention.
//
// Mechanism (GL backend): GL_EXT_disjoint_timer_query, TIME_ELAPSED queries. The extension is
// optional; see rhi/gl_device.cpp for the capability probe.
#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>

namespace burhan::rhi {

enum class GpuTimingSupport : uint8_t { Unsupported, Supported };

struct GpuTimingCapability {
    GpuTimingSupport support = GpuTimingSupport::Unsupported;
    // Names the mechanism when supported, "none" otherwise.
    const char* mechanism = "none";
    // Why timing is unavailable. Empty when supported. Reported in stats; never folded into a frame.
    std::string reason = "backend has no GPU timer query";
    bool supported() const { return support == GpuTimingSupport::Supported; }
};

// Validity of one GPU timing sample. Only Valid carries a usable duration.
enum class GpuTimingStatus : uint8_t {
    Unsupported,  // the backend cannot measure GPU time
    Pending,      // supported, but no sample has completed yet
    Valid,        // completed, no disjoint event during its lifetime, plausible duration
    Disjoint,     // a GPU disjoint event occurred during its lifetime; the value is discarded
    Invalid,      // completed but implausible (zero, or beyond kMaxPlausibleGpuNanoseconds)
};

inline const char* gpuTimingStatusName(GpuTimingStatus status) {
    switch (status) {
        case GpuTimingStatus::Unsupported: return "unsupported";
        case GpuTimingStatus::Pending: return "pending";
        case GpuTimingStatus::Valid: return "valid";
        case GpuTimingStatus::Disjoint: return "disjoint";
        case GpuTimingStatus::Invalid: return "invalid";
    }
    return "unsupported";
}

// A single frame longer than this is a driver or clock fault, not a frame. 10 s is far beyond any
// real frame and far below the range where a 64-bit counter would be meaningful noise.
inline constexpr uint64_t kMaxPlausibleGpuNanoseconds = 10ull * 1000ull * 1000ull * 1000ull;
// Default ring size. Two or three frames are normally in flight; four leaves headroom before a
// frame goes untimed. The hard maximum bounds the fixed storage.
inline constexpr int kGpuTimerSlots = 4;
inline constexpr int kGpuTimerMaxSlots = 8;

inline double nanosecondsToMilliseconds(uint64_t nanoseconds) {
    return static_cast<double>(nanoseconds) * 1.0e-6;
}

struct GpuTimingSample {
    GpuTimingStatus status = GpuTimingStatus::Unsupported;
    uint64_t frameIndex = 0;   // the frame whose commands were timed
    uint64_t nanoseconds = 0;  // elapsed GPU time in ns; 0 unless status is Valid

    // Milliseconds for a Valid sample, -1 for every other status.
    double milliseconds() const {
        return status == GpuTimingStatus::Valid ? nanosecondsToMilliseconds(nanoseconds) : -1.0;
    }
};

struct GpuTimingStats {
    uint64_t framesBegun = 0;     // frames whose query was started
    uint64_t framesUntimed = 0;   // frames not timed: ring full, or a frame already open
    uint64_t completed = 0;       // queries retired with a status (any status)
    uint64_t valid = 0;
    uint64_t disjoint = 0;        // samples discarded because of a disjoint event
    uint64_t invalid = 0;
    uint64_t disjointEvents = 0;  // non-zero GPU_DISJOINT observations
    int slots = 0;
    int inFlight = 0;             // slots currently not free
    int maxInFlight = 0;
};

// Port implemented by each backend. Every call is non-blocking. A backend must not let result()
// stall: the timer calls it only after resultAvailable() returned true.
class GpuQueryBackend {
public:
    virtual ~GpuQueryBackend() = default;
    // Creates a query object name. Returns false on failure.
    virtual bool createQuery(uint32_t* id) = 0;
    virtual void destroyQuery(uint32_t id) = 0;
    virtual void beginElapsed(uint32_t id) = 0;
    virtual void endElapsed() = 0;
    virtual bool resultAvailable(uint32_t id) = 0;
    virtual uint64_t result(uint32_t id) = 0;
    // True if a GPU disjoint event happened since the previous call. Reading it clears it.
    virtual bool takeDisjoint() = 0;
};

// Bounded ring of timer queries for one frame at a time.
//
// Lifecycle of a slot: Free -> Open (begin) -> Pending (end) -> Provisional (result read) ->
// published, then Free again. A result read in poll N is provisional and is confirmed by the
// disjoint check of poll N+1. Confirmation is the only way a sample becomes Valid. The
// window of exposure to disjoint events is therefore [begin, confirmation], and every event in
// that window invalidates the sample.
//
// Policy when no result is ready: the timer publishes nothing new, and latest() keeps the
// previous completed sample. Consumers age that sample by frame index (see bart_impl.hpp). A
// frame that cannot start a query, because the ring is full, is counted as untimed and never
// blocks.
class GpuFrameTimer {
public:
    GpuFrameTimer() = default;
    GpuFrameTimer(const GpuFrameTimer&) = delete;
    GpuFrameTimer& operator=(const GpuFrameTimer&) = delete;
    ~GpuFrameTimer() { shutdown(); }

    // Creates the query objects. On any failure the timer stays unsupported, every query created
    // so far is destroyed, and capability().reason names the failure. `mechanism` is recorded on
    // success.
    bool initialize(GpuQueryBackend* backend, int slots, const char* mechanism) {
        shutdown();
        if (backend == nullptr) {
            capability_.reason = "no GPU query backend";
            return false;
        }
        const int wanted = std::clamp(slots, 1, kGpuTimerMaxSlots);
        for (int index = 0; index < wanted; ++index) {
            uint32_t id = 0;
            if (!backend->createQuery(&id) || id == 0) {
                for (int created = 0; created < index; ++created) {
                    backend->destroyQuery(slots_[created].query);
                    slots_[created] = Slot{};
                }
                capability_ = GpuTimingCapability{};
                capability_.reason = "query object creation failed";
                return false;
            }
            slots_[index] = Slot{};
            slots_[index].query = id;
        }
        backend_ = backend;
        slotCount_ = wanted;
        capability_.support = GpuTimingSupport::Supported;
        capability_.mechanism = mechanism != nullptr ? mechanism : "unknown";
        capability_.reason.clear();
        stats_ = GpuTimingStats{};
        stats_.slots = slotCount_;
        latest_ = GpuTimingSample{};
        latest_.status = GpuTimingStatus::Pending;
        return true;
    }

    // Ends an open frame, deletes every query object and returns to the unsupported state.
    // Safe to call repeatedly and before initialize().
    void shutdown() {
        if (backend_ != nullptr) {
            if (open_ >= 0) {
                backend_->endElapsed();
            }
            for (int index = 0; index < slotCount_; ++index) {
                backend_->destroyQuery(slots_[index].query);
            }
        }
        backend_ = nullptr;
        slotCount_ = 0;
        open_ = -1;
        for (Slot& slot : slots_) {
            slot = Slot{};
        }
        stats_ = GpuTimingStats{};
        latest_ = GpuTimingSample{};
        capability_ = GpuTimingCapability{};
    }

    // Starts timing `frameIndex`. Non-blocking. Returns false when the frame is untimed: the timer
    // is unsupported, a frame is already open, or every slot is busy.
    bool begin(uint64_t frameIndex) {
        if (backend_ == nullptr) {
            return false;
        }
        if (open_ >= 0) {
            ++stats_.framesUntimed;
            return false;
        }
        int freeSlot = -1;
        for (int index = 0; index < slotCount_; ++index) {
            if (slots_[index].state == SlotState::Free) {
                freeSlot = index;
                break;
            }
        }
        if (freeSlot < 0) {
            ++stats_.framesUntimed;
            return false;
        }
        if (busySlots() == 0) {
            // Nothing in flight can be affected. Clear the flag so a stale event is not
            // attributed to the query that is about to start.
            if (backend_->takeDisjoint()) {
                ++stats_.disjointEvents;
            }
        }
        Slot& slot = slots_[freeSlot];
        slot.state = SlotState::Open;
        slot.frame = frameIndex;
        slot.nanoseconds = 0;
        backend_->beginElapsed(slot.query);
        open_ = freeSlot;
        ++stats_.framesBegun;
        updateInFlight();
        return true;
    }

    // Ends the open frame's query. No-op when no frame is open.
    void end() {
        if (backend_ == nullptr || open_ < 0) {
            return;
        }
        backend_->endElapsed();
        slots_[open_].state = SlotState::Pending;
        open_ = -1;
        updateInFlight();
    }

    // Retires finished queries without blocking. Call once per frame, before begin().
    void poll() {
        if (backend_ == nullptr || busySlots() == 0) {
            // Nothing in flight, so no GPU work can be affected: issue no GL calls at all.
            return;
        }
        const bool disjoint = backend_->takeDisjoint();
        if (disjoint) {
            ++stats_.disjointEvents;
        }
        // Phase 1: results read by the previous poll are confirmed by this poll's disjoint check.
        for (int index = 0; index < slotCount_; ++index) {
            Slot& slot = slots_[index];
            if (slot.state == SlotState::Provisional) {
                publish(slot, disjoint ? GpuTimingStatus::Disjoint : classify(slot.nanoseconds));
                slot.state = SlotState::Free;
            }
        }
        // Phase 2: harvest. A disjoint event invalidates every query still in flight, and their
        // results are not read at all.
        for (int index = 0; index < slotCount_; ++index) {
            Slot& slot = slots_[index];
            if (slot.state != SlotState::Pending) {
                continue;
            }
            if (disjoint) {
                publish(slot, GpuTimingStatus::Disjoint);
                slot.state = SlotState::Free;
            } else if (backend_->resultAvailable(slot.query)) {
                slot.nanoseconds = backend_->result(slot.query);
                slot.state = SlotState::Provisional;
            }
        }
        updateInFlight();
    }

    // Leaves the timer unsupported with a specific reason (for example, the extension is not
    // advertised). Used by the backend probe so the stats name the cause, not a generic message.
    void markUnsupported(const char* reason) {
        shutdown();
        capability_.reason = reason != nullptr ? reason : "unsupported";
    }

    // Newest completed sample, any status. Pending until the first completion; Unsupported when
    // the timer is not running.
    const GpuTimingSample& latest() const { return latest_; }
    const GpuTimingCapability& capability() const { return capability_; }
    const GpuTimingStats& stats() const { return stats_; }
    bool frameOpen() const { return open_ >= 0; }

private:
    enum class SlotState : uint8_t { Free, Open, Pending, Provisional };
    struct Slot {
        uint32_t query = 0;
        uint64_t frame = 0;
        uint64_t nanoseconds = 0;
        SlotState state = SlotState::Free;
    };

    static GpuTimingStatus classify(uint64_t nanoseconds) {
        return nanoseconds == 0 || nanoseconds > kMaxPlausibleGpuNanoseconds ? GpuTimingStatus::Invalid
                                                                             : GpuTimingStatus::Valid;
    }

    int busySlots() const {
        int busy = 0;
        for (int index = 0; index < slotCount_; ++index) {
            if (slots_[index].state != SlotState::Free) {
                ++busy;
            }
        }
        return busy;
    }

    void updateInFlight() {
        stats_.inFlight = busySlots();
        stats_.maxInFlight = std::max(stats_.maxInFlight, stats_.inFlight);
    }

    void publish(const Slot& slot, GpuTimingStatus status) {
        ++stats_.completed;
        switch (status) {
            case GpuTimingStatus::Valid: ++stats_.valid; break;
            case GpuTimingStatus::Disjoint: ++stats_.disjoint; break;
            case GpuTimingStatus::Invalid: ++stats_.invalid; break;
            default: break;
        }
        // Slots are reused in index order, not frame order, so the newest frame wins explicitly.
        if (slot.frame >= latest_.frameIndex) {
            latest_.status = status;
            latest_.frameIndex = slot.frame;
            latest_.nanoseconds = status == GpuTimingStatus::Valid ? slot.nanoseconds : 0;
        }
    }

    GpuQueryBackend* backend_ = nullptr;
    GpuTimingCapability capability_{};
    GpuTimingStats stats_{};
    GpuTimingSample latest_{};
    Slot slots_[kGpuTimerMaxSlots]{};
    int slotCount_ = 0;
    int open_ = -1;
};

// Exact token match in a space-separated extension list. A substring test would accept
// "GL_EXT_disjoint_timer_query_webgl2" for "GL_EXT_disjoint_timer_query".
inline bool hasExtensionToken(std::string_view list, std::string_view name) {
    size_t position = 0;
    while (position < list.size()) {
        while (position < list.size() && (list[position] == ' ' || list[position] == '\t' ||
                                          list[position] == '\n' || list[position] == '\r')) {
            ++position;
        }
        const size_t start = position;
        while (position < list.size() && list[position] != ' ' && list[position] != '\t' &&
               list[position] != '\n' && list[position] != '\r') {
            ++position;
        }
        if (position > start && list.substr(start, position - start) == name) {
            return true;
        }
    }
    return false;
}

}  // namespace burhan::rhi

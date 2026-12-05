// Android thermal adapter (P2-BART-2.2).
//
// Implements bart::ThermalProvider on top of the NDK thermal API (<android/thermal.h>). The adapter is
// header-only on purpose: adding a .cpp would need a protected CMake change. The AThermal_* symbols
// are resolved at runtime with dlsym from libandroid.so, so minSdk 26 stays valid and an absent
// symbol means "unsupported on this OS", never a guessed value.
//
// What this adapter reports, and what it deliberately does not:
//   * Thermal STATUS (AThermalStatus, API 30) is the platform's throttling state. It is not battery
//     temperature, not GPU temperature, and not SoC temperature. It is never converted to degrees.
//   * HEADROOM (AThermal_getThermalHeadroom, API 31) is a dimensionless, non-negative figure whose
//     1.0 is the platform's SEVERE threshold. It is reported as a separate, advisory channel.
//   * No thermal listeners are registered. The listener callbacks run on platform threads and would
//     need lifetime guards; polling at the documented rates is sufficient for the governor.
//
// Threading: poll() and the accessors run on the engine thread, once per frame. The adapter owns the
// AThermalManager handle and releases it in its destructor.
//
// Host builds: loadNativeApi() returns an empty table, so the provider reports Unknown and BART behaves
// exactly as it did without a platform thermal source. Host tests inject fake tables instead.

#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>

#include "rendering/bart.hpp"

#if defined(__ANDROID__)
#include <dlfcn.h>
#endif

namespace burhan {
namespace platform {
namespace thermal {

// Maps a raw AThermalStatus to BART's ThermalState. Values come from <android/thermal.h>:
// ERROR=-1, NONE=0, LIGHT=1, MODERATE=2, SEVERE=3, CRITICAL=4, EMERGENCY=5, SHUTDOWN=6.
// The NDK describes LIGHT as "throttling where UX is not impacted", MODERATE as "not largely
// impacted", and SEVERE as "largely impacted". The mapping follows that wording. It is a
// design choice that still needs device validation.
inline bart::ThermalState mapStatus(int code) {
    switch (code) {
        case 0:
            return bart::ThermalState::Nominal;
        case 1:
            return bart::ThermalState::Warm;
        case 2:
            return bart::ThermalState::Throttling;
        case 3:  // SEVERE: UX largely impacted
        case 4:  // CRITICAL: platform has done everything to reduce power
        case 5:  // EMERGENCY: key components shutting down
        case 6:  // SHUTDOWN
            return bart::ThermalState::Critical;
        default:  // ERROR (-1) and any value this build does not recognise
            return bart::ThermalState::Unknown;
    }
}

// The subset of the NDK thermal API the adapter uses. Function signatures match <android/thermal.h>:
//   AThermalManager* AThermal_acquireManager(void)
//   void AThermal_releaseManager(AThermalManager*)
//   AThermalStatus AThermal_getCurrentThermalStatus(AThermalManager*)
//   float AThermal_getThermalHeadroom(AThermalManager*, int forecastSeconds)   // API 31+
// The manager is carried as an opaque void*.
struct NativeApi {
    using AcquireFn = void* (*)();
    using ReleaseFn = void (*)(void*);
    using StatusFn = int (*)(void*);
    using HeadroomFn = float (*)(void*, int);

    AcquireFn acquire = nullptr;
    ReleaseFn release = nullptr;
    StatusFn status = nullptr;
    HeadroomFn headroom = nullptr;  // optional: absent before API 31

    // Status is usable only with the full manager lifecycle present.
    bool statusUsable() const { return acquire != nullptr && release != nullptr && status != nullptr; }
};

// Resolves the NDK symbols. Presence of a symbol is the API gate: libandroid.so exports the thermal
// functions only on the OS levels that provide them. Any missing mandatory symbol yields an empty table.
inline NativeApi loadNativeApi() {
    NativeApi api;
#if defined(__ANDROID__)
    void* library = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
    if (library == nullptr) {
        return api;
    }
    api.acquire = reinterpret_cast<NativeApi::AcquireFn>(dlsym(library, "AThermal_acquireManager"));
    api.release = reinterpret_cast<NativeApi::ReleaseFn>(dlsym(library, "AThermal_releaseManager"));
    api.status = reinterpret_cast<NativeApi::StatusFn>(dlsym(library, "AThermal_getCurrentThermalStatus"));
    api.headroom = reinterpret_cast<NativeApi::HeadroomFn>(dlsym(library, "AThermal_getThermalHeadroom"));
    if (!api.statusUsable()) {
        return NativeApi{};
    }
#endif
    return api;
}

// Monotonic seconds for the poll schedule.
inline double monotonicSeconds() {
    using Clock = std::chrono::steady_clock;
    return std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
}

class AndroidThermalProvider final : public bart::ThermalProvider {
public:
    // Rate limits. Status is cheap but is not needed per frame. The NDK documents that headroom returns
    // NaN when polled more often than about once per second, so headroom is polled at 1.5 s.
    static constexpr double kStatusPeriodSeconds = 0.5;
    static constexpr double kHeadroomPeriodSeconds = 1.5;
    static constexpr double kAcquireRetrySeconds = 10.0;
    static constexpr int kForecastSeconds = 10;

    struct Diagnostics {
        bool supported = false;          // the status path resolved on this OS
        bool headroomSupported = false;  // getThermalHeadroom resolved (API 31+)
        bool managerHeld = false;
        int lastStatusCode = 0;          // raw AThermalStatus from the latest successful poll
        uint64_t statusPolls = 0;
        uint64_t statusErrors = 0;       // polls that returned a negative (ERROR) status
        uint64_t headroomPolls = 0;
        uint64_t headroomInvalid = 0;    // NaN or non-finite headroom, or no headroom API
    };

    explicit AndroidThermalProvider(NativeApi api) : api_(api) {
        diag_.supported = api_.statusUsable();
        diag_.headroomSupported = api_.headroom != nullptr;
    }
    ~AndroidThermalProvider() override { releaseManager(); }

    AndroidThermalProvider(const AndroidThermalProvider&) = delete;
    AndroidThermalProvider& operator=(const AndroidThermalProvider&) = delete;
    AndroidThermalProvider(AndroidThermalProvider&&) = delete;
    AndroidThermalProvider& operator=(AndroidThermalProvider&&) = delete;

    // Call once per frame on the engine thread. `nowSeconds` is monotonic.
    void poll(double nowSeconds) {
        if (!diag_.supported) {
            return;
        }
        if (manager_ == nullptr) {
            if (nowSeconds < nextAcquireAt_) {
                return;
            }
            manager_ = api_.acquire();
            diag_.managerHeld = manager_ != nullptr;
            if (manager_ == nullptr) {
                nextAcquireAt_ = nowSeconds + kAcquireRetrySeconds;
                return;
            }
            nextStatusAt_ = nowSeconds;
            nextHeadroomAt_ = nowSeconds;
        }

        if (nowSeconds >= nextStatusAt_) {
            nextStatusAt_ = nowSeconds + kStatusPeriodSeconds;
            const int code = api_.status(manager_);
            ++diag_.statusPolls;
            diag_.lastStatusCode = code;
            if (code < 0) {
                ++diag_.statusErrors;
            }
            state_ = mapStatus(code);
        }

        if (api_.headroom != nullptr && nowSeconds >= nextHeadroomAt_) {
            nextHeadroomAt_ = nowSeconds + kHeadroomPeriodSeconds;
            ++diag_.headroomPolls;
            const float value = api_.headroom(manager_, kForecastSeconds);
            if (std::isfinite(value)) {
                // Headroom is non-negative by definition. A negative value is clamped, not trusted.
                headroom_.valid = true;
                headroom_.value = std::max(0.0f, value);
                headroom_.forecastSeconds = kForecastSeconds;
            } else {
                headroom_ = bart::ThermalHeadroom{};
                ++diag_.headroomInvalid;
            }
        }
    }

    bart::ThermalState thermalState() const override { return state_; }
    bart::ThermalHeadroom thermalHeadroom() const override { return headroom_; }
    const Diagnostics& diagnostics() const { return diag_; }

private:
    void releaseManager() {
        if (manager_ != nullptr && api_.release != nullptr) {
            api_.release(manager_);
        }
        manager_ = nullptr;
        diag_.managerHeld = false;
        state_ = bart::ThermalState::Unknown;
        headroom_ = bart::ThermalHeadroom{};
    }

    NativeApi api_{};
    void* manager_ = nullptr;
    bart::ThermalState state_ = bart::ThermalState::Unknown;
    bart::ThermalHeadroom headroom_{};
    double nextAcquireAt_ = 0.0;
    double nextStatusAt_ = 0.0;
    double nextHeadroomAt_ = 0.0;
    Diagnostics diag_{};
};

}  // namespace thermal
}  // namespace platform
}  // namespace burhan

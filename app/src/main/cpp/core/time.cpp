#include "core/time.hpp"

#include <algorithm>
#include <chrono>

namespace burhan {

double monotonicSeconds() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return std::chrono::duration<double>(now).count();
}

FrameTimer::FrameTimer() { reset(); }

void FrameTimer::reset() {
    last_ = monotonicSeconds();
    raw_ = 1.0 / 60.0;
    smoothed_ = 1.0 / 60.0;
    elapsed_ = 0.0;
    frame_ = 0;
}

double FrameTimer::tick() {
    const double now = monotonicSeconds();
    raw_ = now - last_;
    last_ = now;
    // Guard against hitches (shader compile, GC pause) poisoning the smoothing.
    raw_ = std::clamp(raw_, 0.0, 0.5);
    elapsed_ += raw_;
    ++frame_;
    smoothed_ = smoothed_ * 0.9 + raw_ * 0.1;
    return smoothed_;
}

double FrameTimer::fps() const { return smoothed_ > 1e-6 ? 1.0 / smoothed_ : 0.0; }

}  // namespace burhan

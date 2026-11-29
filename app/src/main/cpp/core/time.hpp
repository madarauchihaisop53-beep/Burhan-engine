// Monotonic frame timer with smoothed delta time and FPS reporting.
#pragma once

#include <cstdint>

namespace burhan {

class FrameTimer {
public:
    FrameTimer();

    // Advances the timer and returns the smoothed delta in seconds.
    double tick();
    double deltaSeconds() const { return smoothed_; }
    double rawDeltaSeconds() const { return raw_; }
    double elapsedSeconds() const { return elapsed_; }
    double fps() const;
    uint64_t frameIndex() const { return frame_; }
    void reset();

private:
    double last_ = 0.0;
    double raw_ = 0.0;
    double smoothed_ = 1.0 / 60.0;
    double elapsed_ = 0.0;
    uint64_t frame_ = 0;
};

double monotonicSeconds();

}  // namespace burhan

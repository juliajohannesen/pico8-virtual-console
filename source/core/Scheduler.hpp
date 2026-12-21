#pragma once
#include <algorithm>

namespace p8 {
// Bound catch-up after a stall or resume. Every accepted tick runs both
// callbacks, even if only the final framebuffer reaches the display.
struct Scheduler {
    double pending = 0, discarded = 0;
    void advance(double seconds) {
        pending += seconds;
        if (pending > 0.1) {
            discarded += pending - 0.1;
            pending = 0.1;
        }
    }
    bool consume(int hz) {
        double period = 1.0/hz;
        if (pending < period) return false;
        pending -= period;
        return true;
    }
};
}

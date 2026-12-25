#pragma once
#include <algorithm>
#include <chrono>

struct PresentDeadline {
    using Clock = std::chrono::steady_clock;

    // Stay anchored to the original clock through ordinary wake-up error.
    // After a stall, leave at least 80% of a period before the next output.
    static Clock::time_point advance(Clock::time_point deadline, Clock::time_point returned,
                                     Clock::duration period) {
        return std::max(deadline, returned - period/5) + period;
    }

    static Clock::duration guard(Clock::duration period) {
        return std::min(period/8, Clock::duration(std::chrono::microseconds(250)));
    }
};

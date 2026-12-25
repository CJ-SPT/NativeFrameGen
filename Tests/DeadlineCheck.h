#pragma once
#include "../Native/PresentDeadline.h"

// Include after the presenter test's TEST macro.
static int checkDeadlines() {
    using namespace std::chrono_literals;
    using Timer = PresentDeadline;
    const auto period = 1s / 180.0;
    const auto step = std::chrono::duration_cast<Timer::Clock::duration>(period);
    const auto start = Timer::Clock::time_point{} + 1s;
    auto due = start;
    // Alternating late wakes previously moved the entire clock back on
    // each 1 ms miss, despite enough time to make the following deadline.
    for (int i = 0; i < 1800; ++i) {
        const auto returned = due + (i % 2 ? 1000us : 500us);
        due = Timer::advance(due, returned, step);
        TEST(due == start + (i + 1)*step);
    }
    // Recover once from a long stall. No burst to resubmit missed frames.
    auto stalled = due + 33ms;
    due = Timer::advance(due, stalled, step);
    TEST(due - stalled == step - step/5);
    TEST(Timer::advance(due, due, step) == due + step);
    TEST(Timer::guard(step) == 250us);
    TEST(Timer::guard(1ms) == 125us);
    puts("PASS: absolute presentation deadlines, bounded wake-up recovery and final wait.");
    return 0;
}

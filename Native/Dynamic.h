#pragma once
#include <algorithm>
#include "QueuePacing.h"

// Worker-owned. Count submissions per *source* interval, independently of the
// rate at which the render thread delivers queued captures to the worker.
class DynamicFrames {
    float averageMs{};
    double remainder{};
    int lastTarget{};
    bool active{};
    QueuePacing queue;
public:
    struct Plan {
        int multiplier;       // Original plus intermediates to submit.
        float spacingMs;
        bool evaluate;        // Keep NGX history across occasional 1x intervals.
        bool reset;
        float cameraPhase{};  // Original's timing error in source-frame units.
    };

    Plan next(float sourceMs, int target, int maximum, bool cut, float waitedMs = 0.f) {
        const bool restart = cut || target != lastTarget;
        lastTarget = target;
        if (restart) {
            averageMs = sourceMs;
            remainder = 0;
            queue = {};
        } else {
            // Limit the influence of a hitch. Accept a faster source promptly
            // so the presenter doesn't build a queue after a frame-rate jump.
            sourceMs = std::min(sourceMs, averageMs * 1.5f);
            averageMs += (sourceMs - averageMs) * .25f;
        }
        const float period = 1000.f / target;
        const bool wasActive = active;
        // Stop evaluating at native speed. Require some headroom before
        // starting again so tiny timing variations don't keep resetting NGX.
        // A running average can settle just above the period at exactly the
        // target. Stop within 0.5% and wait for a 4% gap to restart.
        active = averageMs > period * (active && !restart ? 1.005f : 1.04f);
        if (!active) {
            remainder = 0;
            queue = {};
            return {1, sourceMs, false, cut};
        }
        const bool reset = cut || !wasActive;
        // Allow one output interval for the rounding error and worker wakeup.
        // If several captures really are behind, budget fewer intermediates
        // before starting NGX rather than bursting above the display rate.
        float recover = queue.recovery(sourceMs, reset ? 0.f : waitedMs, period);
        float budget = sourceMs - recover;
        // At 75 FPS on a 180 Hz display the ideal multiplier is 2.4.
        // Carry fractions between pairs so five inputs yield twelve presents.
        // Never carry a backlog beyond the hardware limit or across a cut.
        const double ratio = std::clamp(double(budget) / period, 1.0, double(maximum));
        int count = int(ratio + remainder + .5);
        remainder = reset ? 0.0 : remainder + ratio - count;
        // Keep consecutive presents on the same clock even when the number
        // of outputs switches between 2 and 3. Rounding moves an original by
        // at most half a refresh. Respect native speed and the hardware cap.
        return {count, std::clamp(period, budget / maximum, sourceMs), true, reset,
                float(-remainder / ratio)};
    }
};

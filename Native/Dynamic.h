#pragma once
#include <algorithm>

// Worker-owned. Count submissions per *source* interval, independently of the
// rate at which the render thread delivers queued captures to the worker.
class DynamicFrames {
    float averageMs{};
    double remainder{};
    int lastTarget{};
    bool active{};
public:
    struct Plan {
        int multiplier;       // Original plus intermediates to submit.
        float spacingMs;
        bool evaluate;        // Keep NGX history across occasional 1x intervals.
        bool reset;
    };

    Plan next(float sourceMs, int target, int maximum, bool cut) {
        const bool restart = cut || target != lastTarget;
        lastTarget = target;
        if (restart) {
            averageMs = sourceMs;
            remainder = 0;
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
            return {1, sourceMs, false, cut};
        }
        const bool reset = cut || !wasActive;
        // At 75 FPS on a 180 Hz display the ideal multiplier is 2.4.
        // Carry fractions between pairs so five inputs yield twelve presents.
        // Never carry a backlog beyond the hardware limit or across a cut.
        const double ratio = std::clamp(double(sourceMs) / period, 1.0, double(maximum));
        int count = int(ratio + remainder + .5);
        remainder = reset ? 0.0 : remainder + ratio - count;
        // NGX places the intermediates at fractions of this pair, not the
        // average multiplier. Keep original-to-original time constant when
        // alternating e.g. 2 and 3 outputs for a 2.4x target.
        return {count, sourceMs / count, true, reset};
    }
};

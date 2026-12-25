#pragma once
#include <algorithm>

// An isolated late GPU completion can permanently move every subsequent
// deadline back. Drain persistent queue time over several source frames
// without skipping an NGX step or submitting consecutive presents in a burst.
class QueuePacing {
    float previousWait{};
public:
    float recovery(float sourceMs, float waitedMs, float allowanceMs) {
        float sustained = std::min(waitedMs, previousWait);
        previousWait = waitedMs;
        // Allow ordinary wakeup jitter and alternating paired captures.
        return std::clamp((sustained - allowanceMs)*.25f, 0.f, sourceMs*.05f);
    }

    float spacing(float plannedMs, int outputs, float waitedMs) {
        if (outputs <= 1) { previousWait = 0; return plannedMs; }
        const float sourceMs = plannedMs * outputs;
        return plannedMs - recovery(sourceMs, waitedMs, sourceMs*.10f)/outputs;
    }
};

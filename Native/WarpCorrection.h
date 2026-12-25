#pragma once
#include <DirectXMath.h>
#include <algorithm>
#include <cmath>
#include <optional>

// Worker-owned. Track the actual correction used for the preceding present,
// since a newer camera can arrive partway through a DLSS-G sequence.
class WarpCorrection {
    DirectX::XMFLOAT4 applied{0,0,0,1};
    DirectX::XMFLOAT4 travel{0,0,0,1}, preceding{0,0,0,1};
    float dt{}, previousMs{}, period{};
    bool missed{}, bridged{};

    static DirectX::XMVECTOR canonical(DirectX::FXMVECTOR q) {
        return DirectX::XMVectorGetW(q) < 0 ? DirectX::XMVectorNegate(q) : q;
    }

    static float radians(DirectX::FXMVECTOR q) {
        using namespace DirectX;
        return 2 * std::atan2(XMVectorGetX(XMVector3Length(q)), XMVectorGetW(q));
    }

    // Keep the existing response to larger turns. Fade between the two
    // paths gradually from 5 to 15 pixels in a 1440p, 60 degree view.
    // A narrow transition changes the camera lead abruptly mid-pan.
    static float slow(float angle, float limit) {
        if (!(limit > 0)) return 0;
        auto t = std::clamp((2.f - angle / limit) / 1.3f, 0.f, 1.f);
        return t*t*(3-2*t);
    }

public:
    // Advance once per captured view, independently of the number of outputs.
    void capture(DirectX::FXMVECTOR rotation, float elapsedMs, float periodMs) {
        using namespace DirectX;
        preceding = travel;
        previousMs = dt;
        if (XMVector4IsNaN(rotation) || XMVector4IsInfinite(rotation) ||
            !(elapsedMs >= 1 && elapsedMs <= 40)) { reset(); return; }
        XMStoreFloat4(&travel, canonical(rotation));
        dt = elapsedMs;
        period = periodMs;
    }

    DirectX::XMVECTOR reset() {
        applied = {0,0,0,1};
        dt = previousMs = period = 0;
        missed = bridged = false;
        return DirectX::XMQuaternionIdentity();
    }

    DirectX::XMVECTOR next(const DirectX::XMVECTOR* pose, int index, int count, float fov,
                          bool confirmed = false, std::optional<float> phase = {}, float nextMs = 0) {
        using namespace DirectX;
        auto prior = XMLoadFloat4(&applied);
        auto target = XMQuaternionIdentity();
        float weight = 1.f / (count - index + 1);
        // About 7.5 pixels at the center of a 1440p view at 60 degrees.
        // Reduce the angle at narrower FOVs to keep the same screen limit.
        const float limit = .006f * std::clamp(std::tan(.5f*fov) / .57735f, 0.f, 1.f);
        if (pose && (XMVector4IsNaN(*pose) || XMVector4IsInfinite(*pose))) return reset();
        const auto q = pose ? canonical(*pose) : XMQuaternionIdentity();
        const float angle = radians(q);
        if (angle >= XMConvertToRadians(4.f)) return reset();
        const auto current = XMLoadFloat4(&travel);
        const float blend = dt > 0 ? slow(std::max(angle,radians(current)),limit) : 0;
        // A provisional identity may simply be the last camera. Keep real
        // subpixel increments, even below the old .0002 radian dead zone.
        if (pose && (confirmed || angle >= .00001f)) {
            // Taper off before the fast-turn cutoff. There is no overscan.
            float budget = limit * std::min(1.f, (XMConvertToRadians(4.f) - angle) / XMConvertToRadians(2.f));
            float turn = std::min(angle, budget);
            if (phase) {
                // NGX splits motion into N equal steps, even when N alternates
                // between 2 and 3 on the same clock. Shift the endpoint by
                // the rounding phase, then interpolate from the last applied
                // endpoint. Retain headroom without extrapolating the pose.
                const float lead = std::min(.5f*angle, .75f*turn);
                turn = std::clamp(lead + *phase * std::min(angle,2.f*turn), 0.f, turn);
            }
            target = angle > turn ? XMQuaternionSlerp(target, q, turn / angle) : q;
            if (blend > 0) {
                // Keep half the weight on the captured view and split the
                // rest between its neighbours. Apply the clock offset to
                // their combined motion, so alternating zero/one mouse
                // counts do not switch the phase correction on and off.
                const float following = nextMs >= 1 && nextMs <= 40 ? nextMs : dt;
                const float lead = .25f*(period > 0 ? period : dt/count);
                const float offset = lead + phase.value_or(0.f)*dt;
                const float ahead = std::clamp((.5f*dt + offset)/(dt + following),0.f,.5f);
                auto adjacent = XMVectorAdd(XMVectorScale(XMQuaternionConjugate(current),.5f-ahead),
                                            XMVectorScale(q,ahead));
                auto filtered = XMQuaternionNormalize(XMVectorAdd(adjacent,XMVectorSet(0,0,0,.5f)));
                target = XMQuaternionSlerp(target,filtered,blend);
            }
            missed = bridged = false;
        } else if (blend > 0 && count == 1 && !phase && radians(prior) < .53f*limit) {
            // Standalone often finishes before the next camera even exists.
            // Split a small measured step across consecutive outputs without
            // waiting for input or extrapolating past the captured position.
            target = XMQuaternionSlerp(target,XMQuaternionConjugate(current),.5f*blend);
            missed = false;
        } else if (blend > 0 && previousMs > 0 && !missed &&
                   (index < count || (count == 1 && phase && !bridged))) {
            // The next pose can arrive between an intermediate and the real
            // frame. Distribute the two measured intervals over the clock
            // instead of holding a stale offset until the final output.
            // A 1x interval in Dynamic may also end before the next pose.
            // Bridge one such interval only, with subpixel corrections.
            auto previous = XMLoadFloat4(&preceding);
            const float use = std::min(blend,slow(radians(previous),limit));
            const float fraction = (period > 0 ? period : dt/count)/(dt + previousMs);
            auto delta = XMVectorSubtract(XMVectorScale(XMVectorAdd(previous,current),fraction),
                                          XMVectorScale(current,1.f/count));
            target = XMQuaternionNormalize(XMVectorAdd(prior,XMVectorSetW(XMVectorScale(delta,use),0)));
            if (count == 1) {
                float cap = limit/12;
                float amount = radians(target);
                if (amount > cap) target = XMQuaternionSlerp(XMQuaternionIdentity(),target,cap/amount);
                bridged = true;
            }
            weight = 1.f;
        } else if (pose) {
            return prior;
        } else if (!missed) {
            // Pending is different from a measured stop. Don't unwind to
            // zero on each intermediate, then jump forward on the original.
            if (index < count) return prior;
            weight = .5f;
            missed = true;
        }
        // Limit a late arrival or reversal to one step. Quaternion chord
        // length is 2*sin(angle/4), stable at very small camera rotations.
        float chord = XMVectorGetX(XMVector4Length(XMVectorSubtract(target, prior)));
        float step = 2 * std::sin(limit / (4 * std::max(count, 2)));
        if (chord > 0) weight = std::min(weight, step / chord);
        auto result = XMQuaternionNormalize(XMQuaternionSlerp(prior, target, weight));
        float total = radians(result);
        if (total > limit) result = XMQuaternionSlerp(XMQuaternionIdentity(), result, limit/total);
        XMStoreFloat4(&applied, result);
        return result;
    }
};

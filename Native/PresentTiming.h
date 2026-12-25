#pragma once
#include "Bridge.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <mutex>

// A single capture's timestamps follow its token through the render callback
// and the worker queue. Each segment ends exactly where the next one starts.
struct FrameTimes {
    using Point = std::chrono::steady_clock::time_point;
    Point input{}, submitted{}, queued{}, started{};
    static double ms(Point a, Point b) {
        return std::chrono::duration<double,std::milli>(b-a).count();
    }
    bool valid(Point now) const {
        return input != Point{} && input <= submitted && submitted <= queued &&
               queued <= started && started <= now && input < now;
    }
};

// Only the worker writes the interval buffer. Publish one compact snapshot
// per second, independently of Unity's frame clock and the driver overlay.
class PresentTiming {
    using Clock = std::chrono::steady_clock;
    Clock::time_point first{}, last{}, published{};
    int real{}, extra{};
    std::array<float,2048> gaps{};
    int inputSamples{};
    double inputTotalMs{};
    double game{}, render{}, queue{}, worker{};
    TimingStatsV3 snapshot{};
    std::mutex lock;
public:
    void reset() {
        first = last = {};
        real = extra = inputSamples = 0;
        inputTotalMs = game = render = queue = worker = 0;
        std::lock_guard guard(lock);
        snapshot = {};
    }

    void accepted(bool generated, Clock::time_point now, const FrameTimes& times = {}) {
        if (last == Clock::time_point{}) {
            first = last = now;
            return;
        }
        // A stall contributes its full duration. Explicit pauses reset the
        // sample, so time outside the raid never counts against gameplay.
        int n = real + extra;
        float gap = std::chrono::duration<float,std::milli>(now - last).count();
        last = now;
        gaps[n++] = gap;
        if (generated) ++extra;
        else ++real;
        // Intermediates can reference two inputs. Only pair original frames
        // with their own input marker, once DXGI accepts the present.
        if (!generated && times.valid(now)) {
            inputTotalMs += FrameTimes::ms(times.input, now);
            game += FrameTimes::ms(times.input, times.submitted);
            render += FrameTimes::ms(times.submitted, times.queued);
            queue += FrameTimes::ms(times.queued, times.started);
            worker += FrameTimes::ms(times.started, now);
            ++inputSamples;
        }
        float seconds = std::chrono::duration<float>(now - first).count();
        if (seconds < 1 && n < int(gaps.size())) return;
        int p95 = n - n/20 - 1;
        std::nth_element(gaps.begin(), gaps.begin()+p95, gaps.begin()+n);
        float longest = *std::max_element(gaps.begin()+p95, gaps.begin()+n);
        {
            std::lock_guard guard(lock);
            auto mean = [&](double ms) { return inputSamples ? float(ms/inputSamples) : 0.f; };
            snapshot = {{{real,extra,seconds,gaps[p95],longest}, inputSamples, mean(inputTotalMs)},
                        mean(game),mean(render),mean(queue),mean(worker)};
            published = now;
        }
        real = extra = inputSamples = 0;
        inputTotalMs = game = render = queue = worker = 0;
        first = now;
    }

    TimingStatsV3 read(Clock::time_point now) {
        std::lock_guard guard(lock);
        if (now - published > std::chrono::milliseconds(1500)) return {};
        return snapshot;
    }
};

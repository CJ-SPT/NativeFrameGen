#pragma once
#include "../Native/Dynamic.h"
#include "../Native/WarpCorrection.h"
#include <cmath>
#include <cstdio>

// Include after the presenter test's TEST macro. No graphics device needed.
static int checkSlowPan() {
    using namespace DirectX;
    auto turn = [](float angle) {
        return XMQuaternionRotationNormal(XMVectorSet(0,1,0,0), angle);
    };
    auto yaw = [](FXMVECTOR q) {
        return 2.f * std::atan2(XMVectorGetY(q), XMVectorGetW(q));
    };
    constexpr float period = 1000.f/180;
    constexpr float scales[] = {1.04f, .85f, 1.15f, .96f}; // Mean 1 over four inputs.
    for (float direction : {-1.f, 1.f}) {
        const float packet = direction * .001f;
        // The same steady pan can arrive as alternating zero and one mouse
        // count. Exercise both sides of the 90 FPS multiplier boundary.
        for (int rate : {78,95,103,107}) for (bool irregular : {false,true}) {
            DynamicFrames schedule;
            WarpCorrection filter;
            const float dt = 1000.f/rate;
            const float expected = .5f*packet*rate/180;
            schedule.next(dt,180,6,true);
            float prior = 0, oldPrior = 0;
            double squared = 0, oldSquared = 0;
            int outputs = 0;
            for (int j=0; j<2*rate; ++j) {
                const float ms = irregular ? dt*scales[j%4] : dt;
                const float nextMs = irregular ? dt*scales[(j+1)%4] : dt;
                const float current = j%2 ? 0.f : packet;
                const float next = packet-current;
                auto plan = schedule.next(ms,180,6,false);
                TEST(plan.evaluate && !plan.reset);
                const int count = plan.multiplier;
                filter.capture(turn(current), ms, period);
                auto pose = turn(next);
                // The previous filter multiplied the next raw increment by
                // the phase. Model the same sequence and subframe weights.
                const float oldTarget = (.5f+plan.cameraPhase)*next;
                for (int i=1; i<=count; ++i) {
                    float offset = yaw(filter.next(&pose,i,count,1.05f,true,plan.cameraPhase,nextMs));
                    float oldDelta = (oldTarget-oldPrior)/(count-i+1);
                    float step = current/count + offset-prior;
                    if (j>=4) {
                        TEST(step*direction>0 && std::abs(offset)<=.001001f);
                        double error = step-expected;
                        double oldError = current/count+oldDelta-expected;
                        squared += error*error;
                        oldSquared += oldError*oldError;
                        ++outputs;
                    }
                    prior = offset;
                    oldPrior += oldDelta;
                }
            }
            TEST(outputs>0);
            double rms = std::sqrt(squared/outputs);
            double oldRms = std::sqrt(oldSquared/outputs);
            TEST(rms < .15*std::abs(expected) && rms < .60*oldRms);
        }
        // At higher base rates the first output can miss the next pose,
        // including when it is the only output of a 1x interval.
        for (int rate : {80,100,107}) {
            WarpCorrection late;
            DynamicFrames schedule;
            const float ms=1000.f/rate;
            schedule.next(ms,180,6,true);
            float last=0;
            for (int j=0;j<rate;++j) {
                auto plan=schedule.next(ms,180,6,false);
                int count=plan.multiplier;
                float current=j%2 ? 0.f : packet;
                late.capture(turn(current),ms,period);
                auto next=turn(packet-current);
                for (int i=1;i<=count;++i) {
                    bool pending=i==1;
                    float offset=yaw(late.next(pending ? nullptr : &next,i,count,1.05f,!pending,plan.cameraPhase,ms));
                    if (j>=4) TEST(std::abs(current/count+offset-last-.5f*packet*rate/180)<.000003f);
                    last=offset;
                }
            }
        }
        // Standalone presentation can precede every subsequent pose.
        // Check actual scene travel, including the captured camera motion.
        WarpCorrection standalone;
        float prior = 0;
        for (int j=0; j<60; ++j) {
            float current = j%2 ? 0.f : packet;
            standalone.capture(turn(current), 10.f, 0.f);
            float offset = yaw(standalone.next(nullptr,1,1,1.05f));
            if (j>=4) TEST(std::abs(current+offset-prior-.5f*packet)<.000002f);
            prior = offset;
        }
    }
    puts("PASS: slow pans in both directions at 78/95/103/107 FPS, irregular cadence and standalone without late poses.");
    return 0;
}

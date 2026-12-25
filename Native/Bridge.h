#pragma once
#define NOMINMAX
#include <windows.h>
#include <d3d11_4.h>
#include <cstdint>

// All resources are owned by Unity. The bridge retains references for one camera session.
struct Frame {
    float position[3], up[3], right[3], forward[3];
    float nearZ, farZ, verticalFov, dtMs;
    float jitterX, jitterY, scaleX, scaleY;
    int reset, copied;
    // Unity column-major storage = transposed matrices for row-vector multiplication.
    float view[16], projection[16];
    int targetFps; // Dynamic only. Zero follows the window's monitor.
};
struct Stats {
    int captures, dropped, generated, realPresents, extraPresents, visible, failed, requireCopy;
};
struct DisplayStats {
    int hz, observed, midpoints, targetFps, multiplier;
};
static_assert(sizeof(Frame) == 220 && sizeof(Stats) == 32 && sizeof(DisplayStats) == 20);

#ifdef NFG_CLIENT
#define NFG extern "C" __declspec(dllimport)
#else
#define NFG extern "C" __declspec(dllexport)
#endif
// 1 = FSR 2x. 2..6 = DLSS-G. 7..9 = XeSS-FG 2x..4x.
inline constexpr int MaxMultiplier = 6;
inline constexpr int FirstXeSS = 7, LastXeSS = 9;
inline constexpr int DynamicDLSS = 10;
// Standalone Frame Warp presents one real image per capture.
inline constexpr int WarpOnly = 11;
struct WarpStats { int originals, extras; };
struct TimingStats {
    int originals, extras;
    float seconds, p95Ms, longestMs;
};
static_assert(sizeof(TimingStats) == 20);
struct TimingStatsV2 {
    TimingStats frames;
    int inputSamples;
    float inputToPresentMs;
};
static_assert(sizeof(TimingStatsV2) == 28);
struct TimingStatsV3 {
    TimingStatsV2 totals;
    float gameMs, renderMs, queueMs, workerMs;
};
static_assert(sizeof(TimingStatsV3) == 44);
NFG TimingStats NfgTiming();
NFG TimingStatsV2 NfgTimingV2();
NFG TimingStatsV3 NfgTimingV3();
NFG int NfgNvidiaMax(HMODULE runtime, unsigned deviceId);
NFG int NfgIntelMax(HMODULE runtime, HMODULE latency, unsigned vendorId, unsigned deviceId);
NFG int NfgStartV4(HMODULE runtime, int mode, HWND window, ID3D11Texture2D* color, ID3D11Texture2D* depth,
                 ID3D11Texture2D* motion, ID3D11Texture2D* scene, HMODULE latency = nullptr);
NFG int NfgStartV5(HMODULE runtime, int mode, HWND window, ID3D11Texture2D* color, ID3D11Texture2D* depth,
                 ID3D11Texture2D* motion, ID3D11Texture2D* scene, HMODULE latency, HMODULE warp);
NFG void NfgLateCamera(int session, int sourceToken, const float* nextView);
NFG void NfgLateCameraV2(int session, int sourceToken, const float* nextView, int confirmed);
NFG void NfgLateCameraV3(int session, int sourceToken, const float* nextView, int confirmed, float nextMs);
NFG WarpStats NfgWarpStats();
NFG void NfgSimulation(int session, int begin);
NFG int NfgFrameV2(int session, const Frame* data);
// Time already elapsed since this Unity frame's input update. Negative if absent.
NFG int NfgFrameV3(int session, const Frame* data, float inputAgeMs);
NFG void NfgPause(int session);
NFG void __stdcall NfgRender(int eventId);
NFG void NfgEndCapture(); // Release camera resources, allow NGX initialization reuse.
NFG void NfgStop();
NFG Stats NfgStats();
NFG DisplayStats NfgDisplayV2();
NFG void NfgError(char* message, int capacity);

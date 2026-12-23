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
};
struct Stats {
    int captures, dropped, generated, realPresents, extraPresents, visible, failed, requireCopy;
};
struct DisplayStats {
    int hz, observed, midpoints;
};
static_assert(sizeof(Frame) == 216 && sizeof(Stats) == 32 && sizeof(DisplayStats) == 12);

#ifdef NFG_CLIENT
#define NFG extern "C" __declspec(dllimport)
#else
#define NFG extern "C" __declspec(dllexport)
#endif
// 1 = FSR 2x. 2..6 = NVIDIA DLSS-G output multiplier. Off never starts a session.
inline constexpr int MaxMultiplier = 6;
NFG int NfgNvidiaMax(HMODULE runtime, unsigned deviceId);
NFG int NfgStartV3(HMODULE runtime, int mode, HWND window, ID3D11Texture2D* color, ID3D11Texture2D* depth,
                 ID3D11Texture2D* motion, ID3D11Texture2D* scene);
NFG int NfgFrame(int session, const Frame* data);
NFG void NfgPause(int session);
NFG void __stdcall NfgRender(int eventId);
NFG void NfgStop();
NFG Stats NfgStats();
NFG DisplayStats NfgDisplay();
NFG void NfgError(char* message, int capacity);

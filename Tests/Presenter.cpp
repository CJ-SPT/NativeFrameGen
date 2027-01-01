// Exercise the same entry points as the Unity plugin, on a private hidden HWND.
#include "../Native/Bridge.h"
#include "../Native/Dynamic.h"
#include "../Native/WarpCorrection.h"
#include "../Native/PresentTiming.h"
#include "../Native/QueuePacing.h"
#include <wrl/client.h>
#include <DirectXPackedVector.h>
#include <vector>
#include <cstdio>
#include <cmath>
#include <DirectXMath.h>
#include <chrono>
#include <functional>
#include <cstring>
using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;
#include "Dlaa.h"

#ifdef NFG_INVALID_REDIST
// Only the second test EXE requests an unavailable Agility runtime. The
// regular presenter and the game's D3D12 directory remain untouched.
#include <d3d12.h>
extern "C" __declspec(dllexport) const UINT D3D12SDKVersion = 699;
extern "C" __declspec(dllexport) const char* D3D12SDKPath = ".\\MissingAgilitySDK\\";
#endif

static int fail(const char* condition, int line) {
    char message[512]{};
    NfgError(message, sizeof(message));
    fprintf(stderr, "line %d: %s failed. %s\n", line, condition, message);
    NfgStop();
    return 1;
}
#define TEST(c) do { if (!(c)) return fail(#c, __LINE__); } while(0)
#include "DeadlineCheck.h"
#include "NearPan.h"
#include "CameraHistoryCheck.h"
#include "SlowPanCheck.h"

static int checkTiming() {
    if (checkDeadlines() || checkCameraHistory() || checkSlowPan()) return 1;
    using namespace std::chrono_literals;
    PresentTiming timing;
    auto now = Clock::now();
    timing.accepted(false,now);
    // Exactly one second of 2x activity, including a short pair and a stall.
    for (int i=1;i<=150;++i) {
        now += i<=100 ? 6ms : i==101 ? 1ms : i==102 ? 15ms : 8ms;
        // Inputs on generated frames must never bias the latency sample.
        timing.accepted(i%2!=0,now,{now-(i%2 ? 100ms : 60ms),now-48ms,now-27ms,now-15ms});
    }
    auto detail = timing.read(now);
    auto sample = detail.totals;
    TEST(sample.frames.seconds==1 && sample.frames.originals==75 && sample.frames.extras==75);
    TEST(sample.frames.p95Ms==8 && sample.frames.longestMs==15);
    TEST(sample.inputSamples==75 && sample.inputToPresentMs==60.f);
    TEST(detail.gameMs==12 && detail.renderMs==21 && detail.queueMs==12 && detail.workerMs==15);
    for (int i=0; i<100; ++i) {
        now += 10ms;
        if (i==0) timing.accepted(false,now,{now-11ms,now-10ms,now-5ms,now});
        else if (i==1) timing.accepted(false,now,{now-19ms,now-15ms,now-8ms,now});
        else if (i==2) timing.accepted(false,now,{now-8ms,now-6ms,now,now-2ms});
        else timing.accepted(false,now);
    }
    sample=timing.read(now).totals;
    TEST(sample.inputSamples==2 && sample.inputToPresentMs==15.f);
    for (int i=0; i<100; ++i) {
        now += 10ms;
        timing.accepted(false,now);
    }
    TEST(!timing.read(now).totals.inputSamples && !timing.read(now).totals.inputToPresentMs);
    TEST(timing.read(now+2s).totals.frames.seconds==0);
    timing.reset();
    TEST(timing.read(now).totals.frames.seconds==0 && !timing.read(now).totals.inputSamples);
    QueuePacing pacing;
    TEST(pacing.spacing(5,3,15)==5 && pacing.spacing(5,3,0)==5);
    // Fixed generation shares recovery across all the outputs.
    float fixedBacklog=15;
    for (int i=0;i<35;++i) {
        float step=pacing.spacing(5,3,fixedBacklog);
        TEST(step>=4.75f && step<=5);
        fixedBacklog+=step*3-15;
    }
    TEST(fixedBacklog>=0 && fixedBacklog<1.6f);
    TEST(pacing.spacing(6,1,50)==6 && pacing.spacing(5,3,15)==5);
    // At 66 FPS a delayed capture must drain without compressing the
    // individual 180 Hz intervals or interrupting the NGX sequence.
    DynamicFrames scheduler;
    constexpr float dt=1000.f/66;
    scheduler.next(dt,180,6,true);
    float backlog=15;
    for (int i=0;i<66;++i) {
        auto plan=scheduler.next(dt,180,6,false,backlog);
        TEST(plan.evaluate && !plan.reset && (plan.multiplier==2 || plan.multiplier==3));
        TEST(std::abs(plan.spacingMs-1000.f/180)<.001f);
        backlog+=plan.spacingMs*plan.multiplier-dt;
    }
    TEST(backlog>=0 && backlog<1000.f/180);
    puts("PASS: Frame Warp submission clock, input-to-present pairing, missing markers, p95, stall and pause.");
    return 0;
}

static int checkCorrection() {
    using namespace DirectX;
    auto yaw = [](FXMVECTOR q) { return 2*std::atan2(XMVectorGetY(q), XMVectorGetW(q)); };
    auto right = XMQuaternionRotationNormal(XMVectorSet(0,1,0,0), .012f);
    auto left = XMQuaternionConjugate(right);
    auto fast = XMQuaternionRotationNormal(XMVectorSet(0,1,0,0), .2f);
    WarpCorrection filter;
    for (int count = 1; count <= MaxMultiplier; ++count) {
        filter.reset();
        float step = .006f / std::max(count,2);
        // A new sample arriving only on originals used to produce a
        // backwards step on each intermediate, even in a constant pan.
        float last = 0;
        for (int pair=0; pair<12; ++pair) for (int i=1; i<=count; ++i) {
            float now = yaw(filter.next(i==count ? &right : nullptr,i,count,1.05f));
            TEST(now >= last-.000001f && now <= .006001f && now-last <= step+.000001f);
            last = now;
        }
        TEST(std::abs(last-.006f) < .000001f);
        auto unchanged = XMQuaternionIdentity();
        for (int pair=0; pair<5; ++pair) for (int i=1; i<=count; ++i) {
            float now = yaw(filter.next(i==count ? &right : &unchanged,i,count,1.05f));
            TEST(std::abs(now-last) < .000001f);
        }
        for (int pair=0; pair<8; ++pair) for (int i=1; i<=count; ++i)
            last = yaw(filter.next(&unchanged,i,count,1.05f,true));
        TEST(std::abs(last) < .000001f);
        for (int pair=0; pair<2; ++pair) for (int i=1; i<=count; ++i)
            last = yaw(filter.next(&right,i,count,1.05f));
        TEST(std::abs(last-.006f) < .000001f);
        for (int pair=0; pair<4; ++pair) for (int i=1; i<=count; ++i) {
            float now = yaw(filter.next(&left,i,count,1.05f));
            TEST(now <= last+.000001f && last-now <= step+.000001f);
            last = now;
        }
        TEST(std::abs(last+.006f) < .000001f);
        for (int pair=0; pair<2; ++pair) for (int i=1; i<=count; ++i)
            last = yaw(filter.next(nullptr,i,count,1.05f));
        TEST(std::abs(last) < .000001f);
    }
    // A provisional zero may still be the preceding camera. A confirmed
    // zero must settle on the intermediates as well as on the original.
    for (int i=1;i<=3;++i) filter.next(&right,i,3,1.05f,true);
    auto still=XMQuaternionIdentity();
    TEST(std::abs(yaw(filter.next(&still,1,3,1.05f,false))-.006f)<.000001f);
    for (int i=1;i<=3;++i)
        TEST(std::abs(yaw(filter.next(&still,i,3,1.05f,true))-(3-i)*.002f)<.000001f);

    // A constant yaw should advance by angle * rate/target on every output,
    // including the transition between a two-step and a three-step pair.
    for (int rate : {66,75,80}) for (float angle : {-.004f,-.0004f,.0004f,.004f}) {
        DynamicFrames controller;
        controller.next(1000.f/rate,180,6,true);
        filter.reset();
        auto pose=XMQuaternionRotationNormal(XMVectorSet(0,1,0,0),angle);
        float prior=0;
        for (int j=0;j<rate*2;++j) {
            auto plan=controller.next(1000.f/rate,180,6,false);
            int count=plan.multiplier;
            for (int i=1;i<=count;++i) {
                float offset=yaw(filter.next(&pose,i,count,1.05f,true,plan.cameraPhase));
                float step=angle/count+offset-prior;
                if (j>=2) TEST(std::abs(step-angle*rate/180)<.000002f);
                TEST(std::abs(offset)<=std::abs(angle)+.000001f && offset*angle>=0);
                prior=offset;
            }
        }
    }
    // Repeated slow mouse packets can have uneven angular deltas even
    // with perfect pacing. Check the resulting travel of every subframe.
    for (float direction : {-1.f,1.f}) {
        filter.reset();
        float prior=0;
        for (int j=0;j<30;++j) {
            float current=direction*(j%2 ? .001f : .003f);
            auto pose=XMQuaternionRotationNormal(XMVectorSet(0,1,0,0),direction*.004f-current);
            for (int i=1;i<=2;++i) {
                float offset=yaw(filter.next(&pose,i,2,1.05f,true,0.f));
                if (j>0) TEST(std::abs(current/2+offset-prior-direction*.001f)<.000002f);
                prior=offset;
            }
        }
    }
    filter.reset();
    puts("PASS: Frame Warp slow pans at 66/75/80 FPS, uneven mouse increments, provisional and confirmed stops.");
    float narrow = yaw(filter.next(&right,1,1,.5f));
    TEST(narrow > 0 && narrow < .0015f);
    TEST(yaw(filter.next(&fast,1,1,1.05f)) == 0);
    TEST(yaw(filter.next(&right,1,1,1.05f)) > 0);
    TEST(yaw(filter.reset()) == 0 && yaw(filter.next(nullptr,1,2,1.05f)) == 0);
    puts("PASS: Frame Warp late poses, reversals, missed updates, narrow FOV, cuts and fast turns.");
    return 0;
}

static int checkDynamic() {
    for (int max = 3; max <= MaxMultiplier; ++max) {
        DynamicFrames scheduler;
        for (int rate : {30, 36, 45, 60, 66, 75, 90, 105, 120, 180, 240}) {
            scheduler.next(1000.f/rate, 180, max, true);
            int total = 0;
            const float step = 1000.f / std::clamp(180, rate, rate*max);
            for (int i = 0; i < rate; ++i) {
                auto plan = scheduler.next(1000.f/rate, 180, max, false);
                TEST(!plan.reset && plan.multiplier >= 1 && plan.multiplier <= max);
                TEST(plan.evaluate == (rate < 180));
                TEST(std::abs(plan.spacingMs - step) < .001f);
                total += plan.multiplier;
                TEST(std::abs(total * step - (i+1)*1000.f/rate) <= step*.501f);
            }
            TEST(total == std::clamp(180, rate, rate*max));
        }
        // Individual intervals stay uniform and phase error cannot accumulate.
        scheduler.next(13, 180, max, true);
        double source = 0, scheduled = 0;
        int outputs = 0;
        for (float ms : {13.f, 14.f, 12.f, 15.f, 13.f, 13.f, 14.f, 11.f, 12.f, 14.f}) {
            auto plan = scheduler.next(ms, 180, max, false);
            source += ms;
            scheduled += plan.spacingMs * plan.multiplier;
            outputs += plan.multiplier;
            TEST(std::abs(plan.spacingMs - 1000.f/180) < .001f);
            TEST(std::abs(source - scheduled) < .501 * 1000 / 180);
            TEST(std::abs(outputs - source * .180) <= .501);
        }
        scheduler.next(10, 200, max, true);
        TEST(scheduler.next(99, 200, max, false).multiplier <= 3);
        // Approach the target from below without a cut. An EMA can settle a
        // few floating-point units above the exact period.
        scheduler.next(16, 180, max, true);
        for (int i=0; i<60; ++i) scheduler.next(1000.f/180, 180, max, false);
        TEST(!scheduler.next(1000.f/180, 180, max, false).evaluate);
        for (int i=0; i<60; ++i) scheduler.next(5, 180, max, false);
        TEST(!scheduler.next(5, 180, max, false).evaluate);
        TEST(!scheduler.next(16, 180, max, false).evaluate);
        TEST(scheduler.next(16, 180, max, false).reset);
    }
    puts("PASS: Dynamic cadence, bounded original timing error, jitter, GPU limits, hitch, bypass and re-entry.");
    return 0;
}

// The test host stays hidden. Pump the async child show/hide requests and
// verify its own style instead of asking if the entire ancestry is visible.
static bool childState(HWND host, bool expected) {
    MSG msg{};
    while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
    HWND child = GetWindow(host, GW_CHILD);
    if (!child || IsWindowEnabled(child) || GetFocus() == child) return false;
    return bool(GetWindowLongPtrW(child,GWL_STYLE) & WS_VISIBLE) == expected;
}

// The source keeps rendering independently of the presenter, as Unity does.
// Alternate paired submissions to exercise bursts from the render thread.
static int pacing(int id, Frame frame, ID3D11DeviceContext* ctx, ID3D11Texture2D* back,
                  ID3D11Texture2D* scene, int fps, bool paired, IDXGISwapChain* display = nullptr,
                  ID3D11RenderTargetView* view = nullptr, bool warp = false, bool steady = false,
                  const std::function<bool(bool)>& renderDlaa = {}) {
    const int count=renderDlaa ? 1200 : 180;
    float worstP95{}, longest{};
    const auto before=NfgStats();
    const auto prev=NfgDisplayV2();
    const auto prevWarp=NfgWarpStats();
    HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
    TEST(timer);
    frame.dtMs=1000.f/fps;
    auto start=Clock::now();
    for (int i=0; i<count; ++i) {
        int index=paired ? i - i%2 : i;
        auto deadline=start+std::chrono::nanoseconds(1000000000ll*index/fps);
        LARGE_INTEGER due{};
        due.QuadPart=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-deadline).count()/100;
        if (due.QuadPart < 0) {
            TEST(SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE));
            TEST(WaitForSingleObject(timer,1000)==WAIT_OBJECT_0);
        }
        MSG msg{};
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
        NfgSimulation(id,1);
        if (display) ctx->OMSetRenderTargets(1,&view,nullptr);
        if (renderDlaa) TEST(renderDlaa(i==0));
        NfgSimulation(id,0);
        // Move a bright square across the display using GPU copies only.
        D3D11_BOX box{800,460,0,960,620,1};
        ctx->CopyResource(back,scene);
        ctx->CopySubresourceRegion(back,0,32+(i%180)*8,320,0,scene,0,&box);
        frame.reset=i==0 || (!steady && i%45==0);
        NfgRender(-id);
        // Emulate 5 ms of game processing before the capture. The measured
        // interval must also include time waiting for the real presentation.
        int token=warp ? NfgFrameV3(id,&frame,5.f) : NfgFrameV2(id,&frame);
        NfgRender(token);
        if (warp) {
            // Submit a newer rotation four milliseconds *after* D3D11 queues
            // the capture. A presenter that samples at capture time must fail.
            due.QuadPart=-40000;
            TEST(SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE));
            TEST(WaitForSingleObject(timer,1000)==WAIT_OBJECT_0);
            using namespace DirectX;
            XMFLOAT4X4 next;
            XMStoreFloat4x4(&next, XMMatrixRotationY(.012f)*XMMatrixScaling(1,1,-1));
            NfgLateCameraV2(id,token,&next._11,1);
            // The normal report covers only the last completed second. Poll
            // through a longer pan so earlier hitches are visible as well.
            if (renderDlaa && i%20==0 && i>=2*fps) {
                auto window=NfgTimingV3().totals.frames;
                worstP95=std::max(worstP95,window.p95Ms);
                longest=std::max(longest,window.longestMs);
            }
        }
        if (display) {
            auto result=display->Present(0,DXGI_PRESENT_DO_NOT_WAIT);
            TEST(SUCCEEDED(result) || result==DXGI_ERROR_WAS_STILL_DRAWING);
        }
    }
    CloseHandle(timer);
    double elapsed=std::chrono::duration<double>(Clock::now()-start).count();
    Sleep(85);
    auto after=NfgStats();
    auto samples=NfgDisplayV2();
    int real=after.realPresents-before.realPresents, extra=after.extraPresents-before.extraPresents;
    printf("PACING: %.1f fps%s, %d inputs, %d originals + %d generated, %d dropped, %.2fx submitted\n",
        (count-1)/elapsed,paired ? " paired" : "",count,real,extra,after.dropped-before.dropped,1.*(real+extra)/count);
    printf("DXGI: %d Hz, %d distinct samples including %d generated\n",
        samples.hz,samples.observed-prev.observed,samples.midpoints-prev.midpoints);
    TEST(!after.failed && real);
    if (warp) {
        auto applied=NfgWarpStats();
        auto detail=NfgTimingV3();
        auto extended=detail.totals;
        auto timing=extended.frames;
        TEST(timing.seconds >= 1 && timing.originals>0 && timing.extras>0);
        TEST(timing.p95Ms>0 && timing.p95Ms<=timing.longestMs);
        if (renderDlaa) {
            TEST(worstP95>0 && longest>=worstP95);
            printf("TIMING: DLAA sustained pan, worst sampled 1s p95 %.2f ms, longest %.2f ms\n",
                std::max(worstP95,timing.p95Ms),std::max(longest,timing.longestMs));
        }
        TEST(extended.inputSamples==timing.originals && extended.inputToPresentMs>=5.f);
        TEST(std::abs(detail.gameMs-5.f)<.001f && detail.renderMs>=0 && detail.queueMs>=0 && detail.workerMs>=0);
        TEST(std::abs(detail.gameMs+detail.renderMs+detail.queueMs+detail.workerMs-extended.inputToPresentMs)<.01f);
        printf("TIMING: %.2f game + %.2f render callback + %.2f queue + %.2f worker ms\n",
            detail.gameMs,detail.renderMs,detail.queueMs,detail.workerMs);
        printf("TIMING: %.2f ms input to present, %d originals (synthetic 5 ms input age)\n",
            extended.inputToPresentMs,extended.inputSamples);
        printf("TIMING: %.1f submitted FPS (%.1f real + %.1f generated), %.2f ms p95, %.2f ms max\n",
            (timing.originals+timing.extras)/timing.seconds, timing.originals/timing.seconds,
            timing.extras/timing.seconds, timing.p95Ms, timing.longestMs);
        TEST(applied.originals-prevWarp.originals > count/2 && applied.extras>prevWarp.extras);
        printf("PASS: Frame Warp late updates at %d FPS, %d real + %d generated evaluations.\n",
            fps,applied.originals-prevWarp.originals,applied.extras-prevWarp.extras);
    }
    if (frame.targetFps) {
        TEST(samples.targetFps == frame.targetFps);
        if (fps >= frame.targetFps) {
            TEST(!extra && after.generated == before.generated);
        } else {
            // Four cuts suppress extras. Allow some late submissions on a loaded GPU.
            const double expected = double(count) * frame.targetFps / fps;
            TEST(real + extra > expected * .85 && real + extra <= expected + 2);
        }
    } else TEST(extra);
    if (paired && !display) TEST(real+extra > count*3/2);
    return 0;
}

int wmain(int argc, wchar_t** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    const bool dynamic = argc>2 && std::wcscmp(argv[argc-2],L"--dynamic")==0;
    const bool longGap = argc>1 && std::wcscmp(argv[1],L"--long-gap")==0;
    if (dynamic && checkDynamic()) return 1;
    auto hasOption = [&](const wchar_t* option) {
        for (int i=1; i<argc; ++i) if (!std::wcscmp(argv[i],option)) return true;
        return false;
    };
    const bool rtss=hasOption(L"--rtss");
    const bool visible=rtss || (argc>1 && std::wcscmp(argv[1],L"--display")==0);
    const bool concurrent=visible || hasOption(L"--concurrent");
    const bool panDlaa=argc==5 && std::wcscmp(argv[1],L"--pace-dlaa")==0;
    const bool stress=panDlaa || concurrent || (argc>1 && std::wcscmp(argv[1],L"--pace")==0);
    const bool nvidia=argc>1 && std::wcscmp(argv[argc-1],L"--nvidia")==0;
    const bool warp=argc>2 && std::wcscmp(argv[argc-2],L"--warp")==0;
    if (warp && (checkCorrection() || checkTiming())) return 1;
    const bool intel=argc>1 && std::wcscmp(argv[argc-1],L"--intel")==0;
    const bool dlaa=panDlaa || (argc>2 && std::wcscmp(argv[1],L"--dlaa")==0);
    const bool balanced=argc>2 && std::wcscmp(argv[1],L"--balanced")==0;
    const bool fullHD=(stress && !panDlaa && !(warp && concurrent)) || balanced;
    const UINT w=fullHD?1920:2560, h=fullHD?1080:1440;
    const UINT rw=dlaa?w:balanced?1114:stress?1129:1505, rh=dlaa?h:balanced?626:stress?635:847;
    for (DWORD i=0;; ++i) {
        DISPLAY_DEVICEW d{sizeof(d)};
        if (!EnumDisplayDevicesW(nullptr,i,&d,0)) break;
        if (!(d.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)) continue;
        DEVMODEW m{};
        m.dmSize=sizeof(m);
        if (EnumDisplaySettingsW(d.DeviceName,ENUM_CURRENT_SETTINGS,&m))
            printf("Monitor %lu: %lux%lu %luHz%s\n",i,m.dmPelsWidth,m.dmPelsHeight,m.dmDisplayFrequency,
                   d.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE ? " primary" : "");
    }
    auto window = CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,L"STATIC",L"Frame generation test",WS_POPUP,
        0,0,w,h,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    TEST(window);
    wchar_t runtimePath[MAX_PATH]{};
    HMODULE latency = nullptr;
    if (intel) {
        TEST(GetFullPathNameW(L"libxell.dll",MAX_PATH,runtimePath,nullptr));
        latency = LoadLibraryExW(runtimePath,nullptr,LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        TEST(latency);
    }
    auto file = intel ? L"libxess_fg.dll" : nvidia ? L"ngx\\nvngx_dlssg.dll" : L"amd_fidelityfx_framegeneration_dx12.dll";
    auto size = GetFullPathNameW(file,MAX_PATH,runtimePath,nullptr);
    TEST(size && size < MAX_PATH);
    auto runtime = LoadLibraryExW(runtimePath,nullptr,
        LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    TEST(runtime);
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGISwapChain> chain;
    DXGI_SWAP_CHAIN_DESC display{};
    display.BufferDesc.Width=w; display.BufferDesc.Height=h;
    display.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    display.BufferCount=2; display.SampleDesc.Count=1;
    display.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
    display.Windowed=TRUE; display.OutputWindow=window;
    display.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
    TEST(SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,
        D3D11_SDK_VERSION,&display,&chain,&dev,nullptr,&ctx)));
    ComPtr<ID3D11Texture2D> back;
    ComPtr<ID3D11RenderTargetView> view;
    TEST(SUCCEEDED(chain->GetBuffer(0,IID_PPV_ARGS(&back))));
    TEST(SUCCEEDED(dev->CreateRenderTargetView(back.Get(),nullptr,&view)));
    if (rtss) {
        // Let the overlay see a running D3D11 host before creating a D3D12 surface.
        TEST(SetWindowPos(window,HWND_TOP,16,16,512,288,SWP_NOACTIVATE|SWP_SHOWWINDOW));
        const float background[]{.08f,.1f,.16f,1};
        for (int i=0; i<150; ++i) {
            MSG msg{};
            while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
            ctx->ClearRenderTargetView(view.Get(),background);
            TEST(SUCCEEDED(chain->Present(0,0)));
            Sleep(16);
        }
        TEST(GetModuleHandleW(L"RTSSHooks64.dll"));
        puts("RTSS active on D3D11 host.");
    }
    printf("Render %ux%u -> display %ux%u, gamma UNorm\n",rw,rh,w,h);
    auto make = [&](UINT x, UINT y, DXGI_FORMAT format) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=x; desc.Height=y; desc.MipLevels=1; desc.ArraySize=1;
        desc.SampleDesc.Count=1; desc.Format=format;
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> t;
        dev->CreateTexture2D(&desc,nullptr,&t);
        return t;
    };
    auto color=make(w,h,DXGI_FORMAT_R8G8B8A8_UNORM);
    auto depth=make(rw,rh,DXGI_FORMAT_R32_FLOAT);
    auto motion=make(rw,rh,DXGI_FORMAT_R16G16_FLOAT);
    auto scene=make(w,h,DXGI_FORMAT_R8G8B8A8_UNORM);
    TEST(color && depth && motion && scene);
    auto input=balanced ? make(rw,rh,DXGI_FORMAT_R8G8B8A8_UNORM) : scene;
    TEST(input);
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC gpu{};
    TEST(SUCCEEDED(dev.As(&dxgi)) && SUCCEEDED(dxgi->GetAdapter(&adapter)) && SUCCEEDED(adapter->GetDesc(&gpu)));
#ifdef NFG_INVALID_REDIST
    auto hostDevice = [&] { return D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_12_0, __uuidof(ID3D12Device), nullptr); };
    if (hostDevice() != D3D12_ERROR_INVALID_REDIST) {
        puts("SKIP: Windows did not reject the missing Agility SDK.");
        return 0;
    }
    TEST(!NfgInvalidRedist());
    if (!intel && !nvidia) {
        TEST(!NfgStartV4(runtime,1,window,color.Get(),depth.Get(),motion.Get(),scene.Get()));
        char reason[512]{};
        NfgError(reason, sizeof reason);
        TEST(NfgInvalidRedist() && strstr(reason,"0x887E0003") && strstr(reason,"D3D12Core.dll"));
        TEST(!NfgStats().captures && hostDevice() == D3D12_ERROR_INVALID_REDIST);
        puts("PASS: invalid Agility runtime blocks FSR before dispatch and reports the repair.");
        return 0;
    }
#endif
    DlaaTest aa;
    if (dlaa || balanced) {
        if (gpu.VendorId != 0x10de) { puts("SKIP: DLSS importer needs NVIDIA graphics."); return 0; }
        int result = aa.start(dev.Get(),argv[2],w,h,balanced);
        if (result > 0) { puts("SKIP: DLSS importer requires compatible driver and GPU."); return 0; }
        TEST(!result);
    }
    const bool expect11=!intel && (hasOption(L"--expect-d3d11") || GetModuleHandleW(L"RTSSHooks64.dll"));
    int limit = 1;
    if (intel) {
        int max = NfgIntelMax(runtime, latency, gpu.VendorId, gpu.DeviceId);
        TEST(max >= 0);
        if (!max) { puts("SKIP: Intel XeSS frame generation unavailable."); return 0; }
        printf("GPU: %ls. XeSS-FG maximum %dx\n",gpu.Description,max);
        TEST(max >= 2 && max <= 4 && (gpu.VendorId == 0x8086 || max == 2));
        limit = FirstXeSS + max - 2;
    }
    if (nvidia) {
        limit = NfgNvidiaMax(runtime, gpu.DeviceId);
        TEST(limit >= 0);
        if (!limit && !warp) { puts("SKIP: NVIDIA frame generation unavailable."); return 0; }
        printf("GPU: %ls. NGX maximum %dx\n", gpu.Description,limit);
    }
#ifdef NFG_INVALID_REDIST
    TEST(NfgInvalidRedist() && hostDevice() == D3D12_ERROR_INVALID_REDIST);
#else
    TEST(!NfgInvalidRedist());
#endif
    TEST(!NfgStartV4(runtime,0,window,color.Get(),depth.Get(),motion.Get(),nullptr));
    TEST(!NfgStartV4(runtime,DynamicDLSS+1,window,color.Get(),depth.Get(),motion.Get(),nullptr));
    if (dynamic && limit < 3) {
        TEST(!NfgStartV4(runtime,DynamicDLSS,window,color.Get(),depth.Get(),motion.Get(),nullptr));
        puts("SKIP: Dynamic requires NVIDIA multi frame generation.");
        return 0;
    }
    if (warp) {
        TEST(nvidia);
        size = GetFullPathNameW(L"FrameWarp\\nvngx_latewarp.dll",MAX_PATH,runtimePath,nullptr);
        TEST(size && size<MAX_PATH);
        auto latewarp = LoadLibraryExW(runtimePath, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        TEST(latewarp);
        TEST(!NfgStartV5(runtime,2,window,color.Get(),depth.Get(),motion.Get(),nullptr,nullptr,latewarp));
        TEST(!NfgStartV5(runtime,1,window,color.Get(),depth.Get(),motion.Get(),scene.Get(),nullptr,latewarp));
        std::vector<UINT> rgba(w*h,0xff181818), velocity(rw*rh);
        std::vector<float> z(rw*rh,.003f);
        auto stripe = [&](UINT center, int radius, UINT value) {
            for (UINT y=0; y<h; ++y) std::fill_n(&rgba[y*w+center-radius],2*radius+1,value);
        };
        stripe(w/2,64,0xffe0e0e0);
        stripe(3*w/4,12,0xffff0000);
        auto raw=make(w,h,DXGI_FORMAT_R8G8B8A8_UNORM);
        TEST(raw);
        ctx->UpdateSubresource(raw.Get(),0,nullptr,rgba.data(),4*w,0);
        ctx->CopyResource(scene.Get(),raw.Get());
        stripe(w/4,12,0xff00ff00);
        D3D11_BOX hud{w/4-12,0,0,w/4+13,h,1};
        // Match the actual silhouette. A wide depth border masks displaced
        // copies of the blue stripe outside the original foreground.
        for (UINT y=0;y<rh;++y) for (UINT x=0;x<rw;++x)
            if (std::abs(int((x+.5f)*w/rw)-int(3*w/4)) <= 12) z[y*rw+x]=.105f;
        ctx->UpdateSubresource(depth.Get(),0,nullptr,z.data(),4*rw,0);
        ctx->UpdateSubresource(motion.Get(),0,nullptr,velocity.data(),4*rw,0);
        using namespace DirectX;
        Frame f{};
        f.up[1]=f.right[0]=f.forward[2]=1;
        f.nearZ=.1f; f.farZ=500; f.verticalFov=1.05f; f.dtMs=1000.f/60;
        f.scaleX=-float(rw); f.scaleY=-float(rh); f.copied=1; f.targetFps=180;
        auto flip = XMMatrixScaling(1,1,-1);
        XMFLOAT4X4 matrix;
        XMStoreFloat4x4(&matrix,flip);
        memcpy(f.view,&matrix,sizeof(matrix));
        XMStoreFloat4x4(&matrix,flip * XMMatrixPerspectiveFovLH(f.verticalFov,float(w)/h,f.farZ,f.nearZ));
        memcpy(f.projection,&matrix,sizeof(matrix));
        for (int mode : {WarpOnly,2,DynamicDLSS}) {
            if (panDlaa && mode!=DynamicDLSS) continue;
            if (stress && !concurrent && mode==WarpOnly) continue;
            if (mode == 2 && limit < 2) continue;
            if (mode == DynamicDLSS && limit < 3) continue;
            printf("Testing Frame Warp mode %d\n",mode);
            int id=NfgStartV5(mode==WarpOnly ? nullptr : runtime,mode,window,color.Get(),depth.Get(),
                              motion.Get(),scene.Get(),nullptr,latewarp);
            TEST(id);
            TEST(bool(NfgD3D11Output())==expect11);
            for (int i=0;i<9;++i) {
                f.reset=i==0 || i==6;
                if (dlaa) TEST(aa.render(ctx.Get(),raw.Get(),scene.Get(),depth.Get(),motion.Get(),rw,rh,w,h,f.reset));
                ctx->CopyResource(color.Get(),scene.Get());
                ctx->UpdateSubresource(color.Get(),0,&hud,rgba.data()+hud.left,4*w,0);
                NfgRender(-id);
                int token=NfgFrameV2(id,&f);
                XMStoreFloat4x4(&matrix,XMMatrixRotationY(i==7 ? -.012f : i==5 ? .2f : .012f)*flip);
                // Publish one update after the capture reaches the worker.
                // The remaining intermediates and real frame must still use it.
                bool late = mode != WarpOnly && i==2;
                if (late) NfgRender(token);
                NfgLateCamera(i==4 ? id+1 : id,i==3 ? token-1 : token,i==8 ? nullptr : &matrix._11);
                if (!late) NfgRender(token);
                for (int j=0;j<1500 && !NfgStats().failed && NfgStats().realPresents<=i;++j) Sleep(2);
                TEST(!NfgStats().failed && NfgStats().realPresents==i+1);
            }
            auto stats=NfgWarpStats();
            int added=mode==WarpOnly ? 0 : mode==DynamicDLSS ? 2 : 1;
            TEST(stats.originals==4 && stats.extras==5*added && NfgStats().extraPresents==7*added);
            if (!stress && !dlaa && mode!=DynamicDLSS) {
                if (checkNearPan(id,f,ctx.Get(),color.Get(),scene.Get(),depth.Get(),motion.Get(),mode==WarpOnly ? 4 : 5))
                    return 1;
                TEST(NfgWarpStats().originals>stats.originals);
                ctx->CopyResource(scene.Get(),raw.Get());
                ctx->UpdateSubresource(depth.Get(),0,nullptr,z.data(),4*rw,0);
                ctx->UpdateSubresource(motion.Get(),0,nullptr,velocity.data(),4*rw,0);
            }
            if (!stress && mode==DynamicDLSS) {
                // At 75 -> 180, one repeat of 2,3,2,3,2 per direction.
                // The static stripe isolates the GPU's camera correction.
                Frame pan=f;
                pan.dtMs=1000.f/75;
                for (int i=9;i<23;++i) {
                    int step=(i-9)%7;
                    pan.reset=step==0;
                    float yaw=step==6 ? 0.f : i<16 ? .004f : -.004f;
                    NfgRender(-id);
                    int token=NfgFrameV2(id,&pan);
                    NfgLateCameraV2(id,token,pan.view,0);
                    XMStoreFloat4x4(&matrix,XMMatrixRotationY(yaw)*flip);
                    NfgLateCameraV2(id,token,&matrix._11,1);
                    NfgRender(token);
                    for (int j=0;j<1500 && !NfgStats().failed && NfgStats().realPresents<=i;++j) Sleep(2);
                    TEST(!NfgStats().failed && NfgStats().realPresents==i+1);
                }
                TEST(NfgWarpStats().originals==stats.originals+10);
                puts("PASS: Frame Warp fractional pan displacement and stop on both sides.");
                if (!dlaa && checkNearPan(id, f, ctx.Get(), color.Get(), scene.Get(), depth.Get(), motion.Get())) return 1;
            }
            if (concurrent) {
                // Run the game's D3D11 swap chain alongside the worker. Pause
                // and resume mid-run, including the original-only Warp session.
                auto before = NfgStats();
                for (int i=0; i<120; ++i) {
                    MSG msg{};
                    while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
                    f.reset = (i%40)==0;
                    if (f.reset) {
                        NfgPause(id);
                        for (int j=0;j<100 && NfgStats().visible;++j) Sleep(2);
                        TEST(!NfgStats().visible);
                    }
                    if (dlaa) TEST(aa.render(ctx.Get(),raw.Get(),scene.Get(),depth.Get(),motion.Get(),rw,rh,w,h,f.reset));
                    ctx->CopyResource(color.Get(),scene.Get());
                    ctx->UpdateSubresource(color.Get(),0,&hud,rgba.data()+hud.left,4*w,0);
                    NfgRender(-id);
                    int token=NfgFrameV2(id,&f);
                    XMStoreFloat4x4(&matrix,XMMatrixRotationY(.004f)*flip);
                    NfgLateCamera(id,token,&matrix._11);
                    NfgRender(token);
                    ctx->CopyResource(back.Get(),color.Get());
                    auto hr=chain->Present(0,DXGI_PRESENT_DO_NOT_WAIT);
                    TEST(SUCCEEDED(hr) || hr==DXGI_ERROR_WAS_STILL_DRAWING);
                    Sleep(16);
                    TEST(!NfgStats().failed);
                }
                auto after=NfgStats();
                TEST(after.realPresents-before.realPresents>60 && NfgWarpStats().originals>stats.originals);
                TEST((after.extraPresents==before.extraPresents)==(mode==WarpOnly));
                printf("PASS: concurrent host and D3D%d output, Warp mode %d, %d originals + %d extra.\n",
                       NfgD3D11Output()?11:12,mode,after.realPresents-before.realPresents,after.extraPresents-before.extraPresents);
            } else if (panDlaa) {
                auto render=[&](bool reset) {
                    return aa.render(ctx.Get(),raw.Get(),scene.Get(),depth.Get(),motion.Get(),rw,rh,w,h,reset);
                };
                if (pacing(id,f,ctx.Get(),color.Get(),scene.Get(),80,false,nullptr,nullptr,true,true,render)) return 1;
            } else if (stress) {
                Frame paced = f;
                if (mode==2) paced.targetFps=0;
                // 75 -> 180 exercises changes between two and three outputs.
                if (pacing(id,paced,ctx.Get(),color.Get(),scene.Get(),75,false,nullptr,nullptr,true)) return 1;
                if (mode==DynamicDLSS && pacing(id,f,ctx.Get(),color.Get(),scene.Get(),60,false,nullptr,nullptr,true))
                    return 1;
                if (mode==DynamicDLSS && pacing(id,f,ctx.Get(),color.Get(),scene.Get(),66,false,nullptr,nullptr,true))
                    return 1;
                // Match the raid's sustained camera pan around 80 base FPS.
                if (mode==DynamicDLSS && pacing(id,f,ctx.Get(),color.Get(),scene.Get(),80,false,nullptr,nullptr,true,true))
                    return 1;
            }
            NfgPause(id);
            for (int j=0;j<100 && NfgStats().visible;++j) Sleep(2);
            TEST(!NfgStats().visible);
            NfgStop();
            TEST(!NfgD3D11Output());
            TEST(!NfgWarpStats().originals);
            printf("PASS: Frame Warp mode %d, %d originals and %d intermediates warped.\n",mode,stats.originals,stats.extras);
        }
        FreeLibrary(latewarp);
        return 0;
    }
    const int firstMode = dynamic ? DynamicDLSS : intel ? FirstXeSS : nvidia ? 2 : 1;
    const int lastMode = dynamic ? DynamicDLSS : limit;
    for (int mode=firstMode; mode<=lastMode; ++mode) {
    if (stress && mode!=firstMode && mode!=lastMode) continue;
    const int multiplier = dynamic ? limit : intel ? mode-FirstXeSS+2 : mode==1 ? 2 : mode;
    printf("Testing %s %dx\n",dynamic ? "DLSS Dynamic up to" : intel ? "XeSS" : nvidia ? "DLSS" : "FSR",multiplier);
    TEST(!NfgStartV4(runtime,mode,window,color.Get(),motion.Get(),depth.Get(),nullptr,latency));
    Frame frame{};
    frame.up[1]=frame.right[0]=frame.forward[2]=1;
    frame.nearZ=.1f; frame.farZ=500; frame.verticalFov=1.05f; frame.dtMs=16.f;
    frame.scaleX=-float(rw); frame.scaleY=-float(rh);
    using namespace DirectX;
    const auto flip = XMMatrixScaling(1,1,-1);
    auto store = [](float* dst, FXMMATRIX value) {
        XMFLOAT4X4 mat;
        XMStoreFloat4x4(&mat,value);
        memcpy(dst,&mat,sizeof(mat));
    };
    store(frame.projection, flip * XMMatrixPerspectiveFovLH(frame.verticalFov,float(w)/h,frame.farZ,frame.nearZ));
    store(frame.view,flip);
    std::vector<unsigned> rgba(w*h), vectors(rw*rh);
    std::vector<float> z(rw*rh);
    int stale = 0;
    for (int pass=0; pass<2; ++pass) {
        int id = NfgStartV4(runtime,mode,window,color.Get(),depth.Get(),motion.Get(),pass?nullptr:scene.Get(),latency);
        TEST(id>0);
        TEST(bool(NfgD3D11Output())==expect11);
        if (intel) TEST(childState(window,false));
        TEST(!NfgFrameV2(id+1,&frame));
        TEST(!NfgFrameV3(id+1,&frame,5.f));
        NfgRender(stale);
        NfgRender(NfgFrameV2(id,&frame));
        TEST(NfgStats().captures == 0);
        frame.copied = 0;
        if (pass == 0) {
            puts("Testing bound swap-chain back buffer with separate HUD.");
            ctx->OMSetRenderTargets(1, view.GetAddressOf(), nullptr);
            const float black[4]{};
            ctx->ClearRenderTargetView(view.Get(),black);
        } else {
            puts("Testing missing target, then explicit final texture without separate HUD.");
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            NfgRender(-id); NfgRender(NfgFrameV2(id,&frame));
            TEST(NfgStats().requireCopy && !NfgStats().captures);
            frame.copied = 1;
            std::fill(rgba.begin(),rgba.end(),0xff000000);
            ctx->UpdateSubresource(color.Get(),0,nullptr,rgba.data(),w*4,0);
        }
        NfgRender(-id); NfgRender(NfgFrameV2(id,&frame));
        for (int j=0; j<500 && NfgStats().dropped < 2+pass && !NfgStats().failed; ++j) Sleep(2);
        TEST(!NfgStats().failed && NfgStats().dropped == 2+pass && !NfgStats().visible && !NfgStats().generated);
        puts("PASS: blank capture left the game visible.");
        int expectedExtras = 0;
        for (int i=0; i<12; ++i) {
            int expected = multiplier;
            if (dynamic) {
                if (i < 6) {
                    // Change targets in one run, then change source FPS at a fixed target.
                    expected = std::min(limit, pass ? std::min(6,7-i) : std::max(2,i+1));
                    frame.targetFps = pass ? 180 : 50*expected;
                    frame.dtMs = pass ? 1000.f*expected/180 : 20.f;
                } else if (!pass) {
                    frame.dtMs = 20.f;
                    frame.targetFps = 120;
                    expected = i==8 || i==10 ? 3 : 2;
                } else {
                    // Bypass, re-prime without an extra, then alternate 2x/1x at 60 -> 90.
                    frame.dtMs = 1000.f/60;
                    frame.targetFps = i<8 ? 50 : 90;
                    expected = i==8 || i==9 || i==11 ? 2 : 1;
                }
            }
            if (intel) NfgSimulation(id,1);
            // Exercise fractional subframes with a static camera, then exact
            // 8-pixel subframes with an additional camera translation.
            const int stride = pass && !dynamic ? 8 * multiplier : 16;
            if (pass) {
                frame.position[0] = i * .001f;
                store(frame.view, XMMatrixTranslation(-frame.position[0],0,0) * flip);
            }
            int cx = i<6 ? 368+stride*i : 960-stride*(i-6);
            if (!balanced) {
                for (int y=0; y<int(h); ++y) for (int x=0; x<int(w); ++x)
                    rgba[y*w+x] = std::abs(x-cx)<=64 && std::abs(y-int(h)/2)<=64 ? 0xffe0e0e0 : 0xff181818;
            }
            for (UINT y=0;y<rh;++y) for (UINT x=0;x<rw;++x) {
                bool hit=std::abs((x+.5f)*w/rw-.5f-cx)<64.5f && std::abs((y+.5f)*h/rh-.5f-h/2)<64.5f;
                z[y*rw+x]=hit ? .1f : .003f;
                if (balanced) rgba[y*rw+x] = hit ? 0xffe0e0e0 : 0xff181818;
                vectors[y*rw+x]=hit ? DirectX::PackedVector::XMConvertFloatToHalf((i<6?float(stride):-float(stride))/w) : 0;
            }
            if (intel) NfgSimulation(id,0);
            ctx->UpdateSubresource(input.Get(),0,nullptr,rgba.data(),(balanced?rw:w)*4,0);
            ctx->UpdateSubresource(depth.Get(),0,nullptr,z.data(),rw*4,0);
            ctx->UpdateSubresource(motion.Get(),0,nullptr,vectors.data(),rw*4,0);
            frame.reset = i==0 || i==6;
            if (dlaa || balanced) {
                TEST(aa.render(ctx.Get(),input.Get(),scene.Get(),depth.Get(),motion.Get(),rw,rh,w,h,frame.reset));
                ctx->OMSetRenderTargets(pass?0:1,pass?nullptr:view.GetAddressOf(),nullptr);
            }
            // Use the resolved color as the input to each frame generation backend.
            ctx->CopyResource(pass ? color.Get() : back.Get(),scene.Get());
            if (!pass) {
                const D3D11_BOX hud{24,20,0,120,44,1};
                std::fill_n(rgba.begin(),96*24,0xff00ffff);
                ctx->UpdateSubresource(back.Get(),0,&hud,rgba.data(),96*4,0);
            }
            NfgRender(-id);
            stale=NfgFrameV2(id,&frame);
            NfgRender(stale);
            if (balanced && !pass) TEST(SUCCEEDED(chain->Present(0,0)));
            for(int j=0; j<1500 && NfgStats().realPresents<=i && !NfgStats().failed; ++j) {
                MSG msg{};
                while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
                Sleep(2);
            }
            auto s=NfgStats();
            printf("pass %d frame %d: captured %d, generated %d, real %d, extra %d, visible %d, dropped %d\n",
                pass,i,s.captures,s.generated,s.realPresents,s.extraPresents,s.visible,s.dropped);
            if (!frame.reset && !(dynamic && pass && i==8)) expectedExtras += expected-1;
            TEST(!s.failed && s.realPresents==i+1 && s.extraPresents==expectedExtras && s.requireCopy==pass);
            if (dynamic) {
                auto state = NfgDisplayV2();
                TEST(state.targetFps == frame.targetFps && state.multiplier == expected);
            }
            TEST(s.visible);
            if (intel) TEST(childState(window,true));
            if (rtss && i==11) printf("RTSS present, d3d11on12.dll %s\n",
                GetModuleHandleW(L"d3d11on12.dll") ? "loaded" : "absent");
        }
        // A paused session must detach promptly, reject work from before the
        // pause and resume with a real frame even if no reset was requested.
        auto last=NfgStats();
        NfgRender(-id);
        auto queued=NfgFrameV2(id,&frame);
        auto pauseStart=Clock::now();
        NfgPause(id);
        // A camera callback queued before the pause can arrive afterwards.
        // Reattachment without a fresh camera render must not reuse its inputs.
        NfgRender(-id);
        NfgRender(queued);
        NfgRender(id);
        NfgRender(NfgFrameV2(id,&frame));
        TEST(NfgStats().captures==last.captures && NfgStats().dropped>last.dropped);
        while (NfgStats().visible && Clock::now()-pauseStart < std::chrono::milliseconds(85)) Sleep(1);
        TEST(!NfgStats().visible && NfgStats().captures==last.captures);
        if (intel) TEST(childState(window,false));
        printf("PAUSE: visual detached in %.2f ms\n",std::chrono::duration<double,std::milli>(Clock::now()-pauseStart).count());
        if (longGap && !pass && mode==firstMode) {
            Sleep(10250);
            TEST(!NfgStats().visible && !NfgStats().failed && NfgStats().realPresents==last.realPresents);
        }
        frame.reset=0;
        frame.targetFps=0;
        // Present unbinds a flip-model back buffer. Repopulate it as Unity does on resume.
        if (balanced && !pass) {
            ctx->OMSetRenderTargets(1,view.GetAddressOf(),nullptr);
            ctx->CopyResource(back.Get(),scene.Get());
        }
        NfgRender(-id); NfgRender(NfgFrameV2(id,&frame));
        for(int j=0; j<500 && NfgStats().realPresents==last.realPresents && !NfgStats().failed; ++j) Sleep(2);
        TEST(NfgStats().visible && NfgStats().realPresents==last.realPresents+1 &&
             NfgStats().extraPresents==last.extraPresents);
        if (longGap && !pass && mode==firstMode) puts("PASS: same session resumed after a 10.25 second gap.");
        if (dynamic) {
            auto state = NfgDisplayV2();
            TEST(state.targetFps == (state.hz ? state.hz : 60));
            printf("DYNAMIC: auto target %d FPS, %dx on resume\n", state.targetFps, state.multiplier);
        }
        if (intel) TEST(childState(window,true));
        if (concurrent && !pass) {
            // Exercise Present on the host's D3D11 chain while the worker
            // presents the copied frames on its own chain.
            if (visible) TEST(SetWindowPos(window,HWND_TOP,16,16,256,144,SWP_NOACTIVATE|SWP_SHOWWINDOW));
            if (pacing(id,frame,ctx.Get(),back.Get(),scene.Get(),75,false,chain.Get(),view.Get()) ||
                pacing(id,frame,ctx.Get(),back.Get(),scene.Get(),90,true,chain.Get(),view.Get())) return 1;
            if (visible) ShowWindow(window,SW_HIDE);
        } else if (stress && !pass && dynamic) {
            frame.targetFps = 180;
            for (int rate : {60, 75, 120, 180})
                if (pacing(id,frame,ctx.Get(),back.Get(),scene.Get(),rate,false)) return 1;
        } else if (stress && !pass) {
            // Include a load that fits the 180 Hz test display at high multipliers.
            if ((multiplier>2 && pacing(id,frame,ctx.Get(),back.Get(),scene.Get(),180/multiplier,false)) ||
                pacing(id,frame,ctx.Get(),back.Get(),scene.Get(),90,false) ||
                pacing(id,frame,ctx.Get(),back.Get(),scene.Get(),120,false) ||
                pacing(id,frame,ctx.Get(),back.Get(),scene.Get(),90,true)) return 1;
        }
        Sleep(240);
        TEST(!NfgStats().visible);
        if (intel) TEST(childState(window,false));
        NfgStop();
        if (intel) TEST(!GetWindow(window,GW_CHILD));
        NfgRender(stale);
        TEST(!NfgStats().captures);
    }
    }
    DestroyWindow(window);
    FreeLibrary(runtime);
    if (latency) FreeLibrary(latency);
    puts("PASS: D3D11 back buffer, copied texture, reset, HUD modes, stale tokens, missing camera, timeout, restart and presentation.");
}

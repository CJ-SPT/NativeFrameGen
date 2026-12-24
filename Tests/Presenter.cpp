// Exercise the same entry points as the Unity plugin, on a private hidden HWND.
#include "../Native/Bridge.h"
#include "../Native/Dynamic.h"
#include <wrl/client.h>
#include <dxgi1_6.h>
#include <psapi.h>
#include <DirectXPackedVector.h>
#include <vector>
#include <cstdio>
#include <cmath>
#include <DirectXMath.h>
#include <chrono>
#include <cstring>
using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;
#include "Dlaa.h"

static int fail(const char* condition, int line) {
    char message[512]{};
    NfgError(message, sizeof(message));
    fprintf(stderr, "line %d: %s failed. %s\n", line, condition, message);
    NfgStop();
    return 1;
}
#define TEST(c) do { if (!(c)) return fail(#c, __LINE__); } while(0)

// Keep the D3D11 host alive while closing and reopening the same camera.
// Allocation and driver cache sizes vary by GPU, so report the trend.
static int memorySample(IDXGIAdapter* adapter, int cycle) {
    PROCESS_MEMORY_COUNTERS_EX memory{sizeof(memory)};
    DWORD handles{};
    TEST(GetProcessHandleCount(GetCurrentProcess(), &handles));
    TEST(K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory)));
    ComPtr<IDXGIAdapter3> info;
    TEST(SUCCEEDED(adapter->QueryInterface(IID_PPV_ARGS(&info))));
    DXGI_QUERY_VIDEO_MEMORY_INFO video{};
    TEST(SUCCEEDED(info->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &video)));
    printf("MEMORY: %s %d, %.2f MiB private, %.2f MiB local GPU, %lu handles\n",
        cycle ? "restart" : "full stop", cycle, memory.PrivateUsage/1048576., video.CurrentUsage/1048576., handles);
    return 0;
}

static int checkDynamic() {
    for (int max = 3; max <= MaxMultiplier; ++max) {
        DynamicFrames scheduler;
        for (int rate : {30, 36, 45, 60, 75, 90, 120, 180, 240}) {
            scheduler.next(1000.f/rate, 180, max, true);
            int total = 0;
            for (int i = 0; i < rate; ++i) {
                auto plan = scheduler.next(1000.f/rate, 180, max, false);
                TEST(!plan.reset && plan.multiplier >= 1 && plan.multiplier <= max);
                TEST(plan.evaluate == (rate < 180));
                TEST(std::abs(plan.spacingMs * plan.multiplier - 1000.f/rate) < .001f);
                total += plan.multiplier;
            }
            TEST(total == std::clamp(180, rate, rate*max));
        }
        // A fractional target must not advance or delay the next original.
        scheduler.next(13, 180, max, true);
        double source = 0, scheduled = 0;
        int outputs = 0;
        for (float ms : {13.f, 14.f, 12.f, 15.f, 13.f, 13.f, 14.f, 11.f, 12.f, 14.f}) {
            auto plan = scheduler.next(ms, 180, max, false);
            source += ms;
            scheduled += plan.spacingMs * plan.multiplier;
            outputs += plan.multiplier;
            TEST(std::abs(source - scheduled) < .001);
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
    puts("PASS: Dynamic integer and fractional targets, original frame timing, jitter, GPU limits, hitch, bypass and re-entry.");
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
                  ID3D11RenderTargetView* view = nullptr) {
    constexpr int count=180;
    const auto before=NfgStats();
    const auto prev=NfgDisplayV2();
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
        NfgSimulation(id,0);
        // Move a bright square across the display using GPU copies only.
        D3D11_BOX box{800,460,0,960,620,1};
        ctx->CopyResource(back,scene);
        ctx->CopySubresourceRegion(back,0,32+i*8,320,0,scene,0,&box);
        frame.reset=i%45==0;
        NfgRender(-id);
        NfgRender(NfgFrameV2(id,&frame));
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
    const bool restart = argc>1 && std::wcscmp(argv[1],L"--restart")==0;
    if (dynamic && checkDynamic()) return 1;
    const bool rtss=argc>2 && std::wcscmp(argv[argc-2],L"--rtss")==0;
    const bool visible=rtss || (argc>1 && std::wcscmp(argv[1],L"--display")==0);
    const bool concurrent=visible || (argc>1 && std::wcscmp(argv[1],L"--concurrent")==0);
    const bool stress=concurrent || (argc>1 && std::wcscmp(argv[1],L"--pace")==0);
    const bool nvidia=argc>1 && std::wcscmp(argv[argc-1],L"--nvidia")==0;
    const bool intel=argc>1 && std::wcscmp(argv[argc-1],L"--intel")==0;
    const bool dlaa=argc>2 && std::wcscmp(argv[1],L"--dlaa")==0;
    const bool balanced=argc>2 && std::wcscmp(argv[1],L"--balanced")==0;
    const UINT w=stress||balanced?1920:2560, h=stress||balanced?1080:1440;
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
    DlaaTest aa;
    if (dlaa || balanced) {
        if (gpu.VendorId != 0x10de) { puts("SKIP: DLSS importer needs NVIDIA graphics."); return 0; }
        int result = aa.start(dev.Get(),argv[2],w,h,balanced);
        if (result > 0) { puts("SKIP: DLSS importer requires compatible driver and GPU."); return 0; }
        TEST(!result);
    }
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
        if (!limit) { puts("SKIP: NVIDIA frame generation unavailable."); return 0; }
        printf("GPU: %ls. NGX maximum %dx\n", gpu.Description,limit);
    }
    TEST(!NfgStartV4(runtime,0,window,color.Get(),depth.Get(),motion.Get(),nullptr));
    TEST(!NfgStartV4(runtime,DynamicDLSS+1,window,color.Get(),depth.Get(),motion.Get(),nullptr));
    if (dynamic && limit < 3) {
        TEST(!NfgStartV4(runtime,DynamicDLSS,window,color.Get(),depth.Get(),motion.Get(),nullptr));
        puts("SKIP: Dynamic requires NVIDIA multi frame generation.");
        return 0;
    }
    const int firstMode = dynamic ? DynamicDLSS : intel ? FirstXeSS : nvidia ? 2 : 1;
    const int lastMode = restart ? firstMode : dynamic ? DynamicDLSS : limit;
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
    for (int cycle=0; cycle<(restart ? 12 : 2); ++cycle) {
        const int pass = restart ? 0 : cycle;
        int id = NfgStartV4(runtime,mode,window,color.Get(),depth.Get(),motion.Get(),pass?nullptr:scene.Get(),latency);
        TEST(id>0);
        if (intel) TEST(childState(window,false));
        TEST(!NfgFrameV2(id+1,&frame));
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
        NfgRender(queued);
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
            // presents the copied frames independently. Auto refresh was
            // tested on resume. A hidden test host may be on a 60 Hz screen.
            if (dynamic) frame.targetFps = 180;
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
        NfgEndCapture();
        if (intel) TEST(!GetWindow(window,GW_CHILD));
        NfgRender(stale);
        TEST(!NfgStats().captures);
        if (restart) {
            ctx->Flush();
            Sleep(100);
            if (memorySample(adapter.Get(),cycle+1)) return 1;
        }
    }
    }
    NfgStop();
    if (restart && memorySample(adapter.Get(),0)) return 1;
    DestroyWindow(window);
    FreeLibrary(runtime);
    if (latency) FreeLibrary(latency);
    puts("PASS: D3D11 back buffer, copied texture, reset, HUD modes, stale tokens, missing camera, timeout, restart and presentation.");
}

// Exercise the same entry points as the Unity plugin, on a private hidden HWND.
#include "../Native/Bridge.h"
#include <wrl/client.h>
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

// The source keeps rendering independently of the presenter, as Unity does.
// Alternate paired submissions to exercise bursts from the render thread.
static int pacing(int id, Frame frame, ID3D11DeviceContext* ctx, ID3D11Texture2D* back,
                  ID3D11Texture2D* scene, int fps, bool paired, IDXGISwapChain* display = nullptr,
                  ID3D11RenderTargetView* view = nullptr) {
    constexpr int count=180;
    const auto before=NfgStats();
    const auto prev=NfgDisplay();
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
        if (display) {
            MSG msg{};
            while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
            ctx->OMSetRenderTargets(1,&view,nullptr);
        }
        // Move a bright square across the display using GPU copies only.
        D3D11_BOX box{800,460,0,960,620,1};
        ctx->CopyResource(back,scene);
        ctx->CopySubresourceRegion(back,0,32+i*8,320,0,scene,0,&box);
        frame.reset=i%45==0;
        NfgRender(-id);
        NfgRender(NfgFrame(id,&frame));
        if (display) {
            auto result=display->Present(0,DXGI_PRESENT_DO_NOT_WAIT);
            TEST(SUCCEEDED(result) || result==DXGI_ERROR_WAS_STILL_DRAWING);
        }
    }
    CloseHandle(timer);
    double elapsed=std::chrono::duration<double>(Clock::now()-start).count();
    Sleep(85);
    auto after=NfgStats();
    auto samples=NfgDisplay();
    int real=after.realPresents-before.realPresents, extra=after.extraPresents-before.extraPresents;
    printf("PACING: %.1f fps%s, %d inputs, %d originals + %d generated, %d dropped, %.2fx submitted\n",
        (count-1)/elapsed,paired ? " paired" : "",count,real,extra,after.dropped-before.dropped,1.*(real+extra)/count);
    printf("DXGI: %d Hz, %d distinct samples including %d generated\n",
        samples.hz,samples.observed-prev.observed,samples.midpoints-prev.midpoints);
    TEST(!after.failed && real && extra);
    if (paired && !display) TEST(real+extra > count*3/2);
    return 0;
}

int wmain(int argc, wchar_t** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    const bool stress=argc>1 && (std::wcscmp(argv[1],L"--display")==0 || std::wcscmp(argv[1],L"--pace")==0);
    const bool nvidia=argc>1 && std::wcscmp(argv[argc-1],L"--nvidia")==0;
    const bool visible=stress && std::wcscmp(argv[1],L"--display")==0;
    const bool dlaa=argc>2 && std::wcscmp(argv[1],L"--dlaa")==0;
    const UINT w=stress?1920:2560, h=stress?1080:1440;
    const UINT rw=dlaa?w:stress?1129:1505, rh=dlaa?h:stress?635:847;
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
    auto file = nvidia ? L"ngx\\nvngx_dlssg.dll" : L"amd_fidelityfx_framegeneration_dx12.dll";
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
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC gpu{};
    TEST(SUCCEEDED(dev.As(&dxgi)) && SUCCEEDED(dxgi->GetAdapter(&adapter)) && SUCCEEDED(adapter->GetDesc(&gpu)));
    DlaaTest aa;
    if (dlaa) {
        if (gpu.VendorId != 0x10de) { puts("SKIP: DLAA needs NVIDIA graphics."); return 0; }
        int result = aa.start(dev.Get(),argv[2],w,h);
        if (result > 0) { puts("SKIP: DLAA requires compatible driver and GPU."); return 0; }
        TEST(!result);
    }
    int limit = 1;
    if (nvidia) {
        limit = NfgNvidiaMax(runtime, gpu.DeviceId);
        TEST(limit >= 0);
        if (!limit) { puts("SKIP: NVIDIA frame generation unavailable."); return 0; }
        printf("GPU: %ls. NGX maximum %dx\n", gpu.Description,limit);
    }
    TEST(!NfgStartV3(runtime,0,window,color.Get(),depth.Get(),motion.Get(),nullptr));
    TEST(!NfgStartV3(runtime,MaxMultiplier+1,window,color.Get(),depth.Get(),motion.Get(),nullptr));
    for (int mode=nvidia ? 2 : 1; mode<=limit; ++mode) {
    if (stress && mode>2 && mode!=limit) continue;
    const int multiplier = mode==1 ? 2 : mode;
    printf("Testing %s %dx\n",nvidia ? "DLSS" : "FSR",multiplier);
    TEST(!NfgStartV3(runtime,mode,window,color.Get(),motion.Get(),depth.Get(),nullptr));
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
        int id = NfgStartV3(runtime,mode,window,color.Get(),depth.Get(),motion.Get(),pass?nullptr:scene.Get());
        TEST(id>0);
        TEST(!NfgFrame(id+1,&frame));
        NfgRender(stale);
        NfgRender(NfgFrame(id,&frame));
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
            NfgRender(-id); NfgRender(NfgFrame(id,&frame));
            TEST(NfgStats().requireCopy && !NfgStats().captures);
            frame.copied = 1;
            std::fill(rgba.begin(),rgba.end(),0xff000000);
            ctx->UpdateSubresource(color.Get(),0,nullptr,rgba.data(),w*4,0);
        }
        NfgRender(-id); NfgRender(NfgFrame(id,&frame));
        for (int j=0; j<500 && NfgStats().dropped < 2+pass && !NfgStats().failed; ++j) Sleep(2);
        TEST(!NfgStats().failed && NfgStats().dropped == 2+pass && !NfgStats().visible && !NfgStats().generated);
        puts("PASS: blank capture left the game visible.");
        for (int i=0; i<12; ++i) {
            // Exercise fractional subframes with a static camera, then exact
            // 8-pixel subframes with an additional camera translation.
            const int stride = pass ? 8 * multiplier : 16;
            if (pass) {
                frame.position[0] = i * .001f;
                store(frame.view, XMMatrixTranslation(-frame.position[0],0,0) * flip);
            }
            int cx = i<6 ? 368+stride*i : 960-stride*(i-6);
            for (int y=0; y<int(h); ++y) for (int x=0; x<int(w); ++x)
                rgba[y*w+x] = std::abs(x-cx)<=64 && std::abs(y-int(h)/2)<=64 ? 0xffe0e0e0 : 0xff181818;
            for (UINT y=0;y<rh;++y) for (UINT x=0;x<rw;++x) {
                bool hit=std::abs((x+.5f)*w/rw-.5f-cx)<64.5f && std::abs((y+.5f)*h/rh-.5f-h/2)<64.5f;
                z[y*rw+x]=hit ? .1f : .003f;
                vectors[y*rw+x]=hit ? DirectX::PackedVector::XMConvertFloatToHalf((i<6?float(stride):-float(stride))/w) : 0;
            }
            ctx->UpdateSubresource(scene.Get(),0,nullptr,rgba.data(),w*4,0);
            ctx->UpdateSubresource(depth.Get(),0,nullptr,z.data(),rw*4,0);
            ctx->UpdateSubresource(motion.Get(),0,nullptr,vectors.data(),rw*4,0);
            frame.reset = i==0 || i==6;
            if (dlaa) {
                TEST(aa.render(ctx.Get(),scene.Get(),depth.Get(),motion.Get(),w,h,frame.reset));
                ctx->OMSetRenderTargets(pass?0:1,pass?nullptr:view.GetAddressOf(),nullptr);
            }
            // Use the resolved color as the input to both frame generation backends.
            ctx->CopyResource(pass ? color.Get() : back.Get(),scene.Get());
            if (!pass) {
                const D3D11_BOX hud{24,20,0,120,44,1};
                std::fill_n(rgba.begin(),96*24,0xff00ffff);
                ctx->UpdateSubresource(back.Get(),0,&hud,rgba.data(),96*4,0);
            }
            NfgRender(-id);
            stale=NfgFrame(id,&frame);
            NfgRender(stale);
            for(int j=0; j<1000 && NfgStats().realPresents<=i && !NfgStats().failed; ++j) Sleep(2);
            auto s=NfgStats();
            printf("pass %d frame %d: captured %d, generated %d, real %d, extra %d, visible %d, dropped %d\n",
                pass,i,s.captures,s.generated,s.realPresents,s.extraPresents,s.visible,s.dropped);
            TEST(!s.failed && s.realPresents==i+1 && s.extraPresents==(i-(i>=6))*(multiplier-1) && s.requireCopy==pass);
            TEST(s.visible);
        }
        // A paused session must detach promptly, reject work from before the
        // pause and resume with a real frame even if no reset was requested.
        auto last=NfgStats();
        NfgRender(-id);
        auto queued=NfgFrame(id,&frame);
        auto pauseStart=Clock::now();
        NfgPause(id);
        NfgRender(queued);
        while (NfgStats().visible && Clock::now()-pauseStart < std::chrono::milliseconds(85)) Sleep(1);
        TEST(!NfgStats().visible && NfgStats().captures==last.captures);
        printf("PAUSE: visual detached in %.2f ms\n",std::chrono::duration<double,std::milli>(Clock::now()-pauseStart).count());
        frame.reset=0;
        NfgRender(-id); NfgRender(NfgFrame(id,&frame));
        for(int j=0; j<500 && NfgStats().realPresents==last.realPresents && !NfgStats().failed; ++j) Sleep(2);
        TEST(NfgStats().visible && NfgStats().realPresents==last.realPresents+1 &&
             NfgStats().extraPresents==last.extraPresents);
        if (visible && !pass) {
            // Optional compositor check, never activated during a regular build.
            TEST(SetWindowPos(window,HWND_TOP,16,16,256,144,SWP_NOACTIVATE|SWP_SHOWWINDOW));
            if (pacing(id,frame,ctx.Get(),back.Get(),scene.Get(),75,false,chain.Get(),view.Get()) ||
                pacing(id,frame,ctx.Get(),back.Get(),scene.Get(),90,true,chain.Get(),view.Get())) return 1;
            ShowWindow(window,SW_HIDE);
        } else if (stress && !pass) {
            // Include a load that fits the 180 Hz test display at high multipliers.
            if ((multiplier>2 && pacing(id,frame,ctx.Get(),back.Get(),scene.Get(),180/multiplier,false)) ||
                pacing(id,frame,ctx.Get(),back.Get(),scene.Get(),90,false) ||
                pacing(id,frame,ctx.Get(),back.Get(),scene.Get(),120,false) ||
                pacing(id,frame,ctx.Get(),back.Get(),scene.Get(),90,true)) return 1;
        }
        Sleep(240);
        TEST(!NfgStats().visible);
        NfgStop();
        NfgRender(stale);
        TEST(!NfgStats().captures);
    }
    }
    DestroyWindow(window);
    FreeLibrary(runtime);
    puts("PASS: D3D11 back buffer, copied texture, reset, HUD modes, stale tokens, missing camera, timeout, restart and presentation.");
}

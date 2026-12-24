#pragma once
#include <string>
#include "ngx/nvsdk_ngx_defs.h"

// Offscreen Unity plugin host for Tarkov build 48982. The importer only needs
// GetDevice from Unity's IUnityGraphicsD3D11 (Unity NativeRenderingPlugin).
class DlaaTest {
    struct Guid { UINT64 high, low; };
    inline static ID3D11Device* device;
    static void* lookup(Guid guid) {
        static struct { ID3D11Device* (*getDevice)(); } d3d11{ [] { return device; } };
        return guid.high == 0xAAB37EF87A87D748ULL && guid.low == 0xBF76967F07EFB177ULL ? &d3d11 : nullptr;
    }
    struct { decltype(&lookup) getInterface; } interfaces{lookup};

    // RenderStackStructure.DLSS.DlssEvaluateData on Windows x64.
    struct Inputs {
        ID3D11Texture2D *color, *output, *depth, *motion;
        int handle, width, height;
        float scaleX, scaleY, jitterX, jitterY;
    };
    int quality = NVSDK_NGX_PerfQuality_Value_DLAA;
    static_assert(sizeof(Inputs) == 64 && NVSDK_NGX_PerfQuality_Value_DLAA == 5);
    using Evaluate = void (*)(int, Inputs*);
    using Release = void (*)(int);
    HMODULE plugin{};
    void (*UnityPluginLoad)(void*){};
    void (*UnityPluginUnload)(){};
    int (*Initialize)(){};
    void (*SetPreset)(UINT){};
    bool (*GetRenderSize)(int,int,int,int*,int*){};
    int (*CreateHandle)(int,int,int,int,int){};
    Inputs* (*GetEvaluateData)(int){};
    Evaluate (*GetEvaluateFunc)(){};
    Release (*GetReleaseFunc)(){};
    bool (*HasFeatureFailed)(int){};
    int handle = -1;
    bool loaded = false;
    ComPtr<ID3D11Texture2D> output;

public:
    // 0 ready, positive unsupported, negative failure
    int start(ID3D11Device* dev, const std::wstring& dir, int w, int h, bool balanced) {
        device = dev;
        if (!SetDllDirectoryW(dir.c_str())) return -1;
        plugin = LoadLibraryW((dir + L"\\DLSSImporter.dll").c_str());
        if (!plugin) return -1;
#define ENTRY(name) name = reinterpret_cast<decltype(name)>(GetProcAddress(plugin, #name)); if (!name) return -1
        ENTRY(UnityPluginLoad);
        ENTRY(UnityPluginUnload);
        ENTRY(Initialize);
        ENTRY(SetPreset);
        ENTRY(GetRenderSize);
        ENTRY(CreateHandle);
        ENTRY(GetEvaluateData);
        ENTRY(GetEvaluateFunc);
        ENTRY(GetReleaseFunc);
        ENTRY(HasFeatureFailed);
#undef ENTRY
        UnityPluginLoad(&interfaces);
        loaded = true;
        int init = Initialize();
        if (init == 3 || init == 4) return init;
        if (init) { printf("DLSSImporter initialization error %d\n", init); return -1; }
        SetPreset(11); // EFT EDLSSPreset.K, matching the in-game test configuration.
        if (balanced) quality = NVSDK_NGX_PerfQuality_Value_Balanced;

        int rw = 0, rh = 0;
        if (!GetRenderSize(w,h,NVSDK_NGX_PerfQuality_Value_MaxQuality,&rw,&rh)) return -1;
        printf("DLSS Quality %dx%d -> %dx%d\n",rw,rh,w,h);
        if (!GetRenderSize(w,h,quality,&rw,&rh)) return -1;
        printf("%s %dx%d -> %dx%d using EFT preset K.\n",balanced ? "DLSS Balanced" : "DLAA",rw,rh,w,h);
        if (!balanced && (rw != w || rh != h)) return -1;
        if (balanced && (rw != 1114 || rh != 626))
            puts("Using the reported 1114x626 input instead of the driver's recommendation.");
        D3D11_TEXTURE2D_DESC d{UINT(w),UINT(h),1,1,DXGI_FORMAT_R8G8B8A8_UNORM,{1,0},D3D11_USAGE_DEFAULT,
            D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS};
        return SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&output)) ? 0 : -1;
    }

    bool render(ID3D11DeviceContext* ctx, ID3D11Texture2D* input, ID3D11Texture2D* scene, ID3D11Texture2D* depth,
                ID3D11Texture2D* motion, int rw, int rh, int w, int h, bool cut) {
        if (cut || handle < 0) {
            if (handle >= 0) GetReleaseFunc()(handle);
            handle = CreateHandle(rw,rh,w,h,quality);
            if (handle < 0) return false;
        }
        auto data = GetEvaluateData(handle);
        if (!data) return false;
        *data = {input,output.Get(),depth,motion,handle,rw,rh,-float(rw),-float(rh),0,0};
        GetEvaluateFunc()(0,data);
        if (HasFeatureFailed(handle)) return false;
        ctx->CopyResource(scene,output.Get());
        return true;
    }

    ~DlaaTest() {
        if (handle >= 0) GetReleaseFunc()(handle);
        if (loaded) UnityPluginUnload();
        if (plugin) FreeLibrary(plugin);
    }
};

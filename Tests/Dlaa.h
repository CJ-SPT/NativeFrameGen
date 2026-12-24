#pragma once
#include <string>
#include "ngx/nvsdk_ngx_defs.h"

// Offscreen Unity plugin host for Tarkov build 40743. The importer queries
// IUnityGraphics.GetRenderer and IUnityGraphicsD3D11.GetDevice on load.
class DlaaTest {
    struct Guid { UINT64 high, low; };
    inline static ID3D11Device* device;
    static void* lookup(Guid guid) {
        static struct { int (*getRenderer)(); } graphics{ [] { return 2; } }; // kUnityGfxRendererD3D11
        static struct { ID3D11Device* (*getDevice)(); } d3d11{ [] { return device; } };
        if (guid.high == 0x7CBA0A9CA4DDB544ULL && guid.low == 0x8C5AD4926EB17B11ULL) return &graphics;
        return guid.high == 0xAAB37EF87A87D748ULL && guid.low == 0xBF76967F07EFB177ULL ? &d3d11 : nullptr;
    }
    struct { decltype(&lookup) getInterface; } interfaces{lookup};

    // Match Unity.Postprocessing.Runtime's DLSSWrapper. The render event ID
    // selects a handle whose inputs were supplied by the main thread.
    int quality = NVSDK_NGX_PerfQuality_Value_DLAA;
    static_assert(NVSDK_NGX_PerfQuality_Value_DLAA == 5);
    using Evaluate = void (*)(int);
    HMODULE plugin{};
    void (*UnityPluginLoad)(void*){};
    void (*UnityPluginUnload)(){};
    int (*InitDLSSExt)(){};
    bool (*SetCurrentNvGfxPresetExt)(UINT){};
    bool (*ObtainOptimalResolution)(int,int,int,int*,int*,int*,int*,int*,int*,float*){};
    void (*SetCreateDLSSFeatureParameters)(int,int,int,int,int){};
    int (*PrepareHandle)(){};
    void (*SetDLSSEvaluateParametersExtInt)(ID3D11Texture2D*, ID3D11Texture2D*, ID3D11Texture2D*,
        ID3D11Texture2D*, int,int,int,float,float,float,float,float,int){};
    Evaluate (*GetDLSSEvaluateFuncExtInt)(){};
    int (*GetCreateDLSSFeatureLastResult)(){};
    int (*GetDLSSEvaluateLastResult)(){};
    void (*ReleaseHandleInt)(int,int*){};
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
        ENTRY(InitDLSSExt);
        ENTRY(SetCurrentNvGfxPresetExt);
        ENTRY(ObtainOptimalResolution);
        ENTRY(SetCreateDLSSFeatureParameters);
        ENTRY(PrepareHandle);
        ENTRY(SetDLSSEvaluateParametersExtInt);
        ENTRY(GetDLSSEvaluateFuncExtInt);
        ENTRY(GetCreateDLSSFeatureLastResult);
        ENTRY(GetDLSSEvaluateLastResult);
        ENTRY(ReleaseHandleInt);
#undef ENTRY
        UnityPluginLoad(&interfaces);
        loaded = true;
        int init = InitDLSSExt();
        if (init == 3 || init == 4) return init;
        if (init) { printf("DLSSImporter initialization error %d\n", init); return -1; }
        if (!SetCurrentNvGfxPresetExt(11)) return -1; // EFT EDLSSPreset.K
        if (balanced) quality = NVSDK_NGX_PerfQuality_Value_Balanced;

        int rw = 0, rh = 0;
        auto query = [&](int value) {
            int maxH, minH, maxW, minW;
            float sharpness;
            return ObtainOptimalResolution(w,h,value,&rw,&rh,&maxH,&minH,&maxW,&minW,&sharpness);
        };
        if (!query(NVSDK_NGX_PerfQuality_Value_MaxQuality)) return -1;
        printf("DLSS Quality %dx%d -> %dx%d\n",rw,rh,w,h);
        if (!query(quality)) return -1;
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
        if (handle < 0) {
            SetCreateDLSSFeatureParameters(rw,rh,w,h,quality);
            handle = PrepareHandle();
            if (handle < 0) return false;
        }
        SetDLSSEvaluateParametersExtInt(input,output.Get(),depth,motion,cut,rw,rh,.4f,-float(rw),float(rh),0,0,handle);
        auto evaluate = GetDLSSEvaluateFuncExtInt();
        if (!evaluate) return false;
        evaluate(handle);
        int create = GetCreateDLSSFeatureLastResult(), result = GetDLSSEvaluateLastResult();
        if (create != NVSDK_NGX_Result_Success || result != NVSDK_NGX_Result_Success) {
            printf("DLSSImporter create 0x%x, evaluate 0x%x\n",create,result);
            return false;
        }
        ctx->CopyResource(scene,output.Get());
        return true;
    }

    ~DlaaTest() {
        if (handle >= 0) ReleaseHandleInt(handle,nullptr);
        if (loaded) UnityPluginUnload();
        if (plugin) FreeLibrary(plugin);
    }
};

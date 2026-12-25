#include "Probe.h"
#include <d3d12.h>
#include <dxgi1_6.h>
#include <d3dkmthk.h>
#include <wrl/client.h>
#include <algorithm>
#include <stdexcept>
#include <string_view>
#include "api/include/dx12/ffx_api_dx12.h"
#include "framegeneration/include/ffx_framegeneration.h"
#ifndef NFG_CLIENT
#define NFG_CLIENT
#endif
#include "../../Native/Nvidia.h"
#include "../../Native/Intel.h"

#pragma comment(lib, "gdi32.lib")

namespace nfg {
namespace {
using Microsoft::WRL::ComPtr;
constexpr UINT width = 1920, height = 1080;

void check(HRESULT hr, const char* call) {
    if (FAILED(hr)) {
        char msg[128];
        sprintf_s(msg, "%s failed (0x%08lx)", call, static_cast<unsigned long>(hr));
        throw std::runtime_error(msg);
    }
}

ComPtr<IDXGIFactory4> factory() {
    ComPtr<IDXGIFactory4> result;
    check(CreateDXGIFactory1(IID_PPV_ARGS(&result)), "DXGI factory creation");
    return result;
}

// Query Windows for this adapter's effective state, independent of any
// pending global preferences that would only take effect after a reboot.
const wchar_t* scheduling(LUID luid) {
    D3DKMT_OPENADAPTERFROMLUID adapter{};
    adapter.AdapterLuid = luid;
    if (D3DKMTOpenAdapterFromLuid(&adapter) < 0) return L"unknown";
    D3DKMT_WDDM_2_7_CAPS caps{};
    D3DKMT_QUERYADAPTERINFO query{};
    query.hAdapter = adapter.hAdapter;
    query.Type = KMTQAITYPE_WDDM_2_7_CAPS;
    query.pPrivateDriverData = &caps;
    query.PrivateDriverDataSize = sizeof(caps);
    auto status = D3DKMTQueryAdapterInfo(&query);
    D3DKMT_CLOSEADAPTER close{adapter.hAdapter};
    D3DKMTCloseAdapter(&close);
    if (status < 0) return L"unknown";
    if (caps.HwSchEnabled) return L"on";
    return caps.HwSchSupported ? L"off" : L"unavailable";
}

std::wstring shaderModel(ID3D12Device* gpu) {
    // Older Windows runtimes reject unrecognized shader model enums.
    for (int model = D3D_HIGHEST_SHADER_MODEL; model >= D3D_SHADER_MODEL_5_1;
         model = model == D3D_SHADER_MODEL_6_0 ? D3D_SHADER_MODEL_5_1 : model - 1) {
        D3D12_FEATURE_DATA_SHADER_MODEL sm{static_cast<D3D_SHADER_MODEL>(model)};
        auto hr = gpu->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &sm, sizeof(sm));
        if (hr == E_INVALIDARG) continue;
        if (FAILED(hr)) break;
        return std::to_wstring(sm.HighestShaderModel >> 4) + L"." +
               std::to_wstring(sm.HighestShaderModel & 15);
    }
    return L"unknown";
}

struct SharedHandle {
    HANDLE value{};
    ~SharedHandle() { if (value) CloseHandle(value); }
};

// Mirror the bridge's D3D11 -> D3D12 capture path without a window, queue,
// presentation, or GPU work. Each resource is released before the next one.
Result graphics(IDXGIAdapter1* adapter, ID3D12Device* gpu) {
    ComPtr<ID3D11Device> base;
    ComPtr<ID3D11DeviceContext> context;
    constexpr D3D_FEATURE_LEVEL levels[]{D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    auto hr = D3D11CreateDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, levels, _countof(levels),
                                D3D11_SDK_VERSION, &base, nullptr, &context);
    if (hr == DXGI_ERROR_UNSUPPORTED)
        return {Status::Unsupported, L"D3D11 feature level 11_0 or higher is required."};
    check(hr, "D3D11 device creation");
    ComPtr<ID3D11Device5> device;
    ComPtr<ID3D11DeviceContext4> capture;
    if (FAILED(base.As(&device)) || FAILED(context.As(&capture)))
        return {Status::Unsupported, L"The D3D11 shared fence interfaces are unavailable."};
    ComPtr<ID3D12Fence> ready;
    ComPtr<ID3D11Fence> signaller;
    SharedHandle fence;
    check(gpu->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&ready)), "D3D12 shared fence");
    check(gpu->CreateSharedHandle(ready.Get(), nullptr, GENERIC_ALL, nullptr, &fence.value), "Fence export");
    check(device->OpenSharedFence(fence.value, IID_PPV_ARGS(&signaller)), "D3D11 fence import");

    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    heap.CreationNodeMask = heap.VisibleNodeMask = 1;
    D3D12_RESOURCE_DESC texture{};
    texture.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    texture.Width = texture.Height = 128;
    texture.DepthOrArraySize = texture.MipLevels = texture.SampleDesc.Count = 1;
    texture.Flags = D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS | D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    for (auto format : {DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R16G16_FLOAT}) {
        texture.Format = format;
        ComPtr<ID3D12Resource> source;
        ComPtr<ID3D11Texture2D> shared;
        SharedHandle handle;
        check(gpu->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_SHARED, &texture, D3D12_RESOURCE_STATE_COMMON,
                                           nullptr, IID_PPV_ARGS(&source)), "D3D12 shared capture texture");
        check(gpu->CreateSharedHandle(source.Get(), nullptr, GENERIC_ALL, nullptr, &handle.value), "Texture export");
        check(device->OpenSharedResource1(handle.value, IID_PPV_ARGS(&shared)), "D3D11 texture import");
    }
    return {Status::Supported, L"D3D11 sharing, D3D12 FL 12_0, shader model " +
                               shaderModel(gpu) + L", HAGS " + scheduling(gpu->GetAdapterLuid())};
}

Result fsr(ID3D12Device* gpu) {
    auto dll = runtime(L"amd_fidelityfx_framegeneration_dx12.dll");
    auto create = reinterpret_cast<PfnFfxCreateContext>(GetProcAddress(dll, "ffxCreateContext"));
    auto destroy = reinterpret_cast<PfnFfxDestroyContext>(GetProcAddress(dll, "ffxDestroyContext"));
    if (!create || !destroy || !GetProcAddress(dll, "ffxConfigure") || !GetProcAddress(dll, "ffxDispatch"))
        throw std::runtime_error("Missing FidelityFX entry point");
    ffxCreateBackendDX12Desc backend{};
    backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
    backend.device = gpu;
    ffxCreateContextDescFrameGeneration desc{};
    desc.header = {FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION, &backend.header};
    desc.displaySize = {width, height};
    desc.maxRenderSize = {width, height};
    desc.flags = FFX_FRAMEGENERATION_ENABLE_DEPTH_INVERTED;
    desc.backBufferFormat = FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM;
    ffxContext context{};
    auto status = create(&context, &desc.header, nullptr);
    if (status != FFX_API_RETURN_OK || !context)
        return {Status::Unknown, L"FSR context creation failed with status " + std::to_wstring(status) + L"."};
    status = destroy(&context, nullptr);
    if (status != FFX_API_RETURN_OK)
        return {Status::Unknown, L"FSR context cleanup failed with status " + std::to_wstring(status) + L"."};
    return {Status::Supported, L"FSR 3 frame generation created a 1080p context.", 2};
}

Result warp(IDXGIAdapter1* adapter, ID3D12Device* gpu) {
    Nvidia ngx;
    ngx.initialize(nullptr, gpu, runtime(L"nvngx_latewarp.dll"));
    try {
        ngx.require(adapter, NVSDK_NGX_Feature_Reserved15);
    } catch (const std::runtime_error& error) {
        // Native/Nvidia.h distinguishes a negative answer from a failed query.
        if (std::string_view(error.what()) != "Frame Warp unavailable on this adapter or driver") throw;
        return {Status::Unsupported, L"NGX reports Frame Warp unavailable on this GPU or driver."};
    }
    // The driver can advertise support and still reject feature creation.
    // Record the same initialization as the mod. No game surface is needed.
    ComPtr<ID3D12CommandAllocator> memory;
    ComPtr<ID3D12GraphicsCommandList> list;
    check(gpu->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&memory)), "Warp allocator");
    check(gpu->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, memory.Get(), nullptr,
                                 IID_PPV_ARGS(&list)), "Warp command list");
    struct Feature {
        NVSDK_NGX_Parameter* params{};
        NVSDK_NGX_Handle* handle{};
        ~Feature() {
            if (handle) NVSDK_NGX_D3D12_ReleaseFeature(handle);
            if (params) NVSDK_NGX_D3D12_DestroyParameters(params);
        }
    } feature;
    auto result = NVSDK_NGX_D3D12_AllocateParameters(&feature.params);
    if (NVSDK_NGX_SUCCEED(result)) {
        feature.params->Set("Latewarp.Output.Width", width);
        feature.params->Set("Latewarp.Output.Height", height);
        result = NVSDK_NGX_D3D12_CreateFeature(list.Get(), NVSDK_NGX_Feature_Reserved15,
                                              feature.params, &feature.handle);
    }
    check(list->Close(), "Warp command recording");
    if (NVSDK_NGX_FAILED(result) || !feature.handle) {
        wchar_t msg[114];
        swprintf_s(msg, L"NGX could not create Frame Warp (0x%08X). Check your driver.", unsigned(result));
        return {Status::Unknown, msg};
    }
    return {Status::Supported, L"NGX created Frame Warp at 1080p."};
}
}

std::vector<Adapter> adapters() {
    auto dxgi = factory();
    ComPtr<IDXGIFactory6> modern;
    dxgi.As(&modern);
    std::vector<Adapter> list;
    for (UINT i = 0;; ++i) {
        ComPtr<IDXGIAdapter1> adapter;
        auto hr = modern ? modern->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                                IID_PPV_ARGS(&adapter))
                         : dxgi->EnumAdapters1(i, &adapter);
        if (hr == DXGI_ERROR_NOT_FOUND) break;
        check(hr, "DXGI adapter enumeration");
        DXGI_ADAPTER_DESC1 desc{};
        check(adapter->GetDesc1(&desc), "DXGI adapter description");
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
        list.push_back({desc.AdapterLuid, desc.VendorId, desc.DeviceId,
                        desc.Description, desc.DedicatedVideoMemory / (1024 * 1024)});
    }
    return list;
}

Result probe(const Adapter& selected, Check test) {
    // Identical model names and PCI IDs are common in multi-GPU systems.
    ComPtr<IDXGIAdapter1> adapter;
    check(factory()->EnumAdapterByLuid(selected.luid, IID_PPV_ARGS(&adapter)), "Selected GPU lookup");
    DXGI_ADAPTER_DESC1 desc{};
    check(adapter->GetDesc1(&desc), "Selected GPU description");
    if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
        return {Status::Unsupported, L"Software rendering is unavailable for frame generation."};

    ComPtr<ID3D12Device> gpu;
    auto hr = D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&gpu));
    if (hr == DXGI_ERROR_UNSUPPORTED)
        return {Status::Unsupported, L"D3D12 feature level 12_0 is unavailable."};
    check(hr, "D3D12 feature level 12_0");
    switch (test) {
    case Check::Graphics: return graphics(adapter.Get(), gpu.Get());
    case Check::Fsr: return fsr(gpu.Get());
    case Check::Warp: return warp(adapter.Get(), gpu.Get());
    case Check::XeSS: {
        Intel intel;
        auto latency = runtime(L"libxell.dll");
        int limit = intel.initialize(runtime(L"libxess_fg.dll"), latency, gpu.Get(), width, height, true);
        if (limit < 2) return {Status::Unsupported, L"XeSS-FG reports no interpolation on this GPU or driver."};
        return {Status::Supported, L"XeSS-FG and XeLL report up to " + std::to_wstring(limit) + L"x at 1080p.", limit};
    }
    case Check::Dlss: {
        Nvidia ngx;
        int limit = ngx.initialize(runtime(L"nvngx_dlssg.dll"), gpu.Get());
        if (limit < 2) return {Status::Unsupported, L"NGX reports DLSS frame generation unavailable."};
        return {Status::Supported, L"NGX reports up to " + std::to_wstring(limit) + L"x DLSS frame generation.", limit};
    }
    default: throw std::invalid_argument("Unknown compatibility check");
    }
}
}

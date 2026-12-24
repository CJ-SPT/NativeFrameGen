#pragma once
#include "intel/inc/xess_fg/xefg_swapchain_d3d12.h"
#include "intel/inc/xell/xell_d3d12.h"

// The SDK owns interpolation, pacing and the proxy swap chain. Unity continues
// to own its original HWND and swap chain. Only the child's contents are replaced.
class Intel {
    xefg_swapchain_handle_t fg{};
    xell_context_handle_t ll{};
    HWND child{};
    UINT presentFlags{};
    xefg_swapchain_d3d12_init_params_t params{};
    unsigned noInterpolation{};
#define API(name) decltype(&::name) name{}
    API(xellD3D12CreateContext);
    API(xellSetSleepMode);
    API(xellSleep);
    API(xellAddMarkerData);
    API(xellDestroyContext);
    API(xefgSwapChainD3D12CreateContext);
    API(xefgSwapChainSetLatencyReduction);
    API(xefgSwapChainD3D12GetProperties);
    API(xefgSwapChainD3D12InitFromSwapChainDesc);
    API(xefgSwapChainD3D12GetSwapChainPtr);
    API(xefgSwapChainSetNumInterpolatedFrames);
    API(xefgSwapChainSetUiCompositionState);
    API(xefgSwapChainSetEnabled);
    API(xefgSwapChainSetPresentId);
    API(xefgSwapChainTagFrameConstants);
    API(xefgSwapChainD3D12TagFrameResource);
    API(xefgSwapChainGetLastPresentStatus);
    API(xefgSwapChainDestroy);
#undef API
    static void checkIntel(int result, const char* operation) {
        if (result < 0) throw std::runtime_error(std::string(operation) + " returned Intel status " + std::to_string(result));
    }
#define XE(x) checkIntel(x, #x)
    void marker(UINT id, xell_latency_marker_type_t value) {
        XE(xellAddMarkerData(ll, id, value));
    }
public:
    int initialize(HMODULE runtime, HMODULE latency, ID3D12Device* device, UINT w, UINT h, bool hud) {
        if (!runtime || !latency) throw std::runtime_error("Missing Intel XeSS-FG or XeLL runtime");
#define LOAD(module, name) name = reinterpret_cast<decltype(name)>(GetProcAddress(module, #name)); \
        if (!name) throw std::runtime_error("Missing Intel export " #name)
        LOAD(latency, xellD3D12CreateContext);
        LOAD(latency, xellSetSleepMode);
        LOAD(latency, xellSleep);
        LOAD(latency, xellAddMarkerData);
        LOAD(latency, xellDestroyContext);
        LOAD(runtime, xefgSwapChainD3D12CreateContext);
        LOAD(runtime, xefgSwapChainSetLatencyReduction);
        LOAD(runtime, xefgSwapChainD3D12GetProperties);
        LOAD(runtime, xefgSwapChainD3D12InitFromSwapChainDesc);
        LOAD(runtime, xefgSwapChainD3D12GetSwapChainPtr);
        LOAD(runtime, xefgSwapChainSetNumInterpolatedFrames);
        LOAD(runtime, xefgSwapChainSetUiCompositionState);
        LOAD(runtime, xefgSwapChainSetEnabled);
        LOAD(runtime, xefgSwapChainSetPresentId);
        LOAD(runtime, xefgSwapChainTagFrameConstants);
        LOAD(runtime, xefgSwapChainD3D12TagFrameResource);
        LOAD(runtime, xefgSwapChainGetLastPresentStatus);
        LOAD(runtime, xefgSwapChainDestroy);
#undef LOAD
        auto result = xefgSwapChainD3D12CreateContext(device, &fg);
        if (result == XEFG_SWAPCHAIN_RESULT_ERROR_UNSUPPORTED_DEVICE ||
            result == XEFG_SWAPCHAIN_RESULT_ERROR_UNSUPPORTED_DRIVER) return 0;
        XE(result);
        XE(xellD3D12CreateContext(device, &ll));
        XE(xefgSwapChainSetLatencyReduction(fg, ll));
        params.maxInterpolatedFrames = XEFG_SWAPCHAIN_USE_MAX_SUPPORTED_INTERPOLATED_FRAMES;
        params.initFlags = XEFG_SWAPCHAIN_INIT_FLAG_INVERTED_DEPTH;
        params.uiMode = hud ? XEFG_SWAPCHAIN_UI_MODE_BACKBUFFER_HUDLESS : XEFG_SWAPCHAIN_UI_MODE_NONE;
        xefg_swapchain_properties_t props{};
        XE(xefgSwapChainD3D12GetProperties(fg, &params, w, h, DXGI_FORMAT_R8G8B8A8_UNORM, &props));
        return props.maxSupportedInterpolations ? 1 + int(std::min(3u, props.maxSupportedInterpolations)) : 0;
    }

    void create(HWND host, IDXGIFactory2* factory, ID3D12CommandQueue* queue, UINT w, UINT h,
                int multiplier, IDXGISwapChain3** swap) {
        // A disabled child never takes keyboard focus or intercepts mouse input.
        child = CreateWindowExW(WS_EX_NOACTIVATE, L"STATIC", L"", WS_CHILD | WS_DISABLED,
            0, 0, int(w), int(h), host, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!child) throw std::runtime_error("Cannot create Intel presentation window");
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = w; desc.Height = h;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        // The bridge submits the original via CopyResource.
        desc.BufferUsage = DXGI_USAGE_BACK_BUFFER;
        desc.BufferCount = 3;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        Microsoft::WRL::ComPtr<IDXGIFactory5> modern;
        BOOL tearing = FALSE;
        if (SUCCEEDED(factory->QueryInterface(IID_PPV_ARGS(&modern))) &&
            SUCCEEDED(modern->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof tearing)) && tearing) {
            desc.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
            presentFlags = DXGI_PRESENT_ALLOW_TEARING;
        }
        DXGI_SWAP_CHAIN_FULLSCREEN_DESC fullscreen{};
        fullscreen.Windowed = TRUE;
        params.maxInterpolatedFrames = multiplier - 1;
        XE(xefgSwapChainD3D12InitFromSwapChainDesc(fg, child, &desc, &fullscreen, queue, factory, &params));
        XE(xefgSwapChainD3D12GetSwapChainPtr(fg, IID_PPV_ARGS(swap)));
        xell_sleep_params_t sleep{};
        sleep.bLowLatencyMode = 1;
        XE(xellSetSleepMode(ll, &sleep));
        XE(xefgSwapChainSetNumInterpolatedFrames(fg, multiplier - 1));
        if (params.uiMode == XEFG_SWAPCHAIN_UI_MODE_BACKBUFFER_HUDLESS)
            XE(xefgSwapChainSetUiCompositionState(fg, XEFG_SWAPCHAIN_UI_COMPOSITION_STATE_ENABLED));
        XE(xefgSwapChainSetEnabled(fg, 1));
    }

    void show(bool on) {
        if (!ShowWindowAsync(child, on ? SW_SHOWNOACTIVATE : SW_HIDE))
            throw std::runtime_error("Cannot change Intel presentation window visibility");
    }

    void simulation(UINT id, bool start) {
        if (start) {
            XE(xellSleep(ll, id));
            marker(id, XELL_SIMULATION_START);
        } else {
            marker(id, XELL_SIMULATION_END);
            marker(id, XELL_RENDERSUBMIT_START);
        }
    }

    void tag(UINT id, ID3D12GraphicsCommandList* commands, ID3D12Resource* resource, xefg_swapchain_resource_type_t type) {
        xefg_swapchain_d3d12_resource_data_t data{};
        auto d = resource->GetDesc();
        data.type = type;
        // Shared D3D11 slots may be recycled immediately after our command list's fence.
        data.validity = XEFG_SWAPCHAIN_RV_ONLY_NOW;
        data.resourceSize = {UINT(d.Width), d.Height};
        data.pResource = resource;
        data.incomingState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        XE(xefgSwapChainD3D12TagFrameResource(fg, commands, id, &data));
    }

    void constants(UINT id, const Frame& f, bool reset) {
        xefg_swapchain_frame_constant_data_t c{};
        // Unity column-major storage is already row-major for the transposed
        // row-vector convention used by the XeSS-FG DirectX examples.
        std::copy_n(f.view, 16, c.viewMatrix);
        std::copy_n(f.projection, 16, c.projectionMatrix);
        c.jitterOffsetX = f.jitterX; c.jitterOffsetY = f.jitterY;
        c.motionVectorScaleX = f.scaleX; c.motionVectorScaleY = f.scaleY;
        c.resetHistory = reset;
        c.frameRenderTime = f.dtMs;
        XE(xefgSwapChainTagFrameConstants(fg, id, &c));
    }

    UINT present(UINT id, IDXGISwapChain3* swap, bool reset) {
        marker(id, XELL_RENDERSUBMIT_END);
        XE(xefgSwapChainSetPresentId(fg, id));
        marker(id, XELL_PRESENT_START);
        HRESULT result = swap->Present(0, presentFlags);
        marker(id, XELL_PRESENT_END);
        if (FAILED(result)) throw std::runtime_error("Intel proxy Present failed: " + std::to_string(result));
        if (result != S_OK) return 0;
        xefg_swapchain_present_status_t status{};
        XE(xefgSwapChainGetLastPresentStatus(fg, &status));
        XE(status.frameGenResult);
        if (!status.isFrameGenEnabled || status.framesPresented < 2) {
            if (!reset && ++noInterpolation >= 90)
                throw std::runtime_error("Intel XeSS-FG did not interpolate. Check XeLL, Reflex and GPU support.");
        } else noInterpolation = 0;
        return status.framesPresented;
    }
#undef XE
    ~Intel() {
        if (fg) xefgSwapChainDestroy(fg);
        if (ll) xellDestroyContext(ll);
        if (child) DestroyWindow(child);
    }
};

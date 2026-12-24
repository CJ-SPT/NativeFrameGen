#pragma once
#include "Bridge.h"
#include <d3d12.h>
#include <DirectXMath.h>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <wrl/client.h>
#include <stdexcept>
#include <string>
#include "ngx/nvsdk_ngx_helpers_dlssg_d3d.h"

// This software contains source code provided by NVIDIA Corporation.
// Reinitializing NGX at every menu timeout grows private memory on the
// RTX 5070. Retain just one device initialization, never a camera's textures,
// feature, parameter map or history. Leave Unity's D3D11 upscaler alone.
class NvidiaRuntime {
    std::wstring directory, data;
    const wchar_t* path{};
    NVSDK_NGX_FeatureCommonInfo info{};
public:
    Microsoft::WRL::ComPtr<ID3D12Device> device;
    HMODULE module;

    static void check(NVSDK_NGX_Result code, const char* operation) {
        if (NVSDK_NGX_FAILED(code)) {
            char reason[160];
            sprintf_s(reason, "NVIDIA NGX %s failed (0x%08x)", operation, unsigned(code));
            throw std::runtime_error(reason);
        }
    }

    NvidiaRuntime(const NvidiaRuntime&) = delete;
    NvidiaRuntime& operator=(const NvidiaRuntime&) = delete;
    ~NvidiaRuntime() { NVSDK_NGX_D3D12_Shutdown1(device.Get()); }

    NvidiaRuntime(HMODULE runtime, ID3D12Device* gpu) : device(gpu), module(runtime) {
        wchar_t filename[32768];
        DWORD length = runtime ? GetModuleFileNameW(runtime, filename, _countof(filename)) : 0;
        if (!length || length >= _countof(filename))
            throw std::runtime_error("Missing NVIDIA Frame Generation runtime");
        directory = std::filesystem::path(filename).parent_path().wstring();
        path = directory.c_str();
        info.PathListInfo = {&path, 1};
        length = GetEnvironmentVariableW(L"LOCALAPPDATA", filename, _countof(filename));
        if (!length || length >= _countof(filename))
            throw std::runtime_error("Cannot locate NVIDIA application data folder");
        data = (std::filesystem::path(filename) / L"NativeFrameGen" / L"NGX").wstring();
        std::filesystem::create_directories(data);
        check(NVSDK_NGX_D3D12_Init_with_ProjectID("fef92c14-8754-4887-90b6-408eeee343f0",
            NVSDK_NGX_ENGINE_TYPE_UNITY, "2022.3.43f1", data.c_str(), gpu, &info), "initialization");
    }
};

class Nvidia {
    std::shared_ptr<NvidiaRuntime> runtime;
    NVSDK_NGX_Parameter* params{};
    NVSDK_NGX_Handle* feature{};
    DirectX::XMFLOAT4X4 previous{};
    NVSDK_NGX_DLSSG_Opt_Eval_Params camera{};

    static void check(NVSDK_NGX_Result code, const char* operation) {
        NvidiaRuntime::check(code, operation);
    }
    static void store(float (&dst)[4][4], DirectX::FXMMATRIX value) {
        DirectX::XMFLOAT4X4 matrix;
        DirectX::XMStoreFloat4x4(&matrix, value);
        memcpy(dst, &matrix, sizeof(matrix));
    }
    static DirectX::XMMATRIX load(const float* values) {
        DirectX::XMFLOAT4X4 matrix;
        memcpy(&matrix, values, sizeof(matrix));
        return DirectX::XMLoadFloat4x4(&matrix);
    }

public:
    Nvidia() = default;
    Nvidia(const Nvidia&) = delete;
    Nvidia& operator=(const Nvidia&) = delete;
    ~Nvidia() {
        if (feature) NVSDK_NGX_D3D12_ReleaseFeature(feature);
        if (params) NVSDK_NGX_D3D12_DestroyParameters(params);
    }

    std::shared_ptr<NvidiaRuntime> engine() const { return runtime; }

    int initialize(HMODULE module, ID3D12Device* gpu, const std::shared_ptr<NvidiaRuntime>& cached) {
        runtime = cached && cached->device.Get() == gpu && cached->module == module
            ? cached : std::make_shared<NvidiaRuntime>(module, gpu);
        check(NVSDK_NGX_D3D12_GetCapabilityParameters(&params), "capability query");
        int available = 0;
        check(params->Get(NVSDK_NGX_Parameter_FrameGeneration_Available, &available), "availability");
        if (!available) return 0;
        unsigned extra = 1;
        if (NVSDK_NGX_FAILED(params->Get(NVSDK_NGX_DLSSG_Parameter_MultiFrameCountMax, &extra))) extra = 1;
        return 1 + int(std::clamp(extra, 1u, unsigned(MaxMultiplier - 1)));
    }

    void create(ID3D12GraphicsCommandList* list, UINT w, UINT h, UINT rw, UINT rh) {
        NVSDK_NGX_DLSSG_Create_Params desc{w,h,DXGI_FORMAT_R8G8B8A8_UNORM,rw,rh,false};
        check(NGX_D3D12_CREATE_DLSSG(list, 1, 1, &feature, params, &desc), "feature creation");
        camera.depthInverted = true;
        camera.cameraMotionIncluded = true;
        camera.motionVectorsInvalidValue = -65504.f;
        camera.depthSubrectSize = camera.mvecsSubrectSize = {rw,rh};
        camera.backbufferSubrectSize = camera.outputInterpSubrectSize = {w,h};
        camera.cameraAspectRatio = float(w)/h;
    }

    void prepare(const Frame& frame, bool reset, int multiplier) {
        using namespace DirectX;
        // All 1-based evaluations of this pair must use the same count.
        camera.multiFrameCount = multiplier - 1;
        camera.reset = reset;
        camera.cameraNear = frame.nearZ;
        camera.cameraFar = frame.farZ;
        camera.cameraFOV = frame.verticalFov;
        camera.jitterOffset[0] = frame.jitterX;
        camera.jitterOffset[1] = frame.jitterY;
        // Convert current-minus-previous UV motion to previous-minus-current render pixels.
        camera.mvecScale[0] = frame.scaleX;
        camera.mvecScale[1] = frame.scaleY;
        std::copy_n(frame.position, 3, camera.cameraPos);
        std::copy_n(frame.forward, 3, camera.cameraFwd);
        std::copy_n(frame.up, 3, camera.cameraUp);
        std::copy_n(frame.right, 3, camera.cameraRight);

        // Unity's view looks down -Z. Use +Z forward like the camera basis
        // above, preserving the full GPU projection (including lens offsets).
        const auto flip = XMMatrixScaling(1,1,-1);
        const auto projection = flip * load(frame.projection);
        const auto current = load(frame.view) * flip * projection;
        const auto inverse = XMMatrixInverse(nullptr, current);
        if (XMMatrixIsNaN(inverse) || XMMatrixIsInfinite(inverse))
            throw std::runtime_error("Invalid unjittered camera transform");
        const auto relative = reset ? XMMatrixIdentity() : inverse * XMLoadFloat4x4(&previous);
        store(camera.cameraViewToClip, projection);
        store(camera.clipToCameraView, XMMatrixInverse(nullptr, projection));
        store(camera.clipToLensClip, XMMatrixIdentity());
        store(camera.clipToPrevClip, relative);
        store(camera.prevClipToClip, XMMatrixInverse(nullptr, relative));
        XMStoreFloat4x4(&previous, current);
    }

    void evaluate(ID3D12GraphicsCommandList* list, ID3D12Resource* color, ID3D12Resource* depth,
                  ID3D12Resource* motion, ID3D12Resource* scene, ID3D12Resource* output, UINT index) {
        NVSDK_NGX_D3D12_DLSSG_Eval_Params resources{};
        resources.pBackbuffer = color;
        resources.pDepth = depth;
        resources.pMVecs = motion;
        resources.pHudless = scene;
        resources.pOutputInterpFrame = output;
        if (scene) camera.hudLessSubrectSize = camera.backbufferSubrectSize;
        camera.multiFrameIndex = index;
        check(NGX_D3D12_EVALUATE_DLSSG(list, feature, params, &resources, &camera), "interpolation");
    }
};

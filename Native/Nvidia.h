#pragma once
#include "Bridge.h"
#include "CameraHistory.h"
#include <d3d12.h>
#include <DirectXMath.h>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>
#include "ngx/nvsdk_ngx_helpers_dlssg_d3d.h"

// This software contains source code provided by NVIDIA Corporation.
// One NGX instance per D3D12 session. Never shut down another device or the
// game's D3D11 upscaler. Calls run sequentially (setup, worker, teardown).
class Nvidia {
    ID3D12Device* device{};
    NVSDK_NGX_Parameter* params{};
    NVSDK_NGX_Handle* feature{};
    std::wstring directory, warpDirectory, data;
    const wchar_t* paths[2]{};
    NVSDK_NGX_FeatureCommonInfo info{};
    static constexpr NVSDK_NGX_ProjectIdDescription project{
        "fef92c14-8754-4887-90b6-408eeee343f0", NVSDK_NGX_ENGINE_TYPE_UNITY, "6000.5.7f1"};
    CameraHistory cameraHistory;
    NVSDK_NGX_DLSSG_Opt_Eval_Params camera{};

    static void check(NVSDK_NGX_Result code, const char* operation) {
        if (NVSDK_NGX_FAILED(code)) {
            char reason[160];
            sprintf_s(reason, "NVIDIA NGX %s failed (0x%08x)", operation, unsigned(code));
            throw std::runtime_error(reason);
        }
    }

    static void store(float (&dst)[4][4], DirectX::FXMMATRIX value) {
        DirectX::XMFLOAT4X4 matrix;
        DirectX::XMStoreFloat4x4(&matrix, value);
        memcpy(dst, &matrix, sizeof(matrix));
    }

public:
    Nvidia() = default;
    Nvidia(const Nvidia&) = delete;
    Nvidia& operator=(const Nvidia&) = delete;
    ~Nvidia() {
        if (feature) NVSDK_NGX_D3D12_ReleaseFeature(feature);
        if (params) NVSDK_NGX_D3D12_DestroyParameters(params);
        if (device) NVSDK_NGX_D3D12_Shutdown1(device);
    }

    int initialize(HMODULE runtime, ID3D12Device* gpu, HMODULE warp = nullptr) {
        wchar_t filename[32768];
        auto folder = [&](HMODULE module) {
            DWORD length = GetModuleFileNameW(module, filename, _countof(filename));
            if (!length || length >= _countof(filename))
                throw std::runtime_error("Missing NVIDIA runtime");
            return std::filesystem::path(filename).parent_path().wstring();
        };
        unsigned count = 0;
        if (warp) paths[count++] = (warpDirectory = folder(warp)).c_str();
        if (runtime) paths[count++] = (directory = folder(runtime)).c_str();
        info.PathListInfo = {paths, count};
        DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", filename, _countof(filename));
        if (!length || length >= _countof(filename))
            throw std::runtime_error("Cannot locate NVIDIA application data folder");
        data = (std::filesystem::path(filename) / L"NativeFrameGen" / L"NGX").wstring();
        std::filesystem::create_directories(data);
        check(NVSDK_NGX_D3D12_Init_with_ProjectID(project.ProjectId, project.EngineType,
            project.EngineVersion, data.c_str(), gpu, &info), "initialization");
        device = gpu;
        if (!runtime) return 1;
        check(NVSDK_NGX_D3D12_GetCapabilityParameters(&params), "capability query");
        int available = 0;
        check(params->Get(NVSDK_NGX_Parameter_FrameGeneration_Available, &available), "availability");
        if (!available) return 0;
        unsigned extra = 1;
        if (NVSDK_NGX_FAILED(params->Get(NVSDK_NGX_DLSSG_Parameter_MultiFrameCountMax, &extra))) extra = 1;
        return 1 + int(std::clamp(extra, 1u, unsigned(MaxMultiplier - 1)));
    }

    void require(IDXGIAdapter* adapter, NVSDK_NGX_Feature id) const {
        NVSDK_NGX_FeatureDiscoveryInfo query{};
        query.SDKVersion = NVSDK_NGX_Version_API;
        query.FeatureID = id;
        query.Identifier.IdentifierType = NVSDK_NGX_Application_Identifier_Type_Project_Id;
        query.Identifier.v.ProjectDesc = project;
        query.ApplicationDataPath = data.c_str();
        query.FeatureInfo = &info;
        NVSDK_NGX_FeatureRequirement requirements{};
        check(NVSDK_NGX_D3D12_GetFeatureRequirements(adapter, &query, &requirements), "Frame Warp support query");
        if (requirements.FeatureSupported != NVSDK_NGX_FeatureSupportResult_Supported)
            throw std::runtime_error("Frame Warp unavailable on this adapter or driver");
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
        const auto projection = flip * CameraHistory::load(frame.projection);
        const auto relative = cameraHistory.advance(frame, reset);
        store(camera.cameraViewToClip, projection);
        store(camera.clipToCameraView, XMMatrixInverse(nullptr, projection));
        store(camera.clipToLensClip, XMMatrixIdentity());
        store(camera.clipToPrevClip, relative);
        store(camera.prevClipToClip, XMMatrixInverse(nullptr, relative));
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

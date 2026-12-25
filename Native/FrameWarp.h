#pragma once
#include "Composite.h"

// The pinned NGX 310.7 runtime uses reserved feature 15. This optional
// contract is separate from DLSS-G and has its own parameters and handle.
// See https://github.com/chasmlol/reflex2-warp-lab/blob/main/docs/FINDINGS.md
class FrameWarp {
    static constexpr auto id = NVSDK_NGX_Feature_Reserved15;
    NVSDK_NGX_Handle* handle{};
    NVSDK_NGX_Parameter* params{};
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> pipeline;
    Image warped, composite, lastWorld;
    WarpCorrection correction;
    CameraHistory cameraHistory;
    DirectX::XMFLOAT4X4 previousView{}, currentToPrevious{};
    unsigned frameId{}, captureId{};
    std::atomic<int> originals{}, extras{};

    struct Sample {
        int token{};
        bool valid{}, confirmed{};
        float nextMs{};
        DirectX::XMFLOAT4X4 view{};
        Clock::time_point time{};
    };
    std::mutex mutex;
    std::array<Sample,16> samples{};

    static void checkNgx(NVSDK_NGX_Result result, const char* operation) {
        if (NVSDK_NGX_FAILED(result)) {
            char message[128];
            sprintf_s(message, "NVIDIA Frame Warp %s failed (0x%08x)", operation, unsigned(result));
            throw std::runtime_error(message);
        }
    }

    // Use the actual following Unity camera. Don't estimate mouse sensitivity,
    // alter the game's aim, or move the camera origin. View matrices use -Z.
    DirectX::XMVECTOR rotation(const Slot& slot, int index, int count) {
        using namespace DirectX;
        Sample sample;
        {
            std::lock_guard guard(mutex);
            sample = samples[slot.token % samples.size()];
        }
        if (sample.token != slot.token)
            return correction.next(nullptr, index, count, slot.frame.verticalFov, false, slot.cameraPhase);
        if (!sample.valid || Clock::now() - sample.time > 50ms) return correction.reset();
        XMFLOAT4X4 source;
        memcpy(&source, slot.frame.view, sizeof(source));
        auto a = XMLoadFloat4x4(&source), b = XMLoadFloat4x4(&sample.view);
        a.r[3] = b.r[3] = XMMatrixIdentity().r[3];
        auto relative = XMMatrixTranspose(a) * b;
        auto q = XMQuaternionNormalize(XMQuaternionRotationMatrix(relative));
        return correction.next(&q, index, count, slot.frame.verticalFov, sample.confirmed, slot.cameraPhase, sample.nextMs);
    }

    void evaluate(ID3D12GraphicsCommandList* list, ID3D12Resource* source,
                  ID3D12Resource* depth, const Frame& frame, DirectX::FXMVECTOR delta) {
        using namespace DirectX;
        XMFLOAT4X4 rendered, target, projection;
        XMStoreFloat4x4(&rendered, XMMatrixIdentity());
        XMStoreFloat4x4(&target, XMMatrixRotationQuaternion(delta));
        memcpy(&projection, frame.projection, sizeof(projection));
        params->Set("Latewarp.HudlessColor", source);
        params->Set("Depth", depth);
        params->Set("Output", warped.resource.Get());
        params->Set("Latewarp.IsRenderedFrame", 0u);
        params->Set("Latewarp.DepthInverted", 1u);
        params->Set("Latewarp.FrameID", ++frameId);
        params->Set("Latewarp.PrevRenderedWorldToViewMatrix", &rendered);
        params->Set("Latewarp.WorldToViewMatrix", &target);
        params->Set("Latewarp.PrevRenderedViewToClipMatrix", &projection);
        params->Set("Latewarp.ViewToClipMatrix", &projection);
        checkNgx(NVSDK_NGX_D3D12_EvaluateFeature(list, handle, params), "evaluation");
    }

public:
    FrameWarp() = default;
    FrameWarp(const FrameWarp&) = delete;
    ~FrameWarp() {
        if (handle) NVSDK_NGX_D3D12_ReleaseFeature(handle);
        if (params) NVSDK_NGX_D3D12_DestroyParameters(params);
    }

    void create(Nvidia& ngx, IDXGIAdapter* adapter, ID3D12Device* gpu, ID3D12GraphicsCommandList* list,
                UINT w, UINT h, std::array<Slot,3>& slots, ID3D12Resource* generated) {
        ngx.require(adapter, id);
        warped.create(gpu, w, h, colorFormat, nullptr);
        composite.create(gpu, w, h, colorFormat, nullptr);
        lastWorld.create(gpu, w, h, DXGI_FORMAT_R32_UINT, nullptr);
        HR(gpu->CreateRootSignature(0, compositeShader, sizeof(compositeShader), IID_PPV_ARGS(&root)));
        D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature = root.Get();
        desc.CS = {compositeShader, sizeof(compositeShader)};
        HR(gpu->CreateComputePipelineState(&desc, IID_PPV_ARGS(&pipeline)));
        // Each slot has immutable bindings, so the worker never overwrites
        // descriptors still in use by a queued real or intermediate frame.
        constexpr auto type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        D3D12_DESCRIPTOR_HEAP_DESC heap{type,8,D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE};
        auto stride = gpu->GetDescriptorHandleIncrementSize(type);
        for (auto& slot : slots) for (int i = 0; i < (generated ? 2 : 1); ++i) {
            auto& table = slot.tables[i];
            HR(gpu->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&table)));
            auto dest = table->GetCPUDescriptorHandleForHeapStart();
            auto& img = slot.images;
            for (auto texture : {img[0].resource.Get(), img[3].resource.Get(), img[1].resource.Get(),
                                 i ? generated : img[3].resource.Get(), warped.resource.Get(), img[2].resource.Get()}) {
                gpu->CreateShaderResourceView(texture, nullptr, dest);
                dest.ptr += stride;
            }
            gpu->CreateUnorderedAccessView(composite.resource.Get(), nullptr, nullptr, dest);
            dest.ptr += stride;
            gpu->CreateUnorderedAccessView(lastWorld.resource.Get(), nullptr, nullptr, dest);
        }
        checkNgx(NVSDK_NGX_D3D12_AllocateParameters(&params), "parameters");
        params->Set("Latewarp.Output.Width", w);
        params->Set("Latewarp.Output.Height", h);
        checkNgx(NVSDK_NGX_D3D12_CreateFeature(list, id, params, &handle), "creation");
    }

    void publish(int token, const float* view, bool confirmed, float nextMs) {
        if (token <= 0) return;
        std::lock_guard guard(mutex);
        auto& sample = samples[token % samples.size()];
        if (sample.token == token && sample.confirmed && !confirmed) return;
        sample.token = token;
        sample.valid = view != nullptr;
        sample.confirmed = confirmed;
        sample.nextMs = nextMs;
        if (view) memcpy(&sample.view, view, sizeof(sample.view));
        sample.time = Clock::now();
    }

    WarpStats stats() const { return {originals, extras}; }

    ID3D12Resource* prepare(ID3D12GraphicsCommandList* list, Slot& slot, ID3D12Resource* generated,
                            int index, int count, bool cut, auto transition) {
        using namespace DirectX;
        // Advance the captured camera exactly once, even when no warp is
        // applied. The velocity buffer describes this pair of original views.
        if (index == 1) {
            // Scene classifications expire after three captures. Invalidate
            // them across a cut without an extra clear or GPU readback.
            captureId += cut ? 4 : 1;
            XMStoreFloat4x4(&currentToPrevious, cameraHistory.advance(slot.frame, cut));
            auto view = CameraHistory::load(slot.frame.view);
            view.r[3] = XMMatrixIdentity().r[3];
            if (!cut) {
                auto relative = XMMatrixTranspose(XMLoadFloat4x4(&previousView)) * view;
                float period = slot.cameraPhase && slot.frame.targetFps > 0 ? 1000.f/slot.frame.targetFps : 0;
                correction.capture(XMQuaternionNormalize(XMQuaternionRotationMatrix(relative)), slot.frame.dtMs, period);
            }
            XMStoreFloat4x4(&previousView, view);
        }
        // Blend the correction across the same subframes DLSS-G generates.
        // Re-read the camera after pacing each one. Never wait for new input.
        const bool extra = index < count;
        auto delta = cut ? correction.reset() : rotation(slot, index, count);
        const bool apply = XMVectorGetX(XMVector3LengthSq(delta)) > 1.e-10f;
        auto& img = slot.images;
        if (!apply && !extra) return img[0].resource.Get();
        auto depth = img[1].resource.Get();
        auto source = extra ? generated : img[3].resource.Get();
        auto warp = warped.resource.Get(), result = composite.resource.Get();
        for (int i : {0,1,2,3}) transition(img[i].resource.Get(), common, readState);
        if (extra) transition(source, common, readState);
        if (apply) {
            transition(warp, common, writeState);
            evaluate(list, source, depth, slot.frame, delta);
            (extra ? extras : originals)++;
        }
        transition(warp, apply ? writeState : common, readState);
        transition(result, common, writeState);
        transition(lastWorld.resource.Get(), common, writeState);
        auto table = slot.tables[extra].Get();
        list->SetDescriptorHeaps(1, &table);
        list->SetComputeRootSignature(root.Get());
        list->SetPipelineState(pipeline.Get());
        struct {
            float threshold;
            UINT enabled, capture, padding;
            XMFLOAT4X4 targetToSource, currentToPrevious;
        } constants{};
        static_assert(sizeof(constants) == 36 * sizeof(UINT));
        if (apply) {
            // Keep the whole weapon in the near field, including its muzzle.
            constexpr float distance = 1.25f;
            auto p = slot.frame.projection;
            constants.threshold = (p[14] - distance*p[10]) / (p[15] - distance*p[11]);
            constants.enabled = 1;
            constants.capture = captureId;
            constants.currentToPrevious = currentToPrevious;
            XMFLOAT4X4 projection;
            memcpy(&projection, p, sizeof(projection));
            auto proj = XMLoadFloat4x4(&projection);
            auto inverseTurn = XMMatrixTranspose(XMMatrixRotationQuaternion(delta));
            XMStoreFloat4x4(&constants.targetToSource, XMMatrixInverse(nullptr, proj) * inverseTurn * proj);
        }
        list->SetComputeRoot32BitConstants(0, 36, &constants, 0);
        list->SetComputeRootDescriptorTable(1, table->GetGPUDescriptorHandleForHeapStart());
        auto size = result->GetDesc();
        list->Dispatch((UINT(size.Width)+7)/8, (size.Height+7)/8, 1);
        transition(lastWorld.resource.Get(), writeState, common);
        transition(result, writeState, common);
        transition(warp, readState, common);
        if (extra) transition(source, readState, common);
        for (int i : {0,1,2,3}) transition(img[i].resource.Get(), readState, common);
        return result;
    }
};

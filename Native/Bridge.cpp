#include "Bridge.h"
#include <d3d12.h>
#include <dxgi1_6.h>
#include <dcomp.h>
#include <wrl/client.h>
#include <algorithm>
#include <utility>
#include <atomic>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include "api/include/dx12/ffx_api_dx12.h"
#include "framegeneration/include/ffx_framegeneration.h"
#include "Nvidia.h"
#include "Intel.h"
#include "Dynamic.h"
#include "WarpCorrection.h"
#include "PresentTiming.h"
#include "PresentDeadline.h"
#include "QueuePacing.h"
#if defined(NFG_VERIFY_PIXELS) || defined(NFG_TEST_D3D11_OUTPUT)
#include "../Tests/PixelCheck.h"
#endif

using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

namespace {
void check(HRESULT result, const char* operation) {
    if (FAILED(result)) {
        char text[384];
        sprintf_s(text, "%s failed (0x%08lx)", operation, static_cast<unsigned long>(result));
        throw std::runtime_error(text);
    }
}
#define HR(x) check((x), #x)
#define AMD(x) do { auto code = (x); if (code) throw std::runtime_error( \
    std::string(#x) + " returned AMD status " + std::to_string(code)); } while (0)

// The settings probes and session creation both run under gate. Unity uses
// D3D11, but its EXE still selects an Agility SDK for process-wide D3D12 calls.
bool invalidRedist{};
HRESULT createDevice(IDXGIAdapter* adapter, ComPtr<ID3D12Device>& device, bool allowIndependent) {
    constexpr auto level = D3D_FEATURE_LEVEL_12_0;
    auto hr = D3D12CreateDevice(adapter, level, IID_PPV_ARGS(&device));
    if (hr != D3D12_ERROR_INVALID_REDIST) return hr;
    invalidRedist = true;

    // FidelityFX 3.1.5 can create a context but crash on its first dispatch
    // if the host runtime is broken. Reject it before loading the context.
    if (!allowIndependent)
        throw std::runtime_error("D3D12_ERROR_INVALID_REDIST (0x887E0003). For FSR frame generation, "
                                 "restore the game's matching D3D12\\D3D12Core.dll and restart.");

    // Request the Windows runtime (no app SDK) only for this device. Never
    // reconfigure the game, install a singleton or change the adapter.
    auto getInterface = reinterpret_cast<decltype(&D3D12GetInterface)>(
        GetProcAddress(GetModuleHandleW(L"d3d12.dll"), "D3D12GetInterface"));
    ComPtr<ID3D12SDKConfiguration1> sdk;
    ComPtr<ID3D12DeviceFactory> factory;
    hr = getInterface ? getInterface(CLSID_D3D12SDKConfiguration, IID_PPV_ARGS(&sdk)) : E_NOINTERFACE;
    if (SUCCEEDED(hr)) hr = sdk->CreateDeviceFactory(0, "", IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr)) hr = factory->SetFlags(D3D12_DEVICE_FACTORY_FLAG_DISALLOW_STORING_NEW_DEVICE_AS_SINGLETON);
    if (SUCCEEDED(hr)) hr = factory->CreateDevice(adapter, level, IID_PPV_ARGS(&device));
    if (FAILED(hr)) {
        char message[256];
        sprintf_s(message, "D3D12_ERROR_INVALID_REDIST (0x887E0003). Windows D3D12 fallback failed (0x%08lx). "
                  "Restore the game's matching D3D12\\D3D12Core.dll and restart.", static_cast<unsigned long>(hr));
        throw std::runtime_error(message);
    }
    return hr;
}

struct Handle {
    HANDLE value = nullptr;
    ~Handle() { if (value) CloseHandle(value); }
};

struct Image {
    ComPtr<ID3D12Resource> resource;
    ComPtr<ID3D11Texture2D> shared;

    void create(ID3D12Device* device, UINT w, UINT h, DXGI_FORMAT fmt, ID3D11Device5* owner) {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC d{};
        d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        d.Width = w; d.Height = h; d.DepthOrArraySize = d.MipLevels = 1;
        d.SampleDesc.Count = 1; d.Format = fmt;
        d.Flags = owner ? (D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS | D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)
                        : D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        HR(device->CreateCommittedResource(&heap, owner ? D3D12_HEAP_FLAG_SHARED : D3D12_HEAP_FLAG_NONE,
            &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&resource)));
        if (!owner) return;
        Handle handle;
        HR(device->CreateSharedHandle(resource.Get(), nullptr, GENERIC_ALL, nullptr, &handle.value));
        HR(owner->OpenSharedResource1(handle.value, IID_PPV_ARGS(&shared)));
    }
};

constexpr auto colorFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
constexpr auto readState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
constexpr auto common = D3D12_RESOURCE_STATE_COMMON;
constexpr auto writeState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
constexpr auto copySrc = D3D12_RESOURCE_STATE_COPY_SOURCE;

struct Batch {
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
};

struct Slot {
    std::array<Image,4> images;
    std::array<Batch,2> batches;
    std::array<ComPtr<ID3D12DescriptorHeap>,2> tables;
    int token{};
    Frame frame{};
    FrameTimes times{};
    std::optional<float> cameraPhase;
    UINT presentId{};
    UINT64 ticket = 0, retire = 0;
    bool busy = false;
};
struct Packet { int id = 0; Frame frame{}; UINT presentId{}; FrameTimes times{}; };
#include "FrameWarp.h"

// RTSS can intercept both Unity's D3D11 Present and the worker's D3D12
// Present. Keep the final swap chain on D3D11 when its hook is loaded.
// Only the worker uses this separate context, never Unity's render thread.
struct Presentation11 {
    ComPtr<ID3D11Device5> device;
    ComPtr<ID3D11DeviceContext4> context;
    ComPtr<ID3D12Fence> transfer;
    ComPtr<ID3D11Fence> transfer11;
    Image surface;
    UINT64 value{};

    void create(IDXGIAdapter* adapter, ID3D12Device* producer, UINT w, UINT h) {
        ComPtr<ID3D11Device> base;
        ComPtr<ID3D11DeviceContext> immediate;
        HR(D3D11CreateDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            nullptr, 0, D3D11_SDK_VERSION, &base, nullptr, &immediate));
        HR(base.As(&device));
        HR(immediate.As(&context));
        surface.create(producer, w, h, colorFormat, device.Get());
        HR(producer->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&transfer)));
        Handle handle;
        HR(producer->CreateSharedHandle(transfer.Get(), nullptr, GENERIC_ALL, nullptr, &handle.value));
        HR(device->OpenSharedFence(handle.value, IID_PPV_ARGS(&transfer11)));
    }

    void copy(ID3D12CommandQueue* queue, IDXGISwapChain3* chain) {
        ComPtr<ID3D11Texture2D> back;
        // D3D11 rotates the flip buffers behind the index-zero resource.
        HR(chain->GetBuffer(0, IID_PPV_ARGS(&back)));
        HR(queue->Signal(transfer.Get(), ++value));
        HR(context->Wait(transfer11.Get(), value));
        context->CopyResource(back.Get(), surface.shared.Get());
#ifdef NFG_TEST_D3D11_OUTPUT
        // Verify the first original and intermediate, outside the pacing run.
        if (value <= 3) verifyTransfer(device.Get(), context.Get(), surface.shared.Get(), back.Get());
#endif
        HR(context->Signal(transfer11.Get(), ++value));
        context->Flush();
        // The next D3D12 write may only reuse the surface after the copy.
        HR(queue->Wait(transfer.Get(), value));
    }
};

class Session {
    // Destroy the device last. DXGI wrappers may drop their device proxy on
    // the last external Release, while slots and fences still own resources.
    ComPtr<ID3D12Device> device;
    std::array<ComPtr<ID3D11Texture2D>,4> sources;
    std::array<Slot,3> slots;
    std::array<Packet,16> pending;
    std::mutex lock;
    std::condition_variable wake;
    // One source interval of burst tolerance. Neither Unity thread waits for a slot.
    Slot *head = nullptr, *tail = nullptr;
    bool quitting = false, captured = false, hideRequested = false;
    UINT64 sequence = 0;
    std::thread worker;
    std::atomic<int> captures{}, dropped{}, generated{}, real{}, extra{}, visible{}, failed{}, requireCopy{};
    struct Submission { UINT number{}; bool midpoint{}; };
    std::array<Submission,32> submitted{};
    UINT lastObserved{};
    std::atomic<int> observed{}, midpoints{};
    PresentTiming timing;
    QueuePacing queuePacing;
    int missedOriginals{};
    char error[512]{};

    HWND window{};
    Clock::time_point nextRefreshCheck{};
    int refreshHz{};
    std::atomic<int> targetFps{}, currentMultiplier{};
    UINT w{}, h{}, rw{}, rh{};
    ComPtr<ID3D11DeviceContext4> unity;
    ComPtr<ID3D11Fence> signaller;
    ComPtr<ID3D12Fence> ready, finished;
    Handle event, timer, interrupt;
    UINT64 completed = 0;
    ComPtr<ID3D12CommandQueue> queue;
    ID3D12GraphicsCommandList* commands{};
    Image output;
    ComPtr<ID3D12Resource> preview;

    Presentation11 display11;
    ComPtr<IDCompositionDevice> composition;
    ComPtr<IDCompositionTarget> target;
    ComPtr<IDCompositionVisual> visual;
    Intel intel; // Declared before the proxy so the last swap-chain reference goes first.
    ComPtr<IDXGISwapChain3> swap;
    ffxCreateBackendDX12Desc backend{};
    ffxCreateContextDescFrameGeneration desc{};
    ffxContext context{};
    PfnFfxDestroyContext destroy{};
    PfnFfxConfigure configure{};
    PfnFfxDispatch dispatch{};
    UINT64 frameId = 0;
    Nvidia nvidia;
    std::unique_ptr<FrameWarp> warp; // Release before NGX shuts down.
    DynamicFrames controller;
    int dynamicMaximum{};
    int multiplier = 2;
    bool useNvidia = false;
    bool useIntel = false;
    UINT simulationId{};
    bool simulating = false, submittedFrame = true;
#ifdef NFG_VERIFY_PIXELS
    PixelCheck pixels;
#endif

    void setupPresentation(IDXGIAdapter* adapter) {
        ComPtr<IDXGIFactory2> factory;
        HR(adapter->GetParent(IID_PPV_ARGS(&factory)));
        if (useIntel) {
            intel.create(window, factory.Get(), queue.Get(), w, h, multiplier, &swap);
            return;
        }
        DXGI_SWAP_CHAIN_DESC1 d{};
        d.Width = w; d.Height = h; d.Format = colorFormat;
        d.SampleDesc.Count = 1;
        // We only CopyResource into these buffers. Advertising a render target
        // also makes ReShade create a second effects runtime for this surface.
        d.BufferUsage = DXGI_USAGE_BACK_BUFFER;
        d.BufferCount = 3;
        d.Scaling = DXGI_SCALING_STRETCH;
        d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        d.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        ComPtr<IDXGISwapChain1> chain;
        // Standalone Frame Warp also uses the composition chain (no DLSS required).
        bool use11 = GetModuleHandleW(L"RTSSHooks64.dll") != nullptr;
#ifdef NFG_TEST_D3D11_OUTPUT
        use11 = true;
#endif
        if (use11) {
            display11.create(adapter, device.Get(), w, h);
            HR(factory->CreateSwapChainForComposition(display11.device.Get(), &d, nullptr, &chain));
        } else {
            HR(factory->CreateSwapChainForComposition(queue.Get(), &d, nullptr, &chain));
        }
        HR(chain.As(&swap));
        HR(DCompositionCreateDevice(nullptr, IID_PPV_ARGS(&composition)));
        HR(composition->CreateTargetForHwnd(window, TRUE, &target));
        HR(composition->CreateVisual(&visual));
        HR(visual->SetContent(swap.Get()));
        // Leave the visual detached until a complete image has been presented.
    }

    void show(bool value) {
        if (value == bool(visible.load())) return;
        if (useIntel) intel.show(value);
        else {
            HR(target->SetRoot(value ? visual.Get() : nullptr));
            HR(composition->Commit());
        }
        visible = int(value);
    }

    void waitFor(ID3D12Fence* fence, UINT64 value) {
        auto current = fence->GetCompletedValue();
        if (current < value) {
            HR(fence->SetEventOnCompletion(value, event.value));
            if (WaitForSingleObject(event.value, 1500) != WAIT_OBJECT_0)
                throw std::runtime_error("Frame generation GPU wait timed out");
        }
        if (fence->GetCompletedValue() == UINT64_MAX) HR(device->GetDeviceRemovedReason());
    }

    void transition(ID3D12Resource* res, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition = {res, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
        commands->ResourceBarrier(1, &b);
    }

    void begin(Batch& batch) {
        commands = batch.list.Get();
        HR(batch.allocator->Reset());
        HR(commands->Reset(batch.allocator.Get(), nullptr));
    }
    void execute() {
        HR(commands->Close());
        ID3D12CommandList* lists[] = {commands};
        queue->ExecuteCommandLists(1, lists);
        HR(queue->Signal(finished.Get(), completed+1));
        ++completed;
    }

    // Borrow only the currently bound target. Never cache Unity swap-chain
    // buffers across frames (that would prevent ResizeBuffers).
    ComPtr<ID3D11Texture2D> currentDisplay() {
        ComPtr<ID3D11RenderTargetView> view;
        unity->OMGetRenderTargets(1, &view, nullptr);
        if (!view) return {};
        ComPtr<ID3D11Resource> resource;
        view->GetResource(&resource);
        ComPtr<ID3D11Texture2D> tex;
        if (!resource || FAILED(resource.As(&tex))) return {};
        D3D11_TEXTURE2D_DESC d{};
        tex->GetDesc(&d);
        if (d.Width != w || d.Height != h || d.MipLevels != 1 ||
            d.ArraySize != 1 || d.SampleDesc.Count != 1) return {};
        if (d.Format != colorFormat && d.Format != DXGI_FORMAT_R8G8B8A8_UNORM_SRGB &&
            d.Format != DXGI_FORMAT_R8G8B8A8_TYPELESS) return {};
        for (const auto& source : sources) if (tex.Get() == source.Get()) return {};
        return tex;
    }

    // Before attaching a visual, reject a blank source. Sample three scanlines
    // only during startup/reacquisition. A failed copy must not cover the game.
    bool hasDetail(Slot& slot) {
        auto color = slot.images[0].resource.Get();
        const UINT pitch = (w * 4 + 511u) & ~511u;
        if (!preview) {
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_READBACK;
            heap.CreationNodeMask = heap.VisibleNodeMask = 1;
            D3D12_RESOURCE_DESC d{};
            d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            d.Width = pitch * 3;
            d.Height = d.DepthOrArraySize = d.MipLevels = d.SampleDesc.Count = 1;
            d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            HR(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d,
                D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&preview)));
        }
        D3D12_TEXTURE_COPY_LOCATION from{}, to{};
        from.pResource = color;
        from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        to.pResource = preview.Get();
        to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        to.PlacedFootprint.Footprint = {colorFormat,w,1,1,pitch};
        begin(slot.batches[0]);
        transition(color, common, copySrc);
        for (UINT i = 0; i < 3; ++i) {
            UINT y = h * (i+1) / 4;
            D3D12_BOX region{0,y,0,w,y+1,1};
            to.PlacedFootprint.Offset = i * pitch;
            commands->CopyTextureRegion(&to,0,0,0,&from,&region);
        }
        transition(color, copySrc, common);
        execute();
        waitFor(finished.Get(), completed);
        void* ptr{};
        D3D12_RANGE read{0,3ull*pitch}, written{};
        HR(preview->Map(0, &read, &ptr));
        auto pixels = static_cast<const UINT*>(ptr);
        bool varied = false;
        for (UINT i = 0; i < 3 && !varied; ++i)
            for (UINT x = 0; x < w; x += 8)
                if ((pixels[0] ^ pixels[i*pitch/4+x]) & 0xffffff) { varied = true; break; }
        preview->Unmap(0, &written);
        return varied;
    }

    void interpolate(Slot& slot, bool reset, int index, int count) {
        auto& f = slot.frame;
        auto& images = slot.images;
        auto input = [&](int i) { return ffxApiGetResourceDX12(images[i].resource.Get()); };
        begin(slot.batches[0]);
        for (auto& img : images) if (img.resource) transition(img.resource.Get(), common, readState);
        transition(output.resource.Get(), common, writeState);
        if (useNvidia) {
            if (index == 1) nvidia.prepare(f, reset, count);
            // Frame Warp composites the current HUD only after reprojection.
            auto scene = images[3].resource.Get();
            nvidia.evaluate(commands, warp ? scene : images[0].resource.Get(), images[1].resource.Get(),
                images[2].resource.Get(), warp ? nullptr : scene, output.resource.Get(), index);
        } else {
            interpolateFsr(f, input, reset, bool(images[3].resource));
        }
        for (auto& img : images) if (img.resource) transition(img.resource.Get(), readState, common);
        transition(output.resource.Get(), writeState, common);
        // Keep the list open for the copy to the swap chain.
    }

    void interpolateFsr(const Frame& f, auto input, bool reset, bool hasScene) {
        ffxConfigureDescFrameGeneration cfg{};
        cfg.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION;
        cfg.frameID = frameId;
        cfg.flags = FFX_FRAMEGENERATION_FLAG_NO_SWAPCHAIN_CONTEXT_NOTIFY;
        cfg.frameGenerationEnabled = true;
        cfg.generationRect = {0,0,static_cast<int>(w),static_cast<int>(h)};
        if (hasScene) cfg.HUDLessColor = input(3);
        AMD(configure(&context, &cfg.header));

        ffxDispatchDescFrameGenerationPrepareCameraInfo cam{};
        cam.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_CAMERAINFO;
        std::copy_n(f.position, 3, cam.cameraPosition);
        std::copy_n(f.forward, 3, cam.cameraForward);
        std::copy_n(f.right, 3, cam.cameraRight);
        std::copy_n(f.up, 3, cam.cameraUp);
        ffxDispatchDescFrameGenerationPrepare prep{};
        prep.header = {FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE, &cam.header};
        prep.frameID = frameId;
        prep.commandList = commands;
        prep.renderSize = {rw, rh};
        prep.jitterOffset = {f.jitterX, f.jitterY};
        prep.motionVectorScale = {f.scaleX, f.scaleY};
        prep.frameTimeDelta = f.dtMs;
        prep.cameraNear = f.nearZ; prep.cameraFar = f.farZ;
        prep.cameraFovAngleVertical = f.verticalFov;
        prep.viewSpaceToMetersFactor = 1.f;
        prep.depth = input(1); prep.motionVectors = input(2);
        AMD(dispatch(&context, &prep.header));

        ffxDispatchDescFrameGeneration gen{};
        gen.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION;
        gen.frameID = frameId++;
        gen.commandList = commands;
        gen.presentColor = input(0);
        gen.outputs[0] = ffxApiGetResourceDX12(output.resource.Get(), FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
        gen.numGeneratedFrames = 1;
        gen.reset = reset;
        gen.backbufferTransferFunction = FFX_API_BACKBUFFER_TRANSFER_FUNCTION_SRGB;
        gen.minMaxLuminance[1] = 100.f;
        gen.generationRect = cfg.generationRect;
        AMD(dispatch(&context, &gen.header));
    }

    void copyToBackBuffer(ID3D12Resource* image) {
        ComPtr<ID3D12Resource> dest;
        if (display11.device) dest = display11.surface.resource;
        else HR(swap->GetBuffer(swap->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&dest)));
        transition(image, common, copySrc);
        transition(dest.Get(), common, D3D12_RESOURCE_STATE_COPY_DEST);
        commands->CopyResource(dest.Get(), image);
        transition(dest.Get(), D3D12_RESOURCE_STATE_COPY_DEST, common);
        transition(image, copySrc, common);
        execute();
        if (display11.device) display11.copy(queue.Get(), swap.Get());
    }

    // Match distinct frame IDs reported by DXGI to our own accepted presents.
    // Sampling can miss refreshes. Never infer display from Present success.
    void sampleDisplay() {
        DXGI_FRAME_STATISTICS info{};
        if (swap->GetFrameStatistics(&info) != S_OK || !info.PresentCount ||
            info.PresentCount == lastObserved) return;
        lastObserved = info.PresentCount;
        auto& sample = submitted[lastObserved % submitted.size()];
        if (sample.number != lastObserved) return;
        ++observed;
        if (sample.midpoint) ++midpoints;
    }

    void present(bool interpolated, const FrameTimes& times = {}) {
        auto hr = swap->Present(0, DXGI_PRESENT_DO_NOT_WAIT);
        const auto returned = Clock::now();
        // Consume the deadline even on a busy buffer. Never include the
        // subsequent display queries or timing aggregation in the next gap.
        nextPresent = PresentDeadline::advance(nextPresent, returned, spacing);
        if (hr == S_OK) {
            timing.accepted(interpolated, returned, times);
            UINT number{};
            if (swap->GetLastPresentCount(&number) == S_OK)
                submitted[number % submitted.size()] = {number, interpolated};
        }
        // A fast compositor can already report this present. Register its
        // ID first and still sample the preceding frame when Present fails.
        sampleDisplay();
        if (hr == DXGI_ERROR_WAS_STILL_DRAWING) {
            ++dropped;
            // A transient busy buffer should leave the preceding frame on
            // screen. Detaching the visual exposes Unity for one frame and
            // forces a synchronous image check on the next capture.
            if (!interpolated && ++missedOriginals >= 2) show(false);
            return;
        }
        HR(hr);
        if (hr != S_OK) { show(false); return; }
        if (interpolated) ++extra;
        else { missedOriginals = 0; show(true); ++real; }
    }

    // Absolute deadlines keep a burst from replacing a midpoint immediately.
    // The timer is local to this worker and never changes system timer resolution.
    Clock::time_point nextPresent{};
    Clock::duration spacing{};
    float intervalMs{};
    bool pace(Clock::duration lead = {}) {
        const auto deadline = nextPresent - lead;
        // Only the final submission gets a short precise wait. Preparing a
        // warp uses the timer alone, so the guard is paid once per output.
        const auto guard = lead == Clock::duration{} ? PresentDeadline::guard(spacing) : Clock::duration{};
        for (;;) {
            const auto remaining = deadline - guard - Clock::now();
            if (remaining <= Clock::duration{}) break;
            LARGE_INTEGER due{};
            due.QuadPart = -(std::chrono::duration_cast<std::chrono::nanoseconds>(remaining).count()/100 + 1);
            if (!SetWaitableTimer(timer.value, &due, 0, nullptr, nullptr, FALSE))
                throw std::runtime_error("Cannot arm frame timer");
            HANDLE waits[] = {interrupt.value, timer.value};
            auto result = WaitForMultipleObjects(2, waits, FALSE, 100);
            if (result == WAIT_OBJECT_0) return false;
            if (result != WAIT_OBJECT_0+1) throw std::runtime_error("Frame timer wait failed");
        }
        for (unsigned i = 0; Clock::now() < deadline; ++i) {
            if ((i & 31u) == 0 && WaitForSingleObject(interrupt.value, 0) != WAIT_TIMEOUT) return false;
            YieldProcessor();
        }
        return WaitForSingleObject(interrupt.value, 0) == WAIT_TIMEOUT;
    }

    // Reserve time to record the warp/composite on the worker before the
    // submission deadline. The final wait remains interruptible.
    bool paceWarp() {
        return pace(std::min(spacing/5, Clock::duration(1ms)));
    }

    void presentIntel(Slot& slot, bool cut) {
        // The Intel proxy generates and paces its own frames in Present. Submit
        // exactly one original per capture and count only reported submissions.
        begin(slot.batches[0]);
        intel.constants(slot.presentId, slot.frame, cut);
        auto tag = [&](int i, xefg_swapchain_resource_type_t type) {
            auto res = slot.images[i].resource.Get();
            transition(res, common, readState);
            intel.tag(slot.presentId, commands, res, type);
            transition(res, readState, common);
        };
        tag(1, XEFG_SWAPCHAIN_RES_DEPTH);
        tag(2, XEFG_SWAPCHAIN_RES_MOTION_VECTOR);
        if (slot.images[3].resource) tag(3, XEFG_SWAPCHAIN_RES_HUDLESS_COLOR);
        copyToBackBuffer(slot.images[0].resource.Get());
        UINT count = intel.present(slot.presentId, swap.Get(), cut);
        if (!count) { ++dropped; show(false); return; }
        extra += count - 1;
        generated += count - 1;
        show(true);
        ++real;
    }

    void copyWarped(Slot& slot, int index, int count, bool cut) {
        auto image = warp->prepare(commands, slot, output.resource.Get(), index, count, cut,
            [this](auto res, auto before, auto after) { transition(res, before, after); });
#ifdef NFG_VERIFY_PIXELS
        pixels.record(device.Get(), commands, image, w, h);
#endif
        copyToBackBuffer(image);
#ifdef NFG_VERIFY_PIXELS
        waitFor(finished.Get(), completed);
        pixels.verifyWarp(index, count, real, h, dynamicMaximum ? DynamicDLSS : useNvidia ? multiplier : WarpOnly);
#endif
    }

    void process(Slot& slot, UINT64& previous) {
        slot.times.started = Clock::now();
        HR(queue->Wait(ready.Get(), slot.ticket));
        if (!visible && !hasDetail(slot)) {
            ++dropped;
            return;
        }
        bool cut = !previous || previous+1 != slot.ticket || slot.frame.reset || !visible;
        previous = slot.ticket;
        if (useIntel) { presentIntel(slot, cut); return; }
        const float dt = std::clamp(slot.frame.dtMs, 2.f, 100.f);
        int count = multiplier;
        bool submitExtras = !cut;
        float spacingMs;
        auto previousDeadline = nextPresent;
        const float waitedMs = float(FrameTimes::ms(slot.times.queued, slot.times.started));
        if (dynamicMaximum) {
            const auto plan = controller.next(dt, slot.frame.targetFps, dynamicMaximum, cut, waitedMs);
            slot.cameraPhase = plan.evaluate ? std::optional<float>(plan.cameraPhase) : std::nullopt;
            targetFps = slot.frame.targetFps;
            currentMultiplier = plan.multiplier;
            cut = plan.reset;
            submitExtras = !cut && plan.multiplier > 1;
            // NGX has no zero-intermediate evaluation. On a single 1x interval
            // inside a fractional sequence, advance history without presenting it.
            count = plan.evaluate ? std::max(plan.multiplier, 2) : 1;
            spacingMs = plan.spacingMs;
            nextPresent -= spacing;
        } else {
            // A hitch has already delayed this capture. Don't stretch the
            // next several pairs by feeding its whole duration into the EMA.
            if (cut) intervalMs = dt;
            else intervalMs += (std::min(dt, intervalMs*1.5f) - intervalMs)*.2f;
            spacingMs = queuePacing.spacing(intervalMs / multiplier, submitExtras ? count : 1, waitedMs);
        }
        spacing = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double,std::milli>(spacingMs));
        // Reset interpolation history on cuts, but keep the preceding
        // present's deadline when the output is already visible.
        if (cut) nextPresent = visible ? std::max(Clock::now(), previousDeadline) : Clock::now();
        else if (dynamicMaximum) nextPresent += spacing;
        auto original = slot.images[0].resource.Get();
        // NGX consumes a complete sequence of 1-based evaluations per input.
        // On a cut update its history, but present only the real frame.
        for (int index = 1; index < count; ++index) {
            interpolate(slot, cut, index, count);
#ifdef NFG_VERIFY_PIXELS
            if (submitExtras && !warp) pixels.record(device.Get(), commands, output.resource.Get(), w, h);
#endif
            if (!submitExtras || warp) execute();
            else copyToBackBuffer(output.resource.Get());
            ++generated;
            // Protect the shared output and batch 0 allocator before reusing them.
            waitFor(finished.Get(), completed);
            if (!submitExtras) continue;
#ifdef NFG_VERIFY_PIXELS
            if (!warp) pixels.verify(index, count, dynamicMaximum || bool(slot.images[3].resource), real);
#endif
            if (warp) {
                if (!paceWarp()) return;
                begin(slot.batches[0]);
                copyWarped(slot, index, count, cut);
            }
            if (!pace()) return;
            present(true);
            // Like originals, submit the present as soon as the copy is
            // queued. Only reuse of batch 0 requires CPU-side completion.
            if (warp && index+1 < count) waitFor(finished.Get(), completed);
        }
        if (warp) {
            // Wait only for the existing capture and pacing deadline. A
            // standalone session follows the source with no extra timer.
            if (count == 1) waitFor(ready.Get(), slot.ticket);
            if (useNvidia && !paceWarp()) return;
            if (WaitForSingleObject(interrupt.value,0) != WAIT_TIMEOUT) return;
            begin(slot.batches[1]);
            int outputs = submitExtras ? count : 1;
            copyWarped(slot, outputs, outputs, cut);
            if (useNvidia && !pace()) return;
        } else {
            begin(slot.batches[1]);
            copyToBackBuffer(original);
            if (!pace()) return;
        }
        present(false, slot.times);
    }

    Slot* pop() {
        auto result = head;
        head = std::exchange(tail, nullptr);
        return result;
    }

    void run() noexcept {
        // Frame Warp with DLSS-G wakes twice per output. At 180 Hz a
        // descheduled worker can miss several frames despite an idle GPU.
        // Only boost this session's dedicated worker. Failure is benign
        // and the host's render and simulation threads keep their priorities.
        if (warp && useNvidia && GetPriorityClass(GetCurrentProcess()) != REALTIME_PRIORITY_CLASS)
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
        try {
            UINT64 previous = 0;
            for (;;) {
                Slot* slot = nullptr;
                {
                    std::unique_lock guard(lock);
                    wake.wait_for(guard, 125ms, [&]{ return quitting || hideRequested || head; });
                    if (quitting) break;
                    if (std::exchange(hideRequested, false)) ResetEvent(interrupt.value);
                    else slot = pop();
                }
                if (!slot) {
                    show(false);
                    timing.reset();
                    previous = 0;
                    continue;
                }
                process(*slot, previous);
                std::lock_guard guard(lock);
                slot->retire = completed;
                slot->busy = false;
            }
        } catch (const std::exception& e) {
            fail(e.what());
        } catch (...) { fail("Unexpected failure in presentation worker"); }
        if (useIntel) {
            try { show(false); } catch (const std::exception& e) { fail(e.what()); }
        } else {
            target->SetRoot(nullptr);
            composition->Commit();
        }
        visible = 0;
        try {
            if (useIntel || display11.device) {
                // Drain proxy interpolation or the last D3D11 transfer before teardown.
                HR(queue->Signal(finished.Get(), completed+1));
                ++completed;
            }
            if (completed) waitFor(finished.Get(), completed);
        }
        catch (const std::exception& e) { fail(e.what()); }
    }

public:
    int id{};
    bool presentsOn11() const { return display11.device != nullptr; }
    void start(HMODULE runtime, int mode, HWND host, ID3D11Texture2D* color, ID3D11Texture2D* depth,
               ID3D11Texture2D* motion, ID3D11Texture2D* scene, HMODULE latency, HMODULE warpModule) {
        DWORD process{};
        GetWindowThreadProcessId(host, &process);
        if (mode < 1 || mode > WarpOnly || (mode == WarpOnly && !warpModule))
            throw std::runtime_error("Invalid frame generation mode");
        useIntel = mode >= FirstXeSS && mode <= LastXeSS;
        useNvidia = (mode >= 2 && mode <= MaxMultiplier) || mode == DynamicDLSS;
        multiplier = useIntel ? mode - FirstXeSS + 2 : useNvidia && mode != DynamicDLSS ? mode : 2;
        if (warpModule && ((!useNvidia && mode != WarpOnly) || !scene))
            throw std::runtime_error("Frame Warp requires separate HUD and compatible NVIDIA output");
        if (mode == WarpOnly) multiplier = 1;
        if (!color || !depth || !motion || (!runtime && mode != WarpOnly) || process != GetCurrentProcessId())
            throw std::runtime_error("Invalid game window or missing input texture");
        window = host;
        sources[0] = color; sources[1] = depth; sources[2] = motion; sources[3] = scene;
        ComPtr<ID3D11Device> base;
        color->GetDevice(&base);
        ComPtr<ID3D11Device5> dev;
        HR(base.As(&dev));
        ComPtr<ID3D11DeviceContext> ctx;
        base->GetImmediateContext(&ctx);
        HR(ctx.As(&unity));
        ComPtr<IDXGIDevice> dxgi;
        HR(base.As(&dxgi));
        ComPtr<IDXGIAdapter> adapter;
        HR(dxgi->GetAdapter(&adapter));
        check(createDevice(adapter.Get(), device, mode != 1), "D3D12CreateDevice (FL 12_0)");
        D3D12_COMMAND_QUEUE_DESC q{};
        HR(device->CreateCommandQueue(&q, IID_PPV_ARGS(&queue)));
        for (auto& slot : slots) for (auto& batch : slot.batches) {
            HR(device->CreateCommandAllocator(q.Type, IID_PPV_ARGS(&batch.allocator)));
            HR(device->CreateCommandList(0, q.Type, batch.allocator.Get(), nullptr, IID_PPV_ARGS(&batch.list)));
            HR(batch.list->Close());
        }
        HR(device->CreateFence(0, D3D12_FENCE_FLAG_SHARED, IID_PPV_ARGS(&ready)));
        HR(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&finished)));
        Handle handle;
        HR(device->CreateSharedHandle(ready.Get(), nullptr, GENERIC_ALL, nullptr, &handle.value));
        HR(dev->OpenSharedFence(handle.value, IID_PPV_ARGS(&signaller)));
        event.value = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!event.value) throw std::runtime_error("Cannot create GPU completion event");
        interrupt.value = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        timer.value = CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
        if (!timer.value) timer.value = CreateWaitableTimerW(nullptr,FALSE,nullptr);
        if (!timer.value || !interrupt.value) throw std::runtime_error("Cannot create frame timer");

        const DXGI_FORMAT formats[] = {colorFormat, DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R16G16_FLOAT, colorFormat};
        const DXGI_FORMAT typeless[] = {DXGI_FORMAT_R8G8B8A8_TYPELESS, DXGI_FORMAT_R32_TYPELESS,
            DXGI_FORMAT_R16G16_TYPELESS, DXGI_FORMAT_R8G8B8A8_TYPELESS};
        for (int i = 0; i < 4; ++i) {
            if (!sources[i]) continue;
            D3D11_TEXTURE2D_DESC t{};
            sources[i]->GetDesc(&t);
            ComPtr<ID3D11Device> owner;
            sources[i]->GetDevice(&owner);
            if (owner.Get() != base.Get() || t.SampleDesc.Count != 1 || t.ArraySize != 1 || t.MipLevels != 1)
                throw std::runtime_error("Invalid capture texture type");
            if (t.Format != formats[i] && t.Format != typeless[i] &&
                 !(formats[i] == colorFormat && t.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB))
                throw std::runtime_error("Unsupported capture format " + std::to_string(t.Format));
            if (i == 0) { w = t.Width; h = t.Height; }
            if (i == 1) { rw = t.Width; rh = t.Height; }
            if ((i == 2 && (t.Width != rw || t.Height != rh)) ||
                (i == 3 && (t.Width != w || t.Height != h)) || t.Width < 128 || t.Height < 128 ||
                t.Width > 8192 || t.Height > 8192) throw std::runtime_error("Invalid capture dimensions");
            for (auto& slot : slots) slot.images[i].create(device.Get(), t.Width, t.Height, formats[i], dev.Get());
        }
        if (useIntel) {
            if (intel.initialize(runtime, latency, device.Get(), w, h, scene != nullptr) < multiplier)
                throw std::runtime_error("Selected Intel mode is unavailable on the game's GPU");
        } else if (mode != WarpOnly) output.create(device.Get(), w, h, colorFormat, nullptr);
        setupPresentation(adapter.Get());

        if (useNvidia || warpModule) {
            int maximum = nvidia.initialize(useNvidia ? runtime : nullptr, device.Get(), warpModule);
            if (maximum < (mode == DynamicDLSS ? 3 : multiplier))
                throw std::runtime_error("Selected NVIDIA mode is unavailable on the game's GPU");
            if (mode == DynamicDLSS) dynamicMaximum = maximum;
            begin(slots[0].batches[0]);
            if (useNvidia) nvidia.create(commands, w, h, rw, rh);
            if (warpModule) {
                warp = std::make_unique<FrameWarp>();
                warp->create(nvidia, adapter.Get(), device.Get(), commands, w, h, slots, output.resource.Get());
            }
            execute();
            waitFor(finished.Get(), completed);
        } else if (!useIntel) {
            initializeFsr(runtime);
        }
        worker = std::thread([this]{ run(); });
    }

    void initializeFsr(HMODULE amd) {
        auto create = reinterpret_cast<PfnFfxCreateContext>(GetProcAddress(amd, "ffxCreateContext"));
        configure = reinterpret_cast<PfnFfxConfigure>(GetProcAddress(amd, "ffxConfigure"));
        dispatch = reinterpret_cast<PfnFfxDispatch>(GetProcAddress(amd, "ffxDispatch"));
        destroy = reinterpret_cast<PfnFfxDestroyContext>(GetProcAddress(amd, "ffxDestroyContext"));
        if (!create || !configure || !dispatch || !destroy) throw std::runtime_error("Missing FidelityFX entry point");
        backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
        backend.device = device.Get();
        desc.header = {FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION, &backend.header};
        desc.displaySize = {w, h};
        desc.maxRenderSize = {rw, rh};
        desc.flags = FFX_FRAMEGENERATION_ENABLE_DEPTH_INVERTED;
        desc.backBufferFormat = FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM;
        AMD(create(&context, &desc.header, nullptr));
    }

    void fail(const char* why) {
        std::lock_guard guard(lock);
        strncpy_s(error, why, _TRUNCATE);
        failed = 1;
        quitting = true;
        SetEvent(interrupt.value);
        wake.notify_one();
    }
    void readError(char* text, int capacity) {
        std::lock_guard guard(lock);
        strncpy_s(text, capacity, error, _TRUNCATE);
    }
    Stats stats() const { return {captures, dropped, generated, real, extra, visible, failed, requireCopy}; }
    TimingStatsV3 timingStats() { return timing.read(Clock::now()); }
    WarpStats warpStats() const { return warp ? warp->stats() : WarpStats{}; }
    void camera(int token, const float* view, bool confirmed, float nextMs) {
        if (warp) warp->publish(token, view, confirmed, nextMs);
    }
    // Main thread under gate. Recheck same-monitor mode changes too, even
    // when debug reporting is disabled.
    int monitorHz() {
        auto now = Clock::now();
        if (now >= nextRefreshCheck) {
            nextRefreshCheck = now + 1s;
            auto current = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
            refreshHz = 0;
            MONITORINFOEXW monitor{};
            monitor.cbSize = sizeof(monitor);
            DEVMODEW mode{};
            mode.dmSize = sizeof(mode);
            if (GetMonitorInfoW(current, &monitor) &&
                EnumDisplaySettingsW(monitor.szDevice, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1)
                refreshHz = static_cast<int>(mode.dmDisplayFrequency);
        }
        return refreshHz;
    }

    DisplayStats display() {
        return {monitorHz(), observed, midpoints, targetFps, currentMultiplier};
    }

    // XeLL IDs stay with their captured textures, even when the worker drops a frame.
    void simulation(bool begin) {
        if (!useIntel || failed) return;
        if (begin) {
            intel.simulation(++simulationId, true);
            simulating = true;
            submittedFrame = false;
        } else if (simulating) {
            intel.simulation(simulationId, false);
            simulating = false;
        }
    }

    // Called by Unity's main thread. No Unity GPU commands run here.
    void stage(int token, Frame frame, FrameTimes times) {
        if (dynamicMaximum) {
            if (frame.targetFps <= 0) frame.targetFps = monitorHz();
            if (frame.targetFps <= 0) frame.targetFps = 60;
            frame.targetFps = std::min(1000, frame.targetFps);
        }
        if (useIntel) {
            if (submittedFrame) simulation(true);
            simulation(false);
            submittedFrame = true;
        }
        std::lock_guard guard(lock);
        pending[token % pending.size()] = {token, frame, simulationId, times};
    }

    void pause() {
        std::lock_guard guard(lock);
        submittedFrame = true;
        simulating = false;
        for (auto& p : pending) p.id = 0;
        captured = false;
        while (head) { pop()->busy = false; ++dropped; }
        hideRequested = true;
        SetEvent(interrupt.value);
        wake.notify_one();
    }

    // Session and frame IDs come from the same sequence. The positive session
    // ID marks attachment, -id marks camera inputs and frame tokens follow UI.
    void render(int token) {
        std::lock_guard guard(lock);
        if (quitting) return;
        if (token == id) { captured = false; return; }
        if (token == -id) { captured = true; return; }
        if (token <= 0) return;
        auto& packet = pending[token % pending.size()];
        if (packet.id != token) return;
        packet.id = 0;
        if (!std::exchange(captured, false)) { ++dropped; ++sequence; return; }
        // The fallback texture is valid only when this frame's command buffer
        // has explicitly copied into it. Old queued tokens cannot opt into it.
        ComPtr<ID3D11Texture2D> finalImage = packet.frame.copied ? sources[0] : currentDisplay();
        if (!finalImage) { requireCopy = 1; ++dropped; ++sequence; return; }
        const auto done = finished->GetCompletedValue();
        if (done == UINT64_MAX) HR(device->GetDeviceRemovedReason());
        Slot* available = nullptr;
        for (auto& s : slots)
            if (!s.busy && s.retire <= done) { available = &s; break; }
        if (tail || (!available && head)) {
            // Overload: only replace an unsubmitted capture. D3D11 writes to
            // this slot are ordered on Unity's single immediate context.
            available = pop();
            ++dropped;
        }
        if (!available) { ++dropped; ++sequence; return; }
        auto& slot = *available;
        unity->CopyResource(slot.images[0].shared.Get(), finalImage.Get());
        for (int i = 1; i < 4; ++i) if (sources[i])
            unity->CopyResource(slot.images[i].shared.Get(), sources[i].Get());
        slot.frame = packet.frame;
        slot.times = packet.times;
        slot.token = token;
        slot.presentId = packet.presentId;
        slot.ticket = ++sequence;
        HR(unity->Signal(signaller.Get(), slot.ticket));
        unity->Flush();
        slot.times.queued = Clock::now();
        (head ? tail : head) = &slot;
        slot.busy = true;
        ++captures;
        wake.notify_one();
    }

    ~Session() {
        {
            std::lock_guard guard(lock);
            quitting = true;
            if (interrupt.value) SetEvent(interrupt.value);
            wake.notify_one();
        }
        if (worker.joinable()) worker.join();
        if (context) destroy(&context, nullptr);
    }
};

// Unity can still deliver old events after a camera change. Tokens are unique
// across sessions and native code never dereferences queued managed pointers.
std::mutex gate;
std::unique_ptr<Session> live;
char startError[512]{};
int token{};
int nextToken() { return token = token == INT_MAX ? 1 : token + 1; }
}

// Query once when constructing the settings list. Recheck on Unity's actual
// adapter when starting a session, including on hybrid GPU systems.
static int probeAdapter(unsigned vendorId, unsigned deviceId, auto probe) {
    std::lock_guard guard(gate);
    if (live) return 0;
    try {
        ComPtr<IDXGIFactory1> factory;
        HR(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
        for (UINT i = 0;; ++i) {
            ComPtr<IDXGIAdapter1> adapter;
            auto hr = factory->EnumAdapters1(i, &adapter);
            if (hr == DXGI_ERROR_NOT_FOUND) break;
            HR(hr);
            DXGI_ADAPTER_DESC1 desc{};
            HR(adapter->GetDesc1(&desc));
            if (desc.VendorId != vendorId || desc.DeviceId != deviceId) continue;
            ComPtr<ID3D12Device> gpu;
            hr = createDevice(adapter.Get(), gpu, true);
            if (hr == DXGI_ERROR_UNSUPPORTED) return 0;
            check(hr, "D3D12CreateDevice (FL 12_0)");
            return probe(gpu.Get());
        }
        return 0;
    } catch (const std::exception& e) { strncpy_s(startError, e.what(), _TRUNCATE); }
    catch (...) { strcpy_s(startError, "GPU capability query failed"); }
    return -1;
}

NFG int NfgInvalidRedist() {
    std::lock_guard guard(gate);
    return invalidRedist;
}

NFG int NfgD3D11Output() {
    std::lock_guard guard(gate);
    return live && live->presentsOn11();
}

NFG int NfgNvidiaMax(HMODULE runtime, unsigned deviceId) {
    if (!runtime) return 0;
    return probeAdapter(0x10de, deviceId, [&](ID3D12Device* gpu) {
        Nvidia probe;
        return probe.initialize(runtime, gpu);
    });
}

NFG int NfgIntelMax(HMODULE runtime, HMODULE latency, unsigned vendorId, unsigned deviceId) {
    if (!runtime || !latency) return 0;
    return probeAdapter(vendorId, deviceId, [&](ID3D12Device* gpu) {
        Intel probe;
        return probe.initialize(runtime, latency, gpu, 1920, 1080, true);
    });
}

NFG int NfgStartV4(HMODULE runtime, int mode, HWND window, ID3D11Texture2D* color, ID3D11Texture2D* depth,
                 ID3D11Texture2D* motion, ID3D11Texture2D* scene, HMODULE latency) {
    return NfgStartV5(runtime, mode, window, color, depth, motion, scene, latency, nullptr);
}
NFG int NfgStartV5(HMODULE runtime, int mode, HWND window, ID3D11Texture2D* color, ID3D11Texture2D* depth,
                 ID3D11Texture2D* motion, ID3D11Texture2D* scene, HMODULE latency, HMODULE warp) {
    std::lock_guard guard(gate);
    if (live) return 0;
    try {
        auto s = std::make_unique<Session>();
        s->id = nextToken();
        s->start(runtime, mode, window, color, depth, motion, scene, latency, warp);
        live = std::move(s);
        return live->id;
    } catch (const std::exception& e) { strncpy_s(startError, e.what(), _TRUNCATE); }
    catch (...) { strcpy_s(startError, "Unexpected graphics initialization failure"); }
    return 0;
}
NFG void NfgLateCamera(int session, int sourceToken, const float* view) {
    NfgLateCameraV2(session, sourceToken, view, 1);
}
NFG void NfgLateCameraV2(int session, int sourceToken, const float* view, int confirmed) {
    NfgLateCameraV3(session, sourceToken, view, confirmed, 0);
}
NFG void NfgLateCameraV3(int session, int sourceToken, const float* view, int confirmed, float nextMs) {
    std::lock_guard guard(gate);
    if (live && live->id == session) live->camera(sourceToken, view, confirmed != 0, nextMs);
}
NFG WarpStats NfgWarpStats() {
    std::lock_guard guard(gate);
    return live ? live->warpStats() : WarpStats{};
}
NFG void NfgSimulation(int session, int begin) {
    std::lock_guard guard(gate);
    if (!live || live->id != session) return;
    try { live->simulation(begin != 0); }
    catch (const std::exception& e) { live->fail(e.what()); }
}
NFG int NfgFrameV2(int session, const Frame* frame) {
    return NfgFrameV3(session, frame, -1.f);
}
NFG int NfgFrameV3(int session, const Frame* frame, float inputAgeMs) {
    // Transfer elapsed time, not absolute timestamps between managed and
    // native clocks. Keep the marker on the packet even if other frames queue.
    FrameTimes times{};
    times.submitted = Clock::now();
    if (inputAgeMs >= 0 && inputAgeMs < 60000)
        times.input = times.submitted - std::chrono::duration_cast<Clock::duration>(
            std::chrono::duration<double,std::milli>(inputAgeMs));
    std::lock_guard guard(gate);
    if (!live || live->id != session || !frame) return 0;
    int id = nextToken();
    try { live->stage(id, *frame, times); }
    catch (const std::exception& e) { live->fail(e.what()); return 0; }
    return id;
}
NFG void NfgPause(int session) {
    std::lock_guard guard(gate);
    if (live && live->id == session) live->pause();
}
NFG void __stdcall NfgRender(int eventId) {
    std::lock_guard guard(gate);
    if (!live) return;
    try { live->render(eventId); }
    catch (const std::exception& e) { live->fail(e.what()); }
    catch (...) { live->fail("Render callback failed"); }
}
NFG void NfgStop() {
    std::unique_ptr<Session> stop;
    { std::lock_guard guard(gate); stop.swap(live); }
}
NFG Stats NfgStats() {
    std::lock_guard guard(gate);
    return live ? live->stats() : Stats{};
}
NFG TimingStats NfgTiming() {
    return NfgTimingV2().frames;
}
NFG TimingStatsV2 NfgTimingV2() {
    return NfgTimingV3().totals;
}
NFG TimingStatsV3 NfgTimingV3() {
    std::lock_guard guard(gate);
    return live ? live->timingStats() : TimingStatsV3{};
}
NFG DisplayStats NfgDisplayV2() {
    std::lock_guard guard(gate);
    return live ? live->display() : DisplayStats{};
}
NFG void NfgError(char* text, int capacity) {
    if (!text || capacity < 1) return;
    std::lock_guard guard(gate);
    if (live) live->readError(text, capacity);
    else strncpy_s(text, capacity, startError, _TRUNCATE);
}

#pragma once
#include <cmath>

#ifdef NFG_TEST_D3D11_OUTPUT
// Compare the actual D3D11 back buffer with the D3D12 producer's shared
// surface. The test scene has a bright square crossing the center scanline.
static void verifyTransfer(ID3D11Device* device, ID3D11DeviceContext* ctx,
                           ID3D11Texture2D* shared, ID3D11Texture2D* back) {
    D3D11_TEXTURE2D_DESC desc{};
    back->GetDesc(&desc);
    UINT y = desc.Height / 2;
    D3D11_BOX row{0,y,0,desc.Width,y+1,1};
    desc.Height = 2;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = desc.MiscFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
    if (FAILED(device->CreateTexture2D(&desc,nullptr,&staging)))
        throw std::runtime_error("Cannot allocate D3D11 transfer readback");
    ctx->CopySubresourceRegion(staging.Get(),0,0,0,0,shared,0,&row);
    ctx->CopySubresourceRegion(staging.Get(),0,0,1,0,back,0,&row);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped)))
        throw std::runtime_error("Cannot map D3D11 transfer readback");
    auto data = static_cast<const BYTE*>(mapped.pData);
    bool same = !memcmp(data,data+mapped.RowPitch,4*desc.Width);
    bool detail = false;
    for (UINT x=1; x<desc.Width; ++x) detail |= data[x*4] != data[0];
    ctx->Unmap(staging.Get(),0);
    if (!same || !detail) throw std::runtime_error("Blank or mismatched D3D11 back buffer");
    puts("PASS: D3D11 back buffer matches shared scanline.");
}
#endif

// Compiled only into the test DLL. Read the center row of the actual output
// created by the backend, before its presentation. Presenter.cpp moves a
// 129-pixel target 16 pixels per frame or 8 per subframe and cuts at input 6.
class PixelCheck {
    Microsoft::WRL::ComPtr<ID3D12Resource> row;
    UINT width{};
public:
    void record(ID3D12Device* device, ID3D12GraphicsCommandList* list, ID3D12Resource* image, UINT w, UINT h) {
        width = w;
        UINT pitch = (4*w + 255) & ~255u;
        if (!row) {
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_READBACK;
            heap.CreationNodeMask = heap.VisibleNodeMask = 1;
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width = pitch;
            desc.Height = desc.MipLevels = desc.DepthOrArraySize = desc.SampleDesc.Count = 1;
            desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            if (FAILED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&row))))
                throw std::runtime_error("Could not allocate readback");
        }
        D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
        src.pResource = image;
        src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dst.pResource = row.Get();
        dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst.PlacedFootprint.Footprint = {DXGI_FORMAT_R8G8B8A8_UNORM,w,1,1,pitch};
        D3D12_BOX box{0,h/2,0,w,h/2+1,1};
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition = {image,0,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE};
        list->ResourceBarrier(1,&barrier);
        list->CopyTextureRegion(&dst,0,0,0,&src,&box);
        std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);
        list->ResourceBarrier(1,&barrier);
    }
    void verify(int index, int multiplier, bool fixedStride, int frame) {
        // Dynamic can submit a different number of intermediates every pair.
        const double offset = (fixedStride ? 16.0 : 8.0 * multiplier) * (frame % 6 - 1 + double(index)/multiplier);
        const double expected = frame < 6 ? 368 + offset : 960 - offset;
        void* ptr{};
        if (FAILED(row->Map(0,nullptr,&ptr))) throw std::runtime_error("Pixel readback failed");
        int count = 0, sum = 0;
        for (UINT x=0;x<width;++x)
            if (static_cast<unsigned char*>(ptr)[x*4] >= 120) { ++count; sum += x; }
        D3D12_RANGE empty{};
        row->Unmap(0,&empty);
        const double center = count ? double(sum)/count : -1;
        const bool ok = std::abs(center-expected)<=1.5 && std::abs(count-129)<=6;
        printf("PIXEL %dx #%d: expected %.2f, measured %.2f, width %d %s\n",
            multiplier,index,expected,center,count,ok ? "PASS" : "FAIL");
        fflush(stdout);
        if (!ok) throw std::runtime_error("Wrong interpolated position or width");
    }
};

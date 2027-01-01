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
    void verifyNearPan(int index, int count, int step) {
        void* ptr{};
        if (FAILED(row->Map(0,nullptr,&ptr))) throw std::runtime_error("Pan readback failed");
        auto data=static_cast<const unsigned char*>(ptr);
        // Use blue-channel energy above the dark background, including
        // partially covered edge pixels for subpixel displacement checks.
        auto center=[&](int anchor) {
            double sum=0, mass=0;
            for (int dx=-40;dx<=40;++dx) {
                double weight=std::max(0,int(data[4*(anchor+dx)+2])-28);
                sum+=weight*dx;
                mass+=weight;
            }
            return mass>4000 ? sum/mass : -1000.;
        };
        int pass=step/8;
        bool reverse=pass==1;
        int direction=reverse ? -1 : 1;
        step%=8;
        int base=int(width/2)+(pass<2 ? 4*direction*step : 0);
        double distant=center(base-96), close=center(base+96);
        int hud=0;
        for (int dx=-12;dx<=12;++dx) {
            auto p=data+4*(int(width/4)+dx);
            if (p[1]>200 && p[0]<60 && p[2]<60) ++hud;
        }
        double weapon=center(3*width/4);
        D3D12_RANGE empty{};
        row->Unmap(0,&empty);
        // Check the measured centers against the uniform clock. The second
        // sequence alternates 2x/3x and pans in the opposite direction.
        double t=double(index)/count;
        double ratio=pass==4 ? 1. : pass==5 ? 2. : pass>=2 ? 1.8 : reverse ? 2.25 : 3.;
        auto end=[&](int n){ return n<=0 ? 0. : 4*((std::round(n*ratio)+.25)/ratio-n); };
        double expected=step==0 ? 0 : direction*(4*(t-1)+end(step-1)*(1-t)+end(step)*t);
        if (pass>=2) {
            auto position=[&](int n) {
                if (!n) return 0.;
                if (pass==4) return .5*n;
                const double travel=pass==3 ? -.25 : .5;
                // First nonzero count arrives on odd inputs, centering
                // the alternating staircase a quarter pixel ahead.
                return travel*(std::round(n*ratio)+.25)/ratio + (pass==3 ? 0. : .25);
            };
            expected=(1-t)*position(std::max(step-1,0))+t*position(step);
        }
        int outputs=step==0 ? 1 : int(std::round(step*ratio)-std::round((step-1)*ratio));
        printf("%s %d #%d/%d expected %+.2f far %+.2f near %+.2f weapon %+.2f HUD %d\n",
               pass<2 ? "PAN" : "FINE",step,index,count,expected,distant,close,weapon,hud);
        fflush(stdout);
        double tolerance=pass<2 ? .25 : .10;
        if (count!=outputs || hud!=25 || std::abs(weapon)>tolerance ||
            std::abs(close-distant)>tolerance || std::abs(close-expected)>tolerance || std::abs(distant-expected)>tolerance)
            throw std::runtime_error("Frame Warp moving walls, weapon or HUD displaced");
    }
    void verifyWarp(int index, int count, int frame, UINT height, int mode) {
        if (frame>=9 && mode!=DynamicDLSS)
            return verifyNearPan(index,count,(mode==WarpOnly ? 4 : 5)*8+frame-9);
        if (frame>=23) return verifyNearPan(index,count,frame-23);
        // A .012 radian yaw saturates at .006. Dynamic at integer 3x has
        // zero rounding error and reserves a quarter for phase correction.
        // Frame 3 has no matching pose. Hold until the original, then ease
        // back to neutral by frame 4. Cuts and invalidations reset at once.
        double t = double(index)/count;
        double peak = count == 3 ? .0045 : .006;
        double start = count == 1 ? .003 : peak*t;
        double missed = count == 3 ? .0025 : .003;
        double turn = frame == 1 ? start : frame == 2 ? peak :
                      frame == 3 ? (index == count ? missed : peak) :
                      frame == 4 ? missed*(1-t) : frame == 7 ? -start : 0;
        if (frame >= 9) {
            // The captured view stays still while the following pose
            // advances. Each endpoint takes the time-weighted share of
            // the following pose for a 2,3,2,3,2 sequence at 2.4x.
            auto end=[](int n) {
                return n<=0 || n==6 ? 0. : .25+.5*((std::round(n*2.4)+.25)/2.4-n);
            };
            int step=(frame-9)%7;
            if (step) turn=(frame<16 ? .004 : -.004)*(end(step-1)*(1-t)+end(step)*t);
        }
        double expected = width/2 + height*.5*std::tan(turn)/std::tan(1.05*.5);
        void* ptr{};
        if (FAILED(row->Map(0,nullptr,&ptr))) throw std::runtime_error("Warp readback failed");
        int n = 0, sum = 0, hud = 0, nearPixels = 0, leaked = 0;
        auto data = static_cast<unsigned char*>(ptr);
        for (UINT x=0; x<width; ++x) {
            if (data[4*x] >= 120) { ++n; sum += x; }
            if (data[4*x+1] >= 200 && data[4*x] < 60) hud += std::abs(int(x-width/4)) <= 12 ? 1 : -1;
            if (data[4*x+2] >= 180 && data[4*x] < 60) {
                int distance = std::abs(int(x)-int(3*width/4));
                if (distance <= 10) ++nearPixels;
                if (distance > 13) ++leaked;
            }
        }
        D3D12_RANGE empty{};
        row->Unmap(0,&empty);
        double center = n ? double(sum)/n : -1;
        printf("WARP %d #%d/%d expected %.2f measured %.2f HUD %d near %d leaked %d\n",
            frame,index,count,expected,center,hud,nearPixels,leaked);
        fflush(stdout);
        if (std::abs(center-expected) > 1.5 || std::abs(n-129)>5 || hud != 25 || nearPixels < 19 || leaked)
            throw std::runtime_error("Incorrect Frame Warp displacement, foreground or HUD");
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

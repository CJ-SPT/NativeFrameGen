#pragma once

// Continue at original 23. Test two 4px pans, then repeat at 100 FPS
// with alternating 1/0px increments and a -0.25px gradient pan.
static int checkNearPan(int id, Frame frame, ID3D11DeviceContext* ctx,
                        ID3D11Texture2D* color, ID3D11Texture2D* scene,
                        ID3D11Texture2D* depth, ID3D11Texture2D* motion, int pass = 0) {
    using namespace DirectX;
    D3D11_TEXTURE2D_DESC display{}, render{};
    color->GetDesc(&display);
    depth->GetDesc(&render);
    const UINT w=display.Width, h=display.Height, rw=render.Width, rh=render.Height;
    const int mid=int(w/2);
    // Passes 4 and 5 start immediately after the standard standalone
    // and fixed 2x checks. They share the alternating mouse pattern.
    const int first=pass>=4 ? 9 : 23+8*pass;
    const float scale=2.f*std::tan(.5f*frame.verticalFov)/h;
    auto offset=[&](int n) {
        return pass==0 ? 4.f*n : pass==1 ? -4.f*n : pass==3 ? -.25f*n : float((n+1)/2);
    };
    const auto flip=XMMatrixScaling(1,1,-1);
    // Fixed 2x also pans down. The vertical stripes are translation
    // invariant in Y, but reversing SSAA's motion-vector sign would pin the
    // near stripe to the wrong output and fail its horizontal displacement.
    const float slope=pass==5 ? .75f : 0.f;
    auto orientation=[&](int n) {
        return XMMatrixRotationY(std::atan(offset(n)*scale))*XMMatrixRotationX(std::atan(slope*offset(n)*scale));
    };
    frame.dtMs=1000.f/(pass==0 ? 60 : pass==1 ? 80 : 100);
    if (pass>=2) { frame.position[0]=1000; frame.position[1]=-17; frame.position[2]=800; }
    auto origin=XMMatrixTranslation(-frame.position[0],-frame.position[1],-frame.position[2]);
    frame.targetFps=180;
    TEST(NfgStats().realPresents==first);
    std::vector<UINT> rgba(w*h), velocity(rw*rh);
    std::vector<float> z(rw*rh);
    for (UINT x=0;x<rw;++x) {
        float screen=(x+.5f)*w/rw-.5f;
        bool weapon=std::abs(screen-3*w/4)<=20;
        bool wall=std::abs(screen-(mid+110))<=75;
        z[x]=weapon || wall ? .105f : .003f;
    }
    for (UINT y=1;y<rh;++y) {
        std::copy_n(z.data(),rw,z.data()+y*rw);
    }
    ctx->UpdateSubresource(depth,0,nullptr,z.data(),4*rw,0);
    for (int i=0;i<8;++i) {
        float delta=offset(i)-offset(i-1);
        UINT uv=PackedVector::XMConvertFloatToHalf(delta/w) |
            (UINT(PackedVector::XMConvertFloatToHalf(-slope*delta/h))<<16);
        for (UINT x=0;x<rw;++x)
            velocity[x]=std::abs((x+.5f)*w/rw-.5f-3*w/4)<=20 ? 0 : uv;
        for (UINT y=1;y<rh;++y) std::copy_n(velocity.data(),rw,velocity.data()+y*rw);
        ctx->UpdateSubresource(motion,0,nullptr,velocity.data(),4*rw,0);
        int center=mid+int(offset(i));
        std::fill_n(rgba.data(),w,0xff181818u);
        if (pass<2) {
            std::fill_n(rgba.data()+center-96-24,49,0xffe0e0e0u);
            std::fill_n(rgba.data()+center+96-24,49,0xffe08040u);
        } else {
            for (int dx=-30;dx<=30;++dx) {
                auto level=UINT(24*std::clamp(27-std::abs(dx-offset(i)),0.f,8.f));
                rgba[mid-96+dx]=rgba[mid+96+dx]=0xff181818u+0x10101*level;
            }
        }
        std::fill_n(rgba.data()+3*w/4-12,25,0xffff0000u);
        auto upload=[&](ID3D11Texture2D* target) {
            for (UINT y=1;y<h;++y) std::copy_n(rgba.data(),w,rgba.data()+y*w);
            ctx->UpdateSubresource(target,0,nullptr,rgba.data(),4*w,0);
        };
        upload(scene);
        // A minor final color grade must not pin either wall to base FPS.
        for (UINT x=0;x<w;++x) rgba[x]+=0x00000004u;
        std::fill_n(rgba.data()+w/4-12,25,0xff00ff00u);
        upload(color);
        frame.reset=i==0;
        auto basis=XMMatrixTranspose(orientation(i));
        auto axis=[](float* dst, FXMVECTOR vec) {
            XMFLOAT3 v;
            XMStoreFloat3(&v,vec);
            memcpy(dst,&v,sizeof(v));
        };
        axis(frame.right,basis.r[0]);
        axis(frame.up,basis.r[1]);
        axis(frame.forward,basis.r[2]);
        XMFLOAT4X4 matrix;
        XMStoreFloat4x4(&matrix,origin*orientation(i)*flip);
        memcpy(frame.view,&matrix,sizeof(matrix));
        NfgRender(-id);
        int token=NfgFrameV2(id,&frame);
        XMStoreFloat4x4(&matrix,origin*orientation(i+1)*flip);
        if (pass!=4) NfgLateCameraV3(id,token,&matrix._11,1,frame.dtMs);
        NfgRender(token);
        for (int j=0;j<1500 && !NfgStats().failed && NfgStats().realPresents<=first+i;++j) Sleep(2);
        TEST(!NfgStats().failed && NfgStats().realPresents==first+1+i);
    }
    if (pass>=4) {
        puts(pass==4 ? "PASS: standalone pan without a following pose." : "PASS: fixed 2x alternating counts.");
        return 0;
    }
    if (pass<3) return checkNearPan(id,frame,ctx,color,scene,depth,motion,pass+1);
    puts("PASS: 100 FPS alternating mouse counts and quarter-pixel pans away from the map origin.");
    puts("PASS: Frame Warp moving near and far walls at 60 and 80 FPS, color grade, stationary weapon and HUD.");
    return 0;
}

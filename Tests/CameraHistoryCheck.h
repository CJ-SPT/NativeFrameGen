#pragma once
#include "../Native/CameraHistory.h"
#include <cmath>
#include <cstdio>

static int checkCameraHistory() {
    using namespace DirectX;
    const auto flip = XMMatrixScaling(1,1,-1);
    auto capture = [&](XMFLOAT3 position, FXMMATRIX rotation, CXMMATRIX projection) {
        Frame frame{};
        std::memcpy(frame.position, &position, sizeof(position));
        auto view = XMMatrixTranslation(-position.x,-position.y,-position.z) * rotation * flip;
        XMFLOAT4X4 matrix;
        XMStoreFloat4x4(&matrix, view);
        std::memcpy(frame.view, &matrix, sizeof(matrix));
        XMStoreFloat4x4(&matrix, flip * projection);
        std::memcpy(frame.projection, &matrix, sizeof(matrix));
        return frame;
    };

    CameraHistory history;
    constexpr float fov = 1.05f;
    const float yaw = std::atan(.25f * std::tan(fov/2) / 720.f);
    const auto lens = XMMatrixPerspectiveFovLH(fov, 16.f/9, 500.f, .1f);
    const auto first = XMMatrixRotationY(.87f);
    const auto second = XMMatrixRotationY(.87f + yaw);
    const XMFLOAT3 origins[] = {{0,0,0}, {1000,-17,800}, {-4096,128,2048}};
    for (auto origin : origins) {
        TEST(XMMatrixIsIdentity(history.advance(capture(origin, first, lens), true)));
        const auto relative = history.advance(capture(origin, second, lens), false);
        // A quarter pixel at screen center must stay a quarter pixel at
        // both depth samples, regardless of the map's coordinate origin.
        for (float depth : {.105f, .003f}) {
            auto previous = XMVector3TransformCoord(XMVectorSet(0,0,depth,1), relative);
            TEST(std::abs(1280.f*XMVectorGetX(previous) + .25f) < .001f);
            TEST(std::abs(720.f*XMVectorGetY(previous)) < .001f);
        }

        // Project the same point independently through both cameras. A
        // nonzero translation checks the sign. The new lens and tilt check
        // that the history retained the complete preceding projection.
        auto zoom = XMMatrixPerspectiveFovLH(.8f, 16.f/9, 500.f, .1f);
        zoom.r[2] = XMVectorAdd(zoom.r[2], XMVectorSet(.03f,-.02f,0,0));
        const auto tilt = XMMatrixRotationX(.03f) * second;
        XMFLOAT3 moved{origin.x+.125f, origin.y-.0625f, origin.z+.03125f};
        auto map = history.advance(capture(moved, tilt, zoom), false);
        auto point = XMVectorSet(-1.5f,.1f,2.f,1);
        auto worldDelta = XMVectorSet(.125f,-.0625f,.03125f,0);
        auto expected = XMVector3TransformCoord(point, second*lens);
        auto current = XMVector3TransformCoord(XMVectorSubtract(point, worldDelta), tilt*zoom);
        TEST(XMVector3NearEqual(XMVector3TransformCoord(current, map), expected, XMVectorReplicate(1.e-6f)));
        auto back = history.advance(capture(origin, second, lens), false);
        TEST(XMVector3NearEqual(XMVector3TransformCoord(expected, back), current, XMVectorReplicate(1.e-6f)));
    }
    puts("PASS: Camera-relative quarter-pixel yaw, map offsets, translation, lens changes and cuts.");
    return 0;
}

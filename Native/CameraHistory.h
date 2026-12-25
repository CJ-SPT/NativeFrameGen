#pragma once
#include "Bridge.h"
#include <DirectXMath.h>
#include <cstring>
#include <stdexcept>

// One history per consumer. Advance once per original that consumer sees.
// Row vectors use Unity's transposed world-to-view and GPU projection.
class CameraHistory {
    DirectX::XMFLOAT4X4 previousClip{};
    DirectX::XMFLOAT3 previousPosition{};
    bool valid{};

public:
    static DirectX::XMMATRIX load(const float (&values)[16]) {
        DirectX::XMFLOAT4X4 matrix;
        std::memcpy(&matrix, values, sizeof(matrix));
        return DirectX::XMLoadFloat4x4(&matrix);
    }

    DirectX::XMMATRIX advance(const Frame& frame, bool reset) {
        using namespace DirectX;
        // Inverting the full world transform and cancelling two large
        // translations costs a fraction of a pixel on nearby surfaces.
        // Keep both clip transforms local to their own camera origins.
        auto view = load(frame.view);
        view.r[3] = XMMatrixIdentity().r[3];
        const auto clip = view * load(frame.projection);
        const auto inverse = XMMatrixInverse(nullptr, clip);
        const auto position = XMVectorSet(frame.position[0], frame.position[1], frame.position[2], 0);
        if (XMMatrixIsNaN(inverse) || XMMatrixIsInfinite(inverse) ||
            XMVector3IsNaN(position) || XMVector3IsInfinite(position))
            throw std::runtime_error("Invalid unjittered camera transform");

        auto relative = XMMatrixIdentity();
        if (valid && !reset) {
            // Convert the current camera-relative point into the previous
            // camera's coordinates before applying its rotation and lens.
            const auto delta = XMVectorSubtract(position, XMLoadFloat3(&previousPosition));
            relative = inverse * XMMatrixTranslationFromVector(delta) * XMLoadFloat4x4(&previousClip);
        }
        XMStoreFloat4x4(&previousClip, clip);
        XMStoreFloat3(&previousPosition, position);
        valid = true;
        return relative;
    }
};

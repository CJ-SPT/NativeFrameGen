// The display and pre-HUD captures use the same SDR encoding. Interpolate the
// clean scene, then keep pixels changed by the UI at their display coordinates.
Texture2D<float4> display : register(t0);
Texture2D<float4> scene : register(t1);
Texture2D<float> depth : register(t2);
Texture2D<float4> source : register(t3);
Texture2D<float4> warped : register(t4);
Texture2D<float2> motion : register(t5);
RWTexture2D<float4> result : register(u0);
// Each thread owns one pixel. Keep only the capture number of an observed
// near surface moving with the world. No neighbour reads or motion trails.
RWTexture2D<uint> lastWorld : register(u1);
SamplerState clampDepth : register(s0);
SamplerState linearColor : register(s1);
cbuffer Settings : register(b0) {
    float nearDepth;
    uint useWarp;
    uint captureId;
    row_major float4x4 targetToSource;
    row_major float4x4 currentToPrevious;
}

// A near wall and the weapon can have identical depth. Compare the
// current-minus-previous UV motion with that of a fixed world point at
// this depth, independent of the later camera correction.
float sceneWeight(float2 uv, float2 size, uint2 p, bool record)
{
    float4 z = depth.GatherRed(clampDepth, uv);
    float weight = 1;
    [branch] if (any(z >= nearDepth)) {
        float d = depth.SampleLevel(clampDepth, uv, 0);
        float4 prev = mul(float4(uv * float2(2,-2) + float2(-1,1), d, 1), currentToPrevious);
        float2 previousUV = (prev.xy / max(prev.w, 1e-6)) * float2(0.5,-0.5) + 0.5;
        // Unity 2022's SSAA pass stores bottom-left UV motion. Compare
        // against the reprojected displacement in top-left texture space.
        float2 velocity = motion.SampleLevel(clampDepth, uv, 0) * size * float2(1,-1);
        float2 expected = (uv - previousUV) * size;
        float speed = length(expected);
        // A zero-count input gives both a wall and the weapon zero motion.
        // Reuse a recent positive identification only for that ambiguity.
        if (d < nearDepth || prev.w <= 0) weight = 0;
        else if (speed < .04 && length(velocity) < .04)
            weight = captureId - lastWorld[p] <= 3 ? 1 : 0;
        else {
            float error = length(velocity - expected) / max(speed, .04);
            weight = 1 - smoothstep(.25, .70, error);
            if (record) lastWorld[p] = weight > .75 ? captureId : 0;
        }
    }
    return weight;
}

[RootSignature("RootConstants(num32BitConstants=36,b0),DescriptorTable(SRV(t0,numDescriptors=6),UAV(u0,numDescriptors=2)),"
               "StaticSampler(s0,filter=FILTER_MIN_MAG_MIP_POINT,addressU=TEXTURE_ADDRESS_CLAMP,addressV=TEXTURE_ADDRESS_CLAMP),"
               "StaticSampler(s1,filter=FILTER_MIN_MAG_LINEAR_MIP_POINT,addressU=TEXTURE_ADDRESS_CLAMP,addressV=TEXTURE_ADDRESS_CLAMP)")]
[numthreads(8,8,1)]
void main(uint2 p : SV_DispatchThreadID)
{
    uint2 size;
    result.GetDimensions(size.x, size.y);
    if (any(p >= size)) return;
    float4 finalColor = display[p];
    float3 base = scene[p].rgb;
    float3 change = abs(finalColor.rgb - base);
    float difference = max(change.r, max(change.g, change.b));
    if (difference >= 32.0 / 255.0) {
        result[p] = finalColor;
        return;
    }
    float3 moving = source[p].rgb;
    if (useWarp) {
        // A protected weapon also casts a displaced silhouette onto the
        // background. Reject both ends of the rotational reprojection.
        float2 uv = (p + 0.5) / size;
        float4 from = mul(float4(uv * float2(2,-2) + float2(-1,1), 0.5, 1), targetToSource);
        float2 sourceUV = (from.xy / from.w) * float2(0.5,-0.5) + 0.5;
        float weight = sceneWeight(uv, size, p, true);
        // DLSS-G can shift an otherwise stationary foreground by part of
        // a pixel during a fine pan. Preserve only measured still pixels.
        if (weight == 0 && depth.SampleLevel(clampDepth,uv,0) >= nearDepth &&
            length(motion.SampleLevel(clampDepth,uv,0)*size) < .04)
            moving = base;
        weight = min(weight, sceneWeight(sourceUV, size, p, false));
        float3 projected = warped[p].rgb;
        // A nearest-texel result can repeat a one-pixel turn for two
        // adjacent subframes. Restore the fractional part only where the
        // runtime chose that texel. Keep its disocclusion and edge fills.
        float3 nearest = source.SampleLevel(clampDepth, sourceUV, 0).rgb;
        float2 edge = min(sourceUV, 1 - sourceUV) * size;
        if (all(edge >= .5)) {
            // Use the exact rotational footprint for subpixel pans. Colour
            // rounding in the runtime must not toggle filtering per pixel.
            float fine = 1 - smoothstep(1, 2, length((sourceUV-uv)*size));
            if (all(abs(projected - nearest) < .5/255.0)) fine = 1;
            projected = lerp(projected, source.SampleLevel(linearColor, sourceUV, 0).rgb, fine);
        }
        moving = lerp(moving, projected, weight);
    }
    // Transfer subtle post effects onto the moving image. Small changes
    // in tint or grain must not switch a pixel to the next original.
    float keep = smoothstep(6.0/255.0, 32.0/255.0, difference);
    result[p] = float4(saturate(finalColor.rgb + (moving - base) * (1-keep)), finalColor.a);
}

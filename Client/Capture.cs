using System;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;
using UnityEngine.Rendering.PostProcessing;
using Object = UnityEngine.Object;
using CaptureTarget = UnityEngine.Rendering.RenderTargetIdentifier;

namespace NativeFrameGen;

// One session per display size, render size, camera and upscaler. The two camera
// buffers record once. The final screen copy is queued separately after UI rendering.
internal sealed class Capture(Bridge bridge, Camera camera, int width, int height,
    Vector2Int renderSize, bool dlss, bool separateHud, GenerationMode mode) : IDisposable
{
    private const CameraEvent Inputs = CameraEvent.BeforeImageEffects;
    private const CameraEvent Output = CameraEvent.AfterEverything;
    private CommandBuffer? _inputs, _sceneCopy, _finalCopy;
    private RenderTexture? _depth, _motion, _color, _scene, _discard;
    private Vector2 _jitter, _jitterScale;
    private int _session, _lastFrame = -1;
    private Vector3 _position, _forward;
    private float _fov;
    private bool _attached, _lastScoped;
    public bool UseBlit { get; set; }
    public int ScopeChanges { get; private set; }
    public Stats Stats => bridge.Stats;
    public bool Matches(Camera cam, int w, int h, Vector2Int size, bool isDlss, bool hud) =>
        cam == camera && w == width && h == height && renderSize == size && dlss == isDlss && separateHud == hud;

    private static RenderTexture Create(string name, int w, int h, GraphicsFormat format)
    {
        var rt = new RenderTexture(w, h, 0, format) {name = "NativeFrameGen." + name, hideFlags = HideFlags.HideAndDontSave};
        if (rt.Create() && rt.graphicsFormat == format) return rt;
        Object.Destroy(rt);
        throw new InvalidOperationException($"Cannot allocate {name} ({w}x{h} {format}).");
    }

    public void Initialize(nint hwnd, SSAAImpl impl)
    {
        var propagator = camera.GetComponent<SSAAPropagator>();
        var copy = propagator ? propagator.CopyDLSSResources : null;
        if (!copy || !copy!.shader.isSupported || copy.passCount < 2 || !impl.FullScreenMesh)
            throw new InvalidOperationException("EFT motion and depth copy pass unavailable.");
        _jitterScale = new Vector2(impl.DLSSJitterXScale, impl.DLSSJitterYScale);
        // Gamma projects already produce display-encoded values in a UNorm target.
        var colorFormat = QualitySettings.activeColorSpace == ColorSpace.Gamma
            ? GraphicsFormat.R8G8B8A8_UNorm : GraphicsFormat.R8G8B8A8_SRGB;
        _color = Create("Final", width, height, colorFormat);
        if (separateHud) _scene = Create("Scene", width, height, colorFormat);
        _depth = Create("Depth", renderSize.x, renderSize.y, GraphicsFormat.R32_SFloat);
        _motion = Create("Motion", renderSize.x, renderSize.y, GraphicsFormat.R16G16_SFloat);
        // Pass zero also emits scene color. Only the two auxiliary outputs are needed.
        _discard = Create("UnusedColor", renderSize.x, renderSize.y, GraphicsFormat.R8_UNorm);
        _session = bridge.Start(mode, hwnd, _color, _depth, _motion, _scene);
        _inputs = new CommandBuffer {name = "NativeFrameGen depth and motion"};
        // Match DLSSWrapper.CopyDepthMotion in build 40743. Pass zero expects
        // a UV-mapped quad and writes color, motion, then unmodified device depth.
        var buffers = new CaptureTarget[] {new(_discard), new(_motion), new(_depth)};
        var cameraTarget = new CaptureTarget(BuiltinRenderTextureType.CameraTarget);
        var properties = new MaterialPropertyBlock();
        properties.SetTexture("_MainTex", Texture2D.blackTexture);
        _inputs.SetGlobalVector("DLSSMVScale", impl.DLSSMVScale);
        _inputs.DisableShaderKeyword("UPDOWN");
        _inputs.SetRenderTarget(buffers, new CaptureTarget(BuiltinRenderTextureType.None));
        _inputs.SetViewport(new Rect(0, 0, renderSize.x, renderSize.y));
        _inputs.DrawMesh(impl.FullScreenMesh, Matrix4x4.identity, copy, 0, 0, properties);
        _inputs.SetRenderTarget(cameraTarget);
        _inputs.IssuePluginEvent(bridge.Callback, -_session);
        _finalCopy = new CommandBuffer {name = "NativeFrameGen final display copy"};
        _finalCopy.Blit(new CaptureTarget(BuiltinRenderTextureType.CurrentActive), new CaptureTarget(_color));
        if (_scene != null)
        {
            _sceneCopy = new CommandBuffer {name = "NativeFrameGen scene before HUD"};
            _sceneCopy.Blit(cameraTarget, new CaptureTarget(_scene));
            _sceneCopy.SetRenderTarget(cameraTarget);
        }
    }

    // Bracket Unity's Update/LateUpdate portion of the frame for XeLL. A newly
    // attached camera has no previous Update, so begin its first sample here.
    public void BeginSimulation()
    {
        if (_attached && mode.IsIntel()) bridge.Simulation(_session, true);
    }

    public void Attach()
    {
        if (mode.IsIntel())
        {
            if (!_attached) bridge.Simulation(_session, true);
            bridge.Simulation(_session, false);
        }
        if (_attached) return;
        _attached = true;
        Camera.onPreRender += SampleJitter;
        camera.AddCommandBuffer(Inputs, _inputs);
        if (_sceneCopy != null) camera.AddCommandBuffer(Output, _sceneCopy);
    }

    public void Pause()
    {
        if (!_attached) return;
        _attached = false;
        _lastFrame = -1;
        Camera.onPreRender -= SampleJitter;
        bridge.Pause(_session);
        if (!camera) return;
        camera.RemoveCommandBuffer(Inputs, _inputs);
        if (_sceneCopy != null) camera.RemoveCommandBuffer(Output, _sceneCopy);
    }

    // The post-processing package shares jitter between cameras. Sample after
    // this camera's OnPreCull, before an optic or UI camera can overwrite it.
    private void SampleJitter(Camera current)
    {
        if (current == camera)
            _jitter = Vector2.Scale(TemporalAntialiasing.jitterPixelSpace, _jitterScale);
    }

    public void EndFrame(bool scoped, int targetFps)
    {
        if (!_attached || !camera || !camera.isActiveAndEnabled || _lastFrame == Time.frameCount) return;
        if (!_discard!.IsCreated() || !_color!.IsCreated() || !_depth!.IsCreated() || !_motion!.IsCreated() ||
            (_scene != null && !_scene.IsCreated())) throw new InvalidOperationException("Capture target was lost.");
        var t = camera.transform;
        var pos = t.position;
        var forward = t.forward;
        float fov = camera.fieldOfView;
        bool cut = _lastFrame < 0 || scoped != _lastScoped || Time.frameCount != _lastFrame+1 || Time.unscaledDeltaTime > .1f ||
            (pos - _position).sqrMagnitude > 4 || Vector3.Dot(_forward, forward) < .8f || Math.Abs(fov - _fov) > 5;
        var input = new Frame
        {
            Position = pos, Forward = forward, Up = t.up, Right = t.right,
            Near = camera.nearClipPlane, Far = camera.farClipPlane, Fov = fov * Mathf.Deg2Rad,
            DeltaMs = Math.Clamp(Time.unscaledDeltaTime * 1000f, 1, 100),
            TargetFps = targetFps,
            JitterX = _jitter.x, JitterY = _jitter.y,
            // The Unity 2022 copy pass uses bottom-left UVs. Match the game's
            // SetDLSSEvaluateParametersExtInt conversion to render pixels.
            ScaleX = -renderSize.x, ScaleY = renderSize.y, Reset = cut ? 1 : 0, Copied = UseBlit ? 1 : 0
        };
        if (mode != GenerationMode.FSR2x)
        {
            // Pass unjittered D3D clip space. History must advance on the worker
            // only when the corresponding textures are actually consumed.
            input.View = camera.worldToCameraMatrix;
            input.Projection = GL.GetGPUProjectionMatrix(camera.nonJitteredProjectionMatrix, false);
        }
        // WaitForEndOfFrame runs after the UI. Bind the display before the
        // render-thread callback. If the driver exposes no usable target there,
        // queue the display copy before the callback instead. Both stay on GPU.
        Graphics.SetRenderTarget((RenderTexture)null!);
        if (UseBlit) Graphics.ExecuteCommandBuffer(_finalCopy);
        bridge.Submit(_session, input);
        if (_lastFrame >= 0 && scoped != _lastScoped) ++ScopeChanges;
        _lastFrame = Time.frameCount;
        _lastScoped = scoped;
        _position = pos;
        _forward = forward;
        _fov = fov;
    }

    public void Dispose()
    {
        try { Pause(); }
        finally
        {
            if (_session != 0) bridge.EndCapture();
            _session = 0;
            _inputs?.Release();
            _sceneCopy?.Release();
            _finalCopy?.Release();
            foreach (var item in new Object?[] {_color,_scene,_depth,_motion,_discard})
                if (item != null) Object.Destroy(item);
        }
    }
}

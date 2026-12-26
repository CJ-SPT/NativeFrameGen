using System;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;
using UnityEngine.Rendering.PostProcessing;
using Object = UnityEngine.Object;
using CaptureTarget = UnityEngine.Rendering.RenderTargetIdentifier;

namespace NativeFrameGen;

internal readonly record struct RaidView(bool Scoped, bool Menu, bool ThirdPerson)
{
    // Rotation alone cannot follow an orbit around the player. Keep the
    // presenter and its frame generation history alive during third person.
    internal bool SuppressWarp => Menu || Scoped || ThirdPerson;

    internal bool Continues(RaidView previous, int lastFrame, int frame, float seconds) =>
        lastFrame >= 0 && frame == lastFrame + 1 && seconds <= .1f && this == previous;
}

internal readonly record struct CaptureFormat(int Width, int Height, int RenderWidth, int RenderHeight,
    bool Dlss, bool SeparateHud, bool FrameWarp);

// Textures and the presenter belong to the session. The copy pass and jitter
// scales belong to the current Unity 2022 camera and its SSAA implementation.
internal sealed class Capture(Bridge bridge, CaptureFormat format, GenerationMode mode) : IDisposable
{
    private const CameraEvent Inputs = CameraEvent.BeforeImageEffects;
    private const CameraEvent Output = CameraEvent.AfterEverything;
    private CommandBuffer? _inputs, _sceneCopy, _finalCopy;
    private RenderTexture? _depth, _motion, _color, _scene, _discard;
    private Vector2 _jitter, _jitterScale;
    private int _session, _lastFrame = -1, _lastToken;
    private Vector3 _position, _forward;
    private float _fov;
    private Camera? _camera;
    private SSAAImpl? _impl;
    private Material? _copy;
    private RaidView _lastView;
    public bool UseBlit { get; set; }
    public int ScopeChanges { get; private set; }
    public Stats Stats => bridge.Stats;
    public CaptureFormat Format { get; } = format;

    private static RenderTexture Create(string name, int w, int h, GraphicsFormat format)
    {
        var rt = new RenderTexture(w, h, 0, format) {name = "NativeFrameGen." + name, hideFlags = HideFlags.HideAndDontSave};
        if (rt.Create() && rt.graphicsFormat == format) return rt;
        Object.Destroy(rt);
        throw new InvalidOperationException($"Cannot allocate {name} ({w}x{h} {format}).");
    }

    public void Initialize(nint hwnd)
    {
        // Gamma projects already produce display-encoded values in a UNorm target.
        var colorFormat = QualitySettings.activeColorSpace == ColorSpace.Gamma
            ? GraphicsFormat.R8G8B8A8_UNorm : GraphicsFormat.R8G8B8A8_SRGB;
        _color = Create("Final", Format.Width, Format.Height, colorFormat);
        if (Format.SeparateHud) _scene = Create("Scene", Format.Width, Format.Height, colorFormat);
        _depth = Create("Depth", Format.RenderWidth, Format.RenderHeight, GraphicsFormat.R32_SFloat);
        _motion = Create("Motion", Format.RenderWidth, Format.RenderHeight, GraphicsFormat.R16G16_SFloat);
        // Pass zero also emits scene color. Only the two auxiliary outputs are needed.
        _discard = Create("UnusedColor", Format.RenderWidth, Format.RenderHeight, GraphicsFormat.R8_UNorm);
        _session = bridge.Start(mode, hwnd, _color, _depth, _motion, _scene, Format.FrameWarp);
        _inputs = new CommandBuffer {name = "NativeFrameGen depth and motion"};
        var cameraTarget = new CaptureTarget(BuiltinRenderTextureType.CameraTarget);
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
        if (_camera is not null && mode.IsIntel()) bridge.Simulation(_session, true);
    }

    public bool Attach(Camera camera, SSAAImpl impl, RaidView view)
    {
        bool resuming = _camera is null;
        if ((_camera != camera || _impl != impl || !_copy) && !BindCamera(camera, impl))
            return false;
        if (mode.IsIntel())
        {
            if (resuming) bridge.Simulation(_session, true);
            bridge.Simulation(_session, false);
        }
        // Publish the next simulation pose while the worker is pacing
        // the previous capture. BindCamera clears the token on a switch.
        if (Format.FrameWarp && _lastToken > 0)
        {
            bool valid = !view.SuppressWarp &&
                !IsCut(camera.transform.position, camera.transform.forward, camera.fieldOfView, view);
            bridge.LateCamera(_session, _lastToken, valid ? camera.worldToCameraMatrix : default, valid, confirmed: false);
        }
        return true;
    }

    private bool BindCamera(Camera camera, SSAAImpl impl)
    {
        var propagator = camera.GetComponent<SSAAPropagator>();
        var copy = propagator ? propagator.CopyDLSSResources : null;
        if (!copy || !copy!.shader || !copy.shader.isSupported || copy.passCount < 2 || !impl.FullScreenMesh)
            return false;

        DetachCamera();
        // Re-record the game-owned resources for this camera. Pass zero in
        // build 40743 writes color, motion, then unmodified device depth.
        var buffers = new CaptureTarget[] {new(_discard), new(_motion), new(_depth)};
        var properties = new MaterialPropertyBlock();
        properties.SetTexture("_MainTex", Texture2D.blackTexture);
        _inputs!.Clear();
        _inputs.SetGlobalVector("DLSSMVScale", impl.DLSSMVScale);
        _inputs.DisableShaderKeyword("UPDOWN");
        _inputs.SetRenderTarget(buffers, new CaptureTarget(BuiltinRenderTextureType.None));
        _inputs.SetViewport(new Rect(0, 0, Format.RenderWidth, Format.RenderHeight));
        _inputs.DrawMesh(impl.FullScreenMesh, Matrix4x4.identity, copy, 0, 0, properties);
        _inputs.SetRenderTarget(new CaptureTarget(BuiltinRenderTextureType.CameraTarget));
        _inputs.IssuePluginEvent(bridge.Callback, -_session);
        _jitterScale = new Vector2(impl.DLSSJitterXScale, impl.DLSSJitterYScale);
        _camera = camera;
        _impl = impl;
        _copy = copy;
        Camera.onPreRender += SampleJitter;
        // Order a reset behind any late depth/motion event from the old camera
        // and ahead of the first render of this camera, including after pause.
        GL.IssuePluginEvent(bridge.Callback, _session);
        camera.AddCommandBuffer(Inputs, _inputs);
        if (_sceneCopy != null) camera.AddCommandBuffer(Output, _sceneCopy);
        return true;
    }

    public void Pause()
    {
        if (_camera is null) return;
        bridge.Pause(_session);
        DetachCamera();
    }

    private void DetachCamera()
    {
        var camera = _camera;
        // A destroyed Unity camera can still have a subscribed managed delegate.
        if (camera is null) return;
        Camera.onPreRender -= SampleJitter;
        _camera = null;
        _impl = null;
        _copy = null;
        _lastFrame = -1;
        _lastToken = 0;
        _jitter = default;
        if (!camera) return;
        camera.RemoveCommandBuffer(Inputs, _inputs);
        if (_sceneCopy != null) camera.RemoveCommandBuffer(Output, _sceneCopy);
    }

    // The post-processing package shares jitter between cameras. Sample after
    // this camera's OnPreCull, before an optic or UI camera can overwrite it.
    private void SampleJitter(Camera current)
    {
        if (current == _camera)
            _jitter = Vector2.Scale(TemporalAntialiasing.jitterPixelSpace, _jitterScale);
    }

    private bool IsCut(Vector3 pos, Vector3 forward, float fov, RaidView view) =>
        !view.Continues(_lastView, _lastFrame, Time.frameCount, Time.unscaledDeltaTime) ||
        (pos - _position).sqrMagnitude > 4 || Vector3.Dot(_forward, forward) < .8f || Math.Abs(fov - _fov) > 5;

    public bool EndFrame(RaidView view, int targetFps)
    {
        var camera = _camera;
        if (camera == null || !camera.isActiveAndEnabled || _lastFrame == Time.frameCount) return false;
        if (!_discard!.IsCreated() || !_color!.IsCreated() || !_depth!.IsCreated() || !_motion!.IsCreated() ||
            (_scene != null && !_scene.IsCreated())) throw new InvalidOperationException("Capture target was lost.");
        var t = camera.transform;
        var pos = t.position;
        var forward = t.forward;
        float fov = camera.fieldOfView;
        bool cut = IsCut(pos, forward, fov, view);
        var input = new Frame
        {
            Position = pos, Forward = forward, Up = t.up, Right = t.right,
            Near = camera.nearClipPlane, Far = camera.farClipPlane, Fov = fov * Mathf.Deg2Rad,
            DeltaMs = Math.Clamp(Time.unscaledDeltaTime * 1000f, 1, 100),
            TargetFps = targetFps,
            JitterX = _jitter.x, JitterY = _jitter.y,
            // The Unity 2022 copy pass uses bottom-left UVs. Match the game's
            // SetDLSSEvaluateParametersExtInt conversion to render pixels.
            ScaleX = -Format.RenderWidth, ScaleY = Format.RenderHeight, Reset = cut ? 1 : 0, Copied = UseBlit ? 1 : 0
        };
        if (mode != GenerationMode.FSR2x)
        {
            // Pass unjittered D3D clip space. History must advance on the worker
            // only when the corresponding textures are actually consumed.
            input.View = camera.worldToCameraMatrix;
            input.Projection = GL.GetGPUProjectionMatrix(camera.nonJitteredProjectionMatrix, false);
            if (Format.FrameWarp && _lastToken > 0)
                bridge.LateCamera(_session, _lastToken, input.View, !cut && !view.SuppressWarp, confirmed: true);
        }
        // WaitForEndOfFrame runs after the UI. Bind the display before the
        // render-thread callback. If the driver exposes no usable target there,
        // queue the display copy before the callback instead. Both stay on GPU.
        Graphics.SetRenderTarget((RenderTexture)null!);
        if (UseBlit) Graphics.ExecuteCommandBuffer(_finalCopy);
        _lastToken = bridge.Submit(_session, input, Format.FrameWarp && view.SuppressWarp);
        if (_lastFrame >= 0 && view.Scoped != _lastView.Scoped) ++ScopeChanges;
        _lastFrame = Time.frameCount;
        _lastView = view;
        _position = pos;
        _forward = forward;
        _fov = fov;
        return true;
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

using System;
using Il2CppInterop.Runtime.InteropTypes.Arrays;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;
using CaptureTarget = UnityEngine.Rendering.RenderTargetIdentifier;

namespace NativeFrameGen;

internal readonly record struct RaidView(bool Scoped, bool Menu)
{
    internal bool Continues(RaidView previous, int lastFrame, int frame, float seconds) =>
        lastFrame >= 0 && frame == lastFrame + 1 && seconds <= .1f && this == previous;
}

internal readonly record struct CaptureFormat(int Width, int Height, int RenderWidth, int RenderHeight,
    bool Dlss, bool SeparateHud, bool FrameWarp);

// The textures belong to the session. Compatible replacement cameras can
// reuse the same buffers and native presenter without a stop/start cycle.
internal sealed class Capture(Bridge bridge, CaptureFormat format, GenerationMode mode) : IDisposable
{
    private const CameraEvent Inputs = CameraEvent.BeforeImageEffects;
    private const CameraEvent Output = CameraEvent.AfterEverything;
    private CommandBuffer? _inputs, _sceneCopy, _finalCopy;
    private RenderTexture? _depth, _motion, _color, _scene;
    private Mesh? _triangle;
    private Material? _copy;
    private int _session, _lastFrame = -1, _lastToken;
    private Vector3 _position, _forward;
    private float _fov;
    private Camera? _camera;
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

    public void Initialize(nint hwnd, Shader shader)
    {
        // Gamma projects already produce display-encoded values in a UNorm target.
        var colorFormat = QualitySettings.activeColorSpace == ColorSpace.Gamma
            ? GraphicsFormat.R8G8B8A8_UNorm : GraphicsFormat.R8G8B8A8_SRGB;
        _color = Create("Final", Format.Width, Format.Height, colorFormat);
        if (Format.SeparateHud) _scene = Create("Scene", Format.Width, Format.Height, colorFormat);
        _depth = Create("Depth", Format.RenderWidth, Format.RenderHeight, GraphicsFormat.R32_SFloat);
        _motion = Create("Motion", Format.RenderWidth, Format.RenderHeight, GraphicsFormat.R16G16_SFloat);
        _copy = new Material(shader) {hideFlags = HideFlags.HideAndDontSave};
        if (_copy.passCount != 1) throw new InvalidOperationException("Unexpected EFT motion and depth shader.");
        _triangle = new Mesh
        {
            name = "NativeFrameGen.Fullscreen",
            hideFlags = HideFlags.HideAndDontSave,
            vertices = new Vector3[] { new(-1,-1,0), new(-1,3,0), new(3,-1,0) },
            triangles = new int[] {0, 1, 2}
        };
        _session = bridge.Start(mode, hwnd, _color, _depth, _motion, _scene, Format.FrameWarp);
        _inputs = new CommandBuffer {name = "NativeFrameGen depth and motion"};
        // EFT's single-pass DLSS source shader uses Load(position.xy). It writes
        // raw UV velocity to target 0 and the hardware depth value to target 1.
        Il2CppStructArray<CaptureTarget> buffers = new CaptureTarget[] {new(_motion), new(_depth)};
        var cameraTarget = new CaptureTarget(BuiltinRenderTextureType.CameraTarget);
        _inputs.SetRenderTarget(buffers, new CaptureTarget(BuiltinRenderTextureType.None));
        _inputs.DrawMesh(_triangle, Matrix4x4.identity, _copy, 0, 0);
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
        if (_camera is not null && mode.IsIntel()) bridge.Simulation(_session, true);
    }

    public void Attach(Camera camera, RaidView view)
    {
        if (mode.IsIntel())
        {
            if (_camera is null) bridge.Simulation(_session, true);
            bridge.Simulation(_session, false);
        }
        if (_camera == camera)
        {
            // The worker may already be pacing the preceding capture. Publish
            // the next simulation pose before Unity finishes rendering it.
            if (Format.FrameWarp && _lastToken > 0)
            {
                bool valid = !view.Menu && !view.Scoped &&
                    !IsCut(camera.transform.position, camera.transform.forward, camera.fieldOfView, view);
                bridge.LateCamera(_session, _lastToken, valid ? camera.worldToCameraMatrix : default, valid, confirmed: false);
            }
            return;
        }
        DetachCamera();
        _camera = camera;
        // Order a reset behind any late depth/motion event from the old camera
        // and ahead of the first render of this camera, including after pause.
        GL.IssuePluginEvent(bridge.Callback, _session);
        camera.AddCommandBuffer(Inputs, _inputs);
        if (_sceneCopy != null) camera.AddCommandBuffer(Output, _sceneCopy);
    }

    public void Pause()
    {
        // A destroyed Unity camera still has a managed wrapper until detached.
        if (_camera is null) return;
        bridge.Pause(_session);
        DetachCamera();
    }

    private void DetachCamera()
    {
        var camera = _camera;
        _camera = null;
        _lastFrame = -1;
        _lastToken = 0;
        if (camera == null) return;
        camera.RemoveCommandBuffer(Inputs, _inputs);
        if (_sceneCopy != null) camera.RemoveCommandBuffer(Output, _sceneCopy);
    }

    private bool IsCut(Vector3 pos, Vector3 forward, float fov, RaidView view) =>
        !view.Continues(_lastView, _lastFrame, Time.frameCount, Time.unscaledDeltaTime) ||
        (pos - _position).sqrMagnitude > 4 || Vector3.Dot(_forward, forward) < .8f || Math.Abs(fov - _fov) > 5;

    public bool EndFrame(Vector2 jitter, RaidView view, int targetFps)
    {
        var camera = _camera;
        if (camera == null || !camera.isActiveAndEnabled || _lastFrame == Time.frameCount) return false;
        if (!_color!.IsCreated() || !_depth!.IsCreated() || !_motion!.IsCreated() ||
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
            JitterX = jitter.x, JitterY = jitter.y,
            // EFT encodes current minus previous in top-left UV coordinates.
            ScaleX = -Format.RenderWidth, ScaleY = -Format.RenderHeight, Reset = cut ? 1 : 0, Copied = UseBlit ? 1 : 0
        };
        if (mode != GenerationMode.FSR2x)
        {
            // Pass unjittered D3D clip space. History must advance on the worker
            // only when the corresponding textures are actually consumed.
            input.View = camera.worldToCameraMatrix;
            input.Projection = GL.GetGPUProjectionMatrix(camera.nonJitteredProjectionMatrix, false);
            if (Format.FrameWarp && _lastToken > 0)
                bridge.LateCamera(_session, _lastToken, input.View, !cut && !view.Menu && !view.Scoped, confirmed: true);
        }
        // WaitForEndOfFrame runs after the UI. Bind the display before the
        // render-thread callback. If the driver exposes no usable target there,
        // queue the display copy before the callback instead. Both stay on GPU.
        Graphics.SetRenderTarget((RenderTexture)null!);
        if (UseBlit) Graphics.ExecuteCommandBuffer(_finalCopy);
        _lastToken = bridge.Submit(_session, input, Format.FrameWarp && (view.Menu || view.Scoped));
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
            if (_session != 0) bridge.Stop();
            _session = 0;
            _inputs?.Release();
            _sceneCopy?.Release();
            _finalCopy?.Release();
            foreach (var item in new Object?[] {_color,_scene,_depth,_motion,_triangle,_copy})
                if (item != null) Object.Destroy(item);
        }
    }
}

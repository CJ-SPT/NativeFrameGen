using System;
using System.Collections;
using System.IO;
using System.Runtime.InteropServices;
using BepInEx;
using BepInEx.Configuration;
using BepInEx.Unity.IL2CPP;
using BepInEx.Unity.IL2CPP.Utils.Collections;
using EFT;
using EFT.CameraControl;
using HarmonyLib;
using Il2CppInterop.Runtime.Attributes;
using RenderStackStructure.DLSS;
using RenderStackStructure.FSR3;
using RenderStackStructure.TAA;
using UnityEngine;
using UnityEngine.Rendering;

namespace NativeFrameGen;

[BepInPlugin(Id, "Native Frame Generation", "1.2.2")]
[BepInDependency("com.sptushonka.core", "~5.0.0")]
public sealed class Plugin : BasePlugin
{
    private const string Id = "com.cj.nativeframegen";
    private ConfigEntry<bool> _hud = null!;
    private ConfigEntry<bool> _warp = null!;
    private bool _warpInstalled, _warpRequested;
    private string? _warpFailure, _warpIssue;
    private WarpStats _lastWarp;
    private float _warpReport;
    private ConfigEntry<bool> _debugLogging = null!;
    private ConfigEntry<int> _targetFps = null!;
    private ModeSetting _mode = null!;
    private GenerationMode _current;
    private GraphicsMenu? _menu;
    private readonly FrameFeedback _feedback = new();
    private RaidCounter? _counter;
    private Dlaa? _dlaa;
    private Bridge? _bridge;
    private Capture? _capture;
    private CaptureFormat? _pendingFormat;
    private JitterMath? _jitter;
    private bool _failed, _sdr;
    private RaidView _view;
    private bool _reflexWarning;
    private int _prepared = -1, _sent, _startupFrames;
    private int _previousSent;
    private float _report, _sampleStart;
    private Stats _previous;
    private DisplayStats _previousDisplay;
    private string? _state;

    [DllImport("user32.dll")]
    private static extern nint GetForegroundWindow();

    public override void Load()
    {
        if (Application.isBatchMode) return;
        _counter = new RaidCounter(Log);
        int max = 0;
        try
        {
            if (SystemInfo.graphicsDeviceVendorID == 0x10de)
            {
                _bridge = new Bridge();
                max = _bridge.NvidiaMaximum((uint)SystemInfo.graphicsDeviceID);
                Log.LogInfo(max >= 2 ? $"NVIDIA DLSS Frame Generation available up to {max}x." :
                    "NVIDIA DLSS Frame Generation unavailable. Check driver, GPU and GPU scheduling.");
            }
        }
        catch (Exception ex) { Log.LogWarning($"NVIDIA modes unavailable. {ex.Message}"); }
        int maxIntel = 0;
        try
        {
            _bridge ??= new Bridge();
            maxIntel = _bridge.IntelMaximum((uint)SystemInfo.graphicsDeviceVendorID, (uint)SystemInfo.graphicsDeviceID);
            Log.LogInfo(maxIntel >= 2 ? $"Intel XeSS Frame Generation available up to {maxIntel}x." :
                "Intel XeSS Frame Generation unavailable on this GPU or driver.");
        }
        catch (Exception ex) { Log.LogWarning($"Intel XeSS modes unavailable. {ex.Message}"); }
        bool invalidRedist = _bridge?.InvalidRedist == true;
        if (invalidRedist)
            Log.LogWarning(Availability.RedistIssue + (max >= 2 || maxIntel >= 2
                ? " Available modes use the Windows DirectX 12 runtime." : ""));
        var choices = Availability.Modes(max, maxIntel, !invalidRedist);
        _mode = new ModeSetting(Config, choices);
        _targetFps = Availability.BindTarget(Config);
        _hud = Config.Bind("Advanced", "SeparateHUD", true, "Supply the pre-UI scene. Disable if HUD extraction causes artifacts.");
        _debugLogging = Config.Bind("Advanced", "DebugLogging", false,
            "Log capture state changes, session summaries and periodic frame statistics for troubleshooting.");
        _debugLogging.SettingChanged += (_, _) =>
        {
            // Start a fresh sample when diagnostics are enabled mid-raid.
            _state = null;
            _report = 0;
        };
        // Build 48982 restores HDROutputSettings.main via an invalid IL2CPP array.
        // The Unity player declares its output mode in boot.config before the game loads.
        string boot = Path.Combine(Application.dataPath, "boot.config");
        _sdr = File.Exists(boot) && Array.Exists(File.ReadAllLines(boot),
            line => line.Trim().Equals("hdr-display-enabled=0", StringComparison.OrdinalIgnoreCase));
        var dlaa = Availability.BindDlaa(Config);
        bool offerDlaa = SystemInfo.graphicsDeviceVendorID == 0x10de &&
                         SystemInfo.graphicsDeviceType == GraphicsDeviceType.Direct3D11;
        var harmony = new Harmony(Id);
        if (offerDlaa) _dlaa = new Dlaa(dlaa, _debugLogging, Log);
        _warp = Availability.BindWarp(Config);
        _warpInstalled = offerDlaa && Bridge.HasWarpFile;
        _menu = new GraphicsMenu(_mode, choices, Log, _sdr, _debugLogging, dlaa, _dlaa, _targetFps, _feedback,
            _warp, _hud, _warpInstalled);
        _menu.Install(harmony);
        InputTiming.Install(harmony, Log);
        _dlaa?.Install(harmony);
        var driver = AddComponent<FrameDriver>();
        driver.Owner = this;
        driver.StartCoroutine(driver.CaptureLoop().WrapToIl2Cpp());
        Log.LogInfo($"Graphics menu integration ready. Frame generation mode: {_mode.Value}.");
    }

    private void Waiting(string state)
    {
        _feedback.Wait(_current, state);
        State(state);
    }

    // Hide stale output when the raid cannot supply inputs. Keep the GPU session
    // until the raid ends or its configuration changes, regardless of gap length.
    private void PauseCapture(string state)
    {
        _prepared = -1;
        if (_capture != null && !_current.IsIntel()) _counter?.Refresh(null, Time.realtimeSinceStartup);
        _capture?.Pause();
        _pendingFormat = null;
        _jitter = null;
        _report = 0;
        _startupFrames = 0;
        _feedback.Wait(_current, state, paused: _capture != null);
        State(state);
    }

    private void State(string state)
    {
        if (!_debugLogging.Value || _state == state) return;
        _state = state;
        Log.LogInfo(state);
    }

    private Player? CapturePlayer()
    {
        var raid = RaidContext.Read();
        if (raid.CanRender) return raid.Player;
        if (raid.Player == null)
        {
            Stop();
            Waiting(raid.Reason ?? "Waiting for an active first-person raid.");
        }
        else PauseCapture(raid.Reason!);
        return null;
    }

    internal void Update()
    {
        _capture?.BeginSimulation();
        _menu?.Update();
        _dlaa?.Update(_menu?.ObservingDlaa == true);
    }

    internal void Prepare()
    {
        _prepared = -1;
        try
        {
            if (_current != _mode.Value || _warpRequested != _warp.Value)
            {
                Stop();
                _warpRequested = _warp.Value;
                _warpFailure = _warpIssue = null;
                _feedback.WarpStatus = "";
                _reflexWarning = false;
                _failed = false;
                _current = _mode.Value;
            }
            if (_current == GenerationMode.Off && (!_warpRequested || _warpFailure != null))
            {
                Waiting("Frame generation off.");
                return;
            }
            if (_failed) return;
            if (CapturePlayer() is not { } player) return;
            if (Availability.DisplayIssue(SystemInfo.graphicsDeviceType == GraphicsDeviceType.Direct3D11,
                SystemInfo.usesReversedZBuffer, _sdr, Screen.fullScreenMode == FullScreenMode.ExclusiveFullScreen) is { } displayIssue)
            {
                Stop();
                Waiting(displayIssue);
                return;
            }
            bool reflexOn = (_current.IsIntel() || _warpRequested) && SystemInfo.graphicsDeviceVendorID == 0x10de &&
                EFT.UI.ItemUiContext.Instance?.SettingsManager?.Graphics?.Settings?.NVidiaReflex is { } reflex &&
                reflex.Value != EFT.Settings.Graphics.ENvidiaReflexMode.Off;
            if (_current.IsIntel() && reflexOn)
            {
                Stop();
                if (!_reflexWarning) Log.LogWarning(Availability.ReflexIssue);
                _reflexWarning = true;
                Waiting(Availability.ReflexIssue);
                return;
            }
            _reflexWarning = false;
            bool warp = false;
            if (_warpRequested)
            {
                var issue = _warpFailure ?? Availability.WarpIssue(_current, _dlaa != null, _warpInstalled, _hud.Value, reflexOn);
                if (issue != _warpIssue)
                {
                    if (issue != null) Log.LogWarning($"Frame Warp inactive. {issue}");
                    _feedback.WarpStatus = issue ?? "";
                    _warpIssue = issue;
                }
                warp = issue == null;
                if (!warp && _current == GenerationMode.Off)
                {
                    Stop();
                    Waiting(issue!);
                    return;
                }
            }
            if (!Application.isFocused)
            {
                PauseCapture("Waiting for the game to regain focus.");
                return;
            }
            // CameraManagerRs.IsActive can throw while the camera is being created.
            if (!CameraManager.Exist || CameraManager.Instance is not { } manager ||
                manager.Camera is not { } cam || !cam || !cam.isActiveAndEnabled)
            {
                PauseCapture("Waiting for the raid camera.");
                return;
            }
            var data = RenderStackDataContainer.Instance;
            var renderer = manager.TryCast<CameraManagerRs>()?._renderStack?.FindRenderer(cam);
            if (renderer == null || !data || renderer.CameraType != data.FpsCamera || renderer._context == null)
            {
                PauseCapture("Waiting for the first-person RenderStack camera.");
                return;
            }
            var upscaler = renderer._upscaler;
            var dlss = upscaler?.TryCast<DlssUpscaler>();
            var fsr = upscaler?.TryCast<Fsr3Upscaler>();
            if (Availability.UpscalerIssue(dlss != null, fsr != null) is { } upscalerIssue)
            {
                // RenderStack can drop the upscaler temporarily while replacing a camera.
                var graphics = EFT.UI.ItemUiContext.Instance?.SettingsManager?.Graphics?.Settings;
                if (graphics is { DLSSEnabled: false, FSR3Enabled: false })
                {
                    Stop();
                    Waiting(upscalerIssue);
                }
                else PauseCapture("Waiting for the raid upscaler.");
                return;
            }
            var size = renderer._context.GetInputSize();
            int w = Screen.width, h = Screen.height;
            if (size.x < 128 || size.y < 128 || size.x > w || size.y > h)
            {
                PauseCapture("Waiting for stable camera dimensions.");
                return;
            }
            var format = new CaptureFormat(w, h, size.x, size.y, dlss != null, _hud.Value, warp);
            // A camera switch can report a temporary input size for one frame.
            // Don't submit mismatched textures or rebuild until the change persists.
            if (_capture != null && _capture.Format != format && _pendingFormat != format)
            {
                PauseCapture("Waiting for the new capture dimensions to settle.");
                _pendingFormat = format;
                return;
            }
            _pendingFormat = null;
            if (_capture == null || _capture.Format != format)
            {
                Stop();
                // FSR 3 has its own reference to the depth/motion copy material.
                // Avoid depending on the availability of DLSS profiles on Radeon.
                var material = fsr?._fsrSettings?._commonSettings?._copyDlssResources;
                var shader = material && material!.passCount == 1 ? material.shader : null;
                if (!shader || !shader!.isSupported)
                    shader = data.DlssQuality?.TryCast<DlssProfile>()?.CopyShader;
                if (shader == null || !shader || !shader.isSupported)
                    throw new InvalidOperationException("EFT motion and depth copy shader unavailable.");
                _bridge ??= new Bridge();
                _capture = new Capture(_bridge, format, _current);
                if (_debugLogging.Value)
                    Log.LogInfo($"Starting {_current} capture, {size.x}x{size.y} to {w}x{h}, separate HUD {_hud.Value}.");
                _capture.Initialize(GetForegroundWindow(), shader);
                if (_bridge.D3D11Output)
                    Log.LogInfo("RTSS detected. Using Direct3D 11 for final presentation.");
                if (warp)
                {
                    _lastWarp = default;
                    _warpReport = 0;
                    _feedback.WarpStatus = "Ready. Waiting for a newer camera rotation.";
                    Log.LogInfo($"NVIDIA Frame Warp initialized. Frame generation mode: {_current}.");
                }
                _sent = 0;
                _startupFrames = 0;
                _report = 0;
                _feedback.Wait(_current, "Waiting for camera frames.");
                if (_debugLogging.Value)
                {
                    string source = dlss == null ? "FSR 3" : dlss._profile._quality == Dlaa.Native ? "DLAA" : "DLSS";
                    Log.LogInfo($"Initialized {_current} with {source}.");
                }
            }
            _jitter = dlss?._jitterMath ?? fsr?._jitterMath;
            var stats = _capture.Stats;
            if (stats.Failed != 0) throw new InvalidOperationException(_bridge!.Error());
            if (stats.RequireCopy != 0 && !_capture.UseBlit)
            {
                if (_debugLogging.Value)
                    Log.LogInfo("Direct display target unavailable. Switching to the Unity end-of-frame copy.");
                _capture.UseBlit = true;
            }
            // Treat UI changes like scope changes. The unscaled frame interval
            // and the first-person camera remain usable even at zero time scale.
            _view = new RaidView(manager.OpticCameraManager?.Camera?.isActiveAndEnabled == true,
                player.IsInventoryOpened || (Cursor.visible && Cursor.lockState != CursorLockMode.Locked) ||
                Time.timeScale <= 0);
            // A menu can cover the first camera before it has rendered anything.
            if (!_view.Menu && _startupFrames > 120 && (stats.Captures == 0 || stats.Originals == 0))
                throw new InvalidOperationException($"No completed camera frames ({stats}).");
            float now = Time.realtimeSinceStartup;
            _feedback.Observe(_current, stats, now);
            if (!_current.IsIntel()) _counter?.Refresh(_bridge!, now, _debugLogging.Value);
            else _counter?.Clear();
            if (_debugLogging.Value) Report(stats, now);
            if (warp && now >= _warpReport)
            {
                var counters = _bridge!.WarpStats;
                _warpReport = now + 1;
                if (counters.Originals != _lastWarp.Originals || counters.Extras != _lastWarp.Extras)
                {
                    if (_lastWarp.Originals == 0 && _lastWarp.Extras == 0)
                        Log.LogInfo("NVIDIA Frame Warp applied to the raid camera.");
                    _lastWarp = counters;
                    _feedback.WarpStatus = $"Warped this session: {counters.Originals} real and {counters.Extras} generated frames.";
                }
            }
            _capture.Attach(cam, _view);
            _prepared = Time.frameCount;
            State(_view.Menu ? "Capturing in-raid menu frames." : "Capturing first-person frames.");
        }
        catch (Exception ex) { Fail(ex); }
    }

    private void Report(Stats stats, float now)
    {
        if (now < _report) return;
        var display = _bridge!.Display;
        bool first = _report == 0;
        if (!first)
        {
            float seconds = now - _sampleStart;
            float input = (_sent - _previousSent) / seconds;
            float real = (stats.Originals - _previous.Originals) / seconds;
            float extra = (stats.Extras - _previous.Extras) / seconds;
            int seen = display.Observed - _previousDisplay.Observed;
            string samples = _current.IsIntel() ? "counts reported by the Intel XeSS-FG proxy" : seen > 0
                ? $"DXGI sampled {seen} distinct frames including {display.Midpoints - _previousDisplay.Midpoints} generated"
                : "no DXGI display samples";
            string refresh = display.Hz > 0 ? $"{display.Hz} Hz" : "unknown refresh";
            if (_current == GenerationMode.DLSSDynamic && display.TargetFps > 0)
                refresh += $", Dynamic target {display.TargetFps} FPS, latest {display.Multiplier}x";
            if (_capture!.Format.FrameWarp)
                refresh += $", Frame Warp evaluations this session: {_lastWarp.Originals} real + {_lastWarp.Extras} generated";
            var timing = _bridge.Timing;
            if (timing.Seconds > 0)
                refresh += $", submit intervals {timing.P95Ms:F2} ms p95, {timing.LongestMs:F2} ms max";
            if (timing.InputSamples > 0)
                refresh += $", input to original {timing.InputToPresentMs:F2} ms over {timing.InputSamples} originals " +
                    $"(game {timing.GameMs:F2}, render callback {timing.RenderMs:F2}, queue {timing.QueueMs:F2}, " +
                    $"worker and pacing {timing.WorkerMs:F2} ms)";
            Log.LogInfo($"Last {seconds:F1}s on {refresh}: {input:F1} game frames/s, {real+extra:F1} submitted/s " +
                $"({real:F1} real + {extra:F1} generated), {stats.Dropped - _previous.Dropped} dropped, {samples}. " +
                $"Session: {stats}, scope changes {_capture!.ScopeChanges}.");
        }
        _previousSent = _sent;
        _previous = stats;
        _previousDisplay = display;
        _sampleStart = now;
        _report = now + (first ? 1 : 5);
    }

    internal void EndFrame()
    {
        if (_prepared != Time.frameCount || _capture == null || _mode.Value != _current) return;
        try
        {
            // Async UI and timeline updates can start playback after LateUpdate.
            if (CapturePlayer() == null) return;
            if (!_capture.EndFrame(_jitter?.JitterPixelSpace ?? Vector2.zero, _view, _targetFps.Value)) return;
            ++_sent;
            if (!_view.Menu && _startupFrames <= 120) ++_startupFrames;
        }
        catch (Exception ex) { Fail(ex); }
    }

    private void Fail(Exception ex)
    {
        if (_capture?.Format.FrameWarp == true)
        {
            _warpFailure = _warpIssue = $"Frame Warp suspended. {ex.Message.Split('\n')[0]} Toggle Frame Warp off and on to retry.";
            _feedback.WarpStatus = _warpFailure;
            Log.LogWarning($"{_warpFailure} Continuing without Frame Warp.");
            Stop();
            return;
        }
        _failed = true;
        _feedback.Wait(_current, $"Capture suspended. {ex.Message.Split('\n')[0]} Switch off and on to retry.");
        Log.LogError($"Frame generation suspended. Switch off and on to retry. {ex}");
        Stop();
    }

    private void Stop()
    {
        _counter?.Clear();
        var old = _capture;
        _capture = null;
        _pendingFormat = null;
        _jitter = null;
        if (old == null) return;
        if (old.Format.FrameWarp && _warpIssue == null) _feedback.WarpStatus = "";
        if (_debugLogging.Value)
            Log.LogInfo($"Closing frame generation session. {old.Stats}, scope changes {old.ScopeChanges}.");
        try { old.Dispose(); }
        catch (Exception ex) { Log.LogError(ex); }
    }

    internal void Shutdown()
    {
        Stop();
        _counter?.Dispose();
        _counter = null;
        _menu?.Dispose();
        _menu = null;
        _dlaa?.Dispose();
        _dlaa = null;
        InputTiming.Uninstall();
    }
}

public sealed class FrameDriver(IntPtr pointer) : MonoBehaviour(pointer)
{
    internal Plugin? Owner;
    private void Update() => Owner?.Update();
    private void LateUpdate() => Owner?.Prepare();
    [HideFromIl2Cpp]
    internal IEnumerator CaptureLoop()
    {
        var wait = new WaitForEndOfFrame();
        while (Owner != null)
        {
            yield return wait;
            Owner?.EndFrame();
        }
    }
    private void OnApplicationQuit() => OnDestroy();
    private void OnDestroy() { Owner?.Shutdown(); Owner = null; }
}

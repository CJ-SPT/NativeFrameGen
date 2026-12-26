using System;
using System.Collections;
using System.IO;
using System.Runtime.InteropServices;
using BepInEx;
using BepInEx.Configuration;
using Comfort.Common;
using EFT;
using EFT.CameraControl;
using EFT.Settings;
using HarmonyLib;
using UnityEngine;
using UnityEngine.Rendering;

namespace NativeFrameGen;

[BepInPlugin(Id, "Native Frame Generation", "1.2.1")]
[BepInDependency("com.SPT.core", "4.1.0")]
[BepInDependency(HollywoodCam.Id, BepInDependency.DependencyFlags.SoftDependency)]
public sealed class Plugin : BaseUnityPlugin
{
    private const string Id = "com.cj.nativeframegen";
    private ConfigEntry<bool> _hud = null!;
    private ConfigEntry<bool> _warp = null!;
    private bool _warpInstalled, _warpRequested;
    private string? _warpFailure, _warpIssue;
    private WarpStats _lastWarp;
    private float _warpReport;
    private bool _warpCapable;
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
    private bool _failed, _sdr;
    private RaidView _view;
    private HollywoodCam? _hollywood;
    private bool _reflexWarning;
    private int _prepared = -1, _sent, _startupFrames;
    private int _previousSent;
    private float _report, _sampleStart;
    private Stats _previous;
    private DisplayStats _previousDisplay;
    private string? _state;

    [DllImport("user32.dll")]
    private static extern nint GetForegroundWindow();

    private void Awake()
    {
        if (Application.isBatchMode) return;
        _hollywood = HollywoodCam.Detect(Logger);
        _counter = new RaidCounter(Logger);
        int max = 0;
        try
        {
            if (SystemInfo.graphicsDeviceVendorID == 0x10de)
            {
                _bridge = new Bridge();
                max = _bridge.NvidiaMaximum((uint)SystemInfo.graphicsDeviceID);
                Logger.LogInfo(max >= 2 ? $"NVIDIA DLSS Frame Generation available up to {max}x." :
                    "NVIDIA DLSS Frame Generation unavailable. Check driver, GPU and GPU scheduling.");
            }
        }
        catch (Exception ex) { Logger.LogWarning($"NVIDIA modes unavailable. AMD FSR remains selectable. {ex.Message}"); }
        int maxIntel = 0;
        try
        {
            _bridge ??= new Bridge();
            maxIntel = _bridge.IntelMaximum((uint)SystemInfo.graphicsDeviceVendorID, (uint)SystemInfo.graphicsDeviceID);
            Logger.LogInfo(maxIntel >= 2 ? $"Intel XeSS Frame Generation available up to {maxIntel}x." :
                "Intel XeSS Frame Generation unavailable on this GPU or driver.");
        }
        catch (Exception ex) { Logger.LogWarning($"Intel XeSS modes unavailable. {ex.Message}"); }
        var choices = Availability.Modes(max, maxIntel);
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
        // The Unity player declares its output mode in boot.config before the game loads.
        string boot = Path.Combine(Application.dataPath, "boot.config");
        _sdr = File.Exists(boot) && Array.Exists(File.ReadAllLines(boot),
            line => line.Trim().Equals("hdr-display-enabled=0", StringComparison.OrdinalIgnoreCase));
        var dlaa = Availability.BindDlaa(Config);
        bool offerDlaa = SystemInfo.graphicsDeviceVendorID == 0x10de &&
                         SystemInfo.graphicsDeviceType == GraphicsDeviceType.Direct3D11;
        var harmony = new Harmony(Id);
        if (offerDlaa)
        {
            try
            {
                var renderer = new Dlaa(dlaa, _debugLogging, Logger);
                renderer.Install(harmony);
                _dlaa = renderer;
            }
            catch (Exception ex) { Logger.LogWarning($"DLAA unavailable. {ex}"); }
        }
        _warp = Availability.BindWarp(Config);
        _warpCapable = offerDlaa;
        _warpInstalled = _warpCapable && Bridge.HasWarpFile;
        _menu = new GraphicsMenu(_mode, choices, Logger, _sdr, _debugLogging, dlaa, _dlaa, _targetFps, _feedback,
            _warp, _hud, _warpCapable, _warpInstalled);
        try { _menu.Install(harmony); }
        catch (Exception ex)
        {
            _menu = null;
            Logger.LogWarning($"Graphics menu unavailable. Use BepInEx Configuration Manager. {ex}");
        }
        InputTiming.Install(harmony, Logger);
        StartCoroutine(CaptureLoop());
        Logger.LogInfo($"Native Frame Generation for SPT 4.1 loaded. Frame generation mode: {_mode.Value}.");
    }

    private void Waiting(string state)
    {
        _feedback.Wait(_current, state);
        State(state);
    }

    // Keep the GPU session through temporary gaps, even when the camera
    // or the raid upscaler is unavailable for an extended period.
    private void PauseCapture(string state)
    {
        _prepared = -1;
        _feedback.ThirdPerson = false;
        if (_capture != null && !_current.IsIntel()) _counter?.Refresh(null, Time.realtimeSinceStartup);
        _capture?.Pause();
        _pendingFormat = null;
        _report = 0;
        _startupFrames = 0;
        _feedback.Wait(_current, state, paused: _capture != null);
        State(state);
    }

    private void State(string state)
    {
        if (!_debugLogging.Value || _state == state) return;
        _state = state;
        Logger.LogInfo(state);
    }

    private void Update()
    {
        _capture?.BeginSimulation();
        _menu?.Update();
        _dlaa?.Update(_menu?.ObservingDlaa == true);
    }

    private Player? CapturePlayer()
    {
        var raid = RaidContext.Read();
        if (raid.CanRender) return raid.Player;
        if (raid.Player == null)
        {
            Stop();
            Waiting(raid.Reason ?? "Waiting for an active raid.");
        }
        else PauseCapture(raid.Reason!);
        return null;
    }

    private void LateUpdate()
    {
        if (_mode == null) return;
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
                if (_current == GenerationMode.Off && !_warpRequested) _bridge?.Stop();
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
                Singleton<SettingsManager>.Instantiated &&
                Singleton<SettingsManager>.Instance.Graphics?.Settings?.NVidiaReflex is { } reflex &&
                reflex.Value != EFT.Settings.Graphics.ENvidiaReflexMode.Off;
            if (_current.IsIntel() && reflexOn)
            {
                Stop();
                if (!_reflexWarning) Logger.LogWarning(Availability.ReflexIssue);
                _reflexWarning = true;
                Waiting(Availability.ReflexIssue);
                return;
            }
            _reflexWarning = false;
            bool warp = false;
            if (_warpRequested)
            {
                var issue = _warpFailure ?? Availability.WarpIssue(_current, _warpCapable, _warpInstalled, _hud.Value, reflexOn);
                if (issue != _warpIssue)
                {
                    if (issue != null) Logger.LogWarning($"Frame Warp inactive. {issue}");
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
            bool thirdPerson = false;
            bool supported = _hollywood?.TryRead(player, out thirdPerson) ?? player.FirstPersonPointOfView;
            // Instance creates a new manager if called before the game has one.
            if (!supported || !CameraManager.Exist || CameraManager.Instance is not { } manager ||
                manager.Camera is not { } cam || !cam || !cam.isActiveAndEnabled)
            {
                PauseCapture("Waiting for the local raid camera.");
                return;
            }
            var ssaa = manager.SSAA;
            var impl = manager._ssaaImpl;
            if (!ssaa || !impl || impl.gameObject != cam.gameObject || !impl.isActiveAndEnabled)
            {
                PauseCapture("Waiting for the raid camera's upscaler.");
                return;
            }
            bool dlss = impl.IsUsingDLSS();
            if (Availability.UpscalerIssue(dlss, impl.UsesFSR3Upscaler()) is { } upscalerIssue)
            {
                // SSAA can be between render states even when the user has
                // left upscaling enabled. Check the applied graphics settings.
                if (Singleton<SettingsManager>.Instantiated &&
                    Singleton<SettingsManager>.Instance.Graphics?.Settings is { DLSSEnabled: false, FSR3Enabled: false })
                {
                    Stop();
                    Waiting(upscalerIssue);
                }
                else PauseCapture("Waiting for the raid upscaler.");
                return;
            }
            var size = new Vector2Int(ssaa.GetInputWidth(), ssaa.GetInputHeight());
            int w = Screen.width, h = Screen.height;
            if (size.x < 128 || size.y < 128 || size.x > w || size.y > h)
            {
                PauseCapture("Waiting for stable camera dimensions.");
                return;
            }
            var format = new CaptureFormat(w, h, size.x, size.y, dlss, _hud.Value, warp);
            // SSAA can report camera dimensions for a frame while switching targets.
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
                _bridge ??= new Bridge();
                _capture = new Capture(_bridge, format, _current);
                if (_debugLogging.Value)
                    Logger.LogInfo($"Starting {_current} capture, {size.x}x{size.y} to {w}x{h}, separate HUD {_hud.Value}.");
                _capture.Initialize(GetForegroundWindow());
                if (warp)
                {
                    _lastWarp = default;
                    _warpReport = 0;
                    _feedback.WarpStatus = "Ready. Waiting for a newer camera rotation.";
                    Logger.LogInfo($"NVIDIA Frame Warp initialized. Frame generation mode: {_current}.");
                }
                _sent = 0;
                _startupFrames = 0;
                _report = 0;
                _feedback.Wait(_current, "Waiting for camera frames.");
                if (_debugLogging.Value)
                {
                    string source = !dlss ? "FSR 3" : impl.DLSSQualityNext == Dlaa.Native ? "DLAA" : "DLSS";
                    Logger.LogInfo($"Initialized {_current} with {source}.");
                }
            }
            var stats = _capture.Stats;
            if (stats.Failed != 0) throw new InvalidOperationException(_bridge!.Error());
            if (stats.RequireCopy != 0 && !_capture.UseBlit)
            {
                if (_debugLogging.Value)
                    Logger.LogInfo("Direct display target unavailable. Switching to the Unity end-of-frame copy.");
                _capture.UseBlit = true;
            }
            // Inventory blur can outlast the inventory flag. Only reset history
            // at the edges, and keep using the unscaled frame time in menus.
            _view = new RaidView(manager.OpticCameraManager?.Camera?.isActiveAndEnabled == true,
                player.IsInventoryOpened || impl.InventoryBlurIsEnabled ||
                (Cursor.visible && Cursor.lockState != CursorLockMode.Locked) || Time.timeScale <= 0, thirdPerson);
            if (!_view.Menu && _startupFrames > 120 && (stats.Captures == 0 || stats.Originals == 0))
                throw new InvalidOperationException($"No completed camera frames ({stats}).");
            if (!_capture.Attach(cam, impl, _view))
            {
                PauseCapture("Waiting for the camera's depth and motion copy pass.");
                return;
            }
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
                        Logger.LogInfo("NVIDIA Frame Warp applied to the raid camera.");
                    _lastWarp = counters;
                    _feedback.WarpStatus = $"Warped this session: {counters.Originals} real and {counters.Extras} generated frames.";
                }
            }
            _prepared = Time.frameCount;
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
            Logger.LogInfo($"Last {seconds:F1}s on {refresh}: {input:F1} game frames/s, {real+extra:F1} submitted/s " +
                $"({real:F1} real + {extra:F1} generated), {stats.Dropped - _previous.Dropped} dropped, {samples}. " +
                $"Session: {stats}, scope changes {_capture!.ScopeChanges}.");
        }
        _previousSent = _sent;
        _previous = stats;
        _previousDisplay = display;
        _sampleStart = now;
        _report = now + (first ? 1 : 5);
    }

    private void EndFrame()
    {
        if (_prepared != Time.frameCount || _capture == null || _mode.Value != _current) return;
        try
        {
            // Async UI and timeline updates can start playback after LateUpdate.
            if (CapturePlayer() is not { } player) return;
            // HollywoodCam can toggle POV or enter first-person ADS in the
            // camera controller's LateUpdate, after we attached our passes.
            if (_hollywood != null)
            {
                if (!_hollywood.TryRead(player, out bool thirdPerson) ||
                    !CameraManager.Exist || CameraManager.Instance is not { } manager)
                {
                    PauseCapture("Waiting for the local raid camera.");
                    return;
                }
                _view = _view with
                {
                    ThirdPerson = thirdPerson,
                    Scoped = manager.OpticCameraManager?.Camera?.isActiveAndEnabled == true
                };
            }
            if (!_capture.EndFrame(_view, _targetFps.Value)) return;
            _feedback.ThirdPerson = _view.ThirdPerson && _capture.Format.FrameWarp;
            State(_view.Menu ? "Capturing in-raid menu frames." :
                _view.ThirdPerson ? "Capturing HollywoodCam third-person frames." : "Capturing first-person frames.");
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
            Logger.LogWarning($"{_warpFailure} Continuing without Frame Warp.");
            Stop();
            _bridge?.Stop();
            return;
        }
        _failed = true;
        _feedback.Wait(_current, $"Capture suspended. {ex.Message.Split('\n')[0]} Switch off and on to retry.");
        Logger.LogError($"Frame generation suspended. Switch off and on to retry. {ex}");
        Stop();
        _bridge?.Stop();
    }

    private void Stop()
    {
        _feedback.ThirdPerson = false;
        _counter?.Clear();
        var old = _capture;
        _capture = null;
        _pendingFormat = null;
        if (old == null) return;
        if (old.Format.FrameWarp && _warpIssue == null) _feedback.WarpStatus = "";
        if (_debugLogging.Value)
            Logger.LogInfo($"Closing frame generation session. {old.Stats}, scope changes {old.ScopeChanges}.");
        try { old.Dispose(); }
        catch (Exception ex) { Logger.LogError(ex); }
    }

    private IEnumerator CaptureLoop()
    {
        var wait = new WaitForEndOfFrame();
        while (true)
        {
            yield return wait;
            EndFrame();
        }
    }

    private void OnApplicationQuit() => OnDestroy();

    private void OnDestroy()
    {
        Stop();
        _bridge?.Stop();
        _bridge = null;
        _counter?.Dispose();
        _counter = null;
        InputTiming.Uninstall();
        _menu?.Dispose();
        _menu = null;
        _dlaa?.Dispose();
        _dlaa = null;
    }
}

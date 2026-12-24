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

[BepInPlugin(Id, "Native Frame Generation", "1.1.1")]
[BepInDependency("com.SPT.core", "4.1.0")]
public sealed class Plugin : BaseUnityPlugin
{
    private const string Id = "com.cj.nativeframegen";
    private ConfigEntry<bool> _hud = null!;
    private ConfigEntry<bool> _debugLogging = null!;
    private ConfigEntry<int> _targetFps = null!;
    private ModeSetting _mode = null!;
    private GenerationMode _current;
    private GraphicsMenu? _menu;
    private readonly FrameFeedback _feedback = new();
    private Dlaa? _dlaa;
    private Bridge? _bridge;
    private Capture? _capture;
    private bool _failed, _sdr, _scoped;
    private bool _reflexWarning;
    private int _prepared = -1, _sent;
    private int _previousSent;
    private float _report, _pauseTime, _sampleStart;
    private Stats _previous;
    private DisplayStats _previousDisplay;
    private string? _state;

    [DllImport("user32.dll")]
    private static extern nint GetForegroundWindow();

    private void Awake()
    {
        if (Application.isBatchMode) return;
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
        _menu = new GraphicsMenu(_mode, choices, Logger, _sdr, _debugLogging, dlaa, _dlaa, _targetFps, _feedback);
        try { _menu.Install(harmony); }
        catch (Exception ex)
        {
            _menu = null;
            Logger.LogWarning($"Graphics menu unavailable. Use BepInEx Configuration Manager. {ex}");
        }
        StartCoroutine(CaptureLoop());
        Logger.LogInfo($"Native Frame Generation for SPT 4.1 loaded. Frame generation mode: {_mode.Value}.");
    }

    private void Waiting(string state, bool paused = false)
    {
        _feedback.Wait(_current, state, paused);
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

    private void LateUpdate()
    {
        if (_mode == null) return;
        _prepared = -1;
        try
        {
            if (_current != _mode.Value)
            {
                Stop();
                _reflexWarning = false;
                _failed = false;
                _current = _mode.Value;
                if (_current == GenerationMode.Off) _bridge?.Stop();
            }
            if (_current == GenerationMode.Off)
            {
                Waiting("Frame generation off.");
                return;
            }
            if (_failed) return;
            if (!Singleton<GameWorld>.Instantiated || Singleton<GameWorld>.Instance is not { } world ||
                world is HideoutGameWorld || world.MainPlayer is not { IsYourPlayer: true, FirstPersonPointOfView: true } player)
            {
                Stop();
                Waiting("Waiting for an active first-person raid.");
                return;
            }
            // Instance creates a new manager if called before the game has one.
            if (!CameraManager.Exist || CameraManager.Instance is not { } manager || !manager.Camera)
            {
                Stop();
                Waiting("Waiting for the raid camera.");
                return;
            }
            if (Availability.DisplayIssue(SystemInfo.graphicsDeviceType == GraphicsDeviceType.Direct3D11,
                SystemInfo.usesReversedZBuffer, _sdr, Screen.fullScreenMode == FullScreenMode.ExclusiveFullScreen) is { } displayIssue)
            {
                Stop();
                Waiting(displayIssue);
                return;
            }
            var cam = manager.Camera;
            if (_current.IsIntel() && SystemInfo.graphicsDeviceVendorID == 0x10de &&
                Singleton<SettingsManager>.Instantiated &&
                Singleton<SettingsManager>.Instance.Graphics?.Settings?.NVidiaReflex is { } reflex &&
                reflex.Value != EFT.Settings.Graphics.ENvidiaReflexMode.Off)
            {
                Stop();
                if (!_reflexWarning) Logger.LogWarning(Availability.ReflexIssue);
                _reflexWarning = true;
                Waiting(Availability.ReflexIssue);
                return;
            }
            _reflexWarning = false;
            if (!Application.isFocused || !cam || !cam.isActiveAndEnabled || player.IsInventoryOpened ||
                (Cursor.visible && Cursor.lockState != CursorLockMode.Locked) || Time.timeScale <= 0)
            {
                if (_capture != null)
                {
                    _capture.Pause();
                    _report = 0;
                    if (_pauseTime == 0) _pauseTime = Time.realtimeSinceStartup;
                    if (Time.realtimeSinceStartup - _pauseTime > 10) Stop();
                }
                Waiting("Paused for UI, focus or inactive camera.", paused: true);
                return;
            }
            _pauseTime = 0;
            var ssaa = manager.SSAA;
            var impl = manager._ssaaImpl;
            if (!ssaa || !impl || impl.gameObject != cam.gameObject || !impl.isActiveAndEnabled)
            {
                Stop();
                Waiting("Waiting for the first-person camera's upscaler.");
                return;
            }
            bool dlss = impl.IsUsingDLSS();
            if (Availability.UpscalerIssue(dlss, impl.UsesFSR3Upscaler()) is { } upscalerIssue)
            {
                Stop();
                Waiting(upscalerIssue);
                return;
            }
            var size = new Vector2Int(ssaa.GetInputWidth(), ssaa.GetInputHeight());
            int w = Screen.width, h = Screen.height;
            if (size.x < 128 || size.y < 128 || size.x > w || size.y > h)
            {
                Stop();
                Waiting("Waiting for stable camera dimensions.");
                return;
            }
            if (_capture == null || !_capture.Matches(cam,w,h,size,dlss,_hud.Value))
            {
                Stop();
                _bridge ??= new Bridge();
                _capture = new Capture(_bridge, cam,w,h,size,dlss,_hud.Value,_current);
                if (_debugLogging.Value)
                    Logger.LogInfo($"Starting {_current} capture, {size.x}x{size.y} to {w}x{h}, separate HUD {_hud.Value}.");
                _capture.Initialize(GetForegroundWindow(), impl);
                _sent = 0;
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
            if (_sent > 120 && (stats.Captures == 0 || stats.Originals == 0))
                throw new InvalidOperationException($"No completed camera frames ({stats}).");
            float now = Time.realtimeSinceStartup;
            _feedback.Observe(_current, stats, now);
            if (_debugLogging.Value) Report(stats, now);
            // The optic is a second camera composited into the first-person view.
            // Keep capturing the main camera while aiming, including the two transitions.
            _scoped = manager.OpticCameraManager?.Camera?.isActiveAndEnabled == true;
            _capture.Attach();
            _prepared = Time.frameCount;
            State("Capturing first-person frames.");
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
            _capture.EndFrame(_scoped, _targetFps.Value);
            ++_sent;
        }
        catch (Exception ex) { Fail(ex); }
    }

    private void Fail(Exception ex)
    {
        _failed = true;
        _feedback.Wait(_current, $"Capture suspended. {ex.Message.Split('\n')[0]} Switch off and on to retry.");
        Logger.LogError($"Frame generation suspended. Switch off and on to retry. {ex}");
        Stop();
        _bridge?.Stop();
    }

    private void Stop()
    {
        var old = _capture;
        _capture = null;
        _pauseTime = 0;
        if (old == null) return;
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
        _menu?.Dispose();
        _menu = null;
        _dlaa?.Dispose();
        _dlaa = null;
    }
}

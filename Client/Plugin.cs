using System;
using System.Collections;
using System.IO;
using System.Runtime.InteropServices;
using BepInEx;
using BepInEx.Configuration;
using BepInEx.Unity.IL2CPP;
using BepInEx.Unity.IL2CPP.Utils.Collections;
using Comfort.Common;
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

[BepInPlugin(Id, "Native Frame Generation", "1.0.0")]
[BepInDependency("com.sptushonka.core", "5.0.0")]
public sealed class Plugin : BasePlugin
{
    private const string Id = "com.cj.nativeframegen";
    private ConfigEntry<bool> _hud = null!;
    private ConfigEntry<bool> _debugLogging = null!;
    private ModeSetting _mode = null!;
    private GenerationMode _current;
    private GraphicsMenu? _menu;
    private Dlaa? _dlaa;
    private Bridge? _bridge;
    private Capture? _capture;
    private JitterMath? _jitter;
    private bool _failed, _sdr, _scoped;
    private int _prepared = -1, _sent;
    private int _previousSent;
    private float _report, _pauseTime, _sampleStart;
    private Stats _previous;
    private DisplayStats _previousDisplay;
    private string? _state;

    [DllImport("user32.dll")]
    private static extern nint GetForegroundWindow();

    public override void Load()
    {
        if (Application.isBatchMode) return;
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
        catch (Exception ex) { Log.LogWarning($"NVIDIA modes unavailable. AMD FSR remains selectable. {ex.Message}"); }
        var choices = Availability.Modes(max);
        _mode = new ModeSetting(Config, choices);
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
        _menu = new GraphicsMenu(_mode, choices, Log, _sdr, _debugLogging, dlaa, _dlaa);
        _menu.Install(harmony);
        _dlaa?.Install(harmony);
        var driver = AddComponent<FrameDriver>();
        driver.Owner = this;
        driver.StartCoroutine(driver.CaptureLoop().WrapToIl2Cpp());
        Log.LogInfo($"Graphics menu integration ready. Frame generation mode: {_mode.Value}.");
    }

    private void State(string state)
    {
        if (!_debugLogging.Value || _state == state) return;
        _state = state;
        Log.LogInfo(state);
    }

    internal void Update()
    {
        _menu?.Update();
        _dlaa?.Update(_menu?.ObservingDlaa == true);
    }

    internal void Prepare()
    {
        _prepared = -1;
        try
        {
            if (_current != _mode.Value)
            {
                Stop();
                _failed = false;
                _current = _mode.Value;
            }
            if (_current == GenerationMode.Off)
            {
                State("Frame generation off.");
                return;
            }
            if (_failed) return;
            if (!Singleton<GameWorld>.Instantiated || Singleton<GameWorld>.Instance is not { } world ||
                world.TryCast<HideoutGameWorld>() != null || world.MainPlayer is not { IsYourPlayer: true } player ||
                !CameraManager.Exist || CameraManager.Instance is not { IsActive: true } manager)
            {
                Stop();
                State("Waiting for an active raid.");
                return;
            }
            if (Availability.DisplayIssue(SystemInfo.graphicsDeviceType == GraphicsDeviceType.Direct3D11,
                SystemInfo.usesReversedZBuffer, _sdr, Screen.fullScreenMode == FullScreenMode.ExclusiveFullScreen) is { } displayIssue)
            {
                Stop();
                State(displayIssue);
                return;
            }
            var cam = manager.Camera;
            if (!Application.isFocused || !cam || !cam.isActiveAndEnabled || player.IsInventoryOpened ||
                Cursor.visible || Time.timeScale <= 0)
            {
                if (_capture != null)
                {
                    _capture.Pause();
                    _report = 0;
                    if (_pauseTime == 0) _pauseTime = Time.realtimeSinceStartup;
                    if (Time.realtimeSinceStartup - _pauseTime > 10) Stop();
                }
                State("Paused for UI, focus or inactive camera.");
                return;
            }
            _pauseTime = 0;
            var data = RenderStackDataContainer.Instance;
            var renderer = manager.TryCast<CameraManagerRs>()?._renderStack?.FindRenderer(cam);
            if (renderer == null || !data || renderer.CameraType != data.FpsCamera)
            {
                Stop();
                State("Waiting for the first-person RenderStack camera.");
                return;
            }
            var upscaler = renderer._upscaler;
            var dlss = upscaler?.TryCast<DlssUpscaler>();
            var fsr = upscaler?.TryCast<Fsr3Upscaler>();
            if (Availability.UpscalerIssue(dlss != null, fsr != null) is { } upscalerIssue)
            {
                Stop();
                State(upscalerIssue);
                return;
            }
            _jitter = dlss?._jitterMath ?? fsr?._jitterMath;
            var size = renderer._context.GetInputSize();
            int w = Screen.width, h = Screen.height;
            if (size.x < 128 || size.y < 128 || size.x > w || size.y > h)
            {
                Stop();
                State("Waiting for stable camera dimensions.");
                return;
            }
            if (_capture == null || !_capture.Matches(cam,w,h,size,dlss != null,_hud.Value))
            {
                Stop();
                var shader = data.DlssQuality?.TryCast<DlssProfile>()?.CopyShader;
                if (shader == null || !shader || !shader.isSupported)
                    throw new InvalidOperationException("EFT motion and depth copy shader unavailable.");
                _bridge ??= new Bridge();
                _capture = new Capture(_bridge, cam,w,h,size,dlss != null,_hud.Value,_current);
                _capture.Initialize(GetForegroundWindow(), shader);
                _sent = 0;
                _report = 0;
                if (_debugLogging.Value)
                {
                    string source = dlss == null ? "FSR 3" : dlss._profile._quality == Dlaa.Native ? "DLAA" : "DLSS";
                    Log.LogInfo($"Initialized {_current}, {size.x}x{size.y} to {w}x{h}, {source}, separate HUD {_hud.Value}.");
                }
            }
            var stats = _capture.Stats;
            if (stats.Failed != 0) throw new InvalidOperationException(_bridge!.Error());
            if (stats.RequireCopy != 0 && !_capture.UseBlit)
            {
                if (_debugLogging.Value)
                    Log.LogInfo("Direct display target unavailable. Switching to the Unity end-of-frame copy.");
                _capture.UseBlit = true;
            }
            if (_sent > 120 && (stats.Captures == 0 || stats.Originals == 0))
                throw new InvalidOperationException($"No completed camera frames ({stats}).");
            if (_debugLogging.Value) Report(stats, Time.realtimeSinceStartup);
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
            string samples = seen > 0
                ? $"DXGI sampled {seen} distinct frames including {display.Midpoints - _previousDisplay.Midpoints} generated"
                : "no DXGI display samples";
            string refresh = display.Hz > 0 ? $"{display.Hz} Hz" : "unknown refresh";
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
            _capture.EndFrame(_jitter?.JitterPixelSpace ?? Vector2.zero, _scoped);
            ++_sent;
        }
        catch (Exception ex) { Fail(ex); }
    }

    private void Fail(Exception ex)
    {
        _failed = true;
        Log.LogError($"Frame generation suspended. Switch off and on to retry. {ex}");
        Stop();
    }

    private void Stop()
    {
        var old = _capture;
        _capture = null;
        _pauseTime = 0;
        if (old == null) return;
        if (_debugLogging.Value)
            Log.LogInfo($"Closing frame generation session. {old.Stats}, scope changes {old.ScopeChanges}.");
        try { old.Dispose(); }
        catch (Exception ex) { Log.LogError(ex); }
    }

    internal void Shutdown()
    {
        Stop();
        _menu?.Dispose();
        _menu = null;
        _dlaa?.Dispose();
        _dlaa = null;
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

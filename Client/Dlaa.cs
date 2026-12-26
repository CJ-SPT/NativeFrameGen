using System;
using System.Collections.Generic;
using BepInEx.Configuration;
using BepInEx.Logging;
using EFT.CameraControl;
using HarmonyLib;
using RenderStackStructure;
using RenderStackStructure.Core;
using RenderStackStructure.DLSS;
using UnityEngine;
using Object = UnityEngine.Object;

namespace NativeFrameGen;

// Leave EFT's EDLSSMode, quality assets and DLSS preset alone. Only the live
// camera gets a copy of its profile, using NGX's native-resolution quality.
internal sealed class Dlaa(ConfigEntry<bool> enabled, ConfigEntry<bool> debug, ManualLogSource log) : IDisposable
{
    internal const Quality Native = (Quality)5; // NVSDK_NGX_PerfQuality_Value_DLAA
    private static Dlaa? _active;
    private Harmony? _harmony;
    private Exception? _creationError;
    private readonly List<(DlssProfile Original, DlssProfile Native)> _profiles = new();
    private bool _requested, _failed;
    private nint _evaluatedRenderer;
    private DlaaStatus? _reported;
    private float _nextCheck;
    internal DlaaStatus Status { get; private set; }
    private bool Enabled => enabled.Value;

    internal void Install(Harmony harmony)
    {
        // RenderStack calls this virtual factory for new cameras and settings changes.
        // Select DLAA before the renderer allocates its input textures and NGX handle.
        try
        {
            harmony.Patch(AccessTools.DeclaredMethod(typeof(DlssProfile), nameof(DlssProfile.Create)),
                prefix: new HarmonyMethod(typeof(Dlaa), nameof(Create)));
            _harmony = harmony;
            _active = this;
        }
        catch (Exception ex)
        {
            log.LogWarning($"DLAA will use the live camera switch only. {ex.Message}");
        }
    }

    private static bool IsRaidCamera(FeatureContext? context)
    {
        // Don't load assets or create a camera manager from inside the factory.
        var data = RenderStackDataContainer._instance;
        return context != null && data && data.FpsCamera && context.CameraType == data.FpsCamera &&
               context.Camera is { } camera && camera && camera == CameraManager._instance?.Camera;
    }

    private static bool Create(DlssProfile __instance, FeatureContext __0, ref IUpscaler __result)
    {
        var owner = _active;
        if (owner == null || owner._failed || owner._creationError != null || !owner.Enabled ||
            __instance._quality != Quality.Quality) return true;
        try
        {
            if (!IsRaidCamera(__0) || !RaidContext.Read().CanRender) return true;
            // Match build 48982's factory without re-entering the patched virtual method.
            var copy = owner.Copy(__instance);
            if (copy._quality != Native) throw new InvalidOperationException("DLAA profile lost its quality setting.");
            __result = new DlssUpscaler(__0, copy).Cast<IUpscaler>();
            return false;
        }
        catch (Exception ex)
        {
            // Restore other cameras on Update, outside this factory call.
            owner._creationError = ex;
            return true;
        }
    }

    internal void Update(bool menuOpen)
    {
        bool requested = enabled.Value;
        if (_requested != requested)
        {
            _requested = requested;
            _failed = false;
            _reported = null;
            Status = default;
            _evaluatedRenderer = 0;
            _nextCheck = 0;
        }
        if (_failed || (!requested && _profiles.Count == 0 && !menuOpen)) return;

        // EFT recreates camera renderers when switching scenes or applying settings.
        // Check only on the Unity thread, outside camera rendering and plugin events.
        float now = Time.realtimeSinceStartup;
        if (now < _nextCheck) return;
        _nextCheck = now + 0.25f;
        try
        {
            if (_creationError is { } error)
            {
                _creationError = null;
                throw new InvalidOperationException("DLAA profile creation failed.", error);
            }
            // Never switch a borrowed FPS camera's upscaler at a subtitle
            // boundary. SetUpscaler disposes the renderer and its targets.
            if (!RaidContext.Read().CanRender)
            {
                _evaluatedRenderer = 0;
                Status = default;
                return;
            }
            if (requested || _profiles.Count > 0) Refresh(requested);
            Status = ReadFirstPerson();
            if (!debug.Value) _reported = null;
            else if (_reported != Status)
            {
                log.LogInfo(Status.Summary);
                _reported = Status;
            }
        }
        catch (Exception ex)
        {
            _failed = true;
            Status = new(DlaaState.Failed);
            log.LogWarning($"DLAA unavailable. Restoring DLSS Quality. Toggle DLAA off and on to retry. {ex}");
            Restore();
        }
    }

    private void Refresh(bool useNative)
    {
        var stack = RenderStackInstance._instance;
        CheckStack(stack, useNative);
        var raid = CameraManager._instance?.TryCast<CameraManagerRs>()?._renderStack;
        if (raid != null && raid.Pointer != stack?.Pointer) CheckStack(raid, useNative);
    }

    private void CheckStack(RenderStack? stack, bool useNative)
    {
        var cameras = stack?._renderers;
        if (cameras == null) return;
        for (int i = 0, count = cameras.Count; i < count; ++i)
        {
            var camera = cameras[i];
            // Still allow restoration of our own profiles after a camera swap.
            if (camera == null || (useNative && !IsRaidCamera(camera._context))) continue;
            var dlss = camera._upscaler?.TryCast<DlssUpscaler>();
            var profile = dlss?._profile;
            if (dlss == null || profile == null) continue;
            if (profile._quality == Native)
            {
                foreach (var pair in _profiles)
                {
                    if (profile.Pointer != pair.Native.Pointer) continue;
                    if (!useNative) camera.SetUpscaler(pair.Original);
                    else Verify(dlss);
                    break;
                }
                continue;
            }
            if (!useNative || profile._quality != Quality.Quality) continue;

            if (!Dlss.IsInitialized || dlss.HighResTarget is not { } target) continue;
            var size = target.Size;
            if (size.x <= 0 || size.y <= 0) continue;
            if (Dlss.GetRenderSize(size, Native) != size)
                throw new InvalidOperationException($"DLSS rejected native input for {size.x}x{size.y}.");

            // SetUpscaler owns the old renderer's disposal, target allocation,
            // motion/depth setup and temporal history reset.
            var replacement = Copy(profile);
            try
            {
                camera.SetUpscaler(replacement);
                var current = camera._upscaler?.TryCast<DlssUpscaler>();
                if (current?._profile?.Pointer != replacement.Pointer)
                    throw new InvalidOperationException("RenderStack did not select the DLAA profile.");
                Verify(current);
            }
            catch
            {
                _failed = true;
                camera.SetUpscaler(profile);
                throw;
            }
        }
    }

    private DlssProfile Copy(DlssProfile original)
    {
        foreach (var pair in _profiles)
            if (pair.Original.Pointer == original.Pointer && pair.Native) return pair.Native;
        var copy = Object.Instantiate((Object)original).Cast<DlssProfile>();
        copy.hideFlags = HideFlags.DontSave;
        copy._quality = Native;
        _profiles.Add((original, copy));
        return copy;
    }

    private void Verify(DlssUpscaler dlss)
    {
        if (dlss.LowResTarget is not { } low || dlss.HighResTarget is not { } high) return;
        var input = low.Size;
        var output = high.Size;
        if (input.x <= 0 || input.y <= 0 || output.x <= 0 || output.y <= 0) return;
        if (input != output)
            throw new InvalidOperationException($"RenderStack selected {input.x}x{input.y} for {output.x}x{output.y}.");
        var renderer = dlss._renderer;
        if (renderer == null) return; // Lazy creation before the camera's first render.
        if (!renderer.IsValid || DlssLib.HasFeatureFailed(renderer._handle))
            throw new InvalidOperationException("DLSS renderer rejected DLAA.");
    }

    private DlaaStatus ReadFirstPerson()
    {
        if (CameraManager._instance?.TryCast<CameraManagerRs>() is not { } manager ||
            !manager.Camera || !manager.Camera.isActiveAndEnabled ||
            manager._renderStack?.FindRenderer(manager.Camera) is not { } camera ||
            camera.CameraType != RenderStackDataContainer.Instance?.FpsCamera ||
            camera._upscaler?.TryCast<DlssUpscaler>() is not { } dlss ||
            dlss._renderer is not { IsValid: true } renderer || dlss.HighResTarget is not { } target)
        {
            _evaluatedRenderer = 0;
            return default;
        }
        // _frame is an index into eight rotating evaluation slots. Zero is a valid
        // slot after wraparound. Remember when this renderer has advanced.
        if (renderer._frame != 0) _evaluatedRenderer = renderer.Pointer;
        var data = renderer._data;
        var actual = camera._context.GetInputSize();
        var output = target.Size;
        bool native = dlss._profile._quality == Native;
        var status = DlaaStatus.Measure(native, _evaluatedRenderer == renderer.Pointer &&
            data.Handle == renderer._handle && !DlssLib.HasFeatureFailed(renderer._handle),
            actual.x, actual.y, data.RenderWidth, data.RenderHeight, output.x, output.y);
        if (native && status.State == DlaaState.Failed)
            throw new InvalidOperationException($"Camera {actual.x}x{actual.y}, DLSS input " +
                $"{data.RenderWidth}x{data.RenderHeight}, output {output.x}x{output.y}.");
        return status;
    }

    private void Restore()
    {
        if (_profiles.Count == 0) return;
        try { Refresh(false); }
        catch (Exception ex) { log.LogError($"Could not restore DLSS Quality. {ex}"); }
    }

    public void Dispose()
    {
        if (_active == this) _active = null;
        _harmony?.Unpatch(AccessTools.DeclaredMethod(typeof(DlssProfile), nameof(DlssProfile.Create)),
            AccessTools.DeclaredMethod(typeof(Dlaa), nameof(Create)));
        Restore();
        foreach (var pair in _profiles)
            if (pair.Native) Object.Destroy(pair.Native);
        _profiles.Clear();
    }
}

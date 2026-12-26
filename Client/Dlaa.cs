using System;
using System.Runtime.InteropServices;
using BepInEx.Configuration;
using BepInEx.Logging;
using EFT.CameraControl;
using HarmonyLib;
using UnityEngine;

namespace NativeFrameGen;

// Change only the live FPS camera. EFT continues to own its DLSS handle, preset,
// jitter and saved Quality setting.
internal sealed class Dlaa(ConfigEntry<bool> enabled, ConfigEntry<bool> debug, ManualLogSource log) : IDisposable
{
    internal const int Native = 5; // NVSDK_NGX_PerfQuality_Value_DLAA
    private const int Quality = 2;
    // SSAAPropagator skips DLSS within 0.001 of 1. Keep the upscaling path
    // selected, then give it a full-size viewport in Applied below.
    private const float UpscalePath = 0.998f;
    private static Dlaa? _active;
    private Harmony? _harmony;
    private SSAAImpl? _owner;
    private SSAA? _ssaa;
    private DlaaStatus? _reported;
    private bool _requested, _failed;
    private float _nextCheck;
    internal DlaaStatus Status { get; private set; }

    [DllImport("DLSSImporter")]
    private static extern int GetCreateDLSSFeatureLastResult();
    [DllImport("DLSSImporter")]
    private static extern int GetDLSSEvaluateLastResult();

    internal void Install(Harmony harmony)
    {
        _harmony = harmony;
        try
        {
            harmony.Patch(AccessTools.DeclaredMethod(typeof(SSAAImpl), "ApplySwitch"),
                postfix: new HarmonyMethod(typeof(Dlaa), nameof(Applied)));
            harmony.Patch(AccessTools.DeclaredMethod(typeof(SSAAImpl), "TryRenderDLSS"),
                postfix: new HarmonyMethod(typeof(Dlaa), nameof(Rendered)));
            _active = this;
        }
        catch
        {
            Dispose();
            throw;
        }
    }

    // ApplySwitch runs at the end of the frame, after SSAAImpl updates its
    // internal scale state. Change the rect before the next frame's culling.
    private static void Applied(SSAAImpl __instance, Camera ____currentCamera)
    {
        if (_active is { } plugin && plugin._owner == __instance && __instance.EnableDLSS &&
            __instance.DLSSQualityNext == Native && ____currentCamera)
            ____currentCamera.rect = new Rect(0f, 0f, 1f, 1f);
    }

    // This method queues the evaluation from the FPS camera's post-process
    // command buffer. Use its actual source and destination, even in Quality mode.
    private static void Rendered(SSAAImpl __instance, bool __result, RenderTexture __0, RenderTexture __1,
        DLSSWrapper ____dlssWrapper)
    {
        if (_active is not { } plugin || plugin._failed || CameraManager.instance?._ssaaImpl != __instance ||
            !__result || !__0 || !__1 || ____dlssWrapper == null || ____dlssWrapper.DebugDisable) return;
        bool native = plugin._owner == __instance && ____dlssWrapper.Quality == Native;
        plugin.Status = DlaaStatus.Measure(native, true, __instance.GetInputWidth(), __instance.GetInputHeight(),
            __0.width, __0.height, __1.width, __1.height);
    }

    internal void Update(bool menuOpen)
    {
        bool requested = enabled.Value;
        if (_requested != requested)
        {
            _requested = requested;
            _failed = false;
            _reported = null;
            _nextCheck = 0;
            Status = default;
        }
        if (_failed || (!requested && _owner == null && !menuOpen)) return;
        float now = Time.realtimeSinceStartup;
        if (now < _nextCheck) return;
        _nextCheck = now + 0.25f;
        try
        {
            // Don't switch a borrowed FPS camera's upscaler during dialogue or
            // apply DLAA to the local camera created for a trader visit.
            if (!RaidContext.Read().CanRender)
            {
                Status = default;
                return;
            }
            var manager = CameraManager.instance;
            var impl = manager?._ssaaImpl;
            if (_owner != null && (!requested || _owner != impl || !_owner.EnableDLSS ||
                                  _owner.DLSSQualityNext != Native)) Restore();
            if (manager == null || !manager.Camera || !manager.SSAA || impl == null || !impl.IsUsingDLSS())
            {
                Status = default;
                return;
            }
            if (requested && _owner == null && impl.DLSSQualityNext == Quality &&
                manager.Camera.isActiveAndEnabled && !impl.InventoryBlurIsEnabled && !impl.DLSSDebugDisable)
            {
                int w = manager.SSAA.GetOutputWidth(), h = manager.SSAA.GetOutputHeight();
                if (w <= 0 || h <= 0) return;
                if (!DLSSWrapper.ObtainOptimalResolution(w, h, Native, out int rw, out int rh,
                        out _, out _, out _, out _, out _) || rw != w || rh != h)
                    throw new InvalidOperationException($"DLSS rejected native input for {w}x{h}.");
                _owner = impl;
                _ssaa = manager.SSAA;
                Status = default;
                Switch(impl, _ssaa, Native, UpscalePath);
            }
            else if (_owner != null)
            {
                // The importer runs on the render thread. Read the previous
                // results here, outside the camera callback. NGX success is 1.
                int create = GetCreateDLSSFeatureLastResult(), evaluate = GetDLSSEvaluateLastResult();
                if (Status.State == DlaaState.Failed || create != 1 || evaluate != 1)
                    throw new InvalidOperationException($"DLAA size or evaluation failed (create {create:X}, evaluate {evaluate:X}).");
            }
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

    private static void Switch(SSAAImpl impl, SSAA ssaa, int quality, float ratio)
    {
        impl.DLSSQualityNext = quality;
        ssaa.Switch(ratio);
        float bias = quality == Native ? -1f : Mathf.Log(ratio, 2f) - 1f;
        Shader.SetGlobalVector(CameraManager._dlssParamsId, new Vector4(bias, 1f, 2f, 3f));
    }

    private void Restore()
    {
        var impl = _owner;
        var ssaa = _ssaa;
        _owner = null;
        _ssaa = null;
        // EFT may already have selected a different upscaler or quality.
        if (impl == null || ssaa == null || impl.DLSSQualityNext != Native) return;
        impl.DLSSQualityNext = Quality;
        if (!impl.EnableDLSS || CameraManager.instance?._ssaaImpl != impl) return;
        try
        {
            float ratio = impl.ComputeOptimalResamplingFactor(ssaa.GetOutputWidth(), ssaa.GetOutputHeight(), Quality);
            Switch(impl, ssaa, Quality, ratio);
        }
        catch (Exception ex) { log.LogError($"Could not restore DLSS Quality. {ex}"); }
    }

    public void Dispose()
    {
        if (_active == this) _active = null;
        if (_owner != null) Restore();
        _harmony?.Unpatch(AccessTools.DeclaredMethod(typeof(SSAAImpl), "ApplySwitch"),
            AccessTools.DeclaredMethod(typeof(Dlaa), nameof(Applied)));
        _harmony?.Unpatch(AccessTools.DeclaredMethod(typeof(SSAAImpl), "TryRenderDLSS"),
            AccessTools.DeclaredMethod(typeof(Dlaa), nameof(Rendered)));
        _harmony = null;
    }
}

using System;
using System.Collections.Generic;
using System.Reflection;
using System.Threading.Tasks;
using BepInEx.Configuration;
using BepInEx.Logging;
using EFT.Settings.Graphics;
using EFT.UI.Settings;
using HarmonyLib;
using UnityEngine;
using UnityEngine.Rendering;
using Controller = EFT.UI.Settings.SettingsScreen.SettingsScreenController;

namespace NativeFrameGen;

internal sealed class GraphicsMenu(ModeSetting mode, GenerationMode[] choices, ManualLogSource log,
    bool sdr, ConfigEntry<bool> debugLogging, ConfigEntry<bool> dlaa, Dlaa? renderer, ConfigEntry<int> targetFps,
    FrameFeedback feedback, ConfigEntry<bool> warp, ConfigEntry<bool> hud, bool warpCapable, bool warpInstalled) : IDisposable
{
    private const string Title = "Frame Generation";
    private const string DlaaTitle = "NVIDIA DLAA";
    private const string WarpTitle = "NVIDIA Reflex 2 (Frame Warp)";
    private const string DynamicDescription =
        "The mod adjusts DLSS Multi Frame Generation to match your monitor's refresh rate. " +
        "Set DynamicTargetFPS in BepInEx to choose a different target. Use fps 1 for submitted and base FPS.";
    private const string Description =
        "Experimental. Inserts extra frames during raids, including HollywoodCam third person. Modes depend on GPU and driver. " +
        "Requires FSR 3, DLSS or DLAA, SDR, and borderless or windowed mode. " +
        "For Intel XeSS, turn NVIDIA Reflex off. Stays active in scopes and in-raid menus.";

    private static GraphicsMenu? _active;
    private readonly List<(MethodInfo Target, MethodInfo Hook)> _patches = new();
    private Harmony? _harmony;
    private GraphicsSettingsTab? _tab;
    private GraphicsSettingsGroup? _settings;
    private string? _tooltipText;
    private bool _readFailed;
    private SettingDropDown? _row;
    private Action? _unsubscribe;
    private SettingDropDown? _dlaaRow;
    private Action? _unsubscribeDlaa;
    private SettingDropDown? _warpRow;
    private Action? _unsubscribeWarp;
    private (string? Issue, bool On, bool Pending, string Status)? _warpDisplay;
    private int ModeIndex => Math.Max(0, Array.IndexOf(choices, _draft.Mode ?? mode.Value));
    private bool? _qualitySelected;
    private (DlaaStatus Status, bool Pending, bool Enabled)? _displayed;
    internal bool ObservingDlaa => _dlaaRow != null && _qualitySelected == true;
    private GraphicsEdits _draft;
    private Task? _save;
    private GraphicsEdits _savingValue;

    internal void Install(Harmony harmony)
    {
        if (_active != null) throw new InvalidOperationException("Graphics menu already installed.");
        _active = this;
        _harmony = harmony;
        try
        {
            Attach(typeof(Controller.SettingsGroups), nameof(Controller.SettingsGroups.HasSameSettings), nameof(Compare));
            Attach(typeof(Controller), nameof(Controller.SaveSettings), nameof(Saved));
            Attach(typeof(Controller), nameof(Controller.ApplyOldSettings), nameof(Reverted));
            Attach(typeof(SettingsScreen), nameof(SettingsScreen.Close), nameof(Closed));
            // Build 40743 passes the newly created FSR 3 row to this method once per tab build.
            Attach(typeof(GraphicsSettingsTab), nameof(GraphicsSettingsTab.SetUpFsr3Blocker), nameof(AddRow));
        }
        catch
        {
            Dispose();
            throw;
        }

        void Attach(Type type, string method, string postfix)
        {
            var target = AccessTools.DeclaredMethod(type, method) ?? throw new MissingMethodException(type.FullName, method);
            var patch = AccessTools.DeclaredMethod(typeof(GraphicsMenu), postfix);
            harmony.Patch(target, postfix: new HarmonyMethod(patch));
            _patches.Add((target, patch));
        }
    }

    // Harmony injects the tab's protected _tempSettings field, the pending graphics group.
    private static void AddRow(GraphicsSettingsTab __instance, SettingDropDown __0, GraphicsSettingsGroup ____tempSettings)
    {
        if (_active is not { } menu) return;
        try { menu.Build(__instance, __0, ____tempSettings); }
        catch (Exception ex)
        {
            menu.Detach();
            menu.LogError("adding the Graphics dropdown", ex);
        }
    }

    private void Build(GraphicsSettingsTab tab, SettingDropDown fsr, GraphicsSettingsGroup settings)
    {
        if (!fsr || !tab._dropDownPrefab || !tab._otherSettingsContainer)
            throw new InvalidOperationException("Graphics dropdown template unavailable.");

        // Reset to defaults rebuilds all tabs with the same pending settings group.
        if (_settings != settings) _draft = default;
        Detach();
        _settings = settings;
        _tab = tab;
        int index = fsr.transform.GetSiblingIndex();
        _row = CreateRow("NativeFrameGen", Title, Array.ConvertAll(choices, Availability.Label));
        // The 4.1 graphics tab only supplies a dropdown prefab.
        if (renderer != null)
            _dlaaRow = CreateRow("NativeFrameGenDLAA", DlaaTitle, new[] { "Off", "On" });
        if (warpCapable)
            _warpRow = CreateRow("NativeFrameGenWarp", WarpTitle, new[] { "Off", "On" });
        Refresh();
        UpdateAvailability();
        _unsubscribe = _row.DropDown.OnValueChanged.Subscribe(Changed);
        if (_dlaaRow != null)
            _unsubscribeDlaa = _dlaaRow.DropDown.OnValueChanged.Subscribe(DlaaChanged);
        if (_warpRow != null)
            _unsubscribeWarp = _warpRow.DropDown.OnValueChanged.Subscribe(WarpChanged);
        if (debugLogging.Value) log.LogInfo($"Added Frame Generation to Graphics ({choices.Length} choices, Frame Warp row {_warpRow != null}).");

        SettingDropDown CreateRow(string name, string title, string[] labels)
        {
            // Register with SettingsTab so EFT closes and destroys our controls with its own.
            var row = tab.CreateControl(tab._dropDownPrefab, tab._otherSettingsContainer);
            row.gameObject.name = name;
            row.transform.SetSiblingIndex(++index);
            // Show can run before OnEnable on an inactive tab. Resolve the label first.
            row.Text.GetTextFromObject();
            row.Text.enabled = false;
            row.Text.SetLabelText(title);
            row.DropDown.Show(labels);
            return row;
        }
    }

    private string? BlockReason(GraphicsSettingsGroup settings)
    {
        // Read the pending tab settings so changes and Discard take effect before Save.
        if (settings.DisplaySettings == null) return "Waiting for graphics settings.";
        return Availability.DisplayIssue(SystemInfo.graphicsDeviceType == GraphicsDeviceType.Direct3D11,
                   SystemInfo.usesReversedZBuffer, sdr,
                   settings.DisplaySettings.Value.FullScreenMode == FullScreenMode.ExclusiveFullScreen)
               ?? Availability.UpscalerIssue(settings.DLSSEnabled, settings.FSR3Enabled);
    }

    private bool UpdateAvailability()
    {
        if (_settings == null || _row == null) return false;
        string? reason;
        bool quality = false;
        bool reflexOn = false;
        try
        {
            reason = BlockReason(_settings);
            if (SystemInfo.graphicsDeviceVendorID == 0x10de &&
                _settings.NVidiaReflex is { } reflex)
                reflexOn = reflex.Value != ENvidiaReflexMode.Off;
            if (_dlaaRow != null)
                quality = _settings.DLSSEnabled && _settings.DLSSMode.Value == EDLSSMode.Quality;
            _readFailed = false;
        }
        catch (Exception ex)
        {
            if (!_readFailed) LogError("reading graphics settings", ex);
            _readFailed = true;
            reason = "Unable to read graphics settings.";
        }
        var status = renderer?.Status ?? default;
        bool pending = _draft.Dlaa.HasValue;
        if (_dlaaRow != null && (_qualitySelected != quality || _displayed != (status, pending, dlaa.Value)))
        {
            _dlaaRow.DropDown.Interactable = quality;
            _dlaaRow.DropDown.UpdateValue(quality && (_draft.Dlaa ?? dlaa.Value) ? 1 : 0, false);
            string suffix = !quality ? "" : pending ? " (Save to apply)" : status.State switch
            {
                DlaaState.Active => $" ({status.Width}×{status.Height})",
                DlaaState.Upscaling => $" (DLSS {status.Width}×{status.Height})",
                DlaaState.Failed => " (Unavailable)",
                _ => dlaa.Value ? " (Waiting)" : ""
            };
            _dlaaRow.Text.SetLabelText(DlaaTitle + suffix);
            _dlaaRow.GetOrCreateTooltip().SetMessageText(quality
                ? $"{status.Summary}\n{Availability.DlaaDescription}" : "Set NVIDIA DLSS to Quality to use DLAA.",
                rawText: true);
            _qualitySelected = quality;
            _displayed = (status, pending, dlaa.Value);
        }
        var selected = _draft.Mode ?? mode.Value;
        if (_warpRow != null)
        {
            string? issue = reason ?? Availability.WarpIssue(selected, warpCapable, warpInstalled, hud.Value, reflexOn);
            bool on = _draft.FrameWarp ?? warp.Value;
            bool edited = _draft.FrameWarp.HasValue;
            string message = on && !_draft.HasChanges ? feedback.WarpMessage : "";
            if (_warpDisplay != (issue, on, edited, message))
            {
                _warpDisplay = (issue, on, edited, message);
                // A saved selection can always be cleared after losing a dependency.
                _warpRow.DropDown.Interactable = issue == null || on;
                _warpRow.DropDown.UpdateValue(on ? 1 : 0, false);
                string detail = issue ?? (edited ? "Save to apply." : message);
                _warpRow.GetOrCreateTooltip().SetMessageText(
                    detail.Length == 0 ? Availability.WarpDescription : detail + "\n" + Availability.WarpDescription,
                    rawText: true);
            }
        }
        bool reflexConflict = selected.IsIntel() && reflexOn;
        // Keep other backends selectable while XeSS waits for Reflex to be disabled.
        string text = reason ?? (reflexConflict ? Availability.ReflexIssue : Description);
        if (reason == null && (_draft.Mode ?? mode.Value) == GenerationMode.DLSSDynamic)
            text = targetFps.Value == 0 ? DynamicDescription :
                $"The mod adjusts DLSS Multi Frame Generation to target {targetFps.Value} FPS. " +
                "Set DynamicTargetFPS to 0 in BepInEx to follow the monitor's refresh rate.";
        if (reason == null && !reflexConflict && (_draft.Mode ?? mode.Value) != GenerationMode.Off)
        {
            string output = _draft.Mode.HasValue ? "Save to apply this mode." : feedback.Message(mode.Value);
            if (output.Length != 0) text = output + "\n" + text;
        }
        if (_tooltipText != text)
        {
            // Disable the selectable itself so the row can still show a hover tooltip.
            _row.DropDown.Interactable = reason == null;
            _row.GetOrCreateTooltip().SetMessageText(text, rawText: true);
            _tooltipText = text;
        }
        return reason == null;
    }

    private void Changed(int index)
    {
        try
        {
            // A different control may have changed the mode earlier in this input frame.
            if ((uint)index >= choices.Length || !UpdateAvailability())
            {
                Refresh();
                return;
            }
            var value = choices[index];
            _draft = _draft with { Mode = value == mode.Value ? null : value };
        }
        catch (Exception ex) { LogError("editing the Graphics dropdown", ex); }
    }

    private void DlaaChanged(int index)
    {
        try
        {
            UpdateAvailability();
            if (_qualitySelected != true)
            {
                Refresh();
                return;
            }
            bool enabled = index == 1;
            _draft = _draft with { Dlaa = enabled == dlaa.Value ? null : enabled };
        }
        catch (Exception ex) { LogError("editing NVIDIA DLAA", ex); }
    }

    private void WarpChanged(int index)
    {
        try
        {
            UpdateAvailability();
            if ((uint)index > 1 || (index == 1 && _warpDisplay?.Issue != null))
            {
                Refresh();
                return;
            }
            bool enabled = index == 1;
            _draft = _draft with { FrameWarp = enabled == warp.Value ? null : enabled };
        }
        catch (Exception ex) { LogError("editing NVIDIA Frame Warp", ex); }
    }

    // Include our unsaved edit in EFT's existing Save/Discard prompt for this screen only.
    private static void Compare(Controller.SettingsGroups __instance, ref bool __result)
    {
        if (!__result || _active is not { } menu || !menu._draft.HasChanges) return;
        try
        {
            if (menu._settings != null && menu._settings == __instance.Graphics)
                __result = false;
        }
        catch (Exception ex) { menu.LogError("checking for unsaved changes", ex); }
    }

    private static void Saved(Controller __instance, Task __result)
    {
        if (_active is not { } menu || !menu._draft.HasChanges) return;
        try
        {
            if (menu._settings == null || menu._settings != __instance.TempSettings?.Graphics) return;
            menu._savingValue = menu._draft;
            menu._save = __result;
            menu.Update();
        }
        catch (Exception ex) { menu.LogError("observing Save", ex); }
    }

    // The Save button and exit confirmation call the same async method. The task can
    // outlive the screen. Only publish the captured value after a successful save.
    internal void Update()
    {
        if (_row != null)
        {
            try
            {
                if (_row.isActiveAndEnabled)
                {
                    // Configuration Manager can change the saved mode while this tab is open.
                    int selected = ModeIndex;
                    if (_row.DropDown.CurrentIndex != selected) _row.DropDown.UpdateValue(selected, false);
                    UpdateAvailability();
                }
            }
            catch (Exception ex)
            {
                LogError("updating the Graphics dropdown", ex);
                Detach();
            }
        }
        if (_save == null) return;
        try
        {
            if (!_save.IsCompleted) return;
            bool success = _save.Status == TaskStatus.RanToCompletion;
            _save = null;
            if (!success)
            {
                log.LogWarning("EFT did not finish saving. Plugin graphics settings unchanged.");
                return;
            }
            _draft = _savingValue.Commit(mode, dlaa, warp, _draft);
            Refresh();
        }
        catch (Exception ex)
        {
            _save = null;
            LogError("saving the Graphics dropdown", ex);
        }
    }

    private static void Reverted(Controller __instance)
    {
        if (_active is not { } menu) return;
        try
        {
            if (menu._settings == null || menu._settings != __instance.TempSettings?.Graphics) return;
            menu._draft = default;
            menu.Refresh();
        }
        catch (Exception ex) { menu.LogError("reverting the Graphics dropdown", ex); }
    }

    private void Refresh()
    {
        if (_row == null) return;
        _row.DropDown.UpdateValue(ModeIndex, false);
        if (_dlaaRow != null)
            _dlaaRow.DropDown.UpdateValue(_qualitySelected == true && (_draft.Dlaa ?? dlaa.Value) ? 1 : 0, false);
        if (_warpRow != null)
            _warpRow.DropDown.UpdateValue((_draft.FrameWarp ?? warp.Value) ? 1 : 0, false);
    }

    private static void Closed(SettingsScreen __instance)
    {
        if (_active is not { } menu || menu._tab != __instance._graphicsSettingsScreen) return;
        menu._draft = default;
        menu.Detach();
    }

    private void Detach()
    {
        try
        {
            if (_warpRow != null)
            {
                _unsubscribeWarp?.Invoke();
                _warpRow.gameObject.SetActive(false);
            }
        }
        catch (Exception ex) { LogError("detaching NVIDIA Frame Warp", ex); }
        _warpRow = null;
        _unsubscribeWarp = null;
        _warpDisplay = null;
        try
        {
            if (_dlaaRow != null)
            {
                _unsubscribeDlaa?.Invoke();
                _dlaaRow.gameObject.SetActive(false);
            }
        }
        catch (Exception ex) { LogError("detaching NVIDIA DLAA", ex); }
        _dlaaRow = null;
        _unsubscribeDlaa = null;
        _qualitySelected = null;
        _displayed = null;
        try
        {
            if (_row != null)
            {
                _unsubscribe?.Invoke();
                _row.gameObject.SetActive(false);
            }
        }
        catch (Exception ex) { LogError("detaching the Graphics dropdown", ex); }
        _unsubscribe = null;
        _row = null;
        _tab = null;
        _settings = null;
        _tooltipText = null;
        _readFailed = false;
    }

    private void LogError(string operation, Exception ex) => log.LogError($"Error {operation}: {ex}");

    public void Dispose()
    {
        if (_active != this) return;
        _active = null;
        Detach();
        foreach (var (target, hook) in _patches)
        {
            try { _harmony?.Unpatch(target, hook); }
            catch (Exception ex) { LogError($"unpatching {target.Name}", ex); }
        }
        _patches.Clear();
        _save = null;
    }
}

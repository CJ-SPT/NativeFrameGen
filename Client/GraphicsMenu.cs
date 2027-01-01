using System;
using System.Collections.Generic;
using System.Reflection;
using BepInEx.Configuration;
using BepInEx.Logging;
using EFT.Settings.Graphics;
using EFT.UI.Settings;
using HarmonyLib;
using UnityEngine;
using UnityEngine.Events;
using UnityEngine.Rendering;
using Controller = EFT.UI.Settings.SettingsScreen.SettingsScreenController;
using GameTask = Il2CppSystem.Threading.Tasks.Task;

namespace NativeFrameGen;

internal sealed class GraphicsMenu(ModeSetting mode, GenerationMode[] choices, ManualLogSource log,
    bool sdr, ConfigEntry<bool> debugLogging, ConfigEntry<bool> dlaa, Dlaa? renderer, ConfigEntry<int> targetFps,
    FrameFeedback feedback, ConfigEntry<bool> warp, ConfigEntry<bool> hud, bool warpInstalled) : IDisposable
{
    private const string Title = "Frame Generation";
    private const string DlaaTitle = "NVIDIA DLAA";
    private const string WarpTitle = "NVIDIA Reflex 2 (Frame Warp)";
    private const string DynamicDescription =
        "The mod adjusts DLSS Multi Frame Generation to match your monitor's refresh rate. " +
        "Set DynamicTargetFPS in BepInEx to choose a different target. The in-game FPS counter shows base FPS.";
    private const string Description =
        "Experimental. Inserts extra frames in first-person raids. Modes depend on GPU and driver. " +
        "Requires FSR 3, DLSS or DLAA, SDR, and borderless or windowed mode. " +
        "For Intel XeSS, turn NVIDIA Reflex off. Stays active in scopes and in-raid menus.";

    private static GraphicsMenu? _active;
    private readonly List<(MethodInfo Target, MethodInfo Hook)> _patches = new();
    private Harmony? _harmony;
    private SettingsScreen? _screen;
    private GraphicsSettingsTab? _tab;
    private string? _tooltipText;
    private bool _readFailed;
    private SettingDropDown? _row;
    private Il2CppSystem.Action? _unsubscribe;
    private SettingToggle? _dlaaRow;
    private UnityAction<bool>? _dlaaListener;
    private SettingToggle? _warpRow;
    private UnityAction<bool>? _warpListener;
    private (string? Issue, bool On, bool Pending, string Status)? _warpDisplay;
    private bool? _qualitySelected;
    private (DlaaStatus Status, bool Pending, bool Enabled)? _displayed;
    internal bool ObservingDlaa => _dlaaRow != null && _qualitySelected == true;
    private GraphicsEdits _draft;
    private GameTask? _save;
    private GraphicsEdits _savingValue;

    internal void Install(Harmony harmony)
    {
        if (_active != null) throw new InvalidOperationException("Graphics menu already installed.");
        _active = this;
        _harmony = harmony;
        try
        {
            // CreateControls is inlined on build 48982. The FSR row still has a distinct call.
            Attach(typeof(Controller.SettingsGroups), nameof(Controller.SettingsGroups.HasSameSettings), nameof(Compare));
            Attach(typeof(Controller), nameof(Controller.SaveSettings), nameof(Saved));
            Attach(typeof(Controller), nameof(Controller.ApplyOldSettings), nameof(Reverted));
            Attach(typeof(SettingsScreen), nameof(SettingsScreen.Close), nameof(Closed));
            Attach(typeof(GraphicsSettingsTab), nameof(GraphicsSettingsTab.ShowAmdFsr3), nameof(AddRow));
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

    private static void AddRow(GraphicsSettingsTab __instance)
    {
        if (_active is not { } menu) return;
        try { menu.Build(__instance); }
        catch (Exception ex)
        {
            menu.Detach();
            menu.LogError("adding the Graphics dropdown", ex);
        }
    }

    private void Build(GraphicsSettingsTab tab)
    {
        var screen = tab.GetComponentInParent<SettingsScreen>(true);
        if (!screen || !tab._dropDownTemplate || !tab._settingsContainer)
            throw new InvalidOperationException("Graphics screen or dropdown template unavailable.");

        if (_screen?.Pointer != screen.Pointer) _draft = default;
        _screen = screen;
        if (_row && tab._createdControls.Contains(_row)) return;
        Detach();

        // Register with EFT's control list so the tab handles normal teardown and rebuilds.
        var row = tab.CreateControl<SettingDropDown>(tab._dropDownTemplate, tab._settingsContainer);
        _tab = tab;
        _row = row;
        row.gameObject.name = "NativeFrameGen";
        row.transform.SetSiblingIndex(tab._currentControlIndex++);
        row.gameObject.SetActive(true);
        // The plugin label is literal and has no key in the game's locale database.
        row.Text.enabled = false;
        row.Text.SetLabelText(Title);
        var labels = new Il2CppSystem.Collections.Generic.List<string>();
        foreach (var choice in choices) labels.Add(Availability.Label(choice));
        row.DropDown.Show(labels.Cast<Il2CppSystem.Collections.Generic.IEnumerable<string>>(),
            (Il2CppSystem.Func<int, bool>?)null);
        if (renderer != null && tab._toggleTemplate)
        {
            _dlaaRow = tab.CreateControl<SettingToggle>(tab._toggleTemplate, tab._settingsContainer);
            _dlaaRow.gameObject.name = "NativeFrameGenDLAA";
            _dlaaRow.transform.SetSiblingIndex(tab._currentControlIndex++);
            _dlaaRow.gameObject.SetActive(true);
            _dlaaRow.Text.enabled = false;
            _dlaaRow.Text.SetLabelText(DlaaTitle);
            _dlaaListener = new Action<bool>(DlaaChanged);
            _dlaaRow.Toggle.onValueChanged.AddListener(_dlaaListener);

            _warpRow = tab.CreateControl<SettingToggle>(tab._toggleTemplate, tab._settingsContainer);
            _warpRow.gameObject.name = "NativeFrameGenWarp";
            _warpRow.transform.SetSiblingIndex(tab._currentControlIndex++);
            _warpRow.gameObject.SetActive(true);
            _warpRow.Text.enabled = false;
            _warpRow.Text.SetLabelText(WarpTitle);
            _warpListener = new Action<bool>(WarpChanged);
            _warpRow.Toggle.onValueChanged.AddListener(_warpListener);
        }
        Refresh();
        UpdateAvailability();
        _unsubscribe = row.DropDown.OnValueChanged.Subscribe(new Action<int>(Changed));
        if (debugLogging.Value) log.LogInfo($"Added Frame Generation to Graphics ({choices.Length} choices).");
    }

    private string? BlockReason(GraphicsSettingsTab tab)
    {
        // Read the pending tab settings so changes and Discard take effect before Save.
        var settings = tab._tempSettings;
        if (settings == null || settings.DisplaySettings == null) return "Waiting for graphics settings.";
        return Availability.DisplayIssue(SystemInfo.graphicsDeviceType == GraphicsDeviceType.Direct3D11,
                   SystemInfo.usesReversedZBuffer, sdr,
                   settings.DisplaySettings.Value.FullScreenMode == FullScreenMode.ExclusiveFullScreen)
               ?? Availability.UpscalerIssue(settings.DLSSEnabled, settings.FSR3Enabled);
    }

    private bool UpdateAvailability()
    {
        if (_tab == null || _row == null) return false;
        string? reason;
        bool quality = false;
        bool reflexOn = false;
        try
        {
            reason = BlockReason(_tab);
            if (SystemInfo.graphicsDeviceVendorID == 0x10de && _tab._tempSettings?.NVidiaReflex is { } reflex)
                reflexOn = reflex.Value != ENvidiaReflexMode.Off;
            if (_dlaaRow != null && _tab._tempSettings is { } settings)
                quality = settings.DLSSEnabled && settings.DLSSMode.Value == EDLSSMode.Quality;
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
            _dlaaRow.Toggle.interactable = quality;
            _dlaaRow.Toggle.SetIsOnWithoutNotify(quality && (_draft.Dlaa ?? dlaa.Value));
            string suffix = !quality ? "" : pending ? " (Save to apply)" : status.State switch
            {
                DlaaState.Active => $" ({status.Width}×{status.Height})",
                DlaaState.Upscaling => $" (DLSS {status.Width}×{status.Height})",
                DlaaState.Failed => " (Unavailable)",
                _ => dlaa.Value ? " (Waiting)" : ""
            };
            _dlaaRow.Text.SetLabelText(DlaaTitle + suffix);
            var tooltip = SettingsTooltipData.CustomText(ESettingsOption.None, quality
                ? $"{status.Summary}\n{Availability.DlaaDescription}" : "Set NVIDIA DLSS to Quality to use DLAA.");
            tooltip.Title = DlaaTitle;
            _dlaaRow.SetTooltip(tooltip, _tab._tooltip);
            _qualitySelected = quality;
            _displayed = (status, pending, dlaa.Value);
        }
        var selected = _draft.Mode ?? mode.Value;
        if (_warpRow != null)
        {
            string? issue = reason ?? Availability.WarpIssue(selected, true, warpInstalled, hud.Value, reflexOn);
            bool on = _draft.FrameWarp ?? warp.Value;
            bool edited = _draft.FrameWarp.HasValue;
            string message = on && !_draft.HasChanges ? feedback.WarpStatus : "";
            if (_warpDisplay != (issue, on, edited, message))
            {
                _warpDisplay = (issue, on, edited, message);
                // A saved selection can always be cleared, even after losing a dependency.
                _warpRow.Toggle.interactable = issue == null || on;
                _warpRow.Toggle.SetIsOnWithoutNotify(on);
                string detail = issue ?? (edited ? "Save to apply." : message);
                var tooltip = SettingsTooltipData.CustomText(ESettingsOption.None,
                    detail.Length == 0 ? Availability.WarpDescription : detail + "\n" + Availability.WarpDescription);
                tooltip.Title = WarpTitle;
                _warpRow.SetTooltip(tooltip, _tab._tooltip);
            }
        }
        bool reflexConflict = selected.IsIntel() && reflexOn;
        // Keep other backends selectable while XeSS waits for Reflex to be disabled.
        string text = reason ?? (reflexConflict ? Availability.ReflexIssue : Description);
        if (reason == null && selected == GenerationMode.Off && Array.IndexOf(choices, GenerationMode.FSR2x) < 0)
            text = Availability.RedistIssue;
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
            var tooltip = SettingsTooltipData.CustomText(ESettingsOption.None, text);
            tooltip.Title = Title;
            _row.SetTooltip(tooltip, _tab._tooltip);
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
            if (_draft.HasChanges && _screen != null) _screen.SetSaveButtonActive(true);
        }
        catch (Exception ex) { LogError("editing the Graphics dropdown", ex); }
    }

    private void DlaaChanged(bool enabled)
    {
        try
        {
            UpdateAvailability();
            if (_qualitySelected != true)
            {
                Refresh();
                return;
            }
            _draft = _draft with { Dlaa = enabled == dlaa.Value ? null : enabled };
            if (_draft.HasChanges && _screen != null) _screen.SetSaveButtonActive(true);
        }
        catch (Exception ex) { LogError("editing NVIDIA DLAA", ex); }
    }

    private void WarpChanged(bool enabled)
    {
        try
        {
            UpdateAvailability();
            if (enabled && _warpDisplay?.Issue != null)
            {
                Refresh();
                return;
            }
            _draft = _draft with { FrameWarp = enabled == warp.Value ? null : enabled };
            if (_draft.HasChanges && _screen != null) _screen.SetSaveButtonActive(true);
        }
        catch (Exception ex) { LogError("editing NVIDIA Frame Warp", ex); }
    }

    // Include our unsaved edit in EFT's existing Save/Discard prompt for this screen only.
    private static void Compare(Controller.SettingsGroups __instance, ref bool __result)
    {
        if (!__result || _active is not { } menu || !menu._draft.HasChanges) return;
        try
        {
            if (menu._screen != null && menu._screen.ScreenController?.TempSettings?.Pointer == __instance.Pointer)
                __result = false;
        }
        catch (Exception ex) { menu.LogError("checking for unsaved changes", ex); }
    }

    private static void Saved(Controller __instance, GameTask __result)
    {
        if (_active is not { } menu || !menu._draft.HasChanges) return;
        try
        {
            if (menu._screen == null || menu._screen.ScreenController?.Pointer != __instance.Pointer) return;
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
                if (_row.isActiveAndEnabled) UpdateAvailability();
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
            bool success = _save.IsCompletedSuccessfully;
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
            if (menu._screen == null || menu._screen.ScreenController?.Pointer != __instance.Pointer) return;
            menu._draft = default;
            menu.Refresh();
        }
        catch (Exception ex) { menu.LogError("reverting the Graphics dropdown", ex); }
    }

    private void Refresh()
    {
        // This IL2CPP wrapper unboxes both optional bounds even when empty.
        if (_row == null) return;
        _row.DropDown.UpdateValue(Math.Max(0, Array.IndexOf(choices, _draft.Mode ?? mode.Value)), false,
            new Il2CppSystem.Nullable<int>(), new Il2CppSystem.Nullable<int>(), false);
        if (_dlaaRow != null)
            _dlaaRow.Toggle.SetIsOnWithoutNotify(_qualitySelected == true && (_draft.Dlaa ?? dlaa.Value));
        if (_warpRow != null) _warpRow.Toggle.SetIsOnWithoutNotify(_draft.FrameWarp ?? warp.Value);
    }

    private static void Closed(SettingsScreen __instance)
    {
        if (_active is not { } menu || menu._screen?.Pointer != __instance.Pointer) return;
        menu._screen = null;
        menu._draft = default;
        menu.Detach();
    }

    private void Detach()
    {
        try
        {
            if (_warpRow != null)
            {
                if (_warpListener != null) _warpRow.Toggle.onValueChanged.RemoveListener(_warpListener);
                _warpRow.gameObject.SetActive(false);
            }
        }
        catch (Exception ex) { LogError("detaching NVIDIA Frame Warp", ex); }
        _warpRow = null;
        _warpListener = null;
        _warpDisplay = null;
        try
        {
            if (_dlaaRow != null)
            {
                if (_dlaaListener != null) _dlaaRow.Toggle.onValueChanged.RemoveListener(_dlaaListener);
                _dlaaRow.gameObject.SetActive(false);
            }
        }
        catch (Exception ex) { LogError("detaching NVIDIA DLAA", ex); }
        _dlaaRow = null;
        _dlaaListener = null;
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
        _screen = null;
        _save = null;
    }
}

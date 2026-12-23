using System;
using System.Collections.Generic;
using System.Reflection;
using BepInEx.Configuration;
using BepInEx.Logging;
using EFT.UI.Settings;
using HarmonyLib;
using UnityEngine;
using UnityEngine.Rendering;
using Controller = EFT.UI.Settings.SettingsScreen.SettingsScreenController;
using GameTask = Il2CppSystem.Threading.Tasks.Task;

namespace NativeFrameGen;

internal sealed class GraphicsMenu(ModeSetting mode, GenerationMode[] choices, ManualLogSource log,
    bool sdr, ConfigEntry<bool> debugLogging) : IDisposable
{
    private const string Title = "Frame Generation";
    private const string Description =
        "Experimental. Inserts extra frames in first-person raids. NVIDIA modes depend on GPU and driver. " +
        "Requires FSR 3 or DLSS upscaling, SDR, and borderless or windowed mode. " +
        "Stays active while scoped. Pauses in menus.";

    private static GraphicsMenu? _active;
    private readonly List<(MethodInfo Target, MethodInfo Hook)> _patches = new();
    private Harmony? _harmony;
    private SettingsScreen? _screen;
    private GraphicsSettingsTab? _tab;
    private string? _tooltipText;
    private bool _readFailed;
    private SettingDropDown? _row;
    private Il2CppSystem.Action? _unsubscribe;
    private GenerationMode? _draft;
    private GameTask? _save;
    private GenerationMode _savingValue;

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

        if (_screen?.Pointer != screen.Pointer) _draft = null;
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
        try
        {
            reason = BlockReason(_tab);
            _readFailed = false;
        }
        catch (Exception ex)
        {
            if (!_readFailed) LogError("reading graphics settings", ex);
            _readFailed = true;
            reason = "Unable to read graphics settings.";
        }
        string text = reason ?? Description;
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
            _draft = value == mode.Value ? null : value;
            if (_draft.HasValue && _screen != null) _screen.SetSaveButtonActive(true);
        }
        catch (Exception ex) { LogError("editing the Graphics dropdown", ex); }
    }

    // Include our unsaved edit in EFT's existing Save/Discard prompt for this screen only.
    private static void Compare(Controller.SettingsGroups __instance, ref bool __result)
    {
        if (!__result || _active is not { _draft: not null } menu) return;
        try
        {
            if (menu._screen != null && menu._screen.ScreenController?.TempSettings?.Pointer == __instance.Pointer)
                __result = false;
        }
        catch (Exception ex) { menu.LogError("checking for unsaved changes", ex); }
    }

    private static void Saved(Controller __instance, GameTask __result)
    {
        if (_active is not { } menu || menu._draft is not GenerationMode value) return;
        try
        {
            if (menu._screen == null || menu._screen.ScreenController?.Pointer != __instance.Pointer) return;
            menu._savingValue = value;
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
                log.LogWarning("EFT did not finish saving. Frame generation setting unchanged.");
                return;
            }
            mode.Value = _savingValue;
            if (_draft == _savingValue) _draft = null;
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
            menu._draft = null;
            menu.Refresh();
        }
        catch (Exception ex) { menu.LogError("reverting the Graphics dropdown", ex); }
    }

    private void Refresh()
    {
        // This IL2CPP wrapper unboxes both optional bounds even when empty.
        if (_row == null) return;
        _row.DropDown.UpdateValue((int)(_draft ?? mode.Value), false,
            new Il2CppSystem.Nullable<int>(), new Il2CppSystem.Nullable<int>(), false);
    }

    private static void Closed(SettingsScreen __instance)
    {
        if (_active is not { } menu || menu._screen?.Pointer != __instance.Pointer) return;
        menu._screen = null;
        menu._draft = null;
        menu.Detach();
    }

    private void Detach()
    {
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

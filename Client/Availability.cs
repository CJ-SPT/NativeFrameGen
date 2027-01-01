using System;
using BepInEx.Configuration;

namespace NativeFrameGen;

// These are stable native IDs. The menu can omit unsupported multipliers independently.
internal enum GenerationMode { Off, FSR2x, DLSS2x, DLSS3x, DLSS4x, DLSS5x, DLSS6x, XeSS2x, XeSS3x, XeSS4x, DLSSDynamic }

// Report the first-person camera only. A checked preference alone says nothing about the render size.
internal enum DlaaState { Waiting, Upscaling, Active, Failed }

internal readonly record struct DlaaStatus(DlaaState State, int Width = 0, int Height = 0,
    int OutputWidth = 0, int OutputHeight = 0)
{
    internal static DlaaStatus Measure(bool native, bool evaluated, int cameraWidth, int cameraHeight,
        int dlssWidth, int dlssHeight, int outputWidth, int outputHeight)
    {
        if (!evaluated || cameraWidth <= 0 || cameraHeight <= 0 || outputWidth <= 0 || outputHeight <= 0)
            return default;
        if (cameraWidth != dlssWidth || cameraHeight != dlssHeight ||
            (native && (cameraWidth != outputWidth || cameraHeight != outputHeight)))
            return new(DlaaState.Failed);
        return new(native ? DlaaState.Active : DlaaState.Upscaling, cameraWidth, cameraHeight,
            outputWidth, outputHeight);
    }

    internal string Summary => State switch
    {
        DlaaState.Active => $"NVIDIA DLAA active: {Width}x{Height} to {OutputWidth}x{OutputHeight}.",
        DlaaState.Upscaling => $"DLSS input: {Width}x{Height} to {OutputWidth}x{OutputHeight}.",
        DlaaState.Failed => "DLAA could not be verified. Check the plugin log.",
        _ => "Waiting for the first-person camera to render in a raid."
    };
}

// Only commit controls the player actually edited, even if a save completes after closing the menu.
internal readonly record struct GraphicsEdits(GenerationMode? Mode, bool? Dlaa, bool? FrameWarp)
{
    internal bool HasChanges => Mode.HasValue || Dlaa.HasValue || FrameWarp.HasValue;

    internal GraphicsEdits Commit(ModeSetting mode, ConfigEntry<bool> dlaa, ConfigEntry<bool> warp, GraphicsEdits current)
    {
        if (Mode is { } m) mode.Value = m;
        if (Dlaa is { } d) dlaa.Value = d;
        if (FrameWarp is { } w) warp.Value = w;
        return new(current.Mode == Mode ? null : current.Mode, current.Dlaa == Dlaa ? null : current.Dlaa,
            current.FrameWarp == FrameWarp ? null : current.FrameWarp);
    }
}

// BepInEx's AcceptableValueList requires IEquatable<T>, which excludes enums.
// Store the same supported labels in Configuration Manager and the game.
internal sealed class ModeSetting
{
    private readonly ConfigEntry<string> _entry;
    private readonly string[] _labels;
    private readonly GenerationMode[] _choices;
    internal ModeSetting(ConfigFile file, GenerationMode[] choices)
    {
        var migrate = LegacyEnabled(file.ConfigFilePath);
        _choices = choices;
        _labels = Array.ConvertAll(choices, Availability.Label);
        _entry = file.Bind("Graphics", "Mode", _labels[0],
            new ConfigDescription("Frame generation in first-person raids. Requires FSR 3, DLSS or DLAA. Turn NVIDIA Reflex off for Intel XeSS.",
                new AcceptableValueList<string>(_labels)));
        if (migrate) Value = GenerationMode.FSR2x;
    }

    // Read the previous prototype's checkbox before Bind writes the new default.
    private static bool LegacyEnabled(string path)
    {
        if (!System.IO.File.Exists(path)) return false;
        bool inGraphics = false, enabled = false;
        foreach (string raw in System.IO.File.ReadLines(path))
        {
            string line = raw.Trim();
            if (line.StartsWith('[')) inGraphics = line == "[Graphics]";
            if (!inGraphics || line.StartsWith('#')) continue;
            var pair = line.Split('=', 2, StringSplitOptions.TrimEntries);
            if (pair.Length != 2) continue;
            if (pair[0] == "Mode") return false;
            if (pair[0] == "Enabled") bool.TryParse(pair[1], out enabled);
        }
        return enabled;
    }

    internal GenerationMode Value
    {
        get => _choices[Math.Max(0, Array.IndexOf(_labels, _entry.Value))];
        set => _entry.Value = _labels[Math.Max(0, Array.IndexOf(_choices, value))];
    }
}

// Keep settings eligibility independent of transient raid state (menus, focus, camera).
internal static class Availability
{
    internal const string DlaaDescription =
        "Use native-resolution anti-aliasing with NVIDIA DLSS set to Quality. " +
        "Costs more GPU time than upscaling. Works with frame generation off or on.";

    internal static ConfigEntry<bool> BindDlaa(ConfigFile file) =>
        file.Bind("Graphics", "DLAA", false, DlaaDescription);

    internal const string WarpDescription =
        "Experimental. Reproject the scene toward the next raid camera rotation. Requires NVIDIA Reflex, " +
        "SeparateHUD and the bundled NVIDIA Frame Warp 310.7 runtime. Use alone or with NVIDIA DLSS frame generation. " +
        "Combining them is unofficial and can cause artifacts. Pauses in menus and magnified scopes.";

    internal static ConfigEntry<bool> BindWarp(ConfigFile file) =>
        file.Bind("Graphics", "FrameWarp", false, WarpDescription);

    internal static string? WarpIssue(GenerationMode mode, bool nvidia, bool installed, bool hud, bool reflex)
    {
        if (!nvidia) return "Frame Warp requires an NVIDIA RTX GPU on Direct3D 11.";
        if (!installed) return @"Missing FrameWarp\nvngx_latewarp.dll (310.7). Extract the full mod ZIP and restart the game.";
        if (mode == GenerationMode.FSR2x || mode.IsIntel()) return "Set Frame Generation to Off or NVIDIA DLSS for Frame Warp.";
        if (!hud) return "Enable SeparateHUD in Native Frame Generation to use Frame Warp.";
        if (!reflex) return "Turn on Tarkov's NVIDIA Reflex or Reflex + Boost to use Frame Warp.";
        return null;
    }

    internal static ConfigEntry<int> BindTarget(ConfigFile file) =>
        file.Bind("Graphics", "DynamicTargetFPS", 0,
            new ConfigDescription("Target output FPS for NVIDIA DLSS (Dynamic). Use 0 to follow the current monitor's refresh rate. Leaves the game's FPS limit unchanged.",
                new AcceptableValueRange<int>(0, 1000)));

    internal const string ReflexIssue = "Turn NVIDIA Reflex off to use Intel XeSS Frame Generation. XeSS uses Intel Xe Low Latency.";

    internal static bool IsIntel(this GenerationMode mode) =>
        mode is >= GenerationMode.XeSS2x and <= GenerationMode.XeSS4x;

    internal const string RedistIssue =
        @"FSR frame generation is disabled because the game could not load its DirectX 12 runtime (0x887E0003). " +
        @"Restore the matching D3D12\D3D12Core.dll in the SPT folder and restart the game.";

    internal static GenerationMode[] Modes(int maxNvidia, int maxIntel, bool allowFsr)
    {
        var modes = new System.Collections.Generic.List<GenerationMode> { GenerationMode.Off };
        if (allowFsr) modes.Add(GenerationMode.FSR2x);
        for (int n = 2; n <= Math.Min(6, maxNvidia); n++) modes.Add((GenerationMode)n);
        if (maxNvidia >= 3) modes.Add(GenerationMode.DLSSDynamic);
        for (int n = 2; n <= Math.Min(4, maxIntel); n++) modes.Add(GenerationMode.XeSS2x + (n - 2));
        return modes.ToArray();
    }

    internal static string Label(GenerationMode mode) => mode switch
    {
        GenerationMode.Off => "Off",
        GenerationMode.FSR2x => "AMD FSR (2x)",
        GenerationMode.DLSSDynamic => "NVIDIA DLSS (Dynamic)",
        >= GenerationMode.XeSS2x and <= GenerationMode.XeSS4x => $"Intel XeSS ({2 + (mode - GenerationMode.XeSS2x)}x)",
        _ => $"NVIDIA DLSS ({(int)mode}x)"
    };

    internal static string? DisplayIssue(bool direct3D11, bool reversedDepth, bool sdr, bool exclusive)
    {
        if (!direct3D11 || !reversedDepth) return "Frame generation requires Direct3D 11 and reversed depth.";
        if (!sdr) return "Frame generation requires SDR output.";
        if (exclusive) return "Select Borderless or Windowed mode to use frame generation.";
        return null;
    }

    internal static string? UpscalerIssue(bool dlss, bool fsr3) =>
        dlss || fsr3 ? null : "Enable AMD FSR 3.0 or NVIDIA DLSS to use frame generation.";
}

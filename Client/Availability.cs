using System;
using BepInEx.Configuration;

namespace NativeFrameGen;

// Also the ABI mode values. The dropdown is a prefix of this sequence.
internal enum GenerationMode { Off, FSR2x, DLSS2x, DLSS3x, DLSS4x, DLSS5x, DLSS6x }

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
internal readonly record struct GraphicsEdits(GenerationMode? Mode, bool? Dlaa)
{
    internal bool HasChanges => Mode.HasValue || Dlaa.HasValue;

    internal GraphicsEdits Commit(ModeSetting mode, ConfigEntry<bool> dlaa, GraphicsEdits current)
    {
        if (Mode is { } m) mode.Value = m;
        if (Dlaa is { } d) dlaa.Value = d;
        return new(current.Mode == Mode ? null : current.Mode, current.Dlaa == Dlaa ? null : current.Dlaa);
    }
}

// BepInEx's AcceptableValueList requires IEquatable<T>, which excludes enums.
// Store the same supported labels in Configuration Manager and the game.
internal sealed class ModeSetting
{
    private readonly ConfigEntry<string> _entry;
    private readonly string[] _labels;
    internal ModeSetting(ConfigFile file, GenerationMode[] choices)
    {
        var migrate = LegacyEnabled(file.ConfigFilePath);
        _labels = Array.ConvertAll(choices, Availability.Label);
        _entry = file.Bind("Graphics", "Mode", _labels[0],
            new ConfigDescription("Frame generation in first-person raids. Requires FSR 3, DLSS or DLAA.",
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
        get => (GenerationMode)Math.Max(0, Array.IndexOf(_labels, _entry.Value));
        set => _entry.Value = _labels[(int)value];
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

    internal static GenerationMode[] Modes(int maxNvidia)
    {
        var modes = System.Enum.GetValues<GenerationMode>();
        return modes[..(System.Math.Clamp(maxNvidia, 1, modes.Length - 1) + 1)];
    }

    internal static string Label(GenerationMode mode) => mode switch
    {
        GenerationMode.Off => "Off",
        GenerationMode.FSR2x => "AMD FSR (2x)",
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

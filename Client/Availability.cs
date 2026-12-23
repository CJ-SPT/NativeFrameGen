using System;
using BepInEx.Configuration;

namespace NativeFrameGen;

// Also the ABI mode values. The dropdown is a prefix of this sequence.
internal enum GenerationMode { Off, FSR2x, DLSS2x, DLSS3x, DLSS4x, DLSS5x, DLSS6x }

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
            new ConfigDescription("Frame generation in first-person raids. Requires FSR 3 or DLSS upscaling.",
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
        dlss || fsr3 ? null : "Enable AMD FSR 3.0 or NVIDIA DLSS upscaling to use frame generation.";
}

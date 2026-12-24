using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using UnityEngine;

namespace NativeFrameGen;

[StructLayout(LayoutKind.Sequential)]
internal struct Frame
{
    public Vector3 Position, Up, Right, Forward;
    public float Near, Far, Fov, DeltaMs, JitterX, JitterY, ScaleX, ScaleY;
    public int Reset, Copied;
    public Matrix4x4 View, Projection;
    public int TargetFps;
}

[StructLayout(LayoutKind.Sequential)]
internal struct Stats
{
    public int Captures, Dropped, Generated, Originals, Extras, Visible, Failed, RequireCopy;
    public override string ToString() =>
        $"source {(RequireCopy == 0 ? "D3D11" : "Unity copy")}, captured {Captures}, evaluations {Generated}, submitted {Originals} real + {Extras} generated, dropped {Dropped}, visible {Visible}";
}

[StructLayout(LayoutKind.Sequential)]
internal struct DisplayStats
{
    public int Hz, Observed, Midpoints, TargetFps, Multiplier;
}

// Keep loaded native modules resident for the lifetime of the game. Unity may have
// queued a render-thread callback when the managed plugin is being torn down.
internal sealed unsafe class Bridge
{
    private nint _amd, _nvidia, _intel, _latency;
    private readonly delegate* unmanaged<nint, nint, uint, uint, int> _intelMax;
    private readonly delegate* unmanaged<int, int, void> _simulation;
    private readonly delegate* unmanaged<nint, uint, int> _nvidiaMax;
    internal readonly nint Callback;
    private readonly delegate* unmanaged<nint, int, nint, nint, nint, nint, nint, nint, int> _start;
    private readonly delegate* unmanaged<int, Frame*, int> _frame;
    private readonly delegate* unmanaged<int, void> _pause;
    private readonly delegate* unmanaged<void> _stop;
    private readonly delegate* unmanaged<Stats> _stats;
    private readonly delegate* unmanaged<DisplayStats> _display;
    private readonly delegate* unmanaged<byte*, int, void> _error;

    public Bridge()
    {
        if (sizeof(Frame) != 220 || sizeof(Stats) != 32 || sizeof(DisplayStats) != 20)
            throw new InvalidOperationException("Native layout mismatch.");
        string dir = Path.GetDirectoryName(typeof(Bridge).Assembly.Location)!;
        var module = NativeLibrary.Load(Path.Combine(dir, "NativeFrameGen.Bridge.dll"));
        nint Find(string name) => NativeLibrary.GetExport(module, name);
        Callback = Find("NfgRender");
        _start = (delegate* unmanaged<nint, int, nint, nint, nint, nint, nint, nint, int>)Find("NfgStartV4");
        _intelMax = (delegate* unmanaged<nint, nint, uint, uint, int>)Find("NfgIntelMax");
        _simulation = (delegate* unmanaged<int, int, void>)Find("NfgSimulation");
        _nvidiaMax = (delegate* unmanaged<nint, uint, int>)Find("NfgNvidiaMax");
        _frame = (delegate* unmanaged<int, Frame*, int>)Find("NfgFrameV2");
        _pause = (delegate* unmanaged<int, void>)Find("NfgPause");
        _stats = (delegate* unmanaged<Stats>)Find("NfgStats");
        _display = (delegate* unmanaged<DisplayStats>)Find("NfgDisplayV2");
        _stop = (delegate* unmanaged<void>)Find("NfgStop");
        _error = (delegate* unmanaged<byte*, int, void>)Find("NfgError");
    }

    private static nint LoadRuntime(string name, string sha256)
    {
        string file = Path.Combine(Path.GetDirectoryName(typeof(Bridge).Assembly.Location)!, name);
        using var stream = File.OpenRead(file);
        if (Convert.ToHexString(SHA256.HashData(stream)) != sha256)
            throw new InvalidDataException($"Unexpected {name}. Reinstall Native Frame Generation.");
        return NativeLibrary.Load(file);
    }

    public int NvidiaMaximum(uint deviceId)
    {
        if (_nvidia == 0) _nvidia = LoadRuntime("nvngx_dlssg.dll",
            "8D59D49B36410DD6B62FEF2503A5871D347415BD85D943FA0848563A95DD50C7");
        int max = _nvidiaMax(_nvidia, deviceId);
        if (max < 0) throw new InvalidOperationException(Error());
        return max;
    }

    public int IntelMaximum(uint vendorId, uint deviceId)
    {
        if (_latency == 0) _latency = LoadRuntime("libxell.dll",
            "D2030DCD694FDA8F2EC7E044B13E6DB8F0B56D4BA9113A5EFAD334E3F3DED8C7");
        if (_intel == 0) _intel = LoadRuntime("libxess_fg.dll",
            "EC5E0C65E075570C6EDE72618BB666D0BE0C2E10B2EA9762C0FE8CB8E375AB27");
        int max = _intelMax(_intel, _latency, vendorId, deviceId);
        if (max < 0) throw new InvalidOperationException(Error());
        return max;
    }

    public void Simulation(int session, bool begin) => _simulation(session, begin ? 1 : 0);

    public int Start(GenerationMode mode, nint hwnd, Texture color, Texture depth, Texture motion, Texture? scene)
    {
        if (mode == GenerationMode.FSR2x && _amd == 0) _amd = LoadRuntime("amd_fidelityfx_framegeneration_dx12.dll",
            "1429C91128D59A20120DD09B189A7E7DDFECF7E7B700D825BCE4C4C6E9C0D451");
        var runtime = mode.IsIntel() ? _intel : mode == GenerationMode.FSR2x ? _amd : _nvidia;
        int id = _start(runtime, (int)mode, hwnd,
            color.GetNativeTexturePtr(), depth.GetNativeTexturePtr(), motion.GetNativeTexturePtr(),
            scene?.GetNativeTexturePtr() ?? 0, mode.IsIntel() ? _latency : 0);
        if (id == 0) throw new InvalidOperationException(Error());
        return id;
    }

    public void Submit(int id, Frame frame)
    {
        int token = _frame(id, &frame);
        if (token > 0) GL.IssuePluginEvent(Callback, token);
    }

    public string Error()
    {
        byte* message = stackalloc byte[512];
        _error(message, 512);
        return Marshal.PtrToStringAnsi((nint)message) ?? "Native frame generation failed";
    }

    public Stats Stats => _stats();
    public DisplayStats Display => _display();
    public void Pause(int id) => _pause(id);
    public void Stop() => _stop();
}

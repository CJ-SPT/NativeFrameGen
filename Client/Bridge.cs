using System;
using System.ComponentModel;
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
    // Unity's Mono profile lacks NativeLibrary. Use cached delegates for native calls.
    // Resolve exports once from the plugin's own DLL, including the render-thread pointer.
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, ExactSpelling = true, SetLastError = true)]
    private static extern nint LoadLibraryW(string path);

    [DllImport("kernel32.dll", CharSet = CharSet.Ansi, ExactSpelling = true)]
    private static extern nint GetProcAddress(nint module, string name);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int StartFn(nint runtime, int mode, nint window, nint color, nint depth, nint motion, nint scene, nint latency);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int IntelMaxFn(nint runtime, nint latency, uint vendorId, uint deviceId);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int NvidiaMaxFn(nint runtime, uint deviceId);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate void SimulationFn(int session, int begin);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int FrameFn(int session, Frame* frame);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate void PauseFn(int session);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate void StopFn();
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate Stats StatsFn();
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate DisplayStats DisplayFn();
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate void ErrorFn(byte* message, int capacity);

    private nint _amd, _nvidia, _intel, _latency;
    internal readonly nint Callback;
    private readonly StartFn _start;
    private readonly IntelMaxFn _intelMax;
    private readonly NvidiaMaxFn _nvidiaMax;
    private readonly SimulationFn _simulation;
    private readonly FrameFn _frame;
    private readonly PauseFn _pause;
    private readonly StopFn _endCapture;
    private readonly StopFn _stop;
    private readonly StatsFn _stats;
    private readonly DisplayFn _display;
    private readonly ErrorFn _error;

    public Bridge()
    {
        if (IntPtr.Size != 8 || sizeof(Frame) != 220 || sizeof(Stats) != 32 || sizeof(DisplayStats) != 20)
            throw new InvalidOperationException("Native layout mismatch.");
        var module = Load("NativeFrameGen.Bridge.dll");
        nint Find(string name)
        {
            var address = GetProcAddress(module, name);
            return address != 0 ? address : throw new EntryPointNotFoundException(name);
        }
        T Bind<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(Find(name));
        Callback = Find("NfgRender");
        _start = Bind<StartFn>("NfgStartV4");
        _intelMax = Bind<IntelMaxFn>("NfgIntelMax");
        _simulation = Bind<SimulationFn>("NfgSimulation");
        _nvidiaMax = Bind<NvidiaMaxFn>("NfgNvidiaMax");
        _frame = Bind<FrameFn>("NfgFrameV2");
        _pause = Bind<PauseFn>("NfgPause");
        _endCapture = Bind<StopFn>("NfgEndCapture");
        _stats = Bind<StatsFn>("NfgStats");
        _display = Bind<DisplayFn>("NfgDisplayV2");
        _stop = Bind<StopFn>("NfgStop");
        _error = Bind<ErrorFn>("NfgError");
    }

    private static nint Load(string name, string? sha256 = null)
    {
        string? directory = Path.GetDirectoryName(typeof(Bridge).Assembly.Location);
        if (string.IsNullOrEmpty(directory)) throw new InvalidOperationException("Cannot locate the plugin directory.");
        string file = Path.Combine(directory, name);
        using var stream = sha256 == null ? null : File.OpenRead(file);
        if (stream != null)
        {
            using var hash = SHA256.Create();
            if (BitConverter.ToString(hash.ComputeHash(stream)).Replace("-", "") != sha256)
                throw new InvalidDataException($"Unexpected {name}. Reinstall Native Frame Generation.");
        }
        var module = LoadLibraryW(file);
        if (module == 0)
        {
            var error = new Win32Exception(Marshal.GetLastWin32Error());
            throw new DllNotFoundException($"Could not load {file}. {error.Message}", error);
        }
        return module;
    }

    public int NvidiaMaximum(uint deviceId)
    {
        if (_nvidia == 0) _nvidia = Load("nvngx_dlssg.dll",
            "8D59D49B36410DD6B62FEF2503A5871D347415BD85D943FA0848563A95DD50C7");
        int max = _nvidiaMax(_nvidia, deviceId);
        if (max < 0) throw new InvalidOperationException(Error());
        return max;
    }

    public int IntelMaximum(uint vendorId, uint deviceId)
    {
        if (_latency == 0) _latency = Load("libxell.dll",
            "D2030DCD694FDA8F2EC7E044B13E6DB8F0B56D4BA9113A5EFAD334E3F3DED8C7");
        if (_intel == 0) _intel = Load("libxess_fg.dll",
            "EC5E0C65E075570C6EDE72618BB666D0BE0C2E10B2EA9762C0FE8CB8E375AB27");
        int max = _intelMax(_intel, _latency, vendorId, deviceId);
        if (max < 0) throw new InvalidOperationException(Error());
        return max;
    }

    public void Simulation(int session, bool begin) => _simulation(session, begin ? 1 : 0);

    public int Start(GenerationMode mode, nint hwnd, Texture color, Texture depth, Texture motion, Texture? scene)
    {
        if (mode == GenerationMode.FSR2x && _amd == 0) _amd = Load("amd_fidelityfx_framegeneration_dx12.dll",
            "1429C91128D59A20120DD09B189A7E7DDFECF7E7B700D825BCE4C4C6E9C0D451");
        var runtime = mode.IsIntel() ? _intel : mode == GenerationMode.FSR2x ? _amd : _nvidia;
        int id = _start(runtime, (int)mode, hwnd,
            color.GetNativeTexturePtr(), depth.GetNativeTexturePtr(), motion.GetNativeTexturePtr(),
            scene?.GetNativeTexturePtr() ?? IntPtr.Zero, mode.IsIntel() ? _latency : 0);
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
    public void EndCapture() => _endCapture();
    public void Stop() => _stop();
}

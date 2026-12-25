# Exercise the managed/native boundary on the game's own Mono runtime. Run in
# a separate process so Unity's runtime and the DLLs are gone before packaging.
param([Parameter(Mandatory)][string]$GameRoot,
      [Parameter(Mandatory)][string]$Client,
      [Parameter(Mandatory)][string]$GameAssembly,
      [string]$FrameWarpRuntime)
$ErrorActionPreference = 'Stop'
$artifacts = Join-Path $PSScriptRoot '..\artifacts'
$dir = Join-Path $artifacts $(if ($FrameWarpRuntime) { 'bridge-test-warp' } else { 'bridge-test' })
if ($FrameWarpRuntime) {
    [void][IO.Directory]::CreateDirectory("$dir\FrameWarp")
    Copy-Item -LiteralPath $FrameWarpRuntime -Destination "$dir\FrameWarp\nvngx_latewarp.dll" -Force
}
[void][IO.Directory]::CreateDirectory($dir)
Copy-Item -LiteralPath $Client,$GameAssembly -Destination $dir -Force
foreach ($dll in 'NativeFrameGen.Bridge.dll','sdk\ngx\nvngx_dlssg.dll','sdk\intel\bin\libxell.dll','sdk\intel\bin\libxess_fg.dll') {
    Copy-Item -LiteralPath (Join-Path $artifacts $dll) -Destination $dir -Force
}
$game = (Resolve-Path -LiteralPath $GameRoot).Path
Push-Location -LiteralPath $dir
try {
    @'
using System;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;

static class MonoTest
{
    const string Mono = "mono-2.0-bdwgc.dll";
    [DllImport(Mono)] static extern void mono_set_assemblies_path([MarshalAs(UnmanagedType.LPUTF8Str)] string path);
    [DllImport(Mono)] static extern IntPtr mono_jit_init_version(string name, string version);
    [DllImport(Mono)] static extern IntPtr mono_domain_assembly_open(IntPtr domain, string file);
    [DllImport(Mono)] static extern int mono_jit_exec(IntPtr domain, IntPtr assembly, int argc, string[] args);
    [DllImport(Mono)] static extern void mono_jit_cleanup(IntPtr domain);

    // Start as a standalone .NET host, then run this same assembly under Mono.
    public static int Main(string[] args)
    {
        if (Type.GetType("Mono.Runtime") != null)
        {
            try { Verify(); return 0; }
            catch (Exception ex) { Console.Error.WriteLine(ex); return 1; }
        }
        var root = args[0];
        var runtime = Path.Combine(root, @"MonoBleedingEdge\EmbedRuntime");
        Environment.SetEnvironmentVariable("PATH", runtime + ";" + Environment.GetEnvironmentVariable("PATH"));
        mono_set_assemblies_path(Environment.CurrentDirectory + ";" + Path.Combine(root, @"EscapeFromTarkov_Data\Managed") + ";" + Path.Combine(root, @"BepInEx\core"));
        var domain = mono_jit_init_version("Bridge", "v4.0.30319");
        if (domain == IntPtr.Zero) return 1;
        const string exe = "MonoTest.exe";
        var assembly = mono_domain_assembly_open(domain, exe);
        int exit = assembly == IntPtr.Zero ? 1 : mono_jit_exec(domain, assembly, 1, new[] { exe });
        mono_jit_cleanup(domain);
        return exit;
    }

    static void Verify()
    {
        var plugin = Assembly.LoadFrom("NativeFrameGen.dll");
        // Apply and remove the real patches in Mono without executing the game methods.
        var harmonyType = Assembly.Load("0Harmony").GetType("HarmonyLib.Harmony", true);
        var harmony = Activator.CreateInstance(harmonyType, new object[] { "com.cj.nativeframegen.tests" });
        foreach (var name in new[] { "GraphicsMenu", "Dlaa" })
        {
            var type = plugin.GetType("NativeFrameGen." + name, true);
            var ctor = type.GetConstructors(BindingFlags.NonPublic | BindingFlags.Instance | BindingFlags.Public)[0];
            var target = ctor.Invoke(new object[ctor.GetParameters().Length]);
            type.GetMethod("Install", BindingFlags.NonPublic | BindingFlags.Instance).Invoke(target, new[]{harmony});
            ((IDisposable)target).Dispose();
            Console.WriteLine("PASS: installed and removed " + name + " Harmony patches on Unity Mono.");
        }

        const BindingFlags statics = BindingFlags.Static | BindingFlags.NonPublic;
        var input = plugin.GetType("NativeFrameGen.InputTiming", true);
        var install = input.GetMethod("Install", statics);
        var log = Activator.CreateInstance(install.GetParameters()[1].ParameterType, new object[] { "Input timing test" });
        // The isolated host has no preloader to set the chainloader's config path.
        var paths = Assembly.Load("BepInEx").GetType("BepInEx.Paths", true);
        paths.GetMethod("set_BepInExConfigPath", statics).Invoke(null, new object[] { Path.GetFullPath("test.cfg") });
        var hollywood = plugin.GetType("NativeFrameGen.HollywoodCam", true);
        if (hollywood.GetMethod("Detect", statics).Invoke(null, new[] { log }) != null)
            throw new Exception("HollywoodCam should be absent from the isolated Mono host.");
        Console.WriteLine("PASS: optional camera detection without HollywoodCam installed on Unity Mono.");
        install.Invoke(null, new[] { harmony, log });
        if (input.GetField("_harmony", statics).GetValue(null) != harmony)
            throw new Exception("Failed to patch the EFT input update");
        input.GetMethod("Uninstall", statics).Invoke(null, null);
        if (input.GetField("_harmony", statics).GetValue(null) != null)
            throw new Exception("Failed to release the input hook");
        Console.WriteLine("PASS: installed and removed the EFT input update prefix on Unity Mono.");

        var bridge = plugin.GetType("NativeFrameGen.Bridge", true);
        var instance = Activator.CreateInstance(bridge);
        foreach (string name in new[] { "Stats", "Display", "WarpStats", "Timing" })
        {
            var stats = bridge.GetProperty(name).GetValue(instance, null);
            foreach (var field in stats.GetType().GetFields(BindingFlags.Public | BindingFlags.Instance))
                if (Convert.ToDouble(field.GetValue(stats)) != 0) throw new Exception("Unexpected idle " + name + "." + field.Name);
        }

        // The public wrappers read Unity's live clock. Exercise their actual
        // native delegates with a pinned Frame and explicit times in this host.
        const BindingFlags fields = BindingFlags.NonPublic | BindingFlags.Instance;
        var submit = (Delegate)bridge.GetField("_frame", fields).GetValue(instance);
        var camera = (Delegate)bridge.GetField("_lateCamera", fields).GetValue(instance);
        var frameType = plugin.GetType("NativeFrameGen.Frame", true);
        var frame = GCHandle.Alloc(Activator.CreateInstance(frameType), GCHandleType.Pinned);
        bridge.GetMethod("Simulation").Invoke(instance, new object[] { 1, true });
        try
        {
            IntPtr data = frame.AddrOfPinnedObject();
            IntPtr view = IntPtr.Add(data, Marshal.OffsetOf(frameType, "View").ToInt32());
            foreach (float age in new[] { -1f, 15.25f })
                if ((int)submit.DynamicInvoke(1, data, age) != 0)
                    throw new Exception("Unexpected capture token for an idle session");
            camera.DynamicInvoke(1, 2, view, 0, 16.5f);
            camera.DynamicInvoke(1, 2, view, 1, 16.5f);
            camera.DynamicInvoke(1, 2, IntPtr.Zero, 1, 0f);
        }
        finally { frame.Free(); }
        Console.WriteLine("PASS: idle NfgTimingV3, NfgFrameV3 and provisional, confirmed and suppressed NfgLateCameraV3 calls.");
        bridge.GetMethod("Pause").Invoke(instance, new object[] { 1 });
        bridge.GetMethod("EndCapture").Invoke(instance, null);
        bridge.GetMethod("Stop").Invoke(instance, null);
        var start = (Delegate)bridge.GetField("_start", fields).GetValue(instance);
        var none = IntPtr.Zero;
        int id = (int)start.DynamicInvoke(none, 0, none, none, none, none, none, none, none);
        var error = (string)bridge.GetMethod("Error").Invoke(instance, null);
        if (id != 0 || error != "Invalid frame generation mode") throw new Exception("Unexpected bridge error: " + error);

        id = (int)start.DynamicInvoke(none, 11, none, none, none, none, none, none, none);
        if (id != 0 || (string)bridge.GetMethod("Error").Invoke(instance, null) != "Invalid frame generation mode")
            throw new Exception("Standalone Frame Warp should require the runtime.");
        Console.WriteLine("PASS: Mono Frame Warp stats, camera submission and missing-runtime guard.");

        string warpFile = (string)bridge.GetField("WarpFile", statics).GetRawConstantValue();
        bool installed = (bool)bridge.GetProperty("HasWarpFile", statics).GetValue(null, null);
        if (installed != File.Exists(warpFile)) throw new Exception("Incorrect Frame Warp runtime detection");
        if (installed)
        {
            var load = bridge.GetMethod("Load", statics);
            try
            {
                load.Invoke(null, new object[] { warpFile, "incorrect" });
                throw new Exception("Loaded a mismatched Frame Warp runtime");
            }
            catch (TargetInvocationException ex)
            {
                if (!(ex.InnerException is InvalidDataException)) throw;
            }
            var module = (IntPtr)load.Invoke(null, new object[] {
                warpFile, "4CD075C1602458F731480DB39C8C84965FB15C36E77C5ECC3304A6C199A893D2" });
            if (module == IntPtr.Zero) throw new Exception("Missing Frame Warp module");
            Console.WriteLine("PASS: Mono Frame Warp path, mismatched hash rejection and runtime load.");
        }

        // Load the signed runtimes, using absent adapter IDs to avoid starting a renderer.
        if ((int)bridge.GetMethod("NvidiaMaximum").Invoke(instance, new object[] { uint.MaxValue }) != 0 ||
            (int)bridge.GetMethod("IntelMaximum").Invoke(instance, new object[] { uint.MaxValue, uint.MaxValue }) != 0)
            throw new Exception("Unexpected GPU capability.");
        Console.WriteLine("PASS: Unity Mono bridge exports, stats, idle frame submission, error handling and adapter probes.");
    }
}
'@ | Set-Content -LiteralPath MonoTest.cs
    & "$env:windir\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /platform:x64 /out:MonoTest.exe MonoTest.cs
    if ($LASTEXITCODE) { throw 'Mono bridge test build failed.' }
    # The standalone JIT reports unresolved Unity engine internal calls while
    # compiling the patches. Save diagnostics, and fail on any actual invocation.
    & .\MonoTest.exe $game *> mono-test.txt
    if ($LASTEXITCODE) { throw "Mono bridge test failed ($LASTEXITCODE). See $dir\mono-test.txt" }
    Get-Content mono-test.txt | Select-String '^PASS:'
} finally {
    Pop-Location
}

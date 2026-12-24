# Exercise the managed/native boundary on the game's own Mono runtime. Run in
# a separate process so Unity's runtime and the DLLs are gone before packaging.
param([Parameter(Mandatory)][string]$GameRoot,
      [Parameter(Mandatory)][string]$Client,
      [Parameter(Mandatory)][string]$GameAssembly)
$ErrorActionPreference = 'Stop'
$artifacts = Join-Path $PSScriptRoot '..\artifacts'
$dir = Join-Path $artifacts 'bridge-test'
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

        var bridge = plugin.GetType("NativeFrameGen.Bridge", true);
        var instance = Activator.CreateInstance(bridge);
        foreach (string name in new[] { "Stats", "Display" })
        {
            var stats = bridge.GetProperty(name).GetValue(instance, null);
            foreach (var field in stats.GetType().GetFields())
                if ((int)field.GetValue(stats) != 0) throw new Exception("Unexpected idle " + name);
        }

        // Without a live session, Submit must return before calling Unity's GL API.
        var frame = Activator.CreateInstance(plugin.GetType("NativeFrameGen.Frame", true));
        bridge.GetMethod("Simulation").Invoke(instance, new object[] { 1, true });
        bridge.GetMethod("Submit").Invoke(instance, new object[] { 1, frame });
        bridge.GetMethod("Pause").Invoke(instance, new object[] { 1 });
        bridge.GetMethod("EndCapture").Invoke(instance, null);
        bridge.GetMethod("Stop").Invoke(instance, null);
        var start = (Delegate)bridge.GetField("_start", BindingFlags.NonPublic | BindingFlags.Instance).GetValue(instance);
        var none = IntPtr.Zero;
        int id = (int)start.DynamicInvoke(none, 0, none, none, none, none, none, none);
        var error = (string)bridge.GetMethod("Error").Invoke(instance, null);
        if (id != 0 || error != "Invalid frame generation mode") throw new Exception("Unexpected bridge error: " + error);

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

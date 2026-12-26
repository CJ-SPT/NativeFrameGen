Native Frame Generation 1.2.1  |  Compatibility checker
SPT 4.1.x and 5.0.x  |  64-bit Windows 10 or 11

Extract the entire ZIP to its own folder and open NativeFrameGen-Checker.exe.
Keep the runtimes folder next to the EXE. The checker runs without SPT or the
mod installed. No administrator access is needed.

If you have multiple GPUs, select the one Tarkov uses. Checks start
automatically. Use Copy
report (Ctrl+C) to share the results, or Run again (F5) after a driver change.
To create a text report covering every adapter, run this from the same folder:

    NativeFrameGen-Checker.exe --report report.txt

Available        The GPU and driver passed this capability check.
Unavailable      The feature or a prerequisite is unavailable on this setup.
Check in game    Confirm in Tarkov. DLAA uses the game's own DLSS runtime.
Unverified       A check failed or a runtime file was missing. Try extracting
                 a fresh copy and checking your graphics driver.

The checker uses DirectX and the same AMD, Intel and NVIDIA runtimes as the
mod. It checks shared textures and fences, creates a 1080p FSR context,
queries XeSS with Xe Low Latency at 1080p and checks NVIDIA NGX support.
Actual operation also depends on your resolution, game settings and drivers.
It cannot measure FPS, latency, image quality or stability during a raid.

Frame generation and standalone Frame Warp require borderless or windowed
mode, SDR and DLSS or FSR 3.0 upscaling. Use DLSS Quality to enable DLAA.
Turn NVIDIA Reflex off for XeSS. Frame Warp requires Reflex On or On + Boost
and SeparateHUD. It works by itself. Pairing it with DLSS frame generation
is experimental.
If DLSS frame generation is unavailable on an RTX 40 or 50 series card,
check hardware-accelerated GPU scheduling (HAGS) in Windows and your driver.

The checker does not install the mod or change your game or driver settings.
Each check runs in a separate process. The checker does not upload reports.
Vendor libraries can create their usual local caches.

This software contains source code provided by NVIDIA Corporation.
See the included AMD, Intel and NVIDIA notices.

https://github.com/CJ-SPT/NativeFrameGen/releases/tag/V1.2.1

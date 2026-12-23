# Native Frame Generation for SPT 5

**1.0.0 · Windows x64 · SPT 5.0.0 · EFT 1.3.5.1.48982 · Unity 6000.5.7f1**

Experimental client plugin. [Forge description](modpage.md) · [Release ZIP](artifacts/NativeFrameGen.zip)

> **Tarkov’s in-game FPS counter doesn’t count generated frames.** It shows the game’s base frame rate, so the number can stay the same even when motion looks smoother. See [Checking performance](#checking-performance) to verify that frame generation is working.

## Installation

Close SPT and extract the ZIP into the SPT root. Keep all six files in `BepInEx/plugins/NativeFrameGen`. No server changes, driver profile edits or replacements for Tarkov's DLSS or Reflex files are needed. To uninstall, close the game and delete this plugin folder. Optionally delete `BepInEx/config/com.cj.nativeframegen.cfg` to reset the saved preferences.

## Graphics settings

1. Leave the game on Direct3D 11. The bridge requires a GPU capable of Direct3D 12 feature level 12_0. Select borderless or windowed SDR. The plugin checks for `hdr-display-enabled=0` in Unity's `boot.config`.
2. Select AMD FSR 3.0 or NVIDIA DLSS. For native-resolution anti-aliasing, see [NVIDIA DLAA](#nvidia-dlaa).
3. Under **Settings → Graphics → Frame Generation**, select a mode and press **Save**. The control is below AMD FSR 3.0. Hover over a disabled control for the reason. The same selection is available under **Native Frame Generation → Graphics → Mode** in BepInEx Configuration Manager. Changes there apply directly.

| Mode | What the plugin does |
| --- | --- |
| Off | Leaves the original game output active. Default on fresh installations. |
| AMD FSR (2x) | Generates one intermediate using FSR 3.1.5. An enabled prototype checkbox migrates to this mode. |
| NVIDIA DLSS (2x) | Generates one intermediate using NVIDIA NGX. |
| NVIDIA DLSS (3x–6x) | Generates two to five intermediate frames with Multi Frame Generation. Each multiplier is offered only up to the reported GPU and driver limit. |

NVIDIA support is queried at startup and checked again against the actual rendering device. If unavailable, check driver support, hardware-accelerated GPU scheduling and the plugin log. An unsupported saved choice resolves to Off. AMD FSR remains available independently of the NVIDIA runtime.

Only local first-person raids are captured, including magnified scopes. Opening the inventory or menus and losing focus pause capture. The scope uses the main camera's motion and depth, so check for artifacts around the lens. Try disabling **Advanced → SeparateHUD** for HUD artifacts. If the log reports suspension, switch to Off and save, then reselect a mode and save.

## NVIDIA DLAA

In **Settings → Graphics**, set **NVIDIA DLSS** to **Quality**, enable **NVIDIA DLAA** below **Frame Generation**, then press **Save**. The toggle is off by default and appears on NVIDIA systems running Direct3D 11. It requires working DLSS in Tarkov. You can leave frame generation off or pair DLAA with either supported backend.

DLAA renders at the output resolution. At 2560 × 1440, for example, the GPU shades all 2560 × 1440 pixels instead of the 1707 × 960 input used by DLSS Quality on the test system. This can reduce base FPS. The game still displays **Quality**. Selecting another DLSS mode or FSR suspends the override and preserves the preference. Uncheck **NVIDIA DLAA** and save to restore normal Quality upscaling.

To check the result, enter a raid, let the first-person view render for a few seconds and reopen **Settings → Graphics**. The **NVIDIA DLAA** row shows the measured input resolution. Hover over it for input and output sizes. At 1440p, look for **NVIDIA DLAA (2560×1440)**. **DLSS 1707×960** means the camera is still upscaling. **Waiting** means there is no confirmed first-person sample yet. **Save to apply** means the checkbox has an unsaved edit.

The same preference is available under **Native Frame Generation → Graphics → DLAA** in BepInEx Configuration Manager. With **Advanced → DebugLogging** enabled, look for `NVIDIA DLAA active` and matching input and output dimensions in `BepInEx/LogOutput.log`. If the renderer rejects DLAA, the plugin attempts to restore DLSS Quality and logs a warning. Toggle DLAA off and save, then on and save to retry.

## Checking performance

Enable **Native Frame Generation → Advanced → DebugLogging** in BepInEx Configuration Manager to log capture state changes, frame statistics and session summaries. This is off by default. Startup messages, warnings and errors remain visible.

Search `BepInEx/LogOutput.log` for `Native Frame Generation`. The in-game FPS counter tracks original frames. `submitted/s` includes generated frames. Windows may skip submissions, and DXGI display samples can be incomplete. The plugin leaves monitor settings and frame limits alone.

Start at 2x. At 90 game FPS a 180 Hz display already has room for only one extra frame per input. Additional generation costs GPU time and can increase input delay. The tests below measure synthetic output and submissions. In-raid smoothness, latency, optics, HUD quality and the live dropdown still need game testing.

## Build and test

Keep the project under `<SPT>/Development`. Use PowerShell 7.3+, a .NET 10 SDK or later with .NET 10 targeting packs, Visual Studio x64 C++ tools and a Windows SDK. The SPT installation supplies BepInEx and IL2CPP references. The settings test requires a PowerShell runtime using .NET 10 or later.

```powershell
pwsh -NoProfile -File .\Build.ps1 -Test
```

This command builds both DLLs, exercises the presenter in a hidden window and packages the ZIP. Add `-Deploy` with SPT closed to install. Omitting `-Test` only skips tests. Building the managed solution alone leaves the native bridge unchanged.

[Sdk.ps1](Sdk.ps1) caches pinned [AMD FidelityFX SDK v2.0.0](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/releases/tag/v2.0.0) and [NVIDIA DLSS SDK 310.9.16](https://github.com/NVIDIA/DLSS/tree/9981c6350dc58c0ce21f024fd65e31e851c31689) components after checking hashes and runtime signatures. The release includes [AMD's notice](AMD-LICENSE.md) and the [NVIDIA RTX SDK license](https://github.com/NVIDIA/DLSS/blob/9981c6350dc58c0ce21f024fd65e31e851c31689/LICENSE.txt). This software contains source code provided by NVIDIA Corporation. Review the SDK distribution and attribution terms before publication.

## Implementation

- [GraphicsMenu.cs](Client/GraphicsMenu.cs) integrates both graphics controls, tooltips and Save/Discard behavior. [Plugin.cs](Client/Plugin.cs) selects the local raid camera and controls the capture lifetime.
- [Dlaa.cs](Client/Dlaa.cs) selects [NVIDIA's DLAA quality value](https://github.com/NVIDIA/DLSS/blob/9981c6350dc58c0ce21f024fd65e31e851c31689/include/nvsdk_ngx_defs.h) on a copy of the Quality profile at renderer creation and reconfigures existing cameras on settings changes. The readout compares the first-person camera input, DLSS evaluation dimensions and output target after the renderer advances. The game owns the renderer, jitter and DLSS runtime. The original profile and saved game enum stay intact.
- [Capture.cs](Client/Capture.cs) collects motion, reversed depth, display color and optional pre-HUD color. It supplies unjittered GPU projection and view matrices to the NVIDIA backend.
- [Bridge.cpp](Native/Bridge.cpp) transfers D3D11 textures through GPU-shared resources to the D3D12 device on the same adapter. The worker presents intermediates in time order, then the original, using DirectComposition. Camera cuts, input gaps, scope transitions and resume reset history. The bridge retains the game's original swap chain.
- [Nvidia.h](Native/Nvidia.h) uses the direct NGX D3D12 API. It updates the previous camera once per consumed input, converts UV motion into signed render-pixel units, and evaluates each intermediate with a one-based index. The experimental normalized-scale implementation missed target positions. Both fractional and integral position tests passed after conversion to pixels.
- [Presenter.cpp](Tests/Presenter.cpp) tests the bound back buffer and explicit copy paths, blank inputs, resets, pause, stale callbacks, resume and teardown. A separate test build with [PixelCheck.h](Tests/PixelCheck.h) reads a scanline of each generated image. It checks a 129-pixel target within 1.5 pixels of its expected center and 6 pixels of its width. This readback is excluded from the packaged bridge.
- [Dlaa.h](Tests/Dlaa.h) hosts the installed `DLSSImporter.dll` on the test D3D11 device and feeds its native-resolution output into the same pixel checks. This exercises the native graphics path. The in-game menu, camera transitions and visual quality still need a live raid check.

The test logs include [FSR pixels](artifacts/pixels/fsr.txt), [NVIDIA pixels](artifacts/pixels/nvidia.txt), [DLAA with FSR](artifacts/pixels/dlaa-fsr.txt), [DLAA with NVIDIA](artifacts/pixels/dlaa-nvidia.txt), [FSR pacing](artifacts/pacing.txt) and [NVIDIA pacing](artifacts/nvidia-pacing.txt). NVIDIA tests skip on unsupported systems.

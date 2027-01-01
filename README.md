# Native Frame Generation for SPT 5

**1.2.2 · Windows x64 · SPT 5.0.x · EFT 1.3.5.1.48982 · Unity 6000.5.7f1**

Experimental client plugin. [Forge description](modpage.md) · [Releases](https://github.com/CJ-SPT/NativeFrameGen/releases) · [Patch notes](PATCHNOTES-1.2.2.md)

> **Use `fps 1` in a raid.** With DLSS, FSR or standalone Frame Warp, Tarkov’s counter shows submitted FPS, base FPS, frame times and input-to-present delay. See [Checking performance](#checking-performance).

## Compatibility checker

**Check your GPU first** with the [optional Windows compatibility checker](https://github.com/CJ-SPT/NativeFrameGen/releases/download/V1.2.2/NativeFrameGen-Checker-1.2.2.zip). Extract the entire checker ZIP into its own folder and run `NativeFrameGen-Checker.exe`. It works without SPT installed. Select the GPU Tarkov uses to see which features and multipliers are available. Use **Copy report** to share the results.

**Available** means a runtime check passed on this GPU and driver. **Unavailable** means a requirement was missing. **Check in game** covers features such as DLAA that need the game’s renderer for confirmation. **Unverified** indicates a failed check, such as a missing DLL. The checker leaves game settings alone and measures no in-raid frame rates.

For a report on every adapter, run `NativeFrameGen-Checker.exe --report report.txt`. To build from source, use `pwsh -File .\Compatibility\Checker\Build.ps1 -Test` with the same Windows build tools as the mod. The build uses the signed Frame Warp runtime installed alongside the plugin or supplied via `-FrameWarpRuntime`.

## Installation

Close SPT and extract the ZIP into the SPT root. Keep all ten files in `BepInEx/plugins/NativeFrameGen/`, including the `FrameWarp` subfolder. No server changes, driver profile edits or replacements for Tarkov's DLSS or Reflex files are needed. To uninstall, close the game and delete this plugin folder. Optionally delete `BepInEx/config/com.cj.nativeframegen.cfg` to reset the saved preferences.

If an earlier SPT 5.0.x archive contains only nine files, the missing file is `FrameWarp/nvngx_latewarp.dll`. With the game closed, extract the complete mod ZIP or copy just `runtimes/nvngx_latewarp.dll` from the 1.2.2 checker into that subfolder. Keep the checker itself outside SPT.

## Checker passes but the game reports 0x887E0003

`D3D12_ERROR_INVALID_REDIST` means Windows could not use the game's [DirectX 12 Agility SDK configuration](https://devblogs.microsoft.com/directx/gettingstarted-dx12agility/). The checker runs in its own process. It can pass while Tarkov's DirectX 12 device fails to start. DLAA runs on the game's DirectX 11 renderer and can still work.

1. Close the game. In the SPT folder containing `EscapeFromTarkov.exe`, check `D3D12\D3D12Core.dll`. EFT **1.3.5.1.48982** requests SDK **618**. The matching x64 file here is version **1.618.1.0**.
2. If the file is missing or mismatched, restore it from a verified copy of the same game build. For **48982** you can also open [Microsoft's 1.618.1 package](https://www.nuget.org/packages/Microsoft.Direct3D.D3D12/1.618.1) as a ZIP and extract only `build/native/bin/x64/D3D12Core.dll` to that folder. Leave Windows system files alone.
3. Restart and check `BepInEx/LogOutput.log`. Reselect the desired mode if it reverted to Off. If the error persists, include the file version and the Native Frame Generation startup lines in your report.

On this build, only that specific error triggers a retry on the same GPU using the Windows DirectX 12 runtime for DLSS frame generation, XeSS and Frame Warp. This requires [independent device support](https://microsoft.github.io/DirectX-Specs/d3d/IndependentDevices.html). FSR frame generation stays unavailable until the game runtime works again because FidelityFX 3.1.5 can crash during its first dispatch on the fallback device. FSR upscaling is unaffected.

## Graphics settings

1. Leave the game on Direct3D 11. The bridge requires a GPU capable of Direct3D 12 feature level 12_0. Select borderless or windowed SDR. The plugin checks for `hdr-display-enabled=0` in Unity's `boot.config`.
2. Select AMD FSR 3.0 or NVIDIA DLSS. For native-resolution anti-aliasing, see [NVIDIA DLAA](#nvidia-dlaa).
3. Under **Settings → Graphics → Frame Generation**, select a mode and press **Save**. The control is below AMD FSR 3.0. Hover over a disabled control for the reason. The same selection is available under **Native Frame Generation → Graphics → Mode** in BepInEx Configuration Manager. Changes there apply directly.

| Mode | What the plugin does |
| --- | --- |
| Off | Disables interpolation. Uses the original game output unless you enable Frame Warp separately. |
| AMD FSR (2x) | Generates one intermediate using FSR 3.1.5. An enabled prototype checkbox migrates to this mode. |
| NVIDIA DLSS (2x) | Generates one intermediate using NVIDIA NGX. |
| NVIDIA DLSS (3x–6x) | Generates two to five intermediate frames with Multi Frame Generation. Each multiplier is offered only up to the reported GPU and driver limit. |
| NVIDIA DLSS (Dynamic) | Adjusts the number of intermediates to target your monitor’s refresh rate. Requires NVIDIA Multi Frame Generation support of at least 3x. |
| Intel XeSS (2x) | Generates one intermediate using XeSS-FG and Xe Low Latency (XeLL). Turn NVIDIA Reflex off. |
| Intel XeSS (3x–4x) | Generates two or three intermediates on GPUs that report support for Intel Multi Frame Generation. |

The plugin checks NVIDIA and Intel support independently at startup and again on the game's rendering device. An unsupported saved choice resolves to Off. AMD FSR frame generation requires a working game DirectX 12 runtime. For missing NVIDIA modes, check the plugin log, driver support and hardware-accelerated GPU scheduling.

**For Intel XeSS**, select FSR 3.0, DLSS or DLAA as usual, turn **NVIDIA Reflex** off if present, then pick **Intel XeSS (2x)** under **Frame Generation** and save. The plugin leaves the Reflex setting under your control and suspends XeSS while Reflex is on. [Intel's XeSS-FG guide](https://github.com/intel/xess/blob/v3.0.2/doc/xess_fg_developer_guide_english.md) lists Shader Model 6.4 support for non-Intel GPUs and a maximum of 2x on those GPUs. This integration adds frame generation only.

Frame generation stays active in local first-person raids, including magnified scopes, inventory, looting and in-raid menus. Opening or closing a menu resets interpolation history. If the game loses focus or the raid camera stops rendering, the plugin hides its output and keeps the session ready to resume. There is no 10-second timeout. Leaving the raid or turning off both frame generation and Frame Warp releases the session.

**Visit Trader and subtitles** — Tarkov handles trader visits and the tutorial intro directly. During raid dialogue, cutscenes or visible subtitles, the plugin pauses capture and hides its output. Capture resumes with fresh camera history when gameplay returns. Your graphics preferences stay saved.

The scope uses the main camera's motion and depth, so check for artifacts around the lens. If the HUD looks distorted, disable Frame Warp first. If needed, try disabling **Advanced → SeparateHUD** too. Frame Warp requires SeparateHUD. If the log reports suspension, switch to Off and save, then reselect a mode and save.

## NVIDIA Reflex 2 (Frame Warp)

**Off by default, experimental, RTX only.** Frame Warp adjusts the scene toward a more recent first-person camera rotation. Your aim, shots and game simulation stay under Tarkov's control. Tarkov supplies Reflex Low Latency. [NVIDIA's Reflex page](https://developer.nvidia.com/performance-rendering-tools/reflex) still lists general Frame Warp integration as pending. [NVIDIA currently lists DLSS Frame Generation as incompatible](https://www.nvidia.com/en-us/geforce/news/reflex-2-frame-warp-available-now-in-the-finals/). Combining them here uses an unofficial, separately tested NGX pass in the mod's own presenter.

1. Extract the complete release ZIP. It includes NVIDIA’s **nvngx_latewarp.dll 310.7.0** in `BepInEx/plugins/NativeFrameGen/FrameWarp/`. The plugin checks SHA-256 `4CD075C1602458F731480DB39C8C84965FB15C36E77C5ECC3304A6C199A893D2` before loading. Leave Tarkov's Reflex and DLSS files in place.
2. Keep **Advanced → SeparateHUD** enabled. Use the same display and upscaler settings as above. Turn on Tarkov's **NVIDIA Reflex** or **On + Boost**.
3. Start with **Frame Generation → Off**, check **NVIDIA Reflex 2 (Frame Warp)** below DLAA and click **Save**. The same preference is available as **Graphics → FrameWarp** in BepInEx. To try interpolation, select a fixed **NVIDIA DLSS** multiplier or **Dynamic**. FSR and XeSS frame generation suspend the warp preference.
4. Turn slowly in a raid, then hover over **NVIDIA Reflex 2 (Frame Warp)** to see the session counts. These count warp evaluations, including frames where an earlier correction is fading out. The counts include adjustments based on previous captures when a newer rotation is unavailable. Check `BepInEx/LogOutput.log` for initialization and the first applied warp.

Menu and magnified scope transitions reset camera history. The mod skips new warp samples in these views, during camera cuts and on very fast turns. Check for edge artifacts, doubled weapon outlines or HUD errors. If needed, uncheck Frame Warp and save to keep your selected interpolation mode. A runtime failure suspends Frame Warp and retries the selected mode without it. To restore normal output completely, uncheck Frame Warp and select **Off**.

During slow turns, Frame Warp smooths small, uneven changes in camera rotation. If standalone mode finishes before the next camera update, it shares small rotations across two outputs. At 100 base FPS this can move the displayed scene up to 5 ms behind a steady turn. This affects only the rendered image.

For a slow-pan check, face a corner with one wall nearby and another farther away. Turn left and right slowly. The two surfaces should move together while the weapon and HUD stay steady. The mod compares scene motion with the captured camera before shifting nearby surfaces. Missing or inaccurate motion vectors can still affect this check.

## Dynamic Multi Frame Generation

Select **NVIDIA DLSS (Dynamic)** in **Frame Generation** and save. The mod reads the refresh rate of the monitor showing the game and checks for changes once a second. On a 180 Hz monitor, a steady 60 base FPS calls for 3x. At 75 FPS, the mod mixes 2x and 3x to aim for 180 FPS. At or above the target, it passes through original frames. The game’s FPS cap stays unchanged.

To set a different target, change **Native Frame Generation → Graphics → DynamicTargetFPS** in BepInEx Configuration Manager. Use **0** for automatic detection, with 60 FPS as a fallback if Windows cannot report the refresh rate. A positive value sets an explicit target in FPS. Changes apply during play and affect only Dynamic mode. GPU load, the supported multiplier and the display can limit the result.

The mod chooses the frame count and uses NVIDIA NGX for interpolation. It does not enable [Streamline’s Dynamic MFG mode](https://github.com/NVIDIA-RTX/Streamline/blob/main/docs/ProgrammingGuideDLSS_G.md#63-enabling-dynamic-multi-frame-generation) or change NVIDIA app settings. AMD FSR and Intel XeSS retain their fixed modes. [Intel’s integration guide](https://github.com/intel/xess/blob/v3.0.2/doc/xess_fg_developer_guide_english.md) recommends changing XeSS multipliers only on user request because switching can trigger shader compilation.

## NVIDIA DLAA

In **Settings → Graphics**, set **NVIDIA DLSS** to **Quality**, enable **NVIDIA DLAA** below **Frame Generation**, then press **Save**. The toggle is off by default and appears on NVIDIA systems running Direct3D 11. It requires working DLSS in Tarkov. You can leave frame generation off or pair DLAA with any available frame generation mode.

The plugin applies DLAA only to the local first-person raid camera. It leaves other cameras at Tarkov’s settings. If a cutscene borrows the raid camera, the plugin leaves its existing upscaler in place until gameplay resumes.

DLAA renders at the output resolution. At 2560 × 1440, for example, the GPU shades all 2560 × 1440 pixels instead of the 1707 × 960 input used by DLSS Quality on the test system. This can reduce base FPS. The game still displays **Quality**. Selecting another DLSS mode or FSR suspends the override and preserves the preference. Uncheck **NVIDIA DLAA** and save to restore normal Quality upscaling.

To check the result, enter a raid, let the first-person view render for a few seconds and reopen **Settings → Graphics**. The **NVIDIA DLAA** row shows the measured input resolution. Hover over it for input and output sizes. At 1440p, look for **NVIDIA DLAA (2560×1440)**. **DLSS 1707×960** means the camera is still upscaling. **Waiting** means there is no confirmed first-person sample yet. **Save to apply** means the checkbox has an unsaved edit.

The same preference is available under **Native Frame Generation → Graphics → DLAA** in BepInEx Configuration Manager. With **Advanced → DebugLogging** enabled, look for `NVIDIA DLAA active` and matching input and output dimensions in `BepInEx/LogOutput.log`. If the renderer rejects DLAA, the plugin attempts to restore DLSS Quality and logs a warning. Toggle DLAA off and save, then on and save to retry.

## Checking performance

Enter `fps 1` in Tarkov’s console. After about one second of active presentation, the built-in counter expands to show a line like this. Use `fps 0` to hide it.

`180 FPS (66 base) | 6.2ms p95 | 45ms input`

On a narrow panel the counter keeps both frame rates and the input delay and hides p95. When timing data becomes unavailable, the panel keeps the last reading for up to two seconds and then shows **Waiting**.

- **FPS** counts all frames successfully submitted to Windows. **Base** counts only the originals in the same time window. In this example the mod submitted 66 original and 114 generated frames per second. Dropped originals can make the base value lower than Tarkov’s game loop rate. Windows can display fewer frames.
- **p95** means 95% of the gaps between submissions lasted 6.2 ms or less in this example.
- **Input** averages the time from the start of Tarkov’s input update to the successful return of Present for the matching original frame, rounded to milliseconds. It includes the time spent in the mod’s queue. Generated frames and dropped submissions are excluded. A dash means there were no matching inputs.

Frame Warp may apply a newer camera rotation before that original arrives. The measurement follows the original game frame. It excludes device polling, display scanout and any rendering still queued after Present returns.

XeSS manages its own presentation timing. Use its queue counts in the Graphics tooltip.

Open **Settings → Graphics** during a raid and hover over **Frame Generation**. The tooltip shows original, generated and dropped frame counts for the latest one-second sample, or a reason capture is waiting. Samples can include in-raid menus. **XeSS queued** comes from Intel's swap chain. Windows may display fewer frames. This readout works with debug logging off.

On a Radeon GPU, enable **AMD FSR 3.0** for upscaling, select **Intel XeSS (2x)** for frame generation and save. Keep other frame generation software off during the test. The plugin uses the active FSR 3 copy material for depth and motion when available.

Enable **Native Frame Generation → Advanced → DebugLogging** in BepInEx Configuration Manager to log capture state changes, frame statistics and session summaries. This is off by default. Startup messages, warnings and errors remain visible.

Each input timing sample in the log breaks down the same original frames into four intervals. **Game** ends at the end-of-frame submission. **Render callback** covers delivery to Unity’s render thread and queuing the capture. **Queue** measures the wait until the presentation worker picks it up. **Worker and pacing** covers the rest through the original Present call, including GPU waits and any intermediate frames. The four averages add up to the total, subject to rounding.

Search `BepInEx/LogOutput.log` for `Native Frame Generation`. Compare `game frames/s` with the successful real and generated submissions. The log uses a longer reporting interval than the on-screen counter. DXGI display samples can be incomplete. The plugin leaves monitor settings and frame limits alone.

To check session reuse, open your inventory for 20 seconds and close it without changing graphics settings. With debug logging enabled, look for `Capturing in-raid menu frames` or a camera wait message followed by `Capturing first-person frames`. There should be no `Closing frame generation session` or new `Starting` entry during that sequence.

To check subtitle handling, enable **DebugLogging** and try **Visit Trader**, then the tutorial opening. The trader world should log `Capture disabled during trader visits` with a frame generation mode selected. During a raid, look for `Capture paused for dialogue or a cutscene` or `Capture paused for subtitles`, followed by `Capturing first-person frames` after playback. The intro video can run before a raid exists, in which case capture stays idle.

In Dynamic mode, look for `Dynamic target` and the latest multiplier. The multiplier can change between consecutive inputs. Use `submitted/s` to check the average over the sample period.

Start at 2x. At 90 game FPS a 180 Hz display already has room for only one extra frame per input. Additional generation costs GPU time and can increase input delay. The tests below measure synthetic output and submissions. In-raid smoothness, latency, optics, HUD quality and the live dropdown still need game testing.

## RTSS and crashes during raids

**Frame Generation → Off** still runs the presenter if **NVIDIA Reflex 2 (Frame Warp)** is enabled. To stop the presenter completely, switch both off and save. You can leave DLAA enabled.

Start **RivaTuner Statistics Server** before launching Tarkov. When version 1.2.2 detects the RTSS hook at capture startup, it uses a separate Direct3D 11 device on the same GPU for final presentation. This covers standalone Frame Warp, DLSS with or without Frame Warp and FSR. Frame generation still runs on Direct3D 12. XeSS retains Intel's Direct3D 12 swap chain.

Check `BepInEx/LogOutput.log` for `RTSS detected. Using Direct3D 11 for final presentation.` If you started RTSS after capture began, restart Tarkov so the hook can be detected when the presenter starts.

For XeSS or earlier SPT 5 releases, the [optional RTSS profile](Compatibility/RTSS/README.txt) selects RTSS's native D3D12 overlay renderer for `EscapeFromTarkov.exe`. This setting covers the original standalone Frame Warp chain too. It has no effect on the new D3D11 output path.

Close the game and exit RTSS. Copy [EscapeFromTarkov.exe.cfg](Compatibility/RTSS/EscapeFromTarkov.exe.cfg) into the RTSS **Profiles** directory. If a profile already exists, back it up and merge the setting into its `[RendererDirect3D12]` section instead of overwriting it. Restart RTSS and SPT. Other installs using the same executable name also use this profile.

```ini
[RendererDirect3D12]
D3D11on12=0
```

With the RTSS 7.3.5 default renderer we observed a D3D11 access violation in a call from `RTSSHooks64.dll` during XeSS presentation. With the profile above, the unmodified 1.1.0 bridge completed three standalone XeSS runs on an RTX 5070 with MSI Afterburner and RTSS running. This still needs confirmation in a raid. If the crash persists, set **Application detection level** to **None** for Tarkov in RTSS and restart the game. That also disables the RTSS frame limiter for Tarkov.

## ReShade and raid startup

The mod creates its own presentation surface when it receives the first eligible raid camera. Version 1.1.0 marks those buffers for copies and keeps the Direct3D 12 device alive until all session resources have been released. In standalone tests with ReShade 6.8.0 and 6.9.1, ReShade kept its main runtime and skipped the mod's secondary surface. A ReShade log warning about a missing `DXGI_USAGE_RENDER_TARGET_OUTPUT` flag is expected for this surface. Effects that ReShade applies after the mod captures the scene may be absent from the generated view.

If the game crashes on raid entry, check which mod version loaded in `BepInEx/LogOutput.log`. Enable **Advanced → DebugLogging** for one attempt. Save that log, `ReShade.log` and the Unity crash report if available before relaunching. Compare the same raid with ReShade unloaded and the same frame generation, upscaler and DLAA settings. Toggling effects in the overlay leaves ReShade loaded. Report the GPU, driver, ReShade version, enabled add-ons and whether the issue persists with frame generation Off.

## Build and test

Keep the project under `<SPT>/Development`. Use PowerShell 7.3+, a .NET 10 SDK or later with .NET 10 targeting packs, Visual Studio x64 C++ tools and a Windows SDK. The SPT installation supplies BepInEx and IL2CPP references. The settings test requires a PowerShell runtime using .NET 10 or later.

```powershell
pwsh -NoProfile -File .\Build.ps1 -Test
```

This command builds both DLLs and exercises the presenter in a hidden window. Add `-Deploy` with SPT closed to install the mod. Deployment leaves RTSS settings alone. Omitting `-Test` only skips tests. Building the managed solution alone leaves the native bridge unchanged.

The build looks for NVIDIA's 310.7.0 runtime at `<SPT>/BepInEx/plugins/NativeFrameGen/FrameWarp/nvngx_latewarp.dll`. To use another copy, pass `-FrameWarpRuntime "C:\path\to\nvngx_latewarp.dll"`. The build verifies the signature and hash before using the DLL for tests, packaging and deployment. A failed check stops the build.

With the verified runtime, the build writes `artifacts/NativeFrameGen-1.2.2.zip` and `artifacts/NativeFrameGen.zip` with all ten files, plus the separate `artifacts/NativeFrameGen-RTSS.zip`. If no runtime is installed or supplied, the build writes only `artifacts/NativeFrameGen-dev.zip` without Frame Warp and leaves existing release ZIPs untouched.

The optional tests in `artifacts/framewarp-tests` check camera displacement, HUD and near-depth markers, stale updates, cuts, standalone output, DLSS 2x, Dynamic, native DLAA and delayed camera input. The tests cannot measure end-to-end latency or confirm live raid behavior.

The bridge builds against the pinned [DirectX header](https://github.com/microsoft/DirectX-Headers/tree/v1.618.2) for the current device factory interface. The test build also runs `artifacts/InvalidRedist.exe`, a separate presenter that requests a missing Agility runtime and checks the FSR error. To test recovery on a supported GPU, run it from `artifacts` with `--nvidia` or `--intel`. For `--warp --nvidia`, run `..\InvalidRedist.exe` from `artifacts/framewarp-tests`. The tests leave the game files unchanged.

[Sdk.ps1](Sdk.ps1) caches pinned [AMD FidelityFX SDK v2.0.0](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/releases/tag/v2.0.0) and [NVIDIA DLSS SDK 310.9.16](https://github.com/NVIDIA/DLSS/tree/9981c6350dc58c0ce21f024fd65e31e851c31689) components after checking hashes and runtime signatures. The release includes [AMD's notice](AMD-LICENSE.md) and the [NVIDIA RTX SDK license](https://github.com/NVIDIA/DLSS/blob/9981c6350dc58c0ce21f024fd65e31e851c31689/LICENSE.txt). This software contains source code provided by NVIDIA Corporation. Review the SDK distribution and attribution terms before publication.

[Intel XeSS SDK 3.0.2](https://github.com/intel/xess/releases/tag/v3.0.2) supplies the signed `libxess_fg.dll` and `libxell.dll` runtimes. The ZIP includes the [Intel license](https://github.com/intel/xess/blob/v3.0.2/LICENSE.txt) as `INTEL-LICENSE.txt`.

## Implementation

- [InputTiming.cs](Client/InputTiming.cs) timestamps the start of the input update without reading any key or button values. [PresentTiming.h](Native/PresentTiming.h) matches successful original submissions to their input markers. [QueuePacing.h](Native/QueuePacing.h) detects sustained waits. Fixed modes gradually shorten presentation intervals. Dynamic can schedule fewer intermediates during recovery.
- [RaidCounter.cs](Client/RaidCounter.cs) displays the compact readout on the original FPS label. It reserves space in the row and its enclosing panel, fits the text to that space and routes the game’s updates to a hidden copy. Stopping capture or using `fps 0` restores the original reference and layout.
- [GraphicsMenu.cs](Client/GraphicsMenu.cs) integrates the graphics controls, tooltips and Save/Discard behavior. [Plugin.cs](Client/Plugin.cs) selects the local raid camera and controls the capture lifetime.
- [FrameWarp.h](Native/FrameWarp.h) uses the NGX feature 15 interface documented by [Warp Lab](https://github.com/chasmlol/reflex2-warp-lab/blob/main/docs/FINDINGS.md). LateUpdate supplies a provisional camera rotation and end-of-frame confirms the final pose. The worker starts preparing the warp up to one millisecond before its submission deadline. [WarpCorrection.h](Native/WarpCorrection.h) adjusts the correction for rounding when Dynamic alternates multipliers. For slow turns it uses the time between captured and following views, even when one of the mouse increments is zero. It spreads confirmed stops across the remaining frames and limits each correction to 0.006 radians or less at narrow fields of view. Camera cuts and invalidations clear the correction immediately.
- [Composite.hlsl](Native/Composite.hlsl) transfers small grading differences to the moving image and restores fractional pixel motion when the warp selects the nearest texel. For geometry within 1.25 m, it compares captured motion with the motion of a fixed world point at that depth. It checks both ends of the reprojection to keep the weapon steady. It remembers near-surface motion for up to three captures when the velocity is too small to distinguish a wall from a weapon. [CameraHistory.h](Native/CameraHistory.h) removes large world offsets before transforming between cameras. [NearPan.h](Tests/NearPan.h) moves two markers at different depths past a stationary weapon and HUD in opposite directions at 60 and 80 base FPS and checks the resulting pixels. It also tests quarter-pixel turns and alternating zero and one pixel steps at 100 base FPS. [SlowPanCheck.h](Tests/SlowPanCheck.h) exercises irregular source timing and late camera poses.
- [PresentDeadline.h](Native/PresentDeadline.h) advances the presentation clock as soon as Present returns. The worker reserves at most 250 microseconds for a precise final wait. After a long stall the next deadline leaves at least 80% of a normal interval.
- When Frame Warp runs with NVIDIA frame generation, the presentation thread requests higher scheduling priority so it can prepare a late pose and submit each frame on time. The game process priority and global timer resolution stay unchanged.
- [Dlaa.cs](Client/Dlaa.cs) selects [NVIDIA's DLAA quality value](https://github.com/NVIDIA/DLSS/blob/9981c6350dc58c0ce21f024fd65e31e851c31689/include/nvsdk_ngx_defs.h) on a copy of the Quality profile at renderer creation and reconfigures existing cameras on settings changes. The readout compares the first-person camera input, DLSS evaluation dimensions and output target after the renderer advances. The game owns the renderer, jitter and DLSS runtime. The original profile and saved game enum stay intact.
- [Capture.cs](Client/Capture.cs) collects motion, reversed depth, display color and optional pre-HUD color. A replacement camera with the same output size, render size, upscaler and HUD setting reuses the session. Menu and scope changes reset history on the next submitted frame. [FrameFeedback.cs](Client/FrameFeedback.cs) records submissions for the Graphics tooltip.
- [Bridge.cpp](Native/Bridge.cpp) transfers D3D11 textures through GPU-shared resources to the D3D12 device on the same adapter. AMD and NVIDIA use DirectComposition. Camera cuts, input gaps, scope transitions and resume reset history. The bridge retains the game's original swap chain.
- [Intel.h](Native/Intel.h) connects XeLL to the Intel proxy swap chain on a non-interactive child window. XeSS-FG handles interpolation and pacing. Debug counts come from the SDK's last present status. They count queued frames and cannot confirm physical display. The Intel tests cover DLAA, pacing, both HUD paths, child visibility, history resets and teardown. The Intel proxy owns its output images, so these tests check submission counts without pixel readback.
- [Nvidia.h](Native/Nvidia.h) uses the direct NGX D3D12 API. It updates the previous camera once per consumed input, converts UV motion into signed render-pixel units, and evaluates each intermediate with a one-based index. The experimental normalized-scale implementation missed target positions. Both fractional and integral position tests passed after conversion to pixels.
- [Dynamic.h](Native/Dynamic.h) uses Unity’s unscaled frame interval, carries fractional counts across consecutive pairs and bounds each count by the GPU limit. Within the supported range, the presenter targets a uniform gap between submissions across multiplier changes. At 180 Hz that gap is 5.56 ms. Individual originals can shift by up to half a refresh interval from rounding alone. At fractional rates between 1x and 2x, the bridge keeps NGX history current even on pairs that submit only the original. It skips evaluations during sustained bypass and resets history on re-entry.
- [Presenter.cpp](Tests/Presenter.cpp) tests the bound back buffer and explicit copy paths, blank inputs, resets, pause, stale callbacks, resume and teardown. A separate test build with [PixelCheck.h](Tests/PixelCheck.h) reads a scanline of each generated image. It checks a 129-pixel target within 1.5 pixels of its expected center and 6 pixels of its width. This readback is excluded from the packaged bridge.
- [Dlaa.h](Tests/Dlaa.h) hosts the installed `DLSSImporter.dll` on the test D3D11 device and feeds its native-resolution output into the same pixel checks. This exercises the native graphics path. The in-game menu, camera transitions and visual quality still need a live raid check.

The normal test suite forces D3D11 output in `artifacts/compat11` and checks that the first two copied scanlines match the shared image. It exercises simultaneous presentation, pauses and resume with standalone Frame Warp, DLSS 2x and Dynamic at 2560 × 1440 with DLAA when the corresponding features are available.

To check automatic detection with RTSS running, use the release bridge in `artifacts/framewarp-tests`. Run `.\Presenter.exe --dlaa "<absolute path to EscapeFromTarkov_Data\Plugins\x86_64>" --rtss --warp --nvidia`. Look for `RTSS active on D3D11 host` and `concurrent host and D3D11 output`. Mode 11 is standalone, 2 is DLSS 2x and 10 is Dynamic. Standalone should have zero extra presents.

The XeSS suite also runs DLSS Balanced preset K with a 1114 × 626 input and 1920 × 1080 output. For a separate visible RTSS test, copy the optional profile to RTSS's Profiles directory as `Presenter.exe.cfg` and enable the FPS display. From `artifacts`, run `./Presenter.exe --balanced "<absolute path to EscapeFromTarkov_Data\Plugins\x86_64>" --rtss --intel`. The test warms up the D3D11 host, checks that RTSS is attached, then presents both swap chains concurrently. Check for `d3d11on12.dll absent` and a final PASS. Remove the temporary test profile afterwards.

The build saves pacing logs under `artifacts/` and pixel checks under `artifacts/pixels/`. NVIDIA tests skip on unsupported systems.

For optional compatibility testing, use a separate copy of the built presenter and its runtimes in a test folder with ReShade configured for the presenter. Run `Presenter.exe --concurrent`, `Presenter.exe --concurrent --dynamic --nvidia` and `Presenter.exe --concurrent --intel`. Each run presents the hidden D3D11 host and D3D12 output concurrently. Inspect the ReShade log after each run for a second runtime or device reference warnings. This test does not load Tarkov or verify a player's preset.

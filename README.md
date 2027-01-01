# Native Frame Generation for SPT 4.1.x

**1.2.2 · Windows x64 · SPT 4.1.7 · EFT 0.16.9.5.40743 · Unity 2022.3.43f1 · BepInEx 5**

Experimental client port. [Forge description](modpage.md) · [Changes in 1.2.2](PATCHNOTES-1.2.2.md) · [Port notes](PATCHNOTES-1.1.0.md)

Branch `spt-4.1.x` builds the Mono client. The SPT 5 IL2CPP client lives on `master`. Use the ZIP built for your install.

> **Use `fps 1` in a raid.** The built-in counter shows submitted FPS, base FPS, frame pacing and input delay with DLSS, FSR and standalone Frame Warp. See [Checking performance](#checking-performance).

## Compatibility checker

**Check your GPU first** with the [optional Windows compatibility checker](https://github.com/CJ-SPT/NativeFrameGen/releases/download/V1.2.2/NativeFrameGen-Checker-1.2.2.zip). Extract the entire checker ZIP into its own folder and run `NativeFrameGen-Checker.exe`. It works without SPT installed. Select the GPU Tarkov uses to see which features and multipliers are available. Use **Copy report** to share the results.

**Available** means a runtime check passed on this GPU and driver. **Unavailable** means a requirement was missing. **Check in game** covers features such as DLAA that need the game’s renderer for confirmation. **Unverified** indicates a failed check, such as a missing DLL. The checker leaves game settings alone and measures no in-raid frame rates.

The [standalone checker source](https://github.com/CJ-SPT/NativeFrameGen/tree/master/Compatibility/Checker) is shared by both SPT versions.

## Installation

Close SPT and extract `NativeFrameGen-1.2.2-SPT-4.1.x.zip` into the SPT 4.1.x root. Keep all ten files in `BepInEx/plugins/NativeFrameGen/`, including the `FrameWarp` subfolder. No server changes, driver profile edits or replacements for Tarkov's DLSS or Reflex files are needed. To uninstall, close the game and delete this plugin folder. Optionally delete `BepInEx/config/com.cj.nativeframegen.cfg` to reset the saved preferences.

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

The plugin checks NVIDIA and Intel support independently at startup and again on the game's rendering device. An unsupported saved choice resolves to Off. AMD FSR remains available independently of both runtimes. For missing NVIDIA modes, check driver support, hardware-accelerated GPU scheduling and the plugin log.

**For Intel XeSS**, select FSR 3.0, DLSS or DLAA as usual, turn **NVIDIA Reflex** off if present, then pick **Intel XeSS (2x)** under **Frame Generation** and save. The plugin leaves the Reflex setting under your control and suspends XeSS while Reflex is on. [Intel's XeSS-FG guide](https://github.com/intel/xess/blob/v3.0.2/doc/xess_fg_developer_guide_english.md) lists Shader Model 6.4 support for non-Intel GPUs and a maximum of 2x on those GPUs. This integration adds frame generation only.

Frame generation stays active during local raids, including magnified scopes, inventory, looting and in-raid menus. Opening or closing a menu resets interpolation history. If you Alt+Tab or the raid camera temporarily stops supplying frames, the mod hides its output and keeps the session ready to resume. There is no 10-second timeout.

**Visit Trader and dialogue** — The mod skips trader visits and pauses frame generation and Frame Warp during dialogue, animated sequences and in-game cutscenes. It delays DLAA changes until gameplay resumes. Inventory, looting and ordinary in-raid menus remain eligible for frame generation.

**[HollywoodCam](https://sp-mod.com/mod/2201/hollywoodcam) support on SPT 4.1.x** is automatic. Install HollywoodCam separately. The plugin recognizes its third-person view on your local player and keeps frame generation running through shoulder views and freelook. Switching between first and third person, including first-person ADS, starts fresh frame history so the two perspectives never blend. Free camera and spectator views are excluded.

Frame Warp pauses in third person because it corrects rotation alone and the camera also moves around your character. It resumes automatically in ordinary first person. The saved setting stays on.

The scope uses the main camera's motion and depth, so check for artifacts around the lens. If the HUD looks distorted, disable Frame Warp first. If needed, try disabling **Advanced → SeparateHUD** too. Frame Warp requires SeparateHUD. If the log reports suspension, switch to Off and save, then reselect a mode and save.

## NVIDIA Reflex 2 (Frame Warp)

**Off by default, experimental, RTX only.** Frame Warp adjusts the scene toward a more recent first-person camera rotation. Your aim, shots and game simulation stay under Tarkov's control. Tarkov supplies Reflex Low Latency. [NVIDIA's Reflex page](https://developer.nvidia.com/performance-rendering-tools/reflex) still lists general Frame Warp integration as pending. [NVIDIA currently lists DLSS Frame Generation as incompatible](https://www.nvidia.com/en-us/geforce/news/reflex-2-frame-warp-available-now-in-the-finals/). Combining them here uses an unofficial, separately tested NGX pass in the mod's own presenter.

1. Extract the complete release ZIP. It includes NVIDIA’s **nvngx_latewarp.dll 310.7.0** in `BepInEx/plugins/NativeFrameGen/FrameWarp/`. The plugin checks SHA-256 `4CD075C1602458F731480DB39C8C84965FB15C36E77C5ECC3304A6C199A893D2` before loading. Leave Tarkov's Reflex and DLSS files in place.
2. Keep **Advanced → SeparateHUD** enabled. Use the same display and upscaler settings as above. Set Tarkov’s **NVIDIA Reflex Low Latency** to **On** or **On + Boost**.
3. Start with **Frame Generation → Off**, set **NVIDIA Reflex 2 (Frame Warp)** below DLAA to **On** and click **Save**. The same preference is available as **Graphics → FrameWarp** in BepInEx. To try interpolation, select a fixed **NVIDIA DLSS** multiplier or **Dynamic**. FSR and XeSS frame generation suspend the warp preference.
4. Turn slowly in a raid, then hover over **NVIDIA Reflex 2 (Frame Warp)** to see the session counts. These include small corrections from previous captures. Check `BepInEx/LogOutput.log` for initialization and the first applied warp.

During a slow turn, Frame Warp smooths uneven camera increments. When the next camera is unavailable in standalone mode, it shares small rotations across two outputs. This can put the displayed scene up to half a base frame behind a steady turn, about 5 ms at 100 base FPS. The game still uses its own camera for aim and shots.

Pan past a nearby corner and a distant surface in both directions. Check that the two surfaces travel together without shifting the HUD or dragging the weapon. Missing or inaccurate motion vectors can still affect the result.

Menu and magnified scope transitions reset camera history. The mod skips new warp samples in these views, during camera cuts and on very fast turns. Check for edge artifacts, doubled weapon outlines or HUD errors. If needed, set Frame Warp to **Off** and save to keep your selected interpolation mode. A runtime failure suspends Frame Warp and retries the selected mode without it. To restore normal output completely, set both **Frame Warp** and **Frame Generation** to **Off** and save.

## Dynamic Multi Frame Generation

Select **NVIDIA DLSS (Dynamic)** in **Frame Generation** and save. The mod checks the monitor refresh rate once a second. At 60 base FPS on a 180 Hz display, the mod aims for 3x. At 75 FPS it alternates 2x and 3x, aiming for 5.56 ms between submissions. Dynamic can temporarily generate fewer frames to clear a backlog. At or above target it passes through originals. The game’s FPS cap stays unchanged.

To set a different target, change **Native Frame Generation → Graphics → DynamicTargetFPS** in BepInEx Configuration Manager. Use **0** for automatic detection, with 60 FPS as a fallback if Windows cannot report the refresh rate. A positive value sets an explicit target in FPS. Changes apply during play and affect only Dynamic mode. GPU load, the supported multiplier and the display can limit the result.

The mod chooses the frame count and uses NVIDIA NGX for interpolation. It does not enable [Streamline’s Dynamic MFG mode](https://github.com/NVIDIA-RTX/Streamline/blob/main/docs/ProgrammingGuideDLSS_G.md#63-enabling-dynamic-multi-frame-generation) or change NVIDIA app settings. AMD FSR and Intel XeSS retain their fixed modes. [Intel’s integration guide](https://github.com/intel/xess/blob/v3.0.2/doc/xess_fg_developer_guide_english.md) recommends changing XeSS multipliers only on user request because switching can trigger shader compilation.

## NVIDIA DLAA

In **Settings → Graphics**, set **NVIDIA DLSS** to **Quality**, set **NVIDIA DLAA** below **Frame Generation** to **On**, then press **Save**. The dropdown defaults to Off and appears on NVIDIA systems running Direct3D 11. It requires working DLSS in Tarkov. You can leave frame generation off or pair DLAA with any available frame generation mode.

DLAA renders at the output resolution. At 2560 × 1440, for example, the GPU shades all 2560 × 1440 pixels instead of the 1707 × 960 input used by DLSS Quality on the test system. This can reduce base FPS. The game still displays **Quality**. Selecting another DLSS mode or FSR suspends the override and preserves the preference. Select **Off** under **NVIDIA DLAA** and save to restore normal Quality upscaling.

To check the result, enter a raid, let the camera render for a few seconds and reopen **Settings → Graphics**. The **NVIDIA DLAA** row shows the measured input resolution. Hover over it for input and output sizes. At 1440p, look for **NVIDIA DLAA (2560×1440)**. **DLSS 1707×960** means the camera is still upscaling. **Waiting** means there is no confirmed raid camera sample yet. **Save to apply** means the dropdown has an unsaved edit.

The same preference is available under **Native Frame Generation → Graphics → DLAA** in BepInEx Configuration Manager. With **Advanced → DebugLogging** enabled, look for `NVIDIA DLAA active` and matching input and output dimensions in `BepInEx/LogOutput.log`. If the renderer rejects DLAA, the plugin attempts to restore DLSS Quality and logs a warning. Toggle DLAA off and save, then on and save to retry.

## Checking performance

Enter `fps 1` in Tarkov’s console in a raid. With DLSS, FSR or standalone Frame Warp active, a typical line reads `180 FPS (66 base) | 6.2ms p95 | 45ms input`. Use `fps 0` to hide it.

- **FPS** counts successful submissions to Windows, including generated frames. **Base** counts originals in the same sample. In this example 66 originals and 114 generated frames were submitted per second. Windows can display fewer.
- **p95** means 95% of the gaps between submissions were at most 6.2 ms in this example. Narrow layouts omit this field.
- **Input** averages the interval from the start of Tarkov’s input update to the successful Present call for its corresponding original frame. The measurement includes time in the presentation queue. It excludes dropped frames, generated frames, hardware polling, remaining GPU work and monitor scanout. Missing input markers show `--`.

The counter retains the last valid sample through brief interruptions, then shows **Waiting**. XeSS manages its own presentation. Use the Graphics tooltip for its queue counts.

Open **Settings → Graphics** during a raid and hover over **Frame Generation**. The tooltip shows original, generated and dropped frame counts for the latest one-second sample, or a reason capture is waiting. Samples can include in-raid menus. **XeSS queued** comes from Intel's swap chain. Windows may display fewer frames. This readout works with debug logging off.

On a Radeon GPU, enable **AMD FSR 3.0** for upscaling, select **Intel XeSS (2x)** for frame generation and save. Keep other frame generation software off during the test. The plugin uses the same depth and motion pass on both upscalers.

Enable **Native Frame Generation → Advanced → DebugLogging** in BepInEx Configuration Manager to log capture state changes, frame statistics and session summaries. This is off by default. Startup messages, warnings and errors remain visible.

Search `BepInEx/LogOutput.log` for `Native Frame Generation`. Compare `game frames/s` with `submitted/s`, which includes generated frames. The delay breakdown includes the game, render callback, presentation queue and worker time. External overlays can miss the separate output, and DXGI display samples can be incomplete.

To check session reuse, open your inventory for 20 seconds and close it without changing graphics settings. With debug logging enabled, look for `Capturing in-raid menu frames` or a camera wait message followed by `Capturing first-person frames` or `Capturing HollywoodCam third-person frames`. With HollywoodCam, also toggle perspectives and enter and leave first-person ADS. There should be no `Closing frame generation session` or new `Starting` entry during those switches with unchanged render dimensions.

In Dynamic mode, look for `Dynamic target` and the latest multiplier. The multiplier can change between consecutive inputs. Use `submitted/s` to check the average over the sample period.

Start at 2x. At 90 game FPS a 180 Hz display already has room for only one extra frame per input. Additional generation costs GPU time and can increase input delay. The tests below measure synthetic output and submissions. In-raid smoothness, latency, optics, HUD quality and the live dropdown still need game testing.

## RTSS and raid startup

When `RTSSHooks64.dll` is present at session startup, FSR and DLSS use a D3D11 device for the final copy and presentation. Interpolation still runs on D3D12. This avoids the D3D11-on-12 overlay path seen in a raid crash with RTSS 7.3.5. The plugin changes no RTSS settings. XeSS uses its own D3D12 swap chain and remains susceptible to this issue.

If the game crashes just after spawning with **RivaTuner Statistics Server** active, try the [optional RTSS profile](Compatibility/RTSS/README.txt). It keeps RTSS running and selects its native D3D12 overlay renderer for `EscapeFromTarkov.exe`. This change is separate from the mod installation.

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

Keep a separate checkout under each install’s `Development` folder. To check out an existing local 4.1 branch alongside SPT 5, run `git worktree add "E:\SPT 4.1.x\Development\NativeFrameGen" spt-4.1.x` from the SPT 5 checkout once. Run the build from the 4.1 checkout. Use PowerShell 7.3+, a .NET 10 or later SDK, Visual Studio x64 C++ tools and the Windows SDK.

The managed plugin targets .NET Standard 2.1. It references the local Unity, BepInEx and SPT assemblies. On a fresh build 40743 install, [PrepareReference.cs](PrepareReference.cs) uses SharpHDiffPatch.Core 2.3.0 to apply the SPT launcher delta to a private reference under `artifacts/refs`. The installed game assembly stays untouched. Once the launcher has patched the game, `Build.ps1` uses the installed assembly directly.

```powershell
pwsh -NoProfile -File .\Build.ps1 -Test
```

This command builds both DLLs and runs the tests before packaging. The suite resolves the client's game references, checks settings and save callbacks, installs and removes the Harmony patches on Unity Mono, and runs the native presenter in a hidden window. The isolated Mono host has no Unity scene. Its JIT can log unbound engine calls while compiling methods. It does not invoke the camera or UI engine code. Add `-Deploy` with SPT closed to install the mod. Deployment leaves RTSS settings alone. Omitting `-Test` only skips tests. Building the managed solution alone leaves the native bridge unchanged.

The build looks for NVIDIA's 310.7.0 runtime at `<SPT>/BepInEx/plugins/NativeFrameGen/FrameWarp/nvngx_latewarp.dll`. To use another copy, pass `-FrameWarpRuntime "C:\path\to\nvngx_latewarp.dll"`. The build verifies the signature and hash before using the DLL for tests, packaging and deployment. A failed check stops the build.

With the verified runtime, the build writes `artifacts/NativeFrameGen-1.2.2-SPT-4.1.x.zip` and `artifacts/NativeFrameGen-SPT-4.1.x.zip` with all ten files, plus the separate `artifacts/NativeFrameGen-RTSS.zip`. If no runtime is installed or supplied, the build writes only `artifacts/NativeFrameGen-dev-SPT-4.1.x.zip` without Frame Warp and leaves existing release ZIPs untouched.

The optional tests in `artifacts/framewarp-tests` check camera displacement, HUD and near-depth markers, stale updates, cuts, standalone output, DLSS 2x, Dynamic, native DLAA, delayed camera input, NGX reuse and the Direct3D 11 presentation path. The tests cannot measure end-to-end latency or confirm live raid behavior.

[Sdk.ps1](Sdk.ps1) caches pinned [AMD FidelityFX SDK v2.0.0](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/releases/tag/v2.0.0) and [NVIDIA DLSS SDK 310.9.16](https://github.com/NVIDIA/DLSS/tree/9981c6350dc58c0ce21f024fd65e31e851c31689) components after checking hashes and runtime signatures. The release includes [AMD's notice](AMD-LICENSE.md) and the [NVIDIA RTX SDK license](https://github.com/NVIDIA/DLSS/blob/9981c6350dc58c0ce21f024fd65e31e851c31689/LICENSE.txt). This software contains source code provided by NVIDIA Corporation. Review the SDK distribution and attribution terms before publication.

[Intel XeSS SDK 3.0.2](https://github.com/intel/xess/releases/tag/v3.0.2) supplies the signed `libxess_fg.dll` and `libxell.dll` runtimes. The ZIP includes the [Intel license](https://github.com/intel/xess/blob/v3.0.2/LICENSE.txt) as `INTEL-LICENSE.txt`.

## Implementation

- [GraphicsMenu.cs](Client/GraphicsMenu.cs) integrates the three graphics dropdowns, tooltips and Save/Discard behavior. [Plugin.cs](Client/Plugin.cs) selects the local raid camera and controls the capture lifetime.
- [FrameWarp.h](Native/FrameWarp.h) uses the NGX feature 15 interface documented by [Warp Lab](https://github.com/chasmlol/reflex2-warp-lab/blob/main/docs/FINDINGS.md). LateUpdate sends a provisional view and end-of-frame confirms it. [WarpCorrection.h](Native/WarpCorrection.h) uses neighbouring rotations and the time between views to adjust the correction for each output. [CameraHistory.h](Native/CameraHistory.h) keeps the transforms relative to the camera for precision far from the map origin.
- [Composite.hlsl](Native/Composite.hlsl) keeps HUD pixels in place and compares motion against the captured view within 1.25 m. It converts the vertical motion vector from Unity 2022’s bottom-left coordinates, remembers near surfaces for up to three captures when motion is ambiguous, and samples fractional rotations between texels.
- [PresentDeadline.h](Native/PresentDeadline.h) bounds catch-up after stalls. [QueuePacing.h](Native/QueuePacing.h) detects sustained waits. DLSS with Frame Warp raises the scheduling priority of the presentation thread only.
- [RaidCounter.cs](Client/RaidCounter.cs) reuses the original label and redirects the game's periodic updates to a hidden copy until teardown. [InputTiming.cs](Client/InputTiming.cs) timestamps the input update without reading buttons or axes. [PresentTiming.h](Native/PresentTiming.h) pairs the timestamp with the original submission.
- [Dlaa.cs](Client/Dlaa.cs) selects NVIDIA quality value 5 on the FPS camera. In build 40743, `SSAAPropagator` bypasses DLSS at ratios within 0.001 of 1. The plugin requests 0.998 to select the upscaling code path, then restores a full viewport in `SSAAImpl.ApplySwitch` before the next frame. The readout checks the camera and both textures passed to `TryRenderDLSS`. Switching off recomputes the normal Quality ratio. The game's saved mode and preset stay intact.
- [Capture.cs](Client/Capture.cs) uses pass zero of `SSAAPropagator.CopyDLSSResources` to collect motion and reversed depth. A compatible replacement camera reuses the session and refreshes its copy pass and jitter scales. The shader writes three targets. The plugin discards the first, then captures display color and optional pre-HUD color separately. It supplies unjittered GPU projection and view matrices to the NVIDIA and Intel backends. [FrameFeedback.cs](Client/FrameFeedback.cs) records submissions for the Graphics tooltip.
- [Bridge.cpp](Native/Bridge.cpp) transfers D3D11 textures through GPU-shared resources to the D3D12 device on the same adapter. AMD and NVIDIA use DirectComposition. Camera cuts, input gaps, scope transitions and resume reset history. The bridge retains the game's original swap chain. Ending a capture releases textures, swap chains, frame history and the current interpolation feature. The next capture can reuse the graphics queue and NGX initialization on the same device. Turning off both frame generation and Frame Warp, a capture failure or plugin shutdown releases the cached resources.
- [Intel.h](Native/Intel.h) connects XeLL to the Intel proxy swap chain on a non-interactive child window. XeSS-FG handles interpolation and pacing. Debug counts come from the SDK's last present status. They count queued frames and cannot confirm physical display. The Intel tests cover DLAA, pacing, both HUD paths, child visibility, history resets and teardown. The Intel proxy owns its output images, so these tests check submission counts without pixel readback.
- [Nvidia.h](Native/Nvidia.h) uses the direct NGX D3D12 API. It updates the previous camera once per consumed input, converts UV motion into signed render-pixel units, and evaluates each intermediate with a one-based index. The experimental normalized-scale implementation missed target positions. Both fractional and integral position tests passed after conversion to pixels.
- [Dynamic.h](Native/Dynamic.h) uses Unity’s unscaled frame interval, carries fractional counts across consecutive pairs and bounds each count by the GPU limit. At fractional rates between 1x and 2x, the bridge keeps NGX history current even on pairs that submit only the original. It skips evaluations during sustained bypass and resets history on re-entry. Tests cover changing multipliers, DLAA with Dynamic and frame pacing.
- [Presenter.cpp](Tests/Presenter.cpp) tests the bound back buffer and explicit copy paths, blank inputs, resets, pause, stale callbacks, resume and teardown. A separate test build with [PixelCheck.h](Tests/PixelCheck.h) reads a scanline of each generated image. It checks a 129-pixel target within 1.5 pixels of its expected center and 6 pixels of its width. The D3D11 compatibility test checks that the back buffer matches the shared image, then exercises concurrent presentation from the host and worker. These readbacks are excluded from the packaged bridge.
- [Dlaa.h](Tests/Dlaa.h) hosts the installed `DLSSImporter.dll` on the test D3D11 device and feeds its native-resolution output into the same pixel checks. This exercises the native graphics path. The in-game menu, camera transitions and visual quality still need a live raid check.

To check memory across capture restarts, run `./Presenter.exe --restart --nvidia` from `artifacts` after a test build. This logs process private memory, local GPU usage and handle count after 12 DLSS 2x sessions in one process and again after a full stop. Use `--restart` alone for FSR or `--restart --dynamic --nvidia` for Dynamic.

The XeSS suite also runs DLSS Balanced preset K with a 1114 × 626 input and 1920 × 1080 output. For a separate visible RTSS test, copy the optional profile to RTSS's Profiles directory as `Presenter.exe.cfg` and enable the FPS display. From `artifacts`, run `./Presenter.exe --balanced "<absolute path to EscapeFromTarkov_Data\Plugins\x86_64>" --rtss --intel`. The test warms up the D3D11 host, checks that RTSS is attached, then presents both swap chains concurrently. Check for `d3d11on12.dll absent` and a final PASS. Remove the temporary test profile afterwards.

The build saves pacing logs under `artifacts/` and pixel checks under `artifacts/pixels/`. NVIDIA tests skip on unsupported systems.

For optional compatibility testing, use a separate copy of the built presenter and its runtimes in a test folder with ReShade configured for the presenter. Run `Presenter.exe --concurrent`, `Presenter.exe --concurrent --dynamic --nvidia` and `Presenter.exe --concurrent --intel`. Each run presents the hidden D3D11 host and D3D12 output concurrently. Inspect the ReShade log after each run for a second runtime or device reference warnings. This test does not load Tarkov or verify a player's preset.

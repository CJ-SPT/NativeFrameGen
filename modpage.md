## Native Frame Generation {.tabset}

### About

**Version 1.2.2** · SPT 5.0.x and 4.1.x · Windows x64 · Client only · Experimental

> **Check compatibility before installing the mod.**
>
> [Download the Windows Compatibility Checker](https://github.com/CJ-SPT/NativeFrameGen/releases/download/V1.2.2/NativeFrameGen-Checker-1.2.2.zip), extract the entire ZIP into its own folder and run `NativeFrameGen-Checker.exe`. Select the GPU Tarkov uses to see which features and multipliers your system supports. You can run the checker without SPT or the mod installed.

Native Frame Generation adds **AMD FSR**, **NVIDIA DLSS** and **Intel XeSS** frame generation to **Settings → Graphics**. You can keep your preferred upscaler, use **NVIDIA DLAA** at native resolution or try **NVIDIA Reflex 2 (Frame Warp)** on a compatible RTX setup.

#### Which file do I need?

| Your SPT install | Download | Target build |
| --- | --- | --- |
| **5.0.x** | [NativeFrameGen-1.2.2.zip](https://github.com/CJ-SPT/NativeFrameGen/releases/download/V1.2.2/NativeFrameGen-1.2.2.zip) | SPT 5.0.0 · EFT 48982 |
| **4.1.x** | [NativeFrameGen-1.2.2-SPT-4.1.x.zip](https://github.com/CJ-SPT/NativeFrameGen/releases/download/V1.2.2/NativeFrameGen-1.2.2-SPT-4.1.x.zip) | SPT 4.1.7 · EFT 40743 |

Install **one mod ZIP**. The two clients use different versions of Unity and BepInEx. Both builds include the required frame generation libraries and NVIDIA’s Frame Warp runtime. Keep the checker outside your SPT plugins folder.

#### What changed in 1.2.2?

- **Frame Warp** is back in the SPT 5.0.x ZIP. Both release packages now require the verified NVIDIA runtime.
- **DirectX 12 error `0x887E0003`** on SPT 5.0.x triggers a retry with the Windows runtime for DLSS frame generation, XeSS and Frame Warp. To use FSR frame generation, [repair the game runtime](https://github.com/CJ-SPT/NativeFrameGen/blob/V1.2.2/README.md#checker-passes-but-the-game-reports-0x887e0003).
- **RTSS compatibility** on SPT 5.0.x now matches 4.1.x. Start RTSS before Tarkov to use Direct3D 11 for the final display step with Frame Warp, DLSS or FSR.

[Full 1.2.2 patch notes](https://github.com/CJ-SPT/NativeFrameGen/releases/tag/V1.2.2)

#### Which mode should I use?

Start at **2x** with a base frame rate that already feels comfortable. Extra frames can make a slow pan look smoother. They also use GPU time and can increase input delay.

| Mode | When to use it |
| --- | --- |
| **AMD FSR (2x)** | Generate one extra frame between rendered frames. Works with FSR 3, DLSS or DLAA. |
| **NVIDIA DLSS (2x)** | Generate one extra frame on a supported GeForce RTX 40 or 50 series card. |
| **NVIDIA DLSS (3x–6x)** | Use Multi Frame Generation when your monitor can display more frames. The menu lists the multipliers available on your GPU and driver. |
| **NVIDIA DLSS (Dynamic)** | Adjust the multiplier as your base FPS changes. Requires support for 3x or higher. |
| **Intel XeSS (2x–4x)** | Use 2x on compatible Intel, NVIDIA and AMD GPUs. Higher modes require supported Intel hardware. Turn NVIDIA Reflex off so Intel Xe Low Latency can run. |

Frame generation runs in local raids, including magnified scopes, inventory, looting and menus. If you Alt+Tab or the raid camera stops rendering, the mod keeps the session ready to resume. Frame generation stays off in the hideout and main menu.

### Installation

#### Check compatibility first

1. [Download the Windows Compatibility Checker](https://github.com/CJ-SPT/NativeFrameGen/releases/download/V1.2.2/NativeFrameGen-Checker-1.2.2.zip) and extract it outside your SPT folder. Keep the `runtimes` folder next to the EXE.
2. Run `NativeFrameGen-Checker.exe`. If you have multiple graphics cards, select the one Tarkov uses.
3. Look for **Available** next to the feature you want to use. **Unavailable** means a requirement is missing. **Check in game** means Tarkov must confirm support. If you see **Unverified**, check that you extracted the entire ZIP and that your graphics driver is up to date.

Use **Copy report** to share your results when asking for help.

#### Install or update

1. Close the game. Extract the **mod ZIP for your SPT version** into the folder containing `EscapeFromTarkov.exe`.
2. Check that `BepInEx/plugins/NativeFrameGen/` contains `NativeFrameGen.dll` and the `FrameWarp` subfolder. Keep all ten files in their original locations. Leave Tarkov on DirectX 11. The mod uses DirectX 12 internally and requires a GPU with feature level 12_0.
3. Open **Settings → Graphics**. Choose **Borderless** or **Windowed**, use **SDR** and enable **AMD FSR 3.0** or **NVIDIA DLSS** upscaling.
4. Find **Frame Generation** below **AMD FSR 3.0**. Select a mode and click **Save**. For **Intel XeSS**, set **NVIDIA Reflex** to **Off** if available.
5. Enter a raid and pan slowly past a fence or building. For a comparison with the original game output, turn both **Frame Generation** and **Frame Warp** off and save.

#### Set a Dynamic FPS target

Select **NVIDIA DLSS (Dynamic)**. At 180 Hz, the mod aims for 3x at 60 base FPS and 2x at 90 base FPS. Between those rates it can mix multipliers. At or above the target it passes through original frames.

For a custom target, set **Native Frame Generation → Graphics → DynamicTargetFPS** in BepInEx Configuration Manager. Set it to **0** to follow your monitor’s refresh rate. The mod leaves your NVIDIA app settings and game FPS cap alone.

#### Enable NVIDIA DLAA

Set **NVIDIA DLSS** to **Quality**. Enable **NVIDIA DLAA** below **Frame Generation** and click **Save**. SPT 5.0.x uses a checkbox and 4.1.x uses an On/Off dropdown. The DLSS dropdown still says **Quality**.

DLAA renders at your selected resolution. It can reduce shimmering on fences and foliage at the cost of some base FPS. Disable DLAA and save to return to DLSS Quality. Other DLSS modes and FSR retain their normal behavior.

#### Try NVIDIA Reflex 2 (Frame Warp)

This experimental RTX feature updates the displayed view using newer camera rotation. Tarkov still controls aiming and shots. Frame Warp is **off by default**.

1. The ZIP includes NVIDIA’s `nvngx_latewarp.dll` **310.7.0** in `BepInEx/plugins/NativeFrameGen/FrameWarp/`. Keep Tarkov’s existing Reflex and DLSS files in place.
2. Keep **Advanced → SeparateHUD** enabled and set Tarkov’s **NVIDIA Reflex Low Latency** to **On** or **On + Boost**. Keep the same display and upscaler settings as above.
3. Start with **Frame Generation → Off**. Under DLAA, check **NVIDIA Reflex 2 (Frame Warp)** on 5.0.x or select **On** on 4.1.x. Save, turn in a raid, then hover over the setting to see the warp count or what’s missing.
4. You can also try Frame Warp with fixed or Dynamic **DLSS frame generation**. This combination is unofficial. FSR and XeSS frame generation suspend Frame Warp.

Frame Warp pauses in menus, magnified scopes and HollywoodCam third person. During slow turns, standalone Frame Warp can spread a small rotation across two outputs when no newer view is available. This can add up to half a base frame of visual delay, about 5 ms at 100 base FPS.

If you see doubled weapon edges or HUD distortion, disable Frame Warp first. You can keep your frame generation mode. See the setup guides for [SPT 5.0.x](https://github.com/CJ-SPT/NativeFrameGen/tree/master#nvidia-reflex-2-frame-warp) and [SPT 4.1.x](https://github.com/CJ-SPT/NativeFrameGen/tree/spt-4.1.x#nvidia-reflex-2-frame-warp).

#### Uninstall

Close the game and delete `BepInEx/plugins/NativeFrameGen/`. To remove saved preferences too, delete `BepInEx/config/com.cj.nativeframegen.cfg`.

### FAQ

#### How do I read the FPS counter?

With DLSS, FSR or standalone Frame Warp active, open Tarkov’s console and enter `fps 1`. A typical reading looks like this.

`180 FPS (66 base) | 6.2ms p95 | 45ms input`

- **180 FPS (66 base)** means the mod submitted 66 original frames and 114 generated frames per second over the same interval. Dropped originals can lower the base count. Windows may display fewer frames than the mod submits.
- **6.2ms p95** means 95% of the gaps between submissions were 6.2 ms or shorter. The panel hides this field when space is tight.
- **45ms input** is the average time from Tarkov’s input update to submission of the corresponding original frame, including queue time. It excludes mouse hardware and monitor delay. A newer camera rotation can appear sooner with Frame Warp. Missing samples show `--`.

External overlays can miss generated frames or report erratic values. For **Intel XeSS** or a breakdown of original, generated and dropped frames, hover over **Frame Generation** in Graphics. **XeSS queued** counts frames Intel queued for presentation.

#### Where can I see more detail?

Enable **Native Frame Generation → Advanced → DebugLogging** in BepInEx Configuration Manager. Move around in a raid for a few seconds, then search `BepInEx/LogOutput.log` for `Native Frame Generation`. Turn logging off when you’re done.

- `game frames/s` measures the rate at which the mod captures game frames. `submitted/s` includes originals and generated frames sent for presentation.
- `Dynamic target` shows the target FPS and the latest multiplier. The multiplier can change several times during a sample.
- `DXGI sampled` shows the frames Windows reported. Samples can be incomplete, especially with multiple monitors.
- The input breakdown separates game time, the render callback, queue time and presentation work.

#### Why is the dropdown greyed out?

Hover over the setting to check what’s missing. Use **Borderless** or **Windowed**, **SDR** and **FSR 3.0** or **DLSS** upscaling. Exclusive fullscreen and HDR are unsupported.

#### How do I know DLAA is running?

Play for a few seconds, then reopen **Settings → Graphics** and hover over **NVIDIA DLAA**. At 1440p, **NVIDIA DLAA (2560×1440)** means the resolutions match. **DLSS 1707×960** means the camera is still upscaling. **Waiting** means the mod has yet to confirm the camera’s render size. You can also check the debug log for `NVIDIA DLAA active`.

#### Why is Intel XeSS missing or inactive?

The mod checks [XeSS Frame Generation support](https://github.com/intel/xess/blob/v3.0.2/doc/xess_fg_developer_guide_english.md) at startup. Check your driver and make sure `libxess_fg.dll` and `libxell.dll` are in the plugin folder. On NVIDIA cards, turn off **NVIDIA Reflex** for XeSS. On Radeon, try **AMD FSR 3.0** upscaling with **Intel XeSS (2x)**. Turn off other frame generation software.

#### Why is NVIDIA DLSS Frame Generation missing?

DLSS upscaling can work on cards without DLSS Frame Generation support. Check your driver and Windows hardware-accelerated GPU scheduling, then restart the game. Search the log for `Native Frame Generation` to see what the plugin detected.

#### Why do I see ghosting around my scope or HUD?

Magnified optics share motion and depth data with the main camera. You may see artifacts around the lens or reticle. If disabling Frame Warp doesn’t resolve HUD distortion, try disabling **Advanced → SeparateHUD** in BepInEx Configuration Manager. Frame Warp requires SeparateHUD, so re-enable it before trying Frame Warp again.

#### What if I crash during a raid with RTSS or MSI Afterburner?

Frame Warp can run by itself. To test with the presenter fully disabled, turn off both **Frame Generation** and **Frame Warp**, then save. DLAA can stay on.

Start RTSS before Tarkov. Both **SPT 5.0.x** and **SPT 4.1.x** use Direct3D 11 for the final display step when the mod detects RTSS at capture startup. This covers standalone Frame Warp, DLSS and FSR. XeSS still uses Intel's Direct3D 12 proxy. On SPT 5.0.x, look for `RTSS detected. Using Direct3D 11 for final presentation.` in `BepInEx/LogOutput.log`.

For XeSS or earlier SPT 5 releases, try the native Direct3D 12 overlay renderer in **RivaTuner Statistics Server (RTSS)**. Close Tarkov and exit RTSS. In the RTSS folder, back up `Profiles\EscapeFromTarkov.exe.cfg` if it exists. Create it if needed. Set this option in the existing section or add both lines if the section is missing.

```ini
[RendererDirect3D12]
D3D11on12=0
```

Restart RTSS and SPT. If crashes persist, set **Application detection level** to **None** for `EscapeFromTarkov.exe` in RTSS and restart Tarkov. This also disables RTSS frame limiting for that game.

#### Can I use ReShade?

You can use ReShade with frame generation. Effects applied after the game frame is captured may be missing from generated frames. Compatibility varies by preset and add-on.

If the game crashes on raid load, save `BepInEx/LogOutput.log`, `ReShade.log` and any Unity crash report before restarting. Try the same raid once with ReShade fully unloaded and include the result, ReShade version and preset in your report.

#### What if frame generation stops working?

If the checker passes but SPT 5 reports `0x887E0003`, close the game and check `D3D12\D3D12Core.dll` in the folder containing `EscapeFromTarkov.exe`. Restore it from the same game build if missing or mismatched, then restart. See the [DirectX 12 repair steps](https://github.com/CJ-SPT/NativeFrameGen/tree/master#checker-passes-but-the-game-reports-0x887e0003).

If your older SPT 5 archive has nine files, close the game and extract the full 1.2.2 mod ZIP. That restores `BepInEx\plugins\NativeFrameGen\FrameWarp\nvngx_latewarp.dll`. The DirectX error has a separate cause.

If the log says `Frame generation suspended`, switch the setting off, save, then switch it back on and save again.

Please include your SPT version, GPU, driver, resolution, refresh rate, display mode, upscaler, frame generation mode, Frame Warp setting and relevant log lines in bug reports. For camera issues, mention the optic and magnification or HollywoodCam perspective you used.

{.endtabset}

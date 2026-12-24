## Native Frame Generation {.tabset}

### About

**Version 1.1.1** · SPT 4.1.x · Client only · Experimental

This experimental port targets SPT 4.1.7 on EFT build 40743. Use the 4.1.x ZIP for this version. The in-game controls and raid rendering still need live testing.

**Native Frame Generation** adds a **Frame Generation** dropdown to Tarkov’s **Settings → Graphics** menu. Choose **AMD FSR**, **NVIDIA DLSS** or **Intel XeSS** for smoother motion while you scan a treeline, track a target or swing around a corner.

> **Tarkov’s in-game FPS counter doesn’t count generated frames.** With 2x enabled, the counter can still read 70 FPS while your monitor displays up to 140 frames per second.

Already using DLSS upscaling? You can keep it, even with Intel XeSS Frame Generation. You can also use **NVIDIA DLAA** for anti-aliasing at your native resolution with frame generation off or with any supported mode.

#### Which mode should I use?

- **AMD FSR (2x)** generates one extra frame between each pair of rendered frames.
- **NVIDIA DLSS (2x)** does the same using NVIDIA’s DLSS Frame Generation model on supported GeForce RTX 40 and 50 series cards.
- **NVIDIA DLSS (3x–6x)** uses Multi Frame Generation. The dropdown only lists the multipliers your GPU and driver report as available.
- **NVIDIA DLSS (Dynamic)** lets the mod adjust the multiplier as your base FPS changes. It appears when your GPU and driver support NVIDIA Multi Frame Generation at 3x or higher.
- **Intel XeSS (2x)** generates one extra frame on compatible Intel, NVIDIA and AMD GPUs. **3x and 4x** appear on supported Intel hardware. Turn **NVIDIA Reflex** off for XeSS so Intel Xe Low Latency can run.

Start with **2x**. Higher multipliers are most useful when your monitor has enough refresh rate to display the extra frames.

**The extra frames smooth out motion, but they don’t make aiming more responsive.** Frame generation adds GPU load and can increase input delay, so start with a frame rate that already feels comfortable.

#### When does it run?

Frame generation stays active **in first person during raids**, including through magnified scopes, inventory, looting and in-raid menus. You can leave a menu open for as long as you like. If you Alt+Tab or the raid camera temporarily stops rendering, the mod keeps the session ready to resume. Frame generation stays off in the hideout and main menu.

### Installation

#### Before you start

You’ll need **SPT 4.1.x** on 64-bit Windows and a GPU that supports **DirectX 12 feature level 12_0**. Leave Tarkov on DirectX 11. The plugin uses DirectX 12 internally, and the ZIP includes all required frame generation runtimes.

#### Install and enable

1. Close the game and extract the ZIP into your SPT folder, alongside `EscapeFromTarkov.exe`.
2. Check that you have `BepInEx/plugins/NativeFrameGen/NativeFrameGen.dll`. Keep the other files from the ZIP in that same folder.
3. Launch SPT and open **Settings → Graphics**.
4. Choose **Borderless** or **Windowed** mode with **SDR** output. Enable **AMD FSR 3.0** or **NVIDIA DLSS** upscaling.
5. Find **Frame Generation** below **AMD FSR 3.0**, pick a mode and click **Save**. If you choose **Intel XeSS**, set **NVIDIA Reflex** to **Off** if available.

Frame generation is **off by default**. To compare it in a raid, pan slowly past a fence, then select **Off**, save and repeat the same movement.

#### Set a Dynamic FPS target

Select **NVIDIA DLSS (Dynamic)** and click **Save**. By default the mod targets your monitor’s refresh rate. On a 180 Hz display, it aims for 3x at 60 base FPS and 2x at 90 FPS. It can mix multipliers between those rates and stops adding frames when the game reaches the target on its own.

To choose a specific target, open **Native Frame Generation → Graphics → DynamicTargetFPS** in BepInEx Configuration Manager and enter an FPS value. Set it back to **0** to follow the monitor. The mod handles the adjustment using NVIDIA DLSS Frame Generation. It leaves your NVIDIA app settings and game FPS cap alone.

#### Enable NVIDIA DLAA

If Tarkov supports DLSS on your NVIDIA GPU, open **Settings → Graphics**, set **NVIDIA DLSS** to **Quality**, select **On** under **NVIDIA DLAA** below **Frame Generation**, then click **Save**. DLAA is off by default.

DLAA renders the full image at your selected resolution. It can help with shimmering on fences and foliage, but the extra GPU work can lower your base FPS. The DLSS dropdown will still say **Quality**. Set **NVIDIA DLAA** to **Off** and save to return to regular DLSS Quality. Other DLSS modes and FSR keep their normal behavior.

#### Uninstall

Close the game and delete the `BepInEx/plugins/NativeFrameGen` folder. To remove your saved preferences too, delete `BepInEx/config/com.cj.nativeframegen.cfg`.

### FAQ

#### Why hasn’t my FPS counter changed?

Tarkov’s FPS counter shows only the frames the game renders. An overlay can also miss generated frames if it monitors only Tarkov’s original swap chain. Move around in a raid for a few seconds, open **Settings → Graphics** and hover over **Frame Generation**. The tooltip shows the last sample of original, generated and dropped frames, or what’s preventing capture.

If the tooltip is missing or you need more detail, enable **Native Frame Generation → Advanced → DebugLogging** in BepInEx Configuration Manager. Move around in a raid for a few seconds, then search `BepInEx/LogOutput.log` for `Native Frame Generation`. Turn **DebugLogging** back off when you’re done.

- `game frames/s` is your base frame rate.
- `submitted/s` includes both original and generated frames sent to Windows.
- In Dynamic mode, `Dynamic target` shows the requested FPS and the latest multiplier. The multiplier can change several times during one sample.
- For AMD and NVIDIA, `DXGI sampled` shows how many generated frames Windows reported in its sample. Samples can be incomplete or unavailable, especially with multiple monitors.
- For Intel XeSS, the mod reports how many frames Intel queued for presentation. Your monitor may display fewer.

Your monitor’s refresh rate limits how many frames you can see. The mod leaves your FPS cap and refresh rate alone.

#### Why is the dropdown greyed out?

Hover over the setting to see what’s missing. Check that you’re using **Borderless** or **Windowed**, **SDR**, and either **FSR 3.0** or **DLSS** upscaling. Exclusive fullscreen and HDR are unsupported.

#### How do I know DLAA is running?

After saving, return to first person in a raid for a few seconds. Reopen **Settings → Graphics** and hover over **NVIDIA DLAA**. At 1440p, **NVIDIA DLAA (2560×1440)** means the input and output resolutions match. **DLSS 1707×960** means you’re still upscaling. **Waiting** means the mod hasn’t confirmed the first-person render size yet.

You can also enable **Advanced → DebugLogging** in the mod’s BepInEx settings and look for `NVIDIA DLAA active` in `BepInEx/LogOutput.log`. If DLAA is unavailable, check that you're using DirectX 11 and that Tarkov lets you select **NVIDIA DLSS → Quality**.

#### Why is Intel XeSS missing or inactive?

On Radeon, enable **AMD FSR 3.0** upscaling, select **Intel XeSS (2x)** and save. Turn off other frame generation software. After a few seconds of gameplay, hover over **Frame Generation** in Graphics. Look for **XeSS queued** and a nonzero generated count. That confirms Intel queued extra frames. Your monitor may display fewer.

The mod checks [XeSS Frame Generation support](https://github.com/intel/xess/blob/v3.0.2/doc/xess_fg_developer_guide_english.md) at startup. Check your driver and make sure `libxess_fg.dll` and `libxell.dll` are in the plugin folder. On NVIDIA cards, XeSS pauses while **NVIDIA Reflex** is enabled. The mod leaves your Reflex setting alone.

#### Why is NVIDIA DLSS Frame Generation missing?

DLSS upscaling can work on cards that don’t support DLSS Frame Generation. Check your driver and Windows hardware-accelerated GPU scheduling, then restart the game. Search `BepInEx/LogOutput.log` for `Native Frame Generation` to see what the plugin detected. The mod leaves Tarkov’s own DLSS and Reflex files untouched.

#### Why do I see ghosting around my scope or HUD?

Magnified optics share motion and depth data with the main camera. You may see artifacts around the lens or reticle. If the **HUD** looks distorted, try turning off **Native Frame Generation → Advanced → SeparateHUD** in BepInEx Configuration Manager.

#### What if I crash on spawn with RTSS or MSI Afterburner?

Version 1.1.1 automatically uses Direct3D 11 for the final display step in FSR and DLSS when it detects RTSS at capture startup. This leaves your RTSS profile alone. XeSS still presents through its own Direct3D 12 proxy.

If crashes continue, try the native Direct3D 12 overlay renderer in **RivaTuner Statistics Server (RTSS)**. Close Tarkov and exit RTSS. In the RTSS installation folder, back up `Profiles\EscapeFromTarkov.exe.cfg` if it exists. Create it if needed. Set the following option in the existing section, or add both lines if the section is missing.

```ini
[RendererDirect3D12]
D3D11on12=0
```

Restart RTSS and SPT. This lets you keep MSI Afterburner and RTSS running. It passed standalone tests with XeSS 2x and RTSS 7.3.5. If it still crashes, set **Application detection level** to **None** for `EscapeFromTarkov.exe` in RTSS and restart Tarkov. This also disables RTSS frame limiting for that game.

#### Can I use ReShade?

Version 1.1.0 changes how the mod presents frames to avoid starting a second ReShade runtime when a raid begins. ReShade 6.8.0 and 6.9.1 passed standalone tests with FSR, DLSS and XeSS. Effects applied after the game frame is captured may be missing while frame generation is active. In-raid compatibility with individual presets and add-ons still needs testing.

If the game crashes when loading a raid, save `BepInEx/LogOutput.log`, `ReShade.log` and any Unity crash report before restarting. Try the same raid once with ReShade fully unloaded. Please include that result, your GPU, driver, ReShade version, frame generation mode, upscaler and DLAA setting in your report.

#### What if frame generation stops working?

If the log says `Frame generation suspended`, switch the setting off, save, then switch it back on and save again.

When reporting a problem, please include your GPU, resolution, refresh rate, display mode, upscaler, frame generation mode and the relevant `Native Frame Generation` log lines. For scope issues, include the optic and magnification you used.

{.endtabset}

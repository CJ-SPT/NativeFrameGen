## Native Frame Generation {.tabset}

### About

**Version 1.0.0** · SPT 5.0.0 · Client only · Experimental

**Native Frame Generation** adds a **Frame Generation** dropdown to Tarkov’s **Settings → Graphics** menu. Choose **AMD FSR** or **NVIDIA DLSS** for smoother motion while you scan a treeline, track a target or swing around a corner.

> **Tarkov’s in-game FPS counter doesn’t count generated frames.** With 2x enabled, the counter can still read 70 FPS while your monitor displays up to 140 frames per second.

Already using DLSS upscaling? You can keep it. You can also use **NVIDIA DLAA** for anti-aliasing at your native resolution, with frame generation off or with either frame generation option.

#### Which mode should I use?

- **AMD FSR (2x)** generates one extra frame between each pair of rendered frames.
- **NVIDIA DLSS (2x)** does the same using NVIDIA’s DLSS Frame Generation model on supported GeForce RTX 40 and 50 series cards.
- **NVIDIA DLSS (3x–6x)** uses Multi Frame Generation. The dropdown only lists the multipliers your GPU and driver report as available.

Start with **2x**. Higher multipliers are most useful when your monitor has enough refresh rate to display the extra frames.

**The extra frames smooth out motion, but they don’t make aiming more responsive.** Frame generation adds GPU load and can increase input delay, so start with a frame rate that already feels comfortable.

#### When does it run?

Frame generation runs **in first person during raids**, including through magnified scopes. It pauses when you open your inventory, enter a menu or Alt+Tab. It stays off in the hideout.

### Installation

#### Before you start

You’ll need **SPT 5.0.0** on 64-bit Windows and a GPU that supports **DirectX 12 feature level 12_0**. Leave Tarkov on DirectX 11. The plugin uses DirectX 12 internally, and the ZIP includes both runtimes.

#### Install and enable

1. Close the game and extract the ZIP into your SPT folder, alongside `EscapeFromTarkov.exe`.
2. Check that you have `BepInEx/plugins/NativeFrameGen/NativeFrameGen.dll`. Keep the other files from the ZIP in that same folder.
3. Launch SPT and open **Settings → Graphics**.
4. Choose **Borderless** or **Windowed** mode with **SDR** output. Enable **AMD FSR 3.0** or **NVIDIA DLSS** upscaling.
5. Find **Frame Generation** below **AMD FSR 3.0**, pick a mode and click **Save**.

Frame generation is **off by default**. To compare it in a raid, pan slowly past a fence, then select **Off**, save and repeat the same movement.

#### Enable NVIDIA DLAA

If Tarkov supports DLSS on your NVIDIA GPU, open **Settings → Graphics**, set **NVIDIA DLSS** to **Quality**, check **NVIDIA DLAA** below **Frame Generation**, then click **Save**. DLAA is off by default.

DLAA renders the full image at your selected resolution. It can help with shimmering on fences and foliage, but the extra GPU work can lower your base FPS. The DLSS dropdown will still say **Quality**. Uncheck **NVIDIA DLAA** and save to return to regular DLSS Quality. Other DLSS modes and FSR keep their normal behavior.

#### Uninstall

Close the game and delete the `BepInEx/plugins/NativeFrameGen` folder. To remove your saved preferences too, delete `BepInEx/config/com.cj.nativeframegen.cfg`.

### FAQ

#### Why hasn’t my FPS counter changed?

Tarkov’s FPS counter shows only the frames the game renders. To check for generated frames, enable **Native Frame Generation → Advanced → DebugLogging** in BepInEx Configuration Manager. Move around in a raid for a few seconds, then search `BepInEx/LogOutput.log` for `Native Frame Generation`. Turn **DebugLogging** back off when you’re done.

- `game frames/s` is your base frame rate.
- `submitted/s` includes both original and generated frames sent to Windows.
- `DXGI sampled` shows how many generated frames Windows reported in its sample. Samples can be incomplete or unavailable, especially with multiple monitors.

Your monitor’s refresh rate limits how many frames you can see. The mod leaves your FPS cap and refresh rate alone.

#### Why is the dropdown greyed out?

Hover over the setting to see what’s missing. Check that you’re using **Borderless** or **Windowed**, **SDR**, and either **FSR 3.0** or **DLSS** upscaling. Exclusive fullscreen and HDR are unsupported.

#### How do I know DLAA is running?

After saving, return to first person in a raid for a few seconds. Reopen **Settings → Graphics** and hover over **NVIDIA DLAA**. At 1440p, **NVIDIA DLAA (2560×1440)** means the input and output resolutions match. **DLSS 1707×960** means you’re still upscaling. **Waiting** means the mod hasn’t confirmed the first-person render size yet.

You can also enable **Advanced → DebugLogging** in the mod’s BepInEx settings and look for `NVIDIA DLAA active` in `BepInEx/LogOutput.log`. If DLAA is unavailable, check that you're using DirectX 11 and that Tarkov lets you select **NVIDIA DLSS → Quality**.

#### Why do I only see Off and AMD FSR?

DLSS upscaling can work on cards that don’t support DLSS Frame Generation. Check your driver and Windows hardware-accelerated GPU scheduling, then restart the game. Search `BepInEx/LogOutput.log` for `Native Frame Generation` to see what the plugin detected. The mod leaves Tarkov’s own DLSS and Reflex files untouched.

#### Why do I see ghosting around my scope or HUD?

Magnified optics share motion and depth data with the main camera. You may see artifacts around the lens or reticle. If the **HUD** looks distorted, try turning off **Native Frame Generation → Advanced → SeparateHUD** in BepInEx Configuration Manager.

#### What if frame generation stops working?

If the log says `Frame generation suspended`, switch the setting off, save, then switch it back on and save again.

When reporting a problem, please include your GPU, resolution, refresh rate, display mode, upscaler, frame generation mode and the relevant `Native Frame Generation` log lines. For scope issues, include the optic and magnification you used.

{.endtabset}

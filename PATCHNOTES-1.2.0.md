## Native Frame Generation 1.2.0

**Version 1.2.0 introduces NVIDIA Reflex 2 (Frame Warp).** Both mod builds include the required NVIDIA runtime. This release also adds input delay to `fps 1`, adjusts DLSS Dynamic frame pacing and brings HollywoodCam support to SPT 4.1.x.

### Download

**Check your GPU first** with the [optional Windows compatibility checker](https://github.com/CJ-SPT/NativeFrameGen/releases/download/V1.2.0/NativeFrameGen-Checker-1.2.0.zip). Extract the entire checker ZIP into its own folder and run `NativeFrameGen-Checker.exe`. It works without SPT installed. Select the GPU Tarkov uses to see which features and multipliers are available. Use **Copy report** to share the results.

| SPT version | Download |
| --- | --- |
| **5.0.x** | [NativeFrameGen-1.2.0.zip](https://github.com/CJ-SPT/NativeFrameGen/releases/download/V1.2.0/NativeFrameGen-1.2.0.zip) |
| **4.1.x** | [NativeFrameGen-1.2.0-SPT-4.1.x.zip](https://github.com/CJ-SPT/NativeFrameGen/releases/download/V1.2.0/NativeFrameGen-1.2.0-SPT-4.1.x.zip) |

Close the game and extract the **mod ZIP for your SPT version** into the folder containing `EscapeFromTarkov.exe`. Open **Settings → Graphics** to choose a frame generation mode.

### NVIDIA Reflex 2 (Frame Warp)

When you turn, Frame Warp uses the latest available camera rotation to adjust the scene just before presentation. It uses depth and motion data to distinguish nearby scenery from your weapon and keeps the HUD separate. You can use it with frame generation turned off.

1. On a supported RTX GPU, set **NVIDIA Reflex Low Latency** to **On** or **On + Boost**. Leave **SeparateHUD** enabled.
2. In **Settings → Graphics**, enable **NVIDIA Reflex 2 (Frame Warp)** below **NVIDIA DLAA** and click **Save**.
3. Turn the camera in a raid, then hover over the setting to see how many frames were warped.

Frame Warp is experimental and off by default. You can pair it with fixed or Dynamic **DLSS Frame Generation** through the mod’s unofficial integration. FSR and XeSS frame generation suspend Frame Warp. Corrections pause in menus and magnified scopes.

### DLSS Dynamic frame pacing

DLSS Dynamic now spaces frames more evenly when switching between multipliers, such as 2x and 3x. Frame pacing also settles sooner after a stutter.

### FPS and input delay in one place

Enter `fps 1` in the console during a raid with DLSS, FSR or standalone Frame Warp. The readout fits Tarkov’s existing FPS panel. Use `fps 0` to hide it.

`180 FPS (66 base) | 6.2ms p95 | 45ms input`

- **180 FPS (66 base)** means 66 original frames and 114 generated frames were submitted per second. Both rates use the same time window.
- **6.2ms p95** means 95% of the gaps between submissions were 6.2 ms or shorter.
- **45ms input** measures the average time from Tarkov’s input update to submission of the matching original frame. It includes queue time and excludes mouse and monitor latency.

For XeSS, hover over **Frame Generation** in Graphics to see Intel’s queue counts.

### HollywoodCam · SPT 4.1.x only

Frame generation now stays active in [HollywoodCam](https://sp-mod.com/mod/2201/hollywoodcam) during third-person movement, shoulder aiming and freelook. Switching perspectives resets frame history so the last third-person frame won’t blend into your sights. Frame Warp pauses in third person and resumes automatically in ordinary first person.

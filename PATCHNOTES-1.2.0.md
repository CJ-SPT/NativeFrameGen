## Native Frame Generation 1.2.0

**NVIDIA Reflex 2 Frame Warp is here.** Both downloads include the required NVIDIA runtime. Version 1.2.0 also improves slow camera pans and DLSS Dynamic frame pacing, adds input delay to `fps 1`, and brings HollywoodCam support to SPT 4.1.x.

### Download

| SPT version | Download |
| --- | --- |
| **5.0.x** | [NativeFrameGen-1.2.0.zip](https://github.com/CJ-SPT/NativeFrameGen/releases/download/V1.2.0/NativeFrameGen-1.2.0.zip) |
| **4.1.x** | [NativeFrameGen-1.2.0-SPT-4.1.x.zip](https://github.com/CJ-SPT/NativeFrameGen/releases/download/V1.2.0/NativeFrameGen-1.2.0-SPT-4.1.x.zip) |

Close the game and extract **one ZIP** into the SPT folder containing `EscapeFromTarkov.exe`. Open **Settings → Graphics** to choose a frame generation mode.

### NVIDIA Reflex 2 (Frame Warp)

Frame Warp uses a more recent camera rotation to update the view just before it reaches your screen. It works on its own, so you can use it even with frame generation turned off.

1. On a supported RTX GPU, set **NVIDIA Reflex Low Latency** to **On** or **On + Boost**. Leave **SeparateHUD** enabled.
2. In **Settings → Graphics**, enable **NVIDIA Reflex 2 (Frame Warp)** below **NVIDIA DLAA** and click **Save**.
3. Turn the camera in a raid, then hover over the setting to see how many frames were warped.

Frame Warp is experimental and off by default. You can pair it with fixed or Dynamic **DLSS Frame Generation** through the mod’s unofficial integration. FSR and XeSS frame generation suspend Frame Warp. Corrections pause in menus and magnified scopes.

### Smoother turns and steadier frame pacing

- Reduced jitter when slowly panning left and right, especially when mouse movement arrives in uneven steps.
- Improved how Frame Warp handles nearby scenery so the weapon and HUD stay steadier as the background moves.
- Smoothed frame spacing when DLSS Dynamic changes multipliers and shortened recovery after a stutter.

### FPS and input delay in one place

Enter `fps 1` in the console during a raid with DLSS, FSR or standalone Frame Warp. The readout fits Tarkov’s existing FPS panel. Use `fps 0` to hide it.

`180 FPS (66 base) | 6.2ms p95 | 45ms input`

- **180 FPS (66 base)** means 66 original frames and 114 generated frames were submitted per second. Both rates use the same time window.
- **6.2ms p95** means 95% of the gaps between submissions were 6.2 ms or shorter.
- **45ms input** measures the average time from Tarkov’s input update to submission of the matching original frame. It includes queue time and excludes mouse and monitor latency.

For XeSS, hover over **Frame Generation** in Graphics to see Intel’s queue counts.

### HollywoodCam · SPT 4.1.x only

Frame generation now stays active in [HollywoodCam](https://sp-mod.com/mod/2201/hollywoodcam) during third-person movement, shoulder aiming and freelook. Switching perspectives resets frame history so the last third-person frame won’t blend into your sights. Frame Warp pauses in third person and resumes automatically in ordinary first person.

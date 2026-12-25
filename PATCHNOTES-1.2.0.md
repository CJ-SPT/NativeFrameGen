## Native Frame Generation 1.2.0

This release adds optional NVIDIA Reflex 2 Frame Warp, improves pacing during slow turns and brings frame timing into Tarkov’s built-in FPS counter. The SPT 4.1.x build also adds third-person support for HollywoodCam.

### Choose your build

| SPT version | Download |
| --- | --- |
| **5.0.x** | [NativeFrameGen-1.2.0.zip](https://github.com/CJ-SPT/NativeFrameGen/releases/download/V1.2.0/NativeFrameGen-1.2.0.zip) |
| **4.1.x** | [NativeFrameGen-1.2.0-SPT-4.1.x.zip](https://github.com/CJ-SPT/NativeFrameGen/releases/download/V1.2.0/NativeFrameGen-1.2.0-SPT-4.1.x.zip) |

Close the game and extract **one ZIP** into the SPT folder that contains `EscapeFromTarkov.exe`. Replace existing plugin files. Your saved settings carry over.

### Camera movement and frame pacing

- Improved slow pans when mouse movement arrives in uneven steps or the next camera update is late. Small rotations stay more precise far from the map origin.
- Improved how Frame Warp distinguishes nearby scenery from the weapon and HUD, reducing visible movement around stationary edges.
- Adjusted frame spacing as DLSS Dynamic changes multipliers. Presentation recovers sooner after a stall and keeps the previous image visible when a display buffer is briefly busy.

### A more useful `fps 1` counter

Use `fps 1` in a raid with DLSS, FSR or standalone Frame Warp. The compact readout fits Tarkov’s existing panel and keeps the last reading through brief interruptions. Use `fps 0` to hide it.

`180 FPS (66 base) | 6.2ms p95 | 45ms input`

- **FPS** counts successful submissions to Windows. **Base** counts only original frames over the same interval, so a multiplier change won’t double the base number. The monitor may display fewer frames.
- **p95** measures frame pacing. In this example, 95% of the gaps between submissions were 6.2 ms or shorter. The panel hides this field on narrow layouts.
- **Input** measures the average time from Tarkov’s input update to submission of the matching original frame. It includes queue time and excludes mouse hardware and display delay. Enable **Advanced → DebugLogging** for the breakdown.

For **Intel XeSS**, hover over **Frame Generation** in Graphics to see the frames Intel queued.

### Optional NVIDIA Reflex 2 (Frame Warp)

Frame Warp uses a newer camera rotation to update the scene just before presentation. Tarkov still controls aim and shot timing. This experimental RTX feature is off by default.

1. With SPT closed, put NVIDIA’s `nvngx_latewarp.dll` **310.7.0** in `BepInEx/plugins/NativeFrameGen/FrameWarp/`. The runtime is separate from both ZIPs.
2. Enable **NVIDIA Reflex Low Latency** and keep **SeparateHUD** on. Start with **Frame Generation → Off**.
3. Under **Settings → Graphics**, enable **NVIDIA Reflex 2 (Frame Warp)** below DLAA and save. Hover over the setting after turning in a raid to check its status.

You can also try Frame Warp with fixed or Dynamic DLSS frame generation. That combination is unofficial. FSR and XeSS frame generation suspend Frame Warp. Corrections pause in menus and magnified scopes. During slow turns without a newer camera sample, standalone smoothing can add up to half a base frame of visual delay.

### HollywoodCam support for SPT 4.1.x

The 4.1.x build detects [HollywoodCam](https://sp-mod.com/mod/2201/hollywoodcam) automatically. Frame generation stays active during third-person movement, shoulder aiming and freelook. Switching between first and third person resets interpolation history, including when aiming down sights in first person.

Frame Warp pauses in third person because the camera also moves around the player. It resumes in ordinary first person without changing your preference.

### Testing and limitations

Standalone tests covered frame pacing, slow pans, camera changes and the FPS readout. The 4.1.x compatibility checks used HollywoodCam 1.3.0. Live raid smoothness and third-person visual quality still need confirmation. If you see doubled weapon edges or HUD artifacts, disable Frame Warp first and keep your selected frame generation mode.

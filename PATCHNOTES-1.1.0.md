## Native Frame Generation 1.1.0

### New frame generation modes

Both modes are available under **Settings → Graphics → Frame Generation** on supported hardware.

- **Intel XeSS** adds 2x frame generation on compatible Intel, AMD and NVIDIA GPUs. Supported Intel GPUs also get 3x and 4x. You can keep your current upscaler. If you use NVIDIA Reflex, turn it off for XeSS.
- **NVIDIA DLSS (Dynamic)** lets the mod adjust the multiplier to target your monitor’s refresh rate. On a 180 Hz display, it aims for 3x at 60 FPS and 2x at 90 FPS. It stops adding frames when the game reaches the target. Requires DLSS Multi Frame Generation support of at least 3x.

To set a custom target, open **Native Frame Generation → Graphics → DynamicTargetFPS** in BepInEx Configuration Manager. Leave it at **0** to follow the active monitor.

### Check frame generation in a raid

After a few seconds in first person, hover over **Frame Generation** in Graphics. The tooltip shows the latest counts for original, generated and dropped frames, or explains why capture is waiting. Debug logging can stay off.

**Tarkov’s FPS counter still shows only the frames the game renders.**

### Fixes and compatibility

- Fixed a camera startup error that could disable DLAA while loading.
- Improved depth and motion capture with FSR 3 on Radeon GPUs.
- Changed how the mod presents frames to avoid starting a second ReShade runtime. ReShade 6.8.0 and 6.9.1 passed standalone tests. The reported raid-start crash remains unconfirmed, and some effects may be missing during frame generation.

### Updating from 1.0.0

Close the game and extract the full ZIP into your SPT folder. Replace the existing plugin files so the new Intel libraries and updated bridge are installed together. Your saved settings carry over.

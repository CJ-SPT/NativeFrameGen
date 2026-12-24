## Native Frame Generation 1.1.0 for SPT 4.1.x

### Mono port

- Targets SPT 4.1.7, EFT build 40743, Unity 2022 and BepInEx 5.
- Adds Frame Generation and NVIDIA DLAA dropdowns after the FSR 3 row. Both default to Off.
- Uses the FPS camera’s SSAA renderer for capture and native-resolution DLSS.
- Includes a standalone test for the 4.1 DLSS importer plus Mono tests for menu patches and the native bridge. In-game rendering still needs a raid check.

### New frame generation modes

Both modes are available under **Settings → Graphics → Frame Generation** on supported hardware.

- **Intel XeSS** adds 2x frame generation on compatible Intel, AMD and NVIDIA GPUs. Supported Intel GPUs also get 3x and 4x. You can keep your current upscaler. If you use NVIDIA Reflex, turn it off for XeSS.
- **NVIDIA DLSS (Dynamic)** lets the mod adjust the multiplier to target your monitor’s refresh rate. On a 180 Hz display, it aims for 3x at 60 FPS and 2x at 90 FPS. It stops adding frames when the game reaches the target. Requires DLSS Multi Frame Generation support of at least 3x.

To set a custom target, open **Native Frame Generation → Graphics → DynamicTargetFPS** in BepInEx Configuration Manager. Leave it at **0** to follow the active monitor.

### Check frame generation in a raid

After a few seconds in first person, hover over **Frame Generation** in Graphics. The tooltip shows the latest counts for original, generated and dropped frames, or explains why capture is waiting. Debug logging can stay off.

**Tarkov’s FPS counter still shows only the frames the game renders.**

### Installation

Close SPT and extract `NativeFrameGen-SPT-4.1.x.zip` into your SPT 4.1.x folder. Keep all nine plugin files together. The SPT 5 release uses a different client.

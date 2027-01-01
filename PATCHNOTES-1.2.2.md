## Native Frame Generation 1.2.2

This update restores the missing Frame Warp library on **SPT 5.0.x** and improves compatibility with DirectX 12 and RivaTuner Statistics Server (RTSS). If you installed the nine-file SPT 5 archive, extract the full 1.2.2 ZIP to get the missing file and the updated plugin.

### SPT 5.0.x

- **Frame Warp** now includes `FrameWarp/nvngx_latewarp.dll`, which was missing from the 1.2.1 ZIP.
- **DirectX 12 error `0x887E0003`** can occur even when the standalone checker passes. If the game cannot load its DirectX 12 runtime, the plugin now retries on the same GPU using the Windows runtime for DLSS frame generation, XeSS and Frame Warp on supported systems.
- **FSR frame generation** stays off during this fallback to prevent a crash. [Restore the matching `D3D12\D3D12Core.dll`](https://github.com/CJ-SPT/NativeFrameGen/blob/V1.2.2/README.md#checker-passes-but-the-game-reports-0x887e0003) and restart Tarkov to use it again. FSR upscaling and DLAA are unaffected.
- **RTSS compatibility** now matches SPT 4.1.x. Start RTSS before Tarkov. When the plugin detects RTSS at capture startup, it uses Direct3D 11 for the final display step with standalone Frame Warp, DLSS with or without Frame Warp, and FSR. XeSS keeps Intel’s Direct3D 12 output.

The RTSS change avoids the presentation path seen in [issue #1](https://sp-mod.com/mod/3688/native-frame-generation/issues/1). Standalone tests passed with RTSS 7.3.5 on an RTX 5070. We couldn’t reproduce the intermittent crash, so a live raid still needs confirmation.

### SPT 4.1.x and packaging

The **SPT 4.1.x** renderer is unchanged. Both builds now verify NVIDIA’s signed Frame Warp runtime before creating a release ZIP. Incomplete development builds use a separate filename.

### Download and install

| SPT version | Mod download |
| --- | --- |
| **5.0.x** | [NativeFrameGen-1.2.2.zip](https://github.com/CJ-SPT/NativeFrameGen/releases/download/V1.2.2/NativeFrameGen-1.2.2.zip) |
| **4.1.x** | [NativeFrameGen-1.2.2-SPT-4.1.x.zip](https://github.com/CJ-SPT/NativeFrameGen/releases/download/V1.2.2/NativeFrameGen-1.2.2-SPT-4.1.x.zip) |

Close the game and extract **one mod ZIP** into the folder containing `EscapeFromTarkov.exe`. Replace the existing plugin files when prompted. Each ZIP contains ten files under `BepInEx/plugins/NativeFrameGen/`, including the Frame Warp library.

The [optional Windows compatibility checker](https://github.com/CJ-SPT/NativeFrameGen/releases/download/V1.2.2/NativeFrameGen-Checker-1.2.2.zip) works with either build. Extract it into a separate folder and run `NativeFrameGen-Checker.exe`.

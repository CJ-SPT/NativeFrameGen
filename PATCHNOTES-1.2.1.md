## Native Frame Generation 1.2.1

This update addresses reports of stuttering, freezes and crashes when subtitles appear during **Visit Trader** and the **SPT 5.0.x tutorial opening**. You can leave subtitles enabled.

### What changed

- **Trader visits** use Tarkov’s own rendering from the moment the visit loads until it closes. The mod leaves the trader camera’s DLAA settings alone.
- **Dialogue and cutscenes** pause frame generation and Frame Warp. Both resume automatically when gameplay returns. On SPT 5.0.x, this also covers the tutorial intro and other visible subtitles.
- **Camera changes** now discard late depth and motion data from the previous view. The first frame after a pause uses fresh camera data.

Inventory, looting and ordinary in-raid menus still support frame generation. Your saved graphics settings carry over.

### Download and install

| SPT version | Mod download |
| --- | --- |
| **5.0.x** | [NativeFrameGen-1.2.1.zip](https://github.com/CJ-SPT/NativeFrameGen/releases/download/V1.2.1/NativeFrameGen-1.2.1.zip) |
| **4.1.x** | [NativeFrameGen-1.2.1-SPT-4.1.x.zip](https://github.com/CJ-SPT/NativeFrameGen/releases/download/V1.2.1/NativeFrameGen-1.2.1-SPT-4.1.x.zip) |

Close the game and extract **one mod ZIP** into the folder containing `EscapeFromTarkov.exe`. Replace the existing plugin files when prompted. Both builds include the Frame Warp runtime.

The [optional Windows compatibility checker](https://github.com/CJ-SPT/NativeFrameGen/releases/download/V1.2.1/NativeFrameGen-Checker-1.2.1.zip) works with either build. Extract it into a separate folder and run `NativeFrameGen-Checker.exe`.

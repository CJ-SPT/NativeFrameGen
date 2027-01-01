Native Frame Generation and RivaTuner Statistics Server

Use this optional RTSS profile for crashes during Direct3D 12 presentation.
It asks RTSS to render its Direct3D 12 overlay directly. This includes
standalone Frame Warp on the original SPT 5 build and XeSS on both clients.

Start RTSS before the game. In version 1.2.2 for SPT 5, the plugin logs
"RTSS detected. Using Direct3D 11 for final presentation." when it selects
the compatibility path. This profile only affects Direct3D 12 overlays.
To stop presentation completely, disable both Frame Generation and Frame
Warp and save. You can leave DLAA enabled.

1. Close the game and exit RTSS from the system tray.
2. Open the Profiles folder inside your RTSS installation. The usual path is
   C:\Program Files (x86)\RivaTuner Statistics Server\Profiles
3. If EscapeFromTarkov.exe.cfg is missing, copy the supplied file there.
   If the file already exists, back it up outside Profiles. Edit the existing
   file and set D3D11on12=0 in its [RendererDirect3D12] section. If the
   section is missing, append the two lines from the supplied file.
   Keep any [ScreenCaptureDirect3D12] setting unchanged.
4. Restart RTSS and SPT. Retry the same raid with the same graphics settings.

The profile applies to applications named EscapeFromTarkov.exe, including
other installations. Leave the Global profile unchanged. This file belongs
in RTSS, outside the game folder. Windows may ask for administrator approval.

To undo, exit RTSS and restore your backup, or remove the file if you added
it. If crashes continue, add EscapeFromTarkov.exe in RTSS and set Application
detection level to None for that game. Restart the game. This disables RTSS
statistics, the overlay and its frame limiter for that executable.

Tested with RTSS 7.3.5 and the 1.1.0 bridge in a standalone presenter on
an RTX 5070 using DLSS Balanced preset K and XeSS 2x. A live raid on the
reported RTX 3060 Ti still needs confirmation.

Native Frame Generation 1.1.0 and RivaTuner Statistics Server

Use this optional RTSS profile if Tarkov crashes on raid entry with the
RTSS overlay enabled. The setting asks RTSS to render its Direct3D 12
overlay directly. Tarkov still runs on Direct3D 11.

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

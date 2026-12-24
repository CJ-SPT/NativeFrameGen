## Native Frame Generation 1.1.1 for SPT 4.1.x

- Frame generation stays active while you loot, manage inventory or use in-raid menus as long as the first-person camera keeps rendering. Menu transitions reset interpolation history to prevent blending across the change.
- Removed the 10-second timeout. Alt+Tab and temporary camera interruptions keep the session ready to resume. A compatible replacement camera reuses the session with its own motion, depth and jitter inputs.
- Dynamic now divides each source interval by the number of frames scheduled for that interval. This keeps the original frames evenly spaced at a steady base FPS when the multiplier changes.
- Reuses the graphics queue and NVIDIA NGX initialization across capture restarts to reduce memory growth after raid or mode changes. Switching frame generation off releases those resources.
- With RTSS loaded at capture startup, AMD FSR and NVIDIA DLSS present through Direct3D 11 to avoid a crash seen during Direct3D 12 presentation. Intel XeSS still uses its own Direct3D 12 proxy. The plugin leaves RTSS settings unchanged.

Install both DLLs together by extracting `NativeFrameGen-1.1.1-SPT-4.1.x.zip` into the SPT 4.1.x folder with the game closed. Existing plugin settings are preserved.

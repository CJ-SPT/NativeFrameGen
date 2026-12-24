## Native Frame Generation 1.1.1

### Smoother returns from inventory and menus

- Frame generation stays active while you loot, manage inventory or use in-raid menus as long as the raid camera keeps rendering.
- Removed the 10-second timeout that could cause a hitch when returning to gameplay. Alt+Tab and temporary camera interruptions now keep the session ready to resume.
- Opening and closing a menu resets interpolation history so the mod won't blend gameplay and menu images. Compatible camera changes reuse the same session.

The mod releases its GPU resources when you leave the raid or turn frame generation off. Changing frame generation mode, resolution, upscaler or **SeparateHUD** can still require a restart of the session.

### Updating

Close the game and extract `NativeFrameGen-1.1.1.zip` into your SPT folder. Replace the existing plugin files. Your saved settings carry over.

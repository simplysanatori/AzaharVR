# Azahar VR 1.6.0 RC 4

The fourth release candidate of 1.6.0. It replaces RC 3.

## New

- **Lock to Head** in the **Position** tab: the screens go with your head. **Smoothing** sets how gently, from Off to 100%.
- **Mods**: **Dragon Quest IX: Water's Edition**, for the European DS game. It has a save of its own.
- **Mouse Mode**: **Trackball**, for games with a ball on the touch screen, such as The Wizard of Oz: Beyond the Yellow Brick Road.
- Windows, Quest and XR Elite: a mouse works in VR.

## Improved

- PC VR: **Passthrough** is only listed when the streaming app offers it. In Virtual Desktop and SteamVR, the tooltip of **Chroma Key** names the switch to turn on.
- **B** answers a question that shows over the menu.
- Windows: problem reports leave out your user name and the PC's name.

## Fixed

- **Show Controllers** and **Controllers in Front of Screen** set for one game no longer change the others.
- A touch no longer stays held when the PokeDaisy Companion takes the screen's place.
- Shift and Ctrl no longer stay held after a keyboard is unplugged.
- Game Boy: the palette you chose stays after loading a save state.
- Game Boy and GBA: a failed save import puts the old save back.
- Mods, homebrew and cheats: a full disk is reported, a failed uninstall keeps its row, and an install no longer stays busy.
- Cheat files that start with a byte order mark load their first line.
- **Use Global Value** on **Show Controllers** no longer deletes the game's older autosaves.
- Fixed a possible crash with **Geometry 3D** and **HUD Depth**.
- **Shader** draws 3DS games at up to 4x, not 3x.
- **Shader** and **Super Resolution** follow **Dynamic Resolution** and Immersive mode's higher resolution.
- **Frame Generation** stays off when Lossless.dll is missing.
- **Secondary Screen Size** set with a grip in the menu is saved.
- **Eye Gaze**: a trigger you hold in play stays with the game when you look at the bottom screen.
- **Gaze-Dim Secondary Screen**, **Eye-Tracked Convergence** and **Window Parallax** set for one game no longer stay on after it closes.
- The first screenshot in a 3DS game is saved.
- **CPU Clock Speed** stays after loading a save state.
- Mods: a bad file name no longer closes the app, and a failed install is no longer shown as installed.
- Pimax: 3D works with Pimax's OpenXR runtime.
- Artic Base: a lost connection no longer hangs the game.
- Super Mario 3D Land: the stored item shows on the bottom screen in Immersive mode.

## Known issues

- Virtual Desktop doesn't offer **Passthrough** to PC VR apps. Use **Chroma Key** with its **VR Passthrough**.
- Frame: Kid Icarus: Uprising drawn at 4x or 5x can still stop SteamVR.
- Super Mario 3D Land (USA, Europe, Japan): the 60 FPS mod can't be used with **Wider Culling** or **No Cutscene Bars**.
- Dragon Quest VIII: the 60 FPS cheat runs at 30 in some places.
- Linux PC: the 3DS cameras can't use a webcam. **Still Image** works.
- Quest and XR Elite: the controllers aren't drawn, only their beams.
- Quest and XR Elite: no **Send Report**. Use **Save Report**.

# Azahar VR 1.6.0 RC 2

The second test build of 1.6.0. It replaces the first.

## New

- **Frame Generation**: Lossless Scaling Frame Generation (LSFG) from your own Lossless.dll. 2x, 3x, or up to 60, 90 or 120 FPS, with **Flow Scale**. **Import Lossless.dll** sits under it.
- **Super Resolution**: AMD CAS, SGSR 1 or SGSR 2, with **Sharpness**. Quest: **Meta Super Resolution**.
- **Window Parallax** for 3DS games with **3D Conversion**.
- **Shadows** for the Diorama: Off, Soft or Strong.
- Frame: **Eye-Tracked Convergence** and **Eye Convergence Speed**.
- Frame: **Gaze-Dim Secondary Screen** with **Dim Amount**.
- **Menu Sounds**.
- Stats: **Resolution**, **Upscaling** and **Frame Gen FPS**, in groups. The stats stay up beside the in-game menu.

## Improved

- **Optimize** measures 10 seconds of play, then sets **Internal Resolution** and **Dynamic Resolution**.
- Z-Buffer 3D: outlines stay with their object, and text boxes stay whole.
- **Screen Shape** is now **Aspect Ratio**.
- **Arm Position** (Wrist layout) runs from −12 to +12 cm. Higher is toward the hand, and 0 is where −12 was.
- Cheats: **Download** updates a downloaded cheat whose code changed.
- Shorter tooltips, one per choice.

## Fixed

- Frame: games drawn at 4x or 5x no longer hang the GPU and stop SteamVR.
- XR Elite on PC VR: Virtual Desktop and SteamVR can't show passthrough to apps. Use **Background** > **Chroma Key** with your streaming app's own chroma key. The menu no longer dims the key colour.
- Covers found for more games.
- Screenshots go to the user folder's screenshots folder when no folder is set.

## Known issues

- Dragon Quest VIII: the 60 FPS cheat runs at 30 in some places.
- Quest and XR Elite: the controllers aren't drawn, only their beams.
- Quest and XR Elite: no **Send Report**. Use **Save Report**.

# Azahar VR 1.6.0 RC 3

The third release candidate of 1.6.0. It replaces RC 2.

## New

- GBA: **Custom Layer Depth** moves each background and the sprites closer or farther, in **Graphics** > **More 3D Settings**. It lists the layers the game is using.
- **Mods**: Azahar RF's mods, downloaded from its GitHub.
  - 60 FPS: Ocarina of Time 3D, Majora's Mask 3D, Super Mario 3D Land, Resident Evil: Revelations, Metal Gear Solid: Snake Eater 3D, Metroid: Samus Returns, Luigi's Mansion
  - 30 FPS: Metal Gear Solid: Snake Eater 3D
  - Free Camera: Ocarina of Time 3D
  - High Detail Models: Xenoblade Chronicles 3D, Theatrhythm Final Fantasy: Curtain Call
- **Homebrew**: **Dragon Quest XI (English)**, World Tree Translation's patch, built from your own Japanese 3DS game.
- **PokeDaisy Companion** for DS games, on by default as a **Side Panel**. The panel moves and resizes on its own, in 3DS and DS games.
- Covers from your own **RomM Server**, and from SteamGridDB with your own **SteamGridDB Key**.
- Steam Controller: works like the Frame's controllers, with every VR shortcut.
- Touchpads: **Touchpad Side**, **Left Touchpad**, **Right Touchpad** and **Pointer Dot**.
- Edit Controls: **Share Buttons** adds a Frame button to a control instead of swapping it.
- Super Mario 3D Land (USA, Rev 0 and Rev 1): **No Cutscene Bars** and **Wider Culling** in **Cheats**, on by themselves. **Wider Culling** draws what the game leaves out at the sides and far along the course in Immersive mode, and follows your head.
- Dragon Quest VIII (Europe; other regions may work): **Culling Follows Head** in **Cheats**, on by itself.
- Other versions of those two games see the same entries under **For Another Version**, off, with a warning before they turn on.
- Angel's Aim: **Dodge** on L3 or B, and **Portrait Side** with Off Hand or Both Sides.
- **Even Frame Pacing**, on by default: games that draw faster than the screen shows keep an even pace.
- **804 MHz CPU Clock**, off by default: the faster clock for New 3DS games that ask for it.

## Improved

- Based on Azahar 2127.1.1.
- **Graphics** is a short list, with the rest in **More 3D Settings**, **Picture** and **Performance**.
- 3DS games need less GPU work, with changes from Azahar RF and Azahar's **Fast Precision** shaders.
- **Async Shader Compilation** is on by default, so games no longer stop for new shaders.
- DS at 2x or more with **Layer Separation** runs faster. Heavy scenes can still stutter.
- **Dynamic Resolution** also steps down when a game stays slow, and judges DS games by the DS renderer's own time.
- Frame Generation: generated frames are placed at the display's refreshes, and the Lossless.dll of December 2026 works.
- Angel's Aim: the European and USA Rev 1 games start on **Direct Aim** without the C-Stick mod.
- 3D Diorama on Quest and XR Elite: drawn at half size where the headset can't take the full width.
- PC VR: **Chroma Key** shows behind the 3D Diorama on SteamVR.
- Linux PC: the download carries its own Qt.
- Frame: **Show Controllers** off also hides the Steam Controller that Controller Utils draws.
- PokeDaisy 1.7.1, gba-ds 1.9 and the latest mGBA.
- Games tab: Game Boy games show GB or GBC.
- Clearer wording for **HUD Depth**, **Window Parallax**, **Window Scale** and several tooltips.
- Quest and XR Elite: **Frame Generation** is removed (may return for Quest 3).

## Fixed

- GBA Diorama: parts of a background no longer jump to the front where another layer is behind them.
- XR Elite: DS sprites and text no longer draw as coloured squares above 1x.
- Pokémon Emerald 3DS: no more thin lines in the ground.
- Super Mario 3D Land: the binoculars cover the whole view in Immersive mode.
- Kid Icarus: Uprising at 60 FPS: items last their full time, and Chapter 8's jump pad works.
- Loading a save state no longer shows a broken first picture.
- A crash when the game list refreshed twice at once.
- PC VR: the screens no longer start on the floor with some streaming apps.
- DS games no longer crash where shared memory isn't available.

## Known issues

- Frame: Kid Icarus: Uprising drawn at 4x or 5x can still stop SteamVR.
- Super Mario 3D Land (USA, Europe, Japan): the 60 FPS mod can't be used with **Wider Culling** or **No Cutscene Bars**.
- Dragon Quest VIII: the 60 FPS cheat runs at 30 in some places.
- Linux PC: the 3DS cameras can't use a webcam. **Still Image** works.
- Quest and XR Elite: the controllers aren't drawn, only their beams.
- Quest and XR Elite: no **Send Report**. Use **Save Report**.
- The first start after updating rebuilds the shader cache once.

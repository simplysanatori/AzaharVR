# Azahar VR 1.6.0

3D for games that never had it, shaders for every console, PokeDaisy for 3DS Pokémon games, and in-app updates on the Frame, Windows and Linux.

## 3DS: 3D Conversion

For 3DS games that show the same picture to both eyes.

- **3D Conversion** > **Z-Buffer 3D**: the second eye is built from the picture and its depth buffer. Light on the GPU.
- **3D Conversion** > **Geometry 3D**: the scene is drawn again for the second eye. Sharper edges, more GPU time.
- **HUD Depth**: the 2D HUD nearer or farther than the 3D scene.
- **3D Field of View** and **Camera Distance** (experimental).

## GB, GBC, GBA and DS: Diorama

- **3D Style** > **Diorama**: each background layer and the sprites sit at their own distance, so leaning shows parallax.
- **3D Style** > **Stereo Screen**: the layers shifted per eye on the flat screen.
- **Layer Thickness**: Slices, Bas-Relief or Extruded.
- **Auto Depth** > **By Role**: overlays come forward, busy playfields go back, sprites stay on what they stand on.
- **Map Layer Split** for Gen 3 Pokémon maps.
- **Dominant Eye**: Both Eyes, Left or Right.
- The Diorama follows **Internal Resolution**, and **Texture Filter** smooths its layers.
- **3D Debug View**: Anaglyph, Depth Heatmap or Layer IDs.

## Every console

- **Convergence**, from -100 to +100.
- Renamed: **Layer Depth** is now **Layer Separation**, **Depth Edges** is **Edge Fill**, and the DS **3D Depth** is **3D Scene Depth**.

## Shaders

- **Shader**: Dot Matrix, LCD (lcd3x), LCD Grid (zfast), SimpleTex LCD, CRT (crt-pi), Fast CRT (zfast) and CRT Geom.
- **Custom (.slang)**: your own RetroArch `.slang` / `.slangp` files.
- **Shader Strength** and **CRT Curvature**.
- **Shader on Secondary Screen** and **Shader in Diorama**.
- **Colour Correction** for GB, GBA and DS (DS Lite or DS Phat).
- **GB Palette** for original Game Boy games: DMG Green, GB Pocket, GBC palettes and more.

## PokeDaisy

- 3DS Pokémon games: **Mods** > **PokeDaisy** with **Free Field Camera**, **Field Camera Zoom** and **Companion**.
- GBA: **HUD Upscaling** picks the filter for PokeDaisy's HUD: MMPX, xBRZ, Same as Game or Off.

## Screens

- **Free Screen Position**, **Primary Screen Size** and **Secondary Screen Size**.
- Grip to resize the Secondary Screen, up to 1000%. Screens go up to 30 m away.

## Mods and cheats

- Mods can download whole MEGA folders, with Cancel and Resume.
- New: Dragon Quest VIII and VII Restoration orchestral and audio patches.
- Cheats are grouped into categories you can fold away.

## Frame

- **Use All CPU Cores**, on by default. SteamOS 0.5.11 started apps on five cores only.

## Updates

- Frame, Windows and Linux: Azahar VR checks for updates and installs them. Each download is checked against SHA256SUMS first.

## Fixes

- GB and GBA no longer offer Bicubic or ScaleForce, which blurred pixel art.
- XR Elite: passthrough fixes.

## Known issues

- Quest and XR Elite: the controllers aren't drawn, only their beams.
- Quest and XR Elite: no **Send Report**. Use **Save Report**.

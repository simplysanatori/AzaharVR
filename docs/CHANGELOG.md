# Changelog

## 1.6.0 RC 4 (December 2026)

The fourth release candidate of 1.6.0. It replaces RC 3.

### New

- **Lock to Head** in the **Position** tab: the screens go with your head. **Smoothing** sets how gently, from Off to 100%.
- **Mods**: **Dragon Quest IX: Water's Edition**, for the European DS game. It has a save of its own.
- **Mouse Mode**: **Trackball**, for games with a ball on the touch screen, such as The Wizard of Oz: Beyond the Yellow Brick Road.
- Windows, Quest and XR Elite: a mouse works in VR.

### Improved

- PC VR: **Passthrough** is only listed when the streaming app offers it. In Virtual Desktop and SteamVR, the tooltip of **Chroma Key** names the switch to turn on.
- **B** answers a question that shows over the menu.
- Windows: problem reports leave out your user name and the PC's name.

### Fixed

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

### Known issues

- Virtual Desktop doesn't offer **Passthrough** to PC VR apps. Use **Chroma Key** with its **VR Passthrough**.
- Frame: Kid Icarus: Uprising drawn at 4x or 5x can still stop SteamVR.
- Super Mario 3D Land (USA, Europe, Japan): the 60 FPS mod can't be used with **Wider Culling** or **No Cutscene Bars**.
- Dragon Quest VIII: the 60 FPS cheat runs at 30 in some places.
- Linux PC: the 3DS cameras can't use a webcam. **Still Image** works.
- Quest and XR Elite: the controllers aren't drawn, only their beams.
- Quest and XR Elite: no **Send Report**. Use **Save Report**.

## 1.6.0 RC 3 (December 2026)

The third release candidate of 1.6.0. It replaces RC 2.

### New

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

### Improved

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

### Fixed

- GBA Diorama: parts of a background no longer jump to the front where another layer is behind them.
- XR Elite: DS sprites and text no longer draw as coloured squares above 1x.
- Pokémon Emerald 3DS: no more thin lines in the ground.
- Super Mario 3D Land: the binoculars cover the whole view in Immersive mode.
- Kid Icarus: Uprising at 60 FPS: items last their full time, and Chapter 8's jump pad works.
- Loading a save state no longer shows a broken first picture.
- A crash when the game list refreshed twice at once.
- PC VR: the screens no longer start on the floor with some streaming apps.
- DS games no longer crash where shared memory isn't available.

### Known issues

- Frame: Kid Icarus: Uprising drawn at 4x or 5x can still stop SteamVR.
- Super Mario 3D Land (USA, Europe, Japan): the 60 FPS mod can't be used with **Wider Culling** or **No Cutscene Bars**.
- Dragon Quest VIII: the 60 FPS cheat runs at 30 in some places.
- Linux PC: the 3DS cameras can't use a webcam. **Still Image** works.
- Quest and XR Elite: the controllers aren't drawn, only their beams.
- Quest and XR Elite: no **Send Report**. Use **Save Report**.
- The first start after updating rebuilds the shader cache once.

## 1.6.0 RC 2 (December 2026)

The second test build of 1.6.0. It replaces the first.

### New

- **Frame Generation**: Lossless Scaling Frame Generation (LSFG) from your own Lossless.dll. 2x, 3x, or up to 60, 90 or 120 FPS, with **Flow Scale**. **Import Lossless.dll** sits under it.
- **Super Resolution**: AMD CAS, SGSR 1 or SGSR 2, with **Sharpness**. Quest: **Meta Super Resolution**.
- **Window Parallax** for 3DS games with **3D Conversion**.
- **Shadows** for the Diorama: Off, Soft or Strong.
- Frame: **Eye-Tracked Convergence** and **Eye Convergence Speed**.
- Frame: **Gaze-Dim Secondary Screen** with **Dim Amount**.
- **Menu Sounds**.
- Stats: **Resolution**, **Upscaling** and **Frame Gen FPS**, in groups. The stats stay up beside the in-game menu.

### Improved

- **Optimize** measures 10 seconds of play, then sets **Internal Resolution** and **Dynamic Resolution**.
- Z-Buffer 3D: outlines stay with their object, and text boxes stay whole.
- **Screen Shape** is now **Aspect Ratio**.
- **Arm Position** (Wrist layout) runs from −12 to +12 cm. Higher is toward the hand, and 0 is where −12 was.
- Cheats: **Download** updates a downloaded cheat whose code changed.
- Shorter tooltips, one per choice.

### Fixed

- Frame: games drawn at 4x or 5x no longer hang the GPU and stop SteamVR.
- XR Elite on PC VR: Virtual Desktop and SteamVR can't show passthrough to apps. Use **Background** > **Chroma Key** with your streaming app's own chroma key. The menu no longer dims the key colour.
- Covers found for more games.
- Screenshots go to the user folder's screenshots folder when no folder is set.

### Known issues

- Dragon Quest VIII: the 60 FPS cheat runs at 30 in some places.
- Quest and XR Elite: the controllers aren't drawn, only their beams.
- Quest and XR Elite: no **Send Report**. Use **Save Report**.

## 1.6.0 (December 2026)

3D for games that never had it, shaders for every console, PokeDaisy for 3DS Pokémon games, and in-app updates on the Frame, Windows and Linux.

### 3DS: 3D Conversion

For 3DS games that show the same picture to both eyes.

- **3D Conversion** > **Z-Buffer 3D**: the second eye is built from the picture and its depth buffer. Light on the GPU.
- **3D Conversion** > **Geometry 3D**: the scene is drawn again for the second eye. Sharper edges, more GPU time.
- **HUD Depth**: the 2D HUD nearer or farther than the 3D scene.
- **3D Field of View** and **Camera Distance** (experimental).

### GB, GBC, GBA and DS: Diorama

- **3D Style** > **Diorama**: each background layer and the sprites sit at their own distance, so leaning shows parallax.
- **3D Style** > **Stereo Screen**: the layers shifted per eye on the flat screen.
- **Layer Thickness**: Slices, Bas-Relief or Extruded.
- **Auto Depth** > **By Role**: overlays come forward, busy playfields go back, sprites stay on what they stand on.
- **Map Layer Split** for Gen 3 Pokémon maps.
- **Dominant Eye**: Both Eyes, Left or Right.
- The Diorama follows **Internal Resolution**, and **Texture Filter** smooths its layers.
- **3D Debug View**: Anaglyph, Depth Heatmap or Layer IDs.

### Every console

- **Convergence**, from -100 to +100.
- Renamed: **Layer Depth** is now **Layer Separation**, **Depth Edges** is **Edge Fill**, and the DS **3D Depth** is **3D Scene Depth**.

### Shaders

- **Shader**: Dot Matrix, LCD (lcd3x), LCD Grid (zfast), SimpleTex LCD, CRT (crt-pi), Fast CRT (zfast) and CRT Geom.
- **Custom (.slang)**: your own RetroArch `.slang` / `.slangp` files.
- **Shader Strength** and **CRT Curvature**.
- **Shader on Secondary Screen** and **Shader in Diorama**.
- **Colour Correction** for GB, GBA and DS (DS Lite or DS Phat).
- **GB Palette** for original Game Boy games: DMG Green, GB Pocket, GBC palettes and more.

### PokeDaisy

- 3DS Pokémon games: **Mods** > **PokeDaisy** with **Free Field Camera**, **Field Camera Zoom** and **Companion**.
- GBA: **HUD Upscaling** picks the filter for PokeDaisy's HUD: MMPX, xBRZ, Same as Game or Off.

### Screens

- **Free Screen Position**, **Primary Screen Size** and **Secondary Screen Size**.
- Grip to resize the Secondary Screen, up to 1000%. Screens go up to 30 m away.

### Mods and cheats

- Mods can download whole MEGA folders, with Cancel and Resume.
- New: Dragon Quest VIII and VII Restoration orchestral and audio patches.
- Cheats are grouped into categories you can fold away.

### Frame

- **Use All CPU Cores**, on by default. SteamOS 0.5.11 started apps on five cores only.

### Updates

- Frame, Windows and Linux: Azahar VR checks for updates and installs them. Each download is checked against SHA256SUMS first.

### Fixes

- GB and GBA no longer offer Bicubic or ScaleForce, which blurred pixel art.
- XR Elite: passthrough fixes.

### Known issues

- Quest and XR Elite: the controllers aren't drawn, only their beams.
- Quest and XR Elite: no **Send Report**. Use **Save Report**.

## 1.5.2 (December 2026)

Gamepad control of Azahar's windows, XR Elite fixes, and triggers as L and R on Quest, XR Elite and Index controllers.

### Quest, XR Elite and Index controllers

- The triggers are now L and R, and the grips ZL and ZR. The grips keep their hotkeys.
- In Angel's Aim with **Aiming** on, the triggers follow **Trigger Layout**.
- Quest and XR Elite: the **Controls** tab and the in-game Controls panel show a picture of the controls.

### XR Elite

- Fixed: **Passthrough** crashing Azahar VR at every start. After a crash, **Background** goes back to **Black**.
- Fixed: in Super Mario 3D Land with **Chroma Key** and **See-Through Sky**, some frames turned the whole world blue.

### Gamepads

- Gamepads move through Azahar's windows on the desktop, in Flat and in VR. D-pad or left stick to move, A to choose, B to go back, X for an item's menu, bumpers for tabs, View for the menu bar.
- A on a text field opens an on-screen keyboard, for the Artic Base address, Direct Connect and room names.
- **Configure** > **Controls** > **Gamepads** edits a gamepad's controls on the desktop, like **Edit Controls** in VR.
- On the desktop, gamepads play with their **Gamepads** controls, along with the keyboard.
- Flat: every gamepad other than the Frame's controllers plays with its own controls.
- Fixed: Switch controllers had A and B swapped in Flat.

### Desktop

- **Configure** and **Properties** fit the screen, and their pages scroll.
- The **Controls** page names VR controls by the button you press, like Quest A or Index Right Trackpad.
- Fixed: **Restore Defaults** in a VR profile left VR with no controls.
- Fixed: the mouse wheel changed settings while scrolling a page.

### Frame

- The launcher no longer needs Python.

### Known issues

- Quest and XR Elite: the controllers aren't drawn, only their beams.
- Quest and XR Elite: no **Send Report**. Use **Save Report**.
- PC VR: DS games may not respond to touches ([#11](https://github.com/simplysanatori/AzaharVR/issues/11)).

## 1.5.1 (December 2026)

Additional Secondary Screen placement on the wrist, improved Quest, XR Elite and Index controls, and Kid Icarus: Uprising (Angel's Aim) updates.

### Screens

- **Screen Layout**: **Wrist**.
- Options to change **Secondary Screen Size**, **Secondary Screen Opacity**, **Wrist Angle** and **Arm Position** on the **Position** tab.
- By default in Immersive Mode, the Secondary Screen is on your wrist.
- New option: DS **Primary Screen**: **3D Screen**, which keeps the screen with the 3D picture as the Primary Screen. For example, Dragon Quest IX starts with it on.

### Kid Icarus: Uprising (Angel's Aim)

- The **Bottom Screen HUD** is now visible with **Bottom Screen** on **Off**, with toggles for **Hearts and Intensity**, **Items** and **Treasure Pop-up**.
- Some texture and shader fixes.

### Quest, XR Elite and Index controllers

- Unified controls, closer to the Steam Frame's:
  - **R3**: Swap Screens. **R3** held: Select.
  - **L3**: Hide or Show Secondary Screen.
  - **L3** + **R3**: Screen Layout. Held 1 second: In-Game Menu.
- **Face Buttons**, per game: **By Label**, **By Position** or **Alternate** (B and Y swapped, for games where you hold Y while you move, like Super Mario 3D Land).
- Tooltips name the controllers in use.

### XR Elite

- At first start, no Android permission page opens in VR. Instead, **File Access Is Off** tells you where to allow file access in the headset's settings.

### All versions

- Improved **Dynamic Resolution**.
- Super Mario 3D Land starts with **World Scale** at 40% for stronger 3D (higher World Scale values reduce the 3D effect).
- Fixed: **Dynamic Resolution** climbing to resolutions headsets couldn't hold.
- Fixed: parts of the picture could flash black under heavy GPU load.

### Known issues

- Quest and XR Elite: the controllers aren't drawn, only their beams.
- Quest and XR Elite: no **Send Report**: use **Save Report**.

## 1.5.0 (November 2026)

Quest and XR Elite builds now available.

### Quest and XR Elite

- Standalone APKs with complete functionality: 3DS, DS, GBA and GB/GBC games.
- **Foveated Rendering** support in Immersive Mode, **Low** by default.
- Custom refresh rates: 72, 90 or 120 Hz (90 by default), which can change per game. **Settings** > **Graphics** > **Refresh Rate**.
- **Optimize for Quest** (**Optimize for XR Elite** there) converts a texture pack to ASTC.
- **Angel's Aim** works, with **60 FPS** off by default. Kid Icarus: Uprising starts at 3x, **Medium** foveation and **Dynamic Resolution**.
- Cheats, mods, texture packs and covers download in the app.
- Updates install from the app: **Update** when a new version is out.

### PCVR

- Controller fixes for Quest, XR Elite and Index controllers:
  - Left stick click: Hide or Show Secondary Screen. Held on Quest and XR Elite controllers: Circle Pad or D-pad.
  - Right stick click, held: Swap Screens.
  - In **Angel's Aim**: right stick click switches between First Person and Third Person in a battle, and held opens the in-game menu on **Settings**.
- **Passthrough** also works where the headset's OpenXR runtime has `XR_HTC_passthrough` or `XR_FB_passthrough`.

### Textures

- **Optimize for Frame** is now about 3.5x faster.

### All versions

- Kid Icarus: Uprising runs faster on the Frame and Quest.
- Fixed: in **Angel's Aim**, the reticle stopped in place in the air while the right stick was pushed, even slightly.
- Fixed: **Foveated Rendering** on the Frame at its default **Low** drew **Medium**.
- Fixed: **Layer Depth** drew the maps of some games wrong (third-generation Pokémon games and ROM hacks).

### Known issues (Quest and XR Elite)

- The controllers aren't drawn, only their beams.
- No **Send Report**: use **Save Report**.

## 1.4.2 (November 2026)

Passthrough now works correctly on the Steam Frame. Improved 3D **Layer Depth** with more customization, and quick, accessible side-by-side (SBS) 3D, Half and Full, for flat-screen windows. GBA games get widescreen patches and more Two Screens games.

### Passthrough and Chroma Key

- **Passthrough** now works correctly on the Steam Frame.
- You can now use **Chroma Key** as the **Background**, with **Key Color**: **Green**, **Blue** or **Magenta**.
- **See-Through Sky** (Very Experimental), with **Passthrough** or **Chroma Key**:
  - 3DS games: in **Settings** > **Graphics**.
  - DS and GBA games: under **Layer Depth**, which has to be at least 1.

### Layer Depth

- Goes up to 6, from 3.
- GBA sprites sit at the depth of their own layer, as on the DS.
- No more thin black lines between tiles that move apart, in GBA and DS games.
- **3D Depth**, for DS games under **Layer Depth**: 0 to 100%. Sets the stereoscopic 3D of 3D DS games on its own, without raising **Layer Depth**.
- **Depth Edges**: **Black** (as before), **Stretch**, **Crop** or **Overscan**, for the edges **Layer Depth** leaves at the sides.
- Fixed: DS games over 1x lost a background drawn from a screen capture, as in The Wizard of Oz, whose sky turned magenta.

### GBA

- GBA DS 1.6.5: Two Screens for more games, including DK: King of Swing, Mario Party Advance, Mario Pinball Land, Shantae Advance: Risky Revolution and WarioWare: Twisted!
- Widescreen patches: a game with a GBA DS widescreen patch plays at 16:9, 16:10 or 4:3, without Layer Depth. Put the patch beside the ROM.
- PokeDaisy updated, with more ROM hacks, including Too Many Types 2 and Heart and Soul. Its HUD now follows **Internal Resolution**.

### Flat Window

- **2D**, **SBS** and **SBS Full** are available next to the **VR** switch.
- 3DS games show their 3D in SBS mode, and DS and GBA games now show their **Layer Depth** too.

### VR Menu

- Movable VR menu on the Steam Frame.
- **Menu Pauses Game** can be turned off, in **Settings** > **General**, for live updates while the menu is open.

## 1.4.1 (November 2026)

Eye-tracked **Foveated Rendering**, and fixes for Vive XR Elite, Touch and Index controllers.

### Foveated Rendering (New, Experimental)

- Draws the game at full resolution where you look and lower further out, in **Full**, **Full with Follow** and **Angel's Aim** Immersive Modes.
- **Off**, **Low**, **Medium** or **High**, per game: in the in-game menu under **Settings** > **Immersive**, and for Kid Icarus: Uprising under **Mods** > **Angel's Aim** > **View**.
- Fine-tune it with **Inner Ring Size**, **Middle Ring Size**, **Middle Ring Resolution** and **Outer Ring Resolution**.
- On the Steam Frame it is on **Low** by default. Kid Icarus: Uprising at 5x **Internal Resolution**: 42 FPS with it off, 58 FPS on **High**.
- Needs a headset with eye tracking; otherwise it shows **Unavailable**. On PC it is off by default.

### PC Controllers

- **Edit Controls**: when you choose a 3DS button and press the control you want for it, a grip or a push of the left stick now counts. Before, only the face buttons and Menu did, so L, R and the D-pad could not be moved.
- **Move Screens**, on the in-game menu's **Position** tab: the menu closes and the game waits while you grip a screen to move it. That hand's stick moves it nearer or farther and makes it bigger or smaller. The other hand's stick does what the D-pad does on the Steam Frame. Press **B** to finish. In a game the grips stay **L** and **R**.
- The controls help and the in-game menu's **Controls** tab show your controllers, with drawings of Meta Quest, Valve Index and Vive XR Elite controllers made from SteamVR's own models, and what each button does on them.
- **Controllers**, on the **Controls** tab: **Automatic** uses the controllers SteamVR reports. Choose **Meta Quest**, **Valve Index**, **Vive XR Elite / Focus 3** or **Steam Frame** if it picks the wrong ones.
- **Edit Controls** names your controllers instead of calling them Frame Controllers.
- Valve Index: a tap of the left stick click hides or shows the Secondary Screen, as on the Steam Frame.

### Fixes

- Angel's Aim: a possible crash around **Reticle Size** in the per-game settings is fixed.
- The first start after updating deletes the Vulkan shader cache once, since a cache from an earlier version could crash a game at start or when it resumed. Shaders build again as you play.

## 1.4.0 (November 2026)

DS, GBA and GB/GBC games now play in Azahar VR, in both the Steam Frame and PC VR builds, with 3D depth from **Layer Depth** (Experimental). Angel's Aim gets a slew of updates: a **Power Menu** in the HUD, a redesigned and fixed HUD, **Character Portraits**, and more ways to customize how you play, the biggest being **60 FPS** mode.

### DS, GBA and GB/GBC Emulation (New)

- Add a folder with `.nds`, `.gba`, `.gb` or `.gbc` files (or zips of them) to the games list, as for 3DS games. No BIOS files are needed.
- DS games run on melonDS with its JIT, with **Internal Resolution** and **Dynamic Resolution**.
- GBA and GB/GBC games run on the mGBA core, with an optional **Texture Filter**.
- **Layer Depth** (Experimental): the game's layers, or a DS game's 3D scene, spread out in depth for each eye. Set it per game.
- **Second Screen**: GBA games that gba-ds supports get a Secondary Screen of their own, and Pokémon games get [PokeDaisy](https://gitlab.com/pokedaisy/pokedaisy)'s companion pages. If a game supports both, you can choose either.
- **Console** section in the VR menu: **Console Mode**, **Close Lid** and **Microphone Blow** for DS games, which can use your microphone. **X** and **Y** are Auto Fire A and Auto Fire B in GBA and GB/GBC games.
- Save states, autosave, **Undo Load**, **Load Anyway** and **Import Save** work as for 3DS games. Each game keeps its saves, states and cheats in a folder of its own.
- Cheats for DS, GBA and GB/GBC games, downloaded from libretro-database and my ds-gba-game-fixes.
- DS widescreen hacks: TWiLight Menu++'s widescreen hacks install from the **Mods** tab.

### Kid Icarus: Uprising – Angel's Aim

- **Power Menu**: place it over your **Free Hand**, the health bar, the middle or the score, with its own opacity.
- The HUD is redesigned and fixed, with **HUD Opacity** for the health bar and score.
- **Character Portraits**: the talk's portraits and illustrations beside the subtitles, linked to them or placed on their own.
- **Markers**: the markers over enemies are smaller and sit just above them. Change their size, or turn them off.
- **R3** switches between **First Person** and **Third Person** in battles, with a short fade.
- **60 FPS** (Experimental), based on UprisingHack's frame rate changes: on by default on PC, off on the Steam Frame. On the Frame, keep it off unless you play at 1x or 2x **Internal Resolution**.
- **Cutscenes** fill the view and follow the game's camera.
- **Bottom Screen**: **Persistent** is now called **In View**.
- In first person, the streaks and grid around the camera in air and land battles are no longer drawn.
- New defaults for every Angel's Aim setting, in both the European and USA versions. Your Angel's Aim settings are reset to them once, the first time you start the game after updating.

### Emulator-Wide Improvements

- New **Games** tab in the VR menu, with covers. **Download Game Covers** is off by default; Azahar VR asks once when new games are added.
- The games list has a **System** column and filter chips.
- **Screen Layout** and **Screen Curve** can be set per game.
- New **Screen Gap**: the space between linked screens.
- **Controls** is in three sections: **Buttons**, **Pointing** and **Motion**.
- Texture packs now show when an update is available. **Delete** also removes packs you installed yourself.
- Faster texture conversion: **Optimize for Frame**, which converts a pack's PNGs to ASTC, uses more cores while no game is running.
- Azahar VR checks GitHub once at start for a newer release, and asks whether to **Open GitHub**.

#### PC

- Started without VR, Azahar VR opens in a window. The **VR** button in the status bar starts it again in your headset, and says why if VR can't start.
- With Touch, Index or Vive controllers, Steam Frame controllers are no longer drawn in your hands.
- Windows: the menus are larger when Windows itself is at 100% scaling.

#### Fixes

- Windows: games no longer close to the desktop at start with Virtual Desktop and other OpenXR runtimes besides SteamVR.
- Windows: Azahar VR no longer closes at start when installed in a folder with letters outside your Windows language.
- Turning off **Touch Screen Input** no longer hides the 3DS's reticle.
- Kid Icarus: Uprising: no faint square behind the talk's portraits with the HD texture pack.

### Known

- Kid Icarus: Uprising: some letters can be missing from the subtitles and the results screen.
- Kid Icarus: Uprising: a translucent band can show in some air battles.
- PC, streaming to a Steam Frame from SteamVR: SteamVR uses foveated streaming. If you notice blur, change **Foveated Encoded Video Size** and **Preferred Foveated Sharpness** in SteamVR's **Streaming** settings.

## 1.3.0 (November 2026)

Azahar for Frame is now **Azahar VR**: the same app, now also for Windows and Linux PCs with SteamVR. On the Steam Frame it is still called Azahar for Frame. The repository is now `simplysanatori/AzaharVR`; old links redirect.

### Kid Icarus: Uprising: Angel's Aim

- New Immersive Mode **Full (6DoF): Kid Icarus: Uprising / Angel's Aim**, recommended for the game.
- New **Turning** options: **Smooth** and **Snap** (steps of 30°, 45°, 60° and 90°).
- New camera views: **First Person** and **Third Person**, with **Pit Opacity**.
- New **Bottom Screen** placement: **Off**, **Persistent** and **Wrist**.
- You can now change the **Reticle Size**.
- **Trigger Layout** on the **Controls** tab, with **Aiming** on:
  - **Fire and Power**: your aiming hand's trigger only fires. The other trigger uses your power, and the bumpers pick it.
  - **Original**: both triggers fire and also press the game's own buttons.
- Every Angel's Aim option is also under **Mods** > **Angel's Aim**, in groups. They show only while Kid Icarus: Uprising is running.
- Angel's Aim now supports the European version (Rev 0) and the USA version (Rev 1).

### Azahar VR for PC (New)

- Azahar VR is Azahar for Frame on a PC. It has the same in-game menu, immersive modes, **Mods** tab, texture packs and cheats, through SteamVR.
- **Windows** (64-bit).
- **Linux** (x86-64): untested. Bug reports are welcome.
- Live switching between Flat and VR.
- **Mods** and texture packs download and install as on the Frame.

#### What You Need (Windows)

- SteamVR.
- [7-Zip](https://www.7-zip.org), for some mod archives. Windows' own tar handles zip, 7z and most RAR files.

### Emulator-Wide Improvements

- New **HUD Spacing: Horizontal** and **HUD Spacing: Vertical** (Experimental), in the Full modes: lower brings the game's HUD in from the edges, closer into view; higher spreads it out. 100% is the game's own. Mario Kart 7's race HUD comes into view with it.
- New Bottom Screen and Stats placement on your wrist: **Wrist Side**, **Back** or **Inside**.
- Improved **Black Frame Insertion**. Reminder: it only works at 120 Hz.
- Improved **Dynamic Resolution**: it remembers a separate level for when Black Frame Insertion is on, because of its extra processing and different performance.
- Logs keep the last 8 runs (`azahar_log.old.txt`, then `.old2` to `.old8`).

#### Fixes

- After loading a save state, a game with mods reads its files from the running game again.
- A texture from a pack no longer shows up on a different surface.
- In packs that skip mipmap levels, a later level no longer hides the game's own.
- **Per-Game** settings keep their saved values after a game is started with other settings for a single run.
- **Full (6DoF): Other Games** keeps its view after the in-game menu saves.

### Known

- Kid Icarus: Uprising: **Third Person** still shows a controller in your free hand.
- PC: folders with characters outside English in their names aren't supported yet.
- PC, streaming to a Steam Frame from SteamVR: a reminder that SteamVR uses foveated streaming. If it bothers you or you notice issues, change **Foveated Encoded Video Size** and **Preferred Foveated Sharpness** in SteamVR's **Streaming** settings to improve the experience.

## 1.2.1 (November 2026)

- Fixed a crash when starting a game that has save states from an earlier version. In 1.2.0, such a game closed as soon as it started.

## 1.2.0 (November 2026)

The biggest update yet, and maybe the biggest there will ever be.

A Mods tab, controls you can edit for any controller, mouse and pointer controls, screens you can detach, a keyboard in the headset, autosave and crash protection.

### What's Different From 1.1

- A complete redesign of every in-game menu, with **Per-Game** and **Global** settings and a new **Position** tab.
- **Settings** is in three sections: **General**, **Graphics** and **Immersive**.
- **Homebrew** is new: download 3DS homebrew directly from within the app.
- Fast Forward's audio is fixed: it keeps its normal pitch. New **Fast Forward Audio** options: **Sped Up**, **Normal Pitch**, **Normal Speed (Experimental)** and **Muted**, on the VR **Settings** tab and in **Configure > Audio**, for one game or all.
- **Preload Custom Textures** is off by default, and turning it on now asks first.
- Azahar now runs under a memory limit. If a texture pack fills too much memory, memory leaks or anything else goes wrong, Azahar closes itself rather than freezing the Frame or crashing the headset.

### Mods tab

- New **Mods** tab in the VR menu, with **Cheats**, **Mods** and **Textures**.
- **Cheats**: **Download** fetches the game's cheats from Sharkive and from my own repository.
- Cheats, patches, mods and textures known to work on Azahar for Frame show a **Verified** chip after their name. My own picks show a check-mark badge instead, and are listed first, then the verified ones, then the most downloaded.
- Cheats made for a different version of the game show which version. The version is the one the game itself shows, so Mario Kart 7 Ver. 1.2 and Fire Emblem Echoes 1.1 are no longer mistaken for other versions. A version that can't be read shows as **Update Installed** or the cartridge's revision.
- Cheats, mods and texture packs from outside sources link to their author's page, for credit.
- **Mods**: **Install Mods** lists mods for the game and downloads them straight from their authors' pages on GitHub, GameBanana, MEGA or Google Drive.
- Each mod shows its author, version, downloads and date on one line.
- When two mods conflict, you choose which one to use.
- Texture packs have their own section in the VR menu. **Download Packs** downloads packs from their original sources, all within the app.
- **CTGP-7**: with Mario Kart 7 open, the **Mods** tab has a **CTGP-7** section with **Install**. It first checks that your Mario Kart 7 has its version 1.2 update and save data, and tells you what is missing. Then it downloads CTGP-7's own offline installer from its official GameBanana page, checks it, installs your Mario Kart 7 as a title if needed and runs the installer for you. Installing CTGP-7 takes about 5 minutes to complete. Afterwards the section has **Launch** and **Uninstall**, and lists the mods that require CTGP-7 to run. Nothing of CTGP-7 comes with Azahar for Frame: it is downloaded only from that official source and is not redistributed. CTGP-7 is made by PabloMK7 and the CTGP-7 team.

### Texture packs

- Several packs can be on at once, like Modern Pokemon Sprites on top of 5X Redrawn UI in Pokémon X and Y. I put the parts of every pack that's on in one list, **Enabled Textures**. When two change the same texture, the higher one wins, and **Move Up** and **Move Down** set the order. A pack made to go on top of another goes above it by itself.
- **Customize** on a pack turns its parts on or off, such as characters or backgrounds. When two parts change the same texture, the one higher in the priority order wins.
- Packs that come in variants install as one pack. You pick the variant on its **Customize** page.
- **Optimize for Frame** converts a PNG pack to ASTC, which the Frame's GPU reads as it is. It is now on a pack's **Customize** page in the headset too.
- The converter is built in (C++), so it needs no compiler. It uses Arm's astcenc.
- **Remove Original** deletes the PNG pack once the optimized copy is in use.
- A PNG pack over 1 GB suggests **Optimize for Frame** once.
- In Flat, **Customize Texture Pack...** is in the game list's right-click menu, with the game's packs and their order at the top.

### Crash protection

- Azahar now runs under a memory limit. A texture pack that fills memory closes Azahar rather than freezing the headset. After an unexpected shutdown, the next start says **Azahar Ran Out of Memory**.
- **Running Low on Memory** shows how many GB Azahar uses of its limit. Near the limit, the game pauses and offers **Turn Off Custom Textures**, **Resume** or **Stop Game**.
- Turning on **Preload Custom Textures** asks first, with the pack's size, the memory in use and Azahar's limit. A pack too large for **Preload Custom Textures** loads as you play instead.
- Holding **Menu** or **View** for 3 seconds stops a game that takes too long to start.

### Save states

- The first time you use save states, a message reminds you once that they are not a replacement for saving in the game.
- Newer versions of Azahar won't load a save state made in an earlier version. I want to leave that choice to you, so **Load Anyway** still loads one. It backs up the game's save data first. If the game then closes unexpectedly, the next start offers **Restore Save Data**.
- **Restore** backs up your current save data first, so newer progress is never lost.
- **Undo Load** takes back a load from a slot or an autosave, until the game closes.
- A save state that can't be read stops the game with a message, rather than crashing.
- If a save state or Quick Save can't be written, a message says it could not be saved. The game keeps running, and the slot keeps the state it had.
- Quick Save and the slots pause the game for the moment the state is copied (about 0.1 to 0.3 seconds), not while it is compressed and written. They need a third of the memory they did before.

### Autosave

- **Autosave** makes save states while you play. It is off by default. Turn it on in **Settings** > **General**.
- It saves every 5 minutes, when you open the menu and when you close the game. Each game keeps its newest 3. Both can be set per game.
- **Load State** has an **Autosave** card with the newest one, and a list of the others.
- "Autosaved" shows above the Primary Screen, or as a short message when that corner is out of view.
- The autosave made when you open the menu has a spot of its own. It doesn't count toward the newest 3, so opening the menu never removes an older autosave.
- An autosave pauses the game for about 0.2 to 0.5 seconds.
- Autosaves wait while memory is nearly full, because writing one needs about 300 MB more for a moment in a big game.
- In Azahar's window, autosaves are at the end of **Emulation > Load State**. The settings are in **Emulation > Configure > General** and in a game's **Properties**.

### Settings

- **Settings**, **Controls** and **Position** have a **Global | Per-Game** switch at the top right. The menu opens on **Per-Game** while a game runs. Choose **Global** to change every game.
- Pointing at **Per-Game** while it is picked shows how many values on the tab are set for this game, for example "2 Per-Game Values Set".
- **Use Global Values for All**, in the **⋮** menu next to the switch, puts the tab back on the global values.
- **Internal Resolution** starts at **4x**, as tested on the Frame. In previous versions it was **Auto**, which follows Azahar's window, so games drew at 1x in the headset (3x in the Full modes).
- **Bottom Screen Reticle**, **Reticle Speed**, **At Edge**, **Touchpad** and **Motion Controls** can be set per game. Kid Icarus: Uprising starts with **Bottom Screen Reticle** on **Headset** and **Motion Controls** off, or with Angel's Aim when its mod is installed.

### Crash reports

- If Azahar closed unexpectedly, the next start says so, with the reason and the game that was running.
- A **What Were You Doing?** prompt lets you add a note, typed on the VR keyboard.
- **See What's Sent** shows the whole report. **Save Report** saves it as a zip you can attach to a GitHub issue. **Send Report** sends it straight to me, so I'm notified and can work on it right away.
- Nothing is sent unless you tap **Send Report**, and then only that one report. It goes through Sentry, which I've set not to store IP addresses. Your user name and home folder are removed. The log can include the names and folders of your games.
- **Report a Problem** sends any other problem the same way. It is in **Settings** > **General** > **Help** in VR, and under **Help** in Azahar's window, next to **About Azahar for Frame**.

### Homebrew

- The new **Homebrew** tab builds Pokémon Emerald 3DS from your own Pokémon Emerald ROM, dumped from a cartridge you own, and lets you play it.
- **Check for Updates** looks for a new release when you ask.
- If a newer Emerald 3DS release changes how its data is built so that Azahar for Frame can't build it itself, it asks first. **Build With Emerald 3DS's Builder** then runs the release's own builder in a protected sandbox that can only read your ROM and write its own folder. It remembers a yes for that version; Not Now asks again next time.

### Controls

- **Edit Controls** shows a New 3DS XL wire diagram.
- Multiple gamepad, keyboard and mouse support. For example, use the left Frame controller and a mouse as a pointer in a game.
- **Bottom Screen Reticle**: a controller or your head aims at the Secondary Screen, for games that aim with the touch screen. That controller shows no beam while it aims.
- **Aim Only While Pressed** keeps the reticle in the middle of the screen until the trigger is pressed. **Right Stick Moves Touch** lets the right stick move the touch point too, instead of being the C-Stick, for more control in games with varied controls.

### Angel's Aim (Alpha)

- Angel's Aim brings Kid Icarus: Uprising into VR with Darkshade's [C-Stick & Gyro mod](https://gbatemp.net/threads/kid-icarus-uprising-c-stick-gyro-patch.685775/). **Aiming**, on the **Controls** tab, is **Direct Aim**, which puts the reticle where your weapon points, or **Gyro Aim**, which moves it as you turn your hand. The game starts on **Direct Aim** once the mod is installed.
- Pit's equipped weapon is in your hand, held the way Pit holds it, with his fist on the controller's handle. **Weapon Opacity**, **Weapon Size** and **Weapon Scale** can change how it looks. Blades, staffs, bows and cannons aim along the weapon as Pit holds it, so a blade aims a little above the controller's line. A cannon aims along its barrel, which Pit holds about 36° inward of the controller's line, and the laser, the muzzle flash and the projectiles leave its mouth. (I hand-tuned these angles. Some are tricky, so please report any that feel off.) Clubs aim along your hand from the front of Pit's fist, and claws, palms, arms and orbitars along your hand. The weapon, its flash and its shots take a texture pack's textures, from PNG packs and from packs optimized for the Frame (KTX, ASTC).
- Each shot shows a flash at the weapon's tip (**Muzzle Flash**, with **Muzzle Flash Size**), and your shots fly from the weapon (for some weapons) into the screen (**Projectiles**, with their opacity, size and speed). Each shot gives haptic feedback to the controller (**Recoil**).
- With **Direct Aim**: **Laser Sight**, **Keep Reticle on Screen**, **Grip Frees Aim** (**Hold** or **Toggle**), **Turn Zone From**, **Turn Zone**, **Horizontal Turn Speed**, **Vertical Turn Speed**, and **Check Aim**, which shows targets one at a time so you can check your aim.
- The first time you turn **Aiming** on, **Angel's Aim Is On** lists what is on.
- Turning at the screen's edge keeps working after you use the C-Stick. Before, it stopped until you left the battle.
- Kid Icarus: Uprising starts on the settings I play with (see [Angel's Aim](https://github.com/simplysanatori/3ds-game-fixes/blob/main/docs/angels-aim.md)).
- The **Angel's Aim** segment on the **Mods** tab shows the mod it needs and the suggested texture packs, with **Report an Issue** and **Send Report**.

### Mouse and Pointer Controls

- **Secondary Screen**: the mouse touches and drags on the Secondary Screen, for games that aim with the touch screen, such as Kid Icarus: Uprising.
- **Pointer**: a 3D pointer for the menu and screens, adapted from [Frametop](https://github.com/Frametop/frametop), so you can use the app outside a game.
- Hold left and right click for 3 seconds to switch modes.
- Middle click opens the VR menu.

### Screens

- **Detach Screens**: Off, Secondary or Both. Detached screens keep their place per game.
- **Touchpad**: a gamepad's touchpad works as the Secondary Screen.
- Screens are named by slot: **Hide Bottom Screen** is now **Hide Secondary Screen** and **Mouse Mode**'s **Bottom Screen** is now **Secondary Screen**.

### Virtual keyboard

- A virtual keyboard opens in the headset when a game asks for text. Thanks to [NicholasDavis5](https://github.com/NicholasDavis5) for reporting it ([#1](https://github.com/simplysanatori/AzaharFrame/issues/1)).
- When a game asks for a Mii, one is picked automatically.

### Immersive View upgrades

- **Detect Game FOV** reads the game camera's field of view, so cutscenes, zooms and widescreen mods stay correct. I gave it three choices: **Always** follows the camera while you play, **Once** measures it once and saves it for that game, and **Off** uses the Immersive Game FOV you set. You can change it in the VR menu or in Azahar's settings.
- New presets for Super Mario 3D Land, Mario Kart 7, Ocarina of Time 3D and Majora's Mask 3D, tuned for the Frame's wider field of view compared with Quest headsets. They are the settings I found most comfortable: resolution, texture filter, 3D Depth, Horizontal Scale, Vertical Scale, Render Margin and where the screen sits. Mario Kart 7's also sets **World Scale** (10%) and the Full modes' **3D Depth** (85%).
- The immersive screen now has the game's own shape. At 0% you see exactly the game's picture, and **Render Margin** (with **Stretch**) adds a margin around it. Before, the game drew a quarter more up and down than across, so a 5:3 game came out as 4:3 and full-screen pictures such as Ocarina of Time 3D's item screen were stretched. When a game zooms in to aim, the screen keeps its size and shape.
- **Screen Shape** has a new **Automatic** choice. I made it follow the shape the game's camera draws with, 4:3, 3:2, 5:3, 16:10, 16:9 or 21:9, so a mod or cheat that changes the picture's shape looks right without setting it yourself. It's the default now.
- Faraway scenery doubles less in Ocarina of Time 3D and Majora's Mask 3D. At 3D Depth 30, Ocarina of Time 3D put distant scenery further apart than your eyes. In **Full (6DoF): Ocarina of Time, Majora's Mask** I now limit the 3D to the deepest that still lines up, worked out from the screen's size and distance and your IPD, and it follows them as you change them. When the limit applies, the 3D Depth message says so, for example **3D Depth: 30% (Limited to 8%)**.
- In the same mode, the game's own menu screens, such as Ocarina of Time 3D's item screen, show at the game's own size, without Render Margin's border of the paused world around them. The margin comes back as you return to the game.
- Both eyes now always see the same moment of the game.
- In the Full modes the Primary screen is now drawn together with the controllers, in step with your head, which reduces doubling on fast head turns. The normal and wide views keep the screen as it was. **Primary Screen as Panel** (Experimental) brings back the separate panel, for one game or for all.
- New **Black Frame Insertion** (Experimental): each game picture shows only once, for a clearer, more solid picture when you turn your head, but it may flicker or double in demanding scenes. The screen is dimmer. Games that run under 60 fps show as before, and a game's pause and the VR menu keep the same brightness. There are two rows, both off by default: in **Settings > Immersive** for the Full modes (there the Primary screen is then a panel), and in **Settings > Graphics** for the Off and Wide modes, where only the top screen flashes, while it's the Primary screen. Under either row, **Match Bottom Screen Brightness** (off by default) dims the bottom screen to match. You can set each for one game or for all, in the VR menu or in Azahar's settings.
- Black Frame Insertion was renamed from Motion Clarity, its name in the 1.2.0 test versions.
- SteamVR's recentre and the right stick hold keep the immersive screen's size and distance.
- Immersive mode recentres on where you face each time it resumes after the menu or the Secondary Screen, so the character stays in the middle after you change settings such as the resolution.
- Render Margin no longer cuts off Ocarina of Time 3D's world at the edge of the game's own picture, or repeats the last frame in Majora's Mask 3D.
- Kid Icarus: Uprising starts in the normal view: its aiming does not work with a head-turned camera. Its preset sets only the graphics and where the screen sits. You can still turn Immersive Mode on for it.
- Super Mario 3D Land now has proper stereoscopic 3D in immersive view.
- I replaced **Narrow Screen** with **Horizontal Scale** and added **Vertical Scale**. Each goes from -100% to +100% in 5% steps, so the immersive screen can be larger than the picture as well as smaller, and both start at +40%. In VR, hold the immersive screen with both grips and press D-pad right or left for wider or narrower, up or down for taller or shorter.
- **Wider View** is now called **Render Margin**, and it has two rows, **Render Margin: Horizontal** and **Render Margin: Vertical**, so the margin left and right can differ from the one above and below. It applies only with **Scale Mode** on **Stretch**, where the screen grows outward and the game's own picture and HUD stay where they are, and the rows show only there. **Field of View**, the default, uses Horizontal Scale and Vertical Scale alone, so a game's old Wider View value no longer applies unless you pick **Stretch**.
- With **Field of View**, the default +40% both ways draws 1.4 times the game's view, as the 1.4x Render Margin did before; 0% is exactly the game's own picture. With **Stretch**, +40% stretches the picture that much larger.
- With **Scale Mode** at **Field of View**, a screen smaller than the game's own picture now crops its edges instead of squeezing the picture, so the world keeps its shape. **Stretch** still squeezes it, HUD included.
- New **Fill View** button under Scale Mode: one press sets this game's screen size and **Horizontal Scale** so the screen fills about three quarters of your view across: Horizontal Scale +50% (less when the game's camera is already wide), then the size makes the width fit. **Vertical Scale** stays as you have it. It is a one-time set: change the size and scales from there as usual. If your Vertical Scale goes past the limits below, the label says **May Warp**.
- I limited the scales so the world does not warp: in **Field of View** the game draws at most 1.6 times its own view, and in **Stretch** one direction is stretched at most 1.5 times as much as the other. A scale that goes past that says **May Warp** on its row.
- In the Full modes, hold the immersive screen with a grip and press D-pad up or down: with **Field of View** this changes **3D Depth**, one step per press, with a message such as **3D Depth: 80%**; with **Stretch** it changes **Render Margin** on both axes. One grip with D-pad left or right still nudges the screen, and both grips with the D-pad still change **Horizontal Scale** and **Vertical Scale**: once both grips are down they stay on the scales until you let go of both, a diagonal changes both, an end says so (**Vertical Scale: +100% (Max)**), and a press with no grip holding the screen shows **Hold the Screen First**.
- New **World Scale** (10% to 400%, 100% by default) for the Full modes: how big the game world feels, below 100% like a diorama. Hold the screen with a grip and push the stick up or down to change it; the screen moves farther or nearer and keeps its size in your view. It replaces **Depth Factor Multiplier**, and your head moves the game camera as far as the 3D shows.
- New **Follow Screen Size** (on by default) for the Full modes: when you make the screen bigger or smaller with the stick, the world grows or shrinks with it. Off keeps the world's size, and a bigger screen then moves nearer. Resizing shows the size (**Screen Size: 137%**); on release it adds **World Scale Follows** when Follow Screen Size is on, and **May Feel Locked** when the screen is so big that head turns barely turn the game's camera.
- New **Dynamic Resolution** (**Settings** > **Graphics** in VR, off by default, for every game): when the GPU cannot keep up, it lowers the resolution one step at a time, and raises it again once the GPU can. It never goes below your **Internal Resolution**, so it only has room in the immersive modes, which draw up to two steps above it.
- **Natural 3D**: the game's two eyes now follow your IPD as the headset measures it, so turning the IPD dial during play takes effect at once. Before, **Full (6DoF): Other Games** always used 65 mm. The last IPD read is kept for the next start, and only if none was ever read does a message ask you to turn the IPD dial.

### Smaller changes

- New **Accurate Image Copies** (**Settings** > **Graphics**, **Automatic** by default) fixes flickering, shimmering or glow glitches in some games, such as the glow in Fire Emblem Echoes and Fates at higher resolutions. **On** fixes more, but puts substantial stress on the GPU; **Off** is the same as previous versions.
- The 3DS microphone works through the Frame's microphone, with Azahar's microphone input on **Auto**.
- While a game waits for its shaders, a small **Preparing Shaders** badge with a progress ring shows in the top-right corner of the main screen, or at the top right of what you see in immersive view.
- In VR, Azahar's window has a **FLAT** button on its status bar.
- In VR and Game Mode, the game list's **Open** entries, **File** > **Open Azahar Folder** and **Open Log Folder** now open Azahar's own file dialog, where the desktop file manager never showed. It lists files with size and date, and can rename, delete and make folders.
- Messages in the headset stay for 5 seconds.
- A controller you hold up in front of a screen or menu now shows in front of it, and so does a weapon in your hand. Before, the screens always covered them. **Controllers in Front of Screen**, under **Show Controllers** on the VR **Settings** tab and in **Configure**, chooses the screens: **Off**, **Primary**, **Secondary** or **Both**.
- Controllers and the weapon in your hand no longer blink when you turn your head, and look sharper.
- **Show Controllers** and **Controllers in Front of Screen** can be set per game.
- The bundled 7-Zip is now 26.06 and LibreSSL 4.4.1. Downloads stop when they grow well past their expected size.

### Bug fixes

- Fixed custom textures showing black or as garbage when a **Texture Filter** is on (Bicubic and the others). A replaced texture is shown as the pack made it, with no filter on top. A pack that keeps its mipmaps but has no files for them no longer shows garbage at a distance.
- Fixed a crash right after loading some save states, seen in Kid Icarus: Uprising.
- Fixed memory growing with every save state until the game was closed.
- Fixed a freeze when switching between VR and Flat.
- Fixed Azahar's menus no longer responding after some messages in VR.
- Fixed a crash when loading a save state after a long pause with the microphone in use.
- Fixed a crash when starting a game with a downloaded texture pack that has no options, such as 5X Redrawn UI HD in Pokémon X and Y.
- A game's **Properties** no longer shows a stray Turbo Speed Limit label.
- From Azahar: a freeze when a controller connects or disconnects, signature checks for encrypted content, keyboard navigation, pop-ups on screens with a different DPI, the default hotkeys and a local wireless fix.

## 1.1.1 (November 2026)

Sharper screens at high resolution, the game list on the controller, 3D depth per game, better stats placement and head motion controls.

- At 5x resolution and above, the screens are sharp edge to edge. Valve's foveation layer lowered the detail away from where you looked; Azahar for Frame now turns it off.
- The game list works with the controller, in VR and in Flat. The D-pad or the left stick moves through the games, and **A** pressed twice quickly starts the one you're on.
- Double clicks with the beam are reliable.
- **3D Depth** is on the in-game menu's **Settings** tab, from 0% to 100%, for every game or just this one. It changes the 3D at once.
- The stats appear in front of you and stay there, never behind a screen. Grip them to move them; the stick sets their distance and size.
- **Stats Position** can put the stats on your left wrist instead. Turn your wrist toward your face to see them.
- **Motion Controls** can use the headset: turn and tilt your head to aim.

## 1.1.0 (November 2026)

A new in-game menu, curved screens, a side-by-side layout and live controls for immersive mode.

### The in-game menu

- Holding **Menu** opens a new menu with five tabs: Main, Position, Stats, Controls and Settings. It follows CitraVR's layout, in the style of Android XR.
- **Main**: Continue, Quick Save, Quick Load, Save State and Load State (10 slots, with the time each was saved), Screenshot, Restart, Switch to Flat and Close Game.
- **Position**: Reset Position, Swap Screens, Hide Bottom Screen, Screen Shape, Screen Layout, Screen Curve and Immersive Offset.
- **Stats**: the frame rates and frame times from just before the pause.
- **Controls**: the controller diagram, in game and for Azahar's window.
- **Settings**: the VR settings, for every game or just this one. Rest the beam on a setting to see what it does.
- **Azahar's Window** shows Azahar's own window over the game, for everything else. **B** goes back to the menu.

### The screens

- **Screen Curve**: the main screen can bend toward you like a curved monitor, from Off to 90° in 15° steps. The smaller screen stays flat, and touch still lands where the beam points.
- Hold the screens with a grip and press D-pad up or down to change the curve. D-pad left or right still nudges them. To move them up or down, move your hand.
- **Screen Layout**: **Side by Side** puts the smaller screen to the right of the main one, facing you. **Stacked** keeps it below. Hold the left stick click for 1 second to switch.
- In Flat, the same hold cycles **Large Screen**, **Side by Side** and **Default**. So does a grip held with D-pad left or right.

### Immersive mode

- **Wider View** now has steps per game: Off, 1.1x, 1.2x, 1.3x and 1.4x. It shows more of the game around the edges.
- Hold the immersive screen with a grip and press D-pad up or down to change it as you play. The screen grows with the view, so the picture keeps its scale.
- D-pad left or right still shifts the screen for your lenses. To raise or lower it, move your hand.
- **Squeeze Width** is now **Narrow Screen**, with a new 30% step.

### Controls

- Holding the right stick click for 1 second is the one reset. It puts the screens back and, in immersive mode, re-centres the view.
- Quick Load needs the left bumper held for half a second, so a brush of the bumper never loads.
- Grabbing the screens shows a short hint of what the D-pad and stick do.

### Fixed

- In Flat, dialogs such as Configure opened squeezed, with OK and Cancel off the bottom of the screen. They now fill the big screen and scroll.

## 1.0.0 (November 2026)

The first release of Azahar for Frame: Nintendo 3DS games in VR, running natively on the Valve Steam Frame. It is the Azahar emulator with the VR modes of amwatson's CitraVR.

### Compared with CitraVR through Lepton and similar forks

- It runs natively on the Frame. There is no Android layer, APK or adb.
- It starts in under a second.
- Far less work per frame. In Ocarina of Time 3D at 120 Hz with a 4K texture pack: 0.6 ms of CPU and 1.5 ms of GPU time, against 4.8 ms and 2.7 ms.
- Less work for the chip means better battery life.
- Texture packs load as ASTC with no stutter. CitraVR loads PNGs and stalls while it decodes them.

### The emulator on the Frame

- A native OpenXR app in the Frame's SteamVR, at 120 Hz, or 90 Hz if you prefer.
- The release brings its own Qt and libraries. It runs on SteamOS Stable, Beta and Preview.
- Play in VR on 3D screens, in immersive VR with head tracking, or flat on SteamVR's big screen.
- Settings, saves, keys and shader caches are in one folder, `~/.local/share/AzaharFrame`.

### The screens

- Grip a screen to move both. The stick of that hand moves them nearer or farther, and makes them bigger or smaller, up to 3 times: big enough to fill the whole view.
- While you hold them, the D-pad nudges them half a degree at a time, for a big screen with an edge just out of view.
- Tap the right stick click to swap the screens. Hold it for a second to put them back.
- Tap the left stick click to hide or show the other screen.
- **Hide Bottom Screen**, per game, for games that do not need it. Both bumpers and View bring it back.
- **Screen Shape**, per game: 5:3, 16:9, 21:9, 4:3, 3:2 or 16:10, for mods and cheats that change the game's aspect. A change shows at once.
- **Background**: black, or passthrough to see the room. The in-game menu has a button for it.

### Immersive mode

- Grip the immersive screen and move your hand to raise or lower it. The stick of that hand moves it nearer or farther, and makes it bigger or smaller.
- The screen position is remembered for each game.
- SteamVR's recentre (hold the Steam button) also re-centres the immersive view.
- The default size keeps the HUD within the clear centre of the lenses. You can make the screen up to 2.5 times bigger.
- While you hold it, the D-pad shifts it half a degree at a time. **Immersive Offset** is global, since it corrects for small differences in each user's IPD.
- **Wider View**, per game, shows more of the game around a bigger screen.
- **Squeeze Width**, per game, makes the screen 10 or 20% narrower, to bring HUD elements at the sides into view.
  - In future updates I may extend this, or add game-specific cheats or mods that move the HUD.
- **Immersive Game FOV**, per game, for mods that change the game's field of view. A change shows at once.
- Mario Kart 7, Super Mario 3D Land and Asphalt 3D start in Full (6DoF) mode, set up for each game.

### Controls

- The Steam Frame controllers, with the real D-pad.
- The face buttons go by position, as on a 3DS. **Face Buttons** switches them to by label.
- A trigger aimed at the bottom screen is a touch. Anywhere else it is ZL or ZR. Each hand decides on its own.
- Hold View, then the right bumper, to Quick Save. Hold View, then the left bumper, to Quick Load.
- Hold View, then pull the right trigger, to turn Fast Forward on or off. "Fast Forward" or "Normal Speed" shows for 2 seconds.
- Hold Menu for a second to open the in-game menu: Azahar's window over the paused game. It has Quick Save, Quick Load and Passthrough buttons.
- Hold View for 1.5 seconds to stop the game.
- The right controller is the 3DS's gyroscope, for games that aim by moving the 3DS.
- A **Controls** panel shows both controllers, with a line from each button to what it does. It has a page for the game and one for Azahar's window.
- A **Stats** panel shows the frame rate, the emulation speed and the frame times.
- The Frame controllers show in your hands, with soft beams that fade when you put them down.
- The layout is a controls profile in Azahar's window, so you can change it.

### VR and Flat

- Press both bumpers, View and Menu to switch between VR and a flat window. The game keeps running.
- In Flat, Azahar's window sits on SteamVR's big screen, the theatre. It stays there when you close the dashboard.
- In Flat the controllers work as in VR, with the same holds and combos. A tap of View or Menu is still Select or Start.
- In Flat the window is 16:9, so it fills the big screen with no bars at the sides.
- In Flat, hold Menu for a second to open the Flat menu: the game pauses and the window leaves Fullscreen with its menu bar, so the pointer reaches Azahar's menus and settings. Hold Menu again, press B or select Emulation > Continue to go back.
- In Flat the stick clicks change the window's layout. Tap the right one to swap the screens and the left one to show only one screen. Hold the right one to go back to Large Screen, one big screen and one small, which is where Flat starts. VR keeps your own layout.
- The next start uses the mode you used last.

### Texture packs

- **Optimize Texture Pack for Frame** in the game list converts a PNG pack to ASTC, so it loads with no stutter.
- **Use Original Texture Pack** switches it back to how it was before.
- Packs that ship DDS or KTX files keep their own mip levels.

### Install

- An installer that adds the library entry with its art, names the SteamVR dock entry, and sets SteamVR to 120 Hz with no motion smoothing. It sets them again at every launch.
- `install.sh --dry-run` shows what it would do first.
- Installing again updates the same entry. Your settings, saves and keys stay.
- It installs and updates through Frametanium and FrameDrop too.
- An uninstaller, with `--purge` for your data.

### From Azahar and CitraVR

- The emulation, the game list and the settings are Azahar 2127.0-alpha4's, and the 3D screens and immersive modes are CitraVR's. Thanks to the Azahar team and amwatson.

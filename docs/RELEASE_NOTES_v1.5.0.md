# Azahar VR 1.5.0

Quest and XR Elite builds now available.

## Quest and XR Elite

- Standalone APKs with complete functionality: 3DS, DS, GBA and GB/GBC games.
- **Foveated Rendering** support in Immersive Mode, **Low** by default.
- Custom refresh rates: 72, 90 or 120 Hz (90 by default), which can change per game. **Settings** > **Graphics** > **Refresh Rate**.
- **Optimize for Quest** (**Optimize for XR Elite** there) converts a texture pack to ASTC.
- **Angel's Aim** works, with **60 FPS** off by default. Kid Icarus: Uprising starts at 3x, **Medium** foveation and **Dynamic Resolution**.
- Cheats, mods, texture packs and covers download in the app.
- Updates install from the app: **Update** when a new version is out.

## PCVR

- Controller fixes for Quest, XR Elite and Index controllers:
  - Left stick click: Hide or Show Secondary Screen. Held on Quest and XR Elite controllers: Circle Pad or D-pad.
  - Right stick click, held: Swap Screens.
  - In **Angel's Aim**: right stick click switches between First Person and Third Person in a battle, and held opens the in-game menu on **Settings**.
- **Passthrough** also works where the headset's OpenXR runtime has `XR_HTC_passthrough` or `XR_FB_passthrough`.

## Textures

- **Optimize for Frame** is now about 3.5x faster.

## All versions

- Kid Icarus: Uprising runs faster on the Frame and Quest.
- Fixed: in **Angel's Aim**, the reticle stopped in place in the air while the right stick was pushed, even slightly.
- Fixed: **Foveated Rendering** on the Frame at its default **Low** drew **Medium**.
- Fixed: **Layer Depth** drew the maps of some games wrong (third-generation Pokémon games and ROM hacks).

## Known issues (Quest and XR Elite)

- The controllers aren't drawn, only their beams.
- No **Send Report**: use **Save Report**.

## Download

- `azahar-vr-1.5.0-quest.apk`: Meta Quest.
- `azahar-vr-1.5.0-xr-elite.apk`: VIVE XR Elite (untested).
- `azaharframe-1.5.0-linux-arm64.tar.gz`: Azahar for Frame, for `install.sh` and Frametanium.
- `azaharframe-1.5.0-framedrop-linux-arm64.zip` and `azaharframe.framedrop.json`: the same, for FrameDrop.
- `azahar-vr-1.5.0-windows-x86_64.zip`: Azahar VR for Windows.
- `azahar-vr-1.5.0-linux-x86_64.tar.gz`: Azahar VR for Linux (untested).

## Install

**Quest:** turn on [developer mode](https://developers.meta.com/horizon/documentation/native/android/mobile-device-setup/), connect the Quest to your PC by USB and drag `azahar-vr-1.5.0-quest.apk` onto [SideQuest](https://sidequestvr.com/setup-howto). [Meta VR Developer Hub](https://developers.meta.com/horizon/documentation/unity/ts-odh/) and `adb install -r azahar-vr-1.5.0-quest.apk` work too. Start **Azahar VR** from **Unknown Sources**, allow access to all files, and copy your games to `AzaharVR/roms`.

**XR Elite:** turn on USB debugging and run `adb install -r azahar-vr-1.5.0-xr-elite.apk`. The rest is the same.

**Frame:** download the tarball and run `steam-frame/install.sh` from the repository with it as the argument. You can also [install it with FrameDrop](https://framedropvr.com/install?manifest=https%3A%2F%2Fgithub.com%2Fsimplysanatori%2FAzaharVR%2Freleases%2Fdownload%2Fv1.5.0%2Fazaharframe.framedrop.json).

**Windows:** unzip `azahar-vr-1.5.0-windows-x86_64.zip`, start SteamVR, then run `azahar.exe`.

## Reporting Problems

Use **Report a Problem**: in the in-game menu under **Settings** > **General** > **Help**, or under **Help** in Azahar's window. You can also open an issue with what you did, what you expected and what happened, and attach your log:
- Quest and XR Elite: `AzaharVR/log/azahar_log.txt` on the headset.
- Frame: `user/log/azahar_log.txt` from `~/.local/share/AzaharFrame`.
- Windows: `log\azahar_log.txt` from `%APPDATA%\AzaharVR`.

Logs hold the paths of your games, which can include your user name. Read them first.

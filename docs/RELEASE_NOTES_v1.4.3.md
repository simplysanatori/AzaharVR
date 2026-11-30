# Azahar VR 1.4.3

Azahar VR now runs standalone on the Meta Quest, with a VIVE XR Elite build too.

## Meta Quest and VIVE XR Elite

- Standalone APKs: 3DS, DS, GBA and GB/GBC games, with no PC.
- Tested on a Quest 2. The Quest 3, 3S and Pro should work. The XR Elite build is untested.
- **Passthrough** works as the **Background**.
- **Internal Resolution** starts at 2x for 3DS and DS games.
- **Foveated Rendering** in Immersive Mode, **Low** by default.
- Runs at 120 Hz where the headset offers it.
- **Refresh Rate**: 72, 90 or 120 Hz, per game, in **Settings** > **Graphics**.
- **Optimize for Quest** (**Optimize for XR Elite** there) converts a texture pack to ASTC.
- **Angel's Aim** works, with **60 FPS** off by default. On a Quest 2, keep Kid Icarus: Uprising at 2x.
- Cheats, mods, texture packs and covers download in the app.
- Updates install from the app: **Update** when a new version is out.

## Quest, XR Elite and Index controllers (PC too)

- Left stick click: Hide or Show Secondary Screen. Held on Quest and XR Elite controllers: Circle Pad or D-pad.
- Right stick click, held: Swap Screens.
- In **Angel's Aim**: right stick click switches between First Person and Third Person in a battle, and held opens the in-game menu on **Settings**.

## Steam Frame

- Fixed: **Foveated Rendering** at its default **Low** drew **Medium**.
- **Optimize for Frame** is faster.

## Known issues (Quest and XR Elite)

- The controllers aren't drawn, only their beams.
- No **Send Report**: use **Save Report**.

## Download

- `azahar-vr-1.4.3-quest.apk`: Meta Quest.
- `azahar-vr-1.4.3-xr-elite.apk`: VIVE XR Elite (untested).
- `azaharframe-1.4.3-linux-arm64.tar.gz`: Azahar for Frame, for `install.sh` and Frametanium.
- `azaharframe-1.4.3-framedrop-linux-arm64.zip` and `azaharframe.framedrop.json`: the same, for FrameDrop.
- `azahar-vr-1.4.3-windows-x86_64.zip`: Azahar VR for Windows.
- `azahar-vr-1.4.3-linux-x86_64.tar.gz`: Azahar VR for Linux (untested).

## Install

**Quest:** turn on [developer mode](https://developers.meta.com/horizon/documentation/native/android/mobile-device-setup/), connect the Quest to your PC by USB and drag `azahar-vr-1.4.3-quest.apk` onto [SideQuest](https://sidequestvr.com/setup-howto). [Meta VR Developer Hub](https://developers.meta.com/horizon/documentation/unity/ts-odh/) and `adb install -r azahar-vr-1.4.3-quest.apk` work too. Start **Azahar VR** from **Unknown Sources**, allow access to all files, and copy your games to `AzaharVR/roms`.

**XR Elite:** turn on USB debugging and run `adb install -r azahar-vr-1.4.3-xr-elite.apk`. The rest is the same.

**Frame:** download the tarball and run `steam-frame/install.sh` from the repository with it as the argument. You can also [install it with FrameDrop](https://framedropvr.com/install?manifest=https%3A%2F%2Fgithub.com%2Fsimplysanatori%2FAzaharVR%2Freleases%2Fdownload%2Fv1.4.3%2Fazaharframe.framedrop.json).

**Windows:** unzip `azahar-vr-1.4.3-windows-x86_64.zip`, start SteamVR, then run `azahar.exe`.

## Reporting Problems

Use **Report a Problem**: in the in-game menu under **Settings** > **General** > **Help**, or under **Help** in Azahar's window. You can also open an issue with what you did, what you expected and what happened, and attach your log:
- Quest and XR Elite: `AzaharVR/log/azahar_log.txt` on the headset.
- Frame: `user/log/azahar_log.txt` from `~/.local/share/AzaharFrame`.
- Windows: `log\azahar_log.txt` from `%APPDATA%\AzaharVR`.

Logs hold the paths of your games, which can include your user name. Read them first.

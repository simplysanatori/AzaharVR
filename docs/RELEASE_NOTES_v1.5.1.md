# Azahar VR 1.5.1

Additional Secondary Screen placement on the wrist, improved Quest, XR Elite and Index controls, and Kid Icarus: Uprising (Angel's Aim) updates.

## Screens

- **Screen Layout**: **Wrist**.
- Options to change **Secondary Screen Size**, **Secondary Screen Opacity**, **Wrist Angle** and **Arm Position** on the **Position** tab.
- By default in Immersive Mode, the Secondary Screen is on your wrist.
- New option: DS **Primary Screen**: **3D Screen**, which keeps the screen with the 3D picture as the Primary Screen. For example, Dragon Quest IX starts with it on.

## Kid Icarus: Uprising (Angel's Aim)

- The **Bottom Screen HUD** is now visible with **Bottom Screen** on **Off**, with toggles for **Hearts and Intensity**, **Items** and **Treasure Pop-up**.
- Some texture and shader fixes.

## Quest, XR Elite and Index controllers

- Unified controls, closer to the Steam Frame's:
  - **R3**: Swap Screens. **R3** held: Select.
  - **L3**: Hide or Show Secondary Screen.
  - **L3** + **R3**: Screen Layout. Held 1 second: In-Game Menu.
- **Face Buttons**, per game: **By Label**, **By Position** or **Alternate** (B and Y swapped, for games where you hold Y while you move, like Super Mario 3D Land).
- Tooltips name the controllers in use.

## XR Elite

- At first start, no Android permission page opens in VR. Instead, **File Access Is Off** tells you where to allow file access in the headset's settings.

## All versions

- Improved **Dynamic Resolution**.
- Super Mario 3D Land starts with **World Scale** at 40% for stronger 3D (higher World Scale values reduce the 3D effect).
- Fixed: **Dynamic Resolution** climbing to resolutions headsets couldn't hold.
- Fixed: parts of the picture could flash black under heavy GPU load.

## Known issues

- Quest and XR Elite: the controllers aren't drawn, only their beams.
- Quest and XR Elite: no **Send Report**: use **Save Report**.

## Download

- `azahar-vr-1.5.1-quest.apk`: Meta Quest.
- `azahar-vr-1.5.1-xr-elite.apk`: VIVE XR Elite.
- `azaharframe-1.5.1-linux-arm64.tar.gz`: Azahar for Frame, for `install.sh`.
- `azaharframe-1.5.1-framedrop-linux-arm64.zip` and `azaharframe.framedrop.json`: the same, for FrameDrop.
- `azahar-vr-1.5.1-windows-x86_64.zip`: Azahar VR for Windows.
- `azahar-vr-1.5.1-linux-x86_64.tar.gz`: Azahar VR for Linux.

## Install

**Quest:** turn on [developer mode](https://developers.meta.com/horizon/documentation/native/android/mobile-device-setup/), connect the Quest to your PC by USB and drag `azahar-vr-1.5.1-quest.apk` onto [SideQuest](https://sidequestvr.com/setup-howto). [Meta VR Developer Hub](https://developers.meta.com/horizon/documentation/unity/ts-odh/) and `adb install -r azahar-vr-1.5.1-quest.apk` work too. Start **Azahar VR** from **Unknown Sources**, allow access to all files, and copy your games to `AzaharVR/roms`.

**XR Elite:** copy `azahar-vr-1.5.1-xr-elite.apk` to the headset's **Downloads** folder, turn on **Settings** > **Advanced** > **Allow unknown apps**, and open it in **Settings** > **Storage** > **File browser**. Or run `adb install -r azahar-vr-1.5.1-xr-elite.apk` with USB debugging on. Allow file access for **Azahar VR** in the headset's settings, then copy your games to `AzaharVR/roms`.

**Frame:** download the tarball and run `steam-frame/install.sh` from the repository with it as the argument. You can also [install it with FrameDrop](https://framedropvr.com/install?manifest=https%3A%2F%2Fgithub.com%2Fsimplysanatori%2FAzaharVR%2Freleases%2Fdownload%2Fv1.5.1%2Fazaharframe.framedrop.json).

**Windows:** unzip `azahar-vr-1.5.1-windows-x86_64.zip`, start SteamVR, then run `azahar.exe`.

## Reporting Problems

Use **Report a Problem**: in the in-game menu under **Settings** > **General** > **Help**, or under **Help** in Azahar's window. You can also open an issue with what you did, what you expected and what happened, and attach your log:
- Quest and XR Elite: `AzaharVR/log/azahar_log.txt` on the headset.
- Frame: `user/log/azahar_log.txt` from `~/.local/share/AzaharFrame`.
- Windows: `log\azahar_log.txt` from `%APPDATA%\AzaharVR`.

Logs hold the paths of your games, which can include your user name. Read them first.

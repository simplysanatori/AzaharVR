# Azahar VR 1.5.1

The Secondary Screen on your wrist, new Quest, XR Elite and Index controls, and Kid Icarus fixes.

## Screens

- **Screen Layout**: **Wrist** puts the Secondary Screen on your wrist, for any game. **Secondary Screen Size**, **Secondary Screen Opacity**, **Wrist Angle** and **Arm Position** on the **Position** tab.
- In Immersive Mode the Secondary Screen is on your wrist, hidden without a tracked controller.
- DS **Primary Screen**: **3D Screen** keeps the screen with the 3D picture as the Primary Screen. Dragon Quest IX starts with it.

## Kid Icarus: Uprising

- **Bottom Screen HUD** on the **Bottom Screen** page, with **Bottom Screen** on **Off**: **Hearts and Intensity**, **Items** and **Treasure Pop-up**, drawn without the Bottom Screen's background.
- No flight trails across the view in First Person.
- Fixed: the sky going black for a moment at section changes (Chapter 1's first air battle). The game's own sky and clouds are drawn instead.

## Quest, XR Elite and Index controllers

- Stick clicks as on the Steam Frame: right click Swap Screens, held Select. Left click Hide or Show Secondary Screen.
- Both stick clicks: Screen Layout. Held 1 second: In-Game Menu.
- **Face Buttons**, per game: **By Label**, **By Position** or **Alternate** (B and Y swapped). The **Controls** tab's picture follows it.
- Tooltips name the controllers in use.

## XR Elite

- No Android permission page in VR at the first start. **File Access Is Off** says where to allow it.
- The update message says how to install the APK on the headset.

## All versions

- **Dynamic Resolution** steps down when frames repeat, and waits a minute before stepping up again. It also works on Quest and XR Elite.
- Super Mario 3D Land starts with **World Scale** 40%, for stronger 3D.
- Fixed: **Dynamic Resolution** climbing to resolutions the headset couldn't hold.
- Fixed: parts of the picture could flash black under heavy GPU load.

## Known issues

- Quest and XR Elite: the controllers aren't drawn, only their beams.
- Quest and XR Elite: no **Send Report**: use **Save Report**.
- Kid Icarus: Uprising: a faint horizon edge in Chapter 1's second grass gap.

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

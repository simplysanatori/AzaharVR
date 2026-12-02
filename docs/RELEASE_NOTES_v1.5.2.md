# Azahar VR 1.5.2

Gamepad control of Azahar's windows, XR Elite fixes, and triggers as L and R on Quest, XR Elite and Index controllers.

## Quest, XR Elite and Index controllers

- The triggers are now L and R, and the grips ZL and ZR. The grips keep their hotkeys.
- In Angel's Aim with **Aiming** on, the triggers follow **Trigger Layout**.
- Quest and XR Elite: the **Controls** tab and the in-game Controls panel show a picture of the controls.

## XR Elite

- Fixed: **Passthrough** crashing Azahar VR at every start. After a crash, **Background** goes back to **Black**.
- Fixed: in Super Mario 3D Land with **Chroma Key** and **See-Through Sky**, some frames turned the whole world blue.

## Gamepads

- Gamepads move through Azahar's windows on the desktop, in Flat and in VR. D-pad or left stick to move, A to choose, B to go back, X for an item's menu, bumpers for tabs, View for the menu bar.
- A on a text field opens an on-screen keyboard, for the Artic Base address, Direct Connect and room names.
- **Configure** > **Controls** > **Gamepads** edits a gamepad's controls on the desktop, like **Edit Controls** in VR.
- On the desktop, gamepads play with their **Gamepads** controls, along with the keyboard.
- Flat: every gamepad other than the Frame's controllers plays with its own controls.
- Fixed: Switch controllers had A and B swapped in Flat.

## Desktop

- **Configure** and **Properties** fit the screen, and their pages scroll.
- The **Controls** page names VR controls by the button you press, like Quest A or Index Right Trackpad.
- Fixed: **Restore Defaults** in a VR profile left VR with no controls.
- Fixed: the mouse wheel changed settings while scrolling a page.

## Frame

- The launcher no longer needs Python.

## Known issues

- Quest and XR Elite: the controllers aren't drawn, only their beams.
- Quest and XR Elite: no **Send Report**. Use **Save Report**.
- PC VR: DS games may not respond to touches ([#11](https://github.com/simplysanatori/AzaharVR/issues/11)).

## Download

- `azahar-vr-1.5.2-quest.apk`: Meta Quest.
- `azahar-vr-1.5.2-xr-elite.apk`: VIVE XR Elite.
- `azaharframe-1.5.2-linux-arm64.tar.gz`: Azahar for Frame, for `install.sh`.
- `azaharframe-1.5.2-framedrop-linux-arm64.zip` and `azaharframe.framedrop.json`: the same, for FrameDrop.
- `azahar-vr-1.5.2-windows-x86_64.zip`: Azahar VR for Windows.
- `azahar-vr-1.5.2-linux-x86_64.tar.gz`: Azahar VR for Linux.

## Install

**Quest:** turn on [developer mode](https://developers.meta.com/horizon/documentation/native/android/mobile-device-setup/), connect the Quest to your PC by USB and drag `azahar-vr-1.5.2-quest.apk` onto [SideQuest](https://sidequestvr.com/setup-howto). [Meta VR Developer Hub](https://developers.meta.com/horizon/documentation/unity/ts-odh/) and `adb install -r azahar-vr-1.5.2-quest.apk` work too. Start **Azahar VR** from **Unknown Sources**, allow access to all files, and copy your games to `AzaharVR/roms`.

**XR Elite:** copy `azahar-vr-1.5.2-xr-elite.apk` to the headset's **Downloads** folder, turn on **Settings** > **Advanced** > **Allow unknown apps**, and open it in **Settings** > **Storage** > **File browser**. Or run `adb install -r azahar-vr-1.5.2-xr-elite.apk` with USB debugging on. Allow file access for **Azahar VR** in the headset's settings, then copy your games to `AzaharVR/roms`.

**Frame:** download the tarball and run `steam-frame/install.sh` from the repository with it as the argument. You can also [install it with FrameDrop](https://framedropvr.com/install?manifest=https%3A%2F%2Fgithub.com%2Fsimplysanatori%2FAzaharVR%2Freleases%2Fdownload%2Fv1.5.2%2Fazaharframe.framedrop.json).

**Windows:** unzip `azahar-vr-1.5.2-windows-x86_64.zip`, start SteamVR, then run `azahar.exe`.

## Reporting Problems

Use **Report a Problem**: in the in-game menu under **Settings** > **General** > **Help**, or under **Help** in Azahar's window. You can also open an issue with what you did, what you expected and what happened, and attach your log:
- Quest and XR Elite: `AzaharVR/log/azahar_log.txt` on the headset.
- Frame: `user/log/azahar_log.txt` from `~/.local/share/AzaharFrame`.
- Windows: `log\azahar_log.txt` from `%APPDATA%\AzaharVR`.

Logs hold the paths of your games, which can include your user name. Read them first.

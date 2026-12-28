# Settings

These are the settings Azahar for Frame adds to Azahar, and the few it changes. Everything else is Azahar's own.

## Where they are

The VR settings are in the **VR** group at the bottom of the **Graphics** tab.

- **Global** settings are in **Emulation > Configure**. They apply to every game, also when you open it from the in-game menu.
- **Per game** settings are also in a game's **Properties**: right-click the game in the list. A value set there wins over the global one for that game.

While a game with its own value runs, **Configure** still changes that row's global value; the game keeps its own, and pointing at the box says so.

The in-game menu's **Settings** tab has three sections, **General**, **Graphics** and **Immersive**; with a DS, Game Boy Advance or Game Boy game, **Console** comes first. **Graphics** is a short list; its other rows are behind **More 3D Settings**, **Picture** and **Performance** at its end. The **Settings**, **Controls** and **Position** tabs and [Angel's Aim](#angels-aim)'s page have a **Global | Per-Game** switch at the top right, which opens on **Per-Game** while a game runs. **Global** changes every game. Pointing at **Per-Game** while it is picked shows how many values on the tab are set for this game (on **Settings**, in this section), and **Use Global Values for All**, in the **⋮** menu next to it, puts them back on the global values.

**Detach Screens**, **Touchpad**, **Bottom Screen Reticle**, **Reticle Speed**, **At Edge**, **Aim Only While Pressed**, **Right Stick Moves Touch** and [Angel's Aim](#angels-aim)'s rows are only in the in-game menu. **Mouse Mode** and **Recentre at Edge** belong to a device and are on its **Edit Controls** page; they are kept in `user/controller-mappings.txt`.

## At a glance

| Setting | Choices | Default | Scope | Takes effect |
|---|---|---|---|---|
| [Hide Secondary Screen](#hide-secondary-screen) | on or off | off | global and per game | when the game starts |
| [Primary Screen](#primary-screen) (DS games), in **Settings** > **Console** | **Top Screen**, **3D Screen** | Top Screen (Dragon Quest IX: 3D Screen) | global and per game | at once |
| [Face Buttons](#face-buttons) | **By Position (Nintendo)**, **By Label (Xbox)**; Meta Quest, Vive XR Elite and Valve Index controllers: **By Label**, **By Position**, **Alternate** | By Position (Nintendo); By Label | global; per game for those controllers | at once |
| [Background](#background) | **Black**, **Passthrough**, **Chroma Key** | Black | global and per game | at once |
| [Window Scale](#window-scale) | **100%**, **150%**, **200%** | 150% | global | when you press **OK** |
| [Motion Controls](#motion-controls) | **Off**, **Right Controller**, **Left Controller**, **Headset** | Right Controller (Kid Icarus: Uprising: Off) | global and per game | at once, or next VR start from Off |
| [Show Controllers](#show-controllers) | on or off | on | global and per game | at once |
| [Controllers in Front of Screen](#controllers-in-front-of-screen) | **Off**, **Primary**, **Secondary**, **Both** | Both | global and per game | at once |
| [Show Stats](#show-stats) | on or off | off | global | at once |
| [Stats Position](#stats-position) | **In Front**, **On Wrist** | In Front | global | at once |
| [Screen Layout](#screen-layout) | **Stacked**, **Side by Side**, **Wrist** | Stacked | global and per game | at once |
| [Detach Screens](#detach-screens) | **Off**, **Secondary**, **Both** | Off | global | at once |
| [Touchpad](#touchpad) | **Tap for Input**, **Click for Input** | Tap for Input | global and per game | at once |
| [Touchpad Side](#touchpad) | **Left**, **Right**, **Both** | Right | global and per game | at once |
| [Left Touchpad](#touchpad) | **Tap for Input**, **Click for Input** | Tap for Input | global and per game | at once |
| [Pointer Dot](#pointer-dot) | **Off**, **While Touching**, **Always** | While Touching | global and per game | at once |
| [Bottom Screen Reticle](#bottom-screen-reticle) | **Off**, **Left Controller**, **Right Controller**, **Headset** | Off (Kid Icarus: Uprising: Headset) | global and per game | at once |
| [Reticle Speed](#reticle-speed) | 0.5x to 4.0x, in 0.1x steps | 2.0x | global and per game | at once |
| [At Edge](#at-edge) | **Follow**, **Snap to Middle** | Follow | global and per game | at once |
| [Aim Only While Pressed](#aim-only-while-pressed) | on or off | off | global and per game | at once |
| [Right Stick Moves Touch](#right-stick-moves-touch) | on or off | off | global and per game | at once |
| [Aiming](#angels-aim) | **Off**, **Direct Aim**, **Gyro Aim** | Off (Kid Icarus: Uprising with the C-Stick & Gyro mod: Direct Aim) | global and per game | at once |
| [Gyro Sensitivity](#angels-aim) | 0.2x to 4.0x, in 0.1x steps | 1.0x | global and per game | at once |
| [Recoil](#angels-aim), **Charged Shot**, **Rapid Fire** | on or off; 0% to 100% | on; 100%; 50% | global and per game | at once |
| [Weapon in Hand](#angels-aim) | on or off | on | global and per game | at once |
| [Weapon Opacity](#angels-aim), [Projectile Opacity](#angels-aim) | 20% to 100% | 100% | global and per game | at once |
| [Weapon Size](#angels-aim) | **Game Size**, **Hand Size** | Game Size | global and per game | at once |
| [Weapon Scale](#angels-aim) | 50% to 150% | 100% | global and per game | at once |
| [Muzzle Flash](#angels-aim) | on or off | on | global and per game | at once |
| [Muzzle Flash Size](#angels-aim) | 50% to 300% | 100% | global and per game | at once |
| [Projectiles](#angels-aim) | on or off | on | global and per game | at once |
| [Projectile Size](#angels-aim), [Projectile Speed](#angels-aim) | 50% to 200% | 100% | global and per game | at once |
| [Laser Sight](#angels-aim) | on or off | off | global and per game | at once |
| [Keep Reticle on Screen](#angels-aim) | on or off | on | global and per game | at once |
| [Grip Frees Aim](#angels-aim) | **Hold**, **Toggle** | Hold | global and per game | at once |
| [Turn Zone From](#angels-aim) | **Screen Edge**, **Aim Box** | Aim Box | global and per game | at once |
| [Turn Zone](#angels-aim) | 0% to 30% | 10% | global and per game | at once |
| [Horizontal Turn Speed](#angels-aim) | 0.2x to 4.0x | 1.0x | global and per game | at once |
| [Vertical Turn Speed](#angels-aim) | 0.2x to 4.0x | 0.4x | global and per game | at once |
| [Mouse Mode](#mouse-mode) | **Secondary Screen**, **Pointer**, **Trackball** | Secondary Screen | the mouse | at once |
| [Recentre at Edge](#recentre-at-edge) | on or off | on for the mouse, off for a touchpad | the mouse, each touchpad | at once |
| [Autosave](#autosave) | on or off | off | global and per game | at once |
| [Every](#autosave) | **1**, **2**, **5**, **10**, **15** minutes | 5 | global and per game | at once |
| [Keep](#autosave) | 1 to 10 | 3 | global and per game | at once |
| [Lock to Head](#lock-to-head) | on or off | off | global and per game | at once |
| [Smoothing](#lock-to-head) | **Off**, 5% to 100%, in 5% steps | 50% | global and per game | at once |
| [Screen Curve](#screen-curve) | **Off**, **15°**, **30°**, **45°**, **60°**, **75°**, **90°** | Off | global and per game | at once |
| [3D Depth](#3d-depth) | 0% to 100%, in 5% steps | 50% (Full modes: 100%) | global and per game | at once |
| [Dynamic Resolution](#dynamic-resolution) | on or off | off | global | at once |
| [Aspect Ratio](#aspect-ratio) | **3DS (5:3)**, **Widescreen (16:9)**, **Ultrawide (21:9)**, **Standard (4:3)**, **3:2**, **16:10**, **Automatic** | Automatic | global and per game | at once |
| [Immersive Mode](#immersive-mode) | **Off**, **Wide (3DoF)**, **Full (6DoF): Ocarina of Time, Majora's Mask**, **Full (6DoF): Other Games** | Off | global and per game | — |
| [Immersive Offset](#immersive-offset) | up to 10° each way, in 0.5° steps | centred | global | at once |
| [Immersive Game FOV](#immersive-game-fov) | 30° to 110° | 60° | global and per game | at once |
| [Detect Game FOV](#detect-game-fov) | **Off**, **Once**, **Always** | Always | global and per game | at once |
| [Render Margin: Horizontal](#render-margin) | **Off**, **1.1x**, **1.2x**, **1.3x**, **1.4x** | 1.4x | global and per game | at once |
| [Render Margin: Vertical](#render-margin) | **Off**, **1.1x**, **1.2x**, **1.3x**, **1.4x** | 1.4x | global and per game | at once |
| [Horizontal Scale](#horizontal-scale-and-vertical-scale) | -100% to +100%, in 5% steps | +40% | global and per game | at once |
| [Vertical Scale](#horizontal-scale-and-vertical-scale) | -100% to +100%, in 5% steps | +40% | global and per game | at once |
| [Scale Mode](#scale-mode) | **Stretch**, **Field of View** | Field of View | global and per game | at once |
| [Fill View](#fill-view) | a button | | per game (the size and Horizontal Scale) | at once |
| [World Scale](#world-scale) | 10% to 400%, 100% by default | 100% | global and per game | eased in |
| [Follow Screen Size](#follow-screen-size) | on or off | on | global and per game | eased in |
| [Primary Screen as Panel](#primary-screen-as-panel) (Experimental) | on or off | off | global and per game | at once |
| [Black Frame Insertion](#black-frame-insertion) (Experimental), in **Immersive**: the Full modes | on or off | off | global and per game | at once |
| [Black Frame Insertion](#black-frame-insertion) (Experimental), in **Graphics** > **Performance**: the Off and Wide modes | on or off | off | global and per game | at once |
| [Match Bottom Screen Brightness](#match-bottom-screen-brightness), under either **Black Frame Insertion** row while it's on | on or off | off | global and per game | at once |
| [View Matrix Register](#view-matrix-register) | **Auto**, 0 to 92 | Auto | global and per game | — |
| [Eye Indicator Register](#eye-indicator-register) | empty for auto, or a register and index such as `87,2` | empty | global and per game | — |

## Hide Secondary Screen

Shows only the Primary Screen. Use it for games that don't need the Secondary Screen, and for single-screen mods such as Ocarina ReFramed or Single Screen Experience for Ocarina of Time 3D.

While you play, both bumpers + **View**, or a tap of the left stick click, shows or hides it. A hidden Secondary Screen can't be touched or grabbed.

## Primary Screen

DS games only. Which DS screen is the Primary Screen.

- **Top Screen**: the DS's top screen. Swap Screens changes it.
- **3D Screen**: the screen with the game's 3D picture. When the game moves its 3D to the other screen, for a battle, a menu or a cutscene, that screen becomes the Primary Screen. Swap Screens works until the next move. With **Hide Secondary Screen**, the other screen stays hidden.

Dragon Quest IX starts with **3D Screen**. With **Depth Follows** on **Primary & Secondary**, **Depth On** follows the 3D screen too.

## Face Buttons

- **By Position (Nintendo)**: each Frame button does what the 3DS button in the same place does. The Frame's **A** is the 3DS's B.
- **By Label (Xbox)**: **A** is A, **B** is B, and so on.

Pick **By Label** if you'd rather follow the letters than the layout.

Meta Quest, Vive XR Elite and Valve Index controllers have their own **Face Buttons**, set per game: **By Label** (default), **By Position**, or **Alternate** (B and Y swapped, so Y is on the right controller, for games like Super Mario 3D Land).

## Background

What shows behind the screens. **Passthrough** shows your room through the headset's cameras, when SteamVR offers it to apps. If it isn't offered, the menu leaves it out. **Chroma Key** fills it with **Key Color**, for Virtual Desktop, SteamVR or OBS to remove.

On PC VR, **Passthrough** is only there when the streaming app passes it to games. Virtual Desktop doesn't, so use **Chroma Key** and the streaming app's own switch, with the same colour:

- Virtual Desktop: **VR Passthrough** in the headset's **Streaming** tab, at 90 Hz or lower. Green is red 0, green 255, blue 0.
- SteamVR 2.19 or later, on a Quest with the Steam Link beta: chroma key in SteamVR's **Settings** > **Play Area**.
- ALVR: its own chroma key.

The in-game menu has the same choice on its **Settings** tab, and your choice is kept.

## Window Scale

How large Azahar's window looks in VR. Larger makes the text, buttons and list rows easier to read and to hit with the beam, and shows less of the window at once. Flat mode always uses 100%.

## Motion Controls

Makes one controller, or your head, the 3DS's gyroscope and accelerometer, for games that aim by moving the 3DS. The slingshot, bow and hookshot in Ocarina of Time 3D are examples. Hold the controller like a 3DS, with its beam pointing into the screen. With **Headset**, turn and tilt your head instead; looking straight ahead is the 3DS held upright in front of you, and both controllers keep pointing normally.

The same controller still points at the screens. If that gets in the way, choose the hand you don't point with. **Off** leaves the 3DS lying flat and still. Going from **Off** to another choice takes effect the next time VR starts.

It can be set for one game on the in-game menu's **Controls** tab, in **Motion**, with **Per-Game** picked, or in the game's **Properties**. In the global settings it sets the value the other games use; a game with its own value keeps it. Kid Icarus: Uprising starts with **Off**, because its C-Stick & Gyro mod aims with the gyroscope and the reticle moved whenever you did. Turn it on for that game if you want gyro aiming.

## Show Controllers

Shows the Frame controllers in your hands, with their buttons and sticks moving. A controller you put down fades out after 30 seconds. On the Steam Frame, off also hides the Steam Controller that Controller Utils draws; its tracking stays on.

## Controllers in Front of Screen

Shows the controllers, and a weapon in your hand, in front of a screen when they are nearer to you than it, so a hand held up in front of a screen stays in front and one reaching behind it goes behind. **Primary** and **Secondary** name the screens as **Detach Screens** does (after a swap the Secondary Screen is the Primary Screen); the screen left out covers the controllers wherever they are. **Both** does it for both screens. **Off** keeps the controllers behind every screen and menu, as before. With any choice but **Off**, the menus, the keyboard and the stats go by distance too, so a controller pointing at a menu shows in front of it; messages never cover the controllers, and neither does the immersive screen (what it shows is far away) unless the choice leaves it out. It is on the in-game menu's **Controls** tab, in **Buttons**, under **Show Controllers**, while that is on.

## Show Stats

Shows a small panel while a game runs: the game's frame rate, the emulation speed, the frame times, the headset's frame rate, the CPU load and the GPU clock. The **Stats** button above Azahar's window is the same switch.

## Stats Position

Where the stats show. The in-game menu has the same choice on its **Stats** tab, under **Show Stats**.

- **In Front**: the panel appears about 1 m ahead of where you look, a little below eye level, and stays there. It is never placed behind a screen: if a screen is nearer, it goes just in front of it. Grab it with a grip to move it; while you hold it, that hand's stick moves it nearer or farther (up or down) and makes it bigger or smaller (sideways). Turning the stats off and on, a new game or a recentre puts it in front of you again. It hides while the in-game menu is open.
- **On Wrist**: the panel sits on the left controller. It shows only when you turn your wrist toward your face, and hides when the left controller loses tracking.

## Screen Layout

Where the Secondary Screen sits in VR. **Stacked**: below the Primary Screen, tilted back. **Side by Side**: to its right, at the same distance and height, facing you. **Wrist**: on the wrist of the hand that doesn't aim (the left, or the right with **Motion Controls** on **Left Controller**); turn your wrist toward you to see it, and point at it to touch. **Secondary Screen Size**, **Secondary Screen Opacity**, **Wrist Angle** and **Arm Position** are in the in-game menu's **Position** tab. Without a tracked controller, and while the screens are swapped, it sits as with **Stacked**. Angel's Aim has its own. In VR, hold the left stick click for 1 second to switch (Meta Quest and Vive XR Elite controllers: click both sticks together). Flat has its own layouts, see [CONTROLS.md](CONTROLS.md#screen-layouts).

## Detach Screens

Lets the screens in VR move apart. **Off**: a grip moves both screens together, and the Secondary Screen follows the Primary Screen. **Secondary**: the Primary Screen moves as with **Off**, and the Secondary Screen moves on its own. **Both**: each screen moves on its own. A screen that moves on its own goes anywhere around you with the grip and turns to face you; the stick of that hand sets its distance and size. The names follow the places: after a swap, the Secondary Screen is the 3DS's top screen. Holding the right stick click for 1 second puts both back together; **Off** or a new Screen Layout puts the Secondary Screen back in its place. Each game keeps its own screen positions. It is in the in-game menu's **Position** tab. See [CONTROLS.md](CONTROLS.md#detaching-the-screens).

## Touchpad

How a gamepad's touchpad touches the Secondary Screen in VR. The pad covers the whole screen, and a dot shows where your finger is. **Tap for Input**: a finger on the pad touches the screen. **Click for Input**: pressing the pad touches it, and holding it down drags. Turn Steam Input off for that controller, or Steam keeps the touchpad. It is on the in-game menu's **Controls** tab, and on a touchpad's **Edit Controls** page. See [CONTROLS.md](CONTROLS.md#touchpad).

A controller with two touchpads also gets **Touchpad Side**: which one touches the screen. With **Both**, the last one you touch has the screen until you let go, and **Left Touchpad** and **Right Touchpad** each have their own choice.

## Pointer Dot

The dot that shows where a touchpad or the mouse points on the Secondary Screen. **Off**: no dot. **While Touching**: it shows while your finger is on the pad, and for 2 seconds after the mouse moves. **Always**: it stays where you last pointed. It is on the in-game menu's **Controls** tab.

## Bottom Screen Reticle

A controller, or your head with **Headset**, aims at the Secondary Screen like a stylus, for games that aim with the touch screen. Its trigger touches and its grip recentres. While it aims in a game, that controller draws no beam. It is on the in-game menu's **Controls** tab. Kid Icarus: Uprising starts with **Headset** unless you set it yourself, for that game or for all games. See [CONTROLS.md](CONTROLS.md#bottom-screen-reticle).

## Reticle Speed

How far the reticle moves when you turn your head or the controller, from where aiming started or was recentred. One value for the head and the controllers. At 1.0x your head turns 30 degrees to cross the Secondary Screen and 22.5 degrees from top to bottom, and a controller 40 and 30. At the default 2.0x it is half that: about 15 by 11 degrees for your head. Higher is faster; past an edge the dot stays on the edge. Shown under **Bottom Screen Reticle** while it is on.

## At Edge

What the reticle does at the edge of the Secondary Screen. **Follow**: the dot stays on the edge. **Snap to Middle**: the touch lifts and starts again in the middle. Shown under **Bottom Screen Reticle** while it is on.

## Aim Only While Pressed

The reticle stays in the middle of the Secondary Screen and moves only while the trigger touches. Let go and it goes back to the middle. Shown under **Bottom Screen Reticle** while it is on.

## Right Stick Moves Touch

The right stick moves the Secondary Screen's touch point too, together with your head or controller, and the game no longer gets it as the C-Stick. Full tilt crosses the screen in about a second. Off, the right stick is the C-Stick as usual. With **Aim Only While Pressed** on, it moves the point only while the trigger touches. Shown under **Bottom Screen Reticle** while it is on.

## Angel's Aim

Kid Icarus: Uprising with Darkshade's C-Stick & Gyro mod, on the in-game menu's **Mods** tab under **Angel's Aim**, while the game runs. An alpha. **Aiming**, **Gyro Sensitivity**, **Recoil**, **Laser Sight**, **Keep Reticle on Screen** and **Grip Frees Aim** act in any game and are on the **Controls** tab too. With **Immersive Mode** on Angel's Aim, **Settings** > **Immersive** links to the page. **Direct Aim** puts the reticle where your weapon points on the Primary Screen (blades and staffs aim along the weapon, cannons along the barrel from its mouth, clubs from the fist along your hand, the other weapons along your hand); **Gyro Aim** moves it as you turn your hand. **Gyro Sensitivity** scales the gyroscope, for **Motion Controls** too. With **Aiming** on, **Recoil** (with **Charged Shot** and **Rapid Fire** while it is on) and **Weapon in Hand** show. **Weapon in Hand** shows the weapon Pit holds in place of the aiming controller, and under it **Weapon Opacity**, **Weapon Size**, **Weapon Scale**, **Muzzle Flash** (with **Muzzle Flash Size**) and **Projectiles** (with **Projectile Opacity**, **Projectile Size** and **Projectile Speed**). **Direct Aim** adds **Laser Sight**, **Keep Reticle on Screen**, **Grip Frees Aim**, **Turn Zone From**, **Turn Zone**, **Turn Speed** and **Check Aim**. The [user guide](USER_GUIDE.md#angels-aim-kid-icarus-uprising) explains each one. With **HUD** on **In View**, **HUD Opacity** (20% to 100%, 100% by default, global and per game) is how solid the health bar and score are. With **Bottom Screen** on **Off**, its page has **Bottom Screen HUD**: **Hearts and Intensity**, **Items** and **Treasure Pop-up** show those parts of the bottom screen under the HUD (on by default, global and per game).

## Autosave

Save states made while you play, separate from the 10 slots and Quick Save. **Every** is the minutes of play between autosaves, and **Keep** how many each game keeps. They are in the in-game menu's **Settings** > **General**, in **Emulation > Configure > General** and in a game's **Properties**. See the [user guide](USER_GUIDE.md#autosave).

## Mouse Mode

What a mouse does in VR. **Secondary Screen**: it moves a cursor on the Secondary Screen, and the left button touches. **Pointer**: it moves a pointer around you that works like the controller's beam. **Trackball**: the ball rolls on the touch screen; hold the left button to aim and let go to tap. Hold the left and right buttons together for 3 seconds to switch to **Pointer** and back. See [CONTROLS.md](CONTROLS.md#the-mouse).

## Recentre at Edge

For the mouse in **Secondary Screen** mode and for touchpads. A drag that runs into an edge of the Secondary Screen lets go and touches again in the middle, so you can keep turning a camera that follows the touch screen. It is off for a touchpad, so the pad matches the screen point for point.

## Lock to Head

In the in-game menu's **Position** tab. The screens stay in front of you wherever you look, for example when you play lying down. Off by default. You can still move and size the screens with a grip; the place you give them is then relative to your head. Immersive mode isn't affected, and a screen on your wrist stays there.

**Smoothing** shows under it while it is on. **Off** keeps the screens fixed to your head. Higher values let them follow more gently.

## Screen Curve

Bends the Primary Screen toward you, like a curved monitor. After a swap, that is the screen in the main place. The Secondary Screen stays flat. The picture keeps its size and shape. Immersive mode stays flat. In VR, hold the screens with a grip and press D-pad up or down. A label shows the new value, for example **Screen Curve: 45°**, and it is kept. The steps are **Off** (flat) and 15° to 90° in 15° steps: the angle the screen's width spans. In the menu's **Position** tab it is a slider.

## Aspect Ratio

Called Screen Shape in earlier versions. The aspect ratio of the Primary Screen in VR, and of the screen in immersive mode. The screen keeps its height and its width follows the shape. The Secondary Screen stays as it is.

- **3DS (5:3)**: the 3DS's own shape. Right for almost every game.
- **Widescreen (16:9)** and **Ultrawide (21:9)**: for mods that draw a widescreen picture.
- **Standard (4:3)**, **3:2** and **16:10**: for cheats and mods that change the game's own aspect.
- **Automatic**, the default: follows the shape the game's camera draws with: 4:3, 3:2, 5:3, 16:10, 16:9 or 21:9. A new shape is used once it has held for 2 seconds, and the screen eases into it. A game with a widescreen mod from the **Mods** tab starts at that mod's shape. This works with **Detect Game FOV** set to **Off** too.

Match the shape the game or mod draws, or the picture stretches. A change shows at once, also from the in-game menu, so you can match a mod's setting while you play.

## 3D Depth

How deep the 3D looks in a game. 0% is flat. It is on the in-game menu's **Settings** tab, as a slider: **Global** for every game, **Per-Game** for this game only. The global value is also Azahar's own **Depth** under **Stereoscopy** on the **Enhancements** tab of **Emulation > Configure**. A game's **Properties** show its value greyed out; change it in the in-game menu.

Outside the Full modes, a screen you make bigger than its start size gets less depth.

The Full modes have their own 3D Depth: **Immersive 3D Depth** in Azahar's window, and the same slider in the in-game menu while a Full mode is on. At 100%, the default, the farthest scenery is at infinity and never past it, so it never doubles, whatever the screen's size or distance. Below 100%, **Full (6DoF): Ocarina of Time, Majora's Mask** brings faraway scenery nearer, and **Full (6DoF): Other Games** keeps it far and flattens everything. A game whose 3D Depth was 0% starts at 0%. In VR with [Scale Mode](#scale-mode) on **Field of View**, hold the immersive screen with a grip and press D-pad up or down to change it by 5% for this game, as the in-game menu's slider does. Hold the button to keep going. A label shows the value, for example **3D Depth: 80%**.


## Dynamic Resolution

In the VR menu's **Settings** tab, in **Graphics** > **Performance**; global. While the GPU cannot keep up, it lowers the resolution a step at a time, and it raises it again once the GPU can. It never goes below your **Internal Resolution** setting, except in Kid Icarus: Uprising at 60 FPS, where it may go down to 2x. The immersive modes draw up to two steps above that setting, so that is where it has room; outside them, and at an Internal Resolution of 1x, it has nothing to do and the row is greyed out. It does not lower the resolution for slowdowns the GPU is not causing, and it is not judged while the game is paused or the menu is open.

It steps down after 5 seconds in a row that the GPU cannot keep up, and up after 10 seconds with room for the next step. Whether there is room is judged from what each level has cost in this game so far, and what the step cost the last time it stepped up, so it comes back where the higher level fits. A Load keeps what it learned; another game starts afresh. If it has to step down again within a minute of a step up, that level waits 3 minutes before it is tried again, then 9 minutes, and after a third time not again in that game. It remembers the level each game settles at, so starting the game or loading a state starts there instead of at the highest level. The levels are kept in `user/dynamic-resolution.txt`; deleting it starts every game from the top again.

## Immersive Mode

Puts you inside the game instead of in front of a floating screen.

- **Off**: the normal 3DS screens.
- **Wide (3DoF)**: the game draws a wider view, on a big screen fixed in the room.
- **Full (6DoF): Ocarina of Time, Majora's Mask**: the screen stays in front of your eyes, and the game camera turns and moves with your head.
- **Full (6DoF): Other Games**: the same for other games. It finds the game camera while you play.

In every mode but **Off** the Secondary Screen is on your wrist (hidden without a tracked controller).

Many games show graphical glitches in immersive mode. Set it per game, in **Properties**. Mario Kart 7, Super Mario 3D Land and Asphalt 3D start in **Full (6DoF): Other Games** unless you set something else.

The Secondary Screen starts hidden. Both bumpers + **View** shows it. Holding the right stick click for 1 second recentres the view, and so does SteamVR's own recentre (hold the Steam button). Moving and sizing the screen: [CONTROLS.md](CONTROLS.md#moving-the-immersive-screen). More: [user guide](USER_GUIDE.md#immersive-mode).

## Immersive Offset

Shifts the immersive screen a little left or right to fit your lenses. Use it if you can see one side of the screen but not the other. It is the same in every game and every immersive mode. In VR, hold the immersive screen with a grip and press D-pad left or right. Each press moves it half a degree. **Reset** in this group puts it back in the middle.

## Immersive Game FOV

The game camera's vertical field of view, in degrees. In the Full modes with Detect Game FOV set to Always, the immersive screen reads the real angle from the game while it runs, so this is only used until then, or in a game where it is not found. With Once, it is set for you from the game's camera. Otherwise set it to the game's angle, so the world stays still when you turn your head. A change shows at once.

## Detect Game FOV

Called Match Game Camera in earlier versions. Full modes only. **Always** reads the game camera's angle and shape from the game while it runs. A new angle is followed once it has held for half a second, and the view eases into it a little at a time, so a camera cut never makes it jump. **Once** measures the game's camera once while you play, for about 15 seconds, leaving out cuts and cutscenes, and sets that game's Immersive Game FOV to match. A message shows the value. From then on that value is used as if you had set it, and you can change it. Choose Once again to measure again. If no steady angle is found within a minute, the value stays as it was and a message says so. **Off** uses Immersive Game FOV as set and reads no angle from the game. With **Aspect Ratio** on **Automatic**, the shape is still read from the game. Settings from earlier versions keep their choice: on is Always, off is Off.

## Render Margin

Called Wider View in earlier versions. With [Scale Mode](#scale-mode) on **Stretch**, the game draws a wider view around the 3DS screen's edges so more of the game shows, and the screen grows outward with it: the game's own picture, and the HUD on it, stay exactly where they are. The game never draws more than 1.6 times its own view on an axis, so with a large scale the margin is trimmed there and the screen grows less. The game's picture keeps its resolution (Internal Resolution), so a wider view is a little softer. Some games leave the edges empty. Full modes only. There are two rows: **Render Margin: Horizontal** for the left and right edges and **Render Margin: Vertical** for the top and bottom, each **Off** (nothing added) or **1.1x** to **1.4x**. The two rows show right under Scale Mode while it is **Stretch**. With **Field of View**, the default, Render Margin does not apply (Horizontal Scale and Vertical Scale alone decide what the game draws): both rows are hidden and their values are kept, so a game's old Wider View value applies again once you pick Stretch. Earlier versions still read that value (and apply it in Field of View too, as they always did). In **Full (6DoF): Ocarina of Time, Majora's Mask**, the game's own menu screens, such as Ocarina of Time 3D's item screen, show at the game's own size, without the margin. In VR, hold the immersive screen with a grip and press D-pad up or down. With Stretch this changes both by one step and the screen grows with them; a label shows the value, for example **Render Margin: 1.2x**, or **Render Margin: H 1.4x, V 1.1x** when they differ. With Field of View it changes [3D Depth](#3d-depth) by one step instead.

## Horizontal Scale and Vertical Scale

Make the immersive screen wider or narrower (**Horizontal Scale**) and taller or shorter (**Vertical Scale**) than the game's picture. Full modes only. Above 0% the screen is larger, below 0% smaller. Both are +40% by default, the 1.4x view Render Margin gave before, also for a setup from an earlier version that kept the old default of 0%; a value you set yourself is kept. Past -30% each step shrinks it a little less, so -100% leaves about a quarter of the screen. What the picture does on it is [Scale Mode](#scale-mode). Turning your head still moves the world as much as the screen, so the middle of the picture stays in place. In VR, hold the immersive screen with both grips and press D-pad right (wider) or left (narrower), up (taller) or down (shorter). A label shows the value, for example **Horizontal Scale: -10%**. Each is kept for the game. They replace Narrow Screen and Narrow Height: a game where you set those keeps its screen, so Narrow Screen 10% is now Horizontal Scale -10%. Mario Kart 7's preset starts at -30% and -15%, in **Stretch**. Super Mario 3D Land, Ocarina of Time 3D, Majora's Mask 3D and Asphalt 3D start at +40% and +40% too.

So the world does not warp, some values are limited. In **Field of View** the game draws at most 1.6 times its own view each way; a screen larger than that stretches the rest. In **Stretch** one direction is stretched at most 1.5 times as much as the other, and the game draws a little more or less instead. Either way the scales change how far the game turns with your head by at most 0.6 to 1.6 times. When a value goes past what these limits can take, the row says **May Warp**: turning your head may bend the world a little.

## Scale Mode

How Horizontal Scale and Vertical Scale fill the screen. Full modes only.

- **Field of View** (the default): the scales alone decide how much the game draws: 0% is exactly the game's own picture, +40% draws 1.4 times its view, and the world keeps its shape, also when you tilt your head. A smaller screen crops the game's own picture, HUD included. A larger screen shows more around it; some games leave those edges empty. Render Margin does not apply.
- **Stretch**: Render Margin draws more around the game's picture, then the whole picture, HUD included, is squeezed or stretched to the screen, as in earlier versions. A narrower screen brings the side HUD into view, and the world looks that much thinner.

Earlier versions read the same keys; in Field of View they also apply Render Margin, so there the screen is larger by the margin. Before this version, **Field of View** applied Render Margin too, squeezed the picture below the game's own frame instead of cropping it, and drew up to 2.8 times the game's view.

## Fill View

A button under Scale Mode, Full modes only. One press sets this game's screen size and Horizontal Scale so the screen's width is about three quarters of what would cover either eye's view (with 1 degree to spare on each side), at the screen's own pitch and distance. Horizontal Scale is +50%, or the largest 5% step under it that the width allows (a wide game camera needs less), avoiding a step that would warp the picture at your Vertical Scale; the size then makes the width exact, so it is at least 1. Vertical Scale is not changed: the height follows your own Vertical Scale and the new size. If the size reaches its limit first, the label ends in **(Partial)**; if your Vertical Scale is past what the scales take without warping, it says **May Warp**. In Field of View the game draws more across; in Stretch the picture is stretched across. A label shows the result, for example **Fill View: Horizontal +50%, Vertical +40%**. It sets the values once: from then on they are ordinary values you can change with the grip, the D-pad or the menu, and nothing sets them again.

## World Scale

Full modes only. How big the game world feels: below 100% the world is smaller, like a diorama, and above it larger. 100% is the default. In VR, hold the immersive screen with a grip and push the stick up or down: the screen moves farther or nearer, keeping its size in your view, and the world grows or shrinks with it. A label shows the value, for example **World Scale: 45%**. It is kept for the game.

At every value, your head moves the game camera as far as the 3D shows. A game set up in an earlier version keeps its look; in **Full (6DoF): Ocarina of Time, Majora's Mask** its head movement now matches the 3D. It replaces **Depth Factor Multiplier**.

## Follow Screen Size

Full modes only. When you resize the immersive screen (grip and stick left or right), the world grows or shrinks with it. Off keeps the world's size: a bigger screen then moves nearer.

## Primary Screen as Panel

Experimental. Full modes only. Off by default: the Primary screen is drawn in step with your head, together with the controllers, which reduces doubling on fast head turns. On, it's a separate panel, as in earlier versions. It's a little lighter on the headset's graphics power, but it may double on fast head turns. In the Full modes, a message says what changed, unless Black Frame Insertion is using the panel (below).

**Black Frame Insertion** in **Immersive** needs the panel, so while it's on the Primary screen is a panel in the Full modes whatever this says, and there the row reads **Used by Black Frame Insertion**. The normal and wide views always show the screen as a panel.

## Black Frame Insertion

Experimental. Formerly **Motion Clarity**. Shows each game picture once, for one refresh of the headset, and black until the next one, for a clearer, more solid picture when you turn your head or when things move fast. It may flicker or double in demanding scenes, and a message says so each time you turn it on. The screen is dimmer: at 60 fps it is lit half the time, which looks about three quarters as bright, and some people notice a slight flicker at the edges of their view. Games that run under 60 fps show as before. The VR menu, a paused game and a stall keep the same brightness.

There are two **Black Frame Insertion** rows, each on its own and off by default, and neither is ever greyed out:

- In **Settings > Immersive**: the Full modes. On, the Primary screen is a panel there, whatever **Primary Screen as Panel** says (Black Frame Insertion needs it). Off, **Primary Screen as Panel** decides. It does nothing in the Off and Wide modes.
- In **Settings > Graphics > Performance**: the **Off** and **Wide (3DoF)** modes. Only the 3DS's top screen flashes, while it's the Primary screen; when you swap the bottom screen into the Primary place, the top screen shows as before. The bottom screen never flashes. With **Screen Curve** on, the screen stays curved. It does nothing in the Full modes.

In Azahar's settings they're **Black Frame Insertion in Immersive Modes** and **Black Frame Insertion in Off and Wide Modes**.

Going back to an earlier version: 1.1.1 has no Black Frame Insertion. Earlier 1.2.0 test versions called it Motion Clarity and had one more switch, on by default, that this version no longer reads or changes, so they behave as they did: with it on, they flash the Full modes (the 1.2.0 release candidate only with **In Immersive Modes**, the setting the **Immersive** row now changes, also on). A game's own value of that switch is no longer used. Earlier versions ignore the **Graphics** row and **Match Bottom Screen Brightness**.

## Match Bottom Screen Brightness

Off by default. It drops down under each **Black Frame Insertion** row while that row is on, and both rows change the same setting. Black Frame Insertion leaves the top screen lit only part of the time, so it looks dimmer than the bottom screen. On, the bottom screen is dimmed to match while the top screen flashes: to half at 120 Hz, two thirds at 90 Hz. It's never brightened. While the top screen isn't flashing (a game under 60 fps, or the top screen swapped out of the Primary place in the Off and Wide modes), the bottom screen shows as before. In Azahar's settings it's **Match Bottom Screen Brightness**.

## View Matrix Register

**Full (6DoF): Other Games** only. The shader register that holds the game's camera. **Auto** finds it while you play. Mario Kart 7 and Super Mario 3D Land use 90, and Asphalt 3D uses 8. Change it only for a game that already has a known value.

## Eye Indicator Register

**Full (6DoF): Other Games** only. The register and index that tell the two eyes apart, such as `87,2` (Mario Kart 7, Super Mario 3D Land). Leave it empty to find it while you play; that takes a little while, and until then both eyes see the same picture.

## What changes from Azahar

- Azahar for Frame starts with the **Dark** theme. **Emulation > Configure > General > UI > Theme** changes it.
- The first time VR starts, the current controls profile gets the Frame layout. After that your changes stay. See [CONTROLS.md](CONTROLS.md#changing-the-layout).
- In VR, the Single Screen and Separate Windows layouts change to Default, and a global 3D depth of 0 becomes 50%. A game's own 3D Depth stays as you set it, 0% too. The Full modes have their own 3D Depth (100% unless the game's was 0%).
- Fast Forward runs at **Turbo Speed Limit** in **Emulation > Configure > General**.
- Flat mode has its own screen layout, **Large Screen** at first, in a 16:9 window. See [CONTROLS.md](CONTROLS.md#playing-in-a-window-flat).

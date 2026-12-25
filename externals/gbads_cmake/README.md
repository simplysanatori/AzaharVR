# gbads_cmake

Builds mGBA (`mgba`), gba-ds's SDL-free core and second-screen modules (`gbads_core`), and the host adapter
wrapping `second.h` and `logo.c` (`gbads_game`, Linux only). Nothing in `externals/gba-ds` or
`externals/mgba` is changed.

mGBA is built from a copy in the build folder (`mgba-src`) with gba-ds's own patches on it
(`externals/gba-ds/third_party/mgba-patches`, in its `series` order), as gba-ds builds it: speed patches,
`cpu-speed.patch` (a game profile's `cpuSpeed`, `ARM_CYCLE_SCALE`) and a sound FIFO DMA state fix.
`gba-audio-fast.patch` is left out: it stops applying at mGBA 3dedfcd51 and only saves time. The copy is redone
when the mGBA commit or a patch changes (stamp `azaharvr-patches.txt`); a patch that doesn't apply stops the
configure. Everything that reads mGBA's headers uses `GBADS_MGBA_INCLUDE_DIR`: `cpu-speed.patch` changes
`ARMCore`'s layout.

## gbads_game

`game/gbads_game.c` drives gba-ds's SDL-free second-screen module (`second.c`, `hud.c`, `toggle.c`,
`twins.c`, `workers.c`, `rgba.c`, `climb.c`) on a thread the host gives it
(`src/frame_cores/gbads_driver.cpp`), a frame at a time. `game/gbads_game.h` is the interface.

- `game/gbads_rename.h`: `logo.c` symbols that would be global here get a `gds_` prefix.
- `game/gbads_logo.c`: `logo.c`, whole, with a start and an end for each game. See Logos.

### How frames flow

1. At start, `gbads_game_run()` binds the host's `Emu`, sets `profile_set_rom`, registers the logo thread,
   and initializes gba-ds's `Second` via `second_init()`.
2. Each frame, the host steps the GBA core and signals the loop; `gbads_game.c` updates `second_frame()`
   and publishes the primary picture (using `emu_wide_compose()` when a widescreen patch is active, or the
   split main/HUD picture) plus the secondary picture (`Second.pixels`) back to the host.
3. On state load, `second_state_loaded()` resets the second-screen caches; on shutdown, `gds_put_back()`
   joins the logo thread, closes `Second`, and clears any split/hide hooks on the host `Emu`.

### Logos

A title screen's logo is made from the player's own ROM: a second, silent core runs it to its title screen. No
picture is shipped. Real: all of `logo.c`, `ui_load_logo`, `ui_logo_surface`, `ui_logo_note`, `logo_generation`.

- **Where:** `GbadsHost.logo_dir`, the game's folder's `logo/`, under gba-ds's names (`CODE.png`, `CODE-rN.png`,
  `CODE-CRC.png`). NULL: no logos at all. Nothing is written anywhere else, `.none` failure marker files are
  skipped, and no picture is ever deleted.
- **When:** asked for at the game's start if there is no file: urgent, on `logo.c`'s queue, at nice 19.
  The loop shows it once it is there.
- **Failed:** not tried again until the program starts again (`logo.c`'s `tried`). Cut short by the game's end is
  not failed. Without a logo a title screen has no second screen, and plain grey stands where a logo would.
- **Files:** `logo.c`'s `rename` first reads the new file back and syncs it (stb ignores a full disk). Read with
  gba-ds's own `stb_image.h`, all `static`, PNG only, no larger than the GBA's screen; no `stbi_` name leaves
  the object.
- **End:** `gds_put_back` joins the queue's thread before anything else.

The thread runs beside the loop. What it shares with it:

| Static | The logo's thread | |
|---|---|---|
| emu.c `hideSlots` | takes, sets and frees a slot under `hideLock`; looks for its own in each line drawn, without | a slot is found by its renderer, which is never another core's |
| `split.installed`, `.main` | reads them without a lock (`emu_state_load`, `emu_close`) | only compared with its own renderer; never equal |
| `rewindOwner` | compares it | no rewind here |
| `plan`, `patched`; `biosData` | under `patchedLock`; `biosLock` | |
| `emu_bios_path`, `emu_solar_level` | reads them | the first is set with no game open; the second is an int |
| the rest (`bandOn`, `groupHide`, `copyAbove`...) | not reached | behind the split's hooks or `grouped` |
| mGBA's default logger, lzma's CRC table | written with what is there already | |
| profiles.c `romSwap`, `swapped` | reads them without `LockProfiles` | `profile_set_rom` runs before it starts and after it is joined |

The map capture's thread already meets `hideSlots` and `split` the same way.

### When gba-ds is updated

- Check `externals/gba-ds/Makefile`'s `MODULE_SRC` and `CORE_SRC` lists against `CMakeLists.txt`.
- Check `second.h` for changes to `Second`, `second_init`, `second_frame`, `second_state_loaded`, or `second_close`.
- `gds_logo_begin` sets back what `logo_shutdown` leaves: look at both, and at what else `logo.c` keeps.
  `gds_logo_path` matches gba-ds's `extracted_path_for`. New `emu.c` statics: the table above.
- Search for new calls that write files, start threads or run frames.

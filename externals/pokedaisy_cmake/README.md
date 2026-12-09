# pokedaisy_cmake

Builds PokeDaisy's shared C code as the static library `pokedaisy` (EXCLUDE_FROM_ALL). `frame_cores`
links it for `pokedaisy_driver.cpp`, with `HAVE_POKEDAISY` defined.
Only configured when `ENABLE_ALT_CORES` is on and `externals/pokedaisy/` holds PokeDaisy's sources; otherwise
it prints a status line and is skipped. PokeDaisy's own files are not modified.

Pinned commit: `d006d66a6758c8f3c93ad2d96d377df0cba12842` (gitlab.com/pokedaisy/pokedaisy, `main`, 1.7.1-beta.2). Its mGBA pin is stock 0.10.5.

## What goes in

- `3ds/core/*.c` except `pd_library*` and `pd_save*` (the host supplies library and save files).
- `3ds/host`: `pd_session`, `pd_items`, `pd_rom_options`. `pd_mixer.c` is left out (see stubs).
- `linux/`: `fly flash flight field_items tm_teach wild hud quick_menu gb_field polished_field`.
- `shared/src/commonMain/cpp/`: `pk_call pk_flight pk_host pk_gb_field pk_cheats pk_wide pk_wide_gb`.

## Why each shim, define and stub

- `stubs/pokedaisy_shim.h`, force-included: our mGBA renamed `color_t`, `desiredVideoDimensions` and the
  `BASE_*`/`SIZE_*`/`SAVEDATA_*`/`IDLE_LOOP_*` names since 0.10.5. The shim maps the old names to ours.
- `stubs/pokedaisy_stubs.c`:
  - armGBA and gpSP are 3DS-only back ends; their probes return false so they never claim a core.
  - `pd_mixer_attach/frame/release` do nothing. The real mixer plants a breakpoint over the game's mixer in
    work RAM, which our save states and mapcap would copy.
- `PK_WIDE_CACHE`: without it `pd_session.c` misses seven `pk_wide_*` declarations.
- `PK_WIDE_NO_GUARD`: `pk_wide_view` would otherwise install process-wide SIGSEGV/BUS/FPE/ILL handlers over our
  crash reporter and the JITs.
- `PK_WIDE_MAX_VIEW_W/H=400/240`: EXPAND's buffers, about 10 MB of zeroed data instead of upstream's 800x800.
- `ui_notice=pd_ui_notice`: gba-ds's `ui.h` also exports `ui_notice`.
- mGBA defines (`USE_PTHREADS`, `M_CORE_GBA`, ...) come from linking the `mgba` target, so struct layouts match.
- Hidden visibility: 170 names have no `pd_`/`pk_` prefix.

PokeDaisy must not run beside gba-ds's sprite hiding on one core: both re-hook `drawScanline` and call each
other without end.

## The DS companion (`pokedaisy_nds`)

A second static library, read only for now: the field read (`nds/pk_nds_field*`), the game-function caller
(`nds/pk_nds_call*`, built but not called yet: it's for the game-editing lane), and the desktop DS companion's
pages (`linux/dsperate/`, `linux/libretro-ds/companion_ui` and `layout`, `3ds/core/pd_ds_save` and `pd_ds_tables_gen`,
and `pd_save.c` for `pd_ds_save`'s box record helpers).
It links `pokedaisy` (the shared pd_ui) and `melonds_core` (NDS.h and its `JIT_ENABLED`). Left out on purpose:
`pk_nds.cpp` and `pk_nds_platform.cpp` (they own a melonDS and define `melonDS::Platform`, which ours does),
`pk_nds_wide`, `pk_nds_music`, `pk_nds_gl` and PokeDaisy's melonDS patches. Our melonDS fork is unchanged.

- `stubs/nds/libretro.h`: the 16 pad ids `companion_ui.cpp` names, with libretro's numbers.
- `stubs/pd_version.h`: `companion_ui.cpp` includes `"../pd_version.h"`; found through `stubs/nds`, it gives our
  build's version. PokeDaisy's own `linux/pd_version.h` isn't vendored, so this one wins.
- Hidden visibility again: `layout.cpp` has an unprefixed `DsScenePolicy`. An `nm` pass against `pokedaisy`, gba-ds,
  mGBA, melonDS and `frame_cores` found no clashes at d006d66a.

`linux/dsperate/guide_gen.h` isn't in PokeDaisy's tree; its desktop builds make it at build time. I made it once and
vendored it. From an empty folder outside the checkout, with `<pd>` the PokeDaisy checkout at the pinned commit:

```
python3 -I -X utf8 <pd>/linux/dsperate/gen_guide.py \
    <pd>/shared/src/commonMain/kotlin/com/pokedaisy/app/companion/data <out>/guide_gen.h
```

It only reads those Kotlin files and writes the one header (stdlib `re`, `json`, `pathlib`). Bump it with the rest:
the companion, the field tables and the guide come from one commit.

## Licence

PokeDaisy is GPL-3.0 (`LICENSE` in its tree) with an additional section 7(b) term. The term is in its
`NOTICE` file, not in `LICENSE`: anyone conveying the program or a work based on it must keep the attribution
"Based on PokeDaisy by Lidor Itzhari - https://pokedaisy.com" (1) in that `NOTICE`, kept with
the source, (2) in the work's README or equivalent, and (3) in credits or About screens. `NOTICE` also lists
PokeDaisy's own third-party components. Nothing here is copied into this tree.

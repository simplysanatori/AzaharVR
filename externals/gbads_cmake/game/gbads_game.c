/* gba-ds's SDL-free second-screen module (second.c, hud.c, toggle.c, twins.c, workers.c, rgba.c),
 * driven directly behind GbadsLoop: gbads_game.h. */
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gbads_game.h"
#include "gbads_logo.h"

#include "climb.h"
#include "config.h"
#include "emu.h"
#include "hud.h"
#include "mapcap.h"
#include "profiles.h"
#include "second.h"
#include "toggle.h"
#include "twins.h"

static struct {
    const GbadsHost* host;
    Config c;
    const MapProfile* pick_prof;
    uint32_t logo_gen;
    bool step_ok;

    uint32_t* map_buf;
    int map_w, map_h;
    uint32_t* combat_buf;
    int combat_w, combat_h;
    uint32_t hud_buf[HUD_CW * HUD_CH];
    bool has_hud;
    uint32_t* logo_buf;
    int logo_w, logo_h;

    GbadsPicture rec[2];
} H;

/* Only second_run_frame's game step goes through the host; snapshot_hiding_sprites_poke redraws the
 * core directly without stepping or emitting audio. */
static void gds_frame(const char* from, Emu* e, uint32_t keys) {
    if (e != sec.emu || strcmp(from, "second_run_frame") != 0) {
        emu_frame(e, keys);
        return;
    }
    H.step_ok = H.host && H.host->step(H.host->ctx, keys);
}

static int gds_fprintf(FILE* f, const char* fmt, ...) {
    char line[1024];
    va_list a;
    va_start(a, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, a);
    va_end(a);
    (void)f;
    size_t l = strlen(line);
    while (l && line[l - 1] == '\n') line[--l] = 0;
    if (l && H.host) H.host->log(H.host->ctx, line);
    return n;
}

#define emu_frame(e, k) gds_frame(__func__, (e), (k))
#define getenv(n) ((char*)0)
#define fprintf gds_fprintf

#include "second.c"

#undef emu_frame
#undef getenv
#undef fprintf

/* Referenced by twins.c only when GBADS_TALL_AT is set; stubbed here to avoid pulling stb_image_write. */
int stbi_write_png(char const* f, int w, int h, int c, const void* d, int s) {
    (void)f, (void)w, (void)h, (void)c, (void)d, (void)s;
    return 0;
}

/* ---------------------------------------------------------------- module hooks */
static void gds_copy_pic(uint32_t** buf, int* bw, int* bh, const uint32_t* px, int w, int h) {
    if (!px || w <= 0 || h <= 0) return;
    if (!*buf || *bw != w || *bh != h) {
        uint32_t* next = realloc(*buf, (size_t)w * (size_t)h * sizeof(uint32_t));
        if (!next) return;
        *buf = next;
        *bw = w;
        *bh = h;
    }
    memcpy(*buf, px, (size_t)w * (size_t)h * sizeof(uint32_t));
}

static void gds_present_map(const uint32_t* px) {
    gds_copy_pic(&H.map_buf, &H.map_w, &H.map_h, px, sec.mapW, sec.mapH);
}

static void gds_present_gba(const uint32_t* px) {
    gds_copy_pic(&H.map_buf, &H.map_w, &H.map_h, px, GBA_W, GBA_H);
}

static void gds_present_hud(const uint32_t* px) {
    if (!px) return;
    memcpy(H.hud_buf, px, sizeof(H.hud_buf));
    H.has_hud = true;
}

static void gds_present_combat(const uint32_t* px) {
    gds_copy_pic(&H.combat_buf, &H.combat_w, &H.combat_h, px, sec.mapW, sec.mapH);
}

static bool gds_has_combat(void) {
    return hud.combatProf != NULL;
}

static void gds_save_bmp(const uint32_t* px, int w, int h, const char* path) {
    (void)px, (void)w, (void)h, (void)path;
}

static bool gds_logo_load(LogoPic* p, int* sub) {
    if (sub) *sub = 1;
    if (!H.host || !H.host->logo_dir || !sec.emu) return false;
    const char* code = sec.subCode[0] ? sec.subCode : sec.emu->gameCode;
    char path[1024];
    if (!gds_logo_path(H.host->logo_dir, code, sec.emu->fileCrc, path, sizeof(path))) return false;
    int w = 0, h = 0;
    uint8_t* px = gds_logo_read(path, &w, &h);
    if (!px) {
        gds_logo_want(sec.romPath, code, sec.emu->fileCrc, H.host->logo_dir, path);
        return false;
    }
    p->px = px;
    p->w = w;
    p->h = h;
    p->pitch = w * 4;
    p->own = px;
    return true;
}

static void gds_logo_free(LogoPic* p) {
    if (p) {
        free(p->own);
        p->px = NULL;
        p->own = NULL;
    }
}

static void gds_refresh_logo(void) {
    free(H.logo_buf);
    H.logo_buf = NULL;
    H.logo_w = H.logo_h = 0;
    int w = 0, h = 0, sub = 1;
    uint32_t* px = NULL;
    if (second_idle_picture(&px, &w, &h, &sub) == IDLE_PIC && px && w > 0 && h > 0) {
        H.logo_buf = px;
        H.logo_w = w;
        H.logo_h = h;
    } else {
        free(px);
    }
}

/* ---------------------------------------------------------------- session helpers */
static void gds_config(Config* c, const Emu* e) {
    config_defaults(c);
    c->map = true;
    c->toggle = true;
    c->autoRotate = false;
    strcpy(c->toggleButton, "off");
    c->solarLevel = emu_solar_level;
    const MapProfile* p = profile_find(e->gameCode);
    c->tallLive = p && p->logoOnly && (p->tall.on[0].addr || p->climb.on[0].addr) &&
                  !p->hud.on[0].addr && !p->snap.showMin;
}

static void gds_settings(const GbadsAsk* ask) {
    H.c.mapInterval = ask->map_interval > 0 ? ask->map_interval : 60;
    if (ask->rotate == H.c.autoRotate) return;
    if (sec.mapRes.pages) {
        sec.pageOffset = second_page();
        sec.mapAnimStart = sec.frame;
    }
    H.c.autoRotate = ask->rotate;
}

static void gds_keep_page(void) {
    const MapProfile* p =
        sec.mc && !H.c.autoRotate && H.c.toggle && sec.mapRes.pages ? mapcap_profile(sec.mc) : NULL;
    if (p && p->pages && p->holdPage && !p->views && !p->onPress) sec.capSubject = false;
}

static void gds_record_pictures(void) {
    memset(H.rec, 0, sizeof(H.rec));

    /* Primary Screen (wide picture when a GBA DS widescreen patch is active). */
    const bool wide = emu_wide_active();
    H.rec[0].pixels = wide ? emu_wide_compose(emu_fb(sec.emu)) : emu_fb(sec.emu);
    H.rec[0].width = wide ? emu_wide_w() : GBA_W;
    H.rec[0].height = wide ? emu_wide_h() : GBA_H;
    if (hud.hudProf && hud.hudOn && hud.hudAlt && hud.hudProf->hud.alt.dimGame) {
        H.rec[0].shade = 150;
    }

    /* Secondary Screen */
    bool dim = false;
    const int shown = second_shown(&dim);
    switch (shown) {
    case SHOWN_COMBAT:
        if (H.combat_buf) {
            H.rec[1] = (GbadsPicture){H.combat_buf, H.combat_w, H.combat_h, 0};
        }
        break;
    case SHOWN_HUD:
        if (H.has_hud) {
            H.rec[1] = (GbadsPicture){H.hud_buf, HUD_CW, HUD_CH, 0};
        }
        break;
    case SHOWN_MAP:
        if (H.map_buf) {
            H.rec[1] = (GbadsPicture){H.map_buf, H.map_w, H.map_h, dim ? 120 : 0};
        }
        break;
    case SHOWN_LOGO:
        if (H.logo_buf) {
            H.rec[1] = (GbadsPicture){H.logo_buf, H.logo_w, H.logo_h, 0};
        }
        break;
    default:
        break;
    }
}

static void gds_put_back(void) {
    gds_logo_end();
    const bool had_tall = tallProf != NULL;
    second_close();
    free(H.map_buf), H.map_buf = NULL, H.map_w = H.map_h = 0;
    free(H.combat_buf), H.combat_buf = NULL, H.combat_w = H.combat_h = 0;
    free(H.logo_buf), H.logo_buf = NULL, H.logo_w = H.logo_h = 0;
    H.has_hud = false;
    H.pick_prof = NULL;
    memset(H.rec, 0, sizeof(H.rec));
    /* Restore the core to drawing whole again in case the host keeps running it after we stop. */
    if (sec.emu && sec.emu->core) {
        emu_hud_keep_exact(NULL, 0);
        emu_hud_split(sec.emu, false, 0, NULL, 0, hud.hudPx);
        emu_hide_sprites(sec.emu, NULL, 0);
        if (had_tall) emu_hide_exact(sec.emu, NULL, 0);
        emu_hide_grouped(sec.emu, false);
    }
    hud.hudOn = tallOn = false;
    emu_hud_game_reg(0, 0);
    emu_hud_rows(0);
    emu_hud_copy_above(0);
    emu_hud_band(false, false, false);
    emu_hud_by_priority(0);
    emu_hud_keep_bgs(0);
    emu_hud_mem_layers(NULL, NULL, NULL, NULL, 0, false, 0, 0);
    emu_hud_place(NULL, NULL);
    emu_hud_retile(NULL, NULL, 0);
    if (H.host) H.host->set_rom(H.host->ctx, NULL, 0);
}

/* ---------------------------------------------------------------- GbadsLoop */
static void gds_run_host(const GbadsHost* host) {
    memset(&H, 0, sizeof(H));
    H.host = host;

    host->set_rom(host->ctx, host->emu->gameCode, host->emu->romCrc);
    gds_config(&H.c, host->emu);
    gds_logo_begin(host->log, host->ctx);

    sec.emu = host->emu;
    sec.cfg = &H.c;
    sec.debug = false;
    sec.romPath = host->rom_path;
    sec.hooks = (SecondHooks){gds_present_map, gds_present_gba, gds_logo_load, gds_logo_free};
    hud.hooks = (HudHooks){gds_present_hud, gds_present_combat, gds_has_combat, gds_save_bmp};

    second_game_start();
    second_open(host->rom_path, host->emu->gameCode, 2);
    second_loop_start();
    gds_refresh_logo();
    H.logo_gen = gds_logo_generation();

    const MapProfile* p = profile_find(host->emu->gameCode);
    H.pick_prof = (p && p->pick) ? p : NULL;
    int pick_frames = 0;

    while (host->alive(host->ctx)) {
        GbadsAsk ask = {false, false, 0};
        if (!host->events(host->ctx, &ask)) break;
        gds_settings(&ask);
        gds_keep_page();
        if (ask.turn_page) toggle_press();

        const uint32_t gen = gds_logo_generation();
        if (gen != H.logo_gen) {
            H.logo_gen = gen;
            second_logo_changed();
            gds_refresh_logo();
        }

        second_frame_start();
        const uint32_t keys = host->keys(host->ctx);
        H.step_ok = true;
        second_run_frame(keys);
        if (!H.step_ok) break;
        ++sec.frame;
        second_step(2);

        if (H.pick_prof && ++pick_frames >= 15) {
            pick_frames = 0;
            const char* sub = H.pick_prof->pick(sec.emu);
            const char* want = sub ? sub : sec.emu->gameCode;
            if (strncmp(want, sec.subCode, 4) != 0) {
                second_drop();
                second_open(sec.romPath, want, 2);
                gds_refresh_logo();
            }
        }

        gds_record_pictures();
        if (!host->present(host->ctx)) break;
    }

    gds_put_back();
    H.host = NULL;
}

static bool gds_output(int* width, int* height) {
    if (!sec.mc && !hud.hudProf && !sec.snapProf && !tallProf && !sec.climbProf && !H.pick_prof) {
        return false;
    }
    const bool is_hud =
        hud.hudProf && !hud.hudProf->hud.overMap && !hud.hudProf->hud.drop && (!sec.mc || sec.mapW < GBA_W);
    *width = is_hud ? HUD_CW : sec.mapW;
    *height = is_hud ? HUD_CH : sec.mapH;
    return true;
}

static void gds_pictures(GbadsPicture out[2]) {
    out[0] = H.rec[0];
    out[1] = H.rec[1];
}

static void gds_restart(void) {
    second_jump();
    second_restarted();
}

static void gds_state_loaded(void) {
    second_jump();
    second_state_loaded(NULL, 0);
    second_new_subject();
    if (sec.emu && (hud.hudProf || tallProf)) {
        void* st = malloc(emu_state_size(sec.emu));
        if (st && emu_state_save(sec.emu, st)) emu_state_load(sec.emu, st);
        free(st);
    }
}

static unsigned gds_features(void) {
    if (!sec.mc) return 0;
    const MapProfile* p = mapcap_profile(sec.mc);
    if (!p) return 0;
    return (p->logoOnly ? 0 : GBADS_HAS_MAP) | (p->pages ? GBADS_HAS_PAGES : 0) |
           (p->views || p->onPress ? GBADS_HAS_VIEWS : 0);
}

const GbadsLoop gbads_game_loop = {
    gds_run_host, gds_output, gds_pictures, gds_restart, gds_state_loaded, gds_features,
};

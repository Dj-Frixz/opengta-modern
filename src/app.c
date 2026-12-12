#include "game/analog.h"
/* The application state machine (one app_frame per platform frame, no blocking loops):
   - APP_FRONT: the frontend, one iteration of WinMain's menu loop (front_frame, 0x437230) per frame, at
     1000/35 Hz;
   - APP_GAME: Game_Run 0x4148a0, one game_run_step per frame at 70 Hz (one tick of the sound timer: the
     game runs a frame every 3rd call, 23.33 a second, as the original); when it ends, the frontend's
     results / cutscene screens (front_game_over), or the same mission again (F12, quit code 3);
   - APP_VIEWER: the development city viewer (viewer_*), a movable camera target without the game.

   Launch params: intro=0 (no intro movie), front=0 (straight into the viewer: map=nyc|sanb|miami, x=, y=, z= the target cell, exe
   convention z = 0 top; default NYC mission 1's player start (105,119,4)), mission=<MISSION.INI section>
   (straight into that mission), hires=2..4 (the in-game view drawn again at 640N x 480N by the hires
   renderer, src/render/hires; not part of the original, docs/hires.md), skin=<name>[,<name>...] (skins over
   the original art in the hires renderer, also at hires=1: docs/skins.md), hires_ui=nearest|bilinear|scale (how
   the hires HUD and frontend scale glyphs and HUD sprites; default scale). With hires (or skins) the HUD is drawn
   at 640N x 480N over the hires city and the frontend and intro movie are presented at 640N x 480N
   (docs/hires.md, "HUD and menus"). Viewer keys: arrows / d-pad move the target (Shift: faster), Page Up /
   Page Down (pad L / R) change z, Esc goes to the frontend. */
#include "app.h"
#include "atlas.h"
#include "settings.h"
#include "savedata.h"
#include "game/checkpoint.h"
#include "game/ped.h"
#include "game/car.h"
#include <math.h>
#include "audio/audio.h"
#include "game/game.h"
#include "game/gfx.h"
#include "game/input.h"
#include "game/mission.h"
#include "game/mission_run.h"
#include "game/player.h"
#include "hud/hud.h"
#include "movie/intro.h"
#include "exe.h"
#include "front/front.h"
#include "text.h"
#include "game/gmath.h"
#include "map.h"
#include "platform.h"
#include "render/camera.h"
#include "render/city.h"
#include "render/hires/hires.h"
#include "render/hires/hires_front.h"
#include "render/hires/hires_hud.h"
#include "render/hires/hires_skin.h"
#include "render/hires/hires_upscale.h"
#include "render/poly.h"
#include "style.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SCREEN_W = 640, SCREEN_H = 480 };   /* the game's in-game mode (0x504cbc: 640x480) */

/* ---- the city viewer state ---- */

typedef struct {
    Map *map;
    Style *style;
    CameraPlayer player;
    CameraWorld world;
    int32_t x, y, z;                       /* target, 16.16 world */
    uint32_t fb[SCREEN_W * SCREEN_H];      /* the back buffer, 32 bpp X8R8G8B8 like the original's */
    uint32_t rgba[SCREEN_W * SCREEN_H];    /* presented copy */
} Viewer;

static Viewer *viewer;

static int param_int(const char *name, int def)
{
    char b[32];
    return plat_param(name, b, sizeof b) ? atoi(b) : def;
}

/* hires=N: 1 (off) unless 2..HIRES_MAX */
static int hires_param(void)
{
    int n = param_int("hires", 1);
    return n >= 2 && n <= HIRES_MAX ? n : 1;
}

/* skin=: loads the skins for hires scale n; true if any */
static bool skins_setup(int n)
{
    char list[256];
    bool skins = plat_param("skin", list, sizeof list) && list[0] && hires_skins_load(list, n, plat_log) > 0;
    if (!skins) hires_skins_free();
    if (plat_param("hires_ui", list, sizeof list) && !hires_ui_set_filter(list))
        plat_log("OpenGTA: hires_ui: nearest, bilinear or scale");
    return skins;
}

/* The hires renderer for the back buffer fb: on with hires=2..4, or at 1x with skins. */
static void hires_setup(const uint32_t *fb, int width)
{
    int n = hires_param();
    bool skins = skins_setup(n);
    char sh[16];   /* shadows=1: cast shadows from the block heights (display only) */
    hires_shadows = plat_param("shadows", sh, sizeof sh) && strcmp(sh, "0");
    hires_grade = plat_param("grade", sh, sizeof sh) && strcmp(sh, "0");   /* grade=1: each city's palette */
    char up[16];   /* upscale=none|scale2x|scale4x|xbr|xbr4: the original art, below the skins */
    if (plat_param("upscale", up, sizeof up) && !hires_upscale_set(up))
        plat_log("OpenGTA: upscale: none, scale2x, scale4x, xbr or xbr4");
    if (!hires_init(n > 1 || skins ? n : 0, fb, width, SCREEN_H)) plat_log("OpenGTA: hires: out of memory");
}

/* The frontend (and intro movie) at hires: the same condition. */
static void hires_front_setup(void)
{
    int n = hires_param();
    bool skins = skins_setup(n);
    if (!hires_front_init(n > 1 || skins ? n : 0)) plat_log("OpenGTA: hires: out of memory");
}

static void viewer_target(Viewer *v)
{
    v->player.target_kind = CAM_TARGET_PED;
    v->player.target = (CameraTarget){ v->x, v->y, v->z, 8, 8, 0, 0 };
}

static const char *const MAPS[][2] = {
    { "nyc", "GTADATA/NYC.CMP" }, { "sanb", "GTADATA/SANB.CMP" }, { "miami", "GTADATA/MIAMI.CMP" } };

/* city: 0 Liberty City, 1 San Andreas, 2 Vice City */
static bool viewer_init(Viewer *v, int city)
{
    char err[256], msg[320];
    const char *rel = MAPS[city][1];
    if (!(v->map = map_load(rel, err, sizeof err))) { plat_log(err); return false; }
    if (!(v->style = style_load(v->map->style, err, sizeof err))) { plat_log(err); return false; }
    style_convert_palettes(v->style, &PIXFMT_32);
    snprintf(msg, sizeof msg, "OpenGTA: %s (%u blocks), style %d (%d/%d/%d tiles)", rel, v->map->nblocks,
             v->style->number, v->style->nside, v->style->nlid, v->style->naux);
    plat_log(msg);
    poly_set_screen_rows(v->fb, SCREEN_W * 4, SCREEN_H);
    poly_set_clip(0, 0, SCREEN_W - 1, SCREEN_H - 1);
    v->x = (param_int("x", city == 0 ? 105 : 128) * 64 + 32) << 16;
    v->y = (param_int("y", city == 0 ? 119 : 128) * 64 + 32) << 16;
    v->z = param_int("z", 4) * 0x400000 - 0x10000;   /* standing on the lid of block z */
    v->world = (CameraWorld){ .peds = true, .cars = true };
    camera_set_viewport(&v->player, SCREEN_W, SCREEN_H);
    viewer_target(v);
    camera_init(&v->player, &v->world);
    hires_setup(v->fb,SCREEN_W);
    return true;
}

static void viewer_input(Viewer *v)
{
    uint8_t keys[KEY_COUNT];
    int dx = 0, dy = 0, dz = 0, fast = 0;
    if (plat_keys(keys)) {
        fast = keys[0x2a] || keys[0x36];
        dy -= keys[0x148], dy += keys[0x150], dx -= keys[0x14b], dx += keys[0x14d];
    }
    uint32_t pad = plat_pad(0);
    dy -= !!(pad & PAD_UP), dy += !!(pad & PAD_DOWN), dx -= !!(pad & PAD_LEFT), dx += !!(pad & PAD_RIGHT);
    uint16_t presses[16];
    int n = plat_key_presses(presses, 16);
    for (int i = 0; i < n; i++) dz += (presses[i] == 0x151) - (presses[i] == 0x149);   /* Page Down / Up */
    static uint32_t prev_pad;
    dz += !!(pad & PAD_R & ~prev_pad) - !!(pad & PAD_L & ~prev_pad);
    prev_pad = pad;
    int32_t step = (fast ? 32 : 8) << 16;   /* world pixels per frame */
    v->x += dx * step, v->y += dy * step;
    int zc = ((v->z + 0x10000) >> 22) + dz;
    if (zc < 0) zc = 0;
    if (zc > 6) zc = 6;
    v->z = zc * 0x400000 - 0x10000;
    const int32_t lim = 256 << 22;
    if (v->x < 0) v->x = 0;
    if (v->x >= lim) v->x = lim - 1;
    if (v->y < 0) v->y = 0;
    if (v->y >= lim) v->y = lim - 1;
}

/* One Game_Frame + Game_Render of the ported parts. */
static void viewer_frame(Viewer *v)
{
    viewer_input(v);
    viewer_target(v);
    style_update_anims(v->style);              /* Game_Update 0x430c00 */
    camera_update(&v->player, &v->world);      /* Camera_Update(-1000) */
    render_compute_visible_rect(&v->player.vp);
    render_copy_camera(&v->player.vp);
    render_draw_city(v->map, v->style, &v->player.vp);
    if (hires_active()) {
        int w, h;
        hires_frame_begin(v->map, v->style, &v->player.vp);
        hires_frame_end();
        const uint32_t *px = hires_pixels(&w, &h);
        plat_present(px, w, h);
        return;
    }
    /* present (Gfx_Present 0x414b10): X8R8G8B8 -> the platform's RGBA bytes */
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++) {
        uint32_t c = v->fb[i];
        v->rgba[i] = 0xff000000u | (c & 0xff) << 16 | (c & 0xff00) | (c >> 16 & 0xff);
    }
    plat_present(v->rgba, SCREEN_W, SCREEN_H);
}

static void viewer_free(Viewer *v)
{
    map_free(v->map);
    style_free(v->style);
    v->map = NULL;
    v->style = NULL;
}

/* ---- app ---- */

enum { APP_FRONT, APP_GAME, APP_VIEWER, APP_GAME_OVER, APP_CHECKPOINT_ERROR };

static int state;
MouseInput mouse_input;
static bool mouse_preferred = true, last_input_mouse;
static int mouse_aim = -1;
static bool aim_pointer_active;
static float aim_x, aim_y, raw_aim_x, raw_aim_y;

void app_pointer_activity(bool mouse, bool controller, bool keyboard)
{
    if (mouse || keyboard || controller) last_input_mouse = mouse;
    if (mouse || keyboard) mouse_preferred = true;
    else if (controller) mouse_preferred = false;
}

bool app_using_mouse(void) { return last_input_mouse; }

bool app_using_controller(void)
{
    return !mouse_preferred;
}

bool app_hide_system_cursor(void)
{
    return !mouse_preferred || (state == APP_GAME &&
           (atlas_is_open() || settings.layout != INPUT_CLASSIC)) ||
           state == APP_GAME_OVER || state == APP_CHECKPOINT_ERROR;
}

static void update_aim_pointer(void)
{
    if (!mouse_input.inside || !mouse_preferred || settings.layout == INPUT_CLASSIC) {
        aim_pointer_active = false;
        return;
    }
    if (!aim_pointer_active || settings.mouse_sensitivity == MOUSE_SENS_DEFAULT) {
        aim_x = mouse_input.x;
        aim_y = mouse_input.y;
        aim_pointer_active = true;
    } else {
        float gain = settings.mouse_sensitivity / 100.0f;
        aim_x = fmaxf(0.0f, fminf(0.999f, aim_x + gain*(mouse_input.x-raw_aim_x)));
        aim_y = fmaxf(0.0f, fminf(0.999f, aim_y + gain*(mouse_input.y-raw_aim_y)));
    }
    raw_aim_x = mouse_input.x;
    raw_aim_y = mouse_input.y;
}

static void pointer_pixel(uint32_t *px, int w, int h, int x, int y, int size, uint32_t color)
{
    color = surface_from_xrgb(color);
    for (int j = 0; j < size; j++)
        for (int i = 0; i < size; i++)
            if ((unsigned)(x+i) < (unsigned)w && (unsigned)(y+j) < (unsigned)h)
                px[(y+j)*w+x+i] = color;
}

void app_draw_pointer(uint32_t *pixels, int w, int h)
{
    if (!mouse_preferred || settings.layout == INPUT_CLASSIC || !mouse_input.inside) return;
    int x = (int)((aim_pointer_active ? aim_x : mouse_input.x)*w);
    int y = (int)((aim_pointer_active ? aim_y : mouse_input.y)*h);
    int size = h >= 480 ? h/480 : 1;
    for (int dy = -8; dy <= 8; dy++)
        for (int dx = -8; dx <= 8; dx++) {
            int a = abs(dx), b = abs(dy);
            int reach = a > b ? a : b, thickness = a < b ? a : b;
            if (reach < 2 || thickness > 1) continue;
            uint32_t color = thickness || reach == 2 || reach == 8 ? 0x191a1e :
                             reach == 7 ? 0xfff0d7 : 0xff5252;
            pointer_pixel(pixels,w,h,x+dx*size,y+dy*size,size,color);
        }
}

void app_draw_ui_pointer(uint32_t *pixels, int w, int h)
{
    if (!mouse_preferred || !mouse_input.inside) return;
    static const char *const arrow[] = {
        "#        ", "##       ", "#.#      ", "#..#     ", "#...#    ", "#....#   ",
        "#.....#  ", "#......# ", "#...#####", "#.#..#   ", "## #..#  ", "#  #..#  ",
        "    ##   ",
    };
    int x = (int)(mouse_input.x*w), y = (int)(mouse_input.y*h);
    for (int j = 0; j < 13; j++)
        for (int i = 0; arrow[j][i]; i++)
            if (arrow[j][i] != ' ')
                pointer_pixel(pixels,w,h,x+i,y+j,1,arrow[j][i] == '#' ? 0x141a21 : 0xfff4dc);
}
void app_draw_map_hand(uint32_t *pixels, int w, int h, bool grabbing)
{
    if (!last_input_mouse || !mouse_input.inside) return;
    static const char *const open[] = {
        "    ##    ", "   #..#   ", "   #..### ", "   #.....#",
        " ##......#", "#.#......#", "#........#", " #.......#",
        "  #......#", "   #....# ", "   ###### ",
    };
    static const char *const closed[] = {
        "          ", "          ", "   ####   ", "  #....## ",
        " #.......#", "#........#", "#........#", " #.......#",
        "  #......#", "   #....# ", "   ###### ",
    };
    const char *const *shape = grabbing ? closed : open;
    int x = (int)(mouse_input.x*w)-4, y = (int)(mouse_input.y*h);
    for (int j = 0; j < 11; j++)
        for (int i = 0; shape[j][i]; i++)
            if (shape[j][i] != ' ')
                pointer_pixel(pixels,w,h,x+i,y+j,1,shape[j][i] == '#' ? 0x141a21 : 0xfff4dc);
}

static Front front;
static Surface front_screen;
enum { WIDE_W=854 };
static int game_width;
static uint32_t game_fb[WIDE_W * SCREEN_H], game_rgba[WIDE_W * SCREEN_H];
static int game_section;
static CheckpointSlot restore_slot;
static bool full_replay;
static CheckpointSlot alternate_save;
static bool clean_checkpoint_reload, wait_for_title_input;
static int exit_status;


static void checkpoint_error(void)
{
    state = APP_CHECKPOINT_ERROR;
    CheckpointSlot other = restore_slot == CHECKPOINT_MANUAL ? CHECKPOINT_AUTO : CHECKPOINT_MANUAL;
    alternate_save = checkpoint_info(other).section ? other : CHECKPOINT_NONE;
}
static CheckpointSlot resume_slot;

static CheckpointInfo update_resume_slot(void)
{
    resume_slot = CHECKPOINT_MANUAL;
    CheckpointInfo info = checkpoint_info(resume_slot);
    if (!info.section) {
        resume_slot = CHECKPOINT_AUTO;
        info = checkpoint_info(resume_slot);
    }
    if (!info.section) resume_slot = CHECKPOINT_NONE;
    front.can_resume = info.section > 0;
    return info;
}


/* Gfx_Present 0x414b10: the back buffer (X8R8G8B8) to the platform's RGBA bytes. */
static void game_present_cb(void *ctx)
{
    (void)ctx;
    if (checkpoint_restoring()) return;
    if (hires_active()) {   /* the hires frame with the hires HUD drawn over it */
        int w, h;
        hires_hud_end();
        uint32_t *px = hires_pixels(&w, &h);
        atlas_minimap(px, w, h);
        app_draw_pointer(px, w, h);
        plat_present(px, w, h);
        return;
    }
    for (int i = 0; i < game_width * SCREEN_H; i++) {
        uint32_t c = game_fb[i];
        game_rgba[i] = 0xff000000u | (c & 0xff) << 16 | (c & 0xff00) | (c >> 16 & 0xff);
    }
    atlas_minimap(game_rgba, game_width, SCREEN_H);
    app_draw_pointer(game_rgba, game_width, SCREEN_H);
    plat_present(game_rgba, game_width, SCREEN_H);
}

static void game_fatal_cb(const char *msg) { plat_log(msg); }

/* HUD_Draw's first step in hires mode: the city again at N times the resolution (hires.h), then the HUD's
   draws are recorded for the hires HUD (hires_hud.h). */
static void game_hires_cb(void)
{
    hires_frame_begin(g_game.map, g_game.style, &g_players[g_player_local].vp);
    hires_hud_begin(g_game.style);
}

static void sound_listener(void *ctx, int32_t *x, int32_t *y, int32_t *z)
{
    if (!g_players_ready) { *x = *y = *z = 0; return; }
    CameraTarget t = player_view_target(g_player_local);
    *x = t.x;
    *y = t.y;
    *z = t.z;
}

static bool sound_covered(void *ctx, int32_t x, int32_t y, int32_t z)
{
    return g_game.map && map_covered(g_game.map, x, y, z);
}

static bool sound_frozen(void *ctx) { return game_is_frozen(); }

static bool start_game(int section, CheckpointSlot slot, bool replay_with_rendering)
{
    settings_camera();
    hud_set_extended_subtitles(settings.extended_subtitles);
    game_width = param_int("wide",0) ? WIDE_W : SCREEN_W;
    CheckpointInfo stored = checkpoint_info(slot);
    if (stored.section == section) {
        game_width = stored.width;
        camera_set_stable(stored.camera != VIEW_CLASSIC);
        camera_set_fixed_wide(stored.camera == VIEW_FIXED);
    }
    gfx_set_game_width(game_width);
    poly_set_screen_rows(game_fb, game_width * 4, SCREEN_H);
    poly_set_clip(0, 0, game_width - 1, SCREEN_H - 1);
    g_game.present = game_present_cb;
    g_game.on_fatal = game_fatal_cb;
    hires_front_init(0);   /* the hires frontend's frame and pictures: not needed in the game */
    hires_setup(game_fb,game_width);
    hud_pre_draw_hook = hires_active() ? game_hires_cb : NULL;
    game_set_screen(game_width, SCREEN_H);
    map_clear_name();
    if (!mission_set_ini_section(section)) { plat_log("OpenGTA: no such mission.ini section"); return false; }
    input_init();
    mouse_aim = -1;
    aim_pointer_active = false;
    atlas_reset();
    game_section = section;
    Snd_SetHost(&(SndHost){.listener = sound_listener, .covered = sound_covered, .frozen = sound_frozen});
    CheckpointInfo initial = {.camera = settings.camera, .random_seed = g_crt_rand_seed};
    if (stored.section == section) {
        initial.camera = stored.camera;
        if (stored.has_initial_state) {
            initial.random_seed = stored.random_seed;
            g_crt_rand_seed = stored.random_seed;
            hud_set_pager_timing(stored.pager_sub, stored.pager_px);
        }
    }
    if (!game_run_begin()) plat_log("OpenGTA: the game didn't start");
    else atlas_level_begin(section, slot != CHECKPOINT_NONE);
    settings_audio();
    hud_get_pager_timing(&initial.pager_sub, &initial.pager_px);
    checkpoint_begin(section, game_width, slot, initial);
    game_control_hook = checkpoint_control;
    game_after_frame_hook = checkpoint_after_frame;
    game_skip_render_hook = replay_with_rendering ? NULL : checkpoint_skip_render;
    game_mission_passed_hook = checkpoint_mission_passed;
    restore_slot = slot;
    full_replay = replay_with_rendering;
    state = APP_GAME;
    plat_set_frame_rate(APP_GAME_HZ);
    if (slot != CHECKPOINT_NONE && !checkpoint_restoring()) {
        plat_log("OpenGTA: could not load the checkpoint data");
        settings_camera();
        checkpoint_error();
    }
    return true;
}

/* WinMain after Game_Run: the frontend again (or the same mission after F12). */
static bool end_game(void)
{
    FrontGameResult res = {.reason = g_game.result, .local = g_player_local,
                           .to_start_menu = state == APP_CHECKPOINT_ERROR,
                           .score = {-1,-1,-1,-1}};
    if (g_game.quit != GAME_QUIT_NET && g_players_ready) {
        res.score[g_player_local] = player_get_score(g_player_local);
        res.mission_total = mission_get_mission_total();
        res.mission_counter = mission_get_counter_remaining();
        res.secret_total = mission_get_secret_total();
        res.secret_counter = mission_get_secret_remaining();
        res.text_score = mission_get_result_text(res.text, sizeof res.text);
    }
    Snd_SetHost(NULL);
    int code = game_run_end();
    if (state != APP_CHECKPOINT_ERROR && code != GAME_QUIT_RELOAD) atlas_level_end();
    checkpoint_shutdown();
    if (code == GAME_QUIT_RELOAD) return start_game(game_section, CHECKPOINT_NONE, false);
    if (!front_screen.px) return false;   /* started with mission=: quit */
    hires_init(0, NULL, 0, 0);
    hires_front_setup();
    res.run_code = code;
    if (!front_game_over(&front, &res)) { plat_log(front.error); return false; }
    update_resume_slot();
    state = APP_FRONT;
    plat_set_frame_rate(APP_FRAME_HZ);
    return true;
}

static bool start_viewer(int city)
{
    if (!(viewer = calloc(1, sizeof *viewer))) { plat_log("out of memory"); return false; }
    if (!viewer_init(viewer, city)) return false;
    state = APP_VIEWER;
    return true;
}

static void end_viewer(void)
{
    hires_init(0, NULL, 0, 0);
    viewer_free(viewer);
    free(viewer);
    viewer = NULL;
}

/* ---- the frontend's calls into sound and the game (FrontHooks) ---- */

static void hk_volumes(int sfx, int music)   /* Front_ApplyVolumes 0x4280b0 */
{
    Snd_SetSfxEnabled(sfx != 0);
    Snd_SetSfxVolume(sfx);
    Snd_SetMusicEnabled(music != 0);
    Snd_SetMusicVolume(music);
}
static void hk_enter(int sfx, int music)     /* Front_Enter 0x42b690 */
{
    Audio_EnterFrontend();
    Snd_SetSfxVolume(sfx);
    if (music >= 0) Snd_SetMusicVolume(music);
}
static void hk_mission(int section) { mission_set_ini_section(section); }
static void hk_level_options(int pager, int effects, int sequential)
{
    hud_set_pager_speed(pager);   /* HUD_SetPagerSpeed 0x482140 */
    (void)effects;                /* 0x5031e4: the effects option */
    if (sequential >= 0) Music_SetSequential(sequential != 0);
}

static bool init_front(void)
{
    char b[8];
    /* Movie_PlayIntro 0x44b160 (MOVIE.SMK) before the frontend, as WinMain does; intro=0 skips it */
    movie_intro_set_enabled(!(plat_param("intro", b, sizeof b) && !strcmp(b, "0")));
    text_init_language(TEXT_ENGLISH);
    front_screen = (Surface){ calloc(SCREEN_W * SCREEN_H, 4), SCREEN_W, SCREEN_H, SCREEN_W };
    front.net_active = true;   /* Net_IsActive: the network entries show (DirectPlay is stubbed) */
    front.hooks = (FrontHooks){
        .sample = Snd_PlaySampleN, .sfx = Snd_PlaySfx, .voice_status = Snd_GetCutsceneVoiceStatus,
        .voice_play = Snd_PlayCutsceneVoice, .voice_stop = Snd_StopCutsceneVoice, .volumes = hk_volumes,
        .enter = hk_enter, .update = Audio_Update, .mission = hk_mission, .level_options = hk_level_options,
    };
    hires_front_setup();
    if (!front_screen.px || !front_init(&front)) { plat_log(front.error[0] ? front.error : "frontend failed"); return false; }
    update_resume_slot();
    state = APP_FRONT;
    plat_set_frame_rate(APP_FRAME_HZ);
    return true;
}

static bool start_saved_game(CheckpointSlot slot, CheckpointInfo info)
{
    front.mode = front.net = 0;
    front_build_chapter_list(&front);
    front_select_mission(&front, info.section, save_data.multi_target,
                         save_data.multi_target == 0 ? save_data.score_target : save_data.kill_target);
    hk_level_options(save_data.pager_speed, save_data.effects, save_data.music_sequential != 0);
    return start_game(info.section, slot, param_int("full_checkpoint_replay", 0) != 0);
}

bool app_init(void)
{
    char err[256], b[16];
    if (!exe_init(err, sizeof err)) { plat_log(err); return false; }
    math_init_tables();
    if (!camera_init_tables()) { plat_log("camera tables: exe data missing"); return false; }
    GameOptions o;
    game_default_options(&o);   /* WinMain's Game_SetOptions 0x4146d0 (also the sound options) */
    game_set_options(&o);
    clean_checkpoint_reload = param_int("clean_checkpoint_reload", 0) != 0;
    wait_for_title_input = false;
    exit_status = 0;
    settings_load(param_int("stable_camera", 0) == 0);
    if (param_int("classic_session", 0)) {
        settings.camera = VIEW_CLASSIC;
        if (settings.layout != INPUT_CUSTOM) settings_layout(INPUT_CLASSIC);
    }
    if (clean_checkpoint_reload && plat_param("launch_checkpoint", b, sizeof b) &&
        (!strcmp(b,"auto") || !strcmp(b,"manual"))) {
        CheckpointSlot slot = !strcmp(b,"auto") ? CHECKPOINT_AUTO : CHECKPOINT_MANUAL;
        if (!init_front()) return false;
        CheckpointInfo info = checkpoint_info(slot);
        if (!info.section) {
            plat_log("OpenGTA: the selected save is unavailable");
            return true;
        }
        movie_intro_stop();
        if (front.in_front) front_leave(&front);
        return start_saved_game(slot, info);
    }
    if (plat_param("front", b, sizeof b) && !strcmp(b, "0")) {
        char name[16] = "nyc";
        plat_param("map", name, sizeof name);
        int city = 0;
        for (int i = 0; i < 3; i++)
            if (!strcmp(name, MAPS[i][0])) city = i;
        return start_viewer(city);
    }
    bool resume_autosave = param_int("resume_autosave", 0) != 0;
    if (resume_autosave || param_int("resume_checkpoint", 0)) {
        if (!init_front()) return false;
        CheckpointSlot slot = resume_autosave ? CHECKPOINT_AUTO : resume_slot;
        CheckpointInfo info = checkpoint_info(slot);
        if (info.section > 0) {
            movie_intro_stop();
            if (front.in_front) front_leave(&front);
            return start_saved_game(slot, info);
        }
        plat_log(resume_autosave ? "OpenGTA: no readable mission autosave (mission-checkpoint.bin)"
                                 : "OpenGTA: no saved game available");
        return true;
    }
    if (plat_param("mission", b, sizeof b)) {
        text_init_language(TEXT_ENGLISH);
        return start_game(atoi(b), CHECKPOINT_NONE, false);
    }
    return init_front();
}

static bool front_step_frame(void)
{
    uint16_t keys[64];
    uint8_t held[KEY_COUNT];
    FrontInput in = { keys, plat_key_presses(keys, 64), plat_keys(held) ? held : NULL };
    static uint32_t last_front_pad;
    uint32_t pad=plat_pad(0);
    uint32_t pressed=pad & ~last_front_pad;
    last_front_pad=pad;
    if (wait_for_title_input) {
        if (!in.nkeys && !(pad & (PAD_A | PAD_B | PAD_START)) &&
            (!in.held || !(held[0x1c] || held[0x11c] || held[1] || held[0x3f])) && !mouse_input.left)
            wait_for_title_input = false;
        in.nkeys = 0;
        in.held = NULL;
        pressed = 0;
    }
    /* The ABI labels face buttons by position. Xbox A is south (PAD_B)
       and Xbox B is east (PAD_A), as in the pause menu. */
    static const unsigned menu_buttons[]={PAD_UP,PAD_DOWN,PAD_LEFT,PAD_RIGHT,PAD_B,PAD_START,PAD_A};
    static const uint16_t menu_keys[]={0x148,0x150,0x14b,0x14d,0x1c,0x1c,1};
    for (unsigned i=0;i<sizeof menu_keys/sizeof *menu_keys;i++)
        if ((pressed&menu_buttons[i]) && in.nkeys<64) keys[in.nkeys++]=menu_keys[i];
    hires_front_begin();
    FrontStep r = front_frame(&front, &in, &front_screen);
    int hw, hh;
    const uint32_t *hp = hires_front_end(&hw, &hh);   /* the frontend at hires (NULL: off) */
    if (hp) plat_present(hp, hw, hh);
    else plat_present(front_screen.px, SCREEN_W, SCREEN_H);
    if (r.code == FRONT_QUIT) return false;
    if (r.code == FRONT_RESUME) return start_saved_game(resume_slot, checkpoint_info(resume_slot));
    if (r.code == FRONT_PLAY) {
        char m[96];
        snprintf(m, sizeof m, "OpenGTA: mission.ini [%d], level %d, player %d", r.section, r.level, r.player);
        plat_log(m);
        return start_game(r.section, CHECKPOINT_NONE, false);
    }
    return true;
}

static void game_input(const uint8_t raw[KEY_COUNT], uint32_t pad)
{
    uint8_t held[KEY_COUNT] = {0};
    bool key[INPUT_ACTIONS];
    for (int i = 0; i < INPUT_ACTIONS; i++) key[i] = raw[settings.keys[i]];
    if (settings.layout == INPUT_MODERN) {
        key[INPUT_LEFT] |= raw[0x14b]; key[INPUT_RIGHT] |= raw[0x14d];
        key[INPUT_ACCEL] |= raw[0x148]; key[INPUT_BRAKE] |= raw[0x150];
    }
    if (hud_wants_key(0x1c)) {
        input_feed_held(raw);
        motion = (MotionInput){.heading = -1, .aim = -1};
        return;
    }
    Player *p = &g_players[g_player_local];
    bool foot = p->ctl_kind == PLAYER_ON_FOOT;
    bool car = p->ctl_kind == PLAYER_IN_CAR;
    motion = (MotionInput){.heading = -1, .aim = -1};
    if (analog_active() && (foot || car)) pad = (pad & 0xff) | ((uint32_t)analog_pad.dpad << 8);
    if (foot && settings.layout != INPUT_CLASSIC) {
        int x = key[INPUT_RIGHT] - key[INPUT_LEFT], y = key[INPUT_BRAKE] - key[INPUT_ACCEL];
        if (x || y) motion.heading = (int16_t)math_atan2(y * 65536, x * 65536);
        for (int i = 0; i <= INPUT_BRAKE; i++) key[i] = false;
    }
    if (foot && motion.heading < 0 && !key[INPUT_LEFT] && !key[INPUT_RIGHT] &&
        !key[INPUT_ACCEL] && !key[INPUT_BRAKE] && analog_walking())
        motion.heading = analog_heading();
    if (foot && motion.heading >= 0) {
        pad &= ~(PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT);
        key[INPUT_ACCEL] = true;
    }
    if (car) {
        if (!key[INPUT_LEFT] && !key[INPUT_RIGHT] && !(pad & (PAD_LEFT | PAD_RIGHT)))
            motion.steer = (int16_t)lroundf(analog_steer() * 1000);
        if (!key[INPUT_ACCEL] && !key[INPUT_BRAKE] && !(pad & (PAD_UP | PAD_DOWN)))
            motion.drive = (int16_t)lroundf(analog_drive() * 1000);
    }
    if (settings.layout == INPUT_CLASSIC || !mouse_input.left) mouse_aim = -1;
    else if (mouse_input.inside || (foot && mouse_aim >= 0)) {
        key[INPUT_FIRE] = true;
        if (foot && mouse_input.inside) {
            const Ped *d = ped_get(p->ped);
            int32_t sx = p->vp.cx, sy = p->vp.cy;
            if ((d->spr.z >> 16) + p->vp.height > 0)
                render_world_to_screen(d->spr.x, d->spr.y, d->spr.z, &sx, &sy);
            float dx = (aim_pointer_active ? aim_x : mouse_input.x) * p->vp.w - sx;
            float dy = (aim_pointer_active ? aim_y : mouse_input.y) * p->vp.h - sy;
            if (p->vp.squash) dy *= 1.2f;
            if (dx*dx + dy*dy >= 4.0f)
                mouse_aim = math_atan2((int)(dy * 65536), (int)(dx * 65536));
            else if (mouse_aim < 0)
                mouse_aim = d->spr.angle;
        }
        if (foot) motion.aim = (int16_t)mouse_aim;
    }
    static const uint32_t buttons[INPUT_ACTIONS] = {PAD_LEFT,PAD_RIGHT,PAD_UP,PAD_DOWN,PAD_B,PAD_A,PAD_X,PAD_Y,PAD_R,PAD_L};
    /* Populate the engine's existing input bindings from the union of the two
       devices. Releasing either device cannot release a shared action. */
    memcpy(held, raw, sizeof held);
    for (int i = 0; i < INPUT_ACTIONS; i++) held[settings.keys[i]] = 0;
    if (settings.layout == INPUT_MODERN)
        held[0x14b] = held[0x14d] = held[0x148] = held[0x150] = 0;
    for (int i = 0; i < INPUT_ACTIONS; i++)
        held[g_input_keys[i]] = key[i] || (pad & buttons[i]);
    input_feed_held(held);
    if (mouse_input.inside && mouse_input.wheel != 0)
        input_weapon_scroll(mouse_input.wheel > 0 ? 1 : -1);
}

static bool reload_checkpoint(CheckpointSlot slot)
{
    CheckpointInfo info = checkpoint_info(slot);
    if (!info.section) return true;
    if (clean_checkpoint_reload) {
        /* The Windows launcher starts a fresh guest, just like startup A/R.
           A replay verifies against a clean chapter, independent of globals
           left behind by a previously played or failed run. */
        exit_status = slot == CHECKPOINT_MANUAL ? APP_RELOAD_MANUAL : APP_RELOAD_AUTO;
        plat_log("OpenGTA: reopening the game to restore the selected save");
        return false;
    }
    game_run_end();
    if (front_screen.px) return start_saved_game(slot, info);
    return start_game(info.section, slot, false);
}

static bool failed_checkpoint(const uint8_t held[KEY_COUNT], uint32_t pad)
{
    checkpoint_error();
    atlas_prompt_begin(held, pad);
    return true;
}

bool app_frame(void)
{
    if (state == APP_FRONT) return front_step_frame();
    if (state == APP_GAME || state == APP_GAME_OVER || state == APP_CHECKPOINT_ERROR) {
        uint8_t held[KEY_COUNT] = {0};
        plat_keys(held);
        uint32_t pad = plat_pad(0);
        if (state == APP_CHECKPOINT_ERROR) {
            int answer = atlas_checkpoint_prompt(held, pad, true, alternate_save);
            if (answer == 1) {
                if (checkpoint_info(alternate_save).section) return reload_checkpoint(alternate_save);
                alternate_save = CHECKPOINT_NONE;
                atlas_prompt_begin(held, pad);
            }
            if (answer == 0) {
                wait_for_title_input = true;
                g_game.result = 7;
                g_game.quit = GAME_QUIT_ABANDON;
                return end_game();
            }
            return true;
        }
        if (state == APP_GAME_OVER) {
            int answer = atlas_checkpoint_prompt(held, pad, false, CHECKPOINT_AUTO);
            if (answer == 1) return reload_checkpoint(CHECKPOINT_AUTO);
            if (answer == 0) return end_game();
            return true;
        }
        if (checkpoint_restoring()) {
            /* Leave time for the host to draw the progress screen and handle
               window events. The cap also bounds the work with a virtual clock. */
            const double deadline = plat_time_ms() + 11.0;
            int limit = full_replay ? 48 : 256;
            for (int i = 0; i < limit && checkpoint_restoring(); i++) {
                audio_render(NULL, APP_AUDIO_RATE / APP_GAME_HZ * 3);
                if (game_run_step() == GAME_STEP_DONE) {
                    if (checkpoint_restore_ok() && g_game.quit == GAME_QUIT_END) return end_game();
                    plat_log("OpenGTA: chapter ended before the save could be verified");
                    return failed_checkpoint(held, pad);
                }
                if ((full_replay || (i & 7) == 7) && plat_time_ms() >= deadline) break;
            }
            if (checkpoint_restoring()) atlas_checkpoint_progress(checkpoint_percent());
            else if (!checkpoint_restore_ok()) {
                return failed_checkpoint(held, pad);
            } else {
                /* Reconcile the replayed held state with fresh physical input. */
                checkpoint_release_controls();
                input_flush_keys();
                input_reset_state();
                input_clear_host_held();
                game_present();
            }
            return true;
        }
        if (atlas_frame(held, pad)) {
            input_weapon_scroll(0);
            aim_pointer_active = false;
            if (atlas_saved_for_exit()) return false;
            CheckpointSlot slot = atlas_take_restore();
            if (slot != CHECKPOINT_NONE) return reload_checkpoint(slot);
            return true;
        }
        update_aim_pointer();
        game_input(held, pad);
        if (game_run_step() != GAME_STEP_DONE) return true;
        if (g_game.result == 3 && checkpoint_available(game_section)) {
            state = APP_GAME_OVER;
            atlas_prompt_begin(held, pad);
            return true;
        }
        return end_game();
    }
    uint16_t keys[16];
    int n = plat_key_presses(keys, 16);
    for (int i = 0; i < n; i++)
        if (keys[i] == 0x01) {   /* Esc: the viewer back to the frontend */
            end_viewer();
            return front_screen.px || init_front();
        }
    viewer_frame(viewer);
    return true;
}

int app_exit_status(void) { return exit_status; }

void app_exit(void)
{
    atlas_shutdown();
    if (viewer) end_viewer();
    if (state == APP_GAME || state == APP_GAME_OVER || state == APP_CHECKPOINT_ERROR) {
        g_game.present = NULL;
        game_run_end();
    }
    checkpoint_shutdown();
    if (front_screen.px) front_shutdown(&front);
    hires_front_init(0);
    free(front_screen.px);
    front_screen.px = NULL;
    exe_free();
}

void app_audio(float *out, unsigned frames)
{
    if (state == APP_GAME_OVER || state == APP_CHECKPOINT_ERROR ||
        (state == APP_GAME && (atlas_is_open() || checkpoint_restoring()))) {
        memset(out, 0, frames * 2 * sizeof *out);
        return;
    }
    audio_render(out, frames);
}

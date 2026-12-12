/* Exercise the app path with the Classics data and injected XInput readings. */
#include "app.h"
#include "atlas.h"
#include "audio/snd_internal.h"
#include "game/analog.h"
#include "game/car.h"
#include "game/carphys.h"
#include "game/checkpoint.h"
#include "settings.h"
#include "game/game.h"
#include "game/gmath.h"
#include "game/mission.h"
#include "game/mission_run.h"
#include "game/ped.h"
#include "game/player.h"
#include "game/trigger.h"
#include "hud/hud.h"
#include "platform.h"
#include "surface.h"
#include "vfs_host.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t keys[KEY_COUNT];
static unsigned frames;
static uint32_t map_center_sample, law_island_bridge_sample;
static uint32_t settings_row_sample;
static unsigned pin_route_pixels;
static uint8_t *saved;
static size_t saved_size;
static uint8_t saved_settings[32];
static size_t saved_settings_size;
static unsigned autosave_writes;
static bool stored_place_markers;
static uint32_t pad;
static bool steps_heard;
static double energy;
static float peak;
void plat_log(const char *msg) { puts(msg); }
uint32_t plat_pad(int player) { return pad; }
bool plat_keys(uint8_t out[KEY_COUNT]) { memcpy(out, keys, sizeof keys); return true; }
int plat_key_presses(uint16_t *codes, int cap) { return 0; }
void plat_set_frame_rate(double hz) {}
double plat_time_ms(void) { return 0; }
void plat_present(const uint32_t *pixels, int w, int h)
{
    frames++;
    if (w == 854 && h == 480) {
        settings_row_sample = pixels[265 * w + 46];
        map_center_sample = pixels[79 * w + 309];
        law_island_bridge_sample = pixels[200 * w + 546];
        pin_route_pixels = 0;
        for (int y = 55; y < 418; y++)
            for (int x = 0; x < w; x++)
                if (pixels[y*w + x] == surface_from_xrgb(0xffdb79) ||
                    pixels[y*w + x] == surface_from_xrgb(0xffb12b))
                    pin_route_pixels++;
    }
}
bool plat_param(const char *name, char *out, size_t size)
{
    if (strcmp(name, "mission") && strcmp(name, "wide") && strcmp(name, "stable_camera")) return false;
    snprintf(out, size, "1");
    return true;
}
uint8_t *plat_load_user_file(const char *name, size_t *size)
{
    if (!strcmp(name, "atlas-options.bin")) {
        uint8_t *options = malloc(1);
        if (options) { *options = 9; *size = 1; }
        return options;
    }
    if (saved_settings_size && !strcmp(name, "opengta-settings.bin")) {
        uint8_t *copy = malloc(saved_settings_size);
        if (copy) { memcpy(copy, saved_settings, saved_settings_size); *size = saved_settings_size; }
        return copy;
    }
    if (!saved || strcmp(name, "mission-checkpoint.bin")) return NULL;
    uint8_t *copy = malloc(saved_size);
    if (copy) { memcpy(copy, saved, saved_size); *size = saved_size; }
    return copy;
}
bool plat_save_user_file(const char *name, const void *data, size_t size)
{
    if (!strcmp(name, "opengta-settings.bin")) {
        if (size > sizeof saved_settings) return false;
        memcpy(saved_settings, data, size);
        saved_settings_size = size;
        return true;
    }
    if (!strcmp(name, "atlas-level-places.bin")) {
        const uint8_t *bytes = data;
        stored_place_markers = false;
        for (size_t i = 0; i < size; i++)
            stored_place_markers |= bytes[i] != 0;
        return true;
    }
    if (strcmp(name, "mission-checkpoint.bin")) return true;
    uint8_t *copy = realloc(saved, size);
    if (!copy) return false;
    saved = copy;
    saved_size = size;
    memcpy(saved, data, size);
    autosave_writes++;
    return true;
}

static void advance(int ticks)
{
    float samples[315*2];
    while (ticks--) {
        app_frame(); app_audio(samples, 315);
        steps_heard |= Snd_ShotIsPlaying(0) || Snd_ShotIsPlaying(1) || Snd_ShotIsPlaying(2);
        for (int i = 0; i < 630; i++) {
            energy += samples[i] * samples[i];
            if (fabsf(samples[i]) > peak) peak = fabsf(samples[i]);
        }
    }
}
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

int main(void)
{
    if (!vfs_mount_default()) { puts("SKIP: missing data"); return 0; }
    CHECK(app_init());
    advance(30);
    Player *pl = &g_players[g_player_local];
    Ped *p = ped_get(pl->ped);
    analog_pad.connected = true;
    analog_pad.y = 30000;
    int32_t start_y = p->spr.y;
    advance(12);
    CHECK(p->spr.angle == 512 && p->spr.y < start_y);
    analog_pad.x = 30000;
    advance(9);
    CHECK(p->spr.angle >= 380 && p->spr.angle <= 388);
    analog_pad = (AnalogPad){0};
    advance(9);
    CHECK(p->speed == 0);

    CHECK(settings.autosave);
    CHECK(energy > 1 && Music_State() == 4 && Music_StreamVolume() > 0);
    steps_heard = false;
    peak = 0;
    int32_t start_x = p->spr.x;
    keys[0x14d] = 1;
    analog_pad = (AnalogPad){.connected = true, .x = -30000};
    advance(36);
    CHECK(p->spr.angle == 256 && p->spr.x > start_x);
    CHECK(steps_heard && peak > 0.01f);
    keys[0x14d] = 0;
    analog_pad = (AnalogPad){0};
    mouse_input = (MouseInput){.x = 0.5f, .y = 0.25f, .inside = true, .left = true};
    advance(6);
    CHECK(motion.aim >= 508 && motion.aim <= 516 && p->firing);
    int16_t hold_aim = motion.aim;
    mouse_input.inside = false;
    keys[0x14d] = 1;
    advance(6);
    CHECK(motion.aim == hold_aim && motion.heading == 256 && p->firing);
    keys[0x14d] = 0;
    mouse_input.inside = true;
    pad = PAD_A;
    advance(6);
    mouse_input.left = false;
    advance(6);
    CHECK(p->firing);
    pad = 0;
    advance(6);
    CHECK(!p->firing);
    settings.mouse_sensitivity = 150;
    mouse_input.x = 0.6f;
    advance(1);
    static uint32_t pointer_pixels[854*480];
    app_draw_pointer(pointer_pixels,854,480);
    CHECK(pointer_pixels[120*854 + (int)(0.65f*854) + 5] == surface_from_xrgb(0xff5252));
    settings_write();
    settings_load(false);
    CHECK(settings.mouse_sensitivity == 150);
    settings.mouse_sensitivity = MOUSE_SENS_DEFAULT;
    mouse_input.x = 0.5f;
    keys[0x14d] = 1;
    advance(6);
    game_mission_passed_hook();
    advance(3);
    keys[0x14d] = 0;
    CHECK(checkpoint_available(1));
    CheckpointInfo info = checkpoint_info(CHECKPOINT_AUTO);
    uint32_t saved_seed = g_crt_rand_seed;
    CHECK(info.has_initial_state && info.pager_sub > 0 && info.pager_px > 0);
    CameraTarget saved_pos = player_view_target(g_player_local);
    keys[0x148] = 1;
    advance(30);
    keys[0x148] = 0;
    /* A failed script process must leave the last completed job's save alone. */
    unsigned completed_writes = autosave_writes;
    int proc = MISSION_PROCESSES - 1;
    int fail_command = g_mission.ncommands;
    CHECK(fail_command < MISSION_COMMANDS);
    g_mission.commands[fail_command] = (MissionCommand){.op = 0x0a, .a = 2};
    g_mission.cur = proc;
    g_mission.owner[proc] = -1;
    g_mission.active[proc] = 1;
    g_mission.pc[proc] = fail_command;
    mission_step_process();
    CHECK(g_mission.result[proc] == 2 && !g_mission.active[proc]);
    advance(3);
    CHECK(autosave_writes == completed_writes);
    game_request_end(3);
    advance(1);
    g_crt_rand_seed = 0xdeadbeefu;
    hud_set_pager_timing(4, 3);
    pl->cam.comfort_lens = 112 * 256;
    pl->cam.comfort_hold = 40;
    keys[0x1c] = 1;
    advance(1);
    keys[0x1c] = 0;
    for (int i = 0; i < 180 && checkpoint_restoring(); i++) advance(1);
    CHECK(checkpoint_restore_ok());
    CHECK(autosave_writes == completed_writes);
    uint8_t pager_sub, pager_px;
    hud_get_pager_timing(&pager_sub, &pager_px);
    CHECK(pager_sub == info.pager_sub && pager_px == info.pager_px && g_crt_rand_seed == saved_seed);
    CameraTarget loaded_pos = player_view_target(g_player_local);
    CHECK(loaded_pos.x == saved_pos.x && loaded_pos.y == saved_pos.y);
    printf("Restored on-foot progress at (%d, %d)\n", loaded_pos.x >> 16, loaded_pos.y >> 16);
    advance(9);
    game_mission_passed_hook();
    advance(3);
    saved_pos = player_view_target(g_player_local);
    game_request_end(3);
    advance(1);
    keys[0x1c] = 1;
    advance(1);
    keys[0x1c] = 0;
    for (int i = 0; i < 180 && checkpoint_restoring(); i++) advance(1);
    CHECK(checkpoint_restore_ok());
    loaded_pos = player_view_target(g_player_local);
    CHECK(loaded_pos.x == saved_pos.x && loaded_pos.y == saved_pos.y);
    p = ped_get(pl->ped);

    player_add_ammo(g_player_local, 1, 10);
    player_add_ammo(g_player_local, 2, 10);
    player_select_weapon(g_player_local, 1);
    mouse_input.wheel = 1;
    advance(1);
    mouse_input.wheel = 0;
    advance(6);
    CHECK(pl->weapon == 2);
    mouse_input.wheel = -1;
    advance(1);
    mouse_input.wheel = 0;
    advance(6);
    CHECK(pl->weapon == 1);
    player_clear_weapons(g_player_local);

    keys[1] = 1;
    advance(1);
    keys[1] = 0;
    mouse_input = (MouseInput){.x = 0.3f, .y = 265.0f/480, .inside = true};
    app_pointer_activity(true, false, false);
    advance(1);
    CHECK(settings_row_sample == surface_from_xrgb(0x345466));
    keys[1] = 1;
    advance(1);
    keys[1] = 0;
    app_pointer_activity(false, false, true);

    int car = -1;
    int64_t best = INT64_MAX;
    for (int i = 0; i < g_cars_count; i++) {
        Car *c = car_get(i);
        if (c->status == -1 || !c->info || c->vtype == 3 || c->info[0xaa] > 5) continue;
        int64_t dx = (p->spr.x - c->spr.x) >> 16, dy = (p->spr.y - c->spr.y) >> 16;
        if (dx*dx + dy*dy < best) { best = dx*dx + dy*dy; car = i; }
    }
    CHECK(car >= 0);
    Car *c = car_get(car);
    c->driver = pl->ped;
    p->car = car;
    p->state = 7;
    c->unk88 = 1;
    pl->ctl_kind = PLAYER_IN_CAR; pl->ctl_id = car;
    pl->view_kind = CAM_TARGET_CAR; pl->view_id = car;
    car_set_physics_control(car);
    carphys_begin(car);
    analog_pad = (AnalogPad){.connected = true, .rt = 76};
    advance(6);
    /* The collision stage clears thrust_in after integrating the force.
       Sample the same control stage on a copy before that clear. */
    Car probe = *c;
    car_apply_player_controls(&probe);
    float partial = probe.thrust_in;
    analog_pad.rt = 255;
    advance(6);
    probe = *c;
    car_apply_player_controls(&probe);
    float full = probe.thrust_in;
    printf("RT 76/255 thrust %.4f, RT 255/255 thrust %.4f\n", partial, full);
    CHECK(full > 0 && fabs(partial / full - (60.0/239.0)) < 0.005);
    analog_pad.rt = 76;
    keys[0x11] = 1;
    advance(6);
    probe = *c;
    car_apply_player_controls(&probe);
    CHECK(fabs(probe.thrust_in - full) < 0.01);
    keys[0x11] = 0;
    analog_pad.rt = 0;
    advance(6);
    probe = *c;
    car_apply_player_controls(&probe);
    CHECK(probe.thrust_in == 0);
    analog_pad.lt = 100;
    advance(6);
    probe = *c;
    car_apply_player_controls(&probe);
    partial = probe.thrust_in;
    analog_pad.lt = 255;
    advance(6);
    probe = *c;
    car_apply_player_controls(&probe);
    CHECK(probe.thrust_in < 0 && fabs(partial / probe.thrust_in - 84.0/239.0) < 0.005);
    int zoom_at_rest = pl->vp.zoom, widest = zoom_at_rest;
    analog_pad.lt = 0;
    analog_pad.rt = 255;
    for (int f = 0; f < 40; f++) {
        advance(3);
        if (pl->vp.zoom < widest) widest = pl->vp.zoom;
    }
    printf("Camera zoom at start %d, widest while driving %d\n", zoom_at_rest, widest);
    CHECK(widest < zoom_at_rest - 5);
    int32_t x, y, z;
    snd_listener(&x, &y, &z);
    CHECK(x == c->spr.x && y == c->spr.y && x != 0);

    /* Isolate this actual car's loop with the listener registered by app_init.
       Measure the mixed original bank with the engine stopped and idling. */
    Snd_SetMusicEnabled(false);
    Snd_StopAll();
    mss_end_sample(snd.talk);
    Snd_Reset(1);
    for (int i = 0; i < 5; i++) Snd_ClearEmitterA(i);
    for (int i = 0; i < 4; i++) Snd_ClearEmitterB(i);
    Snd_DisableAlarmLoop();
    SndCar record;
    car_fill_snd(car, &record);
    record.speed = 0; record.siren = 0; record.skid = 0; record.skid_flag = 0;
    record.radio = 0; record.convertible = 0;
    record.engine_off = record.damage = record.burning = record.horn_time = 0;
    SndWorld world = {.ncars = 1, .cars = &record, .player_kind = 2, .view_kind = 2};
    for (int i = 0; i < 4; i++) world.cranes[i].state = 9;
    Snd_SetWorld(&world);
    float samples[315*2];
    double energy[2] = {0,0};
    for (int on = 0; on <= 1; on++) {
        record.engine_on = on;
        for (int tick = 0; tick < 10; tick++) {
            Snd_UpdateGame();
            audio_render(samples, 315);
            if (tick > 2)
                for (int i = 0; i < 630; i++) energy[on] += samples[i]*samples[i];
        }
    }
    printf("Engine off/on RMS %.6f / %.6f\n", sqrt(energy[0]/4410), sqrt(energy[1]/4410));
    CHECK(energy[1] > energy[0] + 0.01 && frames > 0);
    Snd_SetWorld(NULL);

    /* The Liberty City route crosses a row of roof blocks on a lower road. */
    p->spr.x = (42 * 64 + 32) * 65536;
    p->spr.y = (4 * 64 + 32) * 65536;
    p->spr.z = 255 * 65536;
    player_set_controlled(g_player_local, PLAYER_ON_FOOT, p->id);
    player_set_view_target(g_player_local, CAM_TARGET_PED, p->id);
    hud_arrow_to_pos(42 * 64 + 32, 17 * 64 + 32, 255);
    hud_update();
    keys[0x32] = 1;
    advance(1);
    keys[0x32] = 0;
    keys[0x0c] = 1; /* Point-sample the route at 1x. */
    keys[4] = 1; /* Navigator */
    advance(1);
    keys[0x0c] = 0;
    CHECK(map_center_sample == surface_from_xrgb(0xe9b9ff));

    /* Both ends of the Law Island bridge have sloped pavement between the
       street and the raised deck. The route must run over the deck at y=99. */
    keys[4] = 0;
    advance(1);
    p->spr.x = (215 * 64 + 32) * 65536;
    p->spr.y = (113 * 64 + 32) * 65536;
    hud_arrow_to_pos(215 * 64 + 32, 84 * 64 + 32, 255);
    hud_update();
    keys[0x2e] = 1; /* Centre on player. */
    keys[4] = 1;
    advance(1);
    CHECK(law_island_bridge_sample == surface_from_xrgb(0xc56cff));

    /* At (81,206) an isolated upper road sits over a connected street.
       A pin from the street should resolve to its reachable lower deck. */
    keys[0x2e] = keys[4] = 0;
    advance(1);
    p->spr.x = (75 * 64 + 32) * 65536;
    p->spr.y = (206 * 64 + 32) * 65536;
    hud_update();
    keys[0x2e] = keys[0x14] = 1; /* Centre and hide mission markers. */
    advance(1);
    keys[0x2e] = keys[0x14] = 0;
    keys[0x14d] = 1;
    advance(6);
    keys[0x14d] = 0;
    keys[0x0d] = 1; /* Zoom in so the route extends past the marker icons. */
    advance(1);
    keys[0x0d] = 0;
    keys[0x1c] = 1;
    advance(1);
    CHECK(pin_route_pixels > 0);
    keys[0x1c] = 0;
    keys[0x22] = 1; /* Leave a place marker before completing the level. */
    advance(1);
    CHECK(stored_place_markers);
    keys[0x22] = 0;
    keys[0x32] = 1;
    advance(1);
    keys[0x32] = 0;
    const Trigger *paint_shop = NULL;
    for (int i = 0; i < g_mrt.ntriggers && !paint_shop; i++) {
        const Trigger *t = trigger_get(i);
        if (t->kind == 3 && t->state != TRIG_DEAD) paint_shop = t;
    }
    CHECK(paint_shop);
    p->spr.x = ((paint_shop->x+6)*64+32) * 65536;
    p->spr.y = (paint_shop->y*64+32) * 65536;
    player_control_view_target(g_player_local);
    hud_update();
    atlas_minimap(pointer_pixels,854,480);
    bool shop_drawn = false;
    for (int y = 250; y < 464; y++)
        shop_drawn |= pointer_pixels[y*854 + 50] == surface_from_xrgb(0xc2e971);
    CHECK(shop_drawn);
    game_request_end(1);
    for (int i = 0; i < 12 && stored_place_markers; i++) advance(1);
    CHECK(!stored_place_markers);
    app_exit();
    free(saved);
    puts("PASS: direct walking, trigger force, release, listener and engine audio");
    return 0;
}

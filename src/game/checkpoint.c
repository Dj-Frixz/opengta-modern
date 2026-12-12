#include "checkpoint.h"
#include "../platform.h"
#include "../settings.h"
#include "../render/camera.h"
#include "analog.h"
#include "game.h"
#include "mission.h"
#include "player.h"
#include "ped.h"
#include "traffic.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Reconstruct the mission on a fresh map by replaying simulation inputs. Save
   after the entire frame has run, including the script's updated process PC. */
enum { MAX_RUNS = 262144, LEGACY_VERSION = 1, VERSION = 2, RELEASE_CONTROLS = 1 };
typedef struct {
    uint32_t word;
    int16_t heading, aim, steer, drive;
    uint8_t camera, flags;
    uint16_t count;
} Run;
typedef struct {
    uint32_t version, section, width, runs, frames;
    int32_t x, y, z, score;
    uint32_t script;
} Header;
typedef struct {
    uint32_t random_seed;
    uint8_t camera, pager_sub, pager_px, reserved;
} InitialState;
_Static_assert(sizeof(InitialState) == 8, "checkpoint initial state layout");
_Static_assert(sizeof(Run) == 16 && sizeof(Header) == 40, "checkpoint layout");

static const char *checkpoint_filename(CheckpointSlot slot)
{
    return slot == CHECKPOINT_MANUAL ? "suspend-checkpoint.bin" : "mission-checkpoint.bin";
}
static Header saved;
static InitialState chapter_start;
static Run *runs;
static unsigned used, capacity, cursor, repeat, ticks;
static int section, screen_width;
static bool pending, playing, finished, valid, overflow, active, release_controls;

static bool file_valid(const void *data, size_t n, Header *out, InitialState *initial)
{
    if (!data || n < sizeof *out) return false;
    memcpy(out, data, sizeof *out);
    size_t offset = sizeof *out;
    if (out->version == VERSION) {
        if (n < offset + sizeof *initial) return false;
        memcpy(initial, (const uint8_t *)data + offset, sizeof *initial);
        if (initial->camera > VIEW_FIXED || initial->pager_sub > 4 ||
            initial->pager_px < 1 || initial->pager_px > 3 || initial->reserved) return false;
        offset += sizeof *initial;
    } else if (out->version != LEGACY_VERSION) {
        return false;
    }
    if (out->section == 0 || out->section > 32767 ||
        (out->width != 640 && out->width != 854) || !out->runs || out->runs > MAX_RUNS ||
        n != offset + sizeof(Run) * out->runs) return false;
    const Run *r = (const Run *)((const uint8_t *)data + offset);
    uint64_t total = 0;
    for (unsigned i = 0; i < out->runs; i++) {
        if (!r[i].count || r[i].flags > RELEASE_CONTROLS || r[i].camera > VIEW_FIXED || r[i].heading < -1 || r[i].heading > 1023 ||
            r[i].aim < -1 || r[i].aim > 1023 || abs(r[i].steer) > 1000 || abs(r[i].drive) > 1000)
            return false;
        total += r[i].count;
    }
    return total == out->frames && total <= 300000u;
}

CheckpointInfo checkpoint_info(CheckpointSlot slot)
{
    CheckpointInfo info = {0};
    if (slot == CHECKPOINT_NONE) return info;
    Header h;
    size_t n = 0;
    uint8_t *p = plat_load_user_file(checkpoint_filename(slot), &n);
    InitialState initial;
    if (file_valid(p, n, &h, &initial)) {
        info.section = (int)h.section;
        info.width = (int)h.width;
        if (h.version == VERSION) {
            info.has_initial_state = true;
            info.random_seed = initial.random_seed;
            info.camera = initial.camera;
            info.pager_sub = initial.pager_sub;
            info.pager_px = initial.pager_px;
        } else {
            info.camera = p[sizeof h + offsetof(Run, camera)];
        }
    }
    free(p);
    return info;
}

bool checkpoint_available(int s) { return s > 0 && s == checkpoint_info(CHECKPOINT_AUTO).section; }
bool checkpoint_restoring(void) { return playing; }
bool checkpoint_skip_render(void) { return playing && ticks < saved.frames; }
bool checkpoint_restore_ok(void) { return finished && valid; }
int checkpoint_percent(void) { return saved.frames ? (int)(100u * ticks / saved.frames) : 0; }

void checkpoint_begin(int s, int width, CheckpointSlot slot, CheckpointInfo initial)
{
    chapter_start = (InitialState){
        .random_seed = initial.random_seed, .camera = initial.camera,
        .pager_sub = initial.pager_sub, .pager_px = initial.pager_px,
    };
    section = s;
    screen_width = width;
    used = cursor = repeat = ticks = 0;
    active = s > 0 && g_player_count == 1 && !g_game.opt.demo && !g_game.opt.opt5031f0;
    pending = playing = finished = valid = overflow = release_controls = false;
    if (slot == CHECKPOINT_NONE || !active) return;
    size_t n = 0;
    uint8_t *p = plat_load_user_file(checkpoint_filename(slot), &n);
    InitialState stored_start;
    if (file_valid(p, n, &saved, &stored_start) && saved.section == (unsigned)s && saved.width == (unsigned)width) {
        Run *loaded = realloc(runs, saved.runs * sizeof *runs);
        if (loaded) {
            runs = loaded;
            capacity = used = saved.runs;
            size_t offset = sizeof saved;
            if (saved.version == VERSION) offset += sizeof stored_start;
            memcpy(runs, p + offset, used * sizeof *runs);
            playing = true;
            char message[128];
            snprintf(message, sizeof message, "OpenGTA: restoring %s for chapter %u (%u frames)",
                     slot == CHECKPOINT_MANUAL ? "manual save" : "mission autosave", saved.section, saved.frames);
            plat_log(message);
        }
    }
    free(p);
}

void checkpoint_release_controls(void) { release_controls = true; }

static void release_player_input(void)
{
    Player *p = &g_players[g_player_local];
    memset(p->ctl, 0, sizeof p->ctl);
    ped_stop_firing(&p->ctl_kind);
    if (p->ctl_kind == PLAYER_IN_CAR) car_set_horn_by_id(p->ctl_id, 0);
}

void checkpoint_control(uint32_t *word)
{
    bool released = release_controls;
    if (release_controls) {
        release_player_input();
        release_controls = false;
    }
    if (!active || overflow) return;
    if (playing) {
        const Run *r = &runs[cursor];
        if (r->flags & RELEASE_CONTROLS) release_player_input();
        *word = r->word;
        motion = (MotionInput){r->heading, r->aim, r->steer, r->drive};
        camera_set_stable(r->camera != VIEW_CLASSIC);
        camera_set_fixed_wide(r->camera == VIEW_FIXED);
        if (++repeat == r->count) { cursor++; repeat = 0; }
        ticks++;
        return;
    }
    if (ticks >= 300000u) { overflow = true; return; }
    Run current = {*word, motion.heading, motion.aim, motion.steer, motion.drive,
                   settings.camera, released ? RELEASE_CONTROLS : 0, 1};
    if (used && runs[used-1].count < UINT16_MAX &&
        !memcmp(&current, &runs[used-1], offsetof(Run, count))) {
        runs[used-1].count++;
    } else {
        if (used == capacity) {
            unsigned next = capacity ? capacity * 2 : 512;
            if (next > MAX_RUNS) next = MAX_RUNS;
            Run *p = next > capacity ? realloc(runs, next * sizeof *runs) : NULL;
            if (!p) { overflow = true; return; }
            runs = p;
            capacity = next;
        }
        runs[used++] = current;
    }
    ticks++;
}

void checkpoint_mission_passed(void) { pending = active && !playing && settings.autosave; }

static uint32_t script_signature(void)
{
    uint32_t h = 2166136261u;
    for (int i = 0; i < MISSION_PROCESSES; i++) {
        h = (h ^ (uint16_t)g_mission.pc[i]) * 16777619u;
        h = (h ^ (uint16_t)g_mission.result[i]) * 16777619u;
        h = (h ^ (uint8_t)g_mission.active[i]) * 16777619u;
    }
    return (h ^ (uint8_t)g_players[g_player_local].lives) * 16777619u;
}

static bool write_checkpoint(CheckpointSlot slot)
{
    if (!active || playing || overflow || !used) return false;
    CameraTarget p = player_view_target(g_player_local);
    Header h = {VERSION, section, screen_width, used, ticks, p.x, p.y, p.z, player_get_score(g_player_local), script_signature()};
    size_t n = sizeof h + sizeof chapter_start + used * sizeof *runs;
    uint8_t *data = malloc(n);
    if (!data) return false;
    memcpy(data, &h, sizeof h);
    memcpy(data + sizeof h, &chapter_start, sizeof chapter_start);
    memcpy(data + sizeof h + sizeof chapter_start, runs, used * sizeof *runs);
    bool written = plat_save_user_file(checkpoint_filename(slot), data, n);
    free(data);
    return written;
}

bool checkpoint_save_manual(void) { return write_checkpoint(CHECKPOINT_MANUAL); }

void checkpoint_after_frame(void)
{
    if (!active) return;
    if (playing && cursor == used) {
        playing = false;
        finished = true;
        CameraTarget p = player_view_target(g_player_local);
        int32_t score = player_get_score(g_player_local);
        uint32_t script = script_signature();
        valid = p.x == saved.x && p.y == saved.y && p.z == saved.z &&
                score == saved.score && script == saved.script;
        if (!valid) {
            char message[192];
            snprintf(message, sizeof message,
                     "OpenGTA: save replay diverged (position %s, score %s, mission state %s)",
                     p.x == saved.x && p.y == saved.y && p.z == saved.z ? "matches" : "differs",
                     score == saved.score ? "matches" : "differs", script == saved.script ? "matches" : "differs");
            plat_log(message);
            overflow = true;
        } else {
            plat_log("OpenGTA: save restored");
        }
        settings_camera();
    }
    if (!pending) return;
    pending = false;
    if (!write_checkpoint(CHECKPOINT_AUTO)) plat_log("OpenGTA: could not write autosave");
}

void checkpoint_shutdown(void)
{
    free(runs);
    runs = NULL;
    capacity = used = 0;
    active = playing = false;
}

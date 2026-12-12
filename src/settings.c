#include "settings.h"
#include "audio/audio.h"
#include "render/camera.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

GameSettings settings;
static const int modern_keys[INPUT_ACTIONS] = {0x1e, 0x20, 0x11, 0x1f, 0x39, 0x1c, 0x21, 0x12, 0x2c, 0x0f};
static const int classic_keys[INPUT_ACTIONS] = {0x14b, 0x14d, 0x148, 0x150, 0x39, 0x1c, 0x1d, 0x2d, 0x2c, 0x0f};
static const char *const action_names[] = {"Left", "Right", "Forward", "Back", "Jump / handbrake",
    "Fire", "Enter / exit vehicle", "Horn / special", "Next weapon", "Previous weapon"};

enum { LEGACY_SETTINGS_BYTES = 6 + INPUT_ACTIONS * 2, SUBTITLE_SETTINGS_BYTES = LEGACY_SETTINGS_BYTES + 1,
       SETTINGS_BYTES = SUBTITLE_SETTINGS_BYTES + 1 };
static const char filename[] = "opengta-settings.bin";

void settings_layout(int layout)
{
    settings.layout = layout;
    if (layout == INPUT_CUSTOM) return;
    const int *source = layout == INPUT_CLASSIC ? classic_keys : modern_keys;
    for (int i = 0; i < INPUT_ACTIONS; i++) settings.keys[i] = source[i];
}

static bool valid_key(int key)
{
    return key > 0 && key < KEY_COUNT && key != 0x32 && key != 0x01 &&
           key != 0x3b && key != 0x3f && key != 0x44 && key != 0x58;
}

bool settings_bind(int action, int code)
{
    if (!valid_key(code)) return false;
    for (int i = 0; i < INPUT_ACTIONS; i++) {
        if (i != action && settings.keys[i] == code) settings.keys[i] = settings.keys[action];
    }
    settings.keys[action] = code;
    return true;
}

void settings_load(bool classic)
{
    settings = (GameSettings){.effects = 7, .music = 7, .camera = classic ? VIEW_CLASSIC : VIEW_SMOOTH,
                              .mouse_sensitivity = MOUSE_SENS_DEFAULT, .autosave = true, .extended_subtitles = true};
    settings_layout(classic ? INPUT_CLASSIC : INPUT_MODERN);
    size_t bytes = 0;
    uint8_t *p = plat_load_user_file(filename, &bytes);
    bool mouse_format = p && bytes == SETTINGS_BYTES && p[0] == 3 &&
                        p[SUBTITLE_SETTINGS_BYTES] >= MOUSE_SENS_MIN &&
                        p[SUBTITLE_SETTINGS_BYTES] <= MOUSE_SENS_MAX;
    bool extended_format = (mouse_format || (p && bytes == SUBTITLE_SETTINGS_BYTES && p[0] == 2)) &&
                           p[LEGACY_SETTINGS_BYTES] <= 1;
    if ((extended_format || (p && bytes == LEGACY_SETTINGS_BYTES && p[0] == 1)) &&
        p[1] <= INPUT_CUSTOM && p[2] <= VIEW_FIXED &&
        p[3] <= 7 && p[4] <= 7 && p[5] <= 1) {
        settings_layout(p[1]);
        settings.camera = p[2]; settings.effects = p[3];
        settings.music = p[4]; settings.autosave = p[5];
        if (extended_format) settings.extended_subtitles = p[LEGACY_SETTINGS_BYTES];
        if (mouse_format) settings.mouse_sensitivity = p[SUBTITLE_SETTINGS_BYTES];
        if (settings.layout == INPUT_CUSTOM) {
            for (int i = 0; i < INPUT_ACTIONS; i++) {
                uint16_t code = p[6+i*2] | p[7+i*2] << 8;
                if (valid_key(code)) settings.keys[i] = code;
            }
        }
    }
    free(p);
    static const char *const params[] = {"left","right","accelerate","brake","action","fire","enter","horn","next","previous"};
    for (int i = 0; i < INPUT_ACTIONS; i++) {
        char name[32], value[16], *end;
        snprintf(name, sizeof name, "key_%s", params[i]);
        if (plat_param(name, value, sizeof value)) {
            long k = strtol(value, &end, 0);
            if (*value && !*end && k > 0 && k < KEY_COUNT && settings_bind(i, (int)k))
                settings.layout = INPUT_CUSTOM;
        }
    }
}

void settings_write(void)
{
    uint8_t p[SETTINGS_BYTES] = {3, settings.layout, settings.camera, settings.effects,
                               settings.music, settings.autosave};
    for (int i = 0; i < INPUT_ACTIONS; i++) {
        p[6+i*2] = settings.keys[i];
        p[7+i*2] = settings.keys[i] >> 8;
    }
    p[LEGACY_SETTINGS_BYTES] = settings.extended_subtitles;
    p[SUBTITLE_SETTINGS_BYTES] = settings.mouse_sensitivity;
    if (!plat_save_user_file(filename, p, sizeof p)) plat_log("OpenGTA: could not save settings");
}

void settings_audio(void)
{
    if (!settings.effects) {
        Snd_StopAllLoops();
        Snd_StopAllShots();
        Snd_MenuStop();
        Snd_VoiceStop();
    }
    Snd_SetSfxEnabled(settings.effects > 0);
    Snd_SetMusicEnabled(settings.music > 0);
    Snd_SetMusicVolume(settings.music);
    Snd_SetSfxVolume(settings.effects);
    if (!settings.music) Music_StopSavePos();
}

void settings_camera(void)
{
    camera_set_stable(settings.camera != VIEW_CLASSIC);
    camera_set_fixed_wide(settings.camera == VIEW_FIXED);
}

const char *settings_action_name(int action) { return action_names[action]; }

const char *settings_key_name(int key, char name[16])
{
    if (key >= 0x10 && key <= 0x19) { name[0] = "QWERTYUIOP"[key-0x10]; name[1] = 0; return name; }
    if (key >= 0x1e && key <= 0x26) { name[0] = "ASDFGHJKL"[key-0x1e]; name[1] = 0; return name; }
    if (key >= 0x2c && key <= 0x32) { name[0] = "ZXCVBNM"[key-0x2c]; name[1] = 0; return name; }
    switch (key) {
    case 0x14b: return "Left arrow";
    case 0x14d: return "Right arrow";
    case 0x148: return "Up arrow";
    case 0x150: return "Down arrow";
    case 0x1c: return "Enter";
    case 0x39: return "Space";
    case 0x1d: return "Left Ctrl";
    case 0x0f: return "Tab";
    default: snprintf(name, 16, "Key %03X", key); return name;
    }
}

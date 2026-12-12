#pragma once
#include "game/input.h"

enum InputLayout { INPUT_MODERN, INPUT_CLASSIC, INPUT_CUSTOM };
enum { MOUSE_SENS_MIN = 50, MOUSE_SENS_DEFAULT = 100, MOUSE_SENS_MAX = 200, MOUSE_SENS_STEP = 10 };
enum ViewMode { VIEW_CLASSIC, VIEW_SMOOTH, VIEW_FIXED };
typedef struct {
    int layout, camera, effects, music, mouse_sensitivity;
    bool autosave, extended_subtitles;
    uint16_t keys[INPUT_ACTIONS];
} GameSettings;

extern GameSettings settings;
void settings_load(bool classic);
void settings_write(void);
void settings_layout(int layout);
void settings_audio(void);
void settings_camera(void);
const char *settings_action_name(int action);
const char *settings_key_name(int key, char name[16]);
bool settings_bind(int action, int code);

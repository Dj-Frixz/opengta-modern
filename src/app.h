/* The application: one call per frame from the platform backend. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* The frontend paces its loop at one frame per 35 ms (WinMain 0x437230 sleeps the rest of 35 ms); the
   game waits for 3 ticks of the 70 Hz sound timer per frame (Game_Run 0x4148a0): the app runs at 70 Hz
   in game, one tick per call. */
#define APP_FRAME_HZ (1000.0 / 35.0)
#define APP_GAME_HZ 70.0
#define APP_AUDIO_RATE 22050

bool app_init(void);        /* the file layer is mounted; false = fatal (already logged) */
bool app_frame(void);       /* false = quit */
/* Relaunch requests consumed by tools/windows-launcher/restart.go. */
enum { APP_RELOAD_MANUAL = 42, APP_RELOAD_AUTO = 43 };
int app_exit_status(void);
void app_exit(void);
/* Stereo float at APP_AUDIO_RATE: the frame's share of the mix (called after app_frame). */
void app_audio(float *out, unsigned frames);

void app_pointer_activity(bool mouse, bool controller, bool keyboard);
bool app_hide_system_cursor(void);
void app_draw_pointer(uint32_t *pixels, int w, int h);
void app_draw_ui_pointer(uint32_t *pixels, int w, int h);
void app_draw_map_hand(uint32_t *pixels, int w, int h, bool grabbing);
bool app_using_mouse(void);
bool app_using_controller(void);

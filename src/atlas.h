#pragma once
#include "platform.h"
#include "game/checkpoint.h"
void atlas_reset(void);
void atlas_level_begin(int section, bool resume);
void atlas_level_end(void);
bool atlas_frame(uint8_t held[KEY_COUNT], uint32_t pad);
bool atlas_is_open(void);
void atlas_shutdown(void);

void atlas_minimap(uint32_t *px, int w, int h);

CheckpointSlot atlas_take_restore(void);
bool atlas_saved_for_exit(void);
void atlas_prompt_begin(const uint8_t keys[KEY_COUNT], uint32_t pad);
int atlas_checkpoint_prompt(const uint8_t keys[KEY_COUNT], uint32_t pad, bool error, CheckpointSlot alternate);
void atlas_checkpoint_progress(int percent);

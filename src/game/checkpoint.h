#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { CHECKPOINT_NONE, CHECKPOINT_AUTO, CHECKPOINT_MANUAL } CheckpointSlot;
typedef struct {
    int section, width, camera;
    bool has_initial_state;
    uint32_t random_seed;
    uint8_t pager_sub, pager_px;
} CheckpointInfo;
void checkpoint_begin(int section, int width, CheckpointSlot slot, CheckpointInfo initial);
void checkpoint_control(uint32_t *word);
void checkpoint_release_controls(void);
void checkpoint_mission_passed(void);
void checkpoint_after_frame(void);
CheckpointInfo checkpoint_info(CheckpointSlot slot);
bool checkpoint_save_manual(void);
bool checkpoint_skip_render(void);
bool checkpoint_restoring(void);
bool checkpoint_available(int section);
bool checkpoint_restore_ok(void);
int checkpoint_percent(void);
void checkpoint_shutdown(void);

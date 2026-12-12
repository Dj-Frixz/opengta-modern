#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int16_t x, y;
    uint8_t lt, rt, dpad;
    bool connected;
} AnalogPad;

extern AnalogPad analog_pad;
bool analog_active(void);
bool analog_walking(void);
int analog_heading(void);
float analog_steer(void);
float analog_drive(void);

/* Resolved on each host frame and recorded at the simulation boundary.
   Headings use the engine's 1024-step circle, with -1 for no override.
   Drive and steering are signed thousandths of full input. */
typedef struct { int16_t heading, aim, steer, drive; } MotionInput;
extern MotionInput motion;

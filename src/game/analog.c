#include "analog.h"
#include "gmath.h"
#include <stdlib.h>

AnalogPad analog_pad;
MotionInput motion = {.heading = -1, .aim = -1};
enum { STICK_DEAD = 7849, TRIGGER_DEAD = 16 };

bool analog_active(void) { return analog_pad.connected; }

bool analog_walking(void)
{
    int64_t x = analog_pad.x, y = analog_pad.y;
    return analog_active() && x*x + y*y > STICK_DEAD * STICK_DEAD;
}

int analog_heading(void)
{
    /* math_atan2 expects 16.16 coordinates, increasing south and east. */
    return math_atan2(-analog_pad.y * 32768, analog_pad.x * 32768);
}

float analog_steer(void)
{
    int x = analog_pad.x, distance = abs(x) - STICK_DEAD;
    if (!analog_active() || distance <= 0) return 0;
    return (float)(x < 0 ? -distance : distance) / ((x < 0 ? 32768 : 32767) - STICK_DEAD);
}

float analog_drive(void)
{
    if (!analog_active()) return 0;
    int rt = analog_pad.rt, lt = analog_pad.lt;
    rt = rt > TRIGGER_DEAD ? rt - TRIGGER_DEAD : 0;
    lt = lt > TRIGGER_DEAD ? lt - TRIGGER_DEAD : 0;
    return (rt - lt) / (float)(255 - TRIGGER_DEAD);
}

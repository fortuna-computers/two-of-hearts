/* What the user chose for the keyboards and mice: /dev/keyboard/settings and /dev/mouse/settings, kept through
 * restarts. For the files of the module input. Full description: doc/internals/input.md */
#ifndef INPUT_SETTINGS_H
#define INPUT_SETTINGS_H

#include "input/layout.h"
#include "part.h"
#include "platform.h"
#include "resolver/resource.h"

/* The module's lock. Ready before input_settings_init. */
extern Lock input_lock;

typedef struct {
    char layout[sizeof((KeyLayout *)0)->setting]; /* what input_layout gives, by its setting */
    unsigned repeat_delay; /* ms until the first repeat */
    unsigned repeat_rate;  /* per second; 0: none */
    unsigned mouse_speed;  /* a percentage */
} InputSettings;

#define REPEAT_DELAY_MIN 100
#define REPEAT_DELAY_MAX 2000
#define REPEAT_RATE_MAX 60
#define MOUSE_SPEED_MIN 10
#define MOUSE_SPEED_MAX 1000

/* With input_lock. Changed only by the functions below. */
extern InputSettings input_settings;

/* The databases, for the folders /dev/keyboard and /dev/mouse. */
extern Resource input_keyboard_settings, input_mouse_settings;

/* Before settings_start. */
void input_settings_init(void);

/* For the values of the part. What they change is saved too, and who subscribed is told. */
Error input_change_layout(const ValueData *to);
Error input_change_repeat_delay(const ValueData *to);
Error input_change_repeat_rate(const ValueData *to);
Error input_change_mouse_speed(const ValueData *to);

#endif

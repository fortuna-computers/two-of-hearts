/* The module screen: /dev/screen, where programs write characters on the monitor.
 * Full description: doc/internals/screen.md */
#ifndef SCREEN_H
#define SCREEN_H

#include "devices/graphics.h"
#include "part.h"
#include "platform.h"
#include "resolver/resource.h"

/* ---- For the tests, which call it in place of MODULE ---- */

void screen_module_init(void);

/* ---- For the files of the module ---- */

/* Covers all of the module. Held during the calls to the driver, so that the screen can't go away in the middle. */
extern Lock screen_lock;

/* What the user sees in the settings and in the part. With screen_lock. */
typedef struct {
    bool text_mode;
    unsigned columns, rows; /* 0: no screen has come yet */
    unsigned cursor_column, cursor_row; /* inside them, unless they are 0 */
    bool cursor_visible;
    unsigned flushes;
    unsigned cells_sent;
} ScreenState;
extern ScreenState screen_state;

/* The screen, if the text is what it shows now, or NULL. With screen_lock. */
Device *screen_showing_text(void);

/* What becomes of a driver's answer: only a fault of the driver is still an error, and it is in the log. With
 * screen_lock. */
Error screen_driver_answer(Error e);

/* Turns the text mode on or off. If it is on, but somebody else ended it, it is opened again. *shown: the whole text
 * and the cursor went to the driver. With screen_lock. */
Error screen_set_text_mode(bool on, bool *shown);

/* /dev/screen/settings. */
extern Resource screen_settings;
Error screen_change_text_mode(const ValueData *to); /* for the part */

#endif

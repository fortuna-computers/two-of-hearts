/* The module screen: /dev/screen, where programs write characters on the monitor, and draw.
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
    unsigned width, height; /* 0: no screen has come yet */
    unsigned pictures; /* 1 or 2 */
    bool text_mode;
    unsigned columns, rows; /* the same */
    unsigned cursor_column, cursor_row; /* inside them, unless they are 0 */
    bool cursor_visible;
    unsigned flushes;
    unsigned cells_sent;
    unsigned mode_changes; /* by the settings */
    unsigned swaps;        /* of the two pictures, in the driver */
    unsigned screenshots;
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

/* Changes the size of the screen and the number of its pictures (0: as mode_set), and then does as when a screen comes. All
 * the same as now: nothing. *changed: the new size is there, and an error is then only a fault of the driver in showing the
 * text. Otherwise: ERROR_IN_USE, somebody borrowed the screen; ERROR_GONE, there is none that works; those of mode_set.
 * With screen_lock. */
Error screen_set_size(int64_t width, int64_t height, unsigned pictures, bool *changed);

/* Shows the picture that was last asked for (pixels.h), if it isn't that one already. OK too if it has to wait, for the
 * screen or for a screenshot. ERROR_GONE: something else changed the mode, and there are other pictures now. Others are a
 * fault of the driver, in the log, and the old picture goes on. With screen_lock. */
Error screen_show_wanted(void);

/* Has the list of modes made again, if the screen can be asked now. Without screen_lock. */
void screen_ask_modes(void);

/* /dev/screen/settings. */
extern Resource screen_settings;
Error screen_change_text_mode(const ValueData *to); /* for the part */

#endif

/* The sizes that the screen can have: the list `modes` of the settings, and changing to one of them.
 * Full description: doc/internals/screen.md */
#ifndef SCREEN_MODE_H
#define SCREEN_MODE_H

#include "screen/screen.h"

#define MODES_KEY "modes"

/* Asks the driver for the list again. On the Nano it reads the monitor, so not for each key. With screen_lock. */
Error mode_ask(Device *d);

/* Checks the size, and sets it, with 1 picture or 2, or 0: as many as now, if the size can have them. ERROR_BAD_REQUEST:
 * there is none such. ERROR_NOT_SUPPORTED: the monitor refuses it, or it can't have 2 pictures. After an error the old
 * one stays. With screen_lock. */
Error mode_set(Device *d, int64_t width, int64_t height, unsigned pictures);

/* ---- For the settings. Without screen_lock ---- */

bool mode_has_key(const char *key); /* `modes`, or what would be inside it */
Error mode_list_keys(const char *inside, Names *names);
Error mode_get(const char *key, DbValue *value);

#endif

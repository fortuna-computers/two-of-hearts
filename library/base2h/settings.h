/* base2h: settings. Full description: doc/developer/b2h-settings.md
 *
 * `program` is the name that the program chose for its settings: "editor" is /settings/editor. `name` is a key there,
 * such as "colors/text". With a `program` that is NULL, empty, has a "/", or is "." or "..", there is no value, and
 * changing gives ERROR_FILE_BAD_NAME. */
#ifndef BASE2H_SETTINGS_H
#define BASE2H_SETTINGS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "program-types.h" /* Database */

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

/* These never fail: without a value that serves, `otherwise` comes. A value of another type, or settings that can't be
 * read, also give a line in the log. */
int64_t b2h_settings_get_int(const char *program, const char *name, int64_t otherwise);
bool b2h_settings_get_bool(const char *program, const char *name, bool otherwise);
double b2h_settings_get_decimal(const char *program, const char *name, double otherwise); /* also a whole number */

/* A text that doesn't fit in size gives `otherwise`, which is cut between two characters if it doesn't fit either. */
void b2h_settings_get_text(const char *program, const char *name, const char *otherwise, char *to, size_t size);

/* One setting, saved at once. ERROR_SETTINGS_NO_CARD, ERROR_BAD_TEXT and the others of a save. */
Error b2h_settings_set_int(const char *program, const char *name, int64_t value);
Error b2h_settings_set_bool(const char *program, const char *name, bool value);
Error b2h_settings_set_decimal(const char *program, const char *name, double value);
Error b2h_settings_set_text(const char *program, const char *name, const char *value);

/* Back to the default. OK also if there was nothing to remove. */
Error b2h_settings_reset(const char *program, const char *name);

/* Several at once: changed with res2h_db_set_int and the others, and saved together by res2h_db_close. NULL after an
 * error. */
Error b2h_settings_open(const char *program, Database **settings);

#pragma GCC visibility pop

#endif

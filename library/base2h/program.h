/* base2h: the program itself. Full description: doc/developer/b2h-program.md
 *
 * The variables and the current folder have no lock: a program changes them while no other thread uses them. */
#ifndef BASE2H_PROGRAM_H
#define BASE2H_PROGRAM_H

#include <stddef.h>

#include "error.h"
#include "program-types.h" /* Stream */

/* The library exports what is declared from here on, and nothing else of its own. */
#pragma GCC visibility push(default)

/* What the parent handed over as "input", "output" and "error", or /dev/null if it didn't. The same each time, and not
 * to be closed. NULL only if not even /dev/null can be opened. */
Stream *b2h_program_input(void);
Stream *b2h_program_output(void);
Stream *b2h_program_error(void);

/* The variables of `env`, those of getenv. NULL: not there, or a name that is NULL, empty or has "=". The text is good
 * until the variable is changed. */
const char *b2h_program_env(const char *name);

/* value NULL removes it. ERROR_BAD_REQUEST: the name. ERROR_NO_MEMORY. */
Error b2h_program_set_env(const char *name, const char *value);

/* The current folder, a full path. The text is good until the next change. */
const char *b2h_program_folder(void);

/* A full path, or one from the current folder. Follows links, and has the errors of b2h_folder_open. After an error
 * nothing changes. */
Error b2h_program_set_folder(const char *path);

/* "song.mp3" gives "/sd/music/song.mp3"; a full path stays. `.`, `..`, `//` and a `/` at the end go, looking only at the
 * text. path and full may be the same memory. ERROR_FILE_BAD_NAME: empty, or longer than 1,023 bytes.
 * ERROR_BAD_REQUEST: it doesn't fit in size, and nothing is written. */
Error b2h_program_full_path(const char *path, char *full, size_t size);

#pragma GCC visibility pop

#endif

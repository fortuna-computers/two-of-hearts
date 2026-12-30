/* The module input: all keyboards as /dev/keyboard/events, and all mice as /dev/mouse/events.
 * Full description: doc/internals/input.md */
#ifndef INPUT_H
#define INPUT_H

#include "input/layout.h"

/* The layout that the user chose. Takes no lock, and works after a crash too. */
const KeyLayout *input_layout(void);

/* Only modules_init and the tests call it. */
void input_module_init(void);

#endif

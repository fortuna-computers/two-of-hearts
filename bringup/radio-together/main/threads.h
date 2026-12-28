// Which cores the threads run on.
#pragma once

// Prints the threads that may run on any core, so also on the video's. With
// CONFIG_TRY_THREADS_ON_CORE_0 there should be none.
void threads_print_free(void);

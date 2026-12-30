/* The kernel's own tests aren't in the kernel: the PC sends each one, already linked for this very build, and
 * it runs with the kernel's rights. The PC's calls for that are here; they need no programs and no /proc, so
 * they work also after an empty start, in which only the link has started.
 * Full description: doc/internals/emulator.md "Tests" */
#ifndef LOADED_TEST_H
#define LOADED_TEST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "error.h"
#include "values.h"

/* Is it one of these calls? Their numbers are in signatures.h. */
bool test_call_exists(uint32_t call);

/* Carries one out. The values are those of its signature; the results are zeros at first. A reason in them stays
 * there. */
Error test_call_run(uint32_t call, const LinkValue *arguments, LinkValue *results);

/* For the tests: the running one has ended. Its thread stays, since a helper of the test may still be about to
 * wake it. */
_Noreturn void loaded_test_end(bool passed);

#endif

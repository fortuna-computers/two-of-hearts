/* /settings: what the user wants the computer and its programs to do. Each database there is made from its
 * defaults, in /rom/settings, and from what the user changed, in /sd/settings. And how the kernel's modules
 * read and save theirs, which are in /settings/system.
 * Full description: doc/internals/settings.md */
#ifndef SETTINGS_H
#define SETTINGS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Once, before the drivers start: the kernel does it by itself (MODULE). */
void settings_init(void);

/* ---- For the kernel's modules. Any of these too early or too late is a kernel crash ---- */

/* From an init. ready is called once at the start, when the settings can be read: the card is
 * mounted, or there is none. In no order among the modules. */
void settings_register(void (*ready)(void));

/* A value of /settings/system, such as "audio/volume", or `otherwise` if it is missing, of another
 * type, or too long for size. From ready on. */
int64_t settings_int(const char *key, int64_t otherwise);
bool settings_bool(const char *key, bool otherwise);
void settings_text(const char *key, char *to, size_t size, const char *otherwise);

/* Return at once. Saved after 2 seconds without another change of this key; errors go to the log.
 * From ready on, with any lock held. */
void settings_save_int(const char *key, int64_t value);
void settings_save_bool(const char *key, bool value);
void settings_save_text(const char *key, const char *value);

/* ---- For the kernel ---- */

/* After fs_start. Once. */
void settings_start(void);

/* Before fs_stop: saves at once all that waits. What is saved later is ignored. Without settings_start
 * it does nothing. */
void settings_stop(void);

#endif

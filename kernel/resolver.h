/* Finds what is at a path, whichever module has it.
 * Full description: doc/internals/resolver.md */
#ifndef RESOLVER_H
#define RESOLVER_H

#include "resolver/resource.h"

/* Before any module, and before drivers_start. */
void resolver_init(void);

/* ---- For the modules ---- */

/* A module's own: the resource that is at `inside`, the path after that of the module; "" is its
 * own folder. The same thing gives the same pointer while it is open. how: OPEN_READ and the
 * others. ERROR_FILE_NOT_FOUND: nothing there. ERROR_FILE_IS_LINK: a link before the last name;
 * one that is the last name is given as any resource. One call at a time for each Place. */
typedef Error OpenCall(void *instance, const char *inside, unsigned how, Resource **resource);

/* One device, or anything else that a module has. */
typedef struct Place Place;

/* From now on it has a path. The known types are directly in "/": "process" (as /proc), "settings",
 * "net", "shared", "tmp" and "rom". Any other, such as "audio", is in /dev. A second one of the same
 * type gets the lowest free number, as in /dev/audio2. type must stay. NULL without memory. */
Place *resolver_add(const char *type, OpenCall *open, void *instance);

/* The files of a device of /dev: those of /dev/sd2 are in /sd2. Once for each Place. */
void resolver_mount(Place *device, OpenCall *open, void *instance);

/* Takes away the device, with what is mounted from it. When it returns, what was open is closed,
 * and no function of the module runs or will run for it. Never inside one of those functions, nor
 * with a lock that they take. */
void resolver_remove(Place *place);

/* For `device` in Details: another one each time, from 1. Also with a lock of the module held. */
uint64_t resolver_new_device_number(void);

/* A stream has something to read, or room to write, or `opened` has another answer. Also with a lock of the module held; not from
 * interrupts. */
void resolver_ready(Resource *resource);

/* A value of a database or folder changed by itself; "": anything. Not after an `update`, which the
 * resolver sees. Also with a lock of the module held; not from interrupts. Nobody needs to have the
 * resource open. A key that is written wrong is a kernel crash. */
void resolver_changed(Resource *resource, const char *key);

/* ---- For the kernel ---- */

/* Something that is open. It stays until it was closed as many times as opened, also without its
 * device. */
typedef struct OpenResource OpenResource;

/* Follows all links. OPEN_EMPTY empties the file at once, whoever has it open: streams, blocks and databases
 * do that themselves. ERROR_BAD_REQUEST if how makes no sense. ERROR_FILE_BAD_NAME also if the path doesn't begin with "/" or is too long;
 * ERROR_FILE_NOT_FOUND, ERROR_FILE_NOT_FOLDER, ERROR_FILE_TOO_MANY_LINKS, ERROR_GONE if
 * the device went away meanwhile, or what the module answered; then *open is NULL. From threads only. */
Error resolver_open(const char *path, unsigned how, OpenResource **open);
void resolver_close(OpenResource *open);

/* Around each call to a function of the resource. ERROR_GONE: its device went away, and there is
 * no resolver_end. */
Error resolver_begin(OpenResource *open, Resource **resource);
void resolver_end(OpenResource *open);

#endif

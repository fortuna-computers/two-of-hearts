/* /settings: what the user wants the computer and its programs to do. Each database there is made from its
 * defaults, in /rom/settings, and from what the user changed, in /sd/settings.
 * Full description: doc/internals/settings.md */
#ifndef SETTINGS_H
#define SETTINGS_H

/* Once, before the drivers start: the kernel does it by itself (MODULE). */
void settings_init(void);

#endif

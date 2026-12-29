/* The names that programs registered, such as "player/1": in /proc each is a link to the folder of its
 * program. For folder.c, process.c and the calls. */
#ifndef PROCESS_NAMES_H
#define PROCESS_NAMES_H

#include "resolver/resource.h"

#define REGISTERED_SIZE 64 /* a whole name, with the final zero */

/* Before all the others. */
void process_names_init(void);

/* For the program with this number. ERROR_FILE_BAD_NAME; ERROR_FILE_EXISTS: also if one would be a folder
 * and a link at once; ERROR_NO_MEMORY: also if it has too many. */
Error process_names_add(int number, const char *name);

/* The program has ended: its names are free. */
void process_names_end(int number);

/* ---- As they are in /proc. folder: "" for /proc itself, or the first parts of some name ---- */

/* What one name in a folder is. */
typedef struct {
    Details details;
    char target[24]; /* of a link; or else "" */
} NameEntry;

/* False if it isn't there. */
bool process_names_look(const char *folder, const char *part, NameEntry *entry);

/* The names in a folder, in alphabetical order. */
Error process_names_list(const char *folder, Names *names);

/* Divides a key into the name and what comes after it, as folder_split, but for short names. */
Error process_names_split(const char *key, char part[REGISTERED_SIZE], const char **field);

/* inside: never "". */
Error process_names_open(const char *inside, unsigned how, Resource **resource);

#endif

// sh's aliases: a table of NAME -> text, and the expansion of a line's
// command names before it is parsed. Pure C, built for the host too
// (test/pc/sh-parts.c).
//
// Expansion is textual, as in POSIX shells: the first word of each command
// (at the start of the line and after |, ; and &) that is an alias is
// replaced by its text, which may hold options, pipes or `;`. The text is
// expanded again, but an alias never expands inside itself, so
// `alias ls='ls -l'` works and `a -> b -> a` stops.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#define SH_ALIAS_MAX      32   // aliases in the table
#define SH_ALIAS_NAME_MAX 32   // bytes in a name, '\0' included

typedef struct {
    char name[SH_ALIAS_NAME_MAX];
    char *value;   // malloc'd; NULL: a free slot
} sh_alias_t;

typedef struct {
    sh_alias_t items[SH_ALIAS_MAX];   // in the order they were defined
} sh_aliases_t;

// Whether name can be an alias: letters, digits, _ . - (no quotes, $, /).
bool sh_alias_name_ok(const char *name);

// Define or replace an alias. Returns NULL, or an error message for the
// user ("not a valid alias name", "too many aliases", "out of memory").
const char *sh_alias_set(sh_aliases_t *a, const char *name, const char *value);

// The alias's text, or NULL when there is none.
const char *sh_alias_get(const sh_aliases_t *a, const char *name);

// Remove one alias; false when there was none. sh_alias_clear removes all.
bool sh_alias_unset(sh_aliases_t *a, const char *name);
void sh_alias_clear(sh_aliases_t *a);

// Print one alias as the command that defines it: alias ll='ls -l'.
void sh_alias_print(FILE *f, const char *name, const char *value);

// Expand the aliases in line into out (size bytes). Returns NULL, or an
// error message when the result does not fit.
const char *sh_alias_expand(const sh_aliases_t *a, const char *line, char *out, size_t size);

// Alias table and expansion (sh_alias.h).
#include "sh_alias.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static bool name_char(char c)
{
    return isalnum((unsigned char)c) || c == '_' || c == '.' || c == '-';
}

bool sh_alias_name_ok(const char *name)
{
    size_t len = strlen(name);
    if (len == 0 || len >= SH_ALIAS_NAME_MAX)
        return false;
    for (size_t i = 0; i < len; i++)
        if (!name_char(name[i]))
            return false;
    return true;
}

static sh_alias_t *find(const sh_aliases_t *a, const char *name, size_t len)
{
    for (int i = 0; i < SH_ALIAS_MAX; i++) {
        const sh_alias_t *item = &a->items[i];
        if (item->value != NULL && strlen(item->name) == len && memcmp(item->name, name, len) == 0)
            return (sh_alias_t *)item;
    }
    return NULL;
}

const char *sh_alias_set(sh_aliases_t *a, const char *name, const char *value)
{
    if (!sh_alias_name_ok(name))
        return "not a valid alias name";
    char *copy = strdup(value);
    if (copy == NULL)
        return "out of memory";
    sh_alias_t *item = find(a, name, strlen(name));
    for (int i = 0; item == NULL && i < SH_ALIAS_MAX; i++)
        if (a->items[i].value == NULL)
            item = &a->items[i];
    if (item == NULL) {
        free(copy);
        return "too many aliases";
    }
    free(item->value);
    strcpy(item->name, name);
    item->value = copy;
    return NULL;
}

const char *sh_alias_get(const sh_aliases_t *a, const char *name)
{
    const sh_alias_t *item = find(a, name, strlen(name));
    return item != NULL ? item->value : NULL;
}

bool sh_alias_unset(sh_aliases_t *a, const char *name)
{
    sh_alias_t *item = find(a, name, strlen(name));
    if (item == NULL)
        return false;
    free(item->value);
    item->value = NULL;
    return true;
}

void sh_alias_clear(sh_aliases_t *a)
{
    for (int i = 0; i < SH_ALIAS_MAX; i++) {
        free(a->items[i].value);
        a->items[i].value = NULL;
    }
}

void sh_alias_print(FILE *f, const char *name, const char *value)
{
    fprintf(f, "alias %s='", name);
    for (const char *p = value; *p != '\0'; p++) {
        if (*p == '\'')
            fputs("'\\''", f);   // close the quote, an escaped ', reopen
        else
            fputc(*p, f);
    }
    fputs("'\n", f);
}

// --- Expansion --------------------------------------------------------------

typedef struct {
    const sh_aliases_t *aliases;
    char *out;
    size_t size, len;
    bool overflow;
    const sh_alias_t *active[SH_ALIAS_MAX];   // aliases being expanded now
    int depth;
} expander_t;

static void emit(expander_t *x, const char *text, size_t n)
{
    if (x->len + n >= x->size) {
        x->overflow = true;
        return;
    }
    memcpy(x->out + x->len, text, n);
    x->len += n;
}

static bool is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static bool is_operator(char c)
{
    return c != '\0' && strchr("|&;<>", c) != NULL;
}

// The end of the word starting at p, as the parser sees it: quotes and
// backslashes keep spaces and operators inside. An unclosed quote runs to
// the end (the parser reports it).
static const char *word_end(const char *p)
{
    while (*p != '\0' && !is_space(*p) && !is_operator(*p)) {
        if (*p == '\'' || *p == '"') {
            char quote = *p++;
            while (*p != '\0' && *p != quote) {
                if (quote == '"' && *p == '\\' && p[1] != '\0')
                    p++;
                p++;
            }
            if (*p != '\0')
                p++;
        } else if (*p == '\\' && p[1] != '\0') {
            p += 2;
        } else {
            p++;
        }
    }
    return p;
}

static bool is_active(const expander_t *x, const sh_alias_t *item)
{
    for (int i = 0; i < x->depth; i++)
        if (x->active[i] == item)
            return true;
    return false;
}

// Copy text to the output, expanding command names. at_start says whether
// text begins where a command name may be; returns whether it ends there
// (an alias whose text ends in | or ; makes the next word a command name).
static bool expand(expander_t *x, const char *p, bool at_start)
{
    while (*p != '\0' && !x->overflow) {
        if (is_space(*p)) {
            emit(x, p++, 1);
        } else if (*p == '#') {
            emit(x, p, strlen(p));   // a comment: nothing in it is expanded
            break;
        } else if (is_operator(*p)) {
            at_start = *p == '|' || *p == '&' || *p == ';';
            emit(x, p++, 1);
        } else {
            const char *end = word_end(p);
            const sh_alias_t *item = at_start ? find(x->aliases, p, (size_t)(end - p)) : NULL;
            if (item != NULL && !is_active(x, item)) {
                x->active[x->depth++] = item;
                at_start = expand(x, item->value, true);
                x->depth--;
            } else {
                emit(x, p, (size_t)(end - p));
                at_start = false;
            }
            p = end;
        }
    }
    return at_start;
}

const char *sh_alias_expand(const sh_aliases_t *a, const char *line, char *out, size_t size)
{
    expander_t x = { .aliases = a, .out = out, .size = size };
    expand(&x, line, true);
    if (x.overflow) {
        if (size > 0)
            out[0] = '\0';
        return "line too long after alias expansion";
    }
    out[x.len] = '\0';
    return NULL;
}

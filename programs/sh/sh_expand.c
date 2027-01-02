// Word expansion (variables, positional parameters and quotes),
// assignments, and the prompt.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sh.h"

// A growing malloc'd string.
typedef struct {
    char *s;
    size_t len, cap;
} buf_t;

// One expansion under way: the word being built and the finished ones.
typedef struct {
    const sh_vars_t *vars;
    char **out;      // finished words; NULL when joining (sh_expand_string)
    int max, count;
    buf_t word;      // the word being built
    bool quoted;     // it had quotes: kept even when empty
    int error;       // 0, SH_EXPAND_NOMEM or SH_EXPAND_TOO_MANY
} expansion_t;

static void put(expansion_t *x, const char *text, size_t len)
{
    buf_t *b = &x->word;
    if (x->error != 0)
        return;
    if (b->len + len + 1 > b->cap) {
        size_t cap = (b->len + len + 1) * 2;
        char *grown = realloc(b->s, cap);
        if (grown == NULL) {
            x->error = SH_EXPAND_NOMEM;
            return;
        }
        b->s = grown;
        b->cap = cap;
    }
    memcpy(b->s + b->len, text, len);
    b->len += len;
    b->s[b->len] = '\0';
}

static void put_str(expansion_t *x, const char *text)
{
    if (text != NULL)
        put(x, text, strlen(text));
}

// End the word being built and start a new one. When joining, a space
// stands for the break instead.
static void end_word(expansion_t *x)
{
    if (x->out == NULL) {
        put(x, " ", 1);
        return;
    }
    if (x->error == 0 && (x->word.len > 0 || x->quoted)) {
        put(x, "", 0);   // an empty word is "", not NULL
        if (x->error == 0 && x->count == x->max)
            x->error = SH_EXPAND_TOO_MANY;
        if (x->error == 0) {
            x->out[x->count++] = x->word.s;
            x->word = (buf_t){ 0 };
        }
    }
    x->word.len = 0;
    if (x->word.s != NULL)
        x->word.s[0] = '\0';
    x->quoted = false;
}

static bool is_name_start(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

static bool is_name_char(char c)
{
    return is_name_start(c) || (c >= '0' && c <= '9');
}

static bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

// $@ or $*: one word per positional parameter. Inside "..." each is
// quoted (kept when empty), except "$*", which joins them with spaces.
static void put_params(expansion_t *x, bool star, bool in_quotes)
{
    const sh_vars_t *v = x->vars;
    for (int i = 0; i < v->count; i++) {
        if (i > 0) {
            if (star && in_quotes)
                put(x, " ", 1);
            else
                end_word(x);
        }
        put_str(x, v->args[i]);
        if (in_quotes)
            x->quoted = true;
    }
}

// The value of a special or positional parameter named by the len bytes
// at name ("?", "#", "0", "12"), or a named variable's.
static void put_named(expansion_t *x, const char *name, size_t len)
{
    const sh_vars_t *v = x->vars;
    char copy[64];
    if (len >= sizeof copy)
        return;   // no variable has so long a name
    memcpy(copy, name, len);
    copy[len] = '\0';
    if (strcmp(copy, "#") == 0) {
        char text[12];
        snprintf(text, sizeof text, "%d", v->count);
        put_str(x, text);
    } else if (is_digit(copy[0])) {
        long n = strtol(copy, NULL, 10);
        if (n == 0)
            put_str(x, v->name);
        else if (n <= v->count)
            put_str(x, v->args[n - 1]);
    } else {
        put_str(x, v->lookup(copy, v->ctx));
    }
}

// Expand the $ at *p; returns the character after what it used. A $ that
// starts no parameter is kept. *was_at is set when it was $@ or ${@}.
static const char *expand_dollar(expansion_t *x, const char *p, bool in_quotes, bool *was_at)
{
    *was_at = false;
    p++;   // the $
    if (*p == '@' || *p == '*') {
        *was_at = *p == '@';
        put_params(x, *p == '*', in_quotes);
        return p + 1;
    }
    if (*p == '?' || *p == '#' || is_digit(*p)) {   // one character: $10 is ${1}0
        put_named(x, p, 1);
        return p + 1;
    }
    if (*p == '{') {
        const char *end = strchr(p + 1, '}');
        if (end == NULL || end == p + 1) {
            put(x, "$", 1);
            return p;
        }
        size_t len = (size_t)(end - p - 1);
        if (len == 1 && (p[1] == '@' || p[1] == '*')) {
            *was_at = p[1] == '@';
            put_params(x, p[1] == '*', in_quotes);
        } else {
            put_named(x, p + 1, len);
        }
        return end + 1;
    }
    if (!is_name_start(*p)) {
        put(x, "$", 1);
        return p;
    }
    const char *start = p;
    while (is_name_char(*p))
        p++;
    put_named(x, start, (size_t)(p - start));
    return p;
}

// Expand "..." starting at the quote at p; returns the character after it.
static const char *expand_double_quoted(expansion_t *x, const char *p)
{
    // "$@" alone, with no parameters, is no word at all, so only the
    // other contents make the word count as quoted.
    bool only_at = true, saw_at = false;
    p++;
    while (*p != '\0' && *p != '"') {
        if (*p == '\\' && (p[1] == '"' || p[1] == '\\' || p[1] == '$')) {
            put(x, p + 1, 1);
            p += 2;
            only_at = false;
        } else if (*p == '$') {
            bool was_at;
            p = expand_dollar(x, p, true, &was_at);
            only_at = only_at && was_at;
            saw_at = saw_at || was_at;
        } else {
            put(x, p++, 1);
            only_at = false;
        }
    }
    if (!(saw_at && only_at))
        x->quoted = true;
    return *p == '"' ? p + 1 : p;
}

static void expand(expansion_t *x, const char *raw)
{
    const char *p = raw;
    while (*p != '\0' && x->error == 0) {
        if (*p == '\'') {
            x->quoted = true;
            const char *end = strchr(p + 1, '\'');
            if (end == NULL)
                end = p + strlen(p);   // the parser rejects this; be safe
            put(x, p + 1, (size_t)(end - p - 1));
            p = *end != '\0' ? end + 1 : end;
        } else if (*p == '"') {
            p = expand_double_quoted(x, p);
        } else if (*p == '\\' && p[1] != '\0') {
            x->quoted = true;
            put(x, p + 1, 1);
            p += 2;
        } else if (*p == '$') {
            bool was_at;
            p = expand_dollar(x, p, false, &was_at);
        } else {
            put(x, p++, 1);
        }
    }
}

int sh_expand(const char *raw, const sh_vars_t *vars, char **out, int max)
{
    expansion_t x = { .vars = vars, .out = out, .max = max };
    expand(&x, raw);
    end_word(&x);
    free(x.word.s);
    if (x.error != 0) {
        for (int i = 0; i < x.count; i++)
            free(out[i]);
        return x.error;
    }
    return x.count;
}

char *sh_expand_string(const char *raw, const sh_vars_t *vars)
{
    expansion_t x = { .vars = vars };
    put(&x, "", 0);   // an empty value is "", not NULL
    expand(&x, raw);
    if (x.error != 0) {
        free(x.word.s);
        return NULL;
    }
    return x.word.s;
}

size_t sh_assignment(const char *raw)
{
    if (!is_name_start(raw[0]))
        return 0;
    size_t len = 1;
    while (is_name_char(raw[len]))
        len++;
    return raw[len] == '=' ? len : 0;
}

void sh_prompt(const char *ps1, const char *cwd, char *out, size_t size)
{
    if (size == 0)
        return;
    size_t len = 0;
    for (const char *p = ps1; *p != '\0' && len + 1 < size; p++) {
        const char *add = p;
        size_t add_len = 1;
        if (*p == '\\' && p[1] != '\0') {
            p++;
            if (*p == 'w') {
                add = cwd;
                add_len = strlen(cwd);
            } else if (*p == '$' || *p == '\\') {
                add = p;
            } else {
                add = p - 1;   // unknown: kept as typed
                add_len = 2;
            }
        }
        if (len + add_len >= size)
            add_len = size - 1 - len;
        memcpy(out + len, add, add_len);
        len += add_len;
    }
    out[len] = '\0';
}

#include "sh_complete.h"
#include "sh.h"

#include <dirent.h>
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

// The built-ins of sh.c, which are not files.
#define BUILTIN(name) #name,
static const char *const builtins[] = { SH_BUILTINS(BUILTIN) NULL };
#undef BUILTIN

static int is_separator(char c)
{
    return c == ' ' || c == '\t' || c == '|' || c == ';' || c == '&' || c == '<' || c == '>';
}

static int needs_escape(char c)
{
    return strchr(" \t|;&<>$\\\"'", c) != NULL;
}

// Add dir_part + name (+ '/') as a match, escaped; ignores duplicates.
static void add_match(sh_matches_t *m, size_t *used, const char *dir_part, const char *name,
                      int is_dir)
{
    char full[PATH_MAX_SH * 2];
    size_t n = 0;
    for (const char *p = dir_part; *p != '\0' && n + 2 < sizeof full; p++)
        full[n++] = *p;
    for (const char *p = name; *p != '\0' && n + 3 < sizeof full; p++) {
        if (needs_escape(*p))
            full[n++] = '\\';
        full[n++] = *p;
    }
    if (is_dir)
        full[n++] = '/';
    full[n] = '\0';

    for (int i = 0; i < m->count; i++)
        if (strcmp(m->item[i], full) == 0)
            return;
    if (m->count == SH_MATCHES_MAX || *used + n + 1 > SH_MATCH_TEXT) {
        m->more = 1;
        return;
    }
    memcpy(m->text + *used, full, n + 1);
    m->item[m->count++] = m->text + *used;
    *used += n + 1;
}

static int is_directory(const char *dir, const char *name)
{
    char path[PATH_MAX_SH * 2];
    struct stat st;
    snprintf(path, sizeof path, "%s/%s", dir, name);
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int is_executable(const char *dir, const char *name)
{
    char path[PATH_MAX_SH * 2];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    return access(path, X_OK) == 0;
}

// Entries of dir that start with prefix. want_dirs: directories (they get a
// '/') and files; otherwise only executable files (programs).
static void scan_dir(sh_matches_t *m, size_t *used, const char *dir, const char *dir_part,
                     const char *prefix, int want_dirs)
{
    DIR *d = opendir(dir);
    if (d == NULL)
        return;
    size_t plen = strlen(prefix);
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strncmp(e->d_name, prefix, plen) != 0)
            continue;
        if (e->d_name[0] == '.' && prefix[0] != '.')
            continue;   // hidden unless asked for
        int dir_entry = is_directory(dir, e->d_name);
        if (dir_entry && !want_dirs)
            continue;
        if (!dir_entry && !want_dirs && !is_executable(dir, e->d_name))
            continue;
        add_match(m, used, dir_part, e->d_name, dir_entry);
    }
    closedir(d);
}

static void sort_matches(sh_matches_t *m)
{
    for (int i = 1; i < m->count; i++) {
        const char *x = m->item[i];
        int j = i - 1;
        while (j >= 0 && strcmp(m->item[j], x) > 0) {
            m->item[j + 1] = m->item[j];
            j--;
        }
        m->item[j + 1] = x;
    }
}

void sh_complete(const char *line, size_t cursor, sh_matches_t *out)
{
    out->count = 0;
    out->more = 0;
    size_t start = cursor;
    while (start > 0 && !is_separator(line[start - 1]))
        start--;
    out->word_start = start;

    char word[PATH_MAX_SH];
    size_t wlen = cursor - start;
    if (wlen >= sizeof word)
        return;
    memcpy(word, line + start, wlen);
    word[wlen] = '\0';
    if (strpbrk(word, "\\\"'$") != NULL)
        return;

    // The first word of a command: the closest earlier non-blank is none,
    // or one of | ; & (not a redirection, whose word is a file).
    size_t before = start;
    while (before > 0 && (line[before - 1] == ' ' || line[before - 1] == '\t'))
        before--;
    int first = before == 0 || strchr("|;&", line[before - 1]) != NULL;

    size_t used = 0;
    char *slash = strrchr(word, '/');
    if (first && slash == NULL) {
        for (int i = 0; builtins[i] != NULL; i++)
            if (strncmp(builtins[i], word, wlen) == 0)
                add_match(out, &used, "", builtins[i], 0);
        const char *path = getenv("PATH");
        char dir[PATH_MAX_SH];
        while (path != NULL && *path != '\0') {
            size_t n = strcspn(path, ":");
            if (n > 0 && n < sizeof dir) {
                memcpy(dir, path, n);
                dir[n] = '\0';
                scan_dir(out, &used, dir, "", word, 0);
            }
            path += n + (path[n] == ':');
        }
    } else {
        char dir_part[PATH_MAX_SH] = "";
        const char *prefix = word;
        const char *dir = ".";
        if (slash != NULL) {
            size_t dlen = (size_t)(slash - word) + 1;   // keeps the '/'
            memcpy(dir_part, word, dlen);
            dir_part[dlen] = '\0';
            prefix = slash + 1;
            dir = dlen == 1 ? "/" : dir_part;   // "/x" lists "/", "a/b/" lists "a/b/"
        }
        scan_dir(out, &used, dir, dir_part, prefix, 1);
    }
    sort_matches(out);
}

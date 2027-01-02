// Tab completion for sh: the policy (what a word can become), kept apart
// from the line editor (sh_edit.c), which only inserts the result.
#pragma once

#include <stddef.h>

#define SH_MATCHES_MAX 64      // more than this are dropped, and `more` is set
#define SH_MATCH_TEXT  4096    // bytes for all the names

// What the word before the cursor can become. Each match is the whole
// replacement for the word (directory part included), already escaped for
// the shell, and directories end in '/'. Sorted, no duplicates.
typedef struct {
    char text[SH_MATCH_TEXT];
    const char *item[SH_MATCHES_MAX];
    int count;
    int more;              // 1 if some matches did not fit
    size_t word_start;     // where the word begins in the line
} sh_matches_t;

// Complete line[0..cursor): the first word of a command (after start, `|`,
// `;` or `&`) without a '/' is a command name: built-ins, then programs in
// PATH. Any other word is a path. Words with
// quotes, `$` or backslashes are left alone (no matches).
void sh_complete(const char *line, size_t cursor, sh_matches_t *out);

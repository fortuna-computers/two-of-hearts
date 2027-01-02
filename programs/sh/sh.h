// sh, the userland shell: the pure parts (parser, word expansion, prompt),
// which build for the host too (test/pc/sh-parts.c). sh.c runs what they produce.
//
// A line goes through three steps, like xv6's sh: the parser splits it into
// a list of pipelines of commands, keeping each word raw (quotes and $
// still in it); right before a pipeline runs, its words are expanded
// (variables substituted, quotes removed), so `X=1; hello $X` sees the new X.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define SH_LINE_MAX      4096  // bytes in one input line, '\n' included
#define SH_WORDS_MAX     256   // words in one command
#define SH_CMDS_MAX      8     // commands in one pipeline
#define SH_PIPELINES_MAX 8     // pipelines in one line (`a; b & c`)
#define SH_REDIR_MAX     8     // redirections in one command
#define PATH_MAX_SH      1024  // the system's longest path, '\0' included

// The built-in commands, one list for sh.c (X(name) runs cmd_name) and for
// tab completion (sh_complete.c), so the two can't drift apart.
#define SH_BUILTINS(X) \
    X(cd) X(pwd) X(exit) X(shift) X(unset) X(set) X(jobs) X(alias) X(unalias)

// One redirection of fd 0, 1 or 2: `< f`, `2> f`, `>> f`, `2>&1`.
typedef enum { SH_REDIR_READ, SH_REDIR_WRITE, SH_REDIR_APPEND, SH_REDIR_DUP } sh_redir_kind_t;

typedef struct {
    int fd;                  // the command's fd it changes: 0, 1 or 2
    sh_redir_kind_t kind;
    char *file;              // the raw word after the operator (not for DUP)
    int src;                 // DUP: the fd it becomes a copy of, 0-2
} sh_redir_t;

// One command: its raw words and its redirections, in the order written
// (they apply left to right: `>f 2>&1` and `2>&1 >f` differ).
typedef struct {
    char *words[SH_WORDS_MAX + 1];   // raw, NULL-terminated
    int count;
    sh_redir_t redirs[SH_REDIR_MAX];
    int nredirs;
} sh_cmd_t;

// Commands joined by |, run together in one process group.
typedef struct {
    sh_cmd_t cmds[SH_CMDS_MAX];
    int count;
    bool background;   // ended by &
} sh_pipeline_t;

// A parsed line. The raw words point into text.
typedef struct {
    sh_pipeline_t pipelines[SH_PIPELINES_MAX];
    int count;
    char text[SH_LINE_MAX * 2];   // raw words, each '\0'-terminated
} sh_line_t;

// Parse a line (with or without its '\n') into out. Returns NULL, or an
// error message for the user ("syntax error near |").
const char *sh_parse(const char *line, sh_line_t *out);

// What a variable is: its value, or NULL when unset. "?" asks for the last
// exit code.
typedef const char *(*sh_lookup_t)(const char *name, void *ctx);

// Everything a $ can stand for.
typedef struct {
    sh_lookup_t lookup;   // named variables and $?
    void *ctx;            // passed to lookup
    const char *name;     // $0: the shell's name, or the NAME of sh -c CMD NAME
    char *const *args;    // $1, $2...: args[0] is $1
    int count;            // $#
} sh_vars_t;

#define SH_EXPAND_NOMEM    (-1)   // out of memory
#define SH_EXPAND_TOO_MANY (-2)   // more words than fit

// Expand a raw word into zero or more words: '...' is literal; "..."
// keeps spaces and expands $ (\" \\ \$ escape); outside quotes \ escapes the
// next character. $NAME, ${NAME}, $?, $#, $0-$9 and ${10}... are
// substituted, with no splitting into more words. $@ and $* give one word
// per positional parameter (the text before joins the first, the text
// after the last), except "$*", which joins them with spaces. A word that
// comes out empty is dropped, unless it had quotes ("" and "$X" are empty
// arguments; "$@" with no parameters is no argument).
// The words (malloc'd) go to out[0], out[1]..., at most max of them.
// Returns how many, or SH_EXPAND_NOMEM / SH_EXPAND_TOO_MANY (nothing left
// in out to free).
int sh_expand(const char *raw, const sh_vars_t *vars, char **out, int max);

// Expand a raw word into one string, as in NAME=value: what sh_expand
// would split into words is joined with spaces, and nothing is dropped.
// Returns a malloc'd string, or NULL when memory runs out.
char *sh_expand_string(const char *raw, const sh_vars_t *vars);

// The length of the NAME in a raw word NAME=value (an assignment), or 0 when
// it is not one.
size_t sh_assignment(const char *raw);

// Build the prompt from PS1 into out (size bytes, always terminated): \w is
// the current directory, \$ a '$', \\ a backslash; anything else is copied.
void sh_prompt(const char *ps1, const char *cwd, char *out, size_t size);

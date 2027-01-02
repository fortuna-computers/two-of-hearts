// sh's line editor: the shell reads keys from the terminal in raw mode and
// feeds each byte here. It handles the cursor, history (Up/Down), Tab
// completion, Ctrl-L and the usual Ctrl keys, and draws through one output
// callback. Pure C (completion aside, which only reads directories), so it
// builds for the host too (test/pc/sh-edit.c).
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "sh.h"

#define SH_HISTORY 32   // lines remembered; the oldest is dropped first

typedef enum {
    EDIT_MORE,   // keep feeding bytes
    EDIT_LINE,   // a line is ready in ed->line (no '\n')
    EDIT_EOF,    // Ctrl-D on an empty line
} sh_edit_result_t;

typedef enum {
    ESC_NONE,
    ESC_START,   // got ESC
    ESC_CSI,     // got ESC [ or ESC O: reading up to the final byte
} sh_edit_escape_t;

typedef struct {
    // Send text to the terminal.
    void (*out)(void *ctx, const char *text, size_t len);
    void *ctx;

    const char *prompt;                // shown by sh_edit_begin; redrawn with the line
    char line[SH_LINE_MAX - 1];            // room for '\n' and '\0' in sh's input buffer
    size_t len, cursor;                // bytes
    size_t columns;                    // the terminal's width
    size_t cursor_row;                 // the terminal cursor's row, from the prompt's first row
    size_t cursor_col;                 // and its column
    bool pending;                      // the cursor sits at a row's last column with the wrap deferred
    char obuf[SH_LINE_MAX * 2 + 256];  // output of the current key, sent in one call
    size_t olen;
    sh_edit_escape_t escape;
    char csi[8];                       // the CSI parameters read so far
    size_t csi_len;
    bool tab_again;                    // the last key was a Tab that completed nothing more

    char *history[SH_HISTORY];         // malloc'd; [(newest - k) % SH_HISTORY] is the k-th most recent
    size_t history_count, newest;
    size_t browse;                     // 0: the new line; k: showing the k-th most recent
    char draft[SH_LINE_MAX - 1];           // the new line, kept while browsing
} sh_edit_t;

void sh_edit_init(sh_edit_t *ed, void (*out)(void *ctx, const char *text, size_t len), void *ctx);

// Start a new line: shows the prompt.
void sh_edit_begin(sh_edit_t *ed, const char *prompt);

// One typed byte. On EDIT_LINE the finished line is in ed->line (it has
// also gone into the history, unless blank or the same as the last one).
sh_edit_result_t sh_edit_key(sh_edit_t *ed, unsigned char c);

// The terminal's width in columns (0: 80). Call before sh_edit_begin.
void sh_edit_set_columns(sh_edit_t *ed, size_t columns);

/* The exact dates of the last files changed, on all trees: a card keeps them in steps of 2
 * seconds. In memory only. */
#ifndef FS_DATES_H
#define FS_DATES_H

#include "fs/tree.h"

/* Once, before any other. */
void dates_init(void);

/* The file, folder or link with this id was changed at `changed`, and that is on the card since
 * `saved`: the card may have any date from one to the other. Takes the place of the oldest. */
void dates_set(const FileTree *v, uint64_t id, int64_t changed, int64_t saved);

/* False, and *changed as it was, if it isn't known. */
bool dates_get(const FileTree *v, uint64_t id, int64_t *changed);

/* False: no file with this date on the card has another one here. */
bool dates_may_have(const FileTree *v, int64_t on_card);

/* After a rename. */
void dates_move(const FileTree *v, uint64_t old_id, uint64_t new_id);

void dates_forget(const FileTree *v, uint64_t id);
void dates_forget_all(const FileTree *v);

#endif

/* A FileTree above another, such as that of the FAT code: what fs does with files that are open:
 * several users of one file, removing and renaming an open one, exact dates. How it behaves:
 * doc/internals/folder.md; how it is done: doc/internals/fs.md */
#ifndef FS_FILES_H
#define FS_FILES_H

#include "fs/tree.h"

/* In the main folder: where files go that are removed while open. Whoever keeps the files hides it
 * from other systems when it is created. */
#define REMOVED_FOLDER ".removed"

/* Makes a tree above this one, which from then on is used only through it, and empties its
 * REMOVED_FOLDER. name is for the log, and must stay.
 * remove_left: how to remove what a power cut left in REMOVED_FOLDER; NULL if it is read-only.
 * has_exact_dates: the dates below are always right, so none are remembered here.
 * The calls of the new tree come one at a time. After dates_init. */
Error files_mount(FileTree *below, const char *name,
                  Error (*remove_left)(FileTree *below, const char *path), bool has_exact_dates,
                  FileTree **tree);

/* Saves all files with changes. The first error; each file's own is also given once, by its next
 * write, flush or close. */
Error files_save(FileTree *tree);

/* How many have changes that aren't saved. */
unsigned files_unsaved(const FileTree *tree);

/* The name that an open file has now, as its folder has it. ERROR_NOT_FOUND: it was removed. */
Error files_name(File *file, char name[NAME_SIZE]);

/* The id, as in FileInfo, of the folder that has an open file now. ERROR_NOT_FOUND: the file was
 * removed. */
Error files_folder_id(File *file, uint64_t *id);

/* Frees it, but not the one below. ERROR_FILE_OPEN, and nothing done, if a file or folder is
 * open. */
Error files_unmount(FileTree *tree);

/* A folder or link that somebody has open, wherever it is renamed to. */
typedef struct Held Held;

Error files_hold(FileTree *tree, const char *path, Held **held);
void files_release(Held *held);

/* As in FileInfo; 0 and NULL after it was removed. The path is valid until the next change. */
uint64_t files_held_id(const Held *held);
const char *files_held_path(const Held *held);

/* The path of what has this name in the folder, to be freed; NULL without memory, or if the folder
 * was removed. */
char *files_path_inside(const Held *held, const char *name);

/* Would tree_remove, or tree_rename, do it? Only the disk can still fail. replace: something may be
 * at `to`. */
Error files_check_remove(FileTree *tree, const char *path);
Error files_check_rename(FileTree *tree, const char *from, const char *to, bool replace);

#endif

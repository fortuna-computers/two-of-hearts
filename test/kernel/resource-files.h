/* The files that a module gives the resolver, such as those of /tmp, as a FileTree, so that they pass
 * the tests of tree.h. Each call goes through the functions of the resources.
 * What programs will ask of the resolver itself (7.5) is done here: who opened only to read can't
 * write. */
#ifndef RESOURCE_FILES_H
#define RESOURCE_FILES_H

#include "file-tests.h"

typedef struct {
    FileTree tree;
    const char *root;       /* such as "/tmp" */
    uint64_t (*free)(void); /* or NULL: it is read-only */
    Error (*info)(FileTree *, TreeInfo *); /* or NULL: from free */
} ResourceFiles;

extern const TreeFunctions resource_functions;

/* free: how many bytes still fit; NULL if it is read-only. */
FileTree *resource_files(ResourceFiles *files, const char *root, uint64_t (*free)(void));

bool resource_is_named(File *file, const char *expected);

/* For files that can be renamed. */
void resource_test_name(FileTree *v);

#endif

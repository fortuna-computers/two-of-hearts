#include "owned-folder.h"

#include "process_internal.h"

Error owned_folder_open_locked(OwnedFolder *owned, bool ending, const char *inside, unsigned how,
                               Resource **resource)
{
    if (!owned->folder) {
        if (ending || owned->ended)
            return ERROR_GONE;
        owned->folder = created_folder_new();
        if (!owned->folder)
            return ERROR_NO_MEMORY;
    }
    return created_folder_open(owned->folder, inside, how, resource);
}

void owned_folder_end(OwnedFolder *owned, bool ended)
{
    lock(&processes_lock);
    CreatedFolder *folder = owned->folder;
    *owned = (OwnedFolder){ .ended = ended };
    unlock(&processes_lock);
    if (folder)
        created_folder_end(folder);
}

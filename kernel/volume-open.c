#include "volume-open.h"

#include <string.h>

#include "platform.h"
#include "volume.h"

typedef struct {
    Resource resource;
    Volume *volume;
    char path[];
} VolumeResource;

static Error read_target(Resource *resource, char *path, size_t size)
{
    VolumeResource *r = (VolumeResource *)resource;
    Error e = volume_read_link(r->volume, r->path, path, size);

    return e == ERROR_BAD_REQUEST ? ERROR_FILE_NOT_FOUND : e; /* it isn't a link any more */
}

static void free_resource(Resource *resource)
{
    mem_free(resource);
}

Error volume_open_resource(void *instance, const char *inside, unsigned how, Resource **resource)
{
    static const ResourceType types[] = { [FILE_ORDINARY] = RESOURCE_FILE,
                                          [FILE_FOLDER] = RESOURCE_FOLDER,
                                          [FILE_LINK] = RESOURCE_LINK };
    FileInfo info;
    Error e = how == OPEN_READ ? volume_file_info(instance, inside, &info) : ERROR_NOT_SUPPORTED;

    if (e != OK)
        return e;
    VolumeResource *r = mem_alloc(sizeof *r + strlen(inside) + 1);
    if (!r)
        return ERROR_NO_MEMORY;
    *r = (VolumeResource){
        .resource = { .type = types[info.type], .target = read_target, .close = free_resource },
        .volume = instance,
    };
    strcpy(r->path, inside);
    *resource = &r->resource;
    return OK;
}

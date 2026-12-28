/* The files of a Volume for the resolver, until each file system gives its own resources (7.24). */
#ifndef VOLUME_OPEN_H
#define VOLUME_OPEN_H

#include "resolver.h"

/* For resolver_add and resolver_mount; the instance is the Volume. */
OpenCall volume_open_resource;

#endif

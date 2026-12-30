/* What programs change in /net/tcp/connections: what they create and remove there. */
#ifndef NET_CHANGES_H
#define NET_CHANGES_H

#include "resolver/resource.h"

/* The `update` of the folder. If one can't be made, those that it had created are taken back. */
Error changes_make(Resource *folder, const DbChange *changes);

#endif

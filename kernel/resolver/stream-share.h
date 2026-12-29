/* What block_from_stream needs of a Stream, which only stream.c knows. */
#ifndef STREAM_SHARE_H
#define STREAM_SHARE_H

#include "resolver.h"
#include "stream.h"

/* What the stream has open, for one more user, who closes it as after bytes_open with this `how` and no Draft.
 * ERROR_WRONG_TYPE: it isn't a file. ERROR_FILE_OPEN: the stream has the text of a file that is open as a
 * database, with changes that are only its own. */
Error stream_share_file(Stream *stream, OpenResource **open, unsigned *how);

#endif

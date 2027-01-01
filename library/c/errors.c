#include "errors.h"

#include <errno.h>

int error_to_errno(Error e)
{
    /* Without `default`, so that the compiler says which new error is missing. */
    switch (e) {
    case OK: return 0;

    case ERROR_BAD_REQUEST:
    case ERROR_WRONG_TYPE:
    case ERROR_BAD_TEXT:
    case ERROR_FILE_BAD_NAME: return EINVAL;
    case ERROR_NOT_SUPPORTED: return ENOTSUP;
    case ERROR_NO_MEMORY: return ENOMEM;
    case ERROR_GONE: return ENODEV;
    case ERROR_INTERRUPTED: return EINTR;
    case ERROR_TIME_LIMIT: return ETIMEDOUT;
    case ERROR_NOTHING_NOW: return EAGAIN;
    case ERROR_CANCELLED: return ECANCELED;
    case ERROR_IN_USE:
    case ERROR_BLOCK_MAPPED:
    case ERROR_FILE_BEING_WRITTEN:
    case ERROR_FILE_OPEN: return EBUSY;
    case ERROR_TOO_MANY_OPEN: return EMFILE;
    case ERROR_STREAM_NO_READER: return EPIPE;
    case ERROR_STREAM_MESSAGE_TOO_LONG: return EMSGSIZE;

    case ERROR_NOT_FOUND:
    case ERROR_NVRAM_NO_VALUE:
    case ERROR_NO_LIBRARY: /* as Linux, when the loader of a program isn't there */
    case ERROR_FILE_NOT_FOUND: return ENOENT;
    case ERROR_FILE_EXISTS: return EEXIST;
    case ERROR_FILE_IS_FOLDER: return EISDIR;
    case ERROR_FILE_NOT_FOLDER: return ENOTDIR;
    case ERROR_FILE_NOT_EMPTY: return ENOTEMPTY;
    case ERROR_FILE_READ_ONLY: return EACCES;
    case ERROR_NVRAM_FULL:
    case ERROR_FILE_NO_SPACE: return ENOSPC;
    case ERROR_FILE_TOO_BIG: return EFBIG;
    case ERROR_FILE_IS_LINK:
    case ERROR_FILE_TOO_MANY_LINKS: return ELOOP;

    case ERROR_PROCESS_TOO_MANY_ARGS: return E2BIG;
    case ERROR_NOT_A_PROGRAM:
    case ERROR_OTHER_PLATFORM: return ENOEXEC;

    case ERROR_NETWORK_TRY_LATER: return EAGAIN;
    case ERROR_NETWORK_PORT_IN_USE: return EADDRINUSE;
    case ERROR_NETWORK_REFUSED: return ECONNREFUSED;
    case ERROR_NETWORK_NOT_FOUND: return EHOSTUNREACH;
    case ERROR_NETWORK_UNREACHABLE: return ENETUNREACH;
    case ERROR_NETWORK_CONNECTION_LOST: return ECONNRESET;
    case ERROR_NETWORK_NONE: return ENETDOWN;

    case ERROR_NO_ANSWER:
    case ERROR_DISK_DAMAGED:
    case ERROR_FILE_DAMAGED:
    case ERROR_WIFI_WRONG_PASSWORD:
    case ERROR_WIFI_NOT_IN_RANGE:
    case ERROR_BLUETOOTH_NOT_PAIRED:
    case ERROR_BLUETOOTH_NO_NUMBER:
    case ERROR_I2C_NOBODY:
    case ERROR_OTHER_VERSION:
    case ERROR_TEST_FAILED:
    case ERROR_KEYS_END:
    case ERROR_STREAM_END:
    case ERROR_STREAM_LOST:
    case ERROR_STOPPED:
    case ERROR_SOUND_FORMAT:
    case ERROR_SETTINGS_NO_CARD: return EIO;
    }
    return EIO; /* of a newer kernel */
}

/* The errors of drivers and modules.
 * Full description: doc/internals/drivers.md */
#ifndef ERROR_H
#define ERROR_H

/* The only list of errors: each device type and module adds its own here. New ones go at the end:
 * the numbers reach programs and the PC. */
typedef enum {
    OK,
    ERROR_BAD_REQUEST,   /* the caller's mistake, such as a value out of range */
    ERROR_NOT_SUPPORTED, /* this driver or device can't do it */
    ERROR_NO_MEMORY,
    ERROR_GONE,              /* the device or its driver isn't there now */
    ERROR_NO_ANSWER,         /* the hardware doesn't answer: the driver should be restarted */
    ERROR_DISK_DAMAGED,      /* the disk answers, but can't read or write that sector */
    ERROR_NETWORK_TRY_LATER, /* nothing can be sent or received now; an event tells when */
    ERROR_NETWORK_PORT_IN_USE,
    ERROR_NETWORK_REFUSED,
    ERROR_NETWORK_NOT_FOUND, /* no such name */
    ERROR_NETWORK_UNREACHABLE,
    ERROR_NETWORK_CONNECTION_LOST,
    ERROR_WIFI_WRONG_PASSWORD,
    ERROR_WIFI_NOT_IN_RANGE,
    ERROR_BLUETOOTH_NOT_PAIRED,
    ERROR_NVRAM_NO_VALUE,
    ERROR_NVRAM_FULL,
    ERROR_I2C_NOBODY, /* no chip at that address; the bus itself works */
    ERROR_FILE_NOT_FOUND,
    ERROR_FILE_EXISTS,
    ERROR_FILE_IS_LINK, /* the path has a link where only the resolver may follow it */
    ERROR_FILE_IS_FOLDER,
    ERROR_FILE_NOT_FOLDER,
    ERROR_FILE_NOT_EMPTY,
    ERROR_FILE_BAD_NAME,
    ERROR_FILE_READ_ONLY, /* its mark, a read-only card, or opened only for reading */
    ERROR_FILE_OPEN,
    ERROR_FILE_NO_SPACE,
    ERROR_FILE_TOO_BIG,
    ERROR_FILE_DAMAGED, /* the file system contradicts itself */
    ERROR_NOT_FOUND,    /* nothing with this name or number */
    ERROR_OTHER_VERSION, /* the caller was compiled for another version of the kernel's structs */
    ERROR_TEST_FAILED,   /* only in the test build: one of the kernel's own tests */
    ERROR_BLUETOOTH_NO_NUMBER, /* the number was required, and the peer can't type it */
    ERROR_FILE_TOO_MANY_LINKS, /* the path goes through more than 8, maybe in a circle */
    ERROR_WRONG_TYPE, /* the value is of another type */
    ERROR_KEYS_END,   /* after the last value of a listing */
    ERROR_BAD_TEXT,   /* the text isn't valid TOML or JSON */
    ERROR_NOTHING_NOW, /* only from a module: nothing to read, or no room, now */
    ERROR_TIME_LIMIT,
    ERROR_STREAM_END,
    ERROR_STREAM_LOST, /* this reader fell behind, and what it hadn't read is gone */
    ERROR_STREAM_MESSAGE_TOO_LONG, /* for the reader's memory; it is still in the stream */
    ERROR_STOPPED, /* the program is being stopped; it never sees this */
    ERROR_STREAM_NO_READER, /* a pipe whose readers are gone */
    ERROR_BLOCK_MAPPED, /* its size can't change while a program has it mapped */
    ERROR_PROCESS_TOO_MANY_ARGS, /* with env and folder, more than ARGUMENTS_SIZE */
    ERROR_FILE_BEING_WRITTEN, /* as text, so it can't be opened as a database now */
    ERROR_NOT_A_PROGRAM,
    ERROR_OTHER_PLATFORM, /* a program compiled for the PC, or for the board */
    ERROR_CANCELLED, /* somebody cancelled this copy or move */
    ERROR_TOO_MANY_OPEN, /* the module has no room for one more */
    ERROR_SOUND_FORMAT,  /* not a WAV, or not one that can be played */
    ERROR_SETTINGS_NO_CARD, /* without one they are only the defaults */
    ERROR_NETWORK_NONE,     /* no interface is connected, or there is no driver */
    ERROR_IN_USE,           /* it opens only once, and somebody has it */
    ERROR_INTERRUPTED, /* a call that waited: the function of process_on_signal runs first */
    ERROR_NO_LIBRARY, /* a library of the program isn't there or isn't good. The log says which, and who needs it */
} Error;

/* Such as "not answering". */
const char *error_text(Error e);

#endif

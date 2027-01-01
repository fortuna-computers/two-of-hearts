#include "error.h"

/* The compiler complains here if an error has no text. */
const char *error_text(Error e)
{
    switch (e) {
    case OK: return "ok";
    case ERROR_BAD_REQUEST: return "bad request";
    case ERROR_NOT_SUPPORTED: return "not supported";
    case ERROR_NO_MEMORY: return "not enough memory";
    case ERROR_GONE: return "not there any more";
    case ERROR_NO_ANSWER: return "not answering";
    case ERROR_DISK_DAMAGED: return "disk damaged there";
    case ERROR_NETWORK_TRY_LATER: return "nothing to do now, try later";
    case ERROR_NETWORK_PORT_IN_USE: return "port in use";
    case ERROR_NETWORK_REFUSED: return "connection refused";
    case ERROR_NETWORK_NOT_FOUND: return "name not found";
    case ERROR_NETWORK_UNREACHABLE: return "unreachable";
    case ERROR_NETWORK_CONNECTION_LOST: return "connection lost";
    case ERROR_WIFI_WRONG_PASSWORD: return "wrong password";
    case ERROR_WIFI_NOT_IN_RANGE: return "network not in range";
    case ERROR_BLUETOOTH_NOT_PAIRED: return "not paired";
    case ERROR_NVRAM_NO_VALUE: return "no such value";
    case ERROR_NVRAM_FULL: return "no room for the value";
    case ERROR_I2C_NOBODY: return "no chip at this address";
    case ERROR_FILE_NOT_FOUND: return "no such file or folder";
    case ERROR_FILE_EXISTS: return "already exists";
    case ERROR_FILE_IS_LINK: return "is a link";
    case ERROR_FILE_IS_FOLDER: return "is a folder";
    case ERROR_FILE_NOT_FOLDER: return "not a folder";
    case ERROR_FILE_NOT_EMPTY: return "folder not empty";
    case ERROR_FILE_BAD_NAME: return "bad name";
    case ERROR_FILE_READ_ONLY: return "read-only";
    case ERROR_FILE_OPEN: return "file open";
    case ERROR_FILE_NO_SPACE: return "no space left";
    case ERROR_FILE_TOO_BIG: return "file too big";
    case ERROR_FILE_DAMAGED: return "file system damaged";
    case ERROR_NOT_FOUND: return "no such thing";
    case ERROR_OTHER_VERSION: return "made for another version";
    case ERROR_TEST_FAILED: return "the test failed";
    case ERROR_BLUETOOTH_NO_NUMBER: return "paired only without a number";
    case ERROR_FILE_TOO_MANY_LINKS: return "too many links";
    case ERROR_WRONG_TYPE: return "of another type";
    case ERROR_KEYS_END: return "no more values";
    case ERROR_BAD_TEXT: return "not valid TOML or JSON";
    case ERROR_NOTHING_NOW: return "nothing now";
    case ERROR_TIME_LIMIT: return "took too long";
    case ERROR_STREAM_END: return "the stream ended";
    case ERROR_STREAM_LOST: return "older messages were lost";
    case ERROR_STREAM_MESSAGE_TOO_LONG: return "message too long";
    case ERROR_STOPPED: return "the program is being stopped";
    case ERROR_STREAM_NO_READER: return "nobody reads it any more";
    case ERROR_BLOCK_MAPPED: return "its size can't change while a program has it mapped";
    case ERROR_PROCESS_TOO_MANY_ARGS: return "too many arguments";
    case ERROR_FILE_BEING_WRITTEN: return "being written by a program";
    case ERROR_NOT_A_PROGRAM: return "not a program";
    case ERROR_OTHER_PLATFORM: return "a program for another platform";
    case ERROR_CANCELLED: return "cancelled";
    case ERROR_TOO_MANY_OPEN: return "too many are open";
    case ERROR_SOUND_FORMAT: return "this sound format isn't supported";
    case ERROR_SETTINGS_NO_CARD: return "no card to save the settings on";
    case ERROR_NETWORK_NONE: return "no network";
    case ERROR_IN_USE: return "in use by another program";
    case ERROR_INTERRUPTED: return "interrupted by a message in signals";
    case ERROR_NO_LIBRARY: return "a library is missing";
    }
    return "unknown error";
}

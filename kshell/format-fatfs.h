/* FatFs a second time, with its formatting. The kernel has its own copy (kernel/fs/fat.c), without
 * it, and with its own cards. So here each function that ff.c defines, and each that it calls and
 * we write, has another name for the linker. A name that is missing is a "multiple definition".
 * ff_memalloc, ff_memfree and ffunicode.c are the kernel's: formatting never calls the first two,
 * and the last has only constant tables. */
#ifndef FORMAT_FATFS_H
#define FORMAT_FATFS_H

#define FF_USE_MKFS 1

#define f_chmod format_f_chmod
#define f_close format_f_close
#define f_closedir format_f_closedir
#define f_getfree format_f_getfree
#define f_lseek format_f_lseek
#define f_mkdir format_f_mkdir
#define f_mkfs format_f_mkfs
#define f_mount format_f_mount
#define f_open format_f_open
#define f_opendir format_f_opendir
#define f_read format_f_read
#define f_readdir format_f_readdir
#define f_rename format_f_rename
#define f_stat format_f_stat
#define f_sync format_f_sync
#define f_truncate format_f_truncate
#define f_unlink format_f_unlink
#define f_utime format_f_utime
#define f_write format_f_write

#define disk_initialize format_disk_initialize
#define disk_ioctl format_disk_ioctl
#define disk_read format_disk_read
#define disk_status format_disk_status
#define disk_write format_disk_write
#define get_fattime format_get_fattime

#include "ff.h"
#include "diskio.h"

#endif

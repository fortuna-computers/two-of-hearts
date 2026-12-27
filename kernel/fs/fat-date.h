/* The dates of FAT and exFAT: 32 bits, the day in the upper half, in steps of 2 seconds. */
#ifndef FS_FAT_DATE_H
#define FS_FAT_DATE_H

#include <stdint.h>

/* To and from microseconds since 1970. On the card: local time, for now UTC. */
int64_t from_fat_date(uint32_t date); /* a day or month 0, as in a date never set, counts as 1 */
uint32_t to_fat_date(int64_t time);   /* the nearest that fits, from 1980 to 2107 */

#endif

#include "fs/fat-date.h"

#include <stdbool.h>

#define DAY INT64_C(86400)
#define DAYS_TO_1980 3652 /* from 1970 */
#define LAST_DATE ((127u << 9 | 12u << 5 | 31u) << 16 | 23u << 11 | 59u << 5 | 29u)

static const uint8_t month_days[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

/* Years since 1980, which is a leap year; 2100 isn't. */
static bool is_leap(unsigned year)
{
    return year % 4 == 0 && year != 120;
}

static unsigned days_in_year(unsigned year)
{
    return is_leap(year) ? 366 : 365;
}

static unsigned days_in_month(unsigned year, unsigned month)
{
    return month_days[month - 1] + (month == 2 && is_leap(year));
}

int64_t from_fat_date(uint32_t date)
{
    unsigned year = date >> 25, month = date >> 21 & 15, day = date >> 16 & 31;
    unsigned days = DAYS_TO_1980;

    month = month < 1 ? 1 : month > 12 ? 12 : month;
    day = day < 1 ? 1 : day;
    for (unsigned y = 0; y < year; y++)
        days += days_in_year(y);
    for (unsigned m = 1; m < month; m++)
        days += days_in_month(year, m);
    days += day - 1;
    return (days * DAY + (date >> 11 & 31) * 3600 + (date >> 5 & 63) * 60 + (date & 31) * 2) *
           1000000;
}

uint32_t to_fat_date(int64_t time)
{
    unsigned year = 0, month = 1, days, seconds;

    if (time < from_fat_date(0))
        time = from_fat_date(0);
    if (time > from_fat_date(LAST_DATE))
        return LAST_DATE;
    time /= 1000000;
    days = (unsigned)(time / DAY) - DAYS_TO_1980;
    seconds = (unsigned)(time % DAY);
    for (; days >= days_in_year(year); year++)
        days -= days_in_year(year);
    for (; days >= days_in_month(year, month); month++)
        days -= days_in_month(year, month);
    return (year << 9 | month << 5 | (days + 1)) << 16 |
           (seconds / 3600) << 11 | (seconds / 60 % 60) << 5 | seconds % 60 / 2;
}

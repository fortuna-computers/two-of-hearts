/* base2h: the date of a folder's listing, which is text, as a number. */
#include "date.h"

#include <stdbool.h>
#include <string.h>

#define SECOND INT64_C(1000000)
#define DAY    (86400 * SECOND)

/* Days since 1970-01-01; years that begin in March make the leap day the last one. */
static int64_t days_of(int year, int month, int day)
{
    int64_t y = year - (month <= 2);
    int64_t from_march = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;

    return y * 365 + y / 4 - y / 100 + y / 400 + from_march - 719468;
}

static bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

int64_t date_from_text(const char *text)
{
    static const char form[] = "0000-00-00T00:00:00"; /* each 0 is a digit */
    int part[6] = { 0 };                              /* year, month, day, hour, minute, second */
    int at = 0;

    for (int i = 0; form[i]; i++, text++) {
        if (form[i] != '0') {
            if (*text != form[i])
                return 0;
            at++;
        } else if (is_digit(*text)) {
            part[at] = part[at] * 10 + (*text - '0');
        } else {
            return 0;
        }
    }

    int64_t fraction = 0, unit = SECOND;

    if (*text == '.')
        for (text++; is_digit(*text) && unit > 1; text++) {
            unit /= 10;
            fraction += unit * (*text - '0');
        }

    int year = part[0], month = part[1], day = part[2];

    if (strcmp(text, "Z") != 0 || year < 1 || month < 1 || month > 12 || day < 1 || part[3] > 23 || part[4] > 59 ||
        part[5] > 59)
        return 0;

    int64_t days = days_of(year, month, day);

    if (days >= (month == 12 ? days_of(year + 1, 1, 1) : days_of(year, month + 1, 1)))
        return 0;
    return days * DAY + (part[3] * INT64_C(3600) + part[4] * 60 + part[5]) * SECOND + fraction;
}

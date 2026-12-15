// What newlib lacks, for the God of War runtime (switch/gow/compat/prelude.h).

#include <time.h>

// UTC broken-down time to seconds since the epoch, without the time zone
// mktime would apply. Days from the civil date (Howard Hinnant's algorithm).
time_t timegm(struct tm *tm)
{
    long long year = (long long)tm->tm_year + 1900;
    long long month = tm->tm_mon + 1;
    // Normalise months outside 1..12 the way mktime does.
    year += (month - 1) / 12;
    month = (month - 1) % 12 + 1;
    if (month <= 0)
    {
        month += 12;
        year -= 1;
    }
    year -= month <= 2;
    long long era = (year >= 0 ? year : year - 399) / 400;
    long long yoe = year - era * 400;
    long long doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + tm->tm_mday - 1;
    long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    long long days = era * 146097 + doe - 719468;
    return (time_t)(((days * 24 + tm->tm_hour) * 60 + tm->tm_min) * 60 + tm->tm_sec);
}

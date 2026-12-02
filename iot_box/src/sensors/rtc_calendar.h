#pragma once

#include <stdint.h>

struct RtcCalendarTime {
    uint16_t year = 0;
    uint8_t month = 0, day = 0, hour = 0, minute = 0, second = 0;
};

namespace rtc_calendar_detail {
inline bool leapYear(int32_t year) {
    return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}
inline int daysInMonth(uint16_t year, uint8_t month) {
    static const uint8_t lengths[] = {31, 28, 31, 30, 31, 30,
                                      31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12) return 0;
    return lengths[month - 1] + (month == 2 && leapYear(year) ? 1 : 0);
}
inline int64_t daysFromCivil(int32_t year, uint8_t month, uint8_t day) {
    year -= month <= 2;
    const int32_t era = (year >= 0 ? year : year - 399) / 400;
    const uint32_t yearOfEra = static_cast<uint32_t>(year - era * 400);
    const uint32_t shiftedMonth = month > 2 ? month - 3 : month + 9;
    const uint32_t dayOfYear = (153 * shiftedMonth + 2) / 5 + day - 1;
    const uint32_t dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
    return static_cast<int64_t>(era) * 146097 + dayOfEra - 719468;
}
inline void civilFromDays(int64_t days, RtcCalendarTime& calendar) {
    days += 719468;
    const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    const uint32_t dayOfEra = static_cast<uint32_t>(days - era * 146097);
    const uint32_t yearOfEra = (dayOfEra - dayOfEra / 1460 + dayOfEra / 36524 -
                                dayOfEra / 146096) / 365;
    int32_t year = static_cast<int32_t>(yearOfEra) + static_cast<int32_t>(era * 400);
    const uint32_t dayOfYear = dayOfEra - (365 * yearOfEra + yearOfEra / 4 - yearOfEra / 100);
    const uint32_t monthPrime = (5 * dayOfYear + 2) / 153;
    calendar.day = static_cast<uint8_t>(dayOfYear - (153 * monthPrime + 2) / 5 + 1);
    calendar.month = static_cast<uint8_t>(monthPrime < 10 ? monthPrime + 3 : monthPrime - 9);
    year += calendar.month <= 2;
    calendar.year = static_cast<uint16_t>(year);
}
} // namespace rtc_calendar_detail

// offsetMinutes is local time minus UTC (for example GMT+1 is +60).
inline bool rtcCalendarToEpoch(const RtcCalendarTime& calendar, int offsetMinutes,
                               int64_t& utcEpoch) {
    utcEpoch = 0;
    if (calendar.year < 2000 || calendar.year > 2099 ||
        calendar.month < 1 || calendar.month > 12 ||
        calendar.day < 1 || calendar.day > rtc_calendar_detail::daysInMonth(calendar.year, calendar.month) ||
        calendar.hour > 23 || calendar.minute > 59 || calendar.second > 59 ||
        offsetMinutes < -1439 || offsetMinutes > 1439) return false;
    const int64_t localSeconds = rtc_calendar_detail::daysFromCivil(
        calendar.year, calendar.month, calendar.day) * 86400 +
        calendar.hour * 3600 + calendar.minute * 60 + calendar.second;
    utcEpoch = localSeconds - static_cast<int64_t>(offsetMinutes) * 60;
    return true;
}

inline bool rtcEpochToCalendar(int64_t utcEpoch, int offsetMinutes,
                               RtcCalendarTime& calendar) {
    calendar = {};
    if (offsetMinutes < -1439 || offsetMinutes > 1439) return false;
    const int64_t localSeconds = utcEpoch + static_cast<int64_t>(offsetMinutes) * 60;
    int64_t days = localSeconds / 86400;
    int64_t secondsInDay = localSeconds % 86400;
    if (secondsInDay < 0) { secondsInDay += 86400; --days; }
    rtc_calendar_detail::civilFromDays(days, calendar);
    calendar.hour = static_cast<uint8_t>(secondsInDay / 3600);
    calendar.minute = static_cast<uint8_t>((secondsInDay % 3600) / 60);
    calendar.second = static_cast<uint8_t>(secondsInDay % 60);
    return calendar.year >= 2000 && calendar.year <= 2099;
}

inline bool rtcUtcToLocal(const RtcCalendarTime& utc, int offsetMinutes,
                          RtcCalendarTime& local) {
    int64_t epoch = 0;
    return rtcCalendarToEpoch(utc, 0, epoch) && rtcEpochToCalendar(epoch, offsetMinutes, local);
}

inline bool rtcEpochIsPlausible(int64_t utcEpoch, uint16_t minimumYear) {
    RtcCalendarTime utc;
    return minimumYear >= 2000 && minimumYear <= 2099 &&
        rtcEpochToCalendar(utcEpoch, 0, utc) && utc.year >= minimumYear;
}

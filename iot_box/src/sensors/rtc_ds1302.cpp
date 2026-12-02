#include "rtc_ds1302.h"

#include <RtcDS1302.h>

#include "../config.h"
#include "../pins.h"
#include "rtc_sync_logic.h"

static_assert(DS1302_DATA_PIN != DS1302_CLOCK_PIN,
              "Les broches DATA et CLOCK du DS1302 doivent etre differentes.");
static_assert(DS1302_DATA_PIN != DS1302_CE_PIN,
              "Les broches DATA et CE du DS1302 doivent etre differentes.");
static_assert(DS1302_CLOCK_PIN != DS1302_CE_PIN,
              "Les broches CLOCK et CE du DS1302 doivent etre differentes.");
static_assert(RTC_GMT_OFFSET_MINUTES >= -1439 &&
              RTC_GMT_OFFSET_MINUTES <= 1439,
              "Le decalage GMT doit rester compris entre -23:59 et +23:59.");

// ThreeWire attend les broches dans l'ordre IO, SCLK, CE.
static ThreeWire rtcWire(
    DS1302_DATA_PIN,
    DS1302_CLOCK_PIN,
    DS1302_CE_PIN
);
static RtcDS1302<ThreeWire> rtc(rtcWire);
static bool rtcAvailable = false;
// Adresse 1 reservee a rtc_sync. L'adresse 0 reste au sketch ds1302_test.
constexpr uint8_t RTC_SYNC_MARKER_ADDRESS = 1;
constexpr uint8_t RTC_SYNC_MARKER_VALUE = 0xA7;

static bool syncMarkerPresent()
{
#if RTC_REQUIRE_SYNC_MARKER
    return rtc.GetMemory(RTC_SYNC_MARKER_ADDRESS) == RTC_SYNC_MARKER_VALUE;
#else
    return true;
#endif
}

static RTCData invalidRTCData()
{
    RTCData data = {};
    data.running = false;
    data.valid = false;
    return data;
}

static void printRtcDateTime(const RtcDateTime& dateTime)
{
    char buffer[24];

    snprintf(
        buffer,
        sizeof(buffer),
        "%04u-%02u-%02u %02u:%02u:%02u",
        dateTime.Year(),
        dateTime.Month(),
        dateTime.Day(),
        dateTime.Hour(),
        dateTime.Minute(),
        dateTime.Second()
    );

    Serial.println(buffer);
}

bool initRTC()
{
    rtc.Begin();

    RtcDateTime currentDateTime = rtc.GetDateTime();
    bool dateTimeValid =
        rtc.IsDateTimeValid() &&
        currentDateTime.IsValid();
    bool running = rtc.GetIsRunning();

    if (!dateTimeValid || !running)
    {
        bool originalWriteProtection = rtc.GetIsWriteProtected();
        rtc.SetIsWriteProtected(false);

        if (!running)
        {
            Serial.println("[DS1302] Demarrage de l'oscillateur.");
            rtc.SetIsRunning(true);
        }

#if RTC_AUTO_INITIALIZE_IF_INVALID
        if (!dateTimeValid)
        {
            RtcDateTime compileDateTime(__DATE__, __TIME__);
            Serial.print("[DS1302] Initialisation a la date de compilation : ");
            printRtcDateTime(compileDateTime);
            rtc.SetDateTime(compileDateTime);
        }
#endif

        rtc.SetIsWriteProtected(originalWriteProtection);
        delay(250);
    }

    currentDateTime = rtc.GetDateTime();
    rtcAvailable =
        rtc.IsDateTimeValid() &&
        currentDateTime.IsValid() &&
        rtc.GetIsRunning() &&
        syncMarkerPresent();

    if (rtcAvailable)
    {
        Serial.print("[DS1302] Date/heure : ");
        printRtcDateTime(currentDateTime);
        Serial.print("[DS1302] Fuseau : ");
        Serial.println(RTC_TIMEZONE_LABEL);
    }
    else
    {
        Serial.println(
            "[DS1302] Indisponible - aucun timestamp ne sera transmis."
        );
    }

    return rtcAvailable;
}

RTCData readRTC()
{
    RTCData data = invalidRTCData();
    RtcDateTime currentDateTime = rtc.GetDateTime();

    data.running = rtc.GetIsRunning();
    data.valid =
        currentDateTime.IsValid() &&
        rtc.IsDateTimeValid() &&
        data.running &&
        syncMarkerPresent();

    if (!data.valid)
    {
        rtcAvailable = false;
        return data;
    }

    data.year = currentDateTime.Year();
    data.month = currentDateTime.Month();
    data.day = currentDateTime.Day();
    data.hour = currentDateTime.Hour();
    data.minute = currentDateTime.Minute();
    data.second = currentDateTime.Second();

    rtcAvailable = true;
    return data;
}

bool isRTCAvailable()
{
    return rtcAvailable;
}

bool setRTCFromUtc(uint16_t y, uint8_t mo, uint8_t d, uint8_t h, uint8_t mi,
                   uint8_t s, const char* sourceLabel)
{
    RtcCalendarTime utc{y, mo, d, h, mi, s};
    int64_t targetEpoch = 0;
    RtcCalendarTime local;
    if (y < RTC_MIN_PLAUSIBLE_YEAR ||
        !rtcCalendarToEpoch(utc, 0, targetEpoch) ||
        targetEpoch < 946684800LL || targetEpoch > 4102444799LL ||
        !rtcEpochIsPlausible(targetEpoch, RTC_MIN_PLAUSIBLE_YEAR) ||
        !rtcUtcToLocal(utc, RTC_GMT_OFFSET_MINUTES, local)) {
        Serial.println("[RTC-SYNC] Date refusee : hors plage ou non plausible.");
        return false;
    }

    const RTCData current = readRTC();
    if (current.valid) {
        const RtcCalendarTime currentLocal{current.year, current.month, current.day,
                                           current.hour, current.minute, current.second};
        int64_t currentEpoch = 0;
        if (rtcCalendarToEpoch(currentLocal, RTC_GMT_OFFSET_MINUTES, currentEpoch)) {
            const uint64_t drift = static_cast<uint64_t>(
                currentEpoch >= targetEpoch ? currentEpoch - targetEpoch : targetEpoch - currentEpoch);
            if (drift <= RTC_SYNC_MAX_DRIFT_S) {
                rtcAvailable = true;
                Serial.printf("[RTC-SYNC] %s : RTC deja a jour (ecart %llu s).\n",
                    sourceLabel ? sourceLabel : "Source", static_cast<unsigned long long>(drift));
                return true;
            }
        }
    }

    const bool originalWriteProtection = rtc.GetIsWriteProtected();
    rtc.SetIsWriteProtected(false);
    rtc.SetIsRunning(true);
    rtc.SetDateTime(RtcDateTime(local.year, local.month, local.day,
                                local.hour, local.minute, local.second));
#if RTC_REQUIRE_SYNC_MARKER
    rtc.SetMemory(RTC_SYNC_MARKER_ADDRESS, RTC_SYNC_MARKER_VALUE);
#endif
    rtc.SetIsWriteProtected(originalWriteProtection);

    const RtcDateTime verify = rtc.GetDateTime();
    RTCData verified = readRTC();
    int64_t verifiedEpoch = 0;
    const RtcCalendarTime verifiedLocal{verify.Year(), verify.Month(), verify.Day(),
                                        verify.Hour(), verify.Minute(), verify.Second()};
    const bool fieldsValid = verify.IsValid() && rtcCalendarToEpoch(
        verifiedLocal, RTC_GMT_OFFSET_MINUTES, verifiedEpoch);
    const uint64_t writeDrift = fieldsValid ? static_cast<uint64_t>(
        verifiedEpoch >= targetEpoch ? verifiedEpoch - targetEpoch : targetEpoch - verifiedEpoch) : UINT64_MAX;
    const bool success = fieldsValid && verified.valid && verified.running && writeDrift <= 2 &&
        syncMarkerPresent();
    rtcAvailable = success;
    if (success) {
        Serial.printf("[RTC-SYNC] Synchronisation %s reussie : %04u-%02u-%02u %02u:%02u:%02u %s.\n",
            sourceLabel ? sourceLabel : "source", local.year, local.month, local.day,
            local.hour, local.minute, local.second, RTC_TIMEZONE_LABEL);
    } else {
        Serial.println("[RTC-SYNC] Echec de relecture apres ecriture.");
    }
    return success;
}

bool formatRTCTimestamp(
    const RTCData& data,
    char* output,
    size_t outputSize
)
{
    if (!data.valid || output == nullptr || outputSize == 0)
    {
        return false;
    }

    long offsetMinutes = RTC_GMT_OFFSET_MINUTES;
    char offsetSign = offsetMinutes < 0 ? '-' : '+';
    unsigned long absoluteOffset =
        static_cast<unsigned long>(
            offsetMinutes < 0 ? -offsetMinutes : offsetMinutes
        );
    unsigned long offsetHours = absoluteOffset / 60UL;
    unsigned long remainingMinutes = absoluteOffset % 60UL;

    int written = snprintf(
        output,
        outputSize,
        "%04u-%02u-%02uT%02u:%02u:%02u%c%02lu:%02lu",
        data.year,
        data.month,
        data.day,
        data.hour,
        data.minute,
        data.second,
        offsetSign,
        offsetHours,
        remainingMinutes
    );

    return written > 0 && static_cast<size_t>(written) < outputSize;
}

#include "rtc_sync.h"

#include "gps.h"
#include "rtc_ds1302.h"
#include "rtc_sync_logic.h"
#include "../communication/sms.h"
#include "../config.h"

#include <Arduino.h>

namespace {
bool attempted = false;
uint32_t lastAttemptAt = 0;
bool waitingForGsm = false;
uint32_t gsmRequestAt = 0;

bool calendarEpoch(uint16_t year, uint8_t month, uint8_t day, uint8_t hour,
                  uint8_t minute, uint8_t second, int64_t& epoch) {
    const RtcCalendarTime value{year, month, day, hour, minute, second};
    return rtcCalendarToEpoch(value, 0, epoch);
}

void processCandidates(const RTCData& current, const GpsUtcTime& gps,
                       const djua::ModemTime* modem) {
    int64_t rtcEpoch = 0, gpsEpoch = 0, gsmEpoch = 0;
    const RtcCalendarTime localRtc{current.year, current.month, current.day,
                                   current.hour, current.minute, current.second};
    const bool rtcEpochValid = current.valid &&
        rtcCalendarToEpoch(localRtc, RTC_GMT_OFFSET_MINUTES, rtcEpoch);
    const bool gpsEpochValid = RTC_SYNC_FROM_GPS && gps.valid &&
        calendarEpoch(gps.year, gps.month, gps.day, gps.hour, gps.minute, gps.second, gpsEpoch);

    djua::ModemTime utcModem;
    const bool gsmEpochValid = RTC_SYNC_FROM_GSM && modem &&
        djua::modemTimeToUtc(*modem, utcModem) &&
        calendarEpoch(utcModem.year, utcModem.month, utcModem.day,
                      utcModem.hour, utcModem.minute, utcModem.second, gsmEpoch);

    const RtcSyncDecision decision = decideRtcSync(
        rtcEpochValid, rtcEpoch, gpsEpochValid, gpsEpoch, gsmEpochValid, gsmEpoch,
        RTC_MIN_PLAUSIBLE_YEAR, RTC_SYNC_MAX_DRIFT_S, RTC_SYNC_MAX_GSM_JUMP_S, 60);
    switch (decision.disposition) {
    case RtcSyncDisposition::Incoherent:
        Serial.println("[RTC-SYNC] GPS et GSM divergent de plus de 60 s : ecriture abandonnee.");
        return;
    case RtcSyncDisposition::Implausible:
        Serial.println("[RTC-SYNC] Aucune source ne fournit une date plausible.");
        return;
    case RtcSyncDisposition::ExcessiveJump:
        Serial.println("[RTC-SYNC] Saut GSM superieur au seuil autorise : ecriture abandonnee.");
        return;
    case RtcSyncDisposition::WithinDrift:
        Serial.printf("[RTC-SYNC] %s : ecart <= %lu s, aucune reecriture.\n",
            decision.source == RtcSyncSource::Gps ? "GPS" : "GSM",
            static_cast<unsigned long>(RTC_SYNC_MAX_DRIFT_S));
        return;
    case RtcSyncDisposition::Write: {
        const int64_t epoch = decision.source == RtcSyncSource::Gps ? gpsEpoch : gsmEpoch;
        RtcCalendarTime utc;
        if (!rtcEpochToCalendar(epoch, 0, utc)) {
            Serial.println("[RTC-SYNC] Conversion UTC impossible : ecriture abandonnee.");
            return;
        }
        setRTCFromUtc(utc.year, utc.month, utc.day, utc.hour, utc.minute, utc.second,
                      decision.source == RtcSyncSource::Gps ? "GPS" : "GSM");
        return;
    }
    case RtcSyncDisposition::NoSource:
        Serial.println("[RTC-SYNC] GPS indisponible, aucune heure GSM exploitable.");
        return;
    case RtcSyncDisposition::NotDue:
        return;
    }
}
} // namespace

void updateRTCSync(uint32_t now) {
#if !RTC_SYNC_ENABLED
    (void)now;
#else
    const RTCData current = readRTC();
    GpsUtcTime gps{};
#if RTC_SYNC_FROM_GPS
    gps = readGPSUtcTime();
#endif
    djua::ModemTime modemTime;
    const bool gotGsm = getGsmTimeIfAvailable(modemTime);

    if (gotGsm) {
        waitingForGsm = false;
        // Si un FIX temps apparait pendant la requete, le noyau refuse toute
        // ecriture lorsque les deux sources plausibles divergent de plus de 60 s.
        processCandidates(current, gps, &modemTime);
        return;
    }

    if (waitingForGsm &&
        static_cast<uint32_t>(now - gsmRequestAt) >=
            RTC_SYNC_GSM_TIMEOUT_MS + GSM_COMMAND_TIMEOUT_MS) {
        waitingForGsm = false;
        Serial.println("[RTC-SYNC] Delai d'attente GSM depasse.");
    }

    const bool due = rtcSyncDue(current.valid, attempted, now, lastAttemptAt,
                                RTC_SYNC_RETRY_INTERVAL_MS,
                                RTC_SYNC_RESYNC_INTERVAL_MS);
    if (gps.valid && due) {
        if (waitingForGsm) return; // Laisser la source GSM en vol pour comparer les deux heures.
        attempted = true;
        lastAttemptAt = now;
        processCandidates(current, gps, nullptr);
        return;
    }

    if (waitingForGsm || !due) return;
    attempted = true;
    lastAttemptAt = now;

#if RTC_SYNC_FROM_GSM
    if (requestGsmTime(now)) {
        waitingForGsm = true;
        gsmRequestAt = now;
        Serial.println("[RTC-SYNC] GPS indisponible : demande CCLK au modem GSM.");
    } else {
        Serial.println("[RTC-SYNC] GSM occupe ou indisponible : nouvel essai au prochain intervalle.");
    }
#else
    processCandidates(current, gps, nullptr);
#endif
#endif
}

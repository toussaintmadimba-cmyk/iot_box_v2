#pragma once

#include "rtc_calendar.h"

// Noyau calendrier/decision autonome, utilisable aussi dans les tests host.
enum class RtcSyncSource : uint8_t { None, Gps, Gsm };
enum class RtcSyncDisposition : uint8_t {
    NotDue, NoSource, Implausible, Incoherent, ExcessiveJump, WithinDrift, Write
};
struct RtcSyncDecision {
    RtcSyncDisposition disposition = RtcSyncDisposition::NoSource;
    RtcSyncSource source = RtcSyncSource::None;
};

// Millis subtraction is wrap-safe, including across UINT32_MAX.
bool rtcSyncDue(bool rtcValid, bool hasAttempted, uint32_t now,
                uint32_t lastAttempt, uint32_t retryIntervalMs,
                uint32_t resyncIntervalMs);

RtcSyncDecision decideRtcSync(bool rtcValid, int64_t rtcEpoch,
                              bool gpsAvailable, int64_t gpsEpoch,
                              bool gsmAvailable, int64_t gsmEpoch,
                              uint16_t minimumYear, uint32_t maxDriftSeconds,
                              uint32_t maxGsmJumpSeconds,
                              uint32_t maxSourceDisagreementSeconds = 60);

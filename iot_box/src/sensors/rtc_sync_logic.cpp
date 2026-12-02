#include "rtc_sync_logic.h"

namespace {
uint64_t absoluteDifference(int64_t lhs, int64_t rhs) {
    return static_cast<uint64_t>(lhs >= rhs ? lhs - rhs : rhs - lhs);
}
} // namespace

bool rtcSyncDue(bool rtcValid, bool hasAttempted, uint32_t now,
                uint32_t lastAttempt, uint32_t retryIntervalMs,
                uint32_t resyncIntervalMs) {
    if (!hasAttempted) return true;
    const uint32_t interval = rtcValid ? resyncIntervalMs : retryIntervalMs;
    return interval > 0 && static_cast<uint32_t>(now - lastAttempt) >= interval;
}

RtcSyncDecision decideRtcSync(bool rtcValid, int64_t rtcEpoch,
                              bool gpsAvailable, int64_t gpsEpoch,
                              bool gsmAvailable, int64_t gsmEpoch,
                              uint16_t minimumYear, uint32_t maxDriftSeconds,
                              uint32_t maxGsmJumpSeconds,
                              uint32_t maxSourceDisagreementSeconds) {
    const bool gpsPlausible = gpsAvailable && rtcEpochIsPlausible(gpsEpoch, minimumYear);
    const bool gsmPlausible = gsmAvailable && rtcEpochIsPlausible(gsmEpoch, minimumYear);

    if (gpsPlausible && gsmPlausible &&
        absoluteDifference(gpsEpoch, gsmEpoch) > maxSourceDisagreementSeconds) {
        return {RtcSyncDisposition::Incoherent, RtcSyncSource::None};
    }

    RtcSyncSource source = RtcSyncSource::None;
    int64_t targetEpoch = 0;
    if (gpsPlausible) { source = RtcSyncSource::Gps; targetEpoch = gpsEpoch; }
    else if (gsmPlausible) { source = RtcSyncSource::Gsm; targetEpoch = gsmEpoch; }
    else if (gpsAvailable || gsmAvailable) return {RtcSyncDisposition::Implausible, RtcSyncSource::None};
    else return {RtcSyncDisposition::NoSource, RtcSyncSource::None};

    if (rtcValid && source == RtcSyncSource::Gsm &&
        absoluteDifference(targetEpoch, rtcEpoch) > maxGsmJumpSeconds) {
        return {RtcSyncDisposition::ExcessiveJump, source};
    }
    if (rtcValid && absoluteDifference(targetEpoch, rtcEpoch) <= maxDriftSeconds) {
        return {RtcSyncDisposition::WithinDrift, source};
    }
    return {RtcSyncDisposition::Write, source};
}

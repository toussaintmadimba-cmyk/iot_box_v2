#include "component_monitor.h"

namespace djua {
namespace {
constexpr uint8_t FAULT_DISABLED = 1; // MeasureFault::Disabled
uint8_t bump(uint8_t counter) { return counter < 255 ? counter + 1 : counter; }
}

bool SolarPresence::observe(float voltage, SolarDaylight daylight, uint32_t now) {
    if (voltage >= config_.presentV) {
        dark_ = abrupt_ = dayDark_ = false;
        present_ = true;
    } else {
        if (!dark_) {
            // Un coucher de soleil fait baisser la tension en dizaines de minutes,
            // un debranchement d'un cycle a l'autre.
            dark_ = true; darkSince_ = now;
            abrupt_ = previousKnown_ && previousV_ >= config_.dropFromV;
        }
        if (daylight != SolarDaylight::Day) dayDark_ = false;
        else if (!dayDark_) { dayDark_ = true; dayDarkSince_ = now; }
        present_ = !(abrupt_ || (dayDark_ && now - dayDarkSince_ >= config_.dayAbsentMs) ||
                     now - darkSince_ >= config_.darkMaxMs);
    }
    previousV_ = voltage; previousKnown_ = true;
    return present_;
}

ComponentReport ComponentMonitor::update(const ComponentSample& sample, uint32_t now) {
    ComponentReport report;
    for (unsigned i = 0; i < COMPONENT_COUNT; ++i) {
        const uint8_t bit = static_cast<uint8_t>(1U << i);
        if (!sample.configured[i]) {
            // Composant non installe : absent, jamais annonce comme change.
            configured_ &= static_cast<uint8_t>(~bit);
            debounced_ &= static_cast<uint8_t>(~bit);
            continue;
        }
        configured_ |= bit;
        const bool observed = sample.present[i];
        if (!started_) {
            // Premier cycle : l'etat initial est l'observation, sauf pour les
            // composants temporises qui beneficient de leur delai de grace.
            lastPresentAt_[i] = now;
            const bool timed = config_.lostAfterMs[i] != 0;
            if (observed || timed) debounced_ |= bit; else debounced_ &= static_cast<uint8_t>(~bit);
            badStreak_[i] = observed ? 0 : 1;
            goodStreak_[i] = observed ? 1 : 0;
            continue;
        }
        if (observed) {
            goodStreak_[i] = bump(goodStreak_[i]); badStreak_[i] = 0; lastPresentAt_[i] = now;
        } else {
            badStreak_[i] = bump(badStreak_[i]); goodStreak_[i] = 0;
        }
        const bool lost = config_.lostAfterMs[i]
            ? !observed && now - lastPresentAt_[i] >= config_.lostAfterMs[i]
            : badStreak_[i] >= config_.lostCycles;
        if ((debounced_ & bit) && lost) debounced_ &= static_cast<uint8_t>(~bit);
        else if (!(debounced_ & bit) && goodStreak_[i] >= config_.foundCycles) debounced_ |= bit;
    }

    if (!started_ || !bootAcknowledged_) {
        started_ = true;
        report.emit = report.boot = true;
        report.state = debounced_;
    } else {
        for (unsigned i = 0; i < COMPONENT_COUNT; ++i) {
            const uint8_t bit = static_cast<uint8_t>(1U << i);
            if (!(configured_ & bit) || ((debounced_ ^ reported_) & bit) == 0) continue;
            // Delai minimal : le changement attend, il n'est pas perdu.
            if (now - lastReportAt_[i] >= config_.minIntervalMs) report.changed |= bit;
        }
        report.emit = report.changed != 0;
        report.state = static_cast<uint8_t>((reported_ & ~report.changed) | (debounced_ & report.changed));
    }
    for (unsigned slot = 0; slot < COMPONENT_FAULT_SLOTS; ++slot) {
        const uint8_t bit = static_cast<uint8_t>(1U << slot);
        const uint8_t fault = !(configured_ & bit) ? FAULT_DISABLED
            : (report.state & bit) ? 0 : static_cast<uint8_t>(sample.fault[slot] & 0x0F);
        report.faults |= static_cast<uint32_t>(fault) << (4 * slot);
    }
    return report;
}

void ComponentMonitor::acknowledge(const ComponentReport& report, uint32_t now) {
    if (!report.emit) return;
    if (report.boot) {
        bootAcknowledged_ = true;
        reported_ = report.state;
        // La trame initiale n'ouvre pas le delai minimal : une perte juste apres
        // le demarrage est annoncee sans attendre.
        for (unsigned i = 0; i < COMPONENT_COUNT; ++i) lastReportAt_[i] = now - config_.minIntervalMs;
        return;
    }
    for (unsigned i = 0; i < COMPONENT_COUNT; ++i) {
        const uint8_t bit = static_cast<uint8_t>(1U << i);
        if (!(report.changed & bit)) continue;
        reported_ = static_cast<uint8_t>((reported_ & ~bit) | (report.state & bit));
        lastReportAt_[i] = now;
    }
}
}

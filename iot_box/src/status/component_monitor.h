#pragma once
#include <stdint.h>

namespace djua {
// Machine a etats pure (sans Arduino) decidant QUAND emettre une trame D2C.
// Bits et slots de defaut : meme ordre que D2CComponent (d2_codec.h).
constexpr unsigned COMPONENT_COUNT = 7;
constexpr unsigned COMPONENT_FAULT_SLOTS = 5;

// Observation brute d'un cycle de mesure, construite par l'appelant.
struct ComponentSample {
    bool configured[COMPONENT_COUNT] = {};
    bool present[COMPONENT_COUNT] = {};
    uint8_t fault[COMPONENT_FAULT_SLOTS] = {}; // codes MeasureFault 0..12
};
// Capteur absent ou muet (Configuration, AddressConflict, Io, WrongDevice, Timeout).
// Une mesure valide a 0 V (solaire de nuit) ou hors plage n'est PAS une absence.
inline bool componentSensorMissing(uint8_t fault) {
    return fault == 2 || fault == 3 || fault == 4 || fault == 5 || fault == 9;
}
struct ComponentMonitorConfig {
    uint8_t lostCycles = 3, foundCycles = 3;
    uint32_t minIntervalMs = 300000;
    // 0 = perte aux cycles ; sinon perte apres ce delai sans observation positive.
    uint32_t lostAfterMs[COMPONENT_COUNT] = {};
};
struct ComponentReport {
    bool emit = false, boot = false;
    uint8_t changed = 0, state = 0;
    uint32_t faults = 0;
};

// Presence du panneau deduite de la tension PV : branche, il donne plusieurs
// volts des qu'il fait jour, meme couvert ; debranche ou la nuit, environ 0 V.
struct SolarPresenceConfig {
    float presentV = 2.0F;       // au-dessus : panneau present
    float dropFromV = 15.0F;     // chute brutale depuis cette tension = debranchement
    uint32_t dayAbsentMs = 120000;      // sombre en pleine journee pendant ce delai
    uint32_t darkMaxMs = 57600000;      // sombre plus longtemps qu'une nuit (16 h)
};
// Nature de l'heure locale fournie par l'appelant (RTC).
enum class SolarDaylight : uint8_t { Unknown, Night, Day };

class SolarPresence {
public:
    explicit SolarPresence(const SolarPresenceConfig& config) : config_(config) {}
    // Un appel par cycle avec une mesure valide ; retourne l'observation
    // « panneau present » a donner a ComponentMonitor (qui ajoute l'anti-rebond).
    bool observe(float voltage, SolarDaylight daylight, uint32_t now);
    // Mesure invalide : on garde l'observation precedente et on oublie la
    // derniere tension, pour ne pas prendre un trou de mesure pour une chute.
    bool skip() { previousKnown_ = false; return present_; }
private:
    SolarPresenceConfig config_;
    bool present_ = true, dark_ = false, abrupt_ = false, dayDark_ = false, previousKnown_ = false;
    float previousV_ = 0;
    uint32_t darkSince_ = 0, dayDarkSince_ = 0;
};

class ComponentMonitor {
public:
    explicit ComponentMonitor(const ComponentMonitorConfig& config) : config_(config) {}
    // Un appel par cycle. Ne modifie pas l'etat annonce : voir acknowledge().
    ComponentReport update(const ComponentSample& sample, uint32_t now);
    // A appeler seulement si la trame a ete durablement mise en file ;
    // sinon le meme changement est repropose au cycle suivant.
    void acknowledge(const ComponentReport& report, uint32_t now);
    bool started() const { return started_; }
    uint8_t reportedState() const { return reported_; }
private:
    ComponentMonitorConfig config_;
    bool started_ = false, bootAcknowledged_ = false;
    uint8_t debounced_ = 0, reported_ = 0, configured_ = 0;
    uint8_t badStreak_[COMPONENT_COUNT] = {}, goodStreak_[COMPONENT_COUNT] = {};
    uint32_t lastPresentAt_[COMPONENT_COUNT] = {}, lastReportAt_[COMPONENT_COUNT] = {};
};
}

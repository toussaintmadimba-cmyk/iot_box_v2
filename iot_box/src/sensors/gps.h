#ifndef GPS_H
#define GPS_H

#include <Arduino.h>
#include "../location/location.h"

// =====================================================
// IOT BOX - DONNEES GPS
// =====================================================

using GPSData = djua::LocationFix;

struct GpsUtcTime {
    uint16_t year;
    uint8_t month, day, hour, minute, second;
    uint32_t ageMs;
    bool valid;
};

void initGPS();

// A appeler continuellement dans loop()
void updateGPS();

// Retourne la derniere position seulement si elle est valide et recente
GPSData readGPS();

// Fonction pure utilisee par readGPS() et par les tests de fraicheur.
bool isGPSLocationUsable(
    bool locationValid,
    unsigned long locationAgeMs
);

// Indique si le GPS dispose actuellement d'une position valide et recente
bool hasGPSFix();

// Heure UTC NMEA independante du FIX de position ; age compense a la seconde.
GpsUtcTime readGPSUtcTime();

#endif

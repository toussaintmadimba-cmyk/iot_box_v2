#pragma once
#include "d2_codec.h"
#include "d2_store.h"
#include "gsm.h"

// Facade Arduino : la logique testable reste dans d2_* et sms_scheduler.
void initSMS();
void updateSMS();
bool enqueueSMS(djua::D2Frame frame);
bool enqueueSMSV3(djua::TelemetryV3 frame);
bool enqueueSMSComponents(djua::D2CFrame frame);
uint8_t smsSignalQuality(); // AT+CSQ du boitier : 0..31, 99 = inconnu
bool isSMSNetworkRegistered();
bool isSMSConnecting();
bool isSMSHardwareConfigured();
bool isSMSHealthy();
bool isSMSFaulted();
bool hasPendingSMS();
bool isSMSSending(); // un AT+CMGS est en cours
djua::D2State smsProvisioningState();
bool requestGsmTime(uint32_t now);
bool getGsmTimeIfAvailable(djua::ModemTime& out);
bool getLastTransmissionAgeMs(uint32_t& ageMs);

# SMS D2C — détection firmware des pertes et retours de composants

Le format filaire complet, les codes de défaut et le JSON backend sont décrits dans `DJUA_SMS/docs/sms_protocol_d2c.md`. Ce document décrit **comment le firmware décide d'émettre** un D2C.

```text
D2C,DEV,SEQ,RTC,UPTIME,CHG,STATE,FAULTS,CSQ,FLAGS,AUTH
```

Bits : 0 batterie, 1 solaire, 2 AC, 3 charges DC, 4 GPS, 5 RTC, 6 GSM. Exemple (61 septets) :

```text
D2C,DJUA-KIN-000001,9IX,T70400,255S0,05,3E,8,I,01,cm7X9uxsaME
```

Batterie et AC perdues, batterie hors plage (défaut 8), CSQ 18. Pire cas : 89 septets.

## 1. Architecture

| Fichier | Rôle |
| --- | --- |
| `src/status/component_monitor.{h,cpp}` | machine à états **pure** (sans Arduino) : anti-rebond, délai minimal, trame initiale |
| `src/communication/d2_codec.{h,cpp}` | `encodeD2C` / `decodeD2C`, mêmes `D2Error` et même HMAC que D2E |
| `src/communication/d2_store.{h,cpp}` | `enqueueD2C` (urgent) ; `begin()` revalide aussi les D2C déjà en file |
| `src/communication/gsm.{h,cpp}` | `AT+CSQ` non bloquant (état `SignalQuery`) |
| `src/communication/sms.{h,cpp}` | `enqueueSMSComponents`, `smsSignalQuality`, stubs pour MQTT_TEST/HTTP_TEST |
| `iot_box.ino` | `monitorComponents()` : un appel par cycle de mesure, dans `sampleWindow()` |

Flux :

```text
cycle de mesure (10 s) -> monitorComponents() -> ComponentMonitor::update()
  -> si changement : encodeD2C -> file NVS (urgent) -> SmsScheduler -> AT+CMGS
  -> acknowledge() seulement si la trame est durablement en file
```

## 2. Règles de détection

Aucune nouvelle lecture capteur et aucun `delay()` : le moniteur réutilise les mesures du cycle (`readings[]`, `AcReading`, `RTCData`, localisation, état `GsmEngine`).

| Composant | Observation « présent » |
| --- | --- |
| Batterie | `readings[0].valid` (inclut déjà le seuil `BATTERY_MIN_VALID_V`, défaut `RANGE`) |
| Solaire | capteur non muet : pas `IO`, `TIMEOUT`, `WRONG_DEVICE`, `ADDRESS_CONFLICT` ni `CONFIGURATION`. **0 V la nuit n'est jamais une perte** ; la règle « 0 W à midi » est une règle serveur. |
| AC | PZEM valide **et** tension ≥ `AC_LOST_VOLTAGE_V` |
| Charges DC | au moins une voie configurée DC1/DC2/DC3/TV valide |
| GPS | position valide (`GPS_MAX_AGE_MS`) |
| RTC | DS1302 `valid` et `running` |
| GSM | `isSMSNetworkRegistered()` |

Anti-rebond :

- batterie, solaire, AC, DC, RTC : perdu après `COMPONENT_LOST_CYCLES` cycles invalides consécutifs (= `SENSOR_WARNING_FAILURE_COUNT`, 3), retrouvé après `COMPONENT_FOUND_CYCLES` (3) cycles valides consécutifs ;
- GPS et GSM : perdus après `GPS_LOST_AFTER_MS` / `GSM_LOST_AFTER_MS` (120 s) sans observation positive. Ils sont temporisés pour absorber le démarrage à froid du GNSS et le backoff de 15 s du modem après une erreur AT. Retour après 3 cycles ;
- délai minimal `COMPONENT_MIN_INTERVAL_MS` (300 s) entre deux D2C d'un même composant. Un changement survenu pendant ce délai **attend**, il n'est pas perdu. Si le composant revient à l'état déjà annoncé avant la fin du délai, rien n'est envoyé ;
- un seul D2C par cycle, qui regroupe tous les composants changés.

Démarrage : après le premier cycle de mesure, une trame initiale (`FLAGS` bit 1, `CHG` = 0, `STATE` complet). Elle n'ouvre pas le délai minimal : une perte juste après le boot est annoncée sans attendre. GPS et GSM y sont « présents » tant que leur délai de 120 s n'est pas écoulé (non encore déclarés perdus).

Composant non installé (`V2_*_CONFIGURED` = 0, etc.) : bit à 0, défaut 1 (`DISABLED`), jamais annoncé comme changé.

## 3. GSM et coupures réseau

Le GSM ne peut pas annoncer sa propre perte. Le D2C « GSM perdu » est créé pendant la coupure, reste dans la file NVS (urgent) et part au retour du réseau, avec son `RTC` et son `UPTIME` **d'origine**. Le D2C « GSM retrouvé » suit. Le serveur reconstruit donc la durée de coupure après coup. Le retry réutilise exactement le même texte signé.

## 4. File NVS

- capacité 16, dont au plus 4 périodiques (D2T2) : 12 places restent aux urgences (D2E et D2C) ;
- D2C n'évince jamais rien. File pleine : refus explicite, journal `[D2C] MESSAGE NON CREE`, et le moniteur repropose le changement au cycle suivant ;
- retrait de la file seulement après `+CMGS` puis `OK` (inchangé) ;
- au redémarrage, `D2Journal::begin()` revalide chaque D2C en file (HMAC, device, séquence). Sans cela, un D2C en attente aurait mis la file en `D2_STORAGE_FAULT`.

## 5. Signal (`CSQ`)

`AT+CSQ` est envoyé toutes les `GSM_SIGNAL_QUERY_INTERVAL_MS` (60 s), seulement quand le modem est prêt, la file vide et aucun envoi en cours. Comme `AT+CCLK`, un `ERROR` ou un timeout ramène le moteur à `Ready` **sans défaut**. Le D2C porte la dernière valeur si elle a moins de `GSM_SIGNAL_MAX_AGE_MS` (5 min), sinon 99.

## 6. Réglages (`config.h`)

| Macro | Défaut |
| --- | --- |
| `COMPONENT_MONITOR_ENABLED` | 1 (0 désactive totalement D2C) |
| `COMPONENT_LOST_CYCLES` | `SENSOR_WARNING_FAILURE_COUNT` (3) |
| `COMPONENT_FOUND_CYCLES` | 3 |
| `COMPONENT_MIN_INTERVAL_MS` | 300000 |
| `AC_LOST_VOLTAGE_V` | 50.0 |
| `GPS_LOST_AFTER_MS` / `GSM_LOST_AFTER_MS` | 120000 |
| `GSM_SIGNAL_QUERY_INTERVAL_MS` / `GSM_SIGNAL_MAX_AGE_MS` | 60000 / 300000 |

Tous ont un `#ifndef` et un `static_assert`. D2C n'existe que dans le profil `SMS_PRODUCTION` ; MQTT_TEST et HTTP_TEST compilent avec des stubs.

## 7. Tests

```powershell
python tests\d2c\run_tests.py
```

Codec (vecteurs, HMAC, bornes, ≤ 160 septets), file NVS, `AT+CSQ`, moniteur (anti-rebond, délai minimal, démarrage, solaire de nuit, oscillation, GPS, GSM perdu/retrouvé, file refusée, débordement de `millis()`).

```powershell
python tests\d2c\check_gateway_d2c.py --gateway-root ..\DJUA_SMS
```

Vecteur croisé : des trames produites par le C++ sont acceptées telles quelles par le parseur de la passerelle, HMAC vérifié.

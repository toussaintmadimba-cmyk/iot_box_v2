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
| Solaire | capteur non muet (pas `IO`, `TIMEOUT`, `WRONG_DEVICE`, `ADDRESS_CONFLICT` ni `CONFIGURATION`) **et** panneau non débranché selon la tension PV (§2 bis). **0 V la nuit n'est jamais une perte** ; la règle « 0 W à midi » reste une règle serveur. |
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

## 2 bis. Panneau solaire débranché (`SolarPresence`)

Physique utilisée : branché, un panneau donne des dizaines de volts dès qu'il fait jour, même couvert (ce sont le courant et la puissance qui baissent avec les nuages, pas la tension). Débranché, ou la nuit : environ 0 V. Câblage supposé : panneaux → PV IN → INA228 → PV OUT → PowerPlay, panneaux en parallèle (Voc < 85 V).

| Règle | Seuil (`config.h`) | Détection |
| --- | --- | --- |
| chute brutale d'un cycle à l'autre : de ≥ `SOLAR_DROP_FROM_V` (15 V) à < `SOLAR_PRESENT_V` (2 V). Un crépuscule prend des dizaines de minutes. | | ≈ 30 s (+ 3 cycles d'anti-rebond), à toute heure |
| < 2 V en journée (`SOLAR_DAY_START_HOUR` 8 h à `SOLAR_DAY_END_HOUR` 16 h, RTC valide) | `SOLAR_DAY_ABSENT_MS` (2 min) | panneau débranché la nuit ou au démarrage : vers 8 h 02 |
| < 2 V sans interruption, quelle que soit l'heure | `SOLAR_DARK_MAX_MS` (16 h) | secours si la RTC est invalide |
| retour : ≥ 2 V | 3 cycles | ≈ 30 s de jour |

Le D2C solaire « absent » porte alors le défaut `NONE` (capteur sain, pas de tension). Une mesure invalide intermédiaire ne compte pas comme chute brutale. Limite : un panneau débranché **la nuit** n'est connu que le lendemain matin. `SOLAR_VOLTAGE_RULE_ENABLED 0` revient à l'ancien comportement (seul un capteur muet rend le solaire absent).

**À valider au banc** : panneaux débranchés, PowerPlay branché, `[V2 SOL] V=` doit rester sous 1 V (le PowerPlay ne doit pas renvoyer de tension sur son entrée PV).

**Indicateurs locaux** : la décision « panneau branché » est calculée une seule fois par cycle (`solarPanelConnected()` dans `iot_box.ino`) et partagée par D2C et par l'alerte locale. Panneau débranché pendant 3 cycles → `[ALERT] sol=1`, LED d'alerte en avertissement et deux bips (une seule fois, au changement d'état). Différence assumée : l'alerte locale s'éteint dès la première mesure ≥ 2 V, le D2C « retrouvé » attend 3 cycles et le délai minimal.

## 2 ter. LED bleue (COMM) en production SMS

| LED | État |
| --- | --- |
| fixe | réseau GSM trouvé (`+CREG` enregistré), aucun envoi en cours |
| 1 s allumée / 1 s éteinte (`COMM_SLOW_BLINK_MS`) | recherche du réseau |
| clignotement rapide, 150 ms (`COMM_FAST_BLINK_MS`) | SMS en cours d'envoi (`AT+CMGS` jusqu'à `OK` ou échec) |
| éteinte | modem non configuré (`GSM_HARDWARE_CONFIGURED 0`) |

**LED d'alerte** : elle ne clignote plus en continu. Rafale de `ALERT_BURST_ON_MS` (10 s) dès que le niveau change (aucun / avertissement / critique / géorepérage), puis éteinte, et nouvelle rafale de 10 s toutes les `ALERT_BURST_PERIOD_MS` (5 min) tant que l'alerte dure. Le rythme du clignotement indique toujours le niveau : 500 ms avertissement, 150 ms critique. Le buzzer reste à une seule séquence par changement de niveau.

Une file NVS non vide en attente de retry ne fait plus clignoter la LED : seul l'envoi réel le fait. Les défauts (file, provisionnement) restent signalés par la LED d'alerte (`[ALERT] sms=1`).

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
| `SOLAR_VOLTAGE_RULE_ENABLED` | 1 |
| `SOLAR_PRESENT_V` / `SOLAR_DROP_FROM_V` | 2.0 / 15.0 V |
| `SOLAR_DAY_ABSENT_MS` / `SOLAR_DARK_MAX_MS` | 120000 / 57600000 (16 h) |
| `SOLAR_DAY_START_HOUR` / `SOLAR_DAY_END_HOUR` | 8 / 16 (heure locale RTC) |

Tous ont un `#ifndef` et un `static_assert`. D2C n'existe que dans le profil `SMS_PRODUCTION` ; MQTT_TEST et HTTP_TEST compilent avec des stubs.

## 7. Tests

```powershell
python tests\d2c\run_tests.py
```

Codec (vecteurs, HMAC, bornes, ≤ 160 septets), file NVS, `AT+CSQ`, moniteur (anti-rebond, délai minimal, démarrage, solaire de nuit, oscillation, GPS, GSM perdu/retrouvé, file refusée, débordement de `millis()`), panneau solaire (nuit de 12 h sans alerte, chute brutale, débranché la nuit, secours 16 h, trou de mesure, chaîne complète jusqu'au D2C).

```powershell
python tests\d2c\check_gateway_d2c.py --gateway-root ..\DJUA_SMS
```

Vecteur croisé : des trames produites par le C++ sont acceptées telles quelles par le parseur de la passerelle, HMAC vérifié.

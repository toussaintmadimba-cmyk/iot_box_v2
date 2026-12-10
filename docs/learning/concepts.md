# Concepts utiles dans l'IoT Box V2

## Configuration et architecture matérielle

**Rencontré dans :** `src/config.h` et `iot_box.ino`.

**Pourquoi il existe ici :** les paramètres définissent adresses, shunts,
limites et confirmations des composants. Le programme utilise une seule
architecture matérielle, avec choix du transport SMS/MQTT/HTTP.

**À retenir :** un `#define` agit à la compilation. Une confirmation à zéro
désactive une voie en attente de validation ; elle ne sélectionne pas un autre capteur.

**Exemple du projet :** `V2_BATTERY_CONFIGURED` autorise l'instance INA228 batterie.

## Bus I²C partagé

**Rencontré dans :** `src/drivers/i2c_bus.h` et `src/pins.h`.

**Pourquoi il existe ici :** BAT, SOL, TV et le circuit trois voies partagent
SDA21/SCL22 sans initialiser chacun leur propre bus.

**À retenir :** les adresses doivent être distinctes et correspondre aux straps réels.

**Exemple du projet :** INA228 à 0x40/0x41/0x44 ; INA3221 à 0x42.

## Shunt et calibration

**Rencontré dans :** `src/drivers/ina228.cpp`, `ina3221.cpp` et `src/config.h`.

**Pourquoi il existe ici :** le capteur déduit le courant de la chute de tension
sur une résistance connue. Chaque voie utilise sa résistance effective.

**À retenir :** 30 A/75 mV donne 2,5 mΩ ; à 30 A la dissipation atteint 2,25 W.
La calibration logicielle ne prouve pas la tenue thermique.

**Exemple du projet :** les trois INA228 ont des paramètres indépendants.

## UART logiciel

**Rencontré dans :** `src/firmware_v2.cpp` et `src/pins.h`.

**Pourquoi il existe ici :** les trois UART matériels servent à la console,
à l'A7670 et au NEO-8M. EspSoftwareSerial reçoit le PZEM sur GPIO35 et émet sur GPIO14.

**À retenir :** la réception dépend du traitement des fronts et doit être vérifiée
sous trafic GPS/modem simultané.

**Exemple du projet :** PZEM à 9600 bauds, sans partager UART1 ou UART2.

## Validité et énergie de fenêtre

**Rencontré dans :** `src/telemetry/energy_window.h` et `json_v3.h`.

**Pourquoi il existe ici :** une lecture correcte après une panne ne récupère
pas l'énergie manquante pendant cette panne.

**À retenir :** `valid` et `energy_complete` sont séparés ; une absence devient
null en JSON. Un vrai zéro conserve sa validité.

**Exemple du projet :** chaque entrée DC1/DC2/DC3/TV porte ses propres flags.

## NVS et retries immuables

**Rencontré dans :** `src/communication/d2_store.cpp` et `sms_scheduler.h`.

**Pourquoi il existe ici :** la file et les séquences survivent aux redémarrages ;
le retry doit représenter le même message au récepteur.

**À retenir :** ne pas effacer la NVS ni réutiliser une séquence.
Les textes stockés restent signés selon leur version.

**Exemple du projet :** `enqueueV3` insère atomiquement les deux parties D3.

## HMAC et acquittement modem

**Rencontré dans :** `src/communication/d3_codec.cpp` et `gsm.cpp`.

**Pourquoi il existe ici :** le récepteur vérifie l'authenticité des octets
du message avec la clé propre à l'appareil.

**À retenir :** HMAC ne chiffre pas. `+CMGS` puis `OK` signifient acceptation
par le modem ; le récepteur doit encore recevoir et vérifier les deux parties.

**Exemple du projet :** chaque SMS D3 porte sa propre séquence et signature.

## Maillage STL fermé

**Rencontré dans :** `3d/xt90i/xt90i_gen.py` et les STL générés.

**Pourquoi il existe ici :** le trancheur transforme les triangles du STL en
volume imprimable. Une surface ouverte ou des arêtes mal raccordées peuvent
faire interpréter le boîtier comme un volume incomplet.

**À retenir :** un maillage fermé et sans triangles dégénérés est nécessaire
pour une impression fiable, mais ne prouve pas que le jeu mécanique conviendra
à l'imprimante ou aux contacts réels.

**Exemple du projet :** les boîtiers XT90i sont contrôlés avant export ; les
coupons servent ensuite à vérifier le jeu réel après impression.

## Contrat de protocole avec la passerelle

**Rencontré dans :** `src/communication/d2t2_codec.cpp` et `DJUA_SMS/protocol/d2t2.py`.

**Pourquoi il existe ici :** la box encode le SMS en C++, la passerelle le décode
en Python. Les deux dépôts évoluent séparément mais doivent rester d'accord.

**À retenir :** vérifier ordre et largeur des bits, échelles, plages, flags et
clé HMAC. Une limite firmware plus large que le protocole fait échouer l'encodage
(ex. batterie validée jusqu'à 32,5 V, mais D2T2 plafonne à 32,000 V).

**Exemple du projet :** `specs[]` du firmware et `D2T2_LAYOUT` de la passerelle
décrivent les mêmes 25 champs.

## Secret hors du code source

**Rencontré dans :** `src/config.h`, `src/secrets.h`, `src/secrets.example.h`, `.gitignore`.

**Pourquoi il existe ici :** la clé HMAC était écrite dans `config.h`, versionné
et poussé. Elle vit maintenant dans `secrets.h`, ignoré par Git.

**À retenir :** `#if __has_include("secrets.h")` inclut le fichier seulement s'il
existe. Au démarrage, `autoProvisionIfAbsent()` réécrit la NVS avec la clé
compilée si elle diffère : la clé de `secrets.h` gagne toujours sur un
provisionnement série. Changer la clé impose de reflasher la box et de mettre la
même valeur dans `gateway.env`.

**Exemple du projet :** `secrets.example.h` contient une valeur non hexadécimale,
ignorée par le firmware tant qu'elle n'est pas remplacée.

## Branche locale et branche distante

**Rencontré dans :** les branches `TEST` des deux dépôts.

**Pourquoi il existe ici :** les branches `TEST` créées sur GitHub n'étaient pas
visibles sur le PC.

**À retenir :** `git fetch` télécharge les nouveautés de GitHub sans toucher au
code ; `origin/TEST` est la copie distante, `TEST` la branche locale de travail.
`git pull` = `fetch` + fusion. Les modifications non commitées suivent un
changement de branche.

**Exemple du projet :** `iot_box/TEST` a 1 commit d'avance sur `origin/TEST`
(« modification horodotage », pas encore poussé).

## Anti-rebond (debounce)

**Rencontré dans :** `src/status/component_monitor.cpp` (trame D2C).

**Pourquoi il existe ici :** une seule mesure ratée (bruit I²C, PZEM lent) ne doit pas
déclencher un SMS « composant perdu ». On exige 3 cycles consécutifs pour déclarer
une perte et 3 pour un retour, et on espace les annonces d'au moins 300 s.

**À retenir :** sans anti-rebond, un capteur qui oscille enverrait un SMS toutes les
10 s. Le GPS et le GSM sont temporisés au temps (120 s), car leurs coupures
normales durent plus longtemps qu'un cycle.

**Exemple du projet :** test « oscillation » de `tests/d2c/d2c_host.cpp` : 30 cycles
alternés, aucun D2C émis.

## Machine à états pure, testable sur PC

**Rencontré dans :** `ComponentMonitor` (aucun `#include <Arduino.h>`).

**Pourquoi il existe ici :** la logique de décision reçoit les observations et l'heure
en paramètres, au lieu de lire les capteurs ou `millis()` elle-même. On peut donc la
compiler sur PC (MSVC) et rejouer des scénarios de plusieurs heures en une seconde.

**À retenir :** séparer « décider » (pur, testé en host) de « lire / envoyer »
(colle Arduino dans `iot_box.ino`, vérifiée par compilation et sur banc).

**Exemple du projet :** `monitorComponents()` construit un `ComponentSample`, puis
appelle `update()` ; `acknowledge()` n'est appelé que si la file NVS a accepté le SMS.

## Observabilité : ce qu'un capteur peut prouver

**Rencontré dans :** page web « Intégrité du kit », règle `SolarPresence`.

**Pourquoi il existe ici :** la box est intercalée sur chaque câble (IN → shunt INA → OUT).
Le shunt est un fil : IN et OUT sont toujours à la même tension. La box ne voit que la
tension de celui qui « pousse » sur la ligne et le courant qui passe.

**À retenir :** avant de promettre un état (« débranché »), chercher une mesure qui
**diffère toujours** entre les deux cas. Batterie absente : 0 V au lieu de 22 V, prouvable.
Appareil débranché ou éteint : 0 A dans les deux cas, impossible à distinguer — c'est au
serveur, avec le contexte, de l'interpréter.

**Exemple du projet :** « Onduleur » et « Sortie AC » de la page web sont la même ligne
mesurée par le PZEM : la tension dit « onduleur présent », la puissance dit « charge qui consomme ».

## Signature physique (tension PV)

**Rencontré dans :** `SolarPresence` (`src/status/component_monitor.cpp`).

**Pourquoi il existe ici :** branché ou débranché, un panneau donne 0 V la nuit. Mais de
jour, même couvert, un panneau branché garde des dizaines de volts : les nuages font
baisser le courant, pas la tension. Et un coucher de soleil fait chuter la tension en
dizaines de minutes, un débranchement en une seconde.

**À retenir :** la **vitesse** d'un changement est une information. Chute brutale → débranché
(≈ 30 s) ; sombre en pleine journée → débranché (2 min) ; la nuit → impossible à savoir, on
attend le matin. Une règle « 0 W » aurait donné de fausses alertes à chaque nuage.

**Exemple du projet :** test « chute brutale » : 38 V puis 0,1 V au cycle suivant → absent,
même sans horloge.

## Source unique de vérité

**Rencontré dans :** `solarPanelConnected()` (`iot_box.ino`), utilisée par `recordV2SensorStatus()`
(LED/buzzer) et `monitorComponents()` (D2C).

**Pourquoi il existe ici :** si l'alerte locale et le SMS calculaient chacun « panneau branché »
de leur côté, ils finiraient par diverger : le technicien verrait la box au vert pendant que
la page web dit « débranché ». `SolarPresence` garde aussi un historique (tension précédente) :
l'appeler deux fois par cycle fausserait la détection de chute brutale.

**À retenir :** une décision = un seul endroit qui la calcule, plusieurs consommateurs qui la lisent.

**Exemple du projet :** dans `sampleWindow()`, `const bool solarConnected = solarPanelConnected(...)`
est passé aux deux fonctions.

## Indicateur d'état : montrer ce qui se passe, pas ce qui attend

**Rencontré dans :** LED bleue, `updateSMSDeviceStatus()` (`src/status/device_status.cpp`).

**Pourquoi il existe ici :** avant, la LED clignotait vite dès qu'un SMS attendait dans la file,
même pendant les minutes d'attente entre deux retries. Maintenant elle clignote vite seulement
pendant l'envoi réel (`AT+CMGS` en cours : `scheduler.activeIndex() >= 0`).

**À retenir :** une LED a peu d'états ; chaque état doit répondre à une seule question visible
par le technicien (réseau ? envoi ?). Les défauts ont leur propre LED (alerte).

**Exemple du projet :** fixe = réseau trouvé, 1 s = recherche, 150 ms = envoi.

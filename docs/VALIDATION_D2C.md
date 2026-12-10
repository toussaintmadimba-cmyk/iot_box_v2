# Validation réelle — D2C, solaire, LED (kit Sun King PowerPlay)

Cocher au fur et à mesure. Noter pour chaque test : date, heure, ligne de log observée.
Moniteur série à 115200 bauds pendant tous les tests.

## 0. Préparation

- [ ] Fermer l'onglet `config.h` dans l'Arduino IDE
- [ ] Erase All Flash = **Disabled**, carte ESP32 Dev Module
- [ ] Pi : `gateway.env` contient la **nouvelle** clé HMAC et le code D2C (`git log -1` = `182ec5f` ou plus récent), service redémarré
- [ ] SIM de la box avec crédit SMS, antenne GSM branchée
- [ ] Heure de test notée (la règle solaire « journée » ne marche qu'entre 8 h et 16 h)

## 1. Démarrage

| # | Action | Attendu (log) | OK |
| --- | --- | --- | --- |
| 1.1 | Téléverser | compilation sans `config.h incomplet` | [ ] |
| 1.2 | Démarrage | `Provisionnement auto NVS OK ... seq=<N>` avec N ≠ 1 (ou pas de ligne si clé déjà à jour) | [ ] |
| 1.3 | Démarrage | `etat=D2_READY` | [ ] |
| 1.4 | 1er cycle (~10 s) | `[D2C] durablement enregistre` (trame de démarrage) | [ ] |

## 2. LED bleue (COMM)

| # | Action | Attendu | OK |
| --- | --- | --- | --- |
| 2.1 | Démarrage, réseau pas encore trouvé | clignote lentement (1 s allumée / 1 s éteinte) | [ ] |
| 2.2 | Réseau trouvé | **fixe** | [ ] |
| 2.3 | Pendant un envoi (`[SMS] Envoi en cours`) | clignote **vite** quelques secondes, puis redevient fixe | [ ] |
| 2.4 | Débrancher l'antenne GSM | repasse en clignotement lent | [ ] |

## 3. Envoi SMS et passerelle

| # | Action | Attendu | OK |
| --- | --- | --- | --- |
| 3.1 | Attendre un envoi | `[SMS] Accepte par modem/operateur` ; `[ALERT] tele=0` | [ ] |
| 3.2 | Journal de la Pi (`journalctl -u djua-sms-gateway -f`) | D2T2 accepté, **pas** de `AUTH_INVALID` | [ ] |
| 3.3 | Journal de la Pi | D2C de démarrage : `MQTT_OUTBOX_CREATED ... protocol=D2C` | [ ] |
| 3.4 | Si `tele=1` | noter les lignes `[GSM]` qui précèdent (crédit, réseau, alimentation) | [ ] |

## 4. Panneau solaire (règle de tension)

| # | Action | Attendu | OK |
| --- | --- | --- | --- |
| 4.1 | Panneaux **débranchés**, PowerPlay **branché** sur PV OUT | `[V2 SOL] V=` **< 1 V** (sinon : régler `SOLAR_VOLTAGE_RULE_ENABLED 0` et me prévenir) | [ ] |
| 4.2 | Démarrer la box panneaux débranchés, entre 8 h et 16 h | `[ALERT] ... sol=1` environ **2 min 30** après le démarrage | [ ] |
| 4.3 | Panneaux branchés au soleil (> 15 V), puis **débrancher** | `sol=1` et D2C solaire absent en **≈ 30 s** | [ ] |
| 4.4 | **Rebrancher** au soleil | `sol=0` dès la 1re mesure ; D2C « retrouvé » ≥ 5 min après la perte | [ ] |
| 4.5 | Laisser branché une nuit entière | **aucun** `sol=1` entre le coucher et le lever | [ ] |
| 4.6 | Page web / journal Pi | solaire `present=false`, `fault=NONE` → « Panneau débranché » | [ ] |

## 5. Batterie du kit

| # | Action | Attendu | OK |
| --- | --- | --- | --- |
| 5.1 | Kit en marche, **débrancher la batterie** de la ligne BAT | `[V2 BAT] V=` **< 18 V** puis `bat=1` en ≈ 30 s (si la tension reste ~24 V : le PowerPlay alimente la ligne, me prévenir) | [ ] |
| 5.2 | Rebrancher | `bat=0` ; D2C « retrouvé » | [ ] |

## 6. AC (onduleur en mode UPS)

| # | Action | Attendu | OK |
| --- | --- | --- | --- |
| 6.1 | Débrancher l'AC IN de la box | `ac=1` en ≈ 30 s, D2C AC absent | [ ] |
| 6.2 | Rebrancher | `ac=0`, D2C retrouvé ≥ 5 min après | [ ] |
| 6.3 | Batterie **et** AC absentes ensemble | niveau CRITIQUE, 3 bips **une seule fois** | [ ] |

## 7. GPS et GSM

| # | Action | Attendu | OK |
| --- | --- | --- | --- |
| 7.1 | Couvrir / débrancher l'antenne GPS > 2 min | D2C GPS absent | [ ] |
| 7.2 | Débrancher l'antenne GSM > 2 min puis rebrancher | à la reconnexion : D2C « GSM perdu » (heure d'origine) **puis** D2C « GSM retrouvé » | [ ] |

## 8. LED d'alerte et buzzer

| # | Action | Attendu | OK |
| --- | --- | --- | --- |
| 8.1 | Provoquer une alerte (ex. débrancher AC) | LED d'alerte clignote **10 s** puis s'éteint | [ ] |
| 8.2 | Laisser l'alerte 6 min | nouvelle rafale de 10 s à **5 min** | [ ] |
| 8.3 | Pendant toute l'alerte | buzzer : **une** séquence au début seulement | [ ] |
| 8.4 | Supprimer la cause | LED reste éteinte | [ ] |

## 9. Persistance (file NVS)

| # | Action | Attendu | OK |
| --- | --- | --- | --- |
| 9.1 | Antenne GSM débranchée, provoquer 2 D2C (débrancher AC puis batterie) | `file=` augmente | [ ] |
| 9.2 | Couper l'alimentation de la box, la rallumer | même `file=` au démarrage, **pas** de `D2_STORAGE_FAULT` | [ ] |
| 9.3 | Rebrancher l'antenne | les SMS en attente partent, la Pi les accepte (doublons éventuels : `DUPLICATE`, normal) | [ ] |

## 10. Énergie

| # | Action | Attendu | OK |
| --- | --- | --- | --- |
| 10.1 | Au soleil, comparer D2T2 sur 1 h | somme de `solar.energy_interval_wh` ≈ puissance moyenne × 1 h | [ ] |
| 10.2 | Périodes avec une mesure ratée | drapeau `SOLAR_ENERGY_COMPLETE` = 0 sur ces périodes | [ ] |

## Résultat

- Tests OK : ___ / ___
- Problèmes observés (copier le log) :

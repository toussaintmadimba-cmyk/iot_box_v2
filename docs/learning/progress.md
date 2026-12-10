# Progression

## Concepts compris

Aucun concept n'est considéré comme maîtrisé sans vérification de la
compréhension de l'utilisateur.

## En apprentissage

- Architecture matérielle unique : `iot_box.ino` lance le firmware V2 ;
  les profils SMS/MQTT/HTTP choisissent uniquement le transport.
- I²C partagé : trois INA228 et un INA3221 sur quatre adresses distinctes.
- Shunt et calibration : résistance réelle, sens du courant et puissance
  admissible déterminent les paramètres de chaque voie.
- UART matériel et logiciel : console, A7670 et NEO-8M ont leurs UART dédiés ;
  EspSoftwareSerial sert au PZEM à 9600 bauds.
- Validité et complétude : mesure instantanée correcte et énergie de fenêtre
  complète sont deux informations différentes.
- NVS, séquences et retries : un SMS signé persiste et se retransmet identique.
- HMAC et livraison : authentifier un message ne le chiffre pas et ne garantit
  pas sa réception.
- Localisation : source, âge, HDOP et précision métrique inconnue restent distincts.
- RTC : date locale GMT+1 et epoch UTC ; une heure de compilation ne suffit
  pas à valider une horloge réelle.

## Nouveaux concepts

- Suppression d'un pilote : retirer les macros ne suffit pas ; il faut retirer
  les appels, les structures de mesure, les bancs et les guides qui en dépendent.
- Modèle V3 : DC1/DC2/DC3/TV gardent leur identité dans le JSON et dans D3.
- Insertion atomique : les deux SMS d'une fenêtre entrent ensemble dans la NVS.
- Maillage STL fermé : les triangles doivent former un volume fermé pour que
  le trancheur reconnaisse correctement les boîtiers XT90i ; l'ajustement reste
  à vérifier avec les coupons imprimés.
- Contrat de protocole firmware ↔ passerelle (2026-12-09) : D2T2 vérifié
  compatible champ par champ avec DJUA_SMS.
- Secret hors du code (2026-12-09) : clé HMAC déplacée dans `secrets.h`
  ignoré par Git, puis rotation de la clé des deux côtés.
- Branche locale / distante et `git fetch` (2026-12-09).

## À revoir

- Rôle d'un `#define` : il configure le programme compilé ; il n'atteste pas
  que le composant est physiquement présent et validé.
- Pourquoi un scanner I²C ne détecte pas deux circuits à la même adresse.
- Différence entre tests de bus simulé, compilation ESP32 et essai matériel.
- Pourquoi les messages stockés se lisent selon leur version, indépendamment
  du choix des capteurs du firmware.
- Git : rôle de `git fetch` et lien entre branche locale et branche GitHub
  (question posée deux fois pendant la session du 2026-12-09).
- Différence entre `.gitignore` et `git rm --cached`.

## Session du 2026-12-09 — trame D2C

- Nouveaux : anti-rebond, machine à états pure testée en host, vecteur croisé
  firmware → passerelle, priorité des événements dans l'outbox HTTP.
- À vérifier par checkpoint : pourquoi le D2C « GSM perdu » arrive après le retour du réseau.

## Session du 2026-12-09 (suite) — intégrité du kit Sun King PowerPlay

- Nouveaux : observabilité (une mesure doit différer toujours entre deux cas pour les
  distinguer), signature physique (vitesse de chute de la tension PV), répartition
  firmware / serveur selon qui possède le contexte.
- Décisions prises par l'utilisateur : DC1/DC2/DC3/TV exclus de la détection ; kits en
  mode UPS ; panneaux en parallèle ; box alimentée par sa propre batterie.
- Questions bien posées par l'utilisateur : « pourquoi sol=0 alors que rien n'est branché ? »,
  « pas moyen de quelque chose de plus instantané ? » → a conduit à la règle chute brutale.
- À vérifier par checkpoint : pourquoi un appareil débranché d'une sortie est indétectable
  alors qu'un panneau débranché l'est (de jour).
- À revoir : `[ALERT]` (alerte locale LED/buzzer) et D2C (SMS serveur) partent des mêmes
  mesures mais n'ont ni le même destinataire ni le même anti-rebond.
- Décision utilisateur : l'alerte locale solaire suit la règle D2C ; le buzzer ne bipe qu'au
  changement d'état (pas en continu). LED bleue : fixe = réseau, 1 s = recherche, rapide = envoi.
- Décision utilisateur : LED d'alerte par rafales (10 s toutes les 5 min) au lieu d'un
  clignotement continu ; `tele` reste une alerte locale (non transmise).
- Nouveau : source unique de vérité — `solarPanelConnected()` décide une fois, l'alerte et le
  D2C consomment la même valeur.

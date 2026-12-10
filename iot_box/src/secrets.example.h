#pragma once
// Modele : copier ce fichier en secrets.h (ignore par Git) et y mettre la vraie cle.
// Generer une cle : python -c "import secrets; print(secrets.token_hex(32))"
// La meme cle doit figurer dans D2_HMAC_KEYS_JSON de DJUA_SMS (config/gateway.env).
// Valeur non hexadecimale : tant qu'elle n'est pas remplacee, le firmware l'ignore.
#define D2_DEFAULT_HMAC_KEY_HEX "REMPLACER_PAR_64_CARACTERES_HEXADECIMAUX"

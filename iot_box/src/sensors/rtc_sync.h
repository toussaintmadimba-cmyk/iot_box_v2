#pragma once

#include <stdint.h>

// Ordonnanceur non bloquant, appele depuis loop() apres location.update().
void updateRTCSync(uint32_t now);

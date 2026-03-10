#pragma once

#include "esp_err.h"

/**
 * Start captive portal in AP mode.
 * Blocks until user submits configuration, then reboots.
 */
void captive_portal_start(void);

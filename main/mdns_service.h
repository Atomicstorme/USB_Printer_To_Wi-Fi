#pragma once

#include <stdint.h>
#include "esp_err.h"

/**
 * Start mDNS and advertise the printer bridge service.
 *
 * @param hostname      mDNS hostname (e.g. "esp32-printer" → esp32-printer.local)
 * @param friendly_name Human-readable printer name
 * @param port          TCP port the print server listens on (usually 9100)
 */
esp_err_t mdns_service_start(const char *hostname,
                              const char *friendly_name,
                              uint16_t    port);

#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "esp_err.h"

/**
 * Initialise the USB Host Library and start the daemon + client tasks.
 * Call once after WiFi is up.
 */
esp_err_t printer_host_init(void);

/**
 * Send @p len bytes of raw print data to the USB printer.
 * Blocks until all data is transferred or an error occurs.
 * Returns ESP_ERR_INVALID_STATE if no printer is connected.
 */
esp_err_t printer_send_data(const uint8_t *data, size_t len);

/** Returns true if a USB printer is currently connected and claimed. */
bool printer_is_connected(void);

#pragma once

#include "esp_err.h"

/**
 * Start the HTTP + WebSocket server on port 80.
 *
 * Installs a custom vprintf so every ESP_LOGx line is:
 *   1. Printed to UART (serial monitor unchanged)
 *   2. Pushed into a 40-line ring buffer (history for new browser tabs)
 *   3. Broadcast to all connected WebSocket clients as JSON
 *
 * Endpoints:
 *   GET  /     — dashboard HTML page
 *   GET  /ws   — WebSocket (live logs + status)
 *   POST /restart — reboots the ESP32
 *
 * Must be called after wifi_manager_wait_connected() and after
 * tcp_server_start() so that job counts are meaningful.
 */
esp_err_t web_server_start(void);

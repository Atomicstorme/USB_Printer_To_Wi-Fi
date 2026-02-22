#pragma once

#include <stdint.h>
#include "esp_err.h"

/**
 * Start the TCP server on @p port in a background task.
 * Each incoming connection is treated as one print job:
 *   connect → receive data → forward to USB → disconnect.
 */
esp_err_t tcp_server_start(uint16_t port);

/** Returns the total number of print jobs completed since boot. */
uint32_t tcp_server_get_job_count(void);

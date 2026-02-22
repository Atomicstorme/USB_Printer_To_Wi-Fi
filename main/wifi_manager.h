#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

void wifi_manager_init(void);
void wifi_manager_connect(const char *ssid, const char *pass);
void wifi_manager_wait_connected(void);
bool wifi_manager_is_connected(void);

/**
 * Copy the current SSID and IP address into the caller-supplied buffers.
 * Buffers are zeroed first; on disconnect the IP will be empty string.
 */
void wifi_manager_get_info(char *ssid_buf, size_t ssid_len,
                            char *ip_buf,   size_t ip_len);

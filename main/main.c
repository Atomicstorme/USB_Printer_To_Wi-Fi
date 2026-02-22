#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "esp_log.h"

#include "config.h"
#include "wifi_manager.h"
#include "printer_host.h"
#include "tcp_server.h"
#include "mdns_service.h"
#include "web_server.h"

static const char *TAG = "main";

void app_main(void)
{
    /* NVS is required by the WiFi driver */
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ESP_LOGI(TAG, "=== USB-to-WiFi Printer Bridge ===");

    /* 1. Connect to the home network */
    wifi_manager_init();
    wifi_manager_connect(WIFI_SSID, WIFI_PASS);
    wifi_manager_wait_connected();  /* blocks until IP is assigned */

    /* 2. Advertise on the local network via mDNS */
    mdns_service_start(PRINTER_HOSTNAME, PRINTER_NAME, PRINTER_PORT);

    /* 3. Start Web UI (HTTP + WebSocket on port 80) */
    web_server_start();

    /* 4. Start USB Host — the printer can be plugged in at any time */
    printer_host_init();

    /* 5. Start TCP server on port 9100 (RAW/JetDirect) */
    tcp_server_start(PRINTER_PORT);

    ESP_LOGI(TAG, "Bridge ready.");
    ESP_LOGI(TAG, "  Printer hostname : %s.local", PRINTER_HOSTNAME);
    ESP_LOGI(TAG, "  Print port       : %d (RAW/JetDirect)", PRINTER_PORT);
    ESP_LOGI(TAG, "");
    ESP_LOGI(TAG, "Windows setup:");
    ESP_LOGI(TAG, "  Devices & Printers -> Add a printer -> Add a local printer");
    ESP_LOGI(TAG, "  -> Create a new port: Standard TCP/IP Port");
    ESP_LOGI(TAG, "  -> Hostname: %s.local  (or IP from serial log above)", PRINTER_HOSTNAME);
    ESP_LOGI(TAG, "  -> Port name: RAW  Port number: %d", PRINTER_PORT);
    ESP_LOGI(TAG, "  -> Select your printer driver from the list");
}

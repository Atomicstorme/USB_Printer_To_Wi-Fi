#include "mdns.h"
#include "esp_log.h"
#include "mdns_service.h"

static const char *TAG = "mdns";

esp_err_t mdns_service_start(const char *hostname,
                              const char *friendly_name,
                              uint16_t    port)
{
    ESP_ERROR_CHECK(mdns_init());
    ESP_ERROR_CHECK(mdns_hostname_set(hostname));
    ESP_ERROR_CHECK(mdns_instance_name_set(friendly_name));

    /*
     * _pdl-datastream._tcp is the standard mDNS service type for RAW/port-9100
     * printing.  macOS, Linux (CUPS), and some Windows tools recognise it.
     * Windows users typically add the printer manually via Standard TCP/IP Port.
     */
    mdns_txt_item_t txt[] = {
        { "txtvers", "1" },
        { "pdl",     "application/octet-stream" },
        { "note",    "ESP32-S3 USB Printer Bridge" },
    };

    esp_err_t err = mdns_service_add(
        friendly_name,
        "_pdl-datastream", "_tcp",
        port,
        txt, sizeof(txt) / sizeof(txt[0]));

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "mdns_service_add failed: %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "mDNS: %s.local  port %u", hostname, port);
    return ESP_OK;
}

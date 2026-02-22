#include <string.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "esp_log.h"
#include "usb/usb_host.h"

#include "config.h"
#include "printer_host.h"

static const char *TAG = "printer_host";

/* USB Printer class constants (USB 2.0 spec, class code 07h) */
#define USB_CLASS_PRINTER  0x07

/* ---- State ---- */

static usb_host_client_handle_t s_client_hdl     = NULL;
static usb_device_handle_t      s_dev_hdl         = NULL;
static uint8_t                  s_bulk_out_ep     = 0;
static uint8_t                  s_printer_intf    = 0xFF;
static volatile bool            s_printer_ready   = false;

/* Semaphore signalled by the bulk-OUT transfer callback */
static SemaphoreHandle_t s_xfer_done;
/* Transfer result written by the callback, read by sender */
static volatile esp_err_t s_xfer_result;
/* Prevents two tasks from sending concurrently */
static SemaphoreHandle_t s_send_mutex;

/* ---- Transfer callback ---- */

static void bulk_out_cb(usb_transfer_t *transfer)
{
    /* Called from USB Host Library task context — safe to use regular Give */
    if (transfer->status == USB_TRANSFER_STATUS_COMPLETED) {
        s_xfer_result = ESP_OK;
    } else {
        ESP_LOGE(TAG, "Bulk OUT transfer failed: status %d", (int)transfer->status);
        s_xfer_result = ESP_FAIL;
    }
    xSemaphoreGive(s_xfer_done);
}

/* ---- Descriptor parsing ---- */

/**
 * Walk the active configuration descriptor looking for a Printer class
 * interface (bInterfaceClass == 0x07) and its bulk OUT endpoint.
 * Populates s_printer_intf and s_bulk_out_ep.
 * Returns true on success.
 */
static bool find_printer_endpoints(const usb_config_desc_t *cfg)
{
    const uint8_t *p   = (const uint8_t *)cfg;
    int remaining      = cfg->wTotalLength;
    bool in_printer    = false;

    s_printer_intf = 0xFF;
    s_bulk_out_ep  = 0;

    while (remaining > 0) {
        const usb_standard_desc_t *desc = (const usb_standard_desc_t *)p;
        if (desc->bLength == 0) break;

        switch (desc->bDescriptorType) {

            case USB_B_DESCRIPTOR_TYPE_INTERFACE: {
                const usb_intf_desc_t *intf = (const usb_intf_desc_t *)desc;
                in_printer = (intf->bInterfaceClass == USB_CLASS_PRINTER);
                if (in_printer) {
                    s_printer_intf = intf->bInterfaceNumber;
                    ESP_LOGI(TAG, "Printer interface found: num=%u alt=%u protocol=%u",
                             intf->bInterfaceNumber,
                             intf->bAlternateSetting,
                             intf->bInterfaceProtocol);
                }
                break;
            }

            case USB_B_DESCRIPTOR_TYPE_ENDPOINT: {
                if (!in_printer) break;
                const usb_ep_desc_t *ep = (const usb_ep_desc_t *)desc;
                bool is_bulk = ((ep->bmAttributes & USB_BM_ATTRIBUTES_XFERTYPE_MASK)
                                == USB_BM_ATTRIBUTES_XFER_BULK);
                bool is_out  = !(ep->bEndpointAddress & 0x80);
                if (is_bulk && is_out) {
                    s_bulk_out_ep = ep->bEndpointAddress;
                    ESP_LOGI(TAG, "Bulk OUT endpoint: 0x%02x  MPS=%u",
                             ep->bEndpointAddress, ep->wMaxPacketSize);
                }
                break;
            }

            default:
                break;
        }

        p         += desc->bLength;
        remaining -= desc->bLength;
    }

    return (s_printer_intf != 0xFF && s_bulk_out_ep != 0);
}

/* ---- Client event callback ---- */

static void client_event_cb(const usb_host_client_event_msg_t *msg, void *arg)
{
    switch (msg->event) {

        case USB_HOST_CLIENT_EVENT_NEW_DEV: {
            uint8_t addr = msg->new_dev.address;
            ESP_LOGI(TAG, "USB device connected at address %u", addr);

            if (usb_host_device_open(s_client_hdl, addr, &s_dev_hdl) != ESP_OK) {
                ESP_LOGE(TAG, "Could not open USB device");
                break;
            }

            const usb_config_desc_t *cfg_desc;
            if (usb_host_get_active_config_descriptor(s_dev_hdl, &cfg_desc) != ESP_OK) {
                ESP_LOGE(TAG, "Could not get config descriptor");
                usb_host_device_close(s_client_hdl, s_dev_hdl);
                s_dev_hdl = NULL;
                break;
            }

            if (!find_printer_endpoints(cfg_desc)) {
                ESP_LOGW(TAG, "Device is not a USB printer — ignoring");
                usb_host_device_close(s_client_hdl, s_dev_hdl);
                s_dev_hdl = NULL;
                break;
            }

            if (usb_host_interface_claim(s_client_hdl, s_dev_hdl,
                                         s_printer_intf, 0) != ESP_OK) {
                ESP_LOGE(TAG, "Could not claim printer interface");
                usb_host_device_close(s_client_hdl, s_dev_hdl);
                s_dev_hdl = NULL;
                break;
            }

            s_printer_ready = true;
            ESP_LOGI(TAG, "Printer ready");
            break;
        }

        case USB_HOST_CLIENT_EVENT_DEV_GONE: {
            ESP_LOGI(TAG, "USB device disconnected");
            s_printer_ready = false;

            if (s_dev_hdl) {
                if (s_printer_intf != 0xFF) {
                    usb_host_interface_release(s_client_hdl, s_dev_hdl, s_printer_intf);
                }
                usb_host_device_close(s_client_hdl, s_dev_hdl);
                s_dev_hdl      = NULL;
                s_printer_intf = 0xFF;
                s_bulk_out_ep  = 0;
            }

            /* Unblock any waiting sender so it can return an error */
            s_xfer_result = ESP_FAIL;
            xSemaphoreGive(s_xfer_done);
            break;
        }

        default:
            break;
    }
}

/* ---- USB Host Library daemon task ---- */

static void usb_daemon_task(void *arg)
{
    while (true) {
        uint32_t flags;
        usb_host_lib_handle_events(portMAX_DELAY, &flags);
        if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS) {
            ESP_LOGD(TAG, "USB: no clients");
        }
    }
    vTaskDelete(NULL);
}

/* ---- USB printer client task ---- */

static void usb_client_task(void *arg)
{
    const usb_host_client_config_t client_cfg = {
        .is_synchronous = false,
        .max_num_event_msg = 5,
        .async = {
            .client_event_callback = client_event_cb,
            .callback_arg = NULL,
        },
    };
    ESP_ERROR_CHECK(usb_host_client_register(&client_cfg, &s_client_hdl));

    while (true) {
        usb_host_client_handle_events(s_client_hdl, portMAX_DELAY);
    }
    vTaskDelete(NULL);
}

/* ---- Public API ---- */

esp_err_t printer_host_init(void)
{
    s_xfer_done  = xSemaphoreCreateBinary();
    s_send_mutex = xSemaphoreCreateMutex();

    const usb_host_config_t host_cfg = {
        .skip_phy_setup = false,
        .intr_flags = ESP_INTR_FLAG_LEVEL1,
    };
    ESP_ERROR_CHECK(usb_host_install(&host_cfg));

    xTaskCreate(usb_daemon_task, "usb_daemon",
                TASK_STACK_USB_DAEMON, NULL, TASK_PRIORITY_USB, NULL);
    xTaskCreate(usb_client_task, "usb_client",
                TASK_STACK_USB_CLIENT, NULL, TASK_PRIORITY_USB, NULL);

    ESP_LOGI(TAG, "USB Host initialised — waiting for printer...");
    return ESP_OK;
}

bool printer_is_connected(void)
{
    return s_printer_ready;
}

esp_err_t printer_send_data(const uint8_t *data, size_t len)
{
    if (!s_printer_ready || s_dev_hdl == NULL || s_bulk_out_ep == 0) {
        ESP_LOGW(TAG, "Printer not connected, dropping %u bytes", (unsigned)len);
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(s_send_mutex, portMAX_DELAY);

    esp_err_t ret    = ESP_OK;
    size_t    offset = 0;

    while (offset < len) {
        size_t chunk = len - offset;
        if (chunk > USB_BULK_MAX_XFER) chunk = USB_BULK_MAX_XFER;

        usb_transfer_t *xfer;
        if (usb_host_transfer_alloc(chunk, 0, &xfer) != ESP_OK) {
            ESP_LOGE(TAG, "Transfer alloc failed");
            ret = ESP_ERR_NO_MEM;
            break;
        }

        xfer->device_handle    = s_dev_hdl;
        xfer->bEndpointAddress = s_bulk_out_ep;
        xfer->callback         = bulk_out_cb;
        xfer->context          = NULL;
        xfer->num_bytes        = (int)chunk;
        memcpy(xfer->data_buffer, data + offset, chunk);

        if (usb_host_transfer_submit(xfer) != ESP_OK) {
            ESP_LOGE(TAG, "Transfer submit failed");
            usb_host_transfer_free(xfer);
            ret = ESP_FAIL;
            break;
        }

        /* Wait for bulk_out_cb (or device removal) to signal completion */
        xSemaphoreTake(s_xfer_done, portMAX_DELAY);
        usb_host_transfer_free(xfer);

        if (s_xfer_result != ESP_OK) {
            ret = s_xfer_result;
            break;
        }

        offset += chunk;
    }

    xSemaphoreGive(s_send_mutex);
    return ret;
}

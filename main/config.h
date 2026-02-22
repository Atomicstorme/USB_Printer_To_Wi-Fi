#pragma once

// =============================================================
//  USER CONFIGURATION — edit this file before flashing
// =============================================================

// WiFi credentials
#define WIFI_SSID           "pretty fly for a WI-FIv2"
#define WIFI_PASS           "Bnzmn65651"
#define WIFI_MAX_RETRY      10

// mDNS hostname: printer will be reachable at <PRINTER_HOSTNAME>.local
#define PRINTER_HOSTNAME    "esp32-printer"
// Friendly name shown in printer dialogs
#define PRINTER_NAME        "ESP32 USB Printer"
// RAW/JetDirect port — 9100 is the standard; Windows uses this directly
#define PRINTER_PORT        9100

// =============================================================
//  Internal tunables (safe to leave as-is)
// =============================================================

// Max bytes sent to the USB printer per transfer chunk
#define USB_BULK_MAX_XFER   4096

// FreeRTOS task stacks (bytes)
#define TASK_STACK_USB_DAEMON   4096
#define TASK_STACK_USB_CLIENT   4096
#define TASK_STACK_TCP_SERVER   6144

// FreeRTOS task priorities (higher = more urgent)
#define TASK_PRIORITY_USB   5
#define TASK_PRIORITY_TCP   5

// TCP receive buffer per connection (bytes)
#define TCP_RX_BUF_SIZE     4096

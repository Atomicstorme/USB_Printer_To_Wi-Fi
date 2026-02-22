# USB-to-WiFi Printer Bridge — Project Context

## What this project does
ESP32-S3-DevKitC-1 acts as a USB→WiFi bridge for a USB printer.
The computer sends print jobs over WiFi to TCP port 9100 (RAW/JetDirect);
the ESP32-S3 forwards the raw data to the physically attached USB printer.

## Status
**Fully working.** Canon MG2460 detected, enumerated, and printing successfully.

## Hardware
- **Board**: ESP32-S3-DevKitC-1 (two USB-C ports)
- **UART port** (labeled "UART"): flash/debug only
- **OTG port** (labeled "USB"): left unconnected — see USB connection below

### USB printer connection (important)
The onboard USB-C OTG port was unreliable due to the OTG adapter degrading Full Speed
USB signals. A USB-A female socket is soldered directly to the GPIO header instead:

| USB-A socket pin | Board connection |
|---|---|
| Pin 1 — VBUS | VBUS test pad (bridged IN/OUT pads) |
| Pin 2 — D−  | GPIO19 (J3 header, bottom pin) |
| Pin 3 — D+  | GPIO20 (J3 header, 2nd from bottom) |
| Pin 4 — GND | Any GND pin |

Keep wires short (< 8 cm), D+/D− twisted. Do not plug anything into the USB-C OTG
port while this socket is in use — they share the same signals.

VBUS fix: the IN/OUT test pads on the board front are bridged to enable VBUS output
in host mode. This is required for USB device detection.

## Framework
- **ESP-IDF 5.5.1** (located at `C:/ESP32/esp-idf-v5.5.1`)
- **NOT Arduino** — use `idf.py` commands
- Toolchain: `C:/.espressif/tools/xtensa-esp-elf/...`

## Project structure
```
USB_TO_WiFi/
├── CLAUDE.md
├── CMakeLists.txt
├── partitions.csv          ← custom OTA partition table (two 1.9 MB slots)
├── sdkconfig.defaults
└── main/
    ├── CMakeLists.txt
    ├── idf_component.yml   ← pulls in espressif/mdns from component registry
    ├── config.h            ← WiFi credentials + tunable constants (already set)
    ├── main.c
    ├── wifi_manager.[ch]
    ├── printer_host.[ch]   ← USB Host Library + USB Printer class (0x07) driver
    ├── tcp_server.[ch]     ← TCP port 9100 server
    ├── mdns_service.[ch]
    ├── web_server.[ch]     ← HTTP + WebSocket dashboard (port 80)
    └── web_ui.h            ← embedded HTML/CSS/JS (static C string)
```

## Architecture
```
[USB Printer] ←USB Host→ [ESP32-S3] ←WiFi→ [Windows PC]
                               |
                          port 9100 TCP  (print jobs)
                          port 80 HTTP   (web dashboard)
                          port 80 WS /ws (live logs)
                          mDNS: esp32-printer.local
```

## Build commands
```bash
# Clean build (after changing sdkconfig.defaults):
rm -rf build sdkconfig
idf.py build

# Flash via serial (initial flash only):
idf.py flash monitor

# Subsequent updates: use OTA via web dashboard at http://esp32-printer.local
# Upload build/usb_to_wifi_printer.bin via the Flash OTA button
```

## Known issues resolved
| Error | Fix |
|---|---|
| `esp_log` in CMakeLists REQUIRES | Remove — auto-included |
| `mdns` unknown in ESP-IDF 5.5.1 | Added `main/idf_component.yml` |
| Stale `build/` blocking set-target | Delete `build/` and `sdkconfig` |
| OTG adapter → "Root port reset failed" | Solder USB-A socket directly to GPIO19/20 |
| `CONFIG_LOG_MAXIMUM_LEVEL_VERBOSE=y` | Crashes GCC on lwip/sockets.c — never use this |

## Windows printer setup (Canon MG2460)
1. Devices & Printers → Add a printer → Add a local printer
2. New port: **Standard TCP/IP Port**
3. IP: `esp32-printer.local` (or IP shown in web dashboard), Protocol: **RAW**, Port: **9100**
4. **Uncheck "SNMP Status Enabled"** — ESP32 doesn't respond to SNMP; printer shows Offline if left on
5. Driver: **Canon MG2400 series** — do NOT use Microsoft OpenXPS (wrong data format)

## config.h — already configured
- WiFi SSID/password: set
- Hostname: `esp32-printer`
- Port: `9100`

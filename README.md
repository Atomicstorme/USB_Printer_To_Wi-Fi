# USB-to-WiFi Printer Bridge

Turns an ESP32-S3 into a wireless print server. Your computer sends print jobs over WiFi; the ESP32 forwards them over USB to a physically attached printer.

Tested with a **Canon PIXMA MG2460** on **Windows 11**.

---

## How it works

```
[Windows PC] --WiFi--> [ESP32-S3] --USB--> [USB Printer]
              TCP 9100              USB Host
```

- Windows sees it as a standard network printer (RAW/JetDirect on port 9100)
- mDNS advertisement means it's reachable at `esp32-printer.local` — no static IP needed
- Web dashboard at `http://esp32-printer.local` shows live logs, printer status, and handles OTA firmware updates

---

## Hardware required

- **ESP32-S3-DevKitC-1**
- **USB-A female socket** (soldered directly to the board — see wiring below)
- **USB-A to USB-B cable** (standard printer cable)
- USB printer

### VBUS fix

The DevKitC-1 does not supply VBUS on the OTG port by default in host mode. Bridge the **IN/OUT test pads** on the front of the board to enable it.

### USB-A socket wiring

> Do **not** use a USB-C to USB-A OTG adapter. Adapters introduce signal degradation that prevents Full Speed USB enumeration on the ESP32-S3. Solder a USB-A female socket directly to the GPIO header instead.

| USB-A socket pin | Board pin |
|---|---|
| Pin 1 — VBUS | VBUS test pad (bridged above) |
| Pin 2 — D−  | GPIO19 — J3 header, bottom pin |
| Pin 3 — D+  | GPIO20 — J3 header, 2nd from bottom |
| Pin 4 — GND | Any GND pin |

Keep wires short (under 8 cm) and twist D+ and D− together. Leave the USB-C OTG port unplugged — it shares the same signals.

Connect the USB-A socket to the printer via a standard USB-A to USB-B cable.

---

## Firmware

### Prerequisites

- [ESP-IDF 5.5.1](https://docs.espressif.com/projects/esp-idf/en/v5.5.1/esp32s3/get-started/)
- Internet access for first build (downloads the `espressif/mdns` component)

### Configuration

Edit `main/config.h` before building:

```c
#define WIFI_SSID   "your-network"
#define WIFI_PASS   "your-password"
```

### Build and flash (first time)

```bash
rm -rf build sdkconfig
idf.py build
idf.py flash monitor
```

### Subsequent updates — OTA

After the initial flash, use the web dashboard:

1. Build: `rm -rf build sdkconfig && idf.py build`
2. Open `http://esp32-printer.local`
3. Click **Flash OTA** and upload `build/usb_to_wifi_printer.bin`

---

## Windows printer setup

1. **Settings → Bluetooth & devices → Printers & scanners → Add a printer**
2. Click *"The printer I want isn't listed"*
3. Select **"Add a local printer or network printer with manual settings"**
4. **Create a new port** → Type: *Standard TCP/IP Port*
5. Hostname: `esp32-printer.local` (or the IP shown in the web dashboard)
6. Protocol: **RAW** — Port number: **9100**
7. On the port settings page: **uncheck "SNMP Status Enabled"** — the ESP32 doesn't speak SNMP; leaving it on causes Windows to show the printer as Offline
8. Select your printer's driver from the list (e.g. *Canon MG2400 series* for the MG2460)

---

## Web dashboard

Navigate to `http://esp32-printer.local` from any browser on the same network.

- **Status cards** — WiFi, IP address, printer connected/disconnected, print job count, uptime
- **Live log** — scrolling ESP32 log output over WebSocket
- **Restart** button
- **Flash OTA** — upload a new `.bin` to update firmware without a USB cable

---

## Project structure

```
├── main/
│   ├── config.h            WiFi credentials and tunable constants
│   ├── main.c              App entry point
│   ├── printer_host.[ch]   USB Host Library driver (printer class 0x07)
│   ├── tcp_server.[ch]     TCP port 9100 server
│   ├── wifi_manager.[ch]   WiFi STA connection
│   ├── mdns_service.[ch]   mDNS advertisement
│   ├── web_server.[ch]     HTTP + WebSocket dashboard
│   ├── web_ui.h            Embedded HTML/CSS/JS (single C string)
│   └── idf_component.yml   Pulls espressif/mdns from component registry
├── partitions.csv          Custom OTA partition table (two 1.9 MB slots)
├── sdkconfig.defaults      Build configuration
└── CLAUDE.md               AI assistant context
```

---

## Tested configuration

| Item | Detail |
|---|---|
| Board | ESP32-S3-DevKitC-1 |
| Printer | Canon PIXMA MG2460 |
| ESP-IDF | 5.5.1 |
| OS | Windows 11 |
| Largest print job tested | 1.4 MB |

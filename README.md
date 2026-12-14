# ESP32-S3 Mouse Jiggler

Desktop companion firmware for ESP32-S3-N8R2 development boards. It provides a
transparent USB or Bluetooth LE HID mouse, a responsive local web dashboard,
OTA updates, Home Assistant beacon tooling, and configurable system status
indicators.

## Features

- USB HID or Bluetooth LE HID mouse
- Configurable movement distance and interval
- Up to five saved Wi-Fi profiles
- Configurable fallback access point and automatic retry
- Protected local administration dashboard
- Live settings without page reload
- OTA firmware upload and Arduino OTA support
- Bluetooth pairing mode, PIN, bond management, and target selection
- Configurable RGB status colors and brightness
- Movement pulse indicator
- System health: temperature, uptime, RSSI, RAM, PSRAM, firmware space
- In-memory event log for the current boot
- Optional OpenHaystack/macless-haystack tooling for Home Assistant

## Security and responsible use

The USB/Bluetooth VID and manufacturer remain associated with Espressif.
Custom names keep an `ESP32` prefix. Use this project only on systems you own or
are authorized to administer. Follow workplace, school, and device policies.

Do not expose the HTTP dashboard directly to the internet. Wi-Fi, dashboard,
and OTA credentials must be configured locally and kept out of version control.

## Quick start

### 1. Arduino board configuration

Install Espressif's ESP32 board package 4.x, then configure:

| Option | Value |
| --- | --- |
| Board | ESP32-S3 Dev Module |
| USB Mode | USB-OTG (TinyUSB) |
| USB CDC On Boot | Enabled |
| Flash Size | 8 MB |
| PSRAM | OPI PSRAM |
| Partition Scheme | 8M with spiffs |

Install the Arduino library:

```text
EspBle 1.4.0
```

### 2. Configure local secrets

From the repository:

```bash
cp firmware/esp32_s3_mouse_jiggler/config.example.h \
   firmware/esp32_s3_mouse_jiggler/config.local.h
```

Edit `config.local.h` and replace every `CHANGE_ME_*` value. Use long, unique
passwords. The file is ignored by Git and is never intended for publication.

### 3. Flash

Open:

```text
firmware/esp32_s3_mouse_jiggler/esp32_s3_mouse_jiggler.ino
```

Compile and upload it through the native ESP32-S3 USB data port. If uploading
fails, hold `BOOT`, press `RESET`, release `RESET`, and release `BOOT`.

### 4. Provision Wi-Fi

Connect to the configured fallback AP and open:

```text
http://192.168.4.1
```

Sign in with the dashboard credentials from `config.local.h`, then add one or
more Wi-Fi profiles. The fallback AP has a configurable SSID, password, and
duration.

## Web dashboard

The dashboard has separate tabs for:

- overview
- mouse movement
- Bluetooth LE HID
- LED status
- Wi-Fi and fallback AP
- Find My/Home Assistant beacon
- system status and event log

Live controls update without reloading the page. Settings that replace the
Bluetooth transport, Wi-Fi credentials, hostname, or firmware explicitly
request a restart.

## Bluetooth

Pairing is performed through the target operating system. The board supports a
configurable pairing window, Just Works or six-digit PIN pairing, multiple
stored bonds, and target selection.

For troubleshooting, verify that macOS or another BLE tool can discover HID
service `0x1812`, report map `0x2A4B`, HID information `0x2A4A`, and report
characteristic `0x2A4D`.

## Home Assistant / NAS tooling

Optional helper files are in `tools/nas-findmy`. They generate an
OpenHaystack-compatible public/private key pair and provide a Docker Compose
starter for macless-haystack. Generated `data/`, private keys, Apple account
data, and `.env` files are excluded from Git.

This is not an official Apple Find My accessory and does not appear as a native
item in Apple's Find My app. Use the Home Assistant integration or a
macless-haystack frontend as described in the included tooling guide.

## Development

Keep secrets in `config.local.h`:

```cpp
constexpr char AP_PASSWORD[] = "...";
constexpr char WEB_USERNAME[] = "...";
constexpr char WEB_PASSWORD[] = "...";
constexpr char OTA_PASSWORD[] = "...";
```

Before publishing:

```bash
git grep -nE 'CHANGE_ME|192\.168|accessory|privateKey'
git status --short
```

Generated firmware binaries, local configuration, virtual environments, and
NAS data must not be committed.

## License

MIT

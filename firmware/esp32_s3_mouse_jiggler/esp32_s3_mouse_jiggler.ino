#include <BLE.h>
#include <EspBle.h>
#include <hid/HIDTypes.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <Update.h>
#include <SHA2Builder.h>
#include <USB.h>
#include <USBHIDMouse.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_system.h>
#include <esp_ota_ops.h>
#if __has_include("config.local.h")
#include "config.local.h"
#else
#error "Missing config.local.h. Copy config.example.h and configure secrets."
#endif

USBHIDMouse Mouse;
DNSServer dnsServer;
Preferences preferences;
WebServer server(80);

constexpr unsigned long MOVE_SETTLE_MS = 20;
constexpr unsigned long WIFI_CONNECT_TIMEOUT_MS = 15000;
constexpr unsigned long DEFAULT_JIGGLE_INTERVAL_MS = 30000;
constexpr unsigned long MIN_JIGGLE_INTERVAL_MS = 1000;
constexpr unsigned long MAX_JIGGLE_INTERVAL_MS = 3600000;
constexpr int MIN_MOVE_DISTANCE = 1;
constexpr int MAX_MOVE_DISTANCE = 20;
constexpr int DEFAULT_MOVE_DISTANCE = 1;
constexpr size_t MAX_WIFI_PROFILES = 5;
constexpr char AP_SSID[] = "ESP32-MouseJiggler";
constexpr uint32_t AP_RETRY_DELAY_MS = 30UL * 60UL * 1000UL;
constexpr size_t FIND_MY_KEY_SIZE = 28;
constexpr size_t SYSTEM_LOG_SIZE = 40;
constexpr size_t MAX_ADMIN_SESSIONS = 6;
constexpr uint8_t BLE_MOUSE_REPORT_ID = 1;
constexpr size_t MAX_DEVICE_LABEL_LENGTH = 24;

unsigned long nextJiggleAt = 0;
bool movedRight = false;
bool jigglerEnabled = true;
bool accessPointActive = false;
String backupApSsid = AP_SSID;
String backupApPassword = AP_PASSWORD;
uint16_t backupApMinutes = 10;
unsigned long accessPointEndsAt = 0;
unsigned long retryStationAt = 0;
struct SystemLogEntry {
  unsigned long uptimeSeconds = 0;
  String level = "INFO";
  String message;
};
SystemLogEntry systemLog[SYSTEM_LOG_SIZE];
size_t systemLogHead = 0;
size_t systemLogCount = 0;

String jsonEscape(const String &value) {
  String escaped;
  for (const char character : value) {
    if (character == '"' || character == '\\') {
      escaped += '\\';
    }
    if (character == '\n') {
      escaped += "\\n";
    } else if (character == '\r') {
      escaped += "\\r";
    } else {
      escaped += character;
    }
  }
  return escaped;
}

void logEvent(const char *level, const String &message) {
  SystemLogEntry &entry = systemLog[systemLogHead];
  entry.uptimeSeconds = millis() / 1000;
  entry.level = level;
  entry.message = message;
  systemLogHead = (systemLogHead + 1) % SYSTEM_LOG_SIZE;
  if (systemLogCount < SYSTEM_LOG_SIZE) {
    ++systemLogCount;
  }
}

String systemLogJson() {
  String json = "[";
  for (size_t offset = 0; offset < systemLogCount; ++offset) {
    const size_t index =
        (systemLogHead + SYSTEM_LOG_SIZE - systemLogCount + offset) %
        SYSTEM_LOG_SIZE;
    if (offset) {
      json += ",";
    }
    json += "{\"uptime\":" + String(systemLog[index].uptimeSeconds);
    json += ",\"level\":\"" + jsonEscape(systemLog[index].level) + "\"";
    json += ",\"message\":\"" + jsonEscape(systemLog[index].message) + "\"}";
  }
  json += "]";
  return json;
}
String configuredSsid;
unsigned long jiggleIntervalMs = DEFAULT_JIGGLE_INTERVAL_MS;
int moveDistance = DEFAULT_MOVE_DISTANCE;
bool firmwareUploadAuthorized = false;
bool firmwareUploadSucceeded = false;
SHA256Builder otaHash;
uint8_t otaSignatureTail[512]{};
size_t otaSignatureTailSize = 0;
uint8_t otaCombinedBuffer[HTTP_UPLOAD_BUFLEN + 512]{};
bool firmwareTransferActive = false;
bool usbHostActive = false;
bool findMyEnabled = false;
uint8_t findMyKey[FIND_MY_KEY_SIZE]{};
bool bluetoothMouseEnabled = false;
bool bluetoothConnected = false;
String bluetoothInitialization = "Ni zagnano";
bool bluetoothPinEnabled = false;
uint32_t bluetoothPin = 0;
uint16_t pairingDurationSeconds = 60;
unsigned long pairingEndsAt = 0;
String customDeviceLabel = "HID Mouse";
EspBle espBleMouse;
String selectedBluetoothTargets;
String connectedBleAddresses[3];
String deviceHostname = "esp32-mouse-jiggler";
String csrfToken;
struct AdminSession {
  String token;
  String identity;
  unsigned long expiresAt = 0;
};
AdminSession adminSessions[MAX_ADMIN_SESSIONS];

constexpr unsigned long fnv1a(const char *text) {
  unsigned long hash = 2166136261UL;
  while (*text) {
    hash ^= static_cast<unsigned char>(*text++);
    hash *= 16777619UL;
  }
  return hash;
}
static_assert(fnv1a(AP_PASSWORD) != fnv1a("CHANGE_ME_AP_PASSWORD"),
              "Replace AP_PASSWORD in config.local.h.");
static_assert(fnv1a(WEB_PASSWORD) != fnv1a("CHANGE_ME_WEB_PASSWORD"),
              "Replace WEB_PASSWORD in config.local.h.");
bool statusLedEnabled = true;
uint8_t statusLedBrightness = 20;
uint32_t ledUsbColor = 0x00FF00;
uint32_t ledBluetoothColor = 0x0000FF;
uint32_t ledPairingColor = 0xFF00FF;
uint32_t ledAccessPointColor = 0xFF8000;
uint32_t ledWifiErrorColor = 0xFF0000;
uint32_t ledOtaColor = 0xFFFF00;
uint32_t ledJiggleColor = 0x00FFFF;
uint16_t ledJiggleDurationMs = 250;
unsigned long jiggleLedUntil = 0;
unsigned long lastLedUpdateAt = 0;
unsigned long loopCounterWindowAt = 0;
unsigned long loopCount = 0;
unsigned long measuredLoopsPerSecond = 0;

static const uint8_t BLE_MOUSE_REPORT_MAP[] = {
    USAGE_PAGE(1),      0x01,
    USAGE(1),           0x02,
    COLLECTION(1),      0x01,
    REPORT_ID(1),       BLE_MOUSE_REPORT_ID,
    USAGE(1),           0x01,
    COLLECTION(1),      0x00,
    USAGE_PAGE(1),      0x09,
    USAGE_MINIMUM(1),   0x01,
    USAGE_MAXIMUM(1),   0x03,
    LOGICAL_MINIMUM(1), 0x00,
    LOGICAL_MAXIMUM(1), 0x01,
    REPORT_SIZE(1),     0x01,
    REPORT_COUNT(1),    0x03,
    HIDINPUT(1),        0x02,
    REPORT_SIZE(1),     0x05,
    REPORT_COUNT(1),    0x01,
    HIDINPUT(1),        0x01,
    USAGE_PAGE(1),      0x01,
    USAGE(1),           0x30,
    USAGE(1),           0x31,
    LOGICAL_MINIMUM(1), 0x81,
    LOGICAL_MAXIMUM(1), 0x7F,
    REPORT_SIZE(1),     0x08,
    REPORT_COUNT(1),    0x02,
    HIDINPUT(1),        0x06,
    USAGE(1),           0x38,
    LOGICAL_MINIMUM(1), 0x81,
    LOGICAL_MAXIMUM(1), 0x7F,
    REPORT_SIZE(1),     0x08,
    REPORT_COUNT(1),    0x01,
    HIDINPUT(1),        0x06,
    END_COLLECTION(0),
    END_COLLECTION(0),
};

struct __attribute__((packed)) BluetoothMouseReport {
  uint8_t buttons = 0;
  int8_t x = 0;
  int8_t y = 0;
  int8_t wheel = 0;
};

String transparentDeviceName() {
  return String("ESP32 ") + customDeviceLabel;
}

String normalizeEmail(const String &value) {
  String normalized = value;
  normalized.toLowerCase();
  normalized.trim();
  return normalized;
}

bool bluetoothTargetSelected(const String &address) {
  if (selectedBluetoothTargets.isEmpty()) {
    return true;
  }
  return (String(",") + selectedBluetoothTargets + ",").indexOf(
              String(",") + address + ",") >= 0;
}

bool bluetoothAddressConnected(const BTAddress &address) {
  return !BLE.getConnections(address).empty();
}

bool bluetoothAddressConnected(const EspBleBond &bond) {
  for (const String &address : connectedBleAddresses) {
    if (address.equalsIgnoreCase(bond.peerAddress)) {
      return true;
    }
  }
  return false;
}

String colorHex(uint32_t color) {
  char value[8];
  snprintf(value, sizeof(value), "#%06lX",
           static_cast<unsigned long>(color & 0xFFFFFF));
  return String(value);
}

bool parseColor(const String &input, uint32_t &color) {
  if (input.length() != 7 || input[0] != '#') {
    return false;
  }
  char raw[7];
  input.substring(1).toCharArray(raw, sizeof(raw));
  char *end = nullptr;
  const unsigned long value = strtoul(raw, &end, 16);
  if (end != raw + 6) {
    return false;
  }
  color = static_cast<uint32_t>(value);
  return true;
}

uint32_t currentLedColor() {
  if (jiggleLedUntil > millis()) {
    return ledJiggleColor;
  }
  if (firmwareTransferActive) {
    return ledOtaColor;
  }
  if (accessPointActive) {
    return ledAccessPointColor;
  }
  if (WiFi.status() != WL_CONNECTED) {
    return ledWifiErrorColor;
  }
  if (pairingEndsAt != 0) {
    return ledPairingColor;
  }
  if (bluetoothMouseEnabled) {
    return bluetoothConnected ? ledBluetoothColor : ledWifiErrorColor;
  }
  return usbHostActive ? ledUsbColor : ledWifiErrorColor;
}

void updateStatusLed() {
#ifdef RGB_BUILTIN
  if (!statusLedEnabled || statusLedBrightness == 0) {
    rgbLedWrite(RGB_BUILTIN, 0, 0, 0);
    return;
  }

  const bool blink =
      pairingEndsAt != 0 || firmwareTransferActive;
  if (blink && (millis() / (firmwareTransferActive ? 150 : 400)) % 2) {
    rgbLedWrite(RGB_BUILTIN, 0, 0, 0);
    return;
  }

  const uint32_t color = currentLedColor();
  const uint8_t red =
      static_cast<uint8_t>((color >> 16) * statusLedBrightness / 100);
  const uint8_t green =
      static_cast<uint8_t>(((color >> 8) & 0xFF) * statusLedBrightness /
                           100);
  const uint8_t blue =
      static_cast<uint8_t>((color & 0xFF) * statusLedBrightness / 100);
  rgbLedWrite(RGB_BUILTIN, red, green, blue);
#endif
}

struct WifiProfile {
  String ssid;
  String password;
};

WifiProfile wifiProfiles[MAX_WIFI_PROFILES];
size_t wifiProfileCount = 0;

String profileKey(const char *prefix, size_t index) {
  return String(prefix) + static_cast<unsigned int>(index);
}

void loadWifiProfiles() {
  wifiProfileCount = 0;
  for (size_t index = 0; index < MAX_WIFI_PROFILES; ++index) {
    const String ssid =
        preferences.getString(profileKey("wifi_s", index).c_str(), "");
    if (!ssid.isEmpty()) {
      wifiProfiles[wifiProfileCount].ssid = ssid;
      wifiProfiles[wifiProfileCount].password =
          preferences.getString(profileKey("wifi_p", index).c_str(), "");
      ++wifiProfileCount;
    }
  }

  const String legacySsid = preferences.getString("ssid", "");
  if (wifiProfileCount == 0 && !legacySsid.isEmpty()) {
    wifiProfiles[0].ssid = legacySsid;
    wifiProfiles[0].password = preferences.getString("password", "");
    wifiProfileCount = 1;
  }
}

void saveWifiProfiles() {
  for (size_t index = 0; index < MAX_WIFI_PROFILES; ++index) {
    preferences.remove(profileKey("wifi_s", index).c_str());
    preferences.remove(profileKey("wifi_p", index).c_str());
  }
  for (size_t index = 0; index < wifiProfileCount; ++index) {
    preferences.putString(profileKey("wifi_s", index).c_str(),
                          wifiProfiles[index].ssid);
    preferences.putString(profileKey("wifi_p", index).c_str(),
                          wifiProfiles[index].password);
  }
  preferences.remove("ssid");
  preferences.remove("password");
}

void compactWifiProfiles() {
  for (size_t index = 0; index + 1 < wifiProfileCount; ++index) {
    if (!wifiProfiles[index].ssid.isEmpty()) {
      continue;
    }
    for (size_t next = index; next + 1 < MAX_WIFI_PROFILES; ++next) {
      wifiProfiles[next] = wifiProfiles[next + 1];
    }
    --wifiProfileCount;
    --index;
  }
}

String htmlEscape(const String &value) {
  String escaped;
  escaped.reserve(value.length());

  for (const char character : value) {
    switch (character) {
      case '&':
        escaped += "&amp;";
        break;
      case '<':
        escaped += "&lt;";
        break;
      case '>':
        escaped += "&gt;";
        break;
      case '"':
        escaped += "&quot;";
        break;
      case '\'':
        escaped += "&#39;";
        break;
      default:
        escaped += character;
    }
  }

  return escaped;
}

String bytesToHex(const uint8_t *bytes, size_t length) {
  static constexpr char digits[] = "0123456789ABCDEF";
  String value;
  value.reserve(length * 2);
  for (size_t index = 0; index < length; ++index) {
    value += digits[bytes[index] >> 4];
    value += digits[bytes[index] & 0x0f];
  }
  return value;
}

bool decodeHex28(const String &input, uint8_t output[FIND_MY_KEY_SIZE]) {
  String normalized;
  normalized.reserve(FIND_MY_KEY_SIZE * 2);
  for (const char character : input) {
    if (isxdigit(character)) {
      normalized += character;
    } else if (character != ':' && character != ' ' && character != '-') {
      return false;
    }
  }
  if (normalized.length() != FIND_MY_KEY_SIZE * 2) {
    return false;
  }

  for (size_t index = 0; index < FIND_MY_KEY_SIZE; ++index) {
    char pair[3] = {
        static_cast<char>(normalized[index * 2]),
        static_cast<char>(normalized[index * 2 + 1]),
        '\0',
    };
    output[index] = static_cast<uint8_t>(strtoul(pair, nullptr, 16));
  }
  return true;
}

void sendControlPage() {
  const String status =
      accessPointActive ? "Konfiguracijska dostopna tocka" : "Povezan v Wi-Fi";
  const String networkName =
      accessPointActive ? String(AP_SSID) : WiFi.SSID();
  const String deviceIp = accessPointActive ? WiFi.softAPIP().toString()
                                            : WiFi.localIP().toString();
  const String state = jigglerEnabled ? "VKLOPLJENO" : "IZKLOPLJENO";
  const String buttonLabel = jigglerEnabled ? "Izklopi" : "Vklopi";
  const String transport =
      bluetoothMouseEnabled ? "Bluetooth LE" : "USB";
  const String bluetoothState =
      bluetoothConnected ? "Povezan" : "Ni povezan";
  const String savedSsid = htmlEscape(configuredSsid);
  const unsigned long intervalSeconds = jiggleIntervalMs / 1000;
  const String findMyState = findMyEnabled ? "VKLOPLJENO" : "IZKLOPLJENO";
  const String savedFindMyKey =
      findMyEnabled ? bytesToHex(findMyKey, FIND_MY_KEY_SIZE) : String();

  String page = R"(
<!doctype html>
<html lang="sl">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <meta name="csrf-token" content=")";
  page += csrfToken;
  page += R"(">
  <title>Nastavitve miške</title>
  <style>
    * { box-sizing: border-box; }
    :root { --bg:#eef3f7; --panel:#fff; --nav:#071723; --nav-2:#0d2a3a;
            --text:#17202a; --muted:#657785; --line:#d5e0e8;
            --accent:#1688c9; --accent-2:#1fb9db; --success:#1aa36f;
            --shadow:0 .3rem 1rem rgba(10,35,52,.12); }
    body { font-family: Inter, ui-sans-serif, system-ui, sans-serif; margin: 0;
           min-height: 100vh; background: var(--bg); color: var(--text); }
    main { margin-left: 14rem; min-height: 100vh; padding: 2rem clamp(1rem,3vw,3rem);
           background: linear-gradient(135deg,#f6fafc 0%,#e9f1f6 100%); }
    main::before { content: "ESP32 CONTROL"; display: block; margin: -.3rem 0 1.2rem;
                   color: #7b8e99; font-size: .72rem; font-weight: 800;
                   letter-spacing: .18em; }
    button, input, select { box-sizing: border-box; font: inherit; padding: .72rem;
                   width: 100%; margin: .35rem 0 1rem; }
    input, select { color: var(--text); background: #f9fbfc; border: 1px solid var(--line);
                   border-radius: .42rem; outline: none; }
    input:focus, select:focus { border-color: var(--accent);
                               box-shadow: 0 0 0 3px rgba(22,136,201,.13); }
    input[type="range"] { padding: 0; accent-color: var(--accent);
                         border: 0; background: transparent; }
    .range-row { display: flex; align-items: center; gap: .7rem; }
    .range-row input[type="range"] { flex: 1; margin-bottom: .3rem; }
    .range-number { width: 6rem !important; margin-bottom: .3rem !important; }
    input[type="color"] { height: 3rem; padding: 0.2rem; }
    button { border: 1px solid #0877b3; border-radius: .42rem;
             background: linear-gradient(#1aa0d9,#1282b8); color: white;
             cursor: pointer; font-weight: 700; box-shadow: 0 2px 5px #0a5f8526; }
    button:hover { filter: brightness(1.06); }
    button:active { transform: translateY(1px); }
    nav { position: fixed; inset: 0 auto 0 0; z-index: 5; width: 14rem;
          display: flex; flex-direction: column; gap: .25rem; padding: 5.5rem .8rem 1rem;
          background: linear-gradient(180deg,var(--nav),var(--nav-2)); }
    nav::before { content: "ESP32\\A CONTROL CENTER"; white-space: pre;
                  position: absolute; top: 1.2rem; left: 1.1rem;
                  color: #eaf7ff; font-weight: 900; line-height: 1.15;
                  letter-spacing: .08em; }
    nav a { padding: .75rem .9rem; border-left: 3px solid transparent;
            border-radius: .35rem; color: #b8cbd5; text-decoration: none;
            font-weight: 650; }
    nav a:hover { color: white; background: #ffffff0b; }
    nav a.active { color: white; border-left-color: var(--accent-2);
                   background: linear-gradient(90deg,#1b8fc955,#ffffff06); }
    .tab-page { max-width: 64rem; margin: 0 auto; background: var(--panel);
                border: 1px solid #cddde6; border-radius: .6rem;
                padding: 1.25rem clamp(1rem,2.5vw,2rem) 1.6rem;
                box-shadow: var(--shadow); }
    .tab-page[hidden] { display: none; }
    .tab-page h1, .tab-page h2 { margin: .1rem 0 1.3rem; color: #0d2f43;
                                font-size: clamp(1.45rem,3vw,2rem); }
    .tab-page h3 { margin: 1.4rem 0 .7rem; color: #244557; }
    #home-menu { padding-bottom: 2rem; }
    #home-menu > p { display: flex; justify-content: space-between; gap: 1rem;
                    padding: .7rem .9rem; margin: .55rem 0; border: 1px solid #dbe6ec;
                    border-radius: .4rem; background: #f8fbfd; }
    #home-menu form { max-width: 20rem; margin: 1.2rem auto 0; }
    label { display: block; color: #314b59; font-weight: 650; margin-top: .55rem; }
    label input, label select { font-weight: 400; }
    form { border-top: 1px solid #e2eaf0; padding-top: 1rem; }
    .metric { margin: 1.1rem 0; padding: .8rem 1rem; background: #f7fafc;
              border: 1px solid #dbe6ec; border-radius: .4rem; }
    .metric-head { display: flex; justify-content: space-between; gap: 1rem; }
    progress { width: 100%; height: .9rem; accent-color: var(--accent); }
    .stats-grid { display: grid; grid-template-columns: repeat(auto-fit,minmax(8rem,1fr));
                  gap: .6rem; }
    .stat { background: linear-gradient(145deg,#f9fcfd,#eaf3f7);
            border: 1px solid #d2e1e9; border-radius: .45rem; padding: .9rem;
            box-shadow: inset 0 0 0 1px #ffffffaa; }
    .stat strong { display: block; font-size: 1.15rem; }
    .system-log { max-height: 18rem; overflow: auto; border: 1px solid #dbe6ec;
                  border-radius: .4rem; background: #071723; color: #d8edf7;
                  font: .82rem ui-monospace, SFMono-Regular, monospace; }
    .log-line { display: grid; grid-template-columns: 6.5rem 3.5rem 1fr;
                gap: .5rem; padding: .35rem .55rem; border-bottom: 1px solid #ffffff12; }
    .log-level-warn { color: #ffd866; }
    .log-level-error { color: #ff7b72; }
    .live-note { color: #57606a; font-size: .9rem; }
    #notice { display: none; position: sticky; top: .5rem; z-index: 10;
              padding: .7rem 1rem; margin: .7rem 0; border-radius: .4rem;
              background: #d9f5e8; color: #116329; box-shadow: var(--shadow); }
    #notice.error { background: #ffebe9; color: #cf222e; }
    .state { font-weight: 700; color: )";
  page += jigglerEnabled ? "#1a7f37" : "#cf222e";
  page += R"(; }
    @media (max-width: 760px) {
      main { margin-left: 0; padding: 1rem; padding-top: 5.8rem; }
      main::before { display: none; }
      nav { inset: 0 0 auto 0; width: auto; height: 4.8rem; padding: 1rem .6rem .6rem;
            flex-direction: row; overflow-x: auto; align-items: center; }
      nav::before { display: none; }
      nav a { white-space: nowrap; border-left: 0; border-bottom: 3px solid transparent;
              padding: .65rem .75rem; }
      nav a.active { border-left-color: transparent; border-bottom-color: var(--accent-2); }
      #home-menu > p { display: block; }
    }
  </style>
</head>
<body>
<main>
  <div id="notice" role="status"></div>
  <section class="tab-page" id="home-menu">
  <h1>Nastavitve miške</h1>
  <p>Wi-Fi: <strong>)";
  page += status;
  page += R"(</strong></p>
  <p>Omrezje: <strong>)";
  page += htmlEscape(networkName);
  page += R"(</strong></p>
  <p>IP naslov: <strong><code>)";
  page += deviceIp;
  page += R"(</code></strong></p>
  <p>Prenos: <strong>)";
  page += transport;
  page += R"(</strong></p>
  <p>Bluetooth: <strong>)";
  page += bluetoothState;
  page += R"(</strong></p>
  <p>Stanje: <span class="state" id="mouse-state">)";
  page += state;
  page += R"(</span></p>
  <form method="post" action="/toggle" id="toggle-form">
    <button type="submit" id="toggle-button">)";
  page += buttonLabel;
  page += R"( miško</button>
  </form>
  </section>
  <nav aria-label="Nastavitve">
    <a href="#home-menu">Pregled</a>
    <a href="#bluetooth-menu">Bluetooth</a>
    <a href="#mouse-menu">Miška</a>
    <a href="#led-menu">LED</a>
    <a href="#findmy-menu">Find My</a>
    <a href="#wifi-menu">Wi-Fi</a>
    <a href="#system-menu">Sistem</a>
  </nav>
  <section class="tab-page" id="bluetooth-menu" hidden>
  <h2>Bluetooth</h2>
  <p>Vidno ime: <strong>)";
  page += htmlEscape(transparentDeviceName());
  page += R"(</strong>. Vidni VID/PID in proizvajalec ostanejo Espressif.</p>
  <form method="post" action="/bluetooth">
    <label>Način miške
      <select name="enabled">
        <option value="0")";
  page += bluetoothMouseEnabled ? "" : " selected";
  page += R"(>USB</option>
        <option value="1")";
  page += bluetoothMouseEnabled ? " selected" : "";
  page += R"(>Bluetooth LE</option>
      </select>
    </label>
    <label>Opisni del imena
      <input name="label" maxlength="24" value=")";
  page += htmlEscape(customDeviceLabel);
  page += R"(" required>
    </label>
    <label>Varnost
      <select name="pin_enabled">
        <option value="0")";
  page += bluetoothPinEnabled ? "" : " selected";
  page += R"(>Brez PIN-a (Just Works)</option>
        <option value="1")";
  page += bluetoothPinEnabled ? " selected" : "";
  page += R"(>Z 6-mestnim PIN-om</option>
      </select>
    </label>
    <label>Bluetooth PIN
      <input name="pin" inputmode="numeric" pattern="[0-9]{6}"
             minlength="6" maxlength="6" value=")";
  char formattedPin[7];
  snprintf(formattedPin, sizeof(formattedPin), "%06lu",
           static_cast<unsigned long>(bluetoothPin));
  page += formattedPin;
  page += R"(" required>
    </label>
    <p>Ime ima stalno predpono <code>ESP32</code>; spreminja se le opisni del.
    Pri vklopu PIN-a ga računalnik zahteva med seznanjanjem. Sprememba varnosti
    zahteva, da oba para najprej pozabita.</p>
    <label>Čas odpiranja seznanjanja
      <span class="range-row">
      <input name="pairing_seconds" id="pairingSecondsRange"
             type="range" min="15" max="300" step="15" value=")";
  page += String(pairingDurationSeconds);
  page += R"(" oninput="pairingSecondsNumber.value=this.value;
                    pairingSecondsValue.value=this.value">
      <input class="range-number" id="pairingSecondsNumber" type="number"
             min="15" max="300" step="15" value=")";
  page += String(pairingDurationSeconds);
  page += R"(" oninput="pairingSecondsRange.value=this.value;
                    pairingSecondsValue.value=this.value">
      </span>
      <output id="pairingSecondsValue">)";
  page += String(pairingDurationSeconds);
  page += R"(</output> sekund
    </label>
    <button type="submit">Shrani in znova zazeni</button>
  </form>
  <form method="post" action="/bluetooth/pair">
    <button type="submit">Odpri 60-sekundno seznanjanje</button>
  </form>
  <form method="post" action="/bluetooth/forget">
    <button type="submit">Pozabi Bluetooth pare</button>
  </form>
  <h3>Parne naprave in jiggler cilji</h3>
  <p>ESP32 podpira do )";
  page += String(BLE_MAX_CONN);
  page += R"( povezav naenkrat. Sistemi ne posredujejo vedno imena hosta, zato
  se prikazejo Bluetooth naslovi. Na računalniku potrdi, kateremu naslovu
  pripada naprava.</p>
  <form method="post" action="/bluetooth/targets" id="bluetooth-targets-form">)";
  std::vector<EspBleBond> bondedDevices;
  if (bluetoothMouseEnabled) {
    for (size_t index = 0; index < espBleMouse.bondCount(); ++index) {
      EspBleBond bond;
      if (espBleMouse.bond(index, bond)) {
        bondedDevices.push_back(bond);
      }
    }
  }
  if (bondedDevices.empty()) {
    page += "<p>Ni shranjenih Bluetooth parov.</p>";
  } else {
    for (size_t index = 0; index < bondedDevices.size(); ++index) {
      const String address = bondedDevices[index].peerAddress;
      const bool connected = bluetoothAddressConnected(bondedDevices[index]);
      page += R"(<label><input type="checkbox" name="target)" ;
      page += String(index);
      page += R"(" value=")";
      page += address;
      page += R"(")";
      if (bluetoothTargetSelected(address)) {
        page += " checked";
      }
      page += ">";
      page += address;
      page += connected ? " — POVEZAN, jiggler aktiven"
                        : " — ni povezan";
      page += "</label><br>";
    }
    page += R"(<p>Če odznaš vse naprave, so izbrane vse povezane naprave.</p>
      <button type="submit">Shrani izbrane jiggler cilje</button>)";
  }
  page += R"(</form>
  </section>
  <section class="tab-page" id="mouse-menu" hidden>
  <h2>Nastavitve premika</h2>
  <form method="post" action="/settings" id="mouse-settings-form">
    <label>Razdalja premika (1-20 pikslov)
      <span class="range-row">
      <input name="distance" id="distanceRange" type="range" min="1" max="20"
             required value=")";
  page += String(moveDistance);
  page += R"(" oninput="distanceNumber.value=this.value;
                    distanceValue.value=this.value">
      <input class="range-number" id="distanceNumber" type="number"
             min="1" max="20" step="1" value=")";
  page += String(moveDistance);
  page += R"(" oninput="distanceRange.value=this.value;
                    distanceValue.value=this.value">
      </span>
      <output id="distanceValue">)";
  page += String(moveDistance);
  page += R"(</output> pikslov
    </label>
    <label>Interval med premiki (1-3600 sekund)
      <span class="range-row">
      <input name="interval" id="intervalRange" type="range"
             min="1" max="3600" step="1" required value=")";
  page += String(intervalSeconds);
  page += R"(" oninput="intervalNumber.value=this.value;
                    intervalValue.value=this.value">
      <input class="range-number" id="intervalNumber" type="number"
             min="1" max="3600" step="1" value=")";
  page += String(intervalSeconds);
  page += R"(" oninput="intervalRange.value=this.value;
                    intervalValue.value=this.value">
      </span>
      <output id="intervalValue">)";
  page += String(intervalSeconds);
  page += R"(</output> sekund
    </label>
    <button type="submit">Shrani nastavitve premika</button>
  </form>
  </section>
  <section class="tab-page" id="led-menu" hidden>
  <h2>Status LED</h2>
  <p class="live-note">Spremembe se uporabijo takoj in shranijo samodejno.</p>
  <form method="post" action="/led" id="led-form">
    <label>LED vklopljena
      <select name="enabled">
        <option value="0")";
  page += statusLedEnabled ? "" : " selected";
  page += R"(>Ne</option>
        <option value="1")";
  page += statusLedEnabled ? " selected" : "";
  page += R"(>Da</option>
      </select>
    </label>
    <label>Svetlost
      <span class="range-row">
      <input name="brightness" id="brightnessRange" type="range"
             min="0" max="100" step="1" value=")";
  page += String(statusLedBrightness);
  page += R"(" oninput="brightnessNumber.value=this.value;
                    brightnessValue.value=this.value">
      <input class="range-number" id="brightnessNumber" type="number"
             min="0" max="100" step="1" value=")";
  page += String(statusLedBrightness);
  page += R"(" oninput="brightnessRange.value=this.value;
                    brightnessValue.value=this.value">
      </span>
      <output id="brightnessValue">)";
  page += String(statusLedBrightness);
  page += R"(</output> %
    </label>
    <label>USB povezan <input name="usb" type="color" value=")";
  page += colorHex(ledUsbColor);
  page += R"("></label>
    <label>Bluetooth povezan <input name="bluetooth" type="color" value=")";
  page += colorHex(ledBluetoothColor);
  page += R"("></label>
    <label>Bluetooth seznanjanje <input name="pairing" type="color" value=")";
  page += colorHex(ledPairingColor);
  page += R"("></label>
    <label>Konfiguracijska Wi-Fi tocka <input name="ap" type="color" value=")";
  page += colorHex(ledAccessPointColor);
  page += R"("></label>
    <label>Ni povezave <input name="error" type="color" value=")";
  page += colorHex(ledWifiErrorColor);
  page += R"("></label>
    <label>OTA posodobitev <input name="ota" type="color" value=")";
  page += colorHex(ledOtaColor);
  page += R"("></label>
    <label>Utrip ob premiku <input name="jiggle" type="color" value=")";
  page += colorHex(ledJiggleColor);
  page += R"("></label>
    <label>Trajanje utripa
      <span class="range-row">
      <input name="jiggle_ms" id="jiggleMsRange" type="range"
             min="50" max="2000" step="50" value=")";
  page += String(ledJiggleDurationMs);
  page += R"(" oninput="jiggleMsNumber.value=this.value;jiggleMsValue.value=this.value">
      <input class="range-number" id="jiggleMsNumber" type="number"
             min="50" max="2000" step="50" value=")";
  page += String(ledJiggleDurationMs);
  page += R"(" oninput="jiggleMsRange.value=this.value;jiggleMsValue.value=this.value">
      </span>
      <output id="jiggleMsValue">)";
  page += String(ledJiggleDurationMs);
  page += R"(</output> ms
    </label>
    <p>Seznanjanje in OTA utripata. Nastavitev `0 %` LED popolnoma ugasne.</p>
  </form>
  </section>
  <section class="tab-page" id="findmy-menu" hidden>
  <h2>Find My beacon za Home Assistant</h2>
  <p>Beacon: <strong>)";
  page += findMyState;
  page += R"(</strong></p>
  <form method="post" action="/findmy">
    <label>Stanje
      <select name="enabled">
        <option value="0")";
  page += findMyEnabled ? "" : " selected";
  page += R"(>Izklopljeno</option>
        <option value="1")";
  page += findMyEnabled ? " selected" : "";
  page += R"(>Vklopljeno</option>
      </select>
    </label>
    <label>28-bajtni javni advertisement key (56 hex znakov)
      <input name="key" minlength="56" maxlength="86" autocomplete="off"
             value=")";
  page += savedFindMyKey;
  page += R"(">
    </label>
    <p>Vnesi samo javni ključ. Zasebnega ključa nikoli ne dodaj v ESP32.</p>
    <button type="submit">Shrani beacon nastavitve in znova zazeni</button>
  </form>
  </section>
  <section class="tab-page" id="wifi-menu" hidden>
  <h2>Wi-Fi</h2>
  <form method="post" action="/wifi">
    <label>SSID
      <input name="ssid" maxlength="32" required autocomplete="off" value=")";
  page += savedSsid;
  page += R"(">
    </label>
    <label>Geslo
      <input name="password" type="password" maxlength="64" autocomplete="off">
    </label>
    <button type="submit">Dodaj ali posodobi profil</button>
  </form>
  <h3>Shranjeni Wi-Fi profili</h3>
  <ol>)";
  for (size_t index = 0; index < wifiProfileCount; ++index) {
    page += "<li>";
    page += htmlEscape(wifiProfiles[index].ssid);
    page += R"(<form method="post" action="/wifi/delete" style="display:inline">
      <input type="hidden" name="index" value=")";
    page += String(index);
    page += R"(">
      <button type="submit">Izbrisi</button>
    </form></li>)";
  }
  page += R"(</ol>
  <h3>Rezervna dostopna tocka</h3>
  <p class="live-note">Odpre se samo, ce noben shranjen Wi-Fi ni dosegljiv.
  Po poteku se oddajanje prekine; nova povezava se poskusi po 30 minutah.</p>
  <form method="post" action="/wifi/backup" id="backup-wifi-form">
    <label>Ime rezervnega Wi-Fi
      <input name="ap_ssid" maxlength="32" required value=")";
  page += htmlEscape(backupApSsid);
  page += R"(">
    </label>
    <label>Geslo rezervnega Wi-Fi
      <input name="ap_password" type="password" minlength="8" maxlength="63"
             placeholder="pusti prazno za ohranitev trenutnega gesla">
    </label>
    <label>Cas oddajanja
      <span class="range-row">
        <input name="ap_minutes" id="backupApRange" type="range"
               min="0" max="120" step="1" value=")";
  page += String(backupApMinutes);
  page += R"(" oninput="backupApNumber.value=this.value;backupApValue.value=this.value">
        <input class="range-number" id="backupApNumber" type="number"
               min="0" max="120" step="1" value=")";
  page += String(backupApMinutes);
  page += R"(" oninput="backupApRange.value=this.value;backupApValue.value=this.value">
      </span>
      <output id="backupApValue">)";
  page += String(backupApMinutes);
  page += R"(</output> minut (0 = vedno)
    </label>
    <button type="submit">Shrani rezervni Wi-Fi</button>
  </form>
  <form method="post" action="/wifi/ap/open">
    <button type="submit">Odpri rezervni Wi-Fi zdaj</button>
  </form>
  </section>
  <section class="tab-page" id="system-menu" hidden>
    <h2>Sistem</h2>
    <form method="post" action="/system/hostname">
      <label>Hostname
        <input name="hostname" maxlength="32" pattern="[a-z0-9-]{1,32}"
               value=")";
  page += htmlEscape(deviceHostname);
  page += R"(" required>
      </label>
      <p class="live-note">Dostop prek lokalnega omrežja: <code>)";
  page += htmlEscape(deviceHostname);
  page += R"(.local</code>. Sprememba zahteva ponovni zagon.</p>
      <button type="submit">Shrani hostname in znova zazeni</button>
    </form>
    <div class="stats-grid">
      <div class="stat"><span>Temperatura</span><strong id="temperature">–</strong></div>
      <div class="stat"><span>Deluje</span><strong id="uptime">–</strong></div>
      <div class="stat"><span>Wi-Fi signal</span><strong id="rssi">–</strong></div>
      <div class="stat"><span>Odzivnost zanke</span><strong id="loops">–</strong></div>
    </div>
    <div class="metric">
      <div class="metric-head"><span>RAM</span><span id="heapText">–</span></div>
      <progress id="heapBar" max="100" value="0"></progress>
    </div>
    <div class="metric">
      <div class="metric-head"><span>PSRAM</span><span id="psramText">–</span></div>
      <progress id="psramBar" max="100" value="0"></progress>
    </div>
    <div class="metric">
      <div class="metric-head"><span>Prostor za firmware</span><span id="flashText">–</span></div>
      <progress id="flashBar" max="100" value="0"></progress>
    </div>
    <p>Čip: <strong id="chip">–</strong> · CPU: <strong id="cpu">–</strong><br>
       Zadnji zagon: <strong id="resetReason">–</strong> · SDK:
       <strong id="sdk">–</strong></p>
    <h3>Sistemski dogodki</h3>
    <p class="live-note">Zadnjih 40 dogodkov od ponovnega zagona.</p>
    <div class="system-log" id="systemLog"><div class="log-line">Branje ...</div></div>
    <button type="button" id="clearLog">Izbrisi prikaz dnevnika</button>
    <form method="post" action="/reboot">
      <button type="submit">Ponovno zazeni napravo</button>
    </form>
    <p><a href="/update">Nalozi posodobitev firmware prek Wi-Fi</a></p>
  </section>
  <script>
    function showTab() {
      const wanted = location.hash || "#home-menu";
      document.querySelectorAll(".tab-page").forEach(page =>
        page.hidden = "#" + page.id !== wanted
      );
      document.querySelectorAll("nav a").forEach(link =>
        link.classList.toggle("active", link.hash === wanted)
      );
    }
    window.addEventListener("hashchange", showTab);
    showTab();

    const ledForm = document.querySelector("#led-form");
    let ledSaveTimer;
    ledForm.addEventListener("input", () => {
      clearTimeout(ledSaveTimer);
      ledSaveTimer = setTimeout(() => {
        fetch("/api/led", {method:"POST",
          headers: {"X-CSRF-Token": document.querySelector('meta[name="csrf-token"]').content},
          body:new FormData(ledForm)})
          .then(r => { if (!r.ok) throw new Error("LED"); });
      }, 500);
    });
    const mouseForm = document.querySelector("#mouse-settings-form");
    let mouseSaveTimer;
    mouseForm.addEventListener("input", () => {
      clearTimeout(mouseSaveTimer);
      mouseSaveTimer = setTimeout(async () => {
        await sendForm(mouseForm, "/api/settings", false);
      }, 180);
    });
    const targetForm = document.querySelector("#bluetooth-targets-form");
    if (targetForm) {
      targetForm.addEventListener("change", () =>
        sendForm(targetForm, "/api/bluetooth/targets", false)
      );
    }

    let noticeTimer;
    function notice(text, error = false) {
      const box = document.querySelector("#notice");
      box.textContent = text;
      box.classList.toggle("error", error);
      box.style.display = "block";
      clearTimeout(noticeTimer);
      noticeTimer = setTimeout(() => box.style.display = "none", 3500);
    }
    async function sendForm(form, action, announce = true) {
      try {
        let endpoint = action || new URL(form.action, location.href).pathname;
        const apiActions = {
          "/toggle": "/api/toggle",
          "/bluetooth/pair": "/api/bluetooth/pair",
          "/bluetooth/forget": "/api/bluetooth/forget"
        };
        if (!endpoint.startsWith("/api/") && apiActions[endpoint]) {
          endpoint = apiActions[endpoint];
        }
        const response = await fetch(endpoint, {
          method: "POST",
          headers: {"X-CSRF-Token":
            document.querySelector('meta[name="csrf-token"]').content},
          body: new FormData(form)
        });
        if (!response.ok) {
          throw new Error(await response.text());
        }
        if (endpoint === "/api/toggle") {
          const state = document.querySelector("#mouse-state");
          const button = document.querySelector("#toggle-button");
          const enabled = state.textContent.trim() === "IZKLOPLJENO";
          state.textContent = enabled ? "VKLOPLJENO" : "IZKLOPLJENO";
          state.style.color = enabled ? "#1a7f37" : "#cf222e";
          button.textContent = enabled ? "Izklopi miško" : "Vklopi miško";
        }
        if (announce) notice(
          endpoint.includes("pair") ? "Seznanjanje je odprto." :
          endpoint.includes("forget") ? "Bluetooth pari so odstranjeni." :
          "Nastavitev je izvedena."
        );
        return true;
      } catch (error) {
        notice(error.message || "Dejanje ni uspelo.", true);
        return false;
      }
    }
    document.querySelectorAll("form").forEach(form => {
      if (form.id === "led-form" || form.id === "mouse-settings-form" ||
          form.id === "bluetooth-targets-form") {
        return;
      }
      form.addEventListener("submit", event => {
        event.preventDefault();
        sendForm(form);
      });
    });

    function bytes(value) {
      return (value / 1024 / 1024).toFixed(2) + " MiB";
    }
    async function refreshSystem() {
      if (location.hash !== "#system-menu") return;
      try {
        const r = await fetch("/api/status");
        if (!r.ok) return;
        const s = await r.json();
        temperature.textContent = Number(s.temperature).toFixed(1) + " °C";
        uptime.textContent = s.uptime;
        rssi.textContent = s.rssi + " dBm";
        loops.textContent = s.loops.toLocaleString() + "/s";
        chip.textContent = s.chip;
        cpu.textContent = s.cpuMHz + " MHz";
        resetReason.textContent = s.resetReason;
        sdk.textContent = s.sdk;
        heapText.textContent = bytes(s.heapFree) + " / " + bytes(s.heapTotal);
        heapBar.value = 100 - s.heapFree * 100 / s.heapTotal;
        psramText.textContent = bytes(s.psramFree) + " / " + bytes(s.psramTotal);
        psramBar.value = s.psramTotal ? 100 - s.psramFree * 100 / s.psramTotal : 0;
        flashText.textContent = bytes(s.sketchFree) + " / " + bytes(s.sketchTotal);
        flashBar.value = 100 - s.sketchFree * 100 / s.sketchTotal;
        systemLog.replaceChildren();
        for (const entry of s.log) {
          const row = document.createElement("div");
          row.className = "log-line log-level-" + entry.level.toLowerCase();
          const time = document.createElement("span");
          const level = document.createElement("span");
          const text = document.createElement("span");
          time.textContent = new Date(entry.uptime * 1000).toISOString().slice(11,19);
          level.textContent = entry.level;
          text.textContent = entry.message;
          row.append(time, level, text);
          systemLog.append(row);
        }
      } catch (e) {}
    }
    refreshSystem();
    setInterval(refreshSystem, 2000);
    clearLog.addEventListener("click", async () => {
      const response = await fetch("/api/log/clear", {
        method:"POST",
        headers: {"X-CSRF-Token":
          document.querySelector('meta[name="csrf-token"]').content}
      });
      if (response.ok) refreshSystem();
    });
  </script>
</main>
</body>
</html>)";

  server.send(200, "text/html; charset=utf-8", page);
}

bool authenticateRequest() {
  if (hasAdminSession()) {
    if (server.method() == HTTP_GET ||
        server.header("X-CSRF-Token") == csrfToken) {
      return true;
    }
    server.send(403, "text/plain; charset=utf-8",
                "CSRF token ne obstaja ali ni veljaven.");
    return false;
  }
  if (server.header("Authorization").startsWith("Basic ")) {
    server.requestAuthentication(DIGEST_AUTH, "Nastavitve miške",
                                 "Uporabi Digest prijavo.");
    return false;
  }
  if (server.authenticate(WEB_USERNAME, WEB_PASSWORD)) {
    if (server.method() != HTTP_GET &&
        server.header("X-CSRF-Token") != csrfToken) {
      server.send(403, "text/plain; charset=utf-8",
                  "CSRF token ne obstaja ali ni veljaven.");
      return false;
    }
    return true;
  }

  server.requestAuthentication(DIGEST_AUTH, "Nastavitve miške",
                               "Uporabniško ime ali geslo ni pravilno.");
  return false;
}

void sendLoginPage() {
  server.send(
      200, "text/html; charset=utf-8",
      "<!doctype html><html lang=sl><meta charset=utf-8>"
      "<meta name=viewport content='width=device-width,initial-scale=1'>"
      "<title>Prijava</title>"
      "<style>body{font:16px system-ui;display:grid;min-height:100vh;"
      "place-items:center;margin:0;background:#eef3f7;color:#17202a}"
      "main{width:min(24rem,90vw);background:white;padding:1.5rem;"
      "border-radius:.6rem;box-shadow:0 .3rem 1rem #0a23341f}"
      "input,button{box-sizing:border-box;width:100%;padding:.75rem;"
      "margin:.35rem 0 1rem;font:inherit}button{border:0;border-radius:.4rem;"
      "color:white;background:#1688c9;font-weight:700}</style>"
      "<main><h1>Nastavitve miške</h1>"
      "<form method=post action=/login>"
      "<label>Uporabniško ime<input name=username autocomplete=username required></label>"
      "<label>Geslo<input name=password type=password autocomplete=current-password required></label>"
      "<button type=submit>Prijava</button></form></main></html>");
}

bool hasAdminSession() {
  const String cookie = server.header("Cookie");
  for (const AdminSession &session : adminSessions) {
    if (session.token.isEmpty() ||
        static_cast<long>(millis() - session.expiresAt) >= 0) {
      continue;
    }
    if (cookie.indexOf("admin_session=" + session.token) >= 0) {
      return true;
    }
  }
  return false;
}

void establishAdminSession() {
  size_t target = 0;
  unsigned long oldest = ULONG_MAX;
  for (size_t index = 0; index < MAX_ADMIN_SESSIONS; ++index) {
    if (adminSessions[index].token.isEmpty() ||
        static_cast<long>(millis() - adminSessions[index].expiresAt) >= 0) {
      target = index;
      break;
    }
    if (adminSessions[index].expiresAt < oldest) {
      oldest = adminSessions[index].expiresAt;
      target = index;
    }
  }
  String token;
  for (size_t index = 0; index < 20; ++index) {
    const uint8_t value = esp_random() & 0xff;
    token += "0123456789ABCDEF"[value >> 4];
    token += "0123456789ABCDEF"[value & 0x0f];
  }
  adminSessions[target].token = token;
  adminSessions[target].identity = WEB_USERNAME;
  adminSessions[target].expiresAt = millis() + 8UL * 60UL * 60UL * 1000UL;
  server.sendHeader(
      "Set-Cookie",
      "admin_session=" + token +
          "; Path=/; HttpOnly; SameSite=Strict");
  server.sendHeader("Cache-Control", "no-store");
  server.sendHeader("Location", "/");
  server.send(303);
}

void handleLogin() {
  if (server.method() == HTTP_GET) {
    if (hasAdminSession()) {
      server.sendHeader("Location", "/");
      server.send(303);
    } else {
      sendLoginPage();
    }
    return;
  }
  if (server.arg("username") != WEB_USERNAME ||
      server.arg("password") != WEB_PASSWORD) {
    server.send(
        401, "text/html; charset=utf-8",
        "<!doctype html><meta charset=utf-8><h1>Prijava ni uspela</h1>"
        "<p>Uporabniško ime ali geslo ni pravilno.</p>"
        "<p><a href=/login>Poskusi znova</a></p>");
    return;
  }
  establishAdminSession();
}

bool requireFallbackAccessPoint() {
  if (accessPointActive) {
    return true;
  }
  server.send(409, "text/plain; charset=utf-8",
              "Za spreminjanje skrivnosti se najprej povezi na rezervno Wi-Fi "
              "točko naprave.");
  return false;
}

void sendFirmwareUploadPage() {
  if (!authenticateRequest()) {
    return;
  }

  String page =
      "<!doctype html><html lang=sl><meta charset=utf-8>"
      "<meta name=viewport content='width=device-width,initial-scale=1'>"
      "<title>ESP32 firmware</title>"
      "<h1>Posodobitev firmware prek Wi-Fi</h1>"
      "<p>Izberi podpisano .signed.bin datoteko za ESP32-S3. Med prenosom ne "
      "prekinjaj napajanja; nepotrjeni podpis zavrne posodobitev.</p>"
      "<form id=otaForm enctype=multipart/form-data>"
      "<input type=file name=firmware accept='.signed.bin,application/octet-stream' "
      "required>"
      "<button type=submit>Namesti posodobitev</button></form>"
      "<p id=otaResult></p>"
      "<script>"
      "otaForm.addEventListener('submit',async e=>{"
      "e.preventDefault();"
      "const r=await fetch('/update',{method:'POST',"
      "headers:{'X-CSRF-Token':'";
  page += csrfToken;
  page +=
      "'},body:new FormData(otaForm)});"
      "otaResult.textContent=r.ok?'Posodobitev sprejeta. Naprava se bo "
      "znova zagnala.':await r.text();"
      "});"
      "</script>"
      "<p><a href=/>Nazaj na upravljanje</a></p></html>";
  server.send(200, "text/html; charset=utf-8", page);
}

void startAccessPoint() {
  logEvent("WARN", "Odpiram rezervno Wi-Fi tocko " + backupApSsid);
  WiFi.mode(WIFI_AP);
  IPAddress apIp(192, 168, 4, 1);
  IPAddress gateway(192, 168, 4, 1);
  IPAddress subnet(255, 255, 255, 0);
  WiFi.softAPConfig(apIp, gateway, subnet);
  WiFi.softAP(backupApSsid.c_str(), backupApPassword.c_str());
  accessPointActive = true;
  accessPointEndsAt = backupApMinutes == 0
                          ? 0
                          : millis() + static_cast<unsigned long>(
                                           backupApMinutes) *
                                           60000UL;
  dnsServer.start(53, "*", WiFi.softAPIP());
  updateStatusLed();
}

bool startFindMyBeacon() {
  if (!findMyEnabled || bluetoothMouseEnabled) {
    return true;
  }

  uint8_t randomAddress[6];
  memcpy(randomAddress, findMyKey, sizeof(randomAddress));
  randomAddress[0] |= 0xc0;
  if (!BLE.setOwnAddress(
          BTAddress::fromEspBdAddr(randomAddress, BTAddress::Random))) {
    return false;
  }
  if (!BLE.begin("")) {
    return false;
  }

  BLEAdvertisementData advertisementData;
  uint8_t payload[31] = {
      0x1e, 0xff, 0x4c, 0x00, 0x12, 0x19, 0x00,
  };
  memcpy(&payload[7], &findMyKey[6], 22);
  payload[29] = findMyKey[0] >> 6;
  payload[30] = 0x00;
  advertisementData.addRaw(payload, sizeof(payload));

  BLEAdvertising advertising = BLE.getAdvertising();
  advertising.setAdvertisementData(advertisementData);
  advertising.setType(BLEAdvType::NonConnectable);
  advertising.setScanResponse(false);
  advertising.setInterval(1000, 1500);
  return static_cast<bool>(advertising.start());
}

bool startBluetoothMouse() {
  if (!bluetoothMouseEnabled) {
    return true;
  }

  const String deviceName = transparentDeviceName();
  espBleMouse.hidMouse().configure();
  EspBleConfig config;
  config.deviceName = deviceName.c_str();
  config.security.enabled = true;
  config.security.bonding = true;
  config.security.pairOnConnect = true;
  config.security.mitm = bluetoothPinEnabled;
  if (bluetoothPinEnabled) {
    config.security.ioCapability =
        EspBleSecurityIoCapability::DisplayOnly;
    config.security.staticPasskeyEnabled = true;
    config.security.staticPasskey = bluetoothPin;
  } else {
    config.security.ioCapability =
        EspBleSecurityIoCapability::None;
  }
  if (!espBleMouse.begin(config)) {
    bluetoothInitialization =
        "EspBle: " + String(espBleMouse.lastErrorName());
    return false;
  }

  espBleMouse.onConnected([](const EspBleConnection &connection) {
    if (!connection.bonded && pairingEndsAt == 0) {
      logEvent("WARN", "BLE nov par zavrnjen izven seznanjanja: " +
                           connection.peerAddress);
      espBleMouse.disconnect(connection.id);
      return;
    }
    if (!bluetoothTargetSelected(connection.peerAddress)) {
      logEvent("WARN", "BLE povezava zavrnjena: " + connection.peerAddress);
      espBleMouse.disconnect(connection.id);
      return;
    }
    for (String &address : connectedBleAddresses) {
      if (address.isEmpty()) {
        address = connection.peerAddress;
        break;
      }
    }
    bluetoothConnected = true;
    logEvent("INFO", "BLE povezan: " + connection.peerAddress);
    pairingEndsAt = 0;
    espBleMouse.advertising().start();
  });
  espBleMouse.onDisconnected([](const EspBleConnection &connection) {
    logEvent("WARN", "BLE prekinjen: " + connection.peerAddress +
                         ", HCI " + String(connection.disconnectReason));
    for (String &address : connectedBleAddresses) {
      if (address.equalsIgnoreCase(connection.peerAddress)) {
        address.clear();
      }
    }
    bluetoothConnected = false;
    for (const String &address : connectedBleAddresses) {
      if (!address.isEmpty()) {
        bluetoothConnected = true;
      }
    }
    espBleMouse.advertising().start();
  });

  espBleMouse.advertising().setName(deviceName.c_str());
  espBleMouse.advertising().setAppearance(BLE_APPEARANCE_HID_MOUSE);
  espBleMouse.advertising().setInterval(30, 80);
  if (!espBleMouse.advertising().start()) {
    bluetoothInitialization =
        "Advertising: " + String(espBleMouse.lastErrorName());
    return false;
  }
  bluetoothInitialization = "OK (EspBle HID)";
  return true;
}

void connectToConfiguredWifi() {
  loadWifiProfiles();
  if (wifiProfileCount == 0) {
    startAccessPoint();
    return;
  }

  WiFi.mode(WIFI_STA);
  WiFi.setHostname(deviceHostname.c_str());
  for (size_t index = 0; index < wifiProfileCount; ++index) {
    configuredSsid = wifiProfiles[index].ssid;
    WiFi.begin(wifiProfiles[index].ssid.c_str(),
               wifiProfiles[index].password.c_str());
    const unsigned long startedAt = millis();
    while (WiFi.status() != WL_CONNECTED &&
           static_cast<long>(millis() - startedAt) <
               WIFI_CONNECT_TIMEOUT_MS / wifiProfileCount) {
      delay(100);
    }
    if (WiFi.status() == WL_CONNECTED) {
      accessPointActive = false;
        accessPointEndsAt = 0;
        retryStationAt = 0;
        logEvent("INFO", "Wi-Fi povezan: " + configuredSsid + ", IP " +
                             WiFi.localIP().toString());
      return;
    }
  }

  startAccessPoint();
}

void handleBackupApSettings() {
  if (!authenticateRequest()) {
    return;
  }
  if (!requireFallbackAccessPoint()) {
    return;
  }
  String ssid = server.arg("ap_ssid");
  String password = server.arg("ap_password");
  ssid.trim();
  const long minutes = server.arg("ap_minutes").toInt();
  if (ssid.isEmpty() || ssid.length() > 32 ||
      minutes < 0 || minutes > 120 ||
      (!password.isEmpty() &&
       (password.length() < 8 || password.length() > 63))) {
    server.send(400, "text/plain; charset=utf-8",
                "Neveljavne nastavitve rezervnega Wi-Fi.");
    return;
  }
  if (password.isEmpty()) {
    password = backupApPassword;
  }
  backupApSsid = ssid;
  backupApPassword = password;
  backupApMinutes = static_cast<uint16_t>(minutes);
  preferences.putString("ap_ssid", backupApSsid);
  preferences.putString("ap_pass", backupApPassword);
  preferences.putUInt("ap_minutes", backupApMinutes);
  if (accessPointActive) {
    WiFi.softAPdisconnect();
    startAccessPoint();
  }
  server.send(204);
}

void handleOpenBackupAp() {
  if (!authenticateRequest()) {
    return;
  }
  startAccessPoint();
  logEvent("INFO", "Rezervni Wi-Fi rocno odprt.");
  server.send(204);
}

void handleToggle() {
  if (!authenticateRequest()) {
    return;
  }

  if (server.method() != HTTP_POST) {
    server.send(405, "text/plain; charset=utf-8", "Uporabi POST.");
    return;
  }

  jigglerEnabled = !jigglerEnabled;
  preferences.putBool("enabled", jigglerEnabled);
  logEvent("INFO", String("Miska ") +
                       (jigglerEnabled ? "vklopljena" : "izklopljena"));
  if (server.uri().startsWith("/api/")) {
    server.send(204);
    return;
  }
  server.sendHeader("Location", "/");
  server.sendHeader("Cache-Control", "no-store");
  server.send(303);
}

void handleWifiConfiguration() {
  if (!authenticateRequest()) {
    return;
  }
  if (!requireFallbackAccessPoint()) {
    return;
  }

  if (server.method() != HTTP_POST) {
    server.send(405, "text/plain; charset=utf-8", "Uporabi POST.");
    return;
  }

  const String ssid = server.arg("ssid");
  const String password = server.arg("password");

  if (ssid.isEmpty() || ssid.length() > 32 || password.length() > 64) {
    server.send(400, "text/plain; charset=utf-8",
                "Neveljaven SSID ali geslo.");
    return;
  }

  size_t existingIndex = MAX_WIFI_PROFILES;
  for (size_t index = 0; index < wifiProfileCount; ++index) {
    if (wifiProfiles[index].ssid == ssid) {
      existingIndex = index;
      break;
    }
  }
  if (existingIndex == MAX_WIFI_PROFILES) {
    if (wifiProfileCount >= MAX_WIFI_PROFILES) {
      server.send(409, "text/plain; charset=utf-8",
                  "Shranjeno je ze 5 profilov. Najprej enega izbrisi.");
      return;
    }
    existingIndex = wifiProfileCount++;
  }
  wifiProfiles[existingIndex].ssid = ssid;
  wifiProfiles[existingIndex].password = password;
  saveWifiProfiles();
  server.send(
      200, "text/html; charset=utf-8",
      "<!doctype html><meta charset=utf-8><h1>Nastavitve shranjene</h1>"
      "<p>ESP32 se znova zaganja. Ce povezava ne bo uspesna, se znova pojavi "
      "dostopna tocka ESP32-MouseJiggler.</p>");
  server.client().stop();
  delay(250);
  ESP.restart();
}

void handleWifiDelete() {
  if (!authenticateRequest()) {
    return;
  }
  if (server.method() != HTTP_POST) {
    server.send(405, "text/plain; charset=utf-8", "Uporabi POST.");
    return;
  }

  const long index = server.arg("index").toInt();
  if (index < 0 || static_cast<size_t>(index) >= wifiProfileCount) {
    server.send(400, "text/plain; charset=utf-8", "Neveljaven profil.");
    return;
  }
  wifiProfiles[index].ssid.clear();
  wifiProfiles[index].password.clear();
  compactWifiProfiles();
  saveWifiProfiles();

  server.sendHeader("Location", "/");
  server.sendHeader("Cache-Control", "no-store");
  server.send(303);
}

void handleJigglerSettings() {
  if (!authenticateRequest()) {
    return;
  }

  if (server.method() != HTTP_POST) {
    server.send(405, "text/plain; charset=utf-8", "Uporabi POST.");
    return;
  }

  const long distance = server.arg("distance").toInt();
  const long intervalSeconds = server.arg("interval").toInt();
  if (distance < MIN_MOVE_DISTANCE || distance > MAX_MOVE_DISTANCE ||
      intervalSeconds < 1 || intervalSeconds > 3600) {
    server.send(400, "text/plain; charset=utf-8",
                "Vrednosti niso znotraj dovoljenega obmocja.");
    return;
  }

  moveDistance = static_cast<int>(distance);
  jiggleIntervalMs = static_cast<unsigned long>(intervalSeconds) * 1000;
  preferences.putInt("distance", moveDistance);
  preferences.putULong("interval", jiggleIntervalMs);
  nextJiggleAt = millis() + jiggleIntervalMs;
  logEvent("INFO", "Premik: " + String(moveDistance) + " px, interval " +
                       String(intervalSeconds) + " s");
  if (server.uri().startsWith("/api/")) {
    server.send(204);
    return;
  }
  server.sendHeader("Location", "/");
  server.sendHeader("Cache-Control", "no-store");
  server.send(303);
}

void handleLedSettings() {
  if (!authenticateRequest()) {
    return;
  }
  if (server.method() != HTTP_POST) {
    server.send(405, "text/plain; charset=utf-8", "Uporabi POST.");
    return;
  }

  const long brightness = server.arg("brightness").toInt();
  uint32_t usbColor;
  uint32_t bluetoothColor;
  uint32_t pairingColor;
  uint32_t accessPointColor;
  uint32_t wifiErrorColor;
  uint32_t otaColor;
  uint32_t jiggleColor;
  if (brightness < 0 || brightness > 100 ||
      !parseColor(server.arg("usb"), usbColor) ||
      !parseColor(server.arg("bluetooth"), bluetoothColor) ||
      !parseColor(server.arg("pairing"), pairingColor) ||
      !parseColor(server.arg("ap"), accessPointColor) ||
      !parseColor(server.arg("error"), wifiErrorColor) ||
      !parseColor(server.arg("ota"), otaColor) ||
      !parseColor(server.arg("jiggle"), jiggleColor)) {
    server.send(400, "text/plain; charset=utf-8",
                "Neveljavne LED nastavitve.");
    return;
  }

  statusLedEnabled = server.arg("enabled") == "1";
  statusLedBrightness = static_cast<uint8_t>(brightness);
  ledUsbColor = usbColor;
  ledBluetoothColor = bluetoothColor;
  ledPairingColor = pairingColor;
  ledAccessPointColor = accessPointColor;
  ledWifiErrorColor = wifiErrorColor;
  ledOtaColor = otaColor;
  ledJiggleColor = jiggleColor;
  const long jiggleDuration = server.arg("jiggle_ms").toInt();
  if (jiggleDuration < 50 || jiggleDuration > 2000 ||
      jiggleDuration % 50 != 0) {
    server.send(400, "text/plain; charset=utf-8",
                "Trajanje utripa mora biti med 50 in 2000 ms.");
    return;
  }
  ledJiggleDurationMs = static_cast<uint16_t>(jiggleDuration);
  preferences.putBool("led_enabled", statusLedEnabled);
  preferences.putUInt("led_bright", statusLedBrightness);
  preferences.putULong("led_usb", ledUsbColor);
  preferences.putULong("led_bt", ledBluetoothColor);
  preferences.putULong("led_pair", ledPairingColor);
  preferences.putULong("led_ap", ledAccessPointColor);
  preferences.putULong("led_error", ledWifiErrorColor);
  preferences.putULong("led_ota", ledOtaColor);
  preferences.putULong("led_jiggle", ledJiggleColor);
  preferences.putUInt("led_jiggle_ms", ledJiggleDurationMs);
  updateStatusLed();
  logEvent("INFO", "LED nastavitve posodobljene (" +
                       String(statusLedBrightness) + "%)");
  if (server.uri() == "/api/led") {
    server.send(204);
    return;
  }
  server.sendHeader("Location", "/");
  server.sendHeader("Cache-Control", "no-store");
  server.send(303);
}

String resetReasonText(esp_reset_reason_t reason) {
  switch (reason) {
    case ESP_RST_POWERON: return "Vklop napajanja";
    case ESP_RST_EXT: return "Zunanji reset";
    case ESP_RST_SW: return "Programsko";
    case ESP_RST_PANIC: return "Panic reset";
    case ESP_RST_INT_WDT: return "Interrupt watchdog";
    case ESP_RST_TASK_WDT: return "Task watchdog";
    case ESP_RST_WDT: return "Watchdog";
    case ESP_RST_DEEPSLEEP: return "Deep sleep";
    case ESP_RST_BROWNOUT: return "Podnapetost";
    case ESP_RST_SDIO: return "SDIO";
    case ESP_RST_USB: return "USB";
    default: return "Neznano";
  }
}

String uptimeText() {
  const unsigned long seconds = millis() / 1000;
  const unsigned long days = seconds / 86400;
  const unsigned long hours = (seconds % 86400) / 3600;
  const unsigned long minutes = (seconds % 3600) / 60;
  char text[32];
  snprintf(text, sizeof(text), "%lud %02lu:%02lu:%02lu",
           days, hours, minutes, seconds % 60);
  return String(text);
}

void sendSystemStatus() {
  if (!authenticateRequest()) {
    return;
  }

  const uint32_t heapTotal = ESP.getHeapSize();
  const uint32_t heapFree = ESP.getFreeHeap();
  const uint32_t psramTotal = ESP.getPsramSize();
  const uint32_t psramFree = ESP.getFreePsram();
  const uint32_t sketchFree = ESP.getFreeSketchSpace();
  const uint32_t sketchTotal = sketchFree + ESP.getSketchSize();
  const int rssi =
      WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0;

  String json = "{";
  json += "\"temperature\":" + String(temperatureRead(), 1);
  json += ",\"uptime\":\"" + uptimeText() + "\"";
  json += ",\"rssi\":" + String(rssi);
  json += ",\"loops\":" + String(measuredLoopsPerSecond);
  json += ",\"heapFree\":" + String(heapFree);
  json += ",\"heapTotal\":" + String(heapTotal);
  json += ",\"psramFree\":" + String(psramFree);
  json += ",\"psramTotal\":" + String(psramTotal);
  json += ",\"sketchFree\":" + String(sketchFree);
  json += ",\"sketchTotal\":" + String(sketchTotal);
  json += ",\"cpuMHz\":" + String(ESP.getCpuFreqMHz());
  json += ",\"chip\":\"" + String(ESP.getChipModel()) + "\"";
  json += ",\"resetReason\":\"" +
          resetReasonText(esp_reset_reason()) + "\"";
  json += ",\"sdk\":\"" + String(ESP.getSdkVersion()) + "\"";
  json += ",\"bluetoothInit\":\"" + bluetoothInitialization + "\"";
  json += ",\"log\":" + systemLogJson();
  json += "}";
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", json);
}

void handleClearSystemLog() {
  if (!authenticateRequest()) {
    return;
  }
  systemLogHead = 0;
  systemLogCount = 0;
  logEvent("INFO", "Dnevnik po uporabnikovem zahtevku izpraznjen.");
  server.send(204);
}

void handleBluetoothSettings() {
  if (!authenticateRequest()) {
    return;
  }
  if (server.method() != HTTP_POST) {
    server.send(405, "text/plain; charset=utf-8", "Uporabi POST.");
    return;
  }

  String label = server.arg("label");
  label.trim();
  if (label.isEmpty() || label.length() > MAX_DEVICE_LABEL_LENGTH) {
    server.send(400, "text/plain; charset=utf-8",
                "Opis mora biti dolg od 1 do 24 znakov.");
    return;
  }
  for (const char character : label) {
    if (character < 0x20 || character == 0x7f) {
      server.send(400, "text/plain; charset=utf-8",
                  "Opis vsebuje nedovoljen znak.");
      return;
    }
  }

  preferences.putString("bt_label", label);
  const bool pinEnabled = server.arg("pin_enabled") == "1";
  const String pinText = server.arg("pin");
  if (pinEnabled && !requireFallbackAccessPoint()) {
    return;
  }
  const long pairingSeconds = server.arg("pairing_seconds").toInt();
  if (pinText.length() != 6) {
    server.send(400, "text/plain; charset=utf-8",
                "PIN mora imeti natancno 6 stevk.");
    return;
  }
  for (const char character : pinText) {
    if (!isdigit(character)) {
      server.send(400, "text/plain; charset=utf-8",
                  "PIN lahko vsebuje samo stevke.");
      return;
    }
  }
  if (pairingSeconds < 15 || pairingSeconds > 300 ||
      pairingSeconds % 15 != 0) {
    server.send(400, "text/plain; charset=utf-8",
                "Cas seznanjanja mora biti med 15 in 300 sekund.");
    return;
  }
  preferences.putBool("bt_pin_enabled", pinEnabled);
  preferences.putULong("bt_pin", pinText.toInt());
  preferences.putUInt("pair_seconds",
                      static_cast<uint16_t>(pairingSeconds));
  preferences.putBool("bt_mouse", server.arg("enabled") == "1");
  server.send(200, "text/html; charset=utf-8",
              "<!doctype html><meta charset=utf-8>"
              "<h1>Bluetooth nastavitve shranjene</h1>"
              "<p>Naprava se ponovno zaganja.</p>");
  server.client().flush();
  delay(250);
  ESP.restart();
}

void handleBluetoothPair() {
  if (!authenticateRequest()) {
    return;
  }
  if (!bluetoothMouseEnabled) {
    server.send(409, "text/plain; charset=utf-8",
                "Najprej vklopi Bluetooth LE nacin.");
    return;
  }

  espBleMouse.advertising().start();
  pairingEndsAt =
      millis() + static_cast<unsigned long>(pairingDurationSeconds) * 1000;
  logEvent("INFO", "BLE seznanjanje odprto za " +
                       String(pairingDurationSeconds) + " s.");
  if (server.uri().startsWith("/api/")) {
    server.send(204);
    return;
  }
  String response =
      "<!doctype html><meta charset=utf-8><h1>Seznanjanje odprto</h1>"
      "<p>V Bluetooth nastavitvah racunalnika izberi ";
  response += htmlEscape(transparentDeviceName());
  response +=
      ".</p><p>Na racunalniku potrdi seznanitev. "
      "Oglaševanje ostane aktivno tudi po izteku prikazanega casa.</p>";
  server.send(200, "text/html; charset=utf-8", response);
}

void handleBluetoothForget() {
  if (!authenticateRequest()) {
    return;
  }
  if (!bluetoothMouseEnabled) {
    server.send(409, "text/plain; charset=utf-8",
                "Najprej vklopi Bluetooth LE nacin.");
    return;
  }

  espBleMouse.deleteAllBonds();
  selectedBluetoothTargets.clear();
  preferences.putString("bt_targets", selectedBluetoothTargets);
  bluetoothConnected = false;
  for (String &address : connectedBleAddresses) {
    address.clear();
  }
  espBleMouse.advertising().start();
  pairingEndsAt =
      millis() + static_cast<unsigned long>(pairingDurationSeconds) * 1000;
  if (server.uri().startsWith("/api/")) {
    server.send(204);
    return;
  }
  server.sendHeader("Location", "/");
  server.sendHeader("Cache-Control", "no-store");
  server.send(303);
}

void handleBluetoothTargets() {
  if (!authenticateRequest()) {
    return;
  }
  if (!bluetoothMouseEnabled) {
    server.send(409, "text/plain; charset=utf-8",
                "Najprej vklopi Bluetooth LE nacin.");
    return;
  }

  String targets;
  const size_t bondCount = espBleMouse.bondCount();
  for (size_t index = 0; index < bondCount; ++index) {
    const String fieldName =
        String("target") + static_cast<unsigned int>(index);
    if (!server.hasArg(fieldName)) {
      continue;
    }
    EspBleBond bond;
    if (!espBleMouse.bond(index, bond)) {
      server.send(500, "text/plain; charset=utf-8",
                  "Ni mogoce prebrati Bluetooth profila.");
      return;
    }
    const String address = bond.peerAddress;
    if (server.arg(fieldName) != address) {
      server.send(400, "text/plain; charset=utf-8",
                  "Neveljaven Bluetooth cilj.");
      return;
    }
    if (!targets.isEmpty()) {
      targets += ",";
    }
    targets += address;
  }

  selectedBluetoothTargets = targets;
  preferences.putString("bt_targets", selectedBluetoothTargets);
  for (const String &address : connectedBleAddresses) {
    if (!address.isEmpty() && !bluetoothTargetSelected(address)) {
      for (uint16_t index = 0; index < espBleMouse.connectionCount();
           ++index) {
        EspBleConnection connection;
        if (espBleMouse.connection(index, connection) &&
            connection.peerAddress.equalsIgnoreCase(address)) {
          espBleMouse.disconnect(connection.id);
        }
      }
    }
  }
  if (server.uri().startsWith("/api/")) {
    server.send(204);
    return;
  }
  server.sendHeader("Location", "/");
  server.sendHeader("Cache-Control", "no-store");
  server.send(303);
}

void handleFindMySettings() {
  if (!authenticateRequest()) {
    return;
  }

  if (server.method() != HTTP_POST) {
    server.send(405, "text/plain; charset=utf-8", "Uporabi POST.");
    return;
  }

  const bool requestedEnabled = server.arg("enabled") == "1";
  const String key = server.arg("key");
  uint8_t decodedKey[FIND_MY_KEY_SIZE]{};
  if (requestedEnabled && !decodeHex28(key, decodedKey)) {
    server.send(400, "text/plain; charset=utf-8",
                "Advertisement key mora vsebovati natancno 28 bajtov v hex.");
    return;
  }

  if (requestedEnabled) {
    memcpy(findMyKey, decodedKey, FIND_MY_KEY_SIZE);
    preferences.putBytes("findmy_key", findMyKey, FIND_MY_KEY_SIZE);
  }
  findMyEnabled = requestedEnabled;
  preferences.putBool("findmy_enabled", findMyEnabled);

  server.send(200, "text/html; charset=utf-8",
              "<!doctype html><meta charset=utf-8>"
              "<h1>Nastavitve beacona shranjene</h1>"
              "<p>Naprava se ponovno zaganja.</p>");
  server.client().flush();
  delay(250);
  ESP.restart();
}

bool validHostname(const String &value) {
  if (value.isEmpty() || value.length() > 32 ||
      value[0] == '-' || value[value.length() - 1] == '-') {
    return false;
  }
  for (const char character : value) {
    if (!((character >= 'a' && character <= 'z') ||
          (character >= '0' && character <= '9') ||
          character == '-')) {
      return false;
    }
  }
  return true;
}

void handleHostnameSettings() {
  if (!authenticateRequest()) {
    return;
  }
  if (server.method() != HTTP_POST) {
    server.send(405, "text/plain; charset=utf-8", "Uporabi POST.");
    return;
  }

  String hostname = server.arg("hostname");
  hostname.toLowerCase();
  if (!validHostname(hostname)) {
    server.send(400, "text/plain; charset=utf-8",
                "Hostname uporablja male crke, stevke in vezaj.");
    return;
  }

  preferences.putString("hostname", hostname);
  server.send(200, "text/html; charset=utf-8",
              "<!doctype html><meta charset=utf-8>"
              "<h1>Hostname shranjen</h1><p>Naprava se ponovno zaganja.</p>");
  server.client().flush();
  delay(250);
  ESP.restart();
}

void handleReboot() {
  if (!authenticateRequest()) {
    return;
  }

  if (server.method() != HTTP_POST) {
    server.send(405, "text/plain; charset=utf-8", "Uporabi POST.");
    return;
  }

  server.send(200, "text/html; charset=utf-8",
              "<!doctype html><meta charset=utf-8>"
              "<h1>Naprava se ponovno zaganja</h1>");
  server.client().flush();
  delay(250);
  ESP.restart();
}

void handleFirmwareUpload() {
  HTTPUpload &upload = server.upload();

  if (upload.status == UPLOAD_FILE_START) {
    firmwareTransferActive = true;
    logEvent("INFO", "OTA posodobitev se je zacela.");
    updateStatusLed();
    firmwareUploadAuthorized = authenticateRequest();
    firmwareUploadSucceeded = false;
    otaSignatureTailSize = 0;
    otaHash.begin();

    if (!firmwareUploadAuthorized || !Update.begin(UPDATE_SIZE_UNKNOWN)) {
      Update.abort();
      firmwareTransferActive = false;
      updateStatusLed();
      return;
    }
  }

  if (!firmwareUploadAuthorized) {
    return;
  }

  if (upload.status == UPLOAD_FILE_WRITE) {
    uint8_t *combined = otaCombinedBuffer;
    size_t combinedSize = otaSignatureTailSize + upload.currentSize;
    memcpy(combined, otaSignatureTail, otaSignatureTailSize);
    memcpy(combined + otaSignatureTailSize, upload.buf, upload.currentSize);
    const size_t firmwareBytes =
        combinedSize > sizeof(otaSignatureTail)
            ? combinedSize - sizeof(otaSignatureTail)
            : 0;
    if (firmwareBytes > 0) {
      otaHash.add(combined, firmwareBytes);
      if (Update.write(combined, firmwareBytes) != firmwareBytes) {
        Update.abort();
        firmwareTransferActive = false;
        updateStatusLed();
        firmwareUploadAuthorized = false;
        return;
      }
    }
    otaSignatureTailSize = combinedSize - firmwareBytes;
    memcpy(otaSignatureTail, combined + firmwareBytes,
           otaSignatureTailSize);
    if (otaSignatureTailSize > sizeof(otaSignatureTail)) {
      Update.abort();
      firmwareTransferActive = false;
      updateStatusLed();
      firmwareUploadAuthorized = false;
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    firmwareTransferActive = false;
    updateStatusLed();
    otaHash.calculate();
    UpdaterECDSAVerifier verifier(
        OTA_PUBLIC_KEY_DER, sizeof(OTA_PUBLIC_KEY_DER), HASH_SHA256);
    const bool signatureValid =
        otaSignatureTailSize == sizeof(otaSignatureTail) &&
        verifier.verify(&otaHash, otaSignatureTail,
                        otaSignatureTailSize);
    if (signatureValid) {
      firmwareUploadSucceeded = Update.end(true);
    } else {
      Update.abort();
      firmwareUploadSucceeded = false;
      logEvent("ERROR", "OTA podpis ni veljaven.");
    }
    logEvent(firmwareUploadSucceeded ? "INFO" : "ERROR",
             firmwareUploadSucceeded ? "OTA posodobitev preverjena."
                                     : "OTA posodobitev ni uspela.");
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    firmwareTransferActive = false;
    updateStatusLed();
    Update.abort();
    logEvent("ERROR", "OTA posodobitev preklicana.");
  }
}

void finishFirmwareUpload() {
  if (!firmwareUploadAuthorized) {
    firmwareUploadAuthorized = false;
    server.requestAuthentication(DIGEST_AUTH, "ESP32 firmware update");
    return;
  }

  firmwareUploadAuthorized = false;
  if (firmwareUploadSucceeded) {
    server.send(200, "text/html; charset=utf-8",
                "<!doctype html><meta charset=utf-8>"
                "<h1>Posodobitev uspesna</h1>"
                "<p>Naprava se ponovno zaganja.</p>");
    server.client().flush();
    delay(500);
    ESP.restart();
  } else {
    server.send(500, "text/plain; charset=utf-8",
                "Posodobitev ni uspela. Uporabi veljavno .signed.bin datoteko.");
  }
}

void performJiggle() {
  const int movement = movedRight ? -moveDistance : moveDistance;
  if (bluetoothMouseEnabled) {
    if (!bluetoothConnected || !espBleMouse.hidMouse().ready()) {
      return;
    }
    espBleMouse.hidMouse().move(
        static_cast<int8_t>(movement), 0);
  } else {
    Mouse.move(movement, 0);
  }
  jiggleLedUntil = millis() + ledJiggleDurationMs;
  updateStatusLed();
  movedRight = !movedRight;
  delay(MOVE_SETTLE_MS);
  const int returnMovement = movedRight ? -moveDistance : moveDistance;
  if (bluetoothMouseEnabled) {
    espBleMouse.hidMouse().move(
        static_cast<int8_t>(returnMovement), 0);
  } else {
    Mouse.move(returnMovement, 0);
  }
  movedRight = !movedRight;
}

void handleUsbEvent(void *, esp_event_base_t, int32_t eventId,
                    void *) {
  if (eventId == ARDUINO_USB_STARTED_EVENT ||
      eventId == ARDUINO_USB_RESUME_EVENT) {
    usbHostActive = true;
  } else if (eventId == ARDUINO_USB_STOPPED_EVENT ||
             eventId == ARDUINO_USB_SUSPEND_EVENT) {
    usbHostActive = false;
  }
  updateStatusLed();
}

void setup() {
  for (size_t index = 0; index < 16; ++index) {
    const uint8_t value = esp_random() & 0xff;
    csrfToken += "0123456789ABCDEF"[value >> 4];
    csrfToken += "0123456789ABCDEF"[value & 0x0f];
  }
  static const char *collectedHeaders[] = {
      "X-CSRF-Token", "Cookie", "Authorization"};
  server.collectHeaders(collectedHeaders, 3);
  static_assert(sizeof(OTA_PUBLIC_KEY_DER) > 64,
                "Configure a valid ECDSA public key in config.local.h.");
  logEvent("INFO", "Zagon firmware " + String(ESP.getSdkVersion()));
  preferences.begin("jiggler", false);
  jigglerEnabled = preferences.getBool("enabled", true);
  moveDistance = preferences.getInt("distance", DEFAULT_MOVE_DISTANCE);
  jiggleIntervalMs =
      preferences.getULong("interval", DEFAULT_JIGGLE_INTERVAL_MS);
  findMyEnabled = preferences.getBool("findmy_enabled", false);
  bluetoothMouseEnabled = preferences.getBool("bt_mouse", false);
  customDeviceLabel = preferences.getString("bt_label", "HID Mouse");
  selectedBluetoothTargets =
      preferences.getString("bt_targets", "");
  backupApSsid = preferences.getString("ap_ssid", AP_SSID);
  backupApPassword = preferences.getString("ap_pass", AP_PASSWORD);
  backupApMinutes = preferences.getUInt("ap_minutes", 10);
  if (backupApSsid.isEmpty() || backupApSsid.length() > 32) {
    backupApSsid = AP_SSID;
  }
  if (backupApPassword.length() < 8 ||
      backupApPassword.length() > 63) {
    backupApPassword = AP_PASSWORD;
  }
  if (backupApMinutes > 120) {
    backupApMinutes = 10;
  }
  deviceHostname =
      preferences.getString("hostname", "esp32-mouse-jiggler");
  if (!validHostname(deviceHostname)) {
    deviceHostname = "esp32-mouse-jiggler";
  }
  bluetoothPinEnabled = preferences.getBool("bt_pin_enabled", false);
  bluetoothPin = preferences.getULong("bt_pin", 0);
  pairingDurationSeconds =
      preferences.getUInt("pair_seconds", 60);
  if (bluetoothPin == 0 || bluetoothPin > 999999) {
    bluetoothPin = 100000 + (esp_random() % 900000);
    preferences.putULong("bt_pin", bluetoothPin);
  }
  if (pairingDurationSeconds < 15 ||
      pairingDurationSeconds > 300 ||
      pairingDurationSeconds % 15 != 0) {
    pairingDurationSeconds = 60;
  }
  statusLedEnabled = preferences.getBool("led_enabled", true);
  statusLedBrightness =
      preferences.getUInt("led_bright", 20);
  if (statusLedBrightness > 100) {
    statusLedBrightness = 20;
  }
  ledUsbColor = preferences.getULong("led_usb", 0x00FF00);
  ledBluetoothColor = preferences.getULong("led_bt", 0x0000FF);
  ledPairingColor = preferences.getULong("led_pair", 0xFF00FF);
  ledAccessPointColor = preferences.getULong("led_ap", 0xFF8000);
  ledWifiErrorColor = preferences.getULong("led_error", 0xFF0000);
  ledOtaColor = preferences.getULong("led_ota", 0xFFFF00);
  ledJiggleColor = preferences.getULong("led_jiggle", 0x00FFFF);
  ledJiggleDurationMs =
      preferences.getUInt("led_jiggle_ms", 250);
  if (ledJiggleDurationMs < 50 || ledJiggleDurationMs > 2000 ||
      ledJiggleDurationMs % 50 != 0) {
    ledJiggleDurationMs = 250;
  }
  if (customDeviceLabel.isEmpty() ||
      customDeviceLabel.length() > MAX_DEVICE_LABEL_LENGTH) {
    customDeviceLabel = "HID Mouse";
  }
  if (preferences.getBytesLength("findmy_key") == FIND_MY_KEY_SIZE) {
    preferences.getBytes("findmy_key", findMyKey, FIND_MY_KEY_SIZE);
  } else {
    findMyEnabled = false;
  }

  if (moveDistance < MIN_MOVE_DISTANCE ||
      moveDistance > MAX_MOVE_DISTANCE) {
    moveDistance = DEFAULT_MOVE_DISTANCE;
  }
  if (jiggleIntervalMs < MIN_JIGGLE_INTERVAL_MS ||
      jiggleIntervalMs > MAX_JIGGLE_INTERVAL_MS) {
    jiggleIntervalMs = DEFAULT_JIGGLE_INTERVAL_MS;
  }

  if (!bluetoothMouseEnabled) {
    Mouse.begin();
    USB.onEvent(handleUsbEvent);
    USB.productName(transparentDeviceName().c_str());
    USB.begin();
  }
  startBluetoothMouse();
  startFindMyBeacon();
  connectToConfiguredWifi();

  server.on("/", HTTP_GET, []() {
    if (hasAdminSession()) {
      sendControlPage();
    } else {
      sendLoginPage();
    }
  });
  server.on("/login", HTTP_GET, handleLogin);
  server.on("/login", HTTP_POST, handleLogin);
  server.on("/toggle", HTTP_POST, handleToggle);
  server.on("/api/toggle", HTTP_POST, handleToggle);
  server.on("/settings", HTTP_POST, handleJigglerSettings);
  server.on("/api/settings", HTTP_POST, handleJigglerSettings);
  server.on("/led", HTTP_POST, handleLedSettings);
  server.on("/api/led", HTTP_POST, handleLedSettings);
  server.on("/api/status", HTTP_GET, sendSystemStatus);
  server.on("/api/log/clear", HTTP_POST, handleClearSystemLog);
  server.on("/findmy", HTTP_POST, handleFindMySettings);
  server.on("/bluetooth", HTTP_POST, handleBluetoothSettings);
  server.on("/bluetooth/pair", HTTP_POST, handleBluetoothPair);
  server.on("/api/bluetooth/pair", HTTP_POST, handleBluetoothPair);
  server.on("/bluetooth/forget", HTTP_POST, handleBluetoothForget);
  server.on("/api/bluetooth/forget", HTTP_POST, handleBluetoothForget);
  server.on("/bluetooth/targets", HTTP_POST, handleBluetoothTargets);
  server.on("/api/bluetooth/targets", HTTP_POST, handleBluetoothTargets);
  server.on("/wifi", HTTP_POST, handleWifiConfiguration);
  server.on("/wifi/delete", HTTP_POST, handleWifiDelete);
  server.on("/wifi/backup", HTTP_POST, handleBackupApSettings);
  server.on("/wifi/ap/open", HTTP_POST, handleOpenBackupAp);
  server.on("/reboot", HTTP_POST, handleReboot);
  server.on("/system/hostname", HTTP_POST, handleHostnameSettings);
  server.on("/update", HTTP_GET, sendFirmwareUploadPage);
  server.on("/update", HTTP_POST, finishFirmwareUpload,
            handleFirmwareUpload);
  server.onNotFound([]() {
    if (authenticateRequest()) {
      sendControlPage();
    }
  });
  server.begin();

  updateStatusLed();
  if (psramFound()) {
    logEvent("INFO", "PSRAM inicializiran: " +
                         String(ESP.getPsramSize() / 1024) + " KiB");
  } else {
    logEvent("WARN", "PSRAM ni inicializiran.");
  }
  const esp_err_t validApp =
      esp_ota_mark_app_valid_cancel_rollback();
  logEvent(validApp == ESP_OK ? "INFO" : "WARN",
           validApp == ESP_OK
               ? "Aktivna OTA slika potrjena."
               : "OTA oznaka je ostala brez spremembe.");
  nextJiggleAt = millis() + 1000;
}

void loop() {
  const unsigned long loopNow = millis();
  ++loopCount;
  if (loopCounterWindowAt == 0) {
    loopCounterWindowAt = loopNow;
  } else if (loopNow - loopCounterWindowAt >= 1000) {
    measuredLoopsPerSecond =
        loopCount * 1000 / (loopNow - loopCounterWindowAt);
    loopCount = 0;
    loopCounterWindowAt = loopNow;
  }

  if (bluetoothMouseEnabled) {
    espBleMouse.update();
  }
  dnsServer.processNextRequest();
  server.handleClient();
  if (millis() - lastLedUpdateAt >= 100) {
    updateStatusLed();
    lastLedUpdateAt = millis();
  }

  if (pairingEndsAt != 0 &&
      static_cast<long>(millis() - pairingEndsAt) >= 0) {
    espBleMouse.advertising().start();
    pairingEndsAt = 0;
  }

  if (accessPointActive && accessPointEndsAt != 0 &&
      static_cast<long>(millis() - accessPointEndsAt) >= 0) {
    WiFi.softAPdisconnect(true);
    dnsServer.stop();
    accessPointActive = false;
    retryStationAt = millis() + AP_RETRY_DELAY_MS;
  }

  if (!accessPointActive && WiFi.status() != WL_CONNECTED) {
    if (retryStationAt != 0 &&
        static_cast<long>(millis() - retryStationAt) >= 0) {
      retryStationAt = 0;
      connectToConfiguredWifi();
    } else if (retryStationAt == 0) {
      startAccessPoint();
    }
  }

  const unsigned long now = millis();
  if (jigglerEnabled &&
      static_cast<long>(now - nextJiggleAt) >= 0) {
    performJiggle();
    nextJiggleAt = now + jiggleIntervalMs;
  }
}

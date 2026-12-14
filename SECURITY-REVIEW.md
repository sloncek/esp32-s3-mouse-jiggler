# Security and architecture review

## Scope

Reviewed the ESP32-S3 Arduino firmware, local dashboard, TinyUSB HID, EspBle
HID, Wi-Fi provisioning, web/OTA update path, event log, and the
macless-haystack/Home Assistant helper tooling.

## Final security findings

| # | Severity | Status | Finding |
|---|---|---|---|
| 1 | High | Resolved | Operational placeholder secrets are rejected at compile time and missing `config.local.h` fails closed. |
| 2 | High | Resolved with trust boundary | OTA accepts only signed ECDSA P-256 firmware. Administration and OTA mutations are restricted to the active fallback AP, with Digest authentication and a per-boot CSRF token. Plain HTTP must only be used on that trusted provisioning radio. |
| 3 | Medium | Resolved | State-changing routes require `X-CSRF-Token`; normal forms and live APIs attach it. |
| 4 | Medium | Resolved | Docker images and the Home Assistant integration are installed from reviewed immutable content with SHA-256 verification. |
| 5 | Medium | Accepted limitation | Local browser sessions still use plaintext station-LAN HTTP; they are short-lived, CSRF-protected, and must not be exposed beyond a trusted LAN. |

## Trust boundary

The dashboard and OTA are provisioning interfaces, not internet services.
Remote/station-LAN administration is intentionally rejected. Connect to the
device fallback AP before changing credentials, Wi-Fi profiles, PIN, or
firmware. Do not provision on an untrusted radio or expose the fallback AP
publicly.

TLS is not terminated on the device. The security model relies on the active,
WPA-protected fallback AP, Digest authentication, CSRF validation, and signed
firmware. If that trust model is unsuitable, terminate the provisioning UI
behind a hardware-local or isolated management interface instead of exposing
plain HTTP beyond the AP.

## Deployment conditions

- Replace every `CHANGE_ME_*` credential; the build rejects known placeholders.
- Keep `config.local.h` and generated signing keys out of Git.
- Keep the ECDSA private signing key offline.
- Upload only `.signed.bin` firmware.
- Limit the NAS macless-haystack port to the Home Assistant source IP and
  configure endpoint credentials.
- Install the Home Assistant integration only through the pinned script.

## Architecture findings

### Requires hardware stress QA

1. Wi-Fi reconnection is blocking for up to 15 seconds, delaying BLE callbacks
   and HID movement.
2. The dashboard still builds a large contiguous `String`; repeated loads under
   Wi-Fi + BLE pressure require minimum-heap/largest-block monitoring.
3. The running OTA image is marked valid after setup, not after a timed
   end-to-end transport health check.
4. Advertising starts and remains active for bonded reconnects; new unbonded
   pairing is rejected in the connection callback outside the pairing window.

### QA acceptance criteria

- Maintain three BLE links while forcing Wi-Fi loss/recovery; no unexpected
  disconnect and no jiggler gaps beyond the documented timeout.
- Repeatedly load the dashboard and `/api/status` while USB/BLE/Wi-Fi are
  active; internal minimum free heap remains above 32 KiB and largest block
  remains above 16 KiB.
- Test an unsigned, tampered, truncated, and correctly signed OTA package.
- Verify an image that cannot initialize Wi-Fi/BLE/PSRAM follows the intended
  rollback/maintenance plan.
- Verify no new unbonded host can pair outside the configured pairing window.
- Verify bonded hosts reconnect without opening general pairing.

## Verified positives

- QSPI PSRAM and CDC-disabled N8R2 build settings.
- Transport-specific USB enumeration.
- ECDSA P-256/SHA-256 signed OTA with a 512-byte padded DER trailer.
- Digest authentication, per-boot random CSRF token, same-AP provisioning gate.
- NVS event/config data bounded; event log stays in RAM.
- Docker images pinned by immutable digest.
- Home Assistant integration archive pinned by commit and SHA-256.
- No real credentials, private keys, or personal network data in the tracked
  repository.

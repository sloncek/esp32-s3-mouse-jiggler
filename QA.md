# QA checklist

## Automated

- [ ] Firmware compiles with `config.local.h`
- [ ] Build fails without `config.local.h`
- [ ] Build fails with `CHANGE_ME_AP_PASSWORD`
- [ ] Build fails with `CHANGE_ME_WEB_PASSWORD`
- [ ] P-256 signing tool produces a valid signed package
- [ ] Tampered package fails cryptographic verification
- [ ] Repository secret scan has no credentials or local IPs
- [ ] Home Assistant integration archive hash matches
- [ ] Docker image references are immutable digests

## Hardware

- [ ] USB HID enumerates without CDC/JTAG mode
- [ ] BLE HID exposes service `0x1812`, report map `0x2A4B`, and input `0x2A4D`
- [ ] Three bonded BLE hosts reconnect
- [ ] Deselecting a target disconnects it
- [ ] New unbonded pairing fails outside pairing window
- [ ] PIN and Just Works modes behave as documented
- [ ] Wi-Fi loss/recovery is measured with no unexplained reboot
- [ ] Fallback AP is available only for configured duration at `192.168.4.1`
- [ ] Station-LAN admin request is rejected
- [ ] Fallback-AP admin request succeeds
- [ ] Unsigned OTA is rejected
- [ ] Tampered OTA is rejected
- [ ] Correctly signed OTA installs and boots
- [ ] Status LED returns to normal color after jiggle pulse
- [ ] Minimum heap and largest allocation remain within threshold

## Stress

Run 30 minutes of:

- BLE and USB jiggling
- repeated dashboard status polling
- two fallback AP cycles
- Wi-Fi disconnect/reconnect
- signed OTA at the end of the run

Record disconnects, missed jiggle intervals, reset reasons, RAM minimum, and
firmware validation status.

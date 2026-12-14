#pragma once

// Copy this file to config.local.h and replace every placeholder.
// config.local.h is excluded from Git.
constexpr char AP_PASSWORD[] = "CHANGE_ME_AP_PASSWORD";
constexpr char WEB_USERNAME[] = "admin";
constexpr char WEB_PASSWORD[] = "CHANGE_ME_WEB_PASSWORD";

// SubjectPublicKeyInfo DER form of the ECDSA P-256 public key used to verify
// signed firmware. Generate it with tools/signing/create_signing_keys.py.
constexpr uint8_t OTA_PUBLIC_KEY_DER[] = {
    0x00
};

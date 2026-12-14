# Signed firmware

The device only accepts a web OTA package containing firmware bytes plus a
512-byte padded ECDSA P-256/SHA-256 signature.

```bash
python3 -m venv .venv
.venv/bin/pip install -r requirements.txt
.venv/bin/python create_signing_keys.py --output private
```

Keep `private/firmware-private.pem` offline. Convert the bytes from
`private/firmware-public.der` into a C array and store them as
`OTA_PUBLIC_KEY_DER` in `firmware/.../config.local.h`.

After Arduino exports the raw `.bin` firmware:

```bash
.venv/bin/python sign_firmware.py \
  path/to/esp32_s3_mouse_jiggler.ino.bin \
  private/firmware-private.pem \
  --output esp32_s3_mouse_jiggler.signed.bin
```

Upload the `.signed.bin` file from the administration page. Unsigned images
are rejected before the inactive OTA partition is activated.

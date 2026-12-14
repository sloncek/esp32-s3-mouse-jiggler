#!/usr/bin/env python3
import argparse
from pathlib import Path

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec


SIGNATURE_TRAILER_SIZE = 512


def main() -> None:
    parser = argparse.ArgumentParser(
        description="Sign ESP32 firmware with the configured P-256 private key."
    )
    parser.add_argument("firmware", type=Path)
    parser.add_argument("private_key", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()

    firmware = args.firmware.read_bytes()
    private_key = serialization.load_pem_private_key(
        args.private_key.read_bytes(), password=None
    )
    if not isinstance(private_key, ec.EllipticCurvePrivateKey) or not isinstance(
        private_key.curve, ec.SECP256R1
    ):
        raise SystemExit("The signing key must be an unencrypted P-256 EC key.")

    signature = private_key.sign(firmware, ec.ECDSA(hashes.SHA256()))
    if len(signature) > SIGNATURE_TRAILER_SIZE:
        raise SystemExit("DER signature is unexpectedly larger than 512 bytes.")
    padded = signature + bytes(SIGNATURE_TRAILER_SIZE - len(signature))

    output = args.output or args.firmware.with_suffix(".signed.bin")
    output.write_bytes(firmware + padded)
    print(output)


if __name__ == "__main__":
    main()

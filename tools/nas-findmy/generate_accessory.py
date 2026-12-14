#!/usr/bin/env python3
import argparse
import base64
import json
import os
import secrets
from pathlib import Path

from cryptography.hazmat.primitives.asymmetric import ec


def private_to_public_x(private_bytes: bytes) -> bytes:
    private = int.from_bytes(private_bytes, "big")
    public = ec.derive_private_key(
        private, ec.SECP224R1()
    ).public_key().public_numbers()
    return public.x.to_bytes(28, "big")


def main() -> None:
    parser = argparse.ArgumentParser(
        description="Ustvari en OpenHaystack/macless-haystack sledilni kljuc."
    )
    parser.add_argument("--name", default="ESP32 Jiggler")
    parser.add_argument("--output", default="data")
    args = parser.parse_args()

    output = Path(args.output)
    output.mkdir(parents=True, exist_ok=True)
    os.chmod(output, 0o700)

    private_bytes = secrets.token_bytes(28)
    advertisement_key = private_to_public_x(private_bytes)
    private_b64 = base64.b64encode(private_bytes).decode("ascii")
    accessory = [
        {
            "id": secrets.randbelow(10_000_000),
            "colorComponents": [0, 1, 0, 1],
            "name": args.name,
            "privateKey": private_b64,
            "icon": "",
            "isActive": True,
            "additionalKeys": [],
        }
    ]

    accessory_path = output / "accessory.json"
    key_hex_path = output / "advertisement-key.hex"
    key_b64_path = output / "advertisement-key.base64"
    accessory_path.write_text(
        json.dumps(accessory, indent=2, ensure_ascii=False) + "\n",
        encoding="utf-8",
    )
    key_hex_path.write_text(advertisement_key.hex().upper() + "\n", encoding="ascii")
    key_b64_path.write_text(
        base64.b64encode(advertisement_key).decode("ascii") + "\n",
        encoding="ascii",
    )
    os.chmod(accessory_path, 0o600)
    os.chmod(key_hex_path, 0o600)
    os.chmod(key_b64_path, 0o600)

    print(f"Javni kljuc za ESP32: {advertisement_key.hex().upper()}")
    print(f"Zasebna accessory datoteka: {accessory_path.resolve()}")
    print("accessory.json vsebuje zasebni kljuc; ne nalagaj ga na ESP32.")


if __name__ == "__main__":
    main()

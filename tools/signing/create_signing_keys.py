#!/usr/bin/env python3
import argparse
from pathlib import Path

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import ec


def main() -> None:
    parser = argparse.ArgumentParser(
        description="Create an ECDSA P-256 firmware signing key pair."
    )
    parser.add_argument("--output", type=Path, default=Path("signing"))
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)

    private = ec.generate_private_key(ec.SECP256R1())
    private_pem = private.private_bytes(
        serialization.Encoding.PEM,
        serialization.PrivateFormat.PKCS8,
        serialization.NoEncryption(),
    )
    public_der = private.public_key().public_bytes(
        serialization.Encoding.DER,
        serialization.PublicFormat.SubjectPublicKeyInfo,
    )
    private_path = args.output / "firmware-private.pem"
    public_path = args.output / "firmware-public.der"
    private_path.write_bytes(private_pem)
    public_path.write_bytes(public_der)
    private_path.chmod(0o600)
    public_path.chmod(0o600)

    print(f"Private key: {private_path}")
    print(f"Public key:  {public_path}")
    print("Embed the public DER bytes in OTA_PUBLIC_KEY_DER in config.local.h.")


if __name__ == "__main__":
    main()

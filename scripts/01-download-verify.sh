#!/usr/bin/env bash
# 01-download-verify.sh — download the Linux Mint 22.3 Cinnamon ISO and verify it.
# Run from ~/workspace/mxnos-mint/. No root needed.
set -euo pipefail

MIRROR="https://mirror.cpsc.ucalgary.ca/mirror/linuxmint.com/releases/stable/22.3"
ISO="linuxmint-22.3-cinnamon-64bit.iso"
EXPECTED_SHA256="a081ab202cfda17f6924128dbd2de8b63518ac0531bcfe3f1a1b88097c459bd4"
# Mint signing key fingerprint (from the official verification guide):
# 27DE B156 44C6 B3CF 3BD7 D291 300F 846B A25B AE09

cd "$(dirname "$0")/.."

echo "== Downloading sha256sum.txt =="
curl -sS -o sha256sum.txt "$MIRROR/sha256sum.txt"
curl -sS -o sha256sum.txt.gpg "$MIRROR/sha256sum.txt.gpg"
cat sha256sum.txt

if [ -f "$ISO" ]; then
    echo "== ISO already present, skipping download =="
else
    echo "== Downloading $ISO (~3.1 GB) =="
    curl -# -o "$ISO" "$MIRROR/$ISO"
fi

echo "== Size check =="
ls -la "$ISO"
SIZE=$(stat -c%s "$ISO")
if [ "$SIZE" != "3091660800" ]; then
    echo "WARNING: size is $SIZE, expected 3091660800 — download may be incomplete."
    exit 1
fi

echo "== SHA-256 check =="
echo "$EXPECTED_SHA256  $ISO" | sha256sum -c -
echo "OK — ISO verified."

echo "== Optional GPG check of the checksum file =="
echo "Run: gpg --keyserver keyserver.ubuntu.com --recv-key 27DEB15644C6B3CF3BD7D291300F846BA25BAE09"
echo "Then: gpg --verify sha256sum.txt.gpg sha256sum.txt"

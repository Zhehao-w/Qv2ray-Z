#!/usr/bin/env bash
set -euo pipefail

tag=$1
asset=$2
expected_hash=$3
if [[ -z "$tag" || "$tag" == null || ! "$asset" =~ ^[A-Za-z0-9._-]+\.zip$ || ! "$expected_hash" =~ ^[0-9a-fA-F]{64}$ ]]; then
    echo "::error::Invalid Xray release asset metadata."
    exit 1
fi

directory="$RUNNER_TEMP/xray"
mkdir -p "$directory"
gh release download "$tag" --repo XTLS/Xray-core --pattern "$asset" --dir "$directory"

archive="$directory/$asset"
actual_hash=$(sha256sum "$archive" | cut -d' ' -f1)
if [[ "${actual_hash,,}" != "${expected_hash,,}" ]]; then
    echo "::error::Xray checksum mismatch: expected $expected_hash, got $actual_hash"
    exit 1
fi

echo "Verified Xray $tag asset SHA256: $actual_hash"
unzip -q "$archive" -d "$directory/bin"
chmod +x "$directory/bin/xray"
echo "XRAY_BIN=$directory/bin/xray" >> "$GITHUB_ENV"

#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
SOURCE=$(realpath "${1:?Usage: build-installer.sh PACKAGE_DIRECTORY OUTPUT_DIRECTORY}")
OUT=$(realpath -m "${2:?Usage: build-installer.sh PACKAGE_DIRECTORY OUTPUT_DIRECTORY}")
NAME=$(basename "$SOURCE")
[[ "$NAME" =~ ^WowType-([0-9]+\.[0-9]+\.[0-9]+)-windows-x64$ ]] || { echo 'Expected versioned x64 package directory' >&2; exit 1; }
VERSION=${BASH_REMATCH[1]}
for f in wowtype.dll wowtype-settings.exe SHA256SUMS install.ps1 install_and_verify.ps1 uninstall.ps1; do
  [[ -s "$SOURCE/$f" ]] || { echo "Missing installer payload: $f" >&2; exit 1; }
done
(cd "$SOURCE" && sha256sum --strict -c SHA256SUMS)
mkdir -p "$OUT"
makensis -V3 "-DAppVersion=$VERSION" "-DSourceDir=$SOURCE" "-DOutputDir=$OUT" wowtype.nsi
file "$OUT/WowType-$VERSION-windows-x64-setup.exe"
sha256sum "$OUT/WowType-$VERSION-windows-x64-setup.exe"

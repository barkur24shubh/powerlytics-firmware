#!/usr/bin/env bash
set -euo pipefail

# Usage: scripts/set_firmware_version.sh <firmware-version> [build-label] [product]
# Each product has its own version, in products/<product>/include/app_firmware.h (default: powerlytics).
if [[ $# -lt 1 || $# -gt 3 ]]; then
  echo "Usage: $0 <firmware-version> [build-label] [product]" >&2
  exit 2
fi

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
HEADER="${ROOT_DIR}/products/${3:-powerlytics}/include/app_firmware.h"
VERSION="$1"
BUILD="${2:-manual}"

tmp="$(mktemp)"
awk -v version="${VERSION}" -v build="${BUILD}" '
  /^#define APP_FIRMWARE_VERSION[[:space:]]+/ {
    print "#define APP_FIRMWARE_VERSION       \"" version "\""
    next
  }
  /^#define APP_FIRMWARE_BUILD[[:space:]]+/ {
    print "#define APP_FIRMWARE_BUILD         \"" build "\""
    next
  }
  { print }
' "${HEADER}" > "${tmp}"

mv "${tmp}" "${HEADER}"

echo "Updated ${HEADER}"
echo "APP_FIRMWARE_VERSION=${VERSION}"
echo "APP_FIRMWARE_BUILD=${BUILD}"
